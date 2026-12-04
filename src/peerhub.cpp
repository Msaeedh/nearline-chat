#include "peerhub.h"
#include "privatehost.h"
#include "sharedavatar.h"
#include <QCryptographicHash>
#include <utility>
#include "attachmentpayload.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSettings>
#include <QUuid>
#include <algorithm>
#include <utility>
#include <memory>

namespace {
constexpr int kMaxDiscovery = 512;
constexpr qsizetype kMaxTextFrame = 8192;
constexpr qsizetype kMaxFrame = NearlineAttachment::maxEncoded + 8192;
constexpr int kMaxInbound = 2;
constexpr int kMaxActiveAttachments = 1;
constexpr int kAttachmentTimeoutMs = 120000;
constexpr qsizetype kMaxAttachmentHistory = NearlineAttachment::maxEncoded; // QString actually uses two bytes per code unit

constexpr int kMaxTextBytes = 3072;
constexpr int kMaxName = 40;
constexpr int kMaxPeers = 48;
constexpr int kMaxHistory = 120;
constexpr int kMaxSocketsPerDirection = 16;
constexpr int kSocketTimeoutMs = 5000;
constexpr auto kProtocol = "nearline/1";

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool isId(const QString &value) { return value.size() == 36 && !QUuid(value).isNull(); }
QString cleanName(const QString &text, bool allowFallback = true) {
    QString name;
    for (const QChar ch : text.simplified().left(kMaxName)) {
        const auto cat = ch.category();
        if (cat == QChar::Other_Control || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph
            || (cat == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d))
            continue;
        name += ch;
    }
    if (!name.isEmpty() && name.back().isHighSurrogate()) name.chop(1);
    name = name.trimmed();
    // Reject a blank or invisible-only profile, including pasted combining
    // marks and joiners. Keep normal Unicode letters and emoji in real names.
    const auto codepoints = name.toUcs4();
    const auto visible = std::any_of(codepoints.cbegin(), codepoints.cend(), [](char32_t cp) {
        const auto category = QChar::category(cp);
        return QChar::isLetterOrNumber(cp) || QChar::isPunct(cp) || QChar::isSymbol(cp)
            || category == QChar::Other_PrivateUse;
    });
    return visible ? name : allowFallback ? QStringLiteral("Nearby user") : QString();
}
bool validText(const QString &text) {
    if (text.trimmed().isEmpty() || text.toUtf8().size() > kMaxTextBytes)
        return false;
    for (const QChar ch : text) {
        const auto category = ch.category();
        if ((category == QChar::Other_Control && ch != '\n' && ch != '\t')
            || (category == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d))
            return false;
    }
    return true;
}
bool localAddress(const QHostAddress &address) {
    if (address.protocol() != QAbstractSocket::IPv4Protocol || address == QHostAddress::AnyIPv4
        || address == QHostAddress::Broadcast || address.isMulticast()) return false;
    if (address.isLoopback()) return true;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || !iface.isValid()) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && entry.prefixLength() > 0
                && address.isInSubnet(entry.ip(), entry.prefixLength())) return true;
        }
    }
    return false;
}
QByteArray frame(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
}
QJsonObject decode(const QByteArray &bytes, qsizetype maximum = kMaxTextFrame) {
    if (bytes.isEmpty() || bytes.size() > maximum) return {};
    const auto doc = QJsonDocument::fromJson(bytes);
    return doc.isObject() ? doc.object() : QJsonObject{};
}
enum class FrameStatus { Pending, Ready, Invalid };
FrameStatus readFrame(QTcpSocket *socket, QByteArray &pending, qsizetype maximum) {
    const auto offset = pending.size();
    pending.append(socket->read(maximum + 2 - offset));
    const auto newline = pending.indexOf('\n', offset);
    if (newline >= 0)
        return newline > maximum || newline + 1 != pending.size() ? FrameStatus::Invalid : FrameStatus::Ready;
    return pending.size() > maximum ? FrameStatus::Invalid : FrameStatus::Pending;
}
bool validAttachment(const QVariantMap &row) {
    const auto kind = row.value("kind").toString();
    const auto name = row.value("name").toString();
    if (kind == "voice") {
        if (!NearlineAttachment::validVoiceName(name)) return false;
    } else if (kind != "file" || !NearlineAttachment::validName(name)) {
        return false;
    }
    const auto data = row.value("data").toString();
    if (kind == "file") return NearlineAttachment::decodedSize(data) > 0;
    return NearlineAttachment::voiceContainerMatches(name,
        NearlineAttachment::decode(data, NearlineAttachment::maxVoiceBytes));
}
}

