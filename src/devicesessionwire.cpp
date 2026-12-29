#include "devicesessionwire.h"
#include "localpairing.h"
#include "peerhub.h"
#include "systemmicformat.h"

#include <QJsonDocument>
#include <QSslSocket>
#include <QSet>
#include <QUuid>
#include <QtEndian>
#include <limits>

using SessionPolicy = NearlineDeviceSession::Policy;

namespace {
bool scheduleEnvelope(const QJsonObject &plan) {
    const auto id = plan.value("id").toString();
    const auto uuid = QUuid(id);
    return plan.size() == 5 && !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id
        && plan.value("revision").toInteger() > 0
        && plan.value("revision").toInteger() <= 2147483647;
}
bool matchedReceipt(const QJsonObject &plan, const QJsonObject &ack) {
    static const QSet<QString> codes{"recorded", "unavailable", "denied", "expired",
        "stale", "conflict", "finished"};
    return ack.size() == 3 && ack.value("id") == plan.value("id")
        && ack.value("revision") == plan.value("revision")
        && codes.contains(ack.value("code").toString());
}
}


DeviceSessionWire::DeviceSessionWire(LocalPairing *pairing, PeerHub *hub, bool incomingEndpoint, QObject *parent)
    : QObject(parent), pairing_(pairing), hub_(hub), incomingEndpoint_(incomingEndpoint) {
    if (incomingEndpoint_) connect(hub_, &PeerHub::deviceSessionSocketReceived, this, &DeviceSessionWire::acceptNearby);
    connect(pairing_, &LocalPairing::changed, this, [this] {
        if (socket_ && phase_ != WaitingTls && !samePeer()) finish(Failure::PairingRemoved);
    });
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        if (!socket_) return;
        if (phase_ != WaitingTls && !samePeer()) finish(Failure::PairingRemoved);
        else if ((sessionAge_.isValid() && sessionAge_.elapsed() >= 2 * 60 * 60 * 1000)
                || (phase_ != Active && phaseAge_.elapsed() >= ((lockProbe_ || !outgoingSchedule_.isEmpty()) ? 3500 : 60000))
                || (phase_ == WaitingTls && phaseAge_.elapsed() >= 5000)) finish(Failure::TimedOut);
    });
}

DeviceSessionWire::~DeviceSessionWire() {
    // All socket signals are canceled before deleting child objects.
    if (socket_) QObject::disconnect(socket_, nullptr, this, nullptr);
}

bool DeviceSessionWire::listenForOffers() {
    if (!incomingEndpoint_ || !hub_->active() || pairing_->devices().isEmpty()) return false;
    listening_ = true;
    hub_->setDeviceSessionReady(true);
    return true;
}

void DeviceSessionWire::stopListening() {
    if (listening_) hub_->setDeviceSessionReady(false);
    listening_ = false;
    stop();
    watchdog_.stop();
}

bool DeviceSessionWire::writeControl(QSslSocket *socket, const QJsonObject &value) {
    const auto payload = QJsonDocument(value).toJson(QJsonDocument::Compact);
    if (!socket || !socket->isEncrypted() || payload.isEmpty() || payload.size() > maxControl) return false;
    QByteArray frame(5, '\0');
    qToBigEndian<quint32>(payload.size(), reinterpret_cast<uchar *>(frame.data()));
    frame[4] = 'C';
    frame += payload;
    return socket->write(frame) == frame.size();
}

void DeviceSessionWire::acceptNearby(const QString &id, QSslSocket *socket, const QJsonObject &hello) {
    const auto pin = NearlineSecurity::fingerprint(socket->peerCertificate());
    // Nearby authenticates the socket, but only a saved local pairing grants
    // eligibility to *ask*. No capability is approved by pairing alone.
    if (pairing_->verifiedPeer(pin) != id) return;
    const auto respond = [this, socket](const QJsonObject &reply) {
        socket->setParent(this);
        if (writeControl(socket, reply)) socket->disconnectFromHost();
        else { socket->abort(); socket->deleteLater(); }
    };
    if (!listening_ || !hub_->active()) {
        respond({{"op", "reject"}, {"reason", int(Failure::RemoteUnavailable)}});
        return;
    }
    const auto op = hello.value("op").toString();
    if (op == "lock-state" && hello.size() == 1) {
        // A passive status check must never occupy the approval/input session.
        const auto status = lockState_ ? lockState_() : NearlineDeviceLock::State::Unknown;
        respond({{"op", "lock-state-result"}, {"state", int(status)}});
        return;
    }
    if (op == "schedule-v1" && hello.size() == 2 && hello.value("plan").isObject()) {
        const auto plan = hello.value("plan").toObject();
        if (!scheduleEnvelope(plan) || QJsonDocument(plan).toJson(QJsonDocument::Compact).size() > 1024) {
            respond({{"op", "reject"}, {"reason", int(Failure::Protocol)}});
            return;
        }
        const auto ack = scheduleReceiver_ ? scheduleReceiver_(pin, plan) : QJsonObject{};
        if (!matchedReceipt(plan, ack)) {
            respond({{"op", "reject"}, {"reason", int(Failure::CapabilityUnavailable)}});
            return;
        }
        respond({{"op", "schedule-v1-result"}, {"ack", ack}});
        return;
    }
    const auto caps = quint32(hello.value("caps").toInt());
    if (op != "offer" || hello.size() != 2 || !validCaps(caps)) {
        respond({{"op", "reject"}, {"reason", int(Failure::Protocol)}});
        return;
    }
    auto *lane = caps == Policy::Audio ? playbackLane_.data()
                 : caps == Policy::SystemMic ? microphoneLane_.data()
                 : caps == Policy::Storage ? storageLane_.data() : nullptr;
    (lane ? lane : this)->acceptOffer(id, socket, hello);
}

