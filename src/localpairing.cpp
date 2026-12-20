#include <QSettings>
#include "trusteddeviceaccess.h"
#include "localpairing.h"
#include "peerhub.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslSocket>
#include <QStandardPaths>
#include <QtEndian>

namespace {
constexpr int frameLimit = 2048;
constexpr int pairLimit = 12;
constexpr int unpairedLimit = 48;
constexpr qint64 fileLimit = 128 * 1024;

QByteArray digest(const QByteArray &input) {
    return QCryptographicHash::hash(input, QCryptographicHash::Sha256);
}

QByteArray decode32(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    if (text.size() != 64) return {};
    const auto bytes = QByteArray::fromHex(text);
    return bytes.size() == 32 && bytes.toHex() == text ? bytes : QByteArray{};
}

QByteArray randomNonce() {
    QByteArray bytes(32, Qt::Uninitialized);
    for (qsizetype i = 0; i < bytes.size(); i += 4)
        qToBigEndian<quint32>(QRandomGenerator::system()->generate(), bytes.data() + i);
    return bytes;
}
}

LocalPairing::LocalPairing(QObject *parent) : QObject(parent) {
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
            if (selfType_ == "phone" && phase_ != Phase::Idle && s != Qt::ApplicationActive)
                clear(error(1103, tr("Pairing stopped because Nearline is no longer active.")));
        });
    }
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        if (phase_ == Phase::Idle) return;
        const bool waitUser = phase_ == Phase::Ready || phase_ == Phase::Show
            || phase_ == Phase::Enter || phase_ == Phase::PhoneApprove || phase_ == Phase::Done;
        auto limit = phase_ == Phase::Ready ? 120000 : waitUser ? 90000 : 10000;
#ifdef NEARLINE_PAIRING_SMOKE
        if (phase_ == Phase::PhoneApprove && testShortApprovalTimeout_) limit = 300;
#endif
        if (!age_.isValid() || age_.elapsed() >= limit)
            clear(error(1104, tr("Pairing expired. Start a new request.")));
    });
}

LocalPairing::~LocalPairing() {
    if (socket_) {
        QObject::disconnect(socket_, nullptr, this, nullptr);
        socket_->abort();
    }
}

QString LocalPairing::normalizedType(const QString &platform) {
    auto kind = platform.toLower();
    if (kind == "android" || kind == "phone" || kind == "mobile") return QStringLiteral("phone");
    if (kind == "windows" || kind == "pc" || kind == "desktop") return QStringLiteral("pc");
    return {};
}

bool LocalPairing::validId(const QString &id) {
    static const QRegularExpression allowed(QStringLiteral("^[a-zA-Z0-9._-]{1,80}$"));
    return allowed.match(id).hasMatch();
}

void LocalPairing::useNearby(PeerHub *hub) {
    hub_ = hub;
    if (!hub_) return;
    connect(hub, &PeerHub::localPairingSocketReceived, this, &LocalPairing::acceptNearby);
    connect(this, &LocalPairing::changed, hub, [this, hub] { hub->setOfflinePairingReady(phoneReady()); });
    connect(hub, &PeerHub::activeChanged, this, [this] { if (hub_ && !hub_->active()) cancel(); });
}

QString LocalPairing::error(int number, const QString &message) const {
    return QStringLiteral("%1 (NL-%2)").arg(message).arg(number);
}

void LocalPairing::acceptNearby(const QString &id, QSslSocket *socket, const QJsonObject &hello) {
    const auto route = routes_.value(id);
    if (phase_ != Phase::Ready || socket_ || route.type != "pc"
            || route.pin != NearlineSecurity::fingerprint(socket->peerCertificate())
            || pairs_.contains(id) || !rememberedPeer(route.pin).isEmpty()) return;
    peerId_ = id;
    attach(socket, true);
    encrypted();
    if (socket_ && !consume(hello)) clear(error(1120, tr("The phone rejected the pairing request.")));
}

