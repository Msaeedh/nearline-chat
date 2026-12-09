#include "devicesessionwire.h"
#include "localpairing.h"
#include "privatehost.h"

#include <QJsonDocument>
#include <QNetworkInterface>
#include <QSslSocket>
#include <QtEndian>
#include <limits>

using SessionPolicy = NearlineDeviceSession::Policy;

DeviceSessionWire::DeviceSessionWire(LocalPairing *pairing, QObject *parent)
    : QObject(parent), pairing_(pairing) {
    NearlineSecurity::configureDirectServer(server_, this);
    server_.setMaxPendingConnections(3);
    connect(&server_, &QSslServer::pendingConnectionAvailable, this, [this] {
        while (server_.hasPendingConnections()) {
            auto *socket = qobject_cast<QSslSocket *>(server_.nextPendingConnection());
            if (!socket) continue;
            if (!attachSocket(socket, true)) { socket->abort(); socket->deleteLater(); continue; }
            onEncrypted();
        }
    });
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        if (pairing_->devices().isEmpty()) {
            stopListening();
            return;
        }
        if (!socket_) return;
        if ((phase_ != WaitingTls && !samePeer())
                || (sessionAge_.isValid() && sessionAge_.elapsed() >= 2 * 60 * 60 * 1000)
                || (phase_ != Active && phaseAge_.elapsed() >= (lockProbe_ ? 3500 : 60000))) stop();
    });
}

DeviceSessionWire::~DeviceSessionWire() {
    // All socket signals are canceled before deleting child objects.
    if (socket_) QObject::disconnect(socket_, nullptr, this, nullptr);
    server_.close();
}

bool DeviceSessionWire::onLan(const QHostAddress &remote, const QHostAddress &local) {
#ifdef NEARLINE_PAIRING_LOOPBACK_FIXTURE
    // Compiled exclusively into the isolated two-process test binary.
    if (remote.isLoopback()) return local.isNull() || local.isLoopback();
#endif
    if (!PrivateHost::allowed(remote) || PrivateHost::vpn(remote) || remote.isLoopback()) return false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
                || flags.testFlag(QNetworkInterface::IsLoopBack) || flags.testFlag(QNetworkInterface::IsPointToPoint)) continue;
        if (iface.type() != QNetworkInterface::Ethernet && iface.type() != QNetworkInterface::Wifi) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() <= 0
                    || remote == entry.ip() || remote == entry.broadcast()) continue;
            if (!local.isNull() && local != entry.ip()) continue;
            if (remote.isInSubnet(entry.ip(), entry.prefixLength())) return true;
        }
    }
    return false;
}

bool DeviceSessionWire::listenForOffers() {
    if (pairing_->devices().isEmpty()) return false;
    if (!server_.isListening() && !server_.listen(QHostAddress::AnyIPv4, 0)) return false;
    watchdog_.start();
    return true;
}

void DeviceSessionWire::stopListening() {
    server_.close();
    stop();
    watchdog_.stop();
}

bool DeviceSessionWire::validCaps(quint32 c) {
    return c && !(c & ~SessionPolicy::All) && (!(c & SessionPolicy::Pointer) || c == SessionPolicy::Pointer)
        && (!(c & SessionPolicy::Storage) || c == SessionPolicy::Storage)
        && (!(c & SessionPolicy::Audio) || c == SessionPolicy::Audio)
        && (!(c & SessionPolicy::WakeSetup) || c == SessionPolicy::WakeSetup)
        && (!(c & SessionPolicy::Lock) || c == SessionPolicy::Lock)
        && (!(c & SessionPolicy::ExtendedDisplay) || c == SessionPolicy::ExtendedDisplay)
        && (!(c & SessionPolicy::Control) || (c & SessionPolicy::Screen))
        && (!(c & SessionPolicy::Clipboard) || (c & SessionPolicy::Control));
}

bool DeviceSessionWire::connectToDevice(const QHostAddress &address, quint16 port,
                                       const QByteArray &peerPin, quint32 caps) {
    return connectImpl(address, port, peerPin, caps, false);
}

bool DeviceSessionWire::probeLockState(const QHostAddress &address, quint16 port, const QByteArray &peerPin) {
    return connectImpl(address, port, peerPin, 0, true);
}

