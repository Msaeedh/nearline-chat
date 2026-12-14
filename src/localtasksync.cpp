#include "localtasksync.h"

#include "localpairing.h"
#include "privatehost.h"
#include "taskstore.h"

#include <QHostAddress>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QSslSocket>
#include <algorithm>

namespace {
constexpr int frameLimit = 64 * 1024;
constexpr int pageLimit = 1024;
constexpr int rowsPerPage = 3;
constexpr int sessionMs = 25000;

bool lan(const QHostAddress &remote, const QHostAddress &local = {}) {
#ifdef NEARLINE_PAIRING_LOOPBACK_FIXTURE
    if (remote.isLoopback()) return local.isNull() || local.isLoopback();
#endif
    if (!PrivateHost::allowed(remote) || PrivateHost::vpn(remote) || remote.isLoopback()) return false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack) || flags.testFlag(QNetworkInterface::IsPointToPoint)) continue;
        if (iface.type() != QNetworkInterface::Ethernet && iface.type() != QNetworkInterface::Wifi) continue;
        for (const auto &e : iface.addressEntries()) {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol || PrivateHost::vpn(e.ip()) || e.prefixLength() <= 0 ||
                remote == e.ip() || remote == e.broadcast() || (!local.isNull() && e.ip() != local)) continue;
            if (remote.isInSubnet(e.ip(), e.prefixLength())) return true;
        }
    }
    return false;
}

bool advance(const QJsonArray &rows, QString &cursor) {
    if (rows.size() > rowsPerPage) return false;
    auto last = cursor;
    for (const auto &value : rows) {
        if (!value.isObject()) return false;
        const auto id = value.toObject().value("id").toString();
        if (id.isEmpty() || id.size() > 96 || id <= last) return false;
        last = id;
    }
    cursor = last;
    return true;
}

QByteArray digest(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    if (text.size() != 64) return {};
    const auto raw = QByteArray::fromHex(text);
    return raw.toHex() == text ? raw : QByteArray{};
}
}

LocalTaskSync::LocalTaskSync(TaskStore *store, LocalPairing *pairing, QObject *parent)
    : QObject(parent), store_(store), pairing_(pairing) {
    NearlineSecurity::configureDirectServer(server_, this);
    server_.setMaxPendingConnections(3);
    connect(&server_, &QSslServer::pendingConnectionAvailable, this, [this] {
        while (server_.hasPendingConnections()) {
            auto *socket = qobject_cast<QSslSocket *>(server_.nextPendingConnection());
            if (!socket) continue;
            if (!enabled_ || socket_) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            attach(socket, false);
            encrypted();
        }
    });
    connect(pairing_, &LocalPairing::changed, this, [this] {
        for (auto it = acks_.begin(); it != acks_.end();) {
            const auto devices = pairing_->devices();
            const bool paired = std::any_of(devices.cbegin(), devices.cend(), [&](const auto &row) {
                return row.toMap().value("device_id").toString() == it.key();
            });
            if (!paired) it = acks_.erase(it);
            else ++it;
        }
        emit deviceStatusesChanged();
        if (socket_ && phase_ != Phase::Tls && !authorized()) stop();
        if (enabled_ && (pairing_->devices().isEmpty() || !server_.isListening())) tick();
    });
    connect(store_, &TaskStore::changed, this, [this] {
        emit deviceStatusesChanged();
    });
    tick_.setInterval(2600);
    connect(&tick_, &QTimer::timeout, this, &LocalTaskSync::tick);
}

LocalTaskSync::~LocalTaskSync() {
    stop();
    server_.close();
}

void LocalTaskSync::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    emit deviceStatusesChanged();
    if (!enabled) {
        tick_.stop();
        stop();
        if (server_.isListening()) {
            server_.close();
            emit portChanged();
        }
        return;
    }
    tick_.start();
    tick();
}

void LocalTaskSync::setRoutes(const QVariantList &routes) {
    const auto next = routes.mid(0, 256);
    if (routes_ == next) return;
    routes_ = next;
    emit deviceStatusesChanged();
    if (enabled_ && !socket_) QTimer::singleShot(0, this, &LocalTaskSync::tick);
}

QVariantList LocalTaskSync::deviceStatuses() const {
    QVariantList rows;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto localDigest = store_->nearbyDigest(true);
    for (const auto &device : pairing_->devices()) {
        const auto row = device.toMap();
        const auto id = row.value("device_id").toString();
        const auto ack = acks_.value(id);
        const auto pin = row.value("fingerprint").toByteArray();
        const bool current = ack.at && now >= ack.at && now - ack.at <= 20000;
        const bool reachable = enabled_ && std::any_of(routes_.cbegin(), routes_.cend(), [&](const auto &route) {
            return route.toMap().value("fingerprint").toByteArray() == pin;
        });
        QString status = QStringLiteral("unknown");
        if (!reachable || (current && ack.reminders && ack.digest != localDigest))
            status = QStringLiteral("pending");
        else if (current && ack.notifications == 1) status = QStringLiteral("off");
        else if (current && ack.reminders && ack.digest == localDigest && ack.notifications == 2)
            status = QStringLiteral("ready");
        rows.append(QVariantMap{{"name", row.value("device_label")}, {"status", status}});
    }
    return rows;
}