void DeviceSessionWire::acceptOffer(const QString &id, QSslSocket *socket, const QJsonObject &hello) {
    // The listener has already checked pairing, readiness and the exact offer.
    Q_UNUSED(id)
    if (socket_) {
        socket->setParent(this);
        if (writeControl(socket, {{"op", "reject"}, {"reason", int(Failure::Busy)}})) {
            connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
            socket->disconnectFromHost();
            if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
        } else { socket->abort(); socket->deleteLater(); }
        return;
    }
    if (!attachSocket(socket, true)) return;
    if (playbackLane_ || microphoneLane_ || !incomingEndpoint_)
        socket->setProperty("nearlineDedicatedToolSocket", true);
    onEncrypted();
    if (socket_ && !consume('C', QJsonDocument(hello).toJson(QJsonDocument::Compact))) finish(Failure::Protocol);
}

bool DeviceSessionWire::validCaps(quint32 c) {
    return SessionPolicy::validCapabilities(c);
}

bool DeviceSessionWire::connectToDevice(const QString &id, const QByteArray &peerPin, quint32 caps) {
    return connectImpl(id, peerPin, caps, false);
}

bool DeviceSessionWire::probeLockState(const QString &id, const QByteArray &peerPin) {
    return connectImpl(id, peerPin, 0, true);
}

bool DeviceSessionWire::submitSchedule(const QString &id, const QByteArray &peerPin, const QJsonObject &plan) {
    if (!scheduleEnvelope(plan) || QJsonDocument(plan).toJson(QJsonDocument::Compact).size() > 1024) {
        failure_ = Failure::Protocol;
        return false;
    }
    return connectImpl(id, peerPin, 0, false, plan);
}

bool DeviceSessionWire::connectImpl(const QString &id, const QByteArray &peerPin, quint32 caps, bool probe,
                                    const QJsonObject &plan) {
    if (socket_) { failure_ = Failure::Busy; return false; }
    if (plan.isEmpty() && !probe && !validCaps(caps)) { failure_ = Failure::CapabilityUnavailable; return false; }
    if (id.isEmpty() || pairing_->verifiedPeer(peerPin) != id) { failure_ = Failure::Identity; return false; }
    PeerHub::NearbySessionFailure reason = PeerHub::NearbySessionFailure::NotReachable;
    const QJsonObject hello = !plan.isEmpty() ? QJsonObject{{"op", "schedule-v1"}, {"plan", plan}}
        : probe ? QJsonObject{{"op", "lock-state"}}
                                   : QJsonObject{{"op", "offer"}, {"caps", int(caps)}};
    auto *socket = hub_->openDeviceSessionSocket(id, peerPin, hello, reason);
    if (!socket) {
        using E = PeerHub::NearbySessionFailure;
        switch (reason) {
        case E::Identity: failure_ = Failure::Identity; break;
        case E::NotReachable: failure_ = Failure::NotReachable; break;
        case E::NotSupported: failure_ = Failure::UpdateBoth; break;
        case E::NotReady: failure_ = Failure::NotReady; break;
        case E::Ready: case E::Socket: failure_ = Failure::Socket; break;
        }
        return false;
    }
    offered_ = caps;
    lockProbe_ = probe;
    if (!attachSocket(socket, false)) { socket->deleteLater(); failure_ = Failure::Socket; return false; }
    outgoingSchedule_ = plan;
    connect(socket, &QSslSocket::encrypted, this, &DeviceSessionWire::onEncrypted);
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
    connect(socket, &QSslSocket::disconnected, this, [this, socket] {
        if (socket_ != socket) return;
        if (socket->bytesAvailable()) onReadable();
        if (socket_ == socket) finish(socket->property("nearlineTlsRejected").toBool() ? Failure::Tls
            : phase_ == Active ? Failure::ClosedAfterApproval : Failure::ClosedBeforeApproval);
    });
    connect(socket, &QSslSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError error) {
        if (socket_ != socket || error == QAbstractSocket::RemoteHostClosedError) return;
        if (error == QAbstractSocket::SslHandshakeFailedError || socket->property("nearlineTlsRejected").toBool())
            finish(Failure::Tls);
        else if (error == QAbstractSocket::SocketTimeoutError) finish(Failure::TimedOut);
        else if (error == QAbstractSocket::ConnectionRefusedError || error == QAbstractSocket::NetworkError
                 || error == QAbstractSocket::HostNotFoundError) finish(Failure::NotReachable);
        else finish(Failure::Socket);
    });
    failure_ = Failure::None;
    watchdog_.start();
    return true;
}