void LocalPairing::setSelf(const QString &id, const QString &displayName, const QString &platform) {
    const auto name = displayName.trimmed();
    const auto type = normalizedType(platform);
    if (id == selfId_ && name == selfName_ && type == selfType_) return;
    if (phase_ != Phase::Idle) clear(error(1105, tr("Pairing canceled because this device changed.")));
    const bool reload = selfId_ != id;
    selfId_ = validId(id) ? id : QString{};
    selfName_ = name.size() <= 100 ? name : QString{};
    selfType_ = type;
    if (reload) load();
    emit candidatesChanged();
    emit changed();
}

void LocalPairing::setRoutes(const QVariantList &routes) {
    const auto previous = candidates();
    routes_.clear();
    for (const auto &candidate : routes) {
        const auto row = candidate.toMap();
        const auto id = row.value("id", row.value("device_id")).toString();
        const auto name = row.value("name", row.value("device_name")).toString().trimmed();
        const auto pin = row.value("fingerprint").toByteArray();
        const auto address = row.value("address").toString();
        const auto type = normalizedType(row.value("device_type").toString());
        const auto port = row.value("port").toInt();
        if (!validId(id) || id == selfId_ || name.isEmpty() || name.size() > 100 || pin.size() != 32
                || type.isEmpty() || !QHostAddress(address).toIPv4Address() || port < 0 || port > 65535) continue;
        routes_.insert(id, Route{id, name, type, address, pin, quint16(port)});
        if (routes_.size() >= 128) break;
    }
    if (previous != candidates()) emit candidatesChanged();
}

QString LocalPairing::rememberedPeer(const QByteArray &pin) const {
    if (pin.size() != 32) return {};
    for (auto it = pairs_.cbegin(); it != pairs_.cend(); ++it)
        if (!it->pending && it->pin == pin) return it.key();
    return {};
}

QString LocalPairing::verifiedPeer(const QByteArray &pin) const {
    const auto id = rememberedPeer(pin);
    const auto it = pairs_.constFind(id);
    return it != pairs_.cend() && !it->disabled ? id : QString{};
}

QString LocalPairing::label(const QString &name, const QString &type, const QString &suffix) {
    return QStringLiteral("%1 [%2 %3]").arg(name, type == "phone" ? tr("Phone") : tr("PC"), suffix);
}

QString LocalPairing::freeSuffix(const QString &id, const QHash<QString, Pair> &rows) {
    const auto bytes = digest(id.toUtf8());
    const auto start = qFromBigEndian<quint32>(bytes.constData()) % 10000;
    for (unsigned offset = 0; offset < 10000; ++offset) {
        const auto candidate = QStringLiteral("%1").arg((start + offset) % 10000, 4, 10, QLatin1Char('0'));
        bool used = false;
        for (const auto &row : rows) if (row.suffix == candidate) { used = true; break; }
        if (!used) return candidate;
    }
    return {};
}

QVariantList LocalPairing::knownDevices() const {
    QVariantList rows;
    auto ids = pairs_.keys();
    ids.sort();
    for (const auto &id : ids) {
        const auto &pair = pairs_[id];
        if (pair.pending) continue;
        rows.push_back(QVariantMap{{"device_id", id}, {"device_name", pair.name},
            {"device_type", pair.type}, {"fingerprint", pair.pin}, {"device_suffix", pair.suffix},
            {"device_nickname", pair.nickname}, {"device_disabled", pair.disabled},
            {"device_label", label(pair.nickname.isEmpty() ? pair.name : pair.nickname, pair.type, pair.suffix)}});
    }
    return rows;
}

QVariantList LocalPairing::devices() const {
    auto rows = knownDevices();
    rows.removeIf([](const QVariant &entry) {
        return entry.toMap().value("device_disabled").toBool();
    });
    return rows;
}