void LocalTaskSync::tick() {
    if (!enabled_) return;
    emit deviceStatusesChanged();
    if (pairing_->devices().isEmpty()) {
        stop();
        if (server_.isListening()) {
            server_.close();
            emit portChanged();
        }
        return;
    }
    if (!server_.isListening() && server_.listen(QHostAddress::AnyIPv4, 0)) emit portChanged();
    if (socket_) {
        if (age_.elapsed() >= sessionMs || (phase_ != Phase::Tls && !authorized())) stop();
        else return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    if (ownPin_.size() != 32 || routes_.isEmpty()) return;
    const auto count = int(routes_.size());
    const int first = routeIndex_ % count;
    for (int i = 0; i < count; ++i) {
        const int index = (first + i) % count;
        const auto route = routes_.at(index).toMap();
        const auto pin = route.value("fingerprint").toByteArray();
        const QHostAddress address(route.value("address").toString());
        const int port = route.value("port").toInt();
        // Exactly one side dials, though both send their task records.
        if (pin.size() != 32 || !(ownPin_ < pin) || port < 1 || port > 65535
            || pairing_->verifiedPeer(pin).isEmpty() || !lan(address)) continue;
        auto *socket = NearlineSecurity::newDirectSocket(this, pin);
        if (!socket) continue;
        routeIndex_ = (index + 1) % count;
        expectedPin_ = pin;
        reminders_ = route.value("reminders").toBool();
        notificationProtocol_ = reminders_ && route.value("taskStatus").toBool();
        attach(socket, true);
        socket->connectToHostEncrypted(address.toString(), quint16(port));
        return;
    }
}

void LocalTaskSync::attach(QSslSocket *socket, bool outgoing) {
    socket_ = socket;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit + 1);
    phase_ = Phase::Tls;
    outgoing_ = outgoing;
    age_.start();
    if (outgoing) connect(socket, &QSslSocket::encrypted, this, &LocalTaskSync::encrypted);
    connect(socket, &QSslSocket::readyRead, this, &LocalTaskSync::read);
    connect(socket, &QSslSocket::disconnected, this, &LocalTaskSync::stop);
    connect(socket, &QSslSocket::errorOccurred, this, &LocalTaskSync::stop);
}

void LocalTaskSync::encrypted() {
    if (!socket_ || !socket_->isEncrypted() || !lan(socket_->peerAddress(), socket_->localAddress())
        || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())
        || (outgoing_ && !socket_->property("nearlineTlsVerified").toBool())) {
        stop();
        return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    peerPin_ = NearlineSecurity::fingerprint(socket_->peerCertificate());
    peerId_ = pairing_->verifiedPeer(peerPin_);
    if (ownPin_.size() != 32 || peerPin_.size() != 32 || ownPin_ == peerPin_ || peerId_.isEmpty()
        || (outgoing_ ? (peerPin_ != expectedPin_ || !(ownPin_ < peerPin_)) : !(peerPin_ < ownPin_))) {
        stop();
        return;
    }
    phase_ = Phase::Hello;
    if (outgoing_) {
        QJsonObject greeting{{"op", "hello"}, {"digest", QString::fromLatin1(store_->nearbyDigest(reminders_).toHex())}};
        if (reminders_) greeting.insert("reminders", true);
        if (notificationProtocol_) greeting.insert("notifications", notificationState_);
        if (!write(greeting)) { stop(); return; }
    }
    read();
}

bool LocalTaskSync::authorized() const {
    return enabled_ && socket_ && socket_->isEncrypted() && !peerId_.isEmpty()
        && pairing_->verifiedPeer(peerPin_) == peerId_;
}

bool LocalTaskSync::write(const QJsonObject &object) {
    if (!authorized()) return false;
    auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (data.size() >= frameLimit || socket_->bytesToWrite() > frameLimit) return false;
    data += '\n';
    return socket_->write(data) == data.size();
}

void LocalTaskSync::read() {
    if (phase_ == Phase::Tls) return;
    while (socket_) {
        if (!authorized() || age_.elapsed() >= sessionMs) { stop(); return; }
        if (!socket_->canReadLine()) {
            if (socket_->bytesAvailable() >= frameLimit) stop();
            return;
        }
        const auto data = socket_->readLine(frameLimit + 1);
        if (data.isEmpty() || data.size() > frameLimit || !data.endsWith('\n')) { stop(); return; }
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) { stop(); return; }
        record(doc.object());
    }
}

