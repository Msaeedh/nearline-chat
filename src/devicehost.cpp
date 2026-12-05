#include "devicehost.h"
#include "deviceprotocol.h"
#include "privatehost.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpSocket>
#include <QUuid>
#include <utility>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {
constexpr int socketLimit = 12;
constexpr int headerLimit = 8192;
constexpr int jsonLimit = 8 * 1024 * 1024;
constexpr int ingressLimit = 24 * 1024 * 1024;

QList<QNetworkAddressEntry> privateAddresses() {
    QList<QNetworkAddressEntry> entries;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries())
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol
                && PrivateHost::allowed(entry.ip()) && entry.prefixLength() > 0) entries.append(entry);
    }
    return entries;
}

bool startPlatformHost() {
#ifdef Q_OS_ANDROID
    return QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineActivity",
        "startHostingForeground", "()Z");
#else
    return true;
#endif
}

void stopPlatformHost() {
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>("com/saeed/nearlinechat/NearlineActivity",
        "stopHostingForeground", "()V");
#endif
}
}

DeviceHost::DeviceHost(QObject *parent) : DeviceHost(false, parent) {}
DeviceHost::DeviceHost(bool testLoopback, QObject *parent) : QObject(parent), testLoopback_(testLoopback) {
    server_.setMaxPendingConnections(socketLimit);
    connect(&server_, &QTcpServer::newConnection, this, &DeviceHost::accept);
    monitor_.setInterval(1600);
    connect(&monitor_, &QTimer::timeout, this, &DeviceHost::maintain);
}
DeviceHost::~DeviceHost() { stop(); }

QStringList DeviceHost::networks() const {
    if (testLoopback_) return {QStringLiteral("127.0.0.1")};
    QStringList result;
    for (const auto &entry : privateAddresses()) {
        const auto ip = entry.ip().toString();
        if (!result.contains(ip)) result.append(ip);
    }
    return result;
}

bool DeviceHost::fail(const QString &why) {
    error_ = why;
    emit changed();
    return false;
}

bool DeviceHost::start(const QString &room) { return start(room, {}); }

bool DeviceHost::start(const QString &room, const QString &network) {
    if (active()) return fail(tr("Stop the current host before starting another."));
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,64}\z)"));
    if (!allowed.match(room).hasMatch()) return fail(tr("Enter a room name using 1–64 letters, numbers, dashes or underscores."));
    const auto addresses = privateAddresses();
    const auto wanted = network.trimmed();
    bind_.clear();
    for (const auto &entry : addresses) {
        if (wanted.isEmpty() || wanted == entry.ip().toString()) {
            bind_ = entry.ip();
            prefix_ = entry.prefixLength();
            break;
        }
    }
    if (testLoopback_ && (wanted.isEmpty() || wanted == QStringLiteral("127.0.0.1"))) {
        bind_ = QHostAddress::LocalHost;
        prefix_ = 32;
    }
    if (bind_.isNull()) return fail(tr("Connect to trusted Wi-Fi or a private VPN first."));
    if (!listen()) return fail(tr("Could not start hosting on this network. Check that the selected address is available."));
    if (!startPlatformHost()) {
        server_.close();
        return fail(tr("Android could not start hosting in the background. Bring Nearline to the foreground and try again."));
    }
    QSettings settings;
    key_ = settings.value(QStringLiteral("deviceHost/inviteKey")).toString();
    const bool previousRoom = settings.value(QStringLiteral("deviceHost/lastRoom")).toString() == room && key_.size() == 72;
    if (!previousRoom) {
        key_ = QUuid::createUuid().toString(QUuid::WithoutBraces)
            + QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue(QStringLiteral("deviceHost/lastRoom"), room);
        settings.setValue(QStringLiteral("deviceHost/inviteKey"), key_);
        settings.remove(QStringLiteral("deviceHost/roomOptions"));
        settings.remove(QStringLiteral("deviceHost/ownerKey"));
    }
    room_ = room;
    address_ = QStringLiteral("http://%1:%2").arg(bind_.toString()).arg(PrivateHost::port);
    ownerKey_ = previousRoom ? settings.value(QStringLiteral("deviceHost/ownerKey")).toString() : QString();
    if (ownerKey_.size() != 72) {
        ownerKey_ = QUuid::createUuid().toString(QUuid::WithoutBraces)
            + QUuid::createUuid().toString(QUuid::WithoutBraces);
        settings.setValue(QStringLiteral("deviceHost/ownerKey"), ownerKey_);
    }
    protocol_ = std::make_unique<DeviceProtocol>(room_, key_, DeviceProtocol::Clock{}, ownerKey_);
    if (previousRoom) protocol_->setInitialRoomOptions(
        QJsonObject::fromVariantMap(settings.value(QStringLiteral("deviceHost/roomOptions")).toMap()));
    error_.clear();
    monitor_.start();
    emit changed();
    emit started();
    return true;
}

bool DeviceHost::listen() { return server_.listen(bind_, PrivateHost::port); }

void DeviceHost::maintain() {
#ifdef Q_OS_ANDROID
    if (QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineActivity",
            "takeHostStopRequest", "()Z")) {
        stop();
        return;
    }
