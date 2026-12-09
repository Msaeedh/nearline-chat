#include "localpairing.h"

#include "privatehost.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslSocket>
#include <QStandardPaths>
#include <QtEndian>

namespace {
constexpr int frameLimit = 2048;
constexpr int pairLimit = 12;
constexpr qint64 fileLimit = 32768;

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
    NearlineSecurity::configureDirectServer(server_, this);
    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
            if (selfType_ == "phone" && phase_ != Phase::Idle && s != Qt::ApplicationActive)
                clear(tr("Pairing stopped because Nearline is no longer active."));
        });
    }
    server_.setMaxPendingConnections(3);
    connect(&server_, &QSslServer::pendingConnectionAvailable, this, [this] {
        while (server_.hasPendingConnections()) {
            auto *next = qobject_cast<QSslSocket *>(server_.nextPendingConnection());
            if (!next) continue;
            if (phase_ != Phase::Ready || socket_ || !onLan(next->peerAddress(), next->localAddress())
                    || !NearlineSecurity::validLocalCertificate(next->peerCertificate())) {
                next->abort();
                next->deleteLater();
                continue;
            }
            attach(next, true);
            server_.close();
            encrypted();
        }
    });
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, [this] {
        if (phase_ == Phase::Idle) return;
        const bool waitUser = phase_ == Phase::Ready || phase_ == Phase::Show
            || phase_ == Phase::Enter || phase_ == Phase::PhoneApprove || phase_ == Phase::Done;
        if (!age_.isValid() || age_.elapsed() >= (waitUser ? 90000 : 10000))
            clear(tr("Pairing expired. Start a new request."));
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

bool LocalPairing::onLan(const QHostAddress &remote, const QHostAddress &local) {
#ifdef NEARLINE_PAIRING_LOOPBACK_FIXTURE
    // Linked only into the isolated two-process smoke harness; never the app.
    if (remote.isLoopback()) return local.isNull() || local.isLoopback();
#endif
    if (!PrivateHost::allowed(remote) || PrivateHost::vpn(remote) || remote.isLoopback()) return false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
                || flags.testFlag(QNetworkInterface::IsLoopBack) || flags.testFlag(QNetworkInterface::IsPointToPoint)) continue;
        if (iface.type() != QNetworkInterface::Ethernet && iface.type() != QNetworkInterface::Wifi) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() < 1
                    || remote == entry.ip() || remote == entry.broadcast()) continue;
            if (!local.isNull() && local != entry.ip()) continue;
            if (remote.isInSubnet(entry.ip(), entry.prefixLength())) return true;
        }
    }
    return false;
}

void LocalPairing::setSelf(const QString &id, const QString &displayName, const QString &platform) {
    const auto name = displayName.trimmed();
    const auto type = normalizedType(platform);
    if (id == selfId_ && name == selfName_ && type == selfType_) return;
    if (phase_ != Phase::Idle) clear(tr("Pairing canceled because this device changed."));
    const bool reload = selfId_ != id;
    selfId_ = validId(id) ? id : QString{};
    selfName_ = name.size() <= 100 ? name : QString{};
    selfType_ = type;
    if (reload) load();
    emit changed();
}

void LocalPairing::setRoutes(const QVariantList &routes) {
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
}

QString LocalPairing::verifiedPeer(const QByteArray &pin) const {
    if (pin.size() != 32) return {};
    for (auto it = pairs_.cbegin(); it != pairs_.cend(); ++it)
        if (it->pin == pin) return it.key();
    return {};
}

QVariantList LocalPairing::devices() const {
    QVariantList rows;
    for (auto it = pairs_.cbegin(); it != pairs_.cend(); ++it)
        rows.push_back(QVariantMap{{"device_id", it.key()}, {"device_name", it->name},
            {"device_type", it->type}, {"fingerprint", it->pin}});
    return rows;
}

bool LocalPairing::enablePhonePairing() {
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())
            && QGuiApplication::applicationState() != Qt::ApplicationActive) return false;
    if (phase_ != Phase::Idle || selfType_ != "phone" || selfId_.isEmpty() || selfName_.isEmpty()
            || pairs_.size() >= pairLimit) return false;
    if (NearlineSecurity::deviceFingerprint().size() != 32 || !server_.listen(QHostAddress::AnyIPv4, 0)) {
        clear(tr("Could not open a local pairing listener."));
        return false;
    }
    transition(Phase::Ready, "ready", tr("Ready to receive a request from your Nearby PC."));
    return true;
}

