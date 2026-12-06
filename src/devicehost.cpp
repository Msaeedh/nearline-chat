#include "devicehost.h"
#include "transportsecurity.h"
#include "deviceprotocol.h"
#include "privatehost.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpSocket>
#include <QSslSocket>
#include <QUuid>
#include <utility>
#include <algorithm>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {
constexpr int socketLimit = 12;
constexpr int headerLimit = 8192;
constexpr int jsonLimit = 8 * 1024 * 1024;
constexpr int ingressLimit = 24 * 1024 * 1024;

QString roomSetting(const QString &room) {
    // INI/registry keys can be case-insensitive; encode the case-sensitive room ID.
    return QStringLiteral("deviceHost/rooms/") + QString::fromLatin1(room.toLatin1().toHex()) + QLatin1Char('/');
}

QList<QNetworkAddressEntry> privateAddresses() {
    struct Candidate { QNetworkAddressEntry entry; int priority; };
    QList<Candidate> candidates;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol
                || !PrivateHost::allowed(entry.ip()) || entry.prefixLength() <= 0) continue;
            const auto type = iface.type();
            const int priority = PrivateHost::vpn(entry.ip()) ? 2
                : (type == QNetworkInterface::Wifi || type == QNetworkInterface::Ethernet ? 0 : 1);
            candidates.append(Candidate{entry, priority});
        }
    }
    // Prefer a running physical LAN; VPN and other private adapters remain selectable.
    std::stable_sort(candidates.begin(), candidates.end(),
        [](const Candidate &a, const Candidate &b) { return a.priority < b.priority; });
    QList<QNetworkAddressEntry> entries;
    entries.reserve(candidates.size());
    for (const auto &candidate : std::as_const(candidates)) entries.append(candidate.entry);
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
    // Room listeners and their guests are direct/private, not web-proxy traffic.
    server_.setProxy(QNetworkProxy::NoProxy);
    server_.setMaxPendingConnections(socketLimit);
    server_.setHandshakeTimeout(5000);
    connect(&server_, &QTcpServer::pendingConnectionAvailable, this, &DeviceHost::accept);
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

bool DeviceHost::usingAlternatePort() const {
    return active() && activePort_ != PrivateHost::port;
}

bool DeviceHost::fail(const QString &why) {
    if (error_ != why) {
        error_ = why;
        emit changed();
    }
    return false;
}

bool DeviceHost::start(const QString &room) { return start(room, {}); }