bool DeviceSessionWire::connectImpl(const QHostAddress &address, quint16 port,
                                    const QByteArray &peerPin, quint32 caps, bool probe) {
    if (socket_ || !port || (!probe && !validCaps(caps)) || !onLan(address)
        || pairing_->verifiedPeer(peerPin).isEmpty()) return false;
    auto *socket = NearlineSecurity::newDirectSocket(this, peerPin);
    if (!socket) return false;
    offered_ = caps;
    lockProbe_ = probe;
    if (!attachSocket(socket, false)) { socket->deleteLater(); return false; }
    connect(socket, &QSslSocket::encrypted, this, &DeviceSessionWire::onEncrypted);
    socket->connectToHostEncrypted(address.toString(), port);
    watchdog_.start();
    return true;
}

bool DeviceSessionWire::attachSocket(QSslSocket *socket, bool incoming) {
    if (socket_ || !socket) return false;
    incoming_ = incoming;
    if (incoming) lockProbe_ = false;
    socket_ = socket;
    socket->setParent(this);
    socket->setReadBufferSize(maxMedia + 5);
    phase_ = WaitingTls;
    phaseAge_.start();
    connect(socket, &QSslSocket::readyRead, this, &DeviceSessionWire::onReadable);
    connect(socket, &QSslSocket::disconnected, this, &DeviceSessionWire::stop);
    connect(socket, &QSslSocket::errorOccurred, this, &DeviceSessionWire::stop);
    return true;
}

void DeviceSessionWire::onEncrypted() {
    if (!socket_ || !socket_->isEncrypted() || !onLan(socket_->peerAddress(), socket_->localAddress())
        || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())) { stop(); return; }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    peerPin_ = NearlineSecurity::fingerprint(socket_->peerCertificate());
    peerId_ = pairing_->verifiedPeer(peerPin_);
    if (peerId_.isEmpty()) { stop(); return; }
    identity_ = {"nearline-verified-local-pair", peerId_.toStdString(), peerPin_.toHex().toStdString()};
    policy_ = std::make_unique<Policy>(identity_.account, ownPin_.toHex().toStdString());
    phase_ = incoming_ ? AwaitOffer : AwaitAnswer;
    phaseAge_.restart();
    if (!incoming_) {
        const QJsonObject request = lockProbe_ ? QJsonObject{{"op", "lock-state"}}
                                              : QJsonObject{{"op", "offer"}, {"caps", int(offered_)}};
        if (!sendControl(request)) { stop(); return; }
    }
    onReadable();
}

bool DeviceSessionWire::samePeer() const {
    return socket_ && socket_->isEncrypted() && !peerId_.isEmpty()
        && pairing_->verifiedPeer(peerPin_) == peerId_;
}

bool DeviceSessionWire::sendRecord(char kind, const QByteArray &payload) {
    if (!samePeer() || payload.isEmpty() || payload.size() > (kind == 'F' ? maxMedia : maxControl)
        || socket_->bytesToWrite() > maxMedia) return false;
    QByteArray record(5, '\0');
    qToBigEndian<quint32>(payload.size(), reinterpret_cast<uchar *>(record.data()));
    record[4] = kind;
    record += payload;
    return socket_->write(record) == record.size();
}

bool DeviceSessionWire::sendControl(const QJsonObject &object) {
    return sendRecord('C', QJsonDocument(object).toJson(QJsonDocument::Compact));
}

void DeviceSessionWire::onReadable() {
    if (phase_ == WaitingTls) return;
    if (!samePeer()) { stop(); return; }
    // Read one bounded record at a time; partial frames stay in a capped buffer.
    while (socket_) {
        if (pending_.size() < 5) {
            const auto part = socket_->read(5 - pending_.size());
            if (part.isEmpty()) return;
            pending_ += part;
            if (pending_.size() < 5) return;
        }
        const char kind = pending_.at(4);
        const auto size = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(pending_.constData()));
        if (!size || (kind != 'C' && kind != 'F' && kind != 'A') || (kind == 'C' && size > maxControl)
                || (kind == 'A' && (incoming_ || phase_ != Active || granted_ != SessionPolicy::Audio || size > 16389))
                || size > maxMedia
                || (kind == 'F' && (incoming_ || phase_ != Active || !(granted_ & (SessionPolicy::Screen | SessionPolicy::ExtendedDisplay))))) {
            stop(); return;
        }
        const qsizetype remaining = qsizetype(size) + 5 - pending_.size();
        if (remaining > 0) {
            const auto part = socket_->read(remaining);
            if (part.isEmpty()) return;
            pending_ += part;
            if (pending_.size() < qsizetype(size) + 5) return;
        }
        const auto payload = pending_.mid(5);
        pending_.clear();
        if (!consume(kind, payload)) { stop(); return; }
    }
}