bool LocalPairing::begin(const QString &id) {
    if (phase_ != Phase::Idle || selfType_ != "pc" || selfId_.isEmpty() || selfName_.isEmpty()) return false;
    const auto route = routes_.value(id);
    const QHostAddress address(route.address);
    if (pairs_.size() >= pairLimit || pairs_.contains(id) || !verifiedPeer(route.pin).isEmpty()
            || route.type != "phone" || route.name != selfName_ || !route.port || !onLan(address, {})) {
        clear(tr("Open Pair with PC on the phone and confirm both devices are Nearby and have the same name."));
        return false;
    }
    peerId_ = id;
    peerName_ = route.name;
    peerPin_ = route.pin;
    auto *next = NearlineSecurity::newDirectSocket(this, route.pin);
    if (!next) { clear(tr("Could not start secure local pairing.")); return false; }
    attach(next, false);
    connect(next, &QSslSocket::encrypted, this, &LocalPairing::encrypted);
    next->connectToHostEncrypted(route.address, route.port);
    return true;
}

void LocalPairing::attach(QSslSocket *socket, bool incoming) {
    socket_ = socket;
    incoming_ = incoming;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit * 2);
    connect(socket, &QSslSocket::readyRead, this, &LocalPairing::read);
    connect(socket, &QSslSocket::disconnected, this, [this] {
        if (socket_) clear(tr("The other device disconnected before pairing finished."));
    });
    connect(socket, &QSslSocket::errorOccurred, this, [this] {
        if (socket_) clear(tr("Could not keep a secure connection to the other device."));
    });
    transition(Phase::Tls, "connecting", tr("Opening a secure local connection…"));
}

void LocalPairing::encrypted() {
    if (!socket_ || !socket_->isEncrypted() || !onLan(socket_->peerAddress(), socket_->localAddress())
            || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())) {
        clear(tr("The other device could not be authenticated on this network.")); return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    const auto actual = NearlineSecurity::fingerprint(socket_->peerCertificate());
    if (ownPin_.size() != 32 || actual.size() != 32 || actual == ownPin_
            || (!incoming_ && actual != peerPin_)) {
        clear(tr("The other device’s identity did not match.")); return;
    }
    peerPin_ = actual;
    nonce_ = randomNonce();
    if (incoming_) transition(Phase::Hello, "connecting", tr("Verifying pairing request…"));
    else {
        transition(Phase::Commit, "connecting", tr("Waiting for the phone…"));
        if (!send({{"op", "nearline-pair-hello"}, {"id", selfId_}, {"name", selfName_},
                   {"commit", QString::fromLatin1(commitment(nonce_, true).toHex())}})) {
            clear(tr("Could not send the pairing request.")); return;
        }
    }
    read();
}

bool LocalPairing::matchIncoming(const QString &id, const QString &name) const {
    const auto route = routes_.value(id);
    return validId(id) && id != selfId_ && name == selfName_ && route.name == name
        && route.type == "pc" && route.pin == peerPin_ && socket_
        && QHostAddress(route.address) == socket_->peerAddress() && !pairs_.contains(id)
        && verifiedPeer(peerPin_).isEmpty() && pairs_.size() < pairLimit;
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
    if (socket_) clear(tr("The pairing request did not match this device."));
}

bool LocalPairing::consume(const QJsonObject &msg) {
    const auto op = msg.value("op").toString();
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
            && msg.value("id").toString() == peerId_ && msg.value("name").toString() == selfName_) {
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
    if (phase_ == Phase::Show && op == "pc-confirmed" && msg.size() == 1) {
        transition(Phase::PhoneApprove, "confirmPhone",
                   tr("Approve only if you entered this code yourself and the PC says it matched."));
        return true;
    }
    if (phase_ == Phase::Done && !incoming_ && op == "phone-approved" && msg.size() == 1) {
        if (!remember() || !send({{"op", "pc-saved"}})) return false;
        transition(Phase::Receipt, "waitingForPhone", tr("Waiting for the phone to save the pairing…"));
        return true;
    }
    if (phase_ == Phase::Done && incoming_ && op == "pc-saved" && msg.size() == 1) {
        if (!remember() || !send({{"op", "phone-saved"}})) return false;
        clear(tr("Device paired."), true, true);
        return true;
    }
    if (phase_ == Phase::Receipt && !incoming_ && op == "phone-saved" && msg.size() == 1) {
        clear(tr("Device paired."), true, true);
        return true;
    }
    return false;
}

