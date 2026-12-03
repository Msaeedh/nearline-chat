#include "peerhub.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSettings>
#include <QStringDecoder>
#include <QUuid>
#include <algorithm>
#include <utility>
#include <memory>

namespace {
constexpr int kMaxDiscovery = 512;
constexpr int kMaxFrame = 8192;
constexpr int kMaxTextBytes = 3072;
constexpr int kMaxName = 40;
constexpr int kMaxPeers = 48;
constexpr int kMaxHistory = 120;
constexpr int kMaxSocketsPerDirection = 16;
constexpr int kSocketTimeoutMs = 5000;
constexpr auto kProtocol = "nearline/1";

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool isId(const QString &value) { return value.size() == 36 && !QUuid(value).isNull(); }
QString cleanName(const QString &text) {
    QString name;
    for (const QChar ch : text.simplified().left(kMaxName)) {
        const auto cat = ch.category();
        if (cat == QChar::Other_Control || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph
            || (cat == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d))
            continue;
        name += ch;
    }
    if (!name.isEmpty() && name.back().isHighSurrogate()) name.chop(1);
    return name.isEmpty() ? QStringLiteral("Nearby user") : name;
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
QJsonObject decode(const QByteArray &bytes) {
    if (bytes.isEmpty() || bytes.size() > kMaxFrame) return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const QString decoded = decoder(bytes);
    if (decoder.hasError()) return {};
    const auto doc = QJsonDocument::fromJson(decoded.toUtf8());
    return doc.isObject() ? doc.object() : QJsonObject{};
}
enum class FrameStatus { Pending, Ready, Invalid };
FrameStatus readFrame(QTcpSocket *socket, QByteArray &pending) {
    pending.append(socket->read(kMaxFrame + 2 - pending.size()));
    const auto newline = pending.indexOf('\n');
    if (newline >= 0)
        return newline > kMaxFrame || newline + 1 != pending.size() ? FrameStatus::Invalid : FrameStatus::Ready;
    return pending.size() > kMaxFrame ? FrameStatus::Invalid : FrameStatus::Pending;
}
}

PeerHub::PeerHub(QObject *parent) : PeerHub(DiscoveryOptions{}, parent) {}

PeerHub::PeerHub(DiscoveryOptions options, QObject *parent)
    : QObject(parent), options_(std::move(options)), id_(newId()) {
    clock_.start();
    displayName_ = options_.savePreferences
        ? cleanName(QSettings().value("discovery/displayName").toString())
        : QStringLiteral("Nearby user");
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

bool PeerHub::listen() {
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
    if (!listen()) {
        setNotice(tr("Could not start nearby discovery. Check your firewall or try Refresh."));
        return;
    }
    notice_.clear();
    expirePeers();
    broadcast();
    emit statusTextChanged();
}

void PeerHub::setDisplayName(const QString &name) {
    const auto next = cleanName(name);
    if (displayName_ == next) return;
    displayName_ = next;
    if (options_.savePreferences) QSettings().setValue("discovery/displayName", displayName_);
    emit displayNameChanged();
    broadcast();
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
        result.push_back(QVariantMap{{"id", id}, {"name",peer.name}, {"online",peer.online}});
    }
    return result;
}

QVariantList PeerHub::messages() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QVariantList{} : it->messages;
}

QString PeerHub::selectedPeerName() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QString{} : it->name;
}

QString PeerHub::statusText() const {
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
    if (!server_.isListening() || discovery_.state() != QAbstractSocket::BoundState) return;
    const auto stamp = QJsonDocument(QJsonObject{{"protocol", kProtocol}, {"id", id_},
                        {"name", displayName_}, {"port", server_.serverPort()}}).toJson(QJsonDocument::Compact);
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
                peers_.erase(oldest);
            }
            found = peers_.insert(candidate, Peer{});
        } else if (found->online && found->address != packet.senderAddress()
                   && clock_.elapsed() - found->seen < options_.heartbeatMs) {
            // Keep a stable outgoing route, while accepting announced alternate routes.
            if (found->sources.size() < 8) found->sources.insert(packet.senderAddress());
            continue;
        }
        const bool changedPeer = !found->online || found->name != name;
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
        found->seen = clock_.elapsed();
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
        }
    }
    if (changed) {
        emit peersChanged();
        emit statusTextChanged();
    }
}