PeerHub::PeerHub(QObject *parent) : PeerHub(DiscoveryOptions{}, parent) {}

PeerHub::PeerHub(DiscoveryOptions options, QObject *parent)
    : QObject(parent), options_(std::move(options)),
      history_(options_.savePreferences && options_.saveHistory ? QStringLiteral("nearby-v1") : QString()),
      id_(history_.ownId()) {
    clock_.start();
    displayName_ = options_.savePreferences
        ? normalizedDisplayName(QSettings().value("discovery/displayName").toString())
        : QString();
    const auto savedPeers = history_.savedPeers(kMaxPeers);
    for (auto it = savedPeers.cbegin(); it != savedPeers.cend(); ++it) {
        auto &peer = peers_[it.key()];
        peer.name = cleanName(it.value());
        peer.messages = history_.load(it.key());
    }
    server_.setMaxPendingConnections(kMaxSocketsPerDirection);
    connect(&server_, &QTcpServer::newConnection, this, &PeerHub::receiveConnections);
    connect(&discovery_, &QUdpSocket::readyRead, this, &PeerHub::receiveDiscovery);
    connect(&heartbeat_, &QTimer::timeout, this, [this] {
        expirePeers();
        broadcast();
    });
    heartbeat_.start(options_.heartbeatMs);
    QTimer::singleShot(0, this, &PeerHub::refresh);
}

void PeerHub::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    notice_.clear();
    if (active_) {
        heartbeat_.start(options_.heartbeatMs);
        refresh();
    } else {
        heartbeat_.stop();
        server_.close();
        while (server_.hasPendingConnections()) {
            auto *socket = server_.nextPendingConnection();
            if (socket) socket->deleteLater();
        }
        discovery_.close();
        const auto sockets = findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly);
        for (auto *socket : sockets) {
            socket->abort();
            socket->deleteLater();
        }
        for (auto &peer : peers_) {
            peer.online = false;
            peer.sources.clear();
        }
        emit peersChanged();
        emit statusTextChanged();
    }
    emit activeChanged();
}

bool PeerHub::listen() {
    if (!active_) return false;
    const bool loopback = !options_.loopbackTargets.isEmpty();
    const auto address = loopback ? QHostAddress::LocalHost : QHostAddress::AnyIPv4;
    if (!server_.isListening() && !server_.listen(address, 0)) return false;
    if (discovery_.state() != QAbstractSocket::BoundState) {
        const auto flags = loopback ? QUdpSocket::DontShareAddress
                                    : QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint;
        if (!discovery_.bind(address, options_.bindPort, flags)) return false;
    }
    return true;
}

void PeerHub::refresh() {
    if (!active_) return;
    if (!listen()) {
        setNotice(tr("Could not start nearby discovery. Check your firewall or try Refresh."));
        return;
    }
    notice_.clear();
    expirePeers();
    broadcast();
    emit statusTextChanged();
}

QString PeerHub::normalizedDisplayName(const QString &name) const {
    return cleanName(name, false);
}

void PeerHub::setDisplayName(const QString &name) {
    const auto next = normalizedDisplayName(name);
    if (next.isEmpty() || displayName_ == next) return;
    displayName_ = next;
    if (options_.savePreferences) QSettings().setValue("discovery/displayName", displayName_);
    emit displayNameChanged();
    broadcast();
}