bool LocalPairing::confirm(const QString &input) {
    if (phase_ != Phase::Enter) return false;
    if (input != expectedCode_) {
        if (++attempts_ >= 3) clear(tr("Too many incorrect codes. Start a new request."));
        else { message_ = tr("That code did not match. Check the phone."); emit changed(); }
        return false;
    }
    expectedCode_.clear();
    if (!send({{"op", "pc-confirmed"}})) { clear(tr("Could not confirm pairing on the phone.")); return false; }
    transition(Phase::Done, "waitingForPhone", tr("The code matched. Approve on the phone to finish."));
    return true;
}

bool LocalPairing::approvePhone() {
    if (phase_ != Phase::PhoneApprove || !incoming_) return false;
    if (!send({{"op", "phone-approved"}})) { clear(tr("Could not confirm pairing on the PC.")); return false; }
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
    server_.close();
    phase_ = Phase::Idle;
    state_ = paired ? QStringLiteral("paired") : QStringLiteral("idle");
    message_ = message;
    visibleCode_.clear();
    expectedCode_.clear();
    peerName_.clear(); peerId_.clear(); peerPin_.clear(); ownPin_.clear();
    nonce_.clear(); peerNonce_.clear(); peerCommit_.clear(); buffer_.clear();
    attempts_ = 0;
    watchdog_.stop();
    emit changed();
}

bool LocalPairing::remember() {
    if (!validId(peerId_) || peerId_ == selfId_ || peerPin_.size() != 32
            || pairs_.contains(peerId_) || !verifiedPeer(peerPin_).isEmpty() || pairs_.size() >= pairLimit) return false;
    auto next = pairs_;
    next.insert(peerId_, {peerName_, incoming_ ? QStringLiteral("pc") : QStringLiteral("phone"), peerPin_});
    if (!persist(next)) return false;
    pairs_ = next;
    return true;
}

bool LocalPairing::forget(const QString &id) {
    if (!pairs_.contains(id)) return false;
    auto next = pairs_;
    next.remove(id);
    if (!persist(next)) return false;
    pairs_ = next;
    emit changed();
    return true;
}

QString LocalPairing::diskPath() const {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return base.isEmpty() || selfId_.isEmpty() ? QString{} : QDir(base).filePath(QStringLiteral("local-paired-devices-v1.json"));
}

bool LocalPairing::persist(const QHash<QString, Pair> &rows) const {
    const auto path = diskPath();
    const auto pin = NearlineSecurity::deviceFingerprint();
    if (path.isEmpty() || pin.size() != 32 || !QDir().mkpath(QFileInfo(path).path())) return false;
    QJsonArray list;
    for (auto it = rows.cbegin(); it != rows.cend(); ++it)
        list.append(QJsonObject{{"id", it.key()}, {"name", it->name}, {"type", it->type},
                                 {"pin", QString::fromLatin1(it->pin.toHex())}});
    const auto bytes = QJsonDocument(QJsonObject{{"self", selfId_}, {"pin", QString::fromLatin1(pin.toHex())},
                                                   {"devices", list}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return bytes.size() <= fileLimit && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

void LocalPairing::load() {
    pairs_.clear();
    QFile file(diskPath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > fileLimit) return;
    const auto root = QJsonDocument::fromJson(file.read(fileLimit + 1)).object();
    const auto pin = decode32(root.value("pin"));
    if (root.value("self").toString() != selfId_ || pin.isEmpty() || pin != NearlineSecurity::deviceFingerprint()) return;
    for (const auto &v : root.value("devices").toArray()) {
        const auto o = v.toObject();
        const auto id = o.value("id").toString();
        const auto name = o.value("name").toString();
        const auto type = normalizedType(o.value("type").toString());
        const auto peerPin = decode32(o.value("pin"));
        if (!validId(id) || id == selfId_ || name.isEmpty() || name.size() > 100 || type.isEmpty()
                || peerPin.isEmpty() || peerPin == pin || pairs_.contains(id) || !verifiedPeer(peerPin).isEmpty()) continue;
        pairs_.insert(id, {name, type, peerPin});
        if (pairs_.size() >= pairLimit) break;
    }
}