QVariantList LocalPairing::unpairedDevices() const {
    QVariantList rows;
    auto ids = unpaired_.keys();
    ids.sort();
    for (const auto &id : ids) {
        const auto row = unpaired_.value(id);
        rows.push_back(QVariantMap{{"device_id", id}, {"device_name", row.name},
            {"device_type", row.type}, {"device_suffix", row.suffix},
            {"device_nickname", row.nickname},
            {"device_label", label(row.nickname.isEmpty() ? row.name : row.nickname, row.type, row.suffix)}});
    }
    return rows;
}

bool LocalPairing::setPairingNickname(const QString &name) {
    const auto value = name.trimmed();
    if (selfType_ != "pc" || phase_ != Phase::Enter || value.size() > 60) return false;
    pairingNickname_ = value;
    return true;
}

bool LocalPairing::setDeviceNickname(const QString &id, const QString &name) {
    const auto value = name.trimmed();
    const auto it = pairs_.constFind(id);
    if (selfType_ != "pc" || it == pairs_.cend() || it->pending || value.size() > 60) return false;
    if (it->nickname == value) return true;
    auto next = pairs_;
    next[id].nickname = value;
    if (!persist(next)) return false;
    pairs_ = next;
    emit changed();
    return true;
}

bool LocalPairing::setDeviceDisabled(const QString &id, bool disabled) {
    const auto it = pairs_.constFind(id);
    if (selfType_ != "pc" || it == pairs_.cend() || it->pending) return false;
    if (it->disabled == disabled) return true;
    auto next = pairs_;
    next[id].disabled = disabled;
    if (!persist(next)) return false;
    pairs_ = next;
    emit changed();
    return true;
}

int LocalPairing::pairingTemplate() const {
    bool valid = false;
    const auto value = QSettings().value(QStringLiteral("linkedDevices/pairingTemplate"), 0).toUInt(&valid);
    return valid && !(value & ~NearlineDeviceAccess::Permissions) ? int(value) : 0;
}

bool LocalPairing::savePairingTemplate(int permissions) {
    if (permissions < 0 || (quint32(permissions) & ~NearlineDeviceAccess::Permissions)) return false;
    QSettings settings;
    settings.setValue(QStringLiteral("linkedDevices/pairingTemplate"), permissions);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

QVariantList LocalPairing::candidates() const {
    QVariantList rows;
    if (selfType_ != "pc") return rows;
    auto ids = routes_.keys();
    ids.sort();
    for (const auto &id : ids) {
        const auto &route = routes_[id];
        if (route.type != "phone" || !route.port || pairs_.contains(id) || !rememberedPeer(route.pin).isEmpty()) continue;
        rows.push_back(QVariantMap{{"id", id}, {"name", route.name}, {"device_type", route.type},
                                   {"online", true}, {"address", route.address}});
    }
    return rows;
}

bool LocalPairing::enablePhonePairing() {
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())
            && QGuiApplication::applicationState() != Qt::ApplicationActive) return false;
    if (phase_ != Phase::Idle || selfType_ != "phone" || selfId_.isEmpty() || selfName_.isEmpty()
            || pairs_.size() >= pairLimit) return false;
    if (!hub_ || !hub_->active() || NearlineSecurity::deviceFingerprint().size() != 32) {
        clear(error(1101, tr("Turn on Nearby before pairing.")));
        return false;
    }
    transition(Phase::Ready, "ready", tr("Ready to receive a request from your Nearby PC."));
    return true;
}