void PeerHub::setLocalTransferPort(quint16 port) {
    localTransferPort_ = port;
    broadcast();
}
QPair<QHostAddress, quint16> PeerHub::localTransferRoute(const QString &peerId) const {
    const auto it = peers_.constFind(peerId);
    if (!active_ || it == peers_.cend() || !it->online || !localAddress(it->address)
        || (!it->address.isLoopback() && !PrivateHost::allowed(it->address))) return {};
    return {it->address, it->transferPort};
}
bool PeerHub::localTransferPeer(const QString &peerId, const QHostAddress &source) const {
    const auto it = peers_.constFind(peerId);
    return active_ && it != peers_.cend() && it->online && it->sources.contains(source) && localAddress(source)
        && (source.isLoopback() || PrivateHost::allowed(source));
}
bool PeerHub::localTransferAvailable(const QString &peerId) const {
    return localTransferRoute(peerId).second != 0;
}
void PeerHub::recordStreamedFile(const QString &peerId, const QString &transferId, const QString &name,
                                 const QString &localCopy, bool outgoing) {
    QVariantMap payload{{QStringLiteral("kind"), QStringLiteral("file")}, {QStringLiteral("name"), name}};
    const QFileInfo file(localCopy);
    if (!localCopy.isEmpty() && file.isAbsolute() && file.isFile()) {
        payload.insert(QStringLiteral("localCopy"), localCopy);
        if (outgoing) {
            payload.insert(QStringLiteral("localSourceLength"), file.size());
            payload.insert(QStringLiteral("localSourceModified"), file.lastModified().toMSecsSinceEpoch());
        }
    }
    recordMessage(peerId, transferId, payload, outgoing,
                  outgoing ? QStringLiteral("sent") : QStringLiteral("received"));
}

QVariantList PeerHub::peers() const {
    QStringList ids = peers_.keys();
    std::sort(ids.begin(), ids.end(), [&](const QString &a, const QString &b) {
        const auto &left = peers_[a], &right = peers_[b];
        if (left.online != right.online) return left.online > right.online;
        const int compare = QString::localeAwareCompare(left.name, right.name);
        return compare == 0 ? a < b : compare < 0;
    });
    QVariantList result;
    result.reserve(ids.size());
    for (const auto &id : ids) {
        const auto &peer = peers_[id];
        result.push_back(QVariantMap{{"id", id}, {"name",peer.name}, {"online",peer.online}, {"hasPhoto", !peer.avatarHash.isEmpty()}});
    }
    return result;
}

QVariantList PeerHub::messages() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QVariantList{} : it->messages;
}

bool PeerHub::deleteSelectedChat() {
    auto it = peers_.find(selected_);
    if (it == peers_.end() || (options_.savePreferences && options_.saveHistory && !history_.clear(selected_))) return false;
    for (const auto &row : std::as_const(it->messages)) removeAttachmentBytes(row);
    it->messages.clear();
    emit messagesChanged();
    return true;
}

QString PeerHub::selectedPeerName() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QString{} : it->name;
}

QString PeerHub::statusText() const {
    if (!active_) return tr("Local discovery is paused.");
    if (!notice_.isEmpty()) return notice_;
    if (!server_.isListening() || discovery_.state() != QAbstractSocket::BoundState)
        return tr("Starting nearby discovery…");
    const auto it = peers_.constFind(selected_);
    if (it != peers_.cend())
        return it->online ? tr("Direct chat · Local network") : tr("This person is offline.");
    int online = 0;
    for (const auto &peer : peers_) if (peer.online) ++online;
    return online == 0 ? tr("Looking for people on this network…")
                       : tr("%n nearby peer(s) online", nullptr, online);
}

void PeerHub::setNotice(const QString &notice) {
    if (notice_ == notice) return;
    notice_ = notice;
    emit statusTextChanged();
}

void PeerHub::selectPeer(const QString &id) {
    if ((!id.isEmpty() && !peers_.contains(id)) || id == selected_) return;
    selected_ = id;
    notice_.clear();
    emit selectedPeerChanged();
    emit messagesChanged();
    emit statusTextChanged();
}

void PeerHub::broadcast() {
    if (!active_ || displayName_.isEmpty()) return;
    if (!server_.isListening() || discovery_.state() != QAbstractSocket::BoundState) return;
    const auto stamp = QJsonDocument(QJsonObject{{"protocol", kProtocol}, {"id", id_},
                        {"name", displayName_}, {"port", server_.serverPort()}, {"attachments", true}, {"largeFiles", true}, {"fileStreamPort", localTransferPort_}, {"avatarVersion", QString::fromLatin1(sharedAvatarHash_)}}).toJson(QJsonDocument::Compact);
    if (stamp.size() > kMaxDiscovery) return;
    if (!options_.loopbackTargets.isEmpty()) {
        for (quint16 port : options_.loopbackTargets) {
            if (port) discovery_.writeDatagram(stamp, QHostAddress::LocalHost, port);
        }
        return;
    }
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::CanBroadcast)
            || (flags & QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.broadcast().isNull()) continue;
            QNetworkDatagram packet(stamp, entry.broadcast(), options_.bindPort);
            packet.setSender(entry.ip(), options_.bindPort);
            packet.setInterfaceIndex(iface.index());
            discovery_.writeDatagram(packet);
        }
    }
    // A limited broadcast works on platforms that do not honor source/interface
    // pinning on datagrams, and lets two copies on one OS find one another.
    discovery_.writeDatagram(stamp, QHostAddress::Broadcast, options_.bindPort);