bool DeviceSessionWire::consume(char kind, const QByteArray &payload) {
    if (!samePeer()) return false;
    if (kind == 'A') {
        if (incoming_ || phase_ != Active || granted_ != SessionPolicy::Audio || payload.size() <= 5) return false;
        const int channels = quint8(payload.at(4));
        const auto rate = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(payload.constData()));
        if (rate < 8000 || rate > 192000 || (channels != 1 && channels != 2)
                || (payload.size() - 5) % (2 * channels)) return false;
        emit playbackReceived(payload.mid(5), int(rate), channels);
        return true;
    }
    if (kind == 'F') {
        if (incoming_ || phase_ != Active || !(granted_ & (SessionPolicy::Screen | SessionPolicy::ExtendedDisplay))) return false;
        emit frameReceived(payload);
        return true;
    }
    const auto doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) return false;
    const auto value = doc.object();
    const auto op = value.value("op").toString();
    if (op == "stop" && value.size() == 1) return false;
    if (phase_ == AwaitOffer && incoming_ && op == "lock-state" && value.size() == 1) {
        lockProbe_ = true;
        phase_ = ProbeDone;
        phaseAge_.restart();
        emit lockProbeRequested();
        return true;
    }
    if (phase_ == AwaitAnswer && !incoming_ && lockProbe_) {
        if (op != "lock-state-result" || value.size() != 2) return false;
        const auto state = NearlineDeviceLock::decode(value.value("state").toInt(-1));
        if (!state) return false;
        phase_ = ProbeDone;
        emit lockStateReceived(*state);
        stop();
        return true;
    }
    const quint32 caps = quint32(value.value("caps").toInt());
    const auto now = Policy::Clock::now();
    if (phase_ == AwaitOffer && op == "offer" && value.size() == 2 && validCaps(caps)
            && policy_->offer(identity_, caps, now)) {
        phase_ = AwaitApproval;
        offered_ = caps;
        emit incomingOffer(peerId_, caps);
        return true;
    }
    if (phase_ == AwaitAnswer && op == "allow" && value.size() == 2 && validCaps(caps)
            && (caps & offered_) == caps) {
        granted_ = caps;
        phase_ = Active;
        sessionAge_.start();
        emit sessionStarted(caps, false);
        return true;
    }
    if (phase_ == Active && granted_ == SessionPolicy::Storage && value.size() == 2 && value.value("value").isObject()) {
        if (incoming_ && op == "storage-request") {
            emit storageRequestReceived(value.value("value").toObject());
            return true;
        }
        if (!incoming_ && op == "storage-reply") {
            emit storageReplyReceived(value.value("value").toObject());
            return true;
        }
    }
    if (phase_ == Active && (granted_ & SessionPolicy::Clipboard)
            && op == "clipboard-text" && value.size() == 2 && value.value("text").isString()) {
        const auto text = value.value("text").toString();
        if (text.toUtf8().size() > 8192) return false;
        emit clipboardTextReceived(text);
        return true;
    }
    if (phase_ == Active && !incoming_ && granted_ == SessionPolicy::WakeSetup
            && op == "wake-setup" && value.size() == 2 && value.value("endpoint").isObject()) {
        emit wakeSetupReceived(value.value("endpoint").toObject());
        return true;
    }
    if (phase_ == Active && !incoming_ && granted_ == SessionPolicy::Lock
            && op == "lock-result" && value.size() == 2 && value.value("confirmed").isBool()) {
        emit lockResultReceived(value.value("confirmed").toBool());
        return true;
    }
    if (phase_ != Active || !incoming_ || op != "input" || value.size() != 4
        || !value.value("args").isObject() || !caps || (caps & (caps - 1)) || !(caps & (SessionPolicy::Control | SessionPolicy::Pointer)))
        return false;
    const auto raw = value.value("seq").toString();
    bool ok = false;
    const auto seq = raw.toULongLong(&ok);
    if (!ok || raw != QString::number(seq)
            || !policy_->authorize(identity_, static_cast<SessionPolicy::Capability>(caps), seq, now)) return false;
    if (!inputRate_.isValid() || inputRate_.elapsed() >= 1000) { inputRate_.start(); inputsPerSecond_ = 0; }
    if (++inputsPerSecond_ > 90) return false;
    emit inputReceived(caps, value.value("args").toObject());
    return true;
}