void LocalTaskSync::record(const QJsonObject &object) {
    const auto op = object.value("op").toString();
    if (phase_ == Phase::Hello) {
        const auto peerDigest = digest(object.value("digest"));
        const bool remoteReminder = object.value("reminders") == QJsonValue(true);
        const bool hasStatus = object.contains("notifications");
        const int remoteNotifications = object.value("notifications").toInt(-1);
        if ((hasStatus && (!remoteReminder || remoteNotifications < 0 || remoteNotifications > 2))
            || object.size() != (remoteReminder ? 3 : 2) + int(hasStatus) || (!remoteReminder && object.contains("reminders"))
            || op != (outgoing_ ? "hello-reply" : "hello") || peerDigest.size() != 32
            || (outgoing_ && (remoteReminder != reminders_ || hasStatus != notificationProtocol_))) { stop(); return; }
        reminders_ = remoteReminder;
        const auto localDigest = store_->nearbyDigest(reminders_);
        const bool same = peerDigest == localDigest;
        acks_[peerId_] = {peerDigest, QDateTime::currentMSecsSinceEpoch(),
                         hasStatus ? remoteNotifications : 0, remoteReminder};
        emit deviceStatusesChanged();
        if (!outgoing_) {
            QJsonObject greeting{{"op", "hello-reply"}, {"digest", QString::fromLatin1(localDigest.toHex())}};
            if (reminders_) greeting.insert("reminders", true);
            if (hasStatus) greeting.insert("notifications", notificationState_);
            if (!write(greeting)) { stop(); return; }
        }
        phase_ = same ? Phase::Finished : Phase::Push;
        if (same && outgoing_) {
            socket_->disconnectFromHost();
        } else if (!same && outgoing_) sendPush();
        return;
    }
    if (phase_ == Phase::Push) {
        if (outgoing_) {
            if (op != "ack" || object.size() != 1) { stop(); return; }
            if (!pushEnded_) { sendPush(); return; }
            phase_ = Phase::Pull;
            cursor_.clear();
            pages_ = 0;
            if (!write({{"op", "pull"}, {"after", ""}})) stop();
        } else {
            const auto v = object.value("rows");
            const auto rows = v.toArray();
            if (op != "push" || object.size() != 2 || !v.isArray() || ++pages_ > pageLimit
                || !advance(rows, cursor_) || (!rows.isEmpty() && !store_->importNearby(rows, reminders_))) { stop(); return; }
            if (!write({{"op", "ack"}})) { stop(); return; }
            if (rows.isEmpty()) {
                phase_ = Phase::Pull;
                cursor_.clear();
                pages_ = 0;
            }
        }
        return;
    }
    if (phase_ == Phase::Pull) {
        if (++pages_ > pageLimit) { stop(); return; }
        if (outgoing_) {
            const auto v = object.value("rows");
            const auto rows = v.toArray();
            if (op != "page" || object.size() != 2 || !v.isArray() || !advance(rows, cursor_)
                || (!rows.isEmpty() && !store_->importNearby(rows, reminders_))) { stop(); return; }
            if (rows.isEmpty()) {
                phase_ = Phase::Finished;
                socket_->disconnectFromHost();
            } else if (!write({{"op", "pull"}, {"after", cursor_}})) stop();
        } else {
            const auto after = object.value("after");
            if (op != "pull" || object.size() != 2 || !after.isString() || after.toString() != cursor_) {
                stop();
                return;
            }
            const auto rows = store_->exportNearby(cursor_, rowsPerPage, reminders_);
            if (!advance(rows, cursor_) || !write({{"op", "page"}, {"rows", rows}})) { stop(); return; }
            if (rows.isEmpty()) phase_ = Phase::Finished;
        }
        return;
    }
    stop();
}

void LocalTaskSync::sendPush() {
    if (++pages_ > pageLimit) { stop(); return; }
    const auto rows = store_->exportNearby(cursor_, rowsPerPage, reminders_);
    if (!advance(rows, cursor_)) { stop(); return; }
    pushEnded_ = rows.isEmpty();
    if (!write({{"op", "push"}, {"rows", rows}})) stop();
}

void LocalTaskSync::stop() {
    if (auto *socket = socket_.data()) {
        socket_.clear();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    phase_ = Phase::Idle;
    outgoing_ = pushEnded_ = reminders_ = notificationProtocol_ = false;
    pages_ = 0;
    expectedPin_.clear();
    ownPin_.clear();
    peerPin_.clear();
    peerId_.clear();
    cursor_.clear();
}