#ifdef Q_OS_LINUX
    discovery_.writeDatagram(stamp, QHostAddress("127.255.255.255"), options_.bindPort);
#endif
}

void PeerHub::receiveDiscovery() {
    if (!active_) return;
    // Limit this event-loop turn so malformed bursts cannot freeze the UI.
    int handled = 0;
    bool changed = false;
    bool selectionChanged = false;
    while (discovery_.hasPendingDatagrams() && handled++ < 64) {
        if (discovery_.pendingDatagramSize() > kMaxDiscovery) {
            discovery_.receiveDatagram(1);
            continue;
        }
        const auto packet = discovery_.receiveDatagram(kMaxDiscovery);
        if (!localAddress(packet.senderAddress())) continue;
        const auto json = decode(packet.data());
        if (json.value("protocol").toString() != kProtocol) continue;
        const auto candidate = json.value("id").toString();
        const int port = json.value("port").toInt();
        const auto name = cleanName(json.value("name").toString());
        if (!isId(candidate) || candidate == id_ || port <= 0 || port > 65535) continue;
        auto found = peers_.find(candidate);
        if (found == peers_.end()) {
            if (peers_.size() >= kMaxPeers) {
                auto oldest = peers_.end();
                for (auto it = peers_.begin(); it != peers_.end(); ++it) {
                    if (!it->online && it.key() != selected_
                        && (oldest == peers_.end() || it->seen < oldest->seen)) oldest = it;
                }
                if (oldest == peers_.end()) continue;
                for (const auto &row : oldest->messages) removeAttachmentBytes(row);
                peers_.erase(oldest);
            }
            found = peers_.insert(candidate, Peer{});
            found->messages = history_.load(candidate);
        } else if (found->online && found->address != packet.senderAddress()
                   && clock_.elapsed() - found->seen < options_.heartbeatMs) {
            // Keep a stable outgoing route, while accepting announced alternate routes.
            if (found->sources.size() < 8) found->sources.insert(packet.senderAddress());
            continue;
        }
        const bool becameOnline = !found->online;
        const int advertised = json.value("fileStreamPort").toInt();
        const quint16 transferPort = advertised > 0 && advertised <= 65535 ? quint16(advertised) : 0;
        const auto avatarVersion = json.value("avatarVersion").toString().toLatin1();
        const auto announcedPhoto = avatarVersion.size() == 32
            && QByteArray::fromHex(avatarVersion).size() == 16 ? avatarVersion : QByteArray();
        const bool changedPeer = found->avatarHash != announcedPhoto || becameOnline || found->name != name || found->transferPort != transferPort;
        if (changedPeer) {
            changed = true;
            if (candidate == selected_) selectionChanged = true;
        }
        if (!found->online) found->sources.clear();
        if (found->sources.size() < 8) found->sources.insert(packet.senderAddress());
        found->name = name;
        found->address = packet.senderAddress();
        found->port = quint16(port);
        found->online = true;
        found->canAttach = json.value("attachments").toBool();
        found->largeFiles = json.value("largeFiles").toBool();
        found->transferPort = transferPort;
        found->avatarHash = announcedPhoto;
        found->seen = clock_.elapsed();
        if (becameOnline) emit peerPresenceChanged(name, true);
    }
    if (changed) {
        emit peersChanged();
        emit statusTextChanged();
    }
    if (selectionChanged) emit selectedPeerChanged();
    if (discovery_.hasPendingDatagrams()) QTimer::singleShot(0, this, &PeerHub::receiveDiscovery);
}