bool DeviceHost::start(const QString &room, const QString &network) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,64}\z)"));
    if (!allowed.match(room).hasMatch()) return fail(tr("Enter a room name using 1–64 letters, numbers, dashes or underscores."));
    if (rooms_.contains(room)) return fail(tr("You’re already hosting a room with that name."));
    if (rooms_.size() >= 6) return fail(tr("You can host up to six local rooms. Stop one before creating another."));
    const auto wanted = network.trimmed();
    if (active() && !wanted.isEmpty() && wanted != bind_.toString()) {
        return fail(tr("New local rooms use the same network as your running local rooms."));
    }

    QSettings settings;
    const auto setting = roomSetting(room);
    const auto value = [&](const QString &field, const QString &legacy) {
        const auto roomValue = settings.value(setting + field);
        if (roomValue.isValid()) return roomValue;
        return settings.value(QStringLiteral("deviceHost/lastRoom")).toString() == room
            ? settings.value(QStringLiteral("deviceHost/") + legacy) : QVariant{};
    };
    auto key = value(QStringLiteral("inviteKey"), QStringLiteral("inviteKey")).toString();
    const auto previousAddress = value(QStringLiteral("address"), QStringLiteral("lastAddress")).toString();
    const int rememberedPort = value(QStringLiteral("port"), QStringLiteral("lastPort")).toInt();
    const auto security = NearlineSecurity::deviceConfiguration();
    const auto fingerprint = NearlineSecurity::fingerprint(security.localCertificate());
    if (fingerprint.isEmpty()) return fail(tr("A secure local identity couldn’t be loaded. No unencrypted room was started."));
    const bool previousRoom = !key.isEmpty();
    if (NearlineSecurity::inviteFingerprint(key) != fingerprint) {
        key = NearlineSecurity::newDeviceInvite();
        if (key.isEmpty()) return fail(tr("Couldn’t generate a secure room invite."));
    }
    if (!active()) {
        auto tls = security;
        tls.setPeerVerifyMode(QSslSocket::VerifyNone); // Room member proof is verified after TLS.
        server_.setSslConfiguration(tls);
        bind_.clear();
        for (const auto &entry : privateAddresses()) {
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
        if (bind_.isNull()) {
            return fail(wanted.isEmpty() ? tr("Connect to trusted Wi-Fi or a private VPN first.")
                : tr("That address is no longer available. Refresh the list and choose your active trusted network."));
        }
        const auto preferredPort = previousRoom && PrivateHost::allowedPort(rememberedPort)
            ? static_cast<quint16>(rememberedPort) : PrivateHost::port;
        if (!listenAvailable(preferredPort)) return false;
        if (!startPlatformHost()) {
            server_.close();
            activePort_ = 0;
            return fail(tr("Android could not start hosting in the background. Bring Nearline to the foreground and try again."));
        }
    } else if (!server_.isListening()) {
        return fail(tr("The host is offline. Wait for the selected network to return."));
    }

    const auto makeKey = [] {
        return QUuid::createUuid().toString(QUuid::WithoutBraces)
            + QUuid::createUuid().toString(QUuid::WithoutBraces);
    };
    auto ownerKey = value(QStringLiteral("ownerKey"), QStringLiteral("ownerKey")).toString();
    if (ownerKey.size() != 72) ownerKey = makeKey();
    room_ = room;
    key_ = key;
    ownerKey_ = ownerKey;
    address_ = QStringLiteral("https://%1:%2").arg(bind_.toString()).arg(activePort_);
    inviteEndpointChanged_ = previousRoom && !previousAddress.isEmpty() && previousAddress != address_;
    settings.setValue(setting + QStringLiteral("inviteKey"), key);
    settings.setValue(setting + QStringLiteral("ownerKey"), ownerKey);
    settings.setValue(setting + QStringLiteral("port"), activePort_);
    settings.setValue(setting + QStringLiteral("address"), address_);
    auto protocol = std::make_shared<DeviceProtocol>(room, key, DeviceProtocol::Clock{}, ownerKey);
    if (previousRoom) {
        const auto options = value(QStringLiteral("roomOptions"), QStringLiteral("roomOptions"));
        protocol->setInitialRoomOptions(QJsonObject::fromVariantMap(options.toMap()));
        if (options.isValid()) settings.setValue(setting + QStringLiteral("roomOptions"), options);
    }
    rooms_.insert(room, HostedRoom{key, ownerKey, std::move(protocol)});
    roomOrder_.append(room);
    error_.clear();
    monitor_.start();
    emit changed();
    emit started();
    // The local application can refuse registration (e.g. all memberships
    // are used), in which case its direct slot rolls the new room back.
    return rooms_.contains(room);
}

bool DeviceHost::listenAvailable(quint16 preferredPort) {
    activePort_ = 0;
    const auto tryPort = [this](quint16 candidate) {
        if (!server_.listen(bind_, candidate)) return false;
        activePort_ = server_.serverPort();
        return true;
    };
    const auto mightBePortSpecific = [this] {
        return server_.serverError() == QAbstractSocket::AddressInUseError
            || server_.serverError() == QAbstractSocket::SocketAccessError;
    };
    if (tryPort(preferredPort)) return true;
    if (!mightBePortSpecific()) return fail(listenError(preferredPort, false));
    for (quint16 candidate = PrivateHost::port; candidate <= PrivateHost::lastPort; ++candidate) {
        if (candidate == preferredPort) continue;
        if (tryPort(candidate)) return true;
        if (!mightBePortSpecific()) return fail(listenError(candidate, false));
    }
    return fail(listenError(preferredPort, true));
}