#endif
    bool found = testLoopback_;
    for (const auto &entry : privateAddresses()) {
        if (entry.ip() == bind_) {
            found = true;
            prefix_ = entry.prefixLength();
            break;
        }
    }
    if (!found && server_.isListening()) {
        server_.close();
        for (auto *client : std::exchange(clients_, {})) client->abort();
        fail(tr("Host offline. Waiting for the selected network address to return."));
    } else if (found && !server_.isListening() && listen()) {
        error_.clear();
        emit changed();
    }
}

void DeviceHost::stop() {
    if (!active()) return;
    monitor_.stop();
    server_.close();
    for (auto *client : std::exchange(clients_, {})) client->abort();
    protocol_.reset();
    address_.clear();
    room_.clear();
    key_.clear();
    ownerKey_.clear();
    error_.clear();
    stopPlatformHost();
    emit changed();
}

void DeviceHost::accept() {
    while (auto *socket = server_.nextPendingConnection()) {
        const auto peer = socket->peerAddress();
        const bool sameNetwork = PrivateHost::allowed(peer)
            && ((PrivateHost::vpn(bind_) && PrivateHost::vpn(peer)) || peer.isInSubnet(bind_, prefix_));
        if ((!sameNetwork && !(testLoopback_ && peer.isLoopback())) || clients_.size() >= socketLimit || !protocol_) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        clients_.append(socket);
        socket->setReadBufferSize(64 * 1024);
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            ingress_ -= socket->property("ingress").toLongLong();
            clients_.removeAll(socket);
            socket->deleteLater();
        });
        QTimer::singleShot(15000, socket, [socket] { socket->abort(); });
        auto buffer = std::make_shared<QByteArray>();
        const auto read = [this, socket, buffer] {
            if (socket->property("answered").toBool()) return;
            auto &bytes = *buffer;
            if (socket->bytesAvailable() > headerLimit + jsonLimit - bytes.size()
                || socket->bytesAvailable() > ingressLimit - ingress_) {
                socket->abort();
                return;
            }
            const auto before = bytes.size();
            bytes += socket->readAll();
            ingress_ += bytes.size() - before;
            socket->setProperty("ingress", qlonglong(bytes.size()));
            const auto response = [this, socket, &bytes](int status, const QJsonObject &obj) {
                socket->setProperty("answered", true);
                ingress_ -= bytes.size();
                socket->setProperty("ingress", qlonglong(0));
                bytes = QByteArray{};
                const auto data = QJsonDocument(obj).toJson(QJsonDocument::Compact);
                const auto reason = status == 200 ? " OK" : " Error";
                socket->write("HTTP/1.1 " + QByteArray::number(status) + reason
                    + "\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "
                    + QByteArray::number(data.size()) + "\r\nCache-Control: no-store\r\n\r\n" + data);
                socket->disconnectFromHost();
            };
            const auto end = bytes.indexOf("\r\n\r\n");
            if (end < 0 && bytes.size() <= headerLimit) return;
            if (end < 0 || end > headerLimit || !protocol_) { response(400, {}); return; }
            const auto lines = bytes.left(end).split('\n');
            const auto request = lines.first().trimmed().split(' ');
            if (request.size() != 3 || request.at(0) != "POST" || request.at(2) != "HTTP/1.1"
                || (request.at(1) != "/v1/sync" && request.at(1) != "/v1/voice")) {
                response(404, {}); return;
            }
            int size = -1;
            bool json = false;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const auto row = lines.at(i).trimmed();
                const auto colon = row.indexOf(':');
                if (colon < 1) { response(400, {}); return; }
                const auto name = row.left(colon).toLower();
                const auto val = row.mid(colon + 1).trimmed();
                if (name == "content-length") {
                    bool ok = false;
                    const int length = val.toInt(&ok);
                    if (size >= 0 || !ok || length <= 0) { response(400, {}); return; }
                    if (length > (request.at(1) == "/v1/voice" ? 10 * 1024 : jsonLimit)) { response(413, {}); return; }
                    size = length;
                } else if (name == "content-type") {
                    json = val == "application/json";
                } else if (name == "transfer-encoding" || name == "origin") {
                    // No browser clients, pipelining, or alternate body encodings.
                    response(400, {}); return;
                }
            }
            if (!json || size < 0) { response(400, {}); return; }
            const auto received = bytes.size() - end - 4;
            if (received < size) return;
            if (received != size) { response(400, {}); return; }
            const auto doc = QJsonDocument::fromJson(bytes.mid(end + 4));
            if (!doc.isObject()) { response(400, {}); return; }
            const auto body = doc.object();
            const auto outcome = protocol_->handle(request.at(1), body);
            // Only already-authorized updates can reach the durable creator preferences.
            if (request.at(1) == "/v1/sync" && outcome.first == 200
                && body.value("roomOptions").isObject() && outcome.second.value("roomOwner").toBool()) {
                QSettings().setValue(QStringLiteral("deviceHost/roomOptions"), protocol_->roomOptions().toVariantMap());
            }
            response(outcome.first, outcome.second);
        };
        connect(socket, &QTcpSocket::readyRead, this, read);
        if (socket->bytesAvailable()) read();
    }
}