bool PeerHub::recordMessage(const QString &peerId, const QString &messageId, const QString &text,
                            bool outgoing, const QString &delivery) {
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return false;
    for (const auto &entry : it->messages) {
        const auto message = entry.toMap();
        if (message.value("messageId").toString() == messageId
            && message.value("outgoing").toBool() == outgoing) return true;
    }
    if (it->messages.size() >= kMaxHistory) it->messages.removeFirst();
    it->messages.push_back(QVariantMap{{"text", text}, {"outgoing", outgoing}, {"peerId", peerId},
                                  {"messageId", messageId}, {"delivery", delivery},
                                  {"time", QDateTime::currentDateTime().toString("HH:mm")}});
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
            if (selected_ == peerId) emit messagesChanged();
            break;
        }
    }
}

void PeerHub::receiveConnections() {
    while (server_.hasPendingConnections()) {
        auto *socket = server_.nextPendingConnection();
        if (!socket) continue;
        if (activeInbound_ >= kMaxSocketsPerDirection || !localAddress(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++activeInbound_;
        socket->setParent(this);
        socket->setReadBufferSize(kMaxFrame + 2);
        connect(socket, &QObject::destroyed, this, [this] { --activeInbound_; });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(kSocketTimeoutMs, socket, [socket] {
            socket->abort();
            socket->deleteLater();
        });
        auto receive = [this, socket, pending = QByteArray{}, done = false]() mutable {
            if (done) return;
            const auto result = readFrame(socket, pending);
            if (result == FrameStatus::Pending) return;
            done = true;
            const auto json = result == FrameStatus::Ready ? decode(pending.chopped(1)) : QJsonObject{};
            const auto peerId = json.value("from").toString();
            const auto messageId = json.value("messageId").toString();
            const auto text = json.value("text").toString();
            const auto peer = peers_.constFind(peerId);
            const bool valid = json.value("protocol").toString() == kProtocol
                && json.value("type").toString() == "message" && json.value("to").toString() == id_
                && isId(messageId) && validText(text)
                && peer != peers_.cend() && peer->online && peer->sources.contains(socket->peerAddress());
            if (!valid || !recordMessage(peerId, messageId, text, false, "received")) {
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
    const QString peerId = selected_;
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend() || !peer->online) {
        setNotice(tr("That person is offline. Wait for them to reappear."));
        return false;
    }
    if (activeOutbound_ >= kMaxSocketsPerDirection) {
        setNotice(tr("Messages are still being sent. Try again in a moment."));
        return false;
    }

    const QString messageId = newId();
    const auto bytes = frame(QJsonObject{{"protocol", kProtocol}, {"type","message"},
                       {"from", id_}, {"to", peerId}, {"messageId", messageId}, {"text", text}});
    if (bytes.size() > kMaxFrame + 1) {
        setNotice(tr("The message is too long to send."));
        return false;
    }
    const auto address = peer->address;
    const auto port = peer->port;
    setNotice(QString{});
    if (!recordMessage(peerId, messageId, text, true, "sending")) return false;

    auto *socket = new QTcpSocket(this);
    socket->setReadBufferSize(kMaxFrame + 2);
    ++activeOutbound_;
    connect(socket, &QObject::destroyed, this, [this] { --activeOutbound_; });
    const auto completed = std::make_shared<bool>(false);
    const auto finish = [this, socket, completed, peerId, messageId](bool accepted) {
        if (*completed) return;
        *completed = true;
        updateDelivery(peerId, messageId, accepted ? "sent" : "failed");
        if (!accepted && selected_ == peerId)
            setNotice(tr("A message could not reach the other app. Check that it is still open."));
        socket->abort();
        socket->deleteLater();
    };
    connect(socket, &QTcpSocket::connected, this, [socket, bytes, finish] {
        if (socket->write(bytes) != bytes.size()) finish(false);
    });
    connect(socket, &QTcpSocket::readyRead, this,
            [this, socket, pending = QByteArray{}, peerId, messageId, finish]() mutable {
        const auto result = readFrame(socket, pending);
        if (result == FrameStatus::Pending) return;
        const auto ack = result == FrameStatus::Ready ? decode(pending.chopped(1)) : QJsonObject{};
        finish(ack.value("protocol").toString() == kProtocol && ack.value("type").toString() == "ack"
               && ack.value("from").toString() == peerId && ack.value("to").toString() == id_
               && ack.value("messageId").toString() == messageId);
    });
    connect(socket, &QTcpSocket::disconnected, this, [finish] { finish(false); });
    connect(socket, &QTcpSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError) { finish(false); });
    QTimer::singleShot(kSocketTimeoutMs, socket, [finish] { finish(false); });
    socket->connectToHost(address, port);
    return true;
}