bool LocalPairing::begin(const QString &id) {
    if (phase_ != Phase::Idle || selfType_ != "pc" || selfId_.isEmpty() || selfName_.isEmpty()) return false;
    const auto route = routes_.value(id);
    if (pairs_.size() >= pairLimit || pairs_.contains(id) || !rememberedPeer(route.pin).isEmpty()
            || route.type != "phone" || !route.port) {
        clear(error(1102, tr("On the phone, open My Devices and turn on pairing mode.")));
        return false;
    }
    peerId_ = id;
    peerName_ = route.name;
    peerPin_ = route.pin;
    incoming_ = false;
    ownPin_ = NearlineSecurity::deviceFingerprint();
    nonce_ = randomNonce();
    const QJsonObject hello{{"op", "nearline-pair-hello"}, {"id", selfId_}, {"name", selfName_},
        {"commit", QString::fromLatin1(commitment(nonce_, true).toHex())}};
    int failure = 1110;
    auto *next = hub_ ? hub_->openNearbyPairingSocket(id, hello, failure) : nullptr;
    if (!next) {
        clear(error(failure, failure == 1111 ? tr("Could not start the Nearby connection.")
                                            : tr("No working Nearby route to the phone.")));
        return false;
    }
    attach(next, false);
    connect(next, &QSslSocket::encrypted, this, &LocalPairing::encrypted);
    return true;
}

void LocalPairing::attach(QSslSocket *socket, bool incoming) {
    socket_ = socket;
    incoming_ = incoming;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit * 2);
    connect(socket, &QSslSocket::readyRead, this, &LocalPairing::read);
    connect(socket, &QSslSocket::disconnected, this, [this] {
        if (!socket_) return;
        if (socket_->bytesAvailable()) read();
        if (socket_ && socket_->property("nearlineTlsRejected").toBool())
            clear(error(1113, tr("The encrypted Nearby connection could not be verified.")));
        else if (socket_) clear(error(1117, tr("The other device disconnected before pairing finished.")));
    });
    connect(socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError reason) {
        if (!socket_) return;
        if (reason == QAbstractSocket::RemoteHostClosedError) return; // Finish buffered frames first.
        if (reason == QAbstractSocket::ConnectionRefusedError)
            clear(error(1112, tr("The phone refused the Nearby connection.")));
        else if (reason == QAbstractSocket::SslHandshakeFailedError || socket_->property("nearlineTlsRejected").toBool())
            clear(error(1113, tr("The encrypted Nearby connection could not be verified.")));
        else if (reason == QAbstractSocket::SocketTimeoutError)
            clear(error(1114, tr("The Nearby connection timed out.")));
        else if (reason == QAbstractSocket::NetworkError || reason == QAbstractSocket::HostNotFoundError)
            clear(error(1115, tr("The phone could not be reached on Nearby.")));
        else clear(error(1116, tr("The Nearby connection failed.")));
    });
    transition(Phase::Tls, "connecting", tr("Opening a secure local connection…"));
}

void LocalPairing::encrypted() {
    if (!socket_ || !socket_->isEncrypted()
            || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())) {
        clear(error(1118, tr("The other device could not be authenticated on this network."))); return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    const auto actual = NearlineSecurity::fingerprint(socket_->peerCertificate());
    if (ownPin_.size() != 32 || actual.size() != 32 || actual == ownPin_
            || (!incoming_ && actual != peerPin_)) {
        clear(error(1119, tr("The other device’s identity did not match."))); return;
    }
    peerPin_ = actual;
    if (incoming_) {
        nonce_ = randomNonce();
        transition(Phase::Hello, "connecting", tr("Verifying pairing request…"));
    } else transition(Phase::Commit, "connecting", tr("Waiting for the phone…"));
    read();
}

bool LocalPairing::matchIncoming(const QString &id, const QString &name) const {
    const auto route = routes_.value(id);
    return validId(id) && id == peerId_ && id != selfId_ && !name.trimmed().isEmpty() && name.size() <= 100
        && route.type == "pc" && route.pin == peerPin_ && socket_
        && !pairs_.contains(id)
        && rememberedPeer(peerPin_).isEmpty() && pairs_.size() < pairLimit;
}

QByteArray LocalPairing::commitment(const QByteArray &nonce, bool pc) const {
    return digest(QByteArrayLiteral("org.nearline.device-pair.commit.v1/") + (pc ? 'C' : 'P')
               + (incoming_ ? peerPin_ : ownPin_) + (incoming_ ? ownPin_ : peerPin_) + nonce);
}