void PeerHub::expirePeers() {
    bool changed = false;
    for (auto &peer : peers_) {
        if (peer.online && clock_.elapsed() - peer.seen >= options_.expiryMs) {
            peer.online = false;
            changed = true;
            emit peerPresenceChanged(peer.name, false);
        }
    }
    if (changed) {
        emit peersChanged();
        emit statusTextChanged();
    }
}

void PeerHub::removeAttachmentBytes(const QVariant &entry) {
    attachmentHistoryBytes_ -= entry.toMap().value("data").toString().size();
}

void PeerHub::pruneAttachments() {
    while (attachmentHistoryBytes_ > kMaxAttachmentHistory) {
        quint64 oldestSequence = 0;
        QString from;
        qsizetype index = -1;
        for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
            for (qsizetype i = 0; i < it->messages.size(); ++i) {
                const auto row = it->messages.at(i).toMap();
                const auto seq = row.value("_sequence").toULongLong();
                if (row.value("data").toString().isEmpty() || (oldestSequence && seq >= oldestSequence)) continue;
                oldestSequence = seq;
                from = it.key();
                index = i;
            }
        }
        if (index < 0) break;
        auto &old = peers_[from].messages[index];
        auto row = old.toMap();
        removeAttachmentBytes(old);
        row.remove("data");
        old = row;
        if (selected_ == from) emit messagesChanged();
    }
}

bool PeerHub::recordMessage(const QString &peerId, const QString &messageId, const QVariantMap &payload,
                            bool outgoing, const QString &delivery) {
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return false;
    for (const auto &entry : it->messages) {
        const auto message = entry.toMap();
        if (message.value("messageId").toString() == messageId
            && message.value("outgoing").toBool() == outgoing) return true;
    }
    if (it->messages.size() >= kMaxHistory) {
        removeAttachmentBytes(it->messages.front());
        it->messages.removeFirst();
    }
    auto row = payload;
    row["outgoing"] = outgoing;
    row["peerId"] = peerId;
    row["messageId"] = messageId;
    row["delivery"] = delivery;
    row["time"] = QDateTime::currentDateTime().toString("HH:mm");
    row["_sequence"] = ++sequence_;
    attachmentHistoryBytes_ += row.value("data").toString().size();
    history_.archive(peerId, row);
    it->messages.push_back(row);
    history_.save(peerId, it->name, it->messages);
    if (!outgoing) emit incomingMessage(it->name, payload.value("kind").toString());
    pruneAttachments();
    if (selected_ == peerId) emit messagesChanged();
    return true;
}

void PeerHub::updateDelivery(const QString &peerId, const QString &messageId, const QString &delivery) {
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return;
    for (auto &entry : it->messages) {
        auto row = entry.toMap();
        if (row.value("outgoing").toBool() && row.value("messageId").toString() == messageId) {
            row["delivery"] = delivery;
            entry = row;
            history_.save(peerId, it->name, it->messages);
            if (delivery == QStringLiteral("failed")) emit deliveryFailed(it->name);
            if (selected_ == peerId) emit messagesChanged();
            break;
        }
    }
}

void PeerHub::setSharedProfilePhoto(QByteArray jpeg) {
    sharedAvatar_ = std::move(jpeg);
    sharedAvatarHash_ = sharedAvatar_.isEmpty() ? QByteArray()
        : QCryptographicHash::hash(sharedAvatar_, QCryptographicHash::Sha256).first(16).toHex();
    broadcast();
}