QString DeviceHost::listenError(quint16 attemptedPort, bool allPortsAttempted) const {
    const auto detail = server_.errorString();
    if (allPortsAttempted) {
        return tr("Local room ports %1–%2 are busy or blocked. Close another host using them, or choose another trusted network. (%3)")
            .arg(PrivateHost::port).arg(PrivateHost::lastPort).arg(detail);
    }
    if (server_.serverError() == QAbstractSocket::SocketAddressNotAvailableError) {
        return tr("That address is no longer available. Refresh the list and choose your active trusted network. (%1)").arg(detail);
    }
    if (server_.serverError() == QAbstractSocket::AddressInUseError) {
        return tr("Port %1 is in use. Close the other app using it to restore this same room invite. (%2)")
            .arg(attemptedPort).arg(detail);
    }
    if (server_.serverError() == QAbstractSocket::SocketAccessError) {
        return tr("The system blocked local hosting on port %1. Check your device’s network restrictions. (%2)")
            .arg(attemptedPort).arg(detail);
    }
    return tr("Could not listen on local port %1. Select the active Wi-Fi or VPN address and retry. (%2)")
        .arg(attemptedPort).arg(detail);
}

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
    if (!found) {
        if (server_.isListening()) {
            server_.close();
            for (auto *client : std::exchange(clients_, {})) client->abort();
        }
        fail(tr("Host offline. Waiting for the selected network address to return."));
    } else if (!server_.isListening()) {
        // Keep the advertised endpoint unchanged during an interruption.
        if (server_.listen(bind_, activePort_)) {
            error_.clear();
            emit changed();
        } else {
            fail(listenError(activePort_, false));
        }
    }
}

void DeviceHost::abortNewRoom(const QString &room, const QString &reason) {
    if (stopRoom(room)) fail(reason);
}

bool DeviceHost::stopRoom(const QString &room) {
    if (!rooms_.contains(room)) return false;
    if (rooms_.size() == 1) {
        stop();
        return true;
    }
    rooms_.remove(room);
    roomOrder_.removeAll(room);
    if (room_ == room) {
        room_ = roomOrder_.last();
        key_ = rooms_[room_].key;
        ownerKey_ = rooms_[room_].ownerKey;
        inviteEndpointChanged_ = false;
    }
    emit changed();
    return true;
}

void DeviceHost::stop() {
    if (!active()) return;
    monitor_.stop();
    server_.close();
    for (auto *client : std::exchange(clients_, {})) client->abort();
    rooms_.clear();
    roomOrder_.clear();
    activePort_ = 0;
    inviteEndpointChanged_ = false;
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
        if ((!sameNetwork && !(testLoopback_ && peer.isLoopback())) || clients_.size() >= socketLimit || !active()) {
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
            if (end < 0 || end > headerLimit || !active()) { response(400, {}); return; }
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
            const auto roomName = body.value(QStringLiteral("room")).toString();
            const auto hosted = rooms_.constFind(roomName);
            if (hosted == rooms_.cend()) {
                response(404, {{QStringLiteral("error"), QStringLiteral("Local room not found")}});
                return;
            }
            const auto outcome = hosted->protocol->handle(request.at(1), body);
            // Only already-authorized updates can reach the durable creator preferences.
            if (request.at(1) == "/v1/sync" && outcome.first == 200
                && body.value("roomOptions").isObject() && outcome.second.value("roomOwner").toBool()) {
                QSettings().setValue(roomSetting(roomName) + QStringLiteral("roomOptions"),
                    hosted->protocol->roomOptions().toVariantMap());
            }
            response(outcome.first, outcome.second);
        };
        connect(socket, &QTcpSocket::readyRead, this, read);
        if (socket->bytesAvailable()) read();
    }
}