bool DeviceSessionWire::approveLocally(quint32 caps) {
    if (phase_ != AwaitApproval || !samePeer() || !validCaps(caps)
        || !policy_->approve(identity_, caps, Policy::Clock::now())) return false;
    if (!sendControl({{"op", "allow"}, {"caps", int(caps)}})) { stop(); return false; }
    granted_ = caps;
    phase_ = Active;
    sessionAge_.start();
    emit sessionStarted(caps, true);
    return true;
}

bool DeviceSessionWire::sendInput(quint32 capability, const QJsonObject &arguments) {
    if (phase_ != Active || incoming_ || !capability || (capability & (capability - 1))
            || !(capability & (SessionPolicy::Control | SessionPolicy::Pointer))
            || !(granted_ & capability) || sequence_ == std::numeric_limits<quint64>::max()) return false;
    return sendControl({{"op", "input"}, {"caps", int(capability)}, {"seq", QString::number(++sequence_)}, {"args", arguments}});
}

QHostAddress DeviceSessionWire::localEndpoint() const { return socket_ ? socket_->localAddress() : QHostAddress{}; }
QHostAddress DeviceSessionWire::peerEndpoint() const { return socket_ ? socket_->peerAddress() : QHostAddress{}; }
bool DeviceSessionWire::sendWakeSetup(const QJsonObject &endpoint) {
    return phase_ == Active && incoming_ && granted_ == SessionPolicy::WakeSetup
        && sendControl({{"op", "wake-setup"}, {"endpoint", endpoint}});
}
bool DeviceSessionWire::sendLockState(NearlineDeviceLock::State state) {
    if (phase_ != ProbeDone || !incoming_ || !lockProbe_ || !socket_) return false;
    if (!sendControl({{"op", "lock-state-result"}, {"state", int(state)}})) return false;
    socket_->disconnectFromHost(); // Flush the bounded TLS response before closing.
    return true;
}
bool DeviceSessionWire::sendLockResult(bool confirmed) {
    return phase_ == Active && incoming_ && granted_ == SessionPolicy::Lock
        && sendControl({{"op", "lock-result"}, {"confirmed", confirmed}});
}

bool DeviceSessionWire::sendStorageRequest(const QJsonObject &request) {
    return phase_ == Active && !incoming_ && granted_ == SessionPolicy::Storage
        && sendControl({{"op", "storage-request"}, {"value", request}});
}
bool DeviceSessionWire::sendStorageReply(const QJsonObject &reply) {
    return phase_ == Active && incoming_ && granted_ == SessionPolicy::Storage
        && sendControl({{"op", "storage-reply"}, {"value", reply}});
}
bool DeviceSessionWire::sendClipboardText(const QString &text) {
    return phase_ == Active && (granted_ & SessionPolicy::Clipboard) && text.toUtf8().size() <= 8192
        && sendControl({{"op", "clipboard-text"}, {"text", text}});
}
bool DeviceSessionWire::sendPlayback(const QByteArray &pcm, int rate, int channels) {
    if (phase_ != Active || !incoming_ || granted_ != SessionPolicy::Audio || !socket_
        || socket_->bytesToWrite() > 22000 || pcm.isEmpty() || pcm.size() > 16384
        || rate < 8000 || rate > 192000 || (channels != 1 && channels != 2) || pcm.size() % (2 * channels)) return false;
    QByteArray payload(5, char(0));
    qToBigEndian<quint32>(quint32(rate), reinterpret_cast<uchar *>(payload.data()));
    payload[4] = char(channels);
    payload += pcm;
    return sendRecord('A', payload);
}

bool DeviceSessionWire::sendFrame(const QByteArray &jpeg) {
    return phase_ == Active && incoming_ && (granted_ & (SessionPolicy::Screen | SessionPolicy::ExtendedDisplay)) && sendRecord('F', jpeg);
}

void DeviceSessionWire::stop() {
    if (phase_ == Idle) return;
    const bool wasProbe = lockProbe_, requestedProbe = wasProbe && !incoming_;
    phase_ = Idle;
    lockProbe_ = false;
    auto *socket = socket_.data();
    socket_.clear();
    if (socket) {
        QObject::disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        socket->deleteLater();
    }
    if (policy_) policy_->stop();
    policy_.reset();
    pending_.clear();
    peerPin_.clear();
    peerId_.clear();
    ownPin_.clear();
    sequence_ = 0;
    offered_ = granted_ = 0;
    sessionAge_.invalidate();
    inputRate_.invalidate();
    inputsPerSecond_ = 0;
    if (!server_.isListening()) watchdog_.stop();
    if (requestedProbe) emit lockProbeFinished();
    else if (!wasProbe) emit sessionStopped();
}