QString LocalPairing::shortCode() const {
    const auto value = digest(QByteArrayLiteral("org.nearline.device-pair.numeric.v1/")
                           + (incoming_ ? peerPin_ : ownPin_) + (incoming_ ? ownPin_ : peerPin_)
                           + (incoming_ ? peerNonce_ : nonce_) + (incoming_ ? nonce_ : peerNonce_));
    return QStringLiteral("%1").arg(qFromBigEndian<quint64>(value.constData()) % 1000000, 6, 10, QLatin1Char('0'));
}

bool LocalPairing::send(const QJsonObject &msg) {
    if (!socket_ || !socket_->isEncrypted() || socket_->bytesToWrite() > frameLimit * 2) return false;
    auto bytes = QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n';
    return bytes.size() <= frameLimit && socket_->write(bytes) == bytes.size();
}

void LocalPairing::read() {
    if (!socket_ || phase_ == Phase::Tls) return;
    buffer_ += socket_->readAll();
    while (socket_) {
        const auto end = buffer_.indexOf('\n');
        if (end < 0 && buffer_.size() <= frameLimit) return;
        if (end < 1 || end >= frameLimit) break;
        const auto msg = QJsonDocument::fromJson(buffer_.left(end));
        buffer_.remove(0, end + 1);
        if (!msg.isObject() || !consume(msg.object())) break;
    }
    if (socket_) clear(error(1121, tr("The pairing request did not match this device.")));
}

bool LocalPairing::consume(const QJsonObject &msg) {
    const auto op = msg.value("op").toString();
    if (phase_ == Phase::Commit && !incoming_ && op == "unavailable" && msg.size() == 1) {
        clear(error(1126, tr("The phone is not ready. Enable pairing from My Devices on the phone.")));
        return true;
    }
    if (phase_ == Phase::Hello && op == "nearline-pair-hello" && msg.size() == 4) {
        const auto id = msg.value("id").toString();
        const auto name = msg.value("name").toString();
        peerCommit_ = decode32(msg.value("commit"));
        if (peerCommit_.isEmpty() || !matchIncoming(id, name)) return false;
        peerId_ = id;
        peerName_ = name;
        phase_ = Phase::PcReveal;
        return send({{"op", "commit"}, {"id", selfId_}, {"name", selfName_},
                     {"commit", QString::fromLatin1(commitment(nonce_, false).toHex())}});
    }
    if (phase_ == Phase::Commit && op == "commit" && msg.size() == 4
            && msg.value("id").toString() == peerId_) {
        const auto name = msg.value("name").toString().trimmed();
        if (name.isEmpty() || name.size() > 100) return false;
        peerName_ = name;
        peerCommit_ = decode32(msg.value("commit"));
        if (peerCommit_.isEmpty()) return false;
        phase_ = Phase::PhoneReveal;
        return send({{"op", "reveal"}, {"nonce", QString::fromLatin1(nonce_.toHex())}});
    }
    if ((phase_ == Phase::PcReveal || phase_ == Phase::PhoneReveal) && op == "reveal" && msg.size() == 2) {
        peerNonce_ = decode32(msg.value("nonce"));
        if (peerNonce_.isEmpty() || commitment(peerNonce_, incoming_) != peerCommit_) return false;
        expectedCode_ = shortCode();
        if (incoming_) {
            if (!send({{"op", "reveal"}, {"nonce", QString::fromLatin1(nonce_.toHex())}})) return false;
            visibleCode_ = expectedCode_;
            transition(Phase::Show, "showCode", tr("Enter this code on the PC. Then confirm pairing here."));
        } else transition(Phase::Enter, "enterCode", tr("Enter the six-digit code shown on the phone."));
        return true;
    }
    if (phase_ == Phase::Show && op == "pc-permissions-saved" && msg.size() == 1) {
        transition(Phase::PhoneApprove, "confirmPhone",
                   tr("Approve only if you entered this code yourself and the PC says it matched."));
        return true;
    }
    if (phase_ == Phase::Done && !incoming_ && op == "phone-permissions-saved" && msg.size() == 1) {
        if (!remember()) { clear(error(1127, tr("Could not save this device on the PC."))); return true; }
        if (!send({{"op", "pc-saved"}})) { clear(error(1128, tr("Could not confirm the save to the phone."))); return true; }
        transition(Phase::Receipt, "waitingForPhone", tr("Waiting for the phone to save the pairing…"));
        return true;
    }
    if (phase_ == Phase::Done && incoming_ && op == "pc-saved" && msg.size() == 1) {
        if (!remember()) { clear(error(1129, tr("Could not save this device on the phone."))); return true; }
        if (!send({{"op", "phone-saved"}})) { clear(error(1130, tr("Could not confirm the save to the PC."))); return true; }
        clear(tr("Device paired."), true, true);
        return true;
    }
    if (phase_ == Phase::Receipt && !incoming_ && op == "phone-saved" && msg.size() == 1) {
        clear(tr("Device paired."), true, true);
        return true;
    }
    return false;
}