void PeerHub::requestProfilePhoto(const QString &peerId) {
    const auto peer = peers_.constFind(peerId);
    if (avatarRequests_.contains(peerId)) return;
    if (avatarRequests_.size() >= 3 || !active_ || peer == peers_.cend() || !peer->online
        || peer->avatarHash.isEmpty() || !localAddress(peer->address)) {
        emit profilePhotoReady(peerId, {});
        return;
    }
    avatarRequests_.insert(peerId);
    auto *socket = new QTcpSocket(this);
    socket->setReadBufferSize(SharedAvatar::maxEncoded + 1024);
    const auto messageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto finish = [this, socket, peerId](const QUrl &photo) {
        if (!avatarRequests_.remove(peerId)) return;
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        emit profilePhotoReady(peerId, photo);
    };
    QObject::connect(socket, &QTcpSocket::connected, this, [this, socket, peerId, messageId] {
        socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type", "avatar-request"},
            {"from", id_}, {"to", peerId}, {"messageId", messageId}}));
    });
    QObject::connect(socket, &QTcpSocket::readyRead, this,
        [this, socket, peerId, messageId, finish, pending = QByteArray{}]() mutable {
        const auto state = readFrame(socket, pending, SharedAvatar::maxEncoded + 1023);
        if (state == FrameStatus::Pending) return;
        if (state != FrameStatus::Ready) { finish({}); return; }
        const auto avatar = decode(pending.chopped(1), SharedAvatar::maxEncoded + 1023);
        if (avatar.value("protocol").toString() != kProtocol || avatar.value("type").toString() != "avatar-response"
            || avatar.value("from").toString() != peerId || avatar.value("to").toString() != id_
            || avatar.value("messageId").toString() != messageId) { finish({}); return; }
        const auto jpeg = SharedAvatar::decode(avatar.value("image").toString());
        const auto peer = peers_.constFind(peerId);
        if (peer == peers_.cend() || peer->avatarHash.isEmpty()
            || QCryptographicHash::hash(jpeg, QCryptographicHash::Sha256).first(16).toHex() != peer->avatarHash) {
            finish({});
            return;
        }
        finish(SharedAvatar::url(jpeg));
    });
    QObject::connect(socket, &QTcpSocket::disconnected, this, [finish] { finish({}); });
    QObject::connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish({}); });
    QTimer::singleShot(4500, socket, [finish] { finish({}); });
    socket->connectToHost(peer->address, peer->port);
}

void PeerHub::receiveConnections() {
    while (server_.hasPendingConnections()) {
        auto *socket = server_.nextPendingConnection();
        if (!socket) continue;
        if (!active_ || activeInbound_ >= kMaxInbound || !localAddress(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++activeInbound_;
        socket->setParent(this);
        socket->setReadBufferSize(64 * 1024);
        connect(socket, &QObject::destroyed, this, [this] { --activeInbound_; });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(kAttachmentTimeoutMs, socket, [socket] {
            socket->abort();
            socket->deleteLater();
        });
        auto receive = [this, socket, pending = QByteArray{}, done = false]() mutable {
            if (done || !active_) return;
            const auto result = readFrame(socket, pending, kMaxFrame);
            if (result == FrameStatus::Pending) return;
            done = true;
            const auto json = result == FrameStatus::Ready ? decode(pending.chopped(1), kMaxFrame) : QJsonObject{};
            pending.clear();
            const auto peerId = json.value("from").toString();
            const auto messageId = json.value("messageId").toString();
            const auto type = json.value("type").toString();
            const auto peer = peers_.constFind(peerId);
            const bool envelopeValid = json.value("protocol").toString() == kProtocol
                && json.value("to").toString() == id_ && isId(messageId)
                && peer != peers_.cend() && peer->online && peer->sources.contains(socket->peerAddress());
            if (envelopeValid && type == "avatar-request") {
                socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type", "avatar-response"},
                    {"from", id_}, {"to", peerId}, {"messageId", messageId},
                    {"image", QString::fromLatin1(sharedAvatar_.toBase64())}}));
                socket->disconnectFromHost();
                return;
            }
            QVariantMap payload;
            if (envelopeValid && type == "message" && validText(json.value("text").toString()))
                payload = {{"kind", "text"}, {"text", json.value("text").toString()}};
            else if (envelopeValid && type == "attachment") {
                const QVariantMap candidate{{"kind", json.value("kind").toString()}, {"name", json.value("name").toString()},
                                            {"data", json.value("data").toString()}};
                if (validAttachment(candidate)) payload = candidate;
            }
            if (payload.isEmpty() || !recordMessage(peerId, messageId, payload, false, "received")) {
                socket->abort();
                socket->deleteLater();
                return;
            }
            socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type","ack"},
                           {"from", id_}, {"to", peerId}, {"messageId", messageId}}));
            socket->disconnectFromHost();
            if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
        };
        connect(socket, &QTcpSocket::readyRead, this, receive);
        if (socket->bytesAvailable()) QMetaObject::invokeMethod(socket, "readyRead", Qt::QueuedConnection);
    }
}