void DeviceSessionWire::onEncrypted() {
    if (!socket_ || !socket_->isEncrypted() || (!incoming_ && !socket_->property("nearlineTlsVerified").toBool())
        || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())) { finish(Failure::Tls); return; }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    peerPin_ = NearlineSecurity::fingerprint(socket_->peerCertificate());
    peerId_ = pairing_->verifiedPeer(peerPin_);
    if (peerId_.isEmpty()) { finish(Failure::Identity); return; }
    socket_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    identity_ = {"nearline-verified-local-pair", peerId_.toStdString(), peerPin_.toHex().toStdString()};
    policy_ = std::make_unique<Policy>(identity_.account, ownPin_.toHex().toStdString());
    phase_ = incoming_ ? AwaitOffer : AwaitAnswer;
    phaseAge_.restart();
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
    if (!samePeer()) { finish(Failure::PairingRemoved); return; }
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
        if (!size || (kind != 'C' && kind != 'F' && kind != 'A' && kind != 'M') || (kind == 'C' && size > maxControl)
                || (kind == 'M' && (!incoming_ || phase_ != Active || granted_ != SessionPolicy::SystemMic
                                      || size != NearlineSystemMic::PacketBytes))
                || (kind == 'A' && (incoming_ || phase_ != Active || granted_ != SessionPolicy::Audio || size > 16389))
                || size > maxMedia
                || (kind == 'F' && (incoming_ || phase_ != Active || !(granted_ & (SessionPolicy::Screen | SessionPolicy::ExtendedDisplay))))) {
            finish(Failure::Protocol); return;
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
        if (!consume(kind, payload)) { finish(Failure::Protocol); return; }
    }
}