bool LocalPairing::confirm(const QString &input, int permissions) {
    if (phase_ != Phase::Enter || permissions < 0 || (quint32(permissions) & ~NearlineDeviceAccess::Permissions)) return false;
    if (input != expectedCode_) {
        if (++attempts_ >= 3) clear(error(1122, tr("Too many incorrect codes. Start a new request.")));
        else { message_ = error(1123, tr("That code did not match. Check the phone.")); emit changed(); }
        return false;
    }
    pendingPermissions_ = permissions;
    expectedCode_.clear();
    if (!send({{"op", "pc-permissions-saved"}})) { clear(error(1124, tr("Could not confirm pairing on the phone."))); return false; }
    transition(Phase::Done, "waitingForPhone", tr("The code matched. Approve on the phone to finish."));
    return true;
}

bool LocalPairing::approvePhone(int permissions) {
    if (phase_ != Phase::PhoneApprove || !incoming_ || permissions < 0
            || (quint32(permissions) & ~NearlineDeviceAccess::Permissions)) return false;
    pendingPermissions_ = permissions;
    if (!send({{"op", "phone-permissions-saved"}})) { clear(error(1125, tr("Could not confirm pairing on the PC."))); return false; }
    visibleCode_.clear();
    transition(Phase::Done, "waitingForPc", tr("Finishing pairing…"));
    return true;
}

void LocalPairing::cancel() { clear(tr("Pairing canceled.")); }

void LocalPairing::transition(Phase phase, const QString &state, const QString &message) {
    phase_ = phase;
    state_ = state;
    message_ = message;
    age_.start();
    watchdog_.start();
    emit changed();
}

void LocalPairing::clear(const QString &message, bool paired, bool graceful) {
    auto resultMessage = message;
    if (paired && savedDuringHandshake_) {
        auto next = pairs_;
        next[peerId_].pending = false;
        if (persist(next)) {
            pairs_ = next;
            emit candidatesChanged();
        } else {
            paired = false;
            resultMessage = error(incoming_ ? 1129 : 1127, tr("Could not finalize the saved pairing."));
        }
    }
    if (socket_) {
        auto *socket = socket_.data();
        socket_.clear();
        QObject::disconnect(socket, nullptr, this, nullptr);
        if (graceful) {
            socket->flush();
            socket->disconnectFromHost();
            if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
            else {
                connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
                QTimer::singleShot(2000, socket, [socket] { socket->abort(); socket->deleteLater(); });
            }
        } else { socket->abort(); socket->deleteLater(); }
    }
    if (!paired && savedDuringHandshake_) {
        pairs_.remove(peerId_);
        if (!persist(pairs_)) {
            // Do not continue granting access in this process after failed rollback.
            qWarning("Could not roll back an interrupted local pairing on disk");
        }
        emit candidatesChanged();
    }
    savedDuringHandshake_ = false;
    pendingPermissions_ = -1;
    const auto completedId = paired ? peerId_ : QString{};
    if (!completedId.isEmpty()) unpaired_.remove(completedId);
    phase_ = Phase::Idle;
    state_ = paired ? QStringLiteral("paired") : QStringLiteral("idle");
    message_ = resultMessage;
    visibleCode_.clear();
    expectedCode_.clear();
    peerName_.clear(); peerId_.clear(); pairingNickname_.clear(); peerPin_.clear(); ownPin_.clear();
    nonce_.clear(); peerNonce_.clear(); peerCommit_.clear(); buffer_.clear();
    attempts_ = 0;
    watchdog_.stop();
    emit changed();
    if (!completedId.isEmpty()) emit linkEstablished(completedId);
}