bool PeerHub::send(const QString &message) {
    const auto text = message.trimmed();
    if (!validText(text)) {
        setNotice(tr("Enter a non-empty plain-text message under 3 KB."));
        return false;
    }
    return sendPacket({{"kind", "text"}, {"text",text}});
}

bool PeerHub::sendPayload(const QVariantMap &payload) {
    const QVariantMap safe{{"kind", payload.value("kind").toString()}, {"name", payload.value("name").toString()},
                           {"data", payload.value("data").toString()}};
    if (!validAttachment(safe)) {
        setNotice(tr("Choose a file up to 50 MB or a voice note up to 5 MiB."));
        return false;
    }
    return sendPacket(safe);
}

bool PeerHub::sendPacket(const QVariantMap &payload) {
    const bool attachment = payload.value("kind").toString() != "text";
    const QString peerId = selected_;
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->online) {
        setNotice(tr("That person is offline. Wait for them to reappear."));
        return false;
    }
    if (attachment && !peer->canAttach) {
        setNotice(tr("That person needs a newer Nearline version to receive attachments."));
        return false;
    }
    if (attachment && !peer->largeFiles
        && payload.value("data").toString().size() >= NearlineAttachment::maxEncodedFor(NearlineAttachment::relayInlineBytes)
        && !NearlineAttachment::decodedSize(payload.value("data").toString(), NearlineAttachment::relayInlineBytes)) {
        setNotice(tr("This person needs to update Nearline to receive files larger than 5 MiB."));
        return false;
    }
    if (activeOutbound_ >= kMaxSocketsPerDirection || (attachment && activeAttachments_ >= kMaxActiveAttachments)) {
        setNotice(tr("Messages are still being sent. Try again in a moment."));
        return false;
    }

    const QString messageId = newId();
    auto envelope = QJsonObject::fromVariantMap(payload);
    envelope["protocol"] = kProtocol;
    envelope["type"] = attachment ? "attachment" : "message";
    envelope["from"] = id_;
    envelope["to"] = peerId;
    envelope["messageId"] = messageId;
    const auto bytes = frame(envelope);
    if (bytes.size() > (attachment ? kMaxFrame : kMaxTextFrame) + 1) {
        setNotice(tr("The message is too long to send."));
        return false;
    }
    const auto address = peer->address;
    const auto port = peer->port;
    setNotice(QString{});
    if (!recordMessage(peerId, messageId, payload, true, "sending")) return false;

    auto *socket = new QTcpSocket(this);
    socket->setReadBufferSize(kMaxTextFrame + 2);
    ++activeOutbound_;
    if (attachment) ++activeAttachments_;
    connect(socket, &QObject::destroyed, this, [this, attachment] {
        --activeOutbound_;
        if (attachment) --activeAttachments_;
    });
    const auto completed = std::make_shared<bool>(false);
    const auto finish = [this, socket, completed, peerId, messageId](bool accepted) {
        if (*completed) return;
        *completed = true;
        updateDelivery(peerId, messageId, accepted ? "sent" : "failed");
        if (!accepted && active_ && selected_ == peerId)
            setNotice(tr("A message could not reach the other app. Check that it is still open."));
        socket->abort();
        socket->deleteLater();
    };
    connect(socket, &QTcpSocket::connected, this, [socket, bytes, finish] {
        if (socket->write(bytes) != bytes.size()) finish(false);
    });
    connect(socket, &QTcpSocket::readyRead, this,
            [this, socket, pending = QByteArray{}, peerId, messageId, finish]() mutable {
        const auto result = readFrame(socket, pending, kMaxTextFrame);
        if (result == FrameStatus::Pending) return;
        const auto ack = result == FrameStatus::Ready ? decode(pending.chopped(1)) : QJsonObject{};
        finish(ack.value("protocol").toString() == kProtocol && ack.value("type").toString() == "ack"
               && ack.value("from").toString() == peerId && ack.value("to").toString() == id_
               && ack.value("messageId").toString() == messageId);
    });
    connect(socket, &QTcpSocket::disconnected, this, [finish] { finish(false); });
    connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(false); });
    QTimer::singleShot(attachment ? kAttachmentTimeoutMs : kSocketTimeoutMs, socket, [finish] { finish(false); });
    socket->connectToHost(address, port);
    return true;
}