bool DeviceSessionWire::consume(char kind, const QByteArray &payload) {
    if (!samePeer()) return false;
    if (kind == 'M') {
        if (!incoming_ || phase_ != Active || granted_ != SessionPolicy::SystemMic
            || !NearlineSystemMic::validPacket(payload)) return false;
        if (!micRate_.isValid() || micRate_.elapsed() >= 1000) {
            micRate_.restart();
            micFramesPerSecond_ = 0;
        }
        switch (NearlineSystemMic::packetRate(++micFramesPerSecond_)) {
        case NearlineSystemMic::PacketRate::Reject: return false;
        case NearlineSystemMic::PacketRate::Drop: return true;
        case NearlineSystemMic::PacketRate::Accept: break;
        }
        emit systemMicReceived(payload);
        return true;
    }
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
    if (op == "stop" && value.size() == 1 && phase_ == Active) { stop(); return true; }
    if (op == "reject" && value.size() == 2 && phase_ == AwaitAnswer && !incoming_) {
        const auto reason = static_cast<Failure>(value.value("reason").toInt(-1));
        switch (reason) {
        case Failure::RemoteUnavailable: case Failure::Busy: case Failure::Declined: case Failure::Backgrounded:
        case Failure::Protocol: case Failure::CapabilityUnavailable: case Failure::LockPermission:
        case Failure::NoExtendedDisplay: case Failure::PermissionNotConfigured: case Failure::PermissionDisabled:
        case Failure::PlatformPermission: case Failure::DisplaySelectionRequired: case Failure::SystemMicOutputRequired:
        case Failure::WindowsPlaybackNeedsUnlockedPc: case Failure::WindowsPlaybackNoOutput:
        case Failure::WindowsPlaybackCaptureFailed: case Failure::AndroidPlaybackPermission: case Failure::SharedAudioOutputConflict:
            finish(reason);
            return true;
        default: return false;
        }
    }
    if (phase_ == AwaitAnswer && !incoming_ && !outgoingSchedule_.isEmpty()) {
        if (op != "schedule-v1-result" || value.size() != 2 || !value.value("ack").isObject()) return false;
        const auto receipt = value.value("ack").toObject();
        if (!matchedReceipt(outgoingSchedule_, receipt)) return false;
        phase_ = ProbeDone;
        const auto verifiedTarget = peerPin_;
        emit scheduleReply(verifiedTarget, receipt);
        stop();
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
    if (phase_ == Active && granted_ == SessionPolicy::Shutdown) {
        if (incoming_ && op == "shutdown-request" && value.size() == 1
                && sessionAge_.elapsed() < 5000 && policy_->authorize(identity_, SessionPolicy::Shutdown, 1, now)) {
            sequence_ = 1;
            emit shutdownRequestReceived();
            return true;
        }
        if (!incoming_ && sequence_ == 1 && !shutdownResultHandled_
                && op == "shutdown-result" && value.size() == 2 && value.value("submitted").isBool()) {
            shutdownResultHandled_ = true;
            emit shutdownResultReceived(value.value("submitted").toBool());
            return true;
        }
        return false;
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
    if (!sendControl({{"op", "allow"}, {"caps", int(caps)}})) { finish(Failure::Send); return false; }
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
bool DeviceSessionWire::sendLockResult(bool confirmed) {
    return phase_ == Active && incoming_ && granted_ == SessionPolicy::Lock
        && sendControl({{"op", "lock-result"}, {"confirmed", confirmed}});
}

bool DeviceSessionWire::sendShutdownRequest() {
    if (phase_ != Active || incoming_ || granted_ != SessionPolicy::Shutdown || sequence_) return false;
    // Spend the request before sending. A broken connection must not allow retry
    // within this session or prompt the backend to resend automatically.
    sequence_ = 1;
    return sendControl({{"op", "shutdown-request"}});
}
bool DeviceSessionWire::sendShutdownResult(bool submitted) {
    if (phase_ != Active || !incoming_ || granted_ != SessionPolicy::Shutdown
            || sequence_ != 1 || shutdownResultHandled_) return false;
    shutdownResultHandled_ = true;
    return sendControl({{"op", "shutdown-result"}, {"submitted", submitted}});
}

void DeviceSessionWire::noteStorageProgress() {
    if (phase_ == Active && granted_ == SessionPolicy::Storage) sessionAge_.restart();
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

bool DeviceSessionWire::sendSystemMic(const QByteArray &pcm) {
    return phase_ == Active && !incoming_ && granted_ == SessionPolicy::SystemMic && socket_
        && socket_->bytesToWrite() <= NearlineSystemMic::QueueLimitBytes
        && NearlineSystemMic::validPacket(pcm) && sendRecord('M', pcm);
}

bool DeviceSessionWire::sendFrame(const QByteArray &jpeg) {
    return phase_ == Active && incoming_ && (granted_ & (SessionPolicy::Screen | SessionPolicy::ExtendedDisplay)) && sendRecord('F', jpeg);
}

void DeviceSessionWire::stop() { finish(Failure::None); }

void DeviceSessionWire::endVoluntarily() {
    if (phase_ == AwaitApproval && incoming_) { refuse(Failure::Declined); return; }
    if (phase_ == Active && sendControl({{"op", "stop"}})) { finish(Failure::None, true); return; }
    stop();
}

void DeviceSessionWire::refuse(Failure failure) {
    const bool sent = phase_ == AwaitApproval && incoming_
        && sendControl({{"op", "reject"}, {"reason", int(failure)}});
    finish(failure, sent);
}

void DeviceSessionWire::finish(Failure failure, bool graceful) {
    if (phase_ == Idle) return;
    failure_ = failure;
    finishedCapabilities_ = offered_;
    const bool wasProbe = lockProbe_, requestedProbe = wasProbe && !incoming_;
    const bool sendingSchedule = !outgoingSchedule_.isEmpty();
    outgoingSchedule_ = {};
    phase_ = Idle;
    lockProbe_ = false;
    auto *socket = socket_.data();
    socket_.clear();
    if (socket) {
        QObject::disconnect(socket, nullptr, this, nullptr);
        if (graceful) {
            socket->disconnectFromHost();
            if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
            else {
                connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
                QTimer::singleShot(2000, socket, [socket] { socket->abort(); socket->deleteLater(); });
            }
        } else { socket->abort(); socket->deleteLater(); }
    }
    if (policy_) policy_->stop();
    policy_.reset();
    pending_.clear();
    peerPin_.clear();
    peerId_.clear();
    ownPin_.clear();
    sequence_ = 0;
    shutdownResultHandled_ = false;
    offered_ = granted_ = 0;
    sessionAge_.invalidate();
    inputRate_.invalidate();
    micRate_.invalidate();
    micFramesPerSecond_ = 0;
    inputsPerSecond_ = 0;
    watchdog_.stop();
    if (sendingSchedule) emit scheduleSubmissionFinished();
    else if (requestedProbe) emit lockProbeFinished();
    else if (!wasProbe) emit sessionStopped();
}