bool LocalPairing::remember() {
    if (pendingPermissions_ < 0 || !validId(peerId_) || peerId_ == selfId_ || peerPin_.size() != 32
            || pairs_.contains(peerId_) || !rememberedPeer(peerPin_).isEmpty() || pairs_.size() >= pairLimit) return false;
    auto next = pairs_;
    next.insert(peerId_, {peerName_, incoming_ ? QStringLiteral("pc") : QStringLiteral("phone"), peerPin_, freeSuffix(peerId_, pairs_), pendingPermissions_, true, randomNonce(), incoming_ ? QString{} : pairingNickname_, false});
    if (!persist(next)) return false;
    pairs_ = next;
    savedDuringHandshake_ = true;
    return true;
}

int LocalPairing::pairingPermissions(const QString &id) const {
    const auto it = pairs_.constFind(id);
    return it == pairs_.cend() || it->pending ? -1 : it->permissions;
}

QByteArray LocalPairing::pairingScope(const QString &id) const {
    const auto it = pairs_.constFind(id);
    return it == pairs_.cend() || it->pending ? QByteArray{} : it->scope;
}

bool LocalPairing::unpair(const QString &id) {
    const auto row = pairs_.constFind(id);
    if (row == pairs_.cend() || row->pending) return false;
    auto next = pairs_;
    next.remove(id);
    auto archive = unpaired_;
    // Never block revocation: bound history, retaining the current record.
    if (!archive.contains(id) && archive.size() >= unpairedLimit)
        archive.erase(archive.begin());
    archive.insert(id, {row->name, row->type, row->suffix, row->nickname});
    if (!persist(next, &archive)) {
        message_ = error(1131, tr("Could not unpair the device."));
        emit changed();
        return false;
    }
    pairs_ = std::move(next);
    unpaired_ = std::move(archive);
    emit candidatesChanged();
    emit changed();
    return true;
}

bool LocalPairing::forget(const QString &id) {
    if (pairs_.contains(id) || !unpaired_.contains(id)) return false;
    auto archive = unpaired_;
    archive.remove(id);
    if (!persist(pairs_, &archive)) {
        message_ = error(1131, tr("Could not forget the unpaired device."));
        emit changed();
        return false;
    }
    unpaired_ = std::move(archive);
    emit changed();
    return true;
}

QString LocalPairing::diskPath() const {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty() || selfId_.isEmpty() ? QString{} : QDir(base).filePath(QStringLiteral("local-paired-devices-v1.json"));
}

bool LocalPairing::persist(const QHash<QString, Pair> &rows, const QHash<QString, Unpaired> *archive) const {
    const auto path = diskPath();
    const auto pin = NearlineSecurity::deviceFingerprint();
    if (path.isEmpty() || pin.size() != 32 || !QDir().mkpath(QFileInfo(path).path())) return false;
    QJsonArray list;
    for (auto it = rows.cbegin(); it != rows.cend(); ++it)
        list.append(QJsonObject{{"id", it.key()}, {"name", it->name}, {"type", it->type},
                                 {"pin", QString::fromLatin1(it->pin.toHex())}, {"suffix", it->suffix}, {"permissions", it->permissions}, {"pending", it->pending}, {"scope", QString::fromLatin1(it->scope.toHex())},
                                 {"nickname", it->nickname}, {"disabled", it->disabled}});
    QJsonArray history;
    const auto &finished = archive ? *archive : unpaired_;
    for (auto it = finished.cbegin(); it != finished.cend(); ++it) {
        // Save display metadata only: no old key, fingerprint, or permissions.
        const auto paired = rows.constFind(it.key());
        if (paired != rows.cend() && !paired->pending) continue;
        history.append(QJsonObject{{"id", it.key()}, {"name", it->name}, {"type", it->type},
                                 {"suffix", it->suffix}, {"nickname", it->nickname}});
    }
    const auto bytes = QJsonDocument(QJsonObject{{"self", selfId_}, {"pin", QString::fromLatin1(pin.toHex())},
                                                   {"devices", list}, {"unpaired", history}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return bytes.size() <= fileLimit && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

void LocalPairing::load() {
    pairs_.clear();
    unpaired_.clear();
    QFile file(diskPath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > fileLimit) return;
    const auto root = QJsonDocument::fromJson(file.read(fileLimit + 1)).object();
    const auto pin = decode32(root.value("pin"));
    if (root.value("self").toString() != selfId_ || pin.isEmpty() || pin != NearlineSecurity::deviceFingerprint()) return;
    for (const auto &v : root.value("devices").toArray()) {
        const auto o = v.toObject();
        if (o.value("pending").toBool()) continue;
        const auto id = o.value("id").toString();
        const auto name = o.value("name").toString();
        const auto type = normalizedType(o.value("type").toString());
        const auto peerPin = decode32(o.value("pin"));
        if (!validId(id) || id == selfId_ || name.isEmpty() || name.size() > 100 || type.isEmpty()
                || peerPin.isEmpty() || peerPin == pin || pairs_.contains(id) || !rememberedPeer(peerPin).isEmpty()) continue;
        auto suffix = o.value("suffix").toString();
        static const QRegularExpression digits(QStringLiteral("^[0-9]{4}$"));
        bool duplicate = false;
        for (const auto &row : pairs_) if (row.suffix == suffix) { duplicate = true; break; }
        if (duplicate || !digits.match(suffix).hasMatch()) suffix = freeSuffix(id, pairs_);
        auto permissions = o.value("permissions").toInt(-1);
        if (permissions < 0 || (quint32(permissions) & ~NearlineDeviceAccess::Permissions)) permissions = -1;
        const auto scopeField = o.value("scope");
        const auto scope = decode32(scopeField);
        // Missing scope denotes a legacy pairing. Reject corrupt scoped rows
        // rather than falling back to an older permission namespace.
        if (!scopeField.isUndefined() && (!scopeField.isString()
                || (scope.isEmpty() && !scopeField.toString().isEmpty()))) continue;
        const auto nickname = o.value("nickname").toString().trimmed();
        pairs_.insert(id, {name, type, peerPin, suffix, permissions, false, scope,
                           nickname.size() <= 60 ? nickname : QString{}, o.value("disabled").toBool()});
        if (pairs_.size() >= pairLimit) break;
    }
    static const QRegularExpression historyDigits(QStringLiteral("^[0-9]{4}$"));
    for (const auto &value : root.value("unpaired").toArray()) {
        const auto row = value.toObject();
        const auto id = row.value("id").toString();
        const auto name = row.value("name").toString();
        const auto type = normalizedType(row.value("type").toString());
        const auto suffix = row.value("suffix").toString();
        const auto nickname = row.value("nickname").toString().trimmed();
        if (!validId(id) || id == selfId_ || name.isEmpty() || name.size() > 100 || type.isEmpty()
                || !historyDigits.match(suffix).hasMatch() || nickname.size() > 60 || pairs_.contains(id))
            continue;
        unpaired_.insert(id, {name, type, suffix, nickname});
        if (unpaired_.size() >= unpairedLimit) break;
    }

}
