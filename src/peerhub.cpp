#include "conversationoverview.h"
#include <QSslSocket>
#include "peerhub.h"
#include "privatehost.h"
#include "sharedavatar.h"
#include <QCryptographicHash>
#include <utility>
#include "attachmentpayload.h"

#include <QDateTime>
#include <QCoreApplication>
#include <QGuiApplication>
#include "deviceversion.h"
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif
#include <QLoggingCategory>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QSettings>
#include <QUuid>
#include <algorithm>
#include <utility>
#include <memory>

namespace {
constexpr int kMaxDiscovery = 512;
constexpr int kProbeTimeoutMs = 1400;
constexpr int kMaxProbeFlights = 4;
constexpr int kMaxRoutesPerPeer = 8;
constexpr qsizetype kMaxTextFrame = 8192;
constexpr qsizetype kMaxFrame = NearlineAttachment::maxEncoded + 8192;
constexpr int kMaxInbound = 2;
constexpr int kMaxActiveAttachments = 1;
constexpr int kAttachmentTimeoutMs = 120000;
constexpr qsizetype kMaxAttachmentHistory = NearlineAttachment::maxEncoded; // QString actually uses two bytes per code unit

constexpr int kLegacyTextBytes = 3072;
constexpr int kMaxTextBytes = 256 * 1024;
// JSON escaping can double the byte length of plain text. Control/proof and
// acknowledgement frame limits remain small independently of message size.
constexpr qsizetype kMaxChatTextFrame = 2 * kMaxTextBytes + kMaxTextFrame;
constexpr int kMaxName = 40;
constexpr int kMaxPeers = 48;
constexpr int kMaxProfileMembers = 48;
constexpr int kMaxHistory = 120;
constexpr int kInteractionProtocolVersion = 1;
constexpr int kMaxReactionRevision = 1'000'000;
constexpr int kMaxQueuedAttachmentsPerChat = 48;
Q_LOGGING_CATEGORY(nearbyDelivery, "nearline.nearby.delivery")
constexpr int kMaxSocketsPerDirection = 16;
constexpr int kSocketTimeoutMs = 5000;
constexpr auto kProtocol = "nearline/1";
constexpr qsizetype kMaxNearbyPins = 256;
QByteArray decodeFingerprint(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    if (text.size() != 64) return {};
    const auto decoded = QByteArray::fromHex(text);
    return decoded.size() == 32 && decoded.toHex() == text ? decoded : QByteArray{};
}
QByteArray photoDigest(const QByteArray &jpeg) {
    return jpeg.isEmpty() ? QByteArray{} : QCryptographicHash::hash(jpeg, QCryptographicHash::Sha256).first(16).toHex();
}
QByteArray validAvatarDigest(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    return text.size() == 32 && QByteArray::fromHex(text).toHex() == text ? text : QByteArray{};
}
const QHostAddress kNearbyGroup(QStringLiteral("239.255.47.59"));

void updateWifiReception(bool enabled) {
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>("com/saeed/nearlinechat/NearlineActivity",
        "setNearbyMulticastEnabled", "(Z)V", jboolean(enabled));
#else
    Q_UNUSED(enabled);
#endif
}

QString localDeviceType() {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    return QStringLiteral("mobile");
#else
    return QStringLiteral("desktop");
#endif
}

QString validDeviceType(const QJsonValue &value) {
    const auto type = value.toString();
    if (type == QStringLiteral("desktop") || type == QStringLiteral("mobile")) return type;
    return {};
}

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
bool validReaction(const QString &emoji) {
    // One fixed emoji per participant per text. Empty explicitly removes it.
    static const QStringList choices{
        QStringLiteral("👍"), QStringLiteral("❤️"), QStringLiteral("😂"),
        QStringLiteral("😮"), QStringLiteral("😢"), QStringLiteral("🙏"),
        QStringLiteral("🔥"), QStringLiteral("🎉"), QStringLiteral("👎"),
        QStringLiteral("💯"), QStringLiteral("👏"), QStringLiteral("🤔"),
        QStringLiteral("😍"), QStringLiteral("😡"), QStringLiteral("✅")
    };
    return emoji.isEmpty() || choices.contains(emoji);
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
QHostAddress linkSource(const QHostAddress &remote, uint ingress = 0, const QHostAddress &destination = {}) {
    if (remote.protocol() != QAbstractSocket::IPv4Protocol || remote == QHostAddress::AnyIPv4
        || remote == QHostAddress::Broadcast || remote.isMulticast()) return {};
    if (remote.isLoopback()) return QHostAddress::LocalHost;
    QHostAddress selected;
    int score = -1;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || !iface.isValid()) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.prefixLength() <= 0
                || !remote.isInSubnet(entry.ip(), entry.prefixLength())) continue;
            const int match = entry.prefixLength() + (ingress && uint(iface.index()) == ingress ? 64 : 0)
                + (destination == entry.ip() ? 128 : 0);
            if (match > score) { selected = entry.ip(); score = match; }
        }
    }
    return selected;
}
bool localAddress(const QHostAddress &address) { return !linkSource(address).isNull(); }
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
    // Only read bytes Qt has actually buffered. In particular don't request
    // a fresh max-frame-sized allocation for every partial TCP notification.
    const auto available = qMin(socket->bytesAvailable(), maximum + 2 - offset);
    if (available > 0) pending.append(socket->read(available));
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
      id_(history_.ownId()), probeToken_(newId()) {
    clock_.start();
    displayName_ = savedDisplayName_ = options_.savePreferences
        ? normalizedDisplayName(QSettings().value("discovery/displayName").toString())
        : QString();
    if (options_.savePreferences) {
        QSettings settings;
        settings.beginGroup(QStringLiteral("discovery/tlsPins"));
        for (const auto &key : settings.childKeys()) {
            const auto value = settings.value(key).toByteArray();
            if (isId(key) && value.size() == 32) nearbyPins_.insert(key, value);
        }
    }
    const auto savedPeers = history_.savedPeers(kMaxPeers);
    for (auto it = savedPeers.cbegin(); it != savedPeers.cend(); ++it) {
        auto &peer = peers_[it.key()];
        peer.name = cleanName(it.value());
        peer.messages = history_.load(it.key());
        peer.retainedChat = peer.messages.isEmpty();
        peer.discardedIncoming = history_.discardedIncoming(it.key());
        if (!nearbyPinnedCertificate(it.key()).isEmpty()) {
            const auto stored = history_.loadContactMetadata(it.key());
            peer.lastSeenWallMs = qMax<qint64>(0, stored.value("lastSeen").toLongLong());
            peer.appVersion = DeviceVersion::validated(QJsonValue::fromVariant(stored.value("version")));
            peer.maxChatTextBytes = qBound(kLegacyTextBytes, stored.value("maxChatTextBytes", kLegacyTextBytes).toInt(), kMaxTextBytes);
            peer.deviceType = validDeviceType(QJsonValue::fromVariant(stored.value("type")));
            peer.cachedAvatar = SharedAvatar::decode(stored.value("photo").toString());
            peer.cachedAvatarHash = photoDigest(peer.cachedAvatar);
        }
    }
    // Nearby discovery and direct payloads are confined to the observed
    // local IPv4 link. An application/system proxy is not a LAN route.
    NearlineSecurity::configureDirectServer(server_, this);
    discovery_.setProxy(QNetworkProxy::NoProxy);
    server_.setMaxPendingConnections(kMaxSocketsPerDirection);
    connect(&server_, &QTcpServer::pendingConnectionAvailable, this, &PeerHub::receiveConnections);
    connect(&discovery_, &QUdpSocket::readyRead, this, &PeerHub::receiveDiscovery);
    connect(&heartbeat_, &QTimer::timeout, this, [this] {
        if (!listen()) return;
        expirePeers();
        broadcast();
        probeKnownPeers();
        refreshPeerPhotos();
        flushQueuedText();
    });
    auto *networkWatch = new QTimer(this);
    networkWatch->setInterval(2500);
    connect(networkWatch, &QTimer::timeout, this, &PeerHub::updateNetworkState);
    if (auto *gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        connect(gui, &QGuiApplication::applicationStateChanged, this, &PeerHub::updateNetworkState);
    networkWatch->start();
    updateNetworkState();
    heartbeat_.start(options_.heartbeatMs);
    QTimer::singleShot(0, this, [this] {
        updateWifiReception(active_);
        refresh();
    });
}

void PeerHub::updateNetworkState() {
    if (!options_.loopbackTargets.isEmpty()) return;
    bool link = false;
    bool vpn = false;
#ifdef Q_OS_ANDROID
    const auto flags = QJniObject::callStaticMethod<jint>(
        "com/saeed/nearlinechat/NearlineActivity", "nearbyNetworkFlags", "()I");
    if (flags < 0) return;
    link = (flags & 1) != 0;
    vpn = (flags & 2) != 0;
#else
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
                || flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        const auto addresses = iface.addressEntries();
        const bool ipv4 = std::any_of(addresses.cbegin(), addresses.cend(), [](const auto &entry) {
            return entry.ip().protocol() == QAbstractSocket::IPv4Protocol
                   && !entry.ip().isNull() && !entry.ip().isLoopback();
        });
        if (!ipv4) continue;
        if (iface.type() == QNetworkInterface::Wifi || iface.type() == QNetworkInterface::Ethernet)
            link = true;
        // A tunnel/PPP interface alone is not proof of a VPN (for example
        // operating-system transition adapters). Require a known adapter label.
        const auto name = (iface.humanReadableName() + QLatin1Char(' ') + iface.name()).toLower();
        if (name.contains("wireguard") || name.contains("wintun") || name.contains("tailscale")
            || name.contains("openvpn") || name.contains("zerotier") || name.contains("happ tunnel")
            || name.contains("v2ray") || name.contains("mihomo")) vpn = true;
    }
#endif
    const bool recovered = link && !localLinkAvailable_;
    if (link == localLinkAvailable_ && vpn == vpnDetected_) return;
    localLinkAvailable_ = link;
    vpnDetected_ = vpn;
    emit networkStateChanged();
    if (recovered && active_) refresh();
}

void PeerHub::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    updateWifiReception(active_);
    notice_.clear();
    if (active_) {
        heartbeat_.start(options_.heartbeatMs);
        refresh();
        emit peersChanged();
    } else {
        heartbeat_.stop();
        server_.close();
        while (server_.hasPendingConnections()) {
            auto *socket = server_.nextPendingConnection();
            if (socket) socket->deleteLater();
        }
        discovery_.close();
        multicastInterfaces_.clear();
        multicastDefault_ = false;
        multicastCheckedAt_ = -1;
        textFlights_.clear();
        probeFlights_.clear();
        const auto sockets = findChildren<QTcpSocket *>(QString(), Qt::FindDirectChildrenOnly);
        for (auto *socket : sockets) {
            socket->abort();
            socket->deleteLater();
        }
        for (auto it = peers_.begin(); it != peers_.end(); ++it) {
            auto &peer = it.value();
            if (peer.online) {
                savePeerMetadata(it.key(), peer, true);
                peer.online = false;
                emit peerPresenceChanged(it.key(), peer.name, false);
            }
            peer.sources.clear();
            peer.routes.clear();
            peer.discoveryRoutes.clear();
            peer.localRoutes.clear();
            peer.lastProbeAt = -1;
            peer.routeObservedAt = -1;
            peer.proofAt = -1;
            peer.recoveryUntil = -1;
            peer.verifiedAddress.clear();
            peer.probeFailures = 0;
            peer.deliveryFailures = 0;
            peer.routeOffset = peer.probeRouteOffset = 0;
        }
        emit peersChanged();
        emit statusTextChanged();
    }
    emit activeChanged();
}

bool PeerHub::listen() {
    if (!active_ || server_.sslConfiguration().localCertificate().isNull()) return false;
    const bool loopback = !options_.loopbackTargets.isEmpty();
    const auto address = loopback ? QHostAddress::LocalHost : QHostAddress::AnyIPv4;
    if (!server_.isListening() && !server_.listen(address, 0)) return false;
    if (discovery_.state() != QAbstractSocket::BoundState) {
#ifdef Q_OS_WIN
        // Qt maps this to SO_EXCLUSIVEADDRUSE. An older copy must not
        // silently steal part of this desktop's Nearby discovery traffic.
        const auto flags = QUdpSocket::DontShareAddress;
#else
        const auto flags = loopback ? QUdpSocket::DontShareAddress
                                    : QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint;
#endif
        if (!discovery_.bind(address, options_.bindPort, flags)) return false;
    }
    if (!loopback) updateMulticastMemberships();
    return true;
}

void PeerHub::updateMulticastMemberships() {
#ifndef Q_OS_IOS
    const auto now = clock_.elapsed();
    if (multicastCheckedAt_ >= 0 && now - multicastCheckedAt_ < 5000) return;
    multicastCheckedAt_ = now;
    discovery_.setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
    QSet<int> present;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::CanMulticast)
            || (flags & QNetworkInterface::IsLoopBack)) continue;
        const auto entries = iface.addressEntries();
        if (std::none_of(entries.cbegin(), entries.cend(), [](const QNetworkAddressEntry &entry) {
                return entry.ip().protocol() == QAbstractSocket::IPv4Protocol;
            })) continue;
        present.insert(iface.index());
        if (!multicastInterfaces_.contains(iface.index()) && discovery_.joinMulticastGroup(kNearbyGroup, iface))
            multicastInterfaces_.insert(iface.index());
    }
    const auto stale = multicastInterfaces_ - present;
    for (int index : stale) {
        const auto iface = QNetworkInterface::interfaceFromIndex(index);
        if (iface.isValid()) discovery_.leaveMulticastGroup(kNearbyGroup, iface);
        multicastInterfaces_.remove(index);
    }
    // Some mobile stacks expose fewer interface flags than Qt expects. Ask
    // the kernel for its default local multicast interface as a fallback.
    if (multicastInterfaces_.isEmpty() && !multicastDefault_)
        multicastDefault_ = discovery_.joinMulticastGroup(kNearbyGroup);
#endif
}

void PeerHub::refresh() {
    if (!active_) return;
    if (!listen()) {
        if (server_.sslConfiguration().localCertificate().isNull()) {
            setNotice(tr("Nearby cannot start without a secure device identity."));
            return;
        }
        const auto error = discovery_.error();
        if (error == QAbstractSocket::AddressInUseError || error == QAbstractSocket::SocketAccessError)
            setNotice(tr("Could not reserve the Nearby port. Quit any other Nearline copy, then try Refresh."));
        else
            setNotice(tr("Could not start nearby discovery. Check your firewall or try Refresh."));
        return;
    }
    notice_.clear();
    // Drain queued discovery after a screen lock/sleep before reporting an
    // expired presence lease for a still responding nearby device.
    if (discovery_.hasPendingDatagrams()) receiveDiscovery();
    expirePeers();
    broadcast();
    probeKnownPeers();
    flushQueuedText();
    emit statusTextChanged();
}

QString PeerHub::normalizedDisplayName(const QString &name) const {
    return cleanName(name, false);
}

void PeerHub::setDisplayName(const QString &name) {
    const auto next = normalizedDisplayName(name);
    if (next.isEmpty() || savedDisplayName_ == next) return;
    savedDisplayName_ = next;
    if (options_.savePreferences) QSettings().setValue("discovery/displayName", savedDisplayName_);
    emit savedDisplayNameChanged();
    if (!temporaryProfile()) applyEffectiveProfile(savedDisplayName_, savedSharedAvatar_, {});
}

void PeerHub::applyEffectiveProfile(const QString &name, const QByteArray &photo, const QString &owner) {
    const bool renamed = name != displayName_;
    if (!renamed && photo == sharedAvatar_ && owner == profileOwner_) return;
    displayName_ = name;
    profileOwner_ = owner;
    sharedAvatar_ = photo;
    sharedAvatarHash_ = photoDigest(sharedAvatar_);
    if (renamed) emit displayNameChanged();
    emit effectiveProfileChanged();
    broadcast();
}

QUrl PeerHub::temporaryProfilePhoto() const {
    return temporaryProfile() ? SharedAvatar::url(sharedAvatar_) : QUrl{};
}

bool PeerHub::borrowLinkedProfile(const QString &id, const QByteArray &pin) {
    auto peer = peers_.constFind(id);
    if (!active_ || pin.size() != 32 || peer == peers_.cend() || !routeReady(*peer)
        || nearbyPinnedCertificate(id) != pin || peer->verifiedPairingType != QStringLiteral("desktop")
        || peer->verifiedPairingName.isEmpty()) return false;
    const auto photo = peer->trustedAvatarKnown && peer->cachedAvatarHash == peer->trustedAvatarHash
        ? peer->cachedAvatar : QByteArray{};
    applyEffectiveProfile(peer->verifiedPairingName, photo, id);
    return true;
}

void PeerHub::clearLinkedProfile() {
    if (temporaryProfile()) applyEffectiveProfile(savedDisplayName_, savedSharedAvatar_, {});
}

void PeerHub::setLocalTransferPort(quint16 port) {
    localTransferPort_ = port;
    broadcast();
}
void PeerHub::setDeviceSessionReady(bool ready) {
    if (deviceSessionReady_ == ready) return;
    deviceSessionReady_ = ready;
    broadcast();
}

void PeerHub::setOfflinePairingReady(bool ready) {
    if (offlinePairingReady_ == ready) return;
    offlinePairingReady_ = ready;
    broadcast();
}
void PeerHub::setNearbyTaskPort(quint16 port) {
    if (nearbyTaskPort_ == port) return;
    nearbyTaskPort_ = port;
    broadcast();
}
QVariantList PeerHub::offlinePairingRoutes() const {
    QVariantList result;
    if (!active_) return result;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
        const auto &peer = it.value();
        if (!peer.online || peer.securityConflict || peer.advertisedCertificate.size() != 32
                || !localAddress(peer.address) || (!PrivateHost::allowed(peer.address)
                    && (options_.loopbackTargets.isEmpty() || !peer.address.isLoopback()))
                || PrivateHost::vpn(peer.address))
            continue;
        const auto type = peer.deviceType == "mobile" ? QStringLiteral("phone")
            : peer.deviceType == "desktop" ? QStringLiteral("pc") : QString();
        if (type.isEmpty()) continue;
        result.append(QVariantMap{{"id", it.key()}, {"name", peer.name}, {"device_type", type},
            {"address", peer.address.toString()}, {"port", peer.offlinePairPort == peer.port ? peer.port : 0}, {"fingerprint", peer.advertisedCertificate}});
    }
    return result;
}
QVariantList PeerHub::nearbyTaskRoutes() const {
    QVariantList result;
    if (!active_) return result;
    for (const auto &peer : peers_) {
        const auto verified = peer.authenticatedTaskPort >= 0 && routeReady(peer);
        const auto port = verified ? peer.authenticatedTaskPort : int(peer.nearbyTaskPort);
        if (!peer.online || peer.securityConflict || !port
            || peer.advertisedCertificate.size() != 32 || !localAddress(peer.address)
            || !PrivateHost::allowed(peer.address) || PrivateHost::vpn(peer.address)) continue;
        result.append(QVariantMap{{"address", peer.address.toString()}, {"port", port},
                                   {"fingerprint", peer.advertisedCertificate},
                                   {"reminders", verified || peer.nearbyTaskReminders},
                                   {"taskStatus", verified || peer.nearbyTaskStatus}});
    }
    return result;
}

QVariantList PeerHub::deviceSessionRoutes() const {
    QVariantList result;
    if (!active_) return result;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
        const auto &peer = it.value();
        const auto pin = nearbyPinnedCertificate(it.key());
        if (deviceSessionAvailability(it.key(), pin) != NearbySessionFailure::Ready) continue;
        result.push_back(QVariantMap{{"id", it.key()}, {"address", peer.address.toString()},
            {"port", peer.port}, {"fingerprint", pin}, {"lockStateProbe", true}});
    }
    return result;
}

QPair<QHostAddress, quint16> PeerHub::localTransferRoute(const QString &peerId) const {
    const auto it = peers_.constFind(peerId);
    if (!active_ || it == peers_.cend() || !it->online || it->securityConflict
        || nearbyPinnedCertificate(peerId).isEmpty() || !localAddress(it->address) || (!it->address.isLoopback() && !PrivateHost::allowed(it->address))) return {};
    return {it->address, it->transferPort};
}
bool PeerHub::localTransferPeer(const QString &peerId, const QHostAddress &source) const {
    const auto it = peers_.constFind(peerId);
    return active_ && it != peers_.cend() && it->online && it->sources.contains(source) && localAddress(source)
        && (source.isLoopback() || PrivateHost::allowed(source));
}
QByteArray PeerHub::nearbyPinnedCertificate(const QString &peerId) const {
    return nearbyPins_.value(peerId);
}

bool PeerHub::matchesNearbyCertificate(const QString &peerId, const QSslCertificate &certificate) const {
    const auto pin = nearbyPinnedCertificate(peerId);
    return !pin.isEmpty() && NearlineSecurity::validLocalCertificate(certificate)
        && NearlineSecurity::fingerprint(certificate) == pin;
}

bool PeerHub::pinNearbyCertificate(const QString &peerId, const QByteArray &print) {
    if (!isId(peerId) || print.size() != 32) return false;
    const auto known = nearbyPinnedCertificate(peerId);
    if (!known.isEmpty()) return known == print;
    if (nearbyPins_.size() >= kMaxNearbyPins) {
        setNotice(tr("Nearby device trust storage is full; this new device was not trusted."));
        return false;
    }
    if (options_.savePreferences) {
        QSettings settings;
        settings.setValue(QStringLiteral("discovery/tlsPins/") + peerId, print);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            setNotice(tr("Could not save this device’s secure identity."));
            return false;
        }
    }
    nearbyPins_.insert(peerId, print);
    QTimer::singleShot(0, this, &PeerHub::peersChanged);
    return true;
}

bool PeerHub::localTransferAvailable(const QString &peerId) const {
    return localTransferRoute(peerId).second != 0;
}
QString PeerHub::prepareStreamedFile(const QString &peerId, const QString &transferId,
                                     const QString &name, qint64 size) {
    constexpr qint64 maxOfflineSnapshotBytes = 512LL * 1024 * 1024;
    if (!active_ || !isId(transferId) || !peers_.contains(peerId) || size < 0
        || size > maxOfflineSnapshotBytes) return {};
    qsizetype count = 0;
    qint64 bytes = 0;
    for (const auto &peer : std::as_const(peers_))
        for (const auto &entry : peer.messages) {
            const auto row = entry.toMap();
            if (!row.value("_streamQueued").toBool()) continue;
            ++count;
            bytes += row.value("_streamSize").toLongLong();
        }
    if (count >= 12 || bytes + size > maxOfflineSnapshotBytes) return {};
    const auto path = history_.outgoingAttachmentPath(peerId, transferId);
    if (path.isEmpty() || !recordMessage(peerId, transferId, {
        {"kind", "file"}, {"name", name}, {"streamed", true}, {"_nearbyQueued", true},
        {"_streamQueued", true}, {"_streamSize", size}, {"canCancel", true}}, true, "preparing"))
        return {};
    return path;
}

bool PeerHub::completeStreamedPreparation(const QString &peerId, const QString &transferId, bool success) {
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != transferId || !row.value("_streamQueued").toBool()
            || row.value("delivery") != QStringLiteral("preparing")) continue;
        if (success) {
            const auto path = history_.outgoingAttachmentPath(peerId, transferId);
            const QFileInfo file(path);
            if (!file.isFile() || file.size() != row.value("_streamSize").toLongLong()) return false;
            row["archivePath"] = path;
            row["_newArchive"] = true;
            row["delivery"] = QStringLiteral("queued");
        } else {
            row["delivery"] = QStringLiteral("failed");
            row["transferResult"] = tr("Could not save an offline copy. Check available storage and file access.");
            row.remove("_nearbyQueued");
            row.remove("_streamQueued");
            row.remove("_streamSize");
            row.remove("canCancel");
        }
        return setInteractionRow(peerId, i, row, true);
    }
    return false;
}

QVariantList PeerHub::queuedStreamedFiles() const {
    QVariantList pending;
    for (const auto &peer : std::as_const(peers_))
        for (const auto &entry : peer.messages) {
            const auto row = entry.toMap();
            if (row.value("_streamQueued").toBool() && row.value("delivery") == QStringLiteral("queued"))
                pending.push_back(entry);
        }
    return pending;
}

bool PeerHub::didReceiveStreamedFile(const QString &peerId, const QString &transferId) const {
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return false;
    if (peer->discardedIncoming.contains(transferId)) return true;
    return std::any_of(peer->messages.cbegin(), peer->messages.cend(), [&](const QVariant &entry) {
        const auto row = entry.toMap();
        return row.value("messageId") == transferId && !row.value("outgoing").toBool()
            && row.value("streamed").toBool() && row.value("delivery") == QStringLiteral("received");
    });
}

QVariantMap PeerHub::failedStreamedFile(const QString &peerId, const QString &transferId, bool outgoing) const {
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend() || !isId(transferId)) return {};
    for (const auto &entry : peer->messages) {
        const auto row = entry.toMap();
        if (row.value("messageId") == transferId && row.value("outgoing").toBool() == outgoing
            && row.value("streamed").toBool() && !row.value("sharedFile").toBool()
            && !row.value("fileRemoved").toBool() && row.value("delivery") == QStringLiteral("failed")) return row;
    }
    return {};
}

bool PeerHub::beginStreamedFile(const QString &peerId, const QString &transferId, const QString &name,
                               bool outgoing, bool shared, qint64 size) {
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != transferId || row.value("outgoing").toBool() != outgoing) continue;
        if ((outgoing && row.value("_streamQueued").toBool()
                && row.value("delivery") == QStringLiteral("queued"))
            || (row.value("streamed").toBool() && row.value("delivery") == QStringLiteral("failed"))) {
            row["delivery"] = QStringLiteral("sending");
            if (size > 0) row["_fileSize"] = size;
            row.remove("canCancel");
            return setInteractionRow(peerId, i, row, true);
        }
        return false;
    }
    return recordMessage(peerId, transferId, {{QStringLiteral("kind"), QStringLiteral("file")},
        {QStringLiteral("name"), name}, {QStringLiteral("streamed"), true},
        {QStringLiteral("sharedFile"), shared}, {QStringLiteral("_fileSize"), size}}, outgoing, QStringLiteral("sending"));
}
void PeerHub::finishStreamedFile(const QString &peerId, const QString &transferId, bool outgoing,
                                 bool delivered, const QString &status, const QString &localCopy, bool retry) {
    auto peer = peers_.find(peerId);
    if (peer == peers_.end()) return;
    for (auto &entry : peer->messages) {
        auto row = entry.toMap();
        const auto state = row.value("delivery").toString();
        if (row.value("messageId").toString() != transferId || row.value("outgoing").toBool() != outgoing
            || !row.value("streamed").toBool() || (state != QStringLiteral("sending")
                && !(state == QStringLiteral("queued") && row.value("_streamQueued").toBool()))) continue;
        const bool queued = row.value("_streamQueued").toBool();
        const bool willRetry = queued && outgoing && !delivered && retry;
        row["delivery"] = delivered ? (!outgoing ? QStringLiteral("received")
            : row.value("seenBy").toStringList().isEmpty() ? QStringLiteral("sent") : QStringLiteral("read"))
            : willRetry ? QStringLiteral("queued") : QStringLiteral("failed");
        row["transferResult"] = willRetry ? tr("Connection interrupted. Nearline will retry.") : status;
        if (willRetry) row["canCancel"] = true;
        else {
            row.remove("_nearbyQueued");
            row.remove("_streamQueued");
            row.remove("_streamSize");
            row.remove("canCancel");
        }
        const QFileInfo file(localCopy);
        if (!queued && delivered && !localCopy.isEmpty() && file.isAbsolute() && file.isFile()) {
            row["localCopy"] = localCopy;
            row["_fileSize"] = file.size();
            if (outgoing) {
                row["localSourceLength"] = file.size();
                row["localSourceModified"] = file.lastModified().toMSecsSinceEpoch();
            }
        }
        const auto name = peer->name;
        if (delivered && !outgoing && !row.value("sharedFile").toBool()) row["homeUnread"] = true;
        entry = row;
        history_.save(peerId, name, peer->messages);
        emit peersChanged();
        if (delivered && !outgoing && !row.value("sharedFile").toBool()) {
            emit incomingMessage(name, QStringLiteral("file"));
            emit incomingMessageDetail(peerId, name, QStringLiteral("file"), row.value("name").toString());
        }
        if (selected_ == peerId) emit messagesChanged();
        return;
    }
    // A transfer can complete after the user cleared the chat; do not recreate it.
}

void PeerHub::setLinkedProfileMembers(const QVariantList &devices) {
    QHash<QString, QByteArray> members;
    bool addedHistory = false;
    QSet<QString> linkedChats;
    for (const auto &entry : devices) {
        const auto row = entry.toMap();
        const auto id = row.value("device_id").toString();
        const auto pin = row.value("fingerprint").toByteArray();
        if (!isId(id) || id == id_ || pin.size() != 32) continue;
        linkedChats.insert(id);
        // A locally saved pairing identifies a durable conversation, not a
        // live transport route. Restore its local history even when discovery
        // has not yet seen the device (including after a restart).
        if (!peers_.contains(id) && peers_.size() < kMaxPeers) {
            Peer peer;
            peer.name = cleanName(row.value("device_name").toString());
            peer.messages = history_.load(id);
            peer.discardedIncoming = history_.discardedIncoming(id);
            peer.retainedChat = !peer.discardedIncoming.isEmpty();
            peer.deviceType = row.value("device_type").toString() == QStringLiteral("phone")
                ? QStringLiteral("mobile") : QStringLiteral("desktop");
            const auto stored = history_.loadContactMetadata(id);
            peer.lastSeenWallMs = qMax<qint64>(0, stored.value("lastSeen").toLongLong());
            if (nearbyPinnedCertificate(id) == pin) {
                peer.appVersion = DeviceVersion::validated(QJsonValue::fromVariant(stored.value("version")));
                peer.maxChatTextBytes = qBound(kLegacyTextBytes, stored.value("maxChatTextBytes", kLegacyTextBytes).toInt(), kMaxTextBytes);
                peer.cachedAvatar = SharedAvatar::decode(stored.value("photo").toString());
                peer.cachedAvatarHash = photoDigest(peer.cachedAvatar);
            }
            peers_.insert(id, std::move(peer));
            addedHistory = true;
        }
        if (pairingDeviceType() == QStringLiteral("desktop") && members.size() < kMaxProfileMembers
                && row.value("device_type") == QStringLiteral("phone")
                && !row.value("device_disabled").toBool())
            members.insert(id, pin);
    }
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        const bool linked = linkedChats.contains(it.key());
        if (it->linkedChat != linked) {
            it->linkedChat = linked;
            addedHistory = true;
        }
    }
    linkedProfileMembers_ = std::move(members);
    if (addedHistory) emit peersChanged();
}

void PeerHub::appendLinkedProfileMetadata(QJsonObject &metadata) const {
    // Use only the authenticated direct probe/proof, never a UDP announcement.
    // The phone asks to borrow exactly one profile. Its desktop must
    // independently list that exact phone ID AND the pinned certificate.
    if (!profileOwner_.isEmpty() && pairingDeviceType() == QStringLiteral("mobile")) {
        const auto pin = nearbyPinnedCertificate(profileOwner_);
        if (pin.size() == 32)
            metadata["linkedProfileOwner"] = QJsonObject{{"id", profileOwner_},
                {"pin", QString::fromLatin1(pin.toHex())}};
    } else if (!linkedProfileMembers_.isEmpty()) {
        QJsonObject members;
        for (auto it = linkedProfileMembers_.cbegin(); it != linkedProfileMembers_.cend(); ++it)
            members.insert(it.key(), QString::fromLatin1(it.value().toHex()));
        metadata["linkedProfileMembers"] = members;
    }
}

QString PeerHub::verifiedLinkedProfileOwner(const QString &id, const Peer &peer) const {
    if (peer.verifiedPairingType != QStringLiteral("mobile") || peer.profileOwnerPin.isEmpty()
            || !routeReady(peer) || peer.profileClaimAt < 0
            || clock_.elapsed() - peer.profileClaimAt >= options_.expiryMs) return {};
    const auto owner = peers_.constFind(peer.profileOwnerId);
    if (owner == peers_.cend() || owner->verifiedPairingType != QStringLiteral("desktop")
            || !routeReady(*owner) || owner->profileClaimAt < 0
            || clock_.elapsed() - owner->profileClaimAt >= options_.expiryMs
            || nearbyPinnedCertificate(owner.key()) != peer.profileOwnerPin) return {};
    const auto pin = nearbyPinnedCertificate(id);
    return !pin.isEmpty() && owner->linkedProfileMembers.value(id) == pin ? owner.key() : QString();
}

QVariantList PeerHub::peers() const {
    QStringList ids;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
        if (it->listed()) ids.push_back(it.key());
    }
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
        QVariantMap item{{"id", id}, {"name", peer.name}, {"online", peer.online},
            {"hasPhoto", !peer.cachedAvatar.isEmpty() || !(peer.trustedAvatarKnown ? peer.trustedAvatarHash : peer.avatarHash).isEmpty()},
            {"deviceType", peer.deviceType}, {"photo", SharedAvatar::url(peer.cachedAvatar)},
            {"canPairNearby", !nearbyPairingPeer(id).isEmpty()},
            {"verifiedPairingName", peer.verifiedPairingName},
            {"linkedProfileOwner", verifiedLinkedProfileOwner(id, peer)},
            {"appVersion", peer.appVersion}, {"lastSeenMs", peer.lastSeenWallMs},
            {"lanAddress", peer.online && peer.sources.contains(peer.address) ? peer.address.toString() : QString()},
            {"connectionStatus", peerStatus(peer)}};
        const auto summary = ConversationOverview::summary(peer.messages);
        for (auto it = summary.cbegin(); it != summary.cend(); ++it) item.insert(it.key(), it.value());
        result.push_back(item);
    }
    return result;
}

qint64 PeerHub::nearbyLastSeenMilliseconds(const QString &id) const {
    const auto it = peers_.constFind(id);
    return it != peers_.cend() ? it->lastSeenWallMs : 0;
}

qint64 PeerHub::nearbyOnlineMilliseconds(const QString &id) const {
    const auto it = peers_.constFind(id);
    return it != peers_.cend() && it->online ? qMax<qint64>(0, clock_.elapsed() - it->onlineSince) : -1;
}

QString PeerHub::peerStatus(const Peer &peer) const {
    if (!active_) return QStringLiteral("paused");
    if (peer.securityConflict) return QStringLiteral("identity-changed");
    if (!peer.online) return QStringLiteral("offline");
    if (peer.advertisedCertificate.isEmpty()) return QStringLiteral("upgrade-required");
    if (peer.deliveryFailures >= 2) return QStringLiteral("no-ack");
    if (peer.probeToken.isEmpty()) return QStringLiteral("nearby");
    if (routeReady(peer)) return QStringLiteral("direct");
    return peer.probeFailures >= 2 ? QStringLiteral("unreachable") : QStringLiteral("checking");
}

QVariantList PeerHub::messages() const {
    const auto it = peers_.constFind(selected_);
    if (it == peers_.cend()) return {};
    auto rows = MessageViewFlags::visible(it->messages);
    // Keep 'Queued' until a real acknowledgement. Hide Cancel during the
    // in-flight attempt without persisting an intermediate delivery state.
    if (const auto flight = textFlights_.value(selected_)) {
        const auto id = flight->property("nearlineTextMessage").toString();
        if (!id.isEmpty()) for (auto &entry : rows) {
            auto row = entry.toMap();
            if (row.value("messageId").toString() != id) continue;
            row.remove("canCancel");
            entry = row;
            break;
        }
    }
    return rows;
}

bool PeerHub::deleteSelectedChat() {
    const auto peerId = selected_;
    auto it = peers_.find(peerId);
    if (it == peers_.end() || (options_.savePreferences && options_.saveHistory && !history_.clear(peerId))) return false;
    for (const auto &row : std::as_const(it->messages)) removeAttachmentBytes(row);
    it->messages.clear();
    it->deliveryFailures = 0;
    it->retainedChat = false;
    it->discardedIncoming.clear();
    if (auto socket = textFlights_.take(peerId)) {
        socket->abort();
        socket->deleteLater();
    }
    selectPeer({});
    emit peersChanged();
    return true;
}

bool PeerHub::clearSelectedChat() {
    const auto peerId = selected_;
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return false;
    const auto discarded = ChatHistory::includeDiscarded(it->discardedIncoming, it->messages);
    if (options_.savePreferences && options_.saveHistory && !history_.clearContents(peerId, it->name, discarded))
        return false;
    it->discardedIncoming = discarded;
    it->retainedChat = true;
    for (const auto &row : std::as_const(it->messages)) removeAttachmentBytes(row);
    it->messages.clear();
    it->deliveryFailures = 0;
    if (auto socket = textFlights_.take(peerId)) {
        socket->abort();
        socket->deleteLater();
    }
    emit messagesChanged();
    emit peersChanged();
    emit statusTextChanged();
    return true;
}

bool PeerHub::forgetReceivedFiles(const QString &peerId, const QStringList &ids) {
    auto peer = peers_.find(peerId);
    if (peer == peers_.end() || selected_ != peerId) return false;
    const auto previous = peer->messages;
    const bool ok = history_.forgetReceivedFiles(peerId, peer->name, peer->messages, ids,
        options_.savePreferences && options_.saveHistory);
    for (qsizetype i = 0; i < previous.size(); ++i)
        if (peer->messages.at(i).toMap().value("fileRemoved").toBool()
            && !previous.at(i).toMap().value("fileRemoved").toBool()) removeAttachmentBytes(previous.at(i));
    emit messagesChanged();
    return ok;
}

QString PeerHub::selectedPeerName() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QString{} : it->name;
}

bool PeerHub::selectedPeerSupportsInteractions() const {
    const auto peer = peers_.constFind(selected_);
    return peer != peers_.cend() && peer->interactions;
}

QString PeerHub::statusText() const {
    if (!active_) return tr("Local discovery is paused.");
    if (!notice_.isEmpty()) return notice_;
    if (!server_.isListening() || discovery_.state() != QAbstractSocket::BoundState)
        return tr("Starting nearby discovery…");
    const auto it = peers_.constFind(selected_);
    if (it != peers_.cend()) {
        if (it->securityConflict) return tr("This device could not be verified. Nearline blocked the connection.");
        if (!it->online) return tr("This person is offline.");
        if (it->advertisedCertificate.isEmpty()) return tr("This device needs a Nearline update for encrypted chat.");
        if (it->deliveryFailures >= 2) return tr("Nearby device found, but it hasn’t confirmed delivery. The queued message will retry.");
        if (!routeReady(*it)) return it->probeFailures < 2 ? tr("Nearby device found. Checking the direct connection…")
            : tr("Nearby device found, but the direct connection is blocked. Check Wi-Fi isolation and firewall.");
        return tr("Encrypted direct chat · Local network");
    }
    int online = 0;
    for (const auto &peer : peers_) if (peer.online) ++online;
    return online == 0 ? tr("Looking for people on this network…")
                       : online == 1 ? tr("1 nearby device online") : tr("%1 nearby devices online").arg(online);
}

bool PeerHub::selectedPeerSupportsMutation() const {
    const auto peer = peers_.constFind(selected_);
    return peer != peers_.cend() && peer->messageMutation;
}

void PeerHub::setNotice(const QString &notice) {
    if (notice_ == notice) return;
    notice_ = notice;
    emit statusTextChanged();
}

void PeerHub::selectPeer(const QString &id) {
    const auto peer = peers_.constFind(id);
    if ((!id.isEmpty() && (peer == peers_.cend() || !peer->listed())) || id == selected_) return;
    selected_ = id;
    notice_.clear();
    emit selectedPeerChanged();
    emit attachmentUploadChanged();
    emit messagesChanged();
    emit statusTextChanged();
}

int PeerHub::advertisedTextLimit() const {
    // Loopback fixture only: model a legacy recipient without broadening
    // normal behavior or changing its trusted identity.
    if (!options_.savePreferences && !options_.loopbackTargets.isEmpty() && options_.loopbackLegacyTextLimit)
        return kLegacyTextBytes;
    return kMaxTextBytes;
}

QString PeerHub::pairingDeviceType() const {
    if (options_.loopbackSimulatedPhone && !options_.savePreferences && !options_.loopbackTargets.isEmpty())
        return QStringLiteral("mobile");
    return localDeviceType();
}

QJsonObject PeerHub::discoveryAnnouncement() const {
    QJsonObject announcement{{"protocol", kProtocol}, {"id", id_}, {"name", displayName_}, {"port", server_.serverPort()},
        {"deviceType", pairingDeviceType()}, {"nearbyPairing", true}, {"ds", deviceSessionReady_},
        {"attachments", true}, {"largeFiles", true}, {"fileStreamPort", localTransferPort_},
        {"interactions", kInteractionProtocolVersion}, {"messageMutation", true}, {"probeToken", probeToken_}, {"sessionAcks", true},
        {"avatarVersion", QString::fromLatin1(sharedAvatarHash_)},
        {"tlsCertificate", QString::fromLatin1(NearlineSecurity::deviceFingerprint().toHex())}};
    const auto fitPort = [&](const char *key, quint16 port) {
        if (!port) return;
        announcement.insert(key, port);
        if (QJsonDocument(announcement).toJson(QJsonDocument::Compact).size() > kMaxDiscovery)
            announcement.remove(key);
    };
    fitPort("lp", offlinePairingReady_ ? server_.serverPort() : 0);
    fitPort("tp", nearbyTaskPort_);
    if (announcement.contains("tp")) fitPort("tr", 1);
    if (announcement.contains("tr")) fitPort("tn", 1);
    return announcement;
}
QByteArray PeerHub::discoveryStamp() const {
    return QJsonDocument(discoveryAnnouncement()).toJson(QJsonDocument::Compact);
}

void PeerHub::broadcast() {
    if (!active_ || displayName_.isEmpty()) return;
    if (!server_.isListening() || discovery_.state() != QAbstractSocket::BoundState) return;
    const auto stamp = discoveryStamp();
    if (stamp.size() > kMaxDiscovery) return;
    // Once discovered, refresh the preferred route directly as well as over
    // broadcast. Directed heartbeats remain useful after one-way broadcast.
    for (const auto &peer : std::as_const(peers_)) {
        const auto discoveryPort = peer.discoveryRoutes.value(peer.address);
        if (peer.online && discoveryPort && localAddress(peer.address)
            && (options_.loopbackTargets.isEmpty() || !options_.loopbackTargets.contains(discoveryPort)))
            discovery_.writeDatagram(stamp, peer.address, discoveryPort);
    }
    if (!options_.loopbackTargets.isEmpty()) {
        for (quint16 port : options_.loopbackTargets) {
            if (port) discovery_.writeDatagram(stamp, QHostAddress::LocalHost, port);
        }
        return;
    }
    bool multicastSent = false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || (flags & QNetworkInterface::IsLoopBack)) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            if ((flags & QNetworkInterface::CanBroadcast) && !entry.broadcast().isNull()) {
                QNetworkDatagram packet(stamp, entry.broadcast(), options_.bindPort);
                packet.setSender(entry.ip(), options_.bindPort);
                packet.setInterfaceIndex(iface.index());
                discovery_.writeDatagram(packet);
            }
#ifndef Q_OS_IOS
            if (flags & QNetworkInterface::CanMulticast) {
                QNetworkDatagram packet(stamp, kNearbyGroup, options_.bindPort);
                packet.setSender(entry.ip(), options_.bindPort);
                packet.setInterfaceIndex(iface.index());
                packet.setHopLimit(1);
                multicastSent |= discovery_.writeDatagram(packet) == stamp.size();
            }
#endif
        }
    }
#ifndef Q_OS_IOS
    if (!multicastSent) discovery_.writeDatagram(stamp, kNearbyGroup, options_.bindPort);
#else
    Q_UNUSED(multicastSent);
#endif
    // A limited broadcast works on platforms that do not honor source/interface
    // pinning on datagrams, and lets two copies on one OS find one another.
    discovery_.writeDatagram(stamp, QHostAddress::Broadcast, options_.bindPort);
#ifdef Q_OS_LINUX
    discovery_.writeDatagram(stamp, QHostAddress("127.255.255.255"), options_.bindPort);
#endif
}

bool PeerHub::observePeer(const QJsonObject &json, const QHostAddress &sender,
                          const QHostAddress &local, quint16 discoveryPort, bool trustedRoute) {
    if (json.value("protocol").toString() != kProtocol || local.isNull()) return false;
    const auto candidate = json.value("id").toString();
    const int port = json.value("port").toInt();
    const auto name = cleanName(json.value("name").toString());
    const auto announcedToken = json.value("probeToken").toString();
    const auto token = isId(announcedToken) ? announcedToken : QString();
    const bool sessionAcks = !token.isEmpty() && json.value("sessionAcks").toBool();
    if (!isId(candidate) || candidate == id_ || port <= 0 || port > 65535) return false;
    auto found = peers_.find(candidate);
    const auto advertisedCertificate = decodeFingerprint(json.value("tlsCertificate"));
    const auto pin = nearbyPinnedCertificate(candidate);
    if (!pin.isEmpty() && !advertisedCertificate.isEmpty() && pin != advertisedCertificate) {
        if (found != peers_.end() && !found->securityConflict) {
            found->securityConflict = true;
            emit peersChanged();
            if (candidate == selected_) emit statusTextChanged();
        }
        return false;
    }
    if (!pin.isEmpty() && advertisedCertificate.isEmpty()) return false;
    if (found != peers_.end() && (found->online || clock_.elapsed() < found->recoveryUntil) && found->sessionAcks) {
        // An older portable copy can share the identity with the newer
        // foreground app, but it may not displace a live upgraded session.
        if (!sessionAcks) return false;
        if (found->probeToken != token && routeReady(*found) && !found->probeFailures) {
            // Check the selected process once when a competing announcement
            // appears. Keep it if live; otherwise a subsequent beacon can
            // replace it without waiting for the entire presence timeout.
            if (found->waitingReplacementToken != token) {
                found->waitingReplacementToken = token;
                found->lastProbeAt = -1;
                QTimer::singleShot(0, this, &PeerHub::probeKnownPeers);
            }
            return false;
        }
    }
    if (!trustedRoute && (token.isEmpty() || (found != peers_.end() && found->online
            && !found->sources.contains(sender) && found->probeToken != token))) return false;
    if (found == peers_.end()) {
        if (peers_.size() >= kMaxPeers) {
            auto oldest = peers_.end();
            for (auto it = peers_.begin(); it != peers_.end(); ++it) {
                const bool outbox = std::any_of(it->messages.cbegin(), it->messages.cend(), [](const QVariant &entry) {
                    return entry.toMap().value("_nearbyQueued").toBool();
                });
                if (!it->online && !it->linkedChat && !outbox && it.key() != selected_
                    && (oldest == peers_.end() || it->seen < oldest->seen)) oldest = it;
            }
            if (oldest == peers_.end()) return false;
            for (const auto &row : oldest->messages) removeAttachmentBytes(row);
            peers_.erase(oldest);
        }
        found = peers_.insert(candidate, Peer{});
        found->messages = history_.load(candidate);
        found->discardedIncoming = history_.discardedIncoming(candidate);
        found->retainedChat = !found->discardedIncoming.isEmpty();
    }
    const bool sessionChanged = found->probeToken != token;
    const bool newRoute = sessionChanged || !found->routes.contains(sender);
    if (newRoute && !sessionChanged && found->routes.size() >= kMaxRoutesPerPeer) return false;
    const bool becameOnline = trustedRoute && !found->online;
    const bool replyNeeded = trustedRoute && (becameOnline || sessionChanged || !found->sources.contains(sender));
    const bool endpointChanged = found->routes.value(sender) != quint16(port) || sessionChanged
        || found->advertisedCertificate != advertisedCertificate;
    if (endpointChanged && (found->address.isNull() || found->address == sender || sessionChanged)) {
        const auto flight = textFlights_.value(candidate);
        if (flight && (sessionChanged || (flight->property("nearlineTargetIp").toUInt() == sender.toIPv4Address()
            && flight->property("nearlineTargetPort").toUInt() != quint16(port)))) {
            textFlights_.remove(candidate);
            flight->abort();
            flight->deleteLater();
        }
        const auto probe = probeFlights_.take(candidate);
        if (probe) { probe->abort(); probe->deleteLater(); }
        found->proofAt = -1;
        found->recoveryUntil = -1;
        found->lastProbeAt = -1;
        found->probeFailures = 0;
        found->deliveryFailures = 0;
        found->verifiedAddress.clear();
    }
    if (sessionChanged) {
        found->authenticatedTaskPort = -1;
        // A newly running process is a new observed online session.
        found->onlineSince = clock_.elapsed();
        found->waitingReplacementToken.clear();
        found->routes.clear();
        found->discoveryRoutes.clear();
        found->localRoutes.clear();
        found->sources.clear();
    }
    found->routeObservedAt = clock_.elapsed();
    found->routes.insert(sender, quint16(port));
    found->localRoutes.insert(sender, local);
    if (trustedRoute) found->sources.insert(sender);
    if (discoveryPort > 0) found->discoveryRoutes.insert(sender, discoveryPort);
    if (replyNeeded && !displayName_.isEmpty() && discoveryPort > 0) {
        const auto response = discoveryStamp();
        if (response.size() <= kMaxDiscovery)
            discovery_.writeDatagram(response, sender, discoveryPort);
    }
    const bool preferSender = becameOnline || sessionChanged || found->address.isNull() || found->address == sender;
    const int advertised = json.value("fileStreamPort").toInt();
    const quint16 transferPort = advertised > 0 && advertised <= 65535 ? quint16(advertised) : 0;
    const bool deviceSessionSupported = json.value("ds").isBool();
    const bool deviceSessionReady = json.value("ds").toBool();
    const auto readPort = [&](const char *key) -> quint16 {
        const auto value = json.value(key).toInt();
        return value > 0 && value <= 65535 ? quint16(value) : 0;
    };
    const auto offlinePairPort = readPort("lp"), nearbyTaskPort = readPort("tp");
    const bool nearbyTaskReminders = nearbyTaskPort && readPort("tr") == 1;
    const bool nearbyTaskStatus = nearbyTaskReminders && readPort("tn") == 1;
    const auto announcedPhoto = validAvatarDigest(json.value("avatarVersion"));
    const bool interactions = json.value("interactions").toInt() == kInteractionProtocolVersion;
    const bool mutation = json.value("messageMutation").toBool() && interactions;
    const auto type = validDeviceType(json.value("deviceType"));
    const bool changed = found->securityConflict || found->deviceType != type || (preferSender && found->address != sender)
        || found->avatarHash != announcedPhoto || becameOnline || found->name != name
        || found->transferPort != transferPort || found->deviceSessionReady != deviceSessionReady || found->deviceSessionSupported != deviceSessionSupported
        || found->interactions != interactions || found->offlinePairPort != offlinePairPort || found->nearbyTaskPort != nearbyTaskPort
        || found->nearbyTaskReminders != nearbyTaskReminders || found->nearbyTaskStatus != nearbyTaskStatus || found->messageMutation != mutation || endpointChanged;
    found->name = name;
    found->deviceType = type;
    found->advertisedCertificate = advertisedCertificate;
    if (preferSender) {
        found->address = sender;
        found->port = quint16(port);
    }
    found->probeToken = token;
    found->sessionAcks = sessionAcks;
    found->canAttach = json.value("attachments").toBool();
    found->largeFiles = json.value("largeFiles").toBool();
    found->interactions = interactions;
    found->messageMutation = mutation;
    found->transferPort = transferPort;
    found->deviceSessionReady = deviceSessionReady;
    found->deviceSessionSupported = deviceSessionSupported;
    found->offlinePairPort = offlinePairPort;
    found->nearbyTaskPort = nearbyTaskPort;
    found->nearbyTaskReminders = nearbyTaskReminders;
    found->nearbyTaskStatus = nearbyTaskStatus;
    found->avatarHash = announcedPhoto;
    if (trustedRoute) {
        found->online = true;
        found->seen = clock_.elapsed();
        if (becameOnline) found->onlineSince = found->seen;
    }
    if (becameOnline) emit peerPresenceChanged(candidate, name, true);
    if (changed) {
        emit peersChanged();
        emit statusTextChanged();
        if (candidate == selected_) emit selectedPeerChanged();
    }
    if (changed || newRoute) QTimer::singleShot(0, this, [this] { probeKnownPeers(); flushQueuedText(); });
    return true;
}

void PeerHub::receiveDiscovery() {
    if (!active_) return;
    int handled = 0;
    while (discovery_.hasPendingDatagrams() && handled++ < 64) {
        if (discovery_.pendingDatagramSize() > kMaxDiscovery) {
            discovery_.receiveDatagram(1);
            continue;
        }
        const auto packet = discovery_.receiveDatagram(kMaxDiscovery);
        if (!options_.loopbackTargets.isEmpty() && options_.dropLoopbackDiscovery) continue;
        const auto local = linkSource(packet.senderAddress(), packet.interfaceIndex(), packet.destinationAddress());
        if (!local.isNull())
            observePeer(decode(packet.data()), packet.senderAddress(), local, quint16(packet.senderPort()), true);
    }
    if (discovery_.hasPendingDatagrams()) QTimer::singleShot(0, this, &PeerHub::receiveDiscovery);
}

bool PeerHub::routeReady(const Peer &peer) const {
    return peer.online && !peer.securityConflict && !peer.advertisedCertificate.isEmpty()
        && peer.proofAt >= 0 && peer.verifiedAddress == peer.address && clock_.elapsed() - peer.proofAt < options_.expiryMs;
}

void PeerHub::probeKnownPeers() {
    if (!active_ || !server_.isListening() || displayName_.isEmpty()) return;
    auto ids = peers_.keys();
    std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
        return peers_.constFind(a)->lastProbeAt < peers_.constFind(b)->lastProbeAt;
    });
    const auto now = clock_.elapsed();
    const int interval = qMax(90, qMin(options_.heartbeatMs * 2, options_.expiryMs / 2));
    for (const auto &peerId : ids) {
        if (probeFlights_.size() >= kMaxProbeFlights) return;
        auto peer = peers_.find(peerId);
        if (peer == peers_.end() || peer->advertisedCertificate.isEmpty()
            || peer->probeToken.isEmpty() || peer->routes.isEmpty()
            || (now - peer->routeObservedAt > options_.expiryMs * 3LL && now >= peer->recoveryUntil)
            || probeFlights_.value(peerId) || (peer->lastProbeAt >= 0 && now - peer->lastProbeAt < interval)) continue;
        auto choices = peer->routes.keys();
        std::sort(choices.begin(), choices.end(), [](const auto &a, const auto &b) {
            return a.toIPv4Address() < b.toIPv4Address();
        });
        if (choices.removeOne(peer->address)) choices.prepend(peer->address);
        const auto at = peer->probeRouteOffset % choices.size();
        peer->probeRouteOffset = (at + 1) % choices.size();
        const auto address = choices.at(at);
        peer->lastProbeAt = now;
        probePeer(peerId, address, peer->routes.value(address), peer->localRoutes.value(address), peer->probeToken);
    }
}

void PeerHub::probePeer(const QString &peerId, const QHostAddress &address, quint16 port,
                        const QHostAddress &source, const QString &token) {
    const auto local = linkSource(address, 0, source);
    if (!port || local.isNull()) return;
    const auto proposed = peers_.value(peerId).advertisedCertificate;
    const auto pinned = nearbyPinnedCertificate(peerId);
    if (!pinned.isEmpty() && pinned != proposed) return;
    auto *socket = NearlineSecurity::newDirectSocket(this, proposed);
    if (!socket) return;
    socket->setReadBufferSize(kMaxTextFrame + 2);
    probeFlights_.insert(peerId, socket);
    const auto challenge = newId();
    auto request = discoveryAnnouncement();
    request["type"] = "nearby-probe";
    request["taskSyncPort"] = nearbyTaskPort_;
    request["appVersion"] = QCoreApplication::applicationVersion();
    request["maxChatTextBytes"] = advertisedTextLimit();
    request["to"] = peerId;
    request["messageId"] = challenge;
    request["targetToken"] = token;
    appendLinkedProfileMetadata(request);
    const auto bytes = frame(request);
    const auto finish = [this, socket, peerId, address, port, token, proposed](bool confirmed, const QJsonObject &metadata = {}) {
        if (probeFlights_.value(peerId) != socket) return;
        if (!confirmed) qCDebug(nearbyDelivery) << "Nearby proof did not complete:" << socket->error() << socket->errorString();
        probeFlights_.remove(peerId);
        auto peer = peers_.find(peerId);
        if (peer != peers_.end() && peer->probeToken == token && peer->routes.value(address) == port) {
            if (confirmed && pinNearbyCertificate(peerId, proposed)) {
                const auto previousStatus = peerStatus(*peer);
                const bool addressChanged = peer->address != address;
                const bool becameOnline = !peer->online;
                const auto name = peer->name;
                peer->securityConflict = false;
                peer->address = address;
                peer->port = port;
                peer->verifiedAddress = address;
                peer->proofAt = peer->seen = peer->routeObservedAt = clock_.elapsed();
                peer->recoveryUntil = -1;
                peer->probeFailures = 0;
                peer->probeRouteOffset = 0;
                peer->sources.insert(address);
                peer->online = true;
                const bool metadataChanged = observeAuthenticatedMetadata(peerId, *peer, metadata);
                if (becameOnline) {
                    peer->onlineSince = peer->seen;
                    emit peerPresenceChanged(peerId, name, true);
                }
                if (addressChanged || becameOnline || metadataChanged || previousStatus != peerStatus(*peer)) {
                    emit peersChanged();
                    emit statusTextChanged();
                    if (peerId == selected_) emit selectedPeerChanged();
                }
                QTimer::singleShot(0, this, &PeerHub::flushQueuedText);
                if (metadataChanged) QTimer::singleShot(0, this, &PeerHub::refreshPeerPhotos);
            } else if (active_) {
                const auto previousStatus = peerStatus(*peer);
                peer->probeFailures = qMin(3, peer->probeFailures + 1);
                if (previousStatus != peerStatus(*peer)) emit peersChanged();
                if (peerId == selected_ && !routeReady(*peer)) emit statusTextChanged();
            }
        }
        socket->abort();
        socket->deleteLater();
    };
    QObject::connect(socket, &QSslSocket::encrypted, this, [socket, bytes, finish] {
        if (!socket->property("nearlineTlsVerified").toBool() || socket->write(bytes) != bytes.size()) finish(false);
    });
    const auto pending = std::make_shared<QByteArray>();
    const auto consume = [this, socket, pending, finish, peerId, challenge, token] {
        const auto result = readFrame(socket, *pending, kMaxTextFrame);
        if (result == FrameStatus::Pending) return;
        const auto reply = result == FrameStatus::Ready ? decode(pending->chopped(1)) : QJsonObject{};
        finish(reply.value("protocol").toString() == kProtocol && reply.value("type").toString() == "nearby-proof"
            && reply.value("from").toString() == peerId && reply.value("to").toString() == id_
            && reply.value("messageId").toString() == challenge && reply.value("probeToken").toString() == token, reply);
    };
    const auto closed = [socket, consume, finish] {
        if (socket->bytesAvailable()) consume();
        finish(false);
    };
    connect(socket, &QTcpSocket::readyRead, this, consume);
    connect(socket, &QTcpSocket::disconnected, this, closed);
    connect(socket, &QTcpSocket::errorOccurred, this, [closed](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError) closed();
    });
    QTimer::singleShot(kProbeTimeoutMs, socket, [finish] { finish(false); });
    if (!NearlineSecurity::bindDirectSource(socket, local)) { finish(false); return; }
    socket->connectToHostEncrypted(address.toString(), port);
}

void PeerHub::expirePeers() {
    bool changed = false;
    const auto now = clock_.elapsed();
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        auto &peer = it.value();
        if (peer.profileClaimAt >= 0 && now - peer.profileClaimAt >= options_.expiryMs
                && (!peer.profileOwnerId.isEmpty() || !peer.linkedProfileMembers.isEmpty())) {
            peer.profileOwnerId.clear();
            peer.profileOwnerPin.clear();
            peer.linkedProfileMembers.clear();
            peer.profileClaimAt = -1;
            changed = true;
        }
        if (peer.online && now - peer.seen >= options_.expiryMs) {
            savePeerMetadata(it.key(), peer, true);
            peer.online = false;
            const auto priorAddress = peer.verifiedAddress;
            const auto priorPort = peer.routes.value(priorAddress);
            // After a short suspend or Wi-Fi interruption, UDP may still
            // be filtered while the direct socket route works. Keep only the
            // recently challenge-verified endpoint, and show it as offline
            // until that same running peer answers a fresh challenge.
            const auto deadline = peer.proofAt + options_.expiryMs * 6LL;
            const auto local = peer.sessionAcks && peer.proofAt >= 0 && priorPort && now < deadline
                ? linkSource(priorAddress, 0, peer.localRoutes.value(priorAddress)) : QHostAddress{};
            peer.routes.clear();
            peer.discoveryRoutes.clear();
            peer.localRoutes.clear();
            peer.sources.clear();
            peer.recoveryUntil = -1;
            if (!local.isNull()) {
                peer.routes.insert(priorAddress, priorPort);
                peer.localRoutes.insert(priorAddress, local);
                peer.recoveryUntil = deadline;
            } else {
                peer.routeObservedAt = -1;
            }
            peer.lastProbeAt = -1;
            peer.proofAt = -1;
            peer.verifiedAddress.clear();
            peer.probeFailures = 0;
            peer.routeOffset = peer.probeRouteOffset = 0;
            changed = true;
            emit peerPresenceChanged(it.key(), peer.name, false);
        } else if (!peer.online && peer.recoveryUntil >= 0 && now >= peer.recoveryUntil) {
            // Do not retain a stale address or carry it across networks.
            // A newly observed route can still be learned from discovery.
            peer.recoveryUntil = -1;
            if (now - peer.routeObservedAt >= options_.expiryMs * 3LL) {
                peer.routes.clear();
                peer.localRoutes.clear();
                peer.discoveryRoutes.clear();
                peer.sources.clear();
            }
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
    // A replay of cleared history is acknowledged but never displayed.
    if (!outgoing && it->discardedIncoming.contains(messageId)) return true;
    for (const auto &entry : it->messages) {
        const auto message = entry.toMap();
        if (message.value("messageId").toString() == messageId
            && message.value("outgoing").toBool() == outgoing) return true;
    }
    QVariantList next = it->messages;
    QVariantList displaced;
    const auto settled = [](const QVariant &entry) {
        const auto row = entry.toMap();
        return !row.value("_nearbyQueued").toBool() && !row.contains("_nearbyMutationOp")
            && !(row.value("streamed").toBool() && row.value("delivery") == QStringLiteral("sending"));
    };
    auto omit = qsizetype(std::count_if(next.cbegin(), next.cend(), settled)) - kMaxHistory + 1;
    for (qsizetype i = 0; omit > 0 && i < next.size();) {
        if (settled(next.at(i))) { displaced.push_back(next.takeAt(i)); --omit; }
        else ++i;
    }
    auto row = payload;
    row["outgoing"] = outgoing;
    row["peerId"] = peerId;
    row["messageId"] = messageId;
    row["delivery"] = delivery;
    row["time"] = QDateTime::currentDateTime().toString("HH:mm");
    row["receivedAt"] = QDateTime::currentMSecsSinceEpoch();
    if (!outgoing && !row.value("streamed").toBool()) row["homeUnread"] = true;
    row["_sequence"] = ++sequence_;
    history_.archive(peerId, row);
    const bool inlineAttachment = (row.value("kind") == QStringLiteral("file")
            || row.value("kind") == QStringLiteral("voice")) && !row.value("streamed").toBool();
    const bool persist = options_.savePreferences && options_.saveHistory;
    if (persist && inlineAttachment && row.value("archivePath").toString().isEmpty()) return false;
    next.push_back(row);
    const bool saved = history_.save(peerId, it->name, next);
    row.remove("_newArchive");
    next.back() = row;
    if (persist && (row.value("kind") == QStringLiteral("text") || inlineAttachment
                    || row.value("_streamQueued").toBool()) && !saved) {
        qCWarning(nearbyDelivery) << "Could not persist message in local history.";
        return false;
    }
    for (const auto &entry : std::as_const(displaced)) removeAttachmentBytes(entry);
    attachmentHistoryBytes_ += row.value("data").toString().size();
    const auto name = it->name;
    const bool firstMessage = it->messages.isEmpty();
    it->messages = std::move(next);
    if (firstMessage) savePeerMetadata(peerId, *it, true);
    emit peersChanged();
    if (!outgoing && !payload.value("streamed").toBool()) {
        const auto kind = payload.value("kind").toString();
        emit incomingMessage(name, kind);
        emit incomingMessageDetail(peerId, name, kind,
            payload.value(kind == QStringLiteral("text") ? "text" : "name").toString());
    }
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
            if (row.value("delivery") == QStringLiteral("read") && delivery == QStringLiteral("sent")) return;
            row["delivery"] = delivery;
            if (delivery == QStringLiteral("sent") || delivery == QStringLiteral("failed")
                || delivery == QStringLiteral("canceled")) {
                row.remove("_nearbyQueued");
                row.remove("_queueBytes");
            }
            if (row.value("_nearbyQueued").toBool())
                row["canCancel"] = delivery == QStringLiteral("queued");
            else row.remove("canCancel");
            entry = row;
            history_.save(peerId, it->name, it->messages);
            if (delivery == QStringLiteral("failed")) emit deliveryFailed(it->name);
            if (selected_ == peerId) emit messagesChanged();
            break;
        }
    }
}

bool PeerHub::setInteractionRow(const QString &peerId, qsizetype position, const QVariantMap &row, bool notify) {
    auto peer = peers_.find(peerId);
    if (peer == peers_.end() || position < 0 || position >= peer->messages.size()) return false;
    auto next = peer->messages;
    next[position] = row;
    if (options_.savePreferences && options_.saveHistory && !history_.save(peerId, peer->name, next)) return false;
    auto clean = row;
    clean.remove("_newArchive");
    next[position] = clean;
    peer->messages = std::move(next);
    if (notify && selected_ == peerId) emit messagesChanged();
    return true;
}

bool PeerHub::setMessagePinnedHere(const QString &id, bool pinned) {
    const auto peer = peers_.constFind(selected_);
    if (!isId(id) || peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != id || MessageViewFlags::hidden(row)) continue;
        row["pinnedLocal"] = pinned;
        return setInteractionRow(selected_, i, row, true);
    }
    return false;
}

bool PeerHub::hideMessageHere(const QString &id) {
    const auto peer = peers_.constFind(selected_);
    if (!isId(id) || peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != id || MessageViewFlags::hidden(row)) continue;
        MessageViewFlags::hide(row);
        if (!setInteractionRow(selected_, i, row, true)) return false;
        emit peersChanged();
        return true;
    }
    return false;
}

bool PeerHub::editMessageForEveryone(const QString &id, const QString &text) {
    return mutateOutgoing(id, text.trimmed(), false);
}
bool PeerHub::deleteMessageForEveryone(const QString &id) {
    return mutateOutgoing(id, {}, true);
}

bool PeerHub::mutateOutgoing(const QString &id, const QString &text, bool deleted) {
    const auto peerId = selected_;
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->messageMutation || !isId(id)
        || (!deleted && (!validText(text) || text.toUtf8().size() > peer->maxChatTextBytes))) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        const auto before = peer->messages.at(i);
        auto row = before.toMap();
        if (row.value("messageId") != id || !row.value("outgoing").toBool()
            || MessageViewFlags::hidden(row)) continue;
        const auto delivery = row.value("delivery").toString();
        if (delivery != QStringLiteral("sent") && delivery != QStringLiteral("read")) return false;
        if (!deleted && row.value("kind") != QStringLiteral("text")) return false;
        if (!deleted && row.value("text") == text) return true;
        const int revision = row.value("_mutationRevision").toInt() + 1;
        if (revision < 1 || revision > kMaxReactionRevision) return false;
        row["_mutationRevision"] = revision;
        row["_nearbyMutationOp"] = newId();
        if (deleted) MessageViewFlags::tombstone(row);
        else { row["text"] = text; row["messageEdited"] = true; }
        if (!setInteractionRow(peerId, i, row, true)) return false;
        if (deleted) removeAttachmentBytes(before);
        emit peersChanged();
        flushQueuedText();
        return true;
    }
    return false;
}

bool PeerHub::applyMessageMutation(const QString &peerId, const QString &id, const QString &text,
                                    bool deleted, int revision) {
    if (!isId(id) || revision < 1 || revision > kMaxReactionRevision
        || (deleted ? !text.isEmpty() : !validText(text))) return false;
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        const auto before = peer->messages.at(i);
        auto row = before.toMap();
        // An authenticated peer can mutate only the rows it originally sent.
        if (row.value("messageId") != id || row.value("outgoing").toBool()) continue;
        if (row.value("messageDeleted").toBool() || row.value("_mutationRevision").toInt() >= revision)
            return true;
        if (!deleted && row.value("kind") != QStringLiteral("text")) return false;
        row["_mutationRevision"] = revision;
        if (deleted) MessageViewFlags::tombstone(row);
        else { row["text"] = text; row["messageEdited"] = true; }
        if (!setInteractionRow(peerId, i, row, true)) return false;
        if (deleted) removeAttachmentBytes(before);
        emit peersChanged();
        return true;
    }
    // Never create a message from an operation, including replays after clear.
    return true;
}

void PeerHub::markHomeRead(const QString &messageId) {
    const auto peerId = selected_;
    auto peer = peers_.find(peerId);
    if (peer == peers_.end() || !isId(messageId)) return;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != messageId || row.value("outgoing").toBool()) continue;
        if (!row.remove("homeUnread")) return;
        if (setInteractionRow(peerId, i, row, false)) emit peersChanged();
        return;
    }
}

bool PeerHub::markChatRead(const QString &peerId) { return markReadRows(peerId, {}, true); }

bool PeerHub::markVisibleRead(const QString &peerId, const QStringList &ids) {
    return markReadRows(peerId, ids, false);
}

bool PeerHub::markReadRows(const QString &peerId, const QStringList &ids, bool all) {
    if (!all && ids.isEmpty()) return true;
    const QSet<QString> selected(ids.cbegin(), ids.cend());
    auto peer = peers_.find(peerId);
    if (peer == peers_.end()) return false;
    auto next = peer->messages;
    bool modified = false;
    for (auto &entry : next) {
        auto row = entry.toMap();
        const auto id = row.value("messageId").toString();
        if (!row.value("homeUnread").toBool() || row.value("outgoing").toBool()
            || (!all && !selected.contains(id))) continue;
        row.remove("homeUnread");
        if (peer->interactions && isId(id) && !row.value("_nearbyReadConfirmed").toBool()
            && !row.contains("_nearbyReadOp")) row["_nearbyReadOp"] = newId();
        entry = row;
        modified = true;
    }
    if (!modified) return true;
    if (options_.savePreferences && options_.saveHistory && !history_.save(peerId, peer->name, next)) return false;
    peer->messages = std::move(next);
    if (selected_ == peerId) emit messagesChanged();
    emit peersChanged();
    flushQueuedText();
    return true;
}

void PeerHub::notifyRead(const QString &messageId) {
    const auto peerId = selected_;
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->interactions || !isId(messageId)) return;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != messageId || row.value("outgoing").toBool()) continue;
        if (row.value("_nearbyReadConfirmed").toBool() || row.contains("_nearbyReadOp")) return;
        row["_nearbyReadOp"] = newId();
        if (setInteractionRow(peerId, i, row, false)) flushQueuedText();
        return;
    }
}

bool PeerHub::react(const QString &messageId, const QString &emoji) {
    const auto peerId = selected_;
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->interactions || !isId(messageId) || !validReaction(emoji))
        return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != messageId) continue;
        if (row.value("myReaction").toString() == emoji) return true;
        const int revision = row.value("_myReactionRevision").toInt() + 1;
        if (revision < 1 || revision > kMaxReactionRevision) return false;
        if (emoji.isEmpty()) row.remove("myReaction");
        else row["myReaction"] = emoji;
        row["_myReactionRevision"] = revision;
        row["_nearbyReactionOp"] = newId();
        if (!setInteractionRow(peerId, i, row, true)) return false;
        flushQueuedText();
        return true;
    }
    return false;
}

bool PeerHub::applyInteraction(const QString &peerId, const QString &targetId, const QString &targetOwner,
                               const QString &event, const QString &emoji, int revision) {
    const bool targetOutgoing = targetOwner == id_;
    const bool read = event == QStringLiteral("read");
    if (!isId(targetId) || (!targetOutgoing && targetOwner != peerId)
        || (read && !targetOutgoing)
        || (!read && (event != QStringLiteral("reaction") || revision < 1
                      || revision > kMaxReactionRevision || !validReaction(emoji)))) return false;
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != targetId || row.value("outgoing").toBool() != targetOutgoing) continue;
        if (read) {
            if (row.value("delivery") == QStringLiteral("read")) return true;
            // A streamed transfer still needs its separate completion ACK to
            // attach its local copy and end the progress row. Preserve early Seen.
            if (row.value("streamed").toBool() && row.value("delivery") == QStringLiteral("failed")) return true;
            if (!(row.value("streamed").toBool() && row.value("delivery") == QStringLiteral("sending")))
                row["delivery"] = QStringLiteral("read");
            row["seenBy"] = QStringList{peer->name};
            row.remove("_nearbyQueued");
            row.remove("_queueBytes");
            row.remove("canCancel");
        } else {
            if (row.value("_peerReactionRevision").toInt() >= revision) return true;
            row["_peerReactionRevision"] = revision;
            if (emoji.isEmpty()) row.remove("peerReaction");
            else row["peerReaction"] = emoji;
        }
        return setInteractionRow(peerId, i, row, true);
    }
    // A deleted/trimmed message must never be recreated by its metadata.
    return true;
}

void PeerHub::acknowledgeInteraction(const QString &peerId, const QString &operationId) {
    const auto peer = peers_.constFind(peerId);
    if (peer == peers_.cend()) return;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("_nearbyReadOp") == operationId) {
            row.remove("_nearbyReadOp");
            row["_nearbyReadConfirmed"] = true;
        } else if (row.value("_nearbyReactionOp") == operationId) {
            row.remove("_nearbyReactionOp");
        } else if (row.value("_nearbyMutationOp") == operationId) {
            row.remove("_nearbyMutationOp");
        } else {
            continue;
        }
        setInteractionRow(peerId, i, row, false);
        return;
    }
}

void PeerHub::setSharedProfilePhoto(QByteArray jpeg) {
    savedSharedAvatar_ = std::move(jpeg);
    if (!temporaryProfile()) applyEffectiveProfile(savedDisplayName_, savedSharedAvatar_, {});
}

void PeerHub::savePeerMetadata(const QString &id, Peer &peer, bool force) {
    if (!options_.savePreferences || !options_.saveHistory || (peer.messages.isEmpty() && !peer.retainedChat)
        || nearbyPinnedCertificate(id).isEmpty() || !peer.lastSeenWallMs) return;
    if (!force && peer.metadataSavedAt >= 0 && clock_.elapsed() - peer.metadataSavedAt < 30'000) return;
    history_.saveContactMetadata(id, QVariantMap{{"lastSeen", peer.lastSeenWallMs},
        {"type", peer.deviceType}, {"version", peer.appVersion}, {"maxChatTextBytes", peer.maxChatTextBytes},
        {"photo", QString::fromLatin1(peer.cachedAvatar.toBase64())}});
    peer.metadataSavedAt = clock_.elapsed();
}

bool PeerHub::observeAuthenticatedMetadata(const QString &id, Peer &peer, const QJsonObject &metadata) {
    const bool firstSeen = !peer.lastSeenWallMs;
    peer.lastSeenWallMs = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;
    if (!metadata.isEmpty()) {
        const auto version = DeviceVersion::validated(metadata.value("appVersion"));
        if (peer.appVersion != version) { peer.appVersion = version; changed = true; }
        const int maxText = qBound(kLegacyTextBytes, metadata.value("maxChatTextBytes").toInt(kLegacyTextBytes), kMaxTextBytes);
        if (peer.maxChatTextBytes != maxText) { peer.maxChatTextBytes = maxText; changed = true; }
    }
    if (metadata.contains("nearbyPairing") || metadata.contains("appVersion")) {
        const auto verifiedName = normalizedDisplayName(metadata.value("name").toString());
        const auto verifiedType = metadata.value("deviceType").toString();
        const auto capable = metadata.value("nearbyPairing").toBool() && !verifiedName.isEmpty()
            && (verifiedType == "desktop" || verifiedType == "mobile");
        if (peer.verifiedPairingName != verifiedName || peer.verifiedPairingType != verifiedType
            || peer.verifiedPairingSupport != capable) {
            peer.verifiedPairingName = verifiedName;
            peer.verifiedPairingType = verifiedType;
            peer.verifiedPairingSupport = capable;
            changed = true;
        }
    }
    if (!metadata.isEmpty()) {
        // This is a full snapshot on every authenticated probe. An omitted or
        // invalid assertion, including from an older app, revokes grouping.
        QString ownerId;
        QByteArray ownerPin;
        QHash<QString, QByteArray> members;
        if (peer.verifiedPairingType == QStringLiteral("mobile")) {
            const auto claim = metadata.value("linkedProfileOwner").toObject();
            const auto candidate = claim.value("id").toString();
            const auto pin = decodeFingerprint(claim.value("pin"));
            if (isId(candidate) && candidate != id && !pin.isEmpty()) {
                ownerId = candidate;
                ownerPin = pin;
            }
        } else if (peer.verifiedPairingType == QStringLiteral("desktop")) {
            const auto roster = metadata.value("linkedProfileMembers").toObject();
            if (roster.size() <= kMaxProfileMembers) {
                for (auto it = roster.begin(); it != roster.end(); ++it) {
                    const auto pin = decodeFingerprint(it.value());
                    if (isId(it.key()) && it.key() != id && !pin.isEmpty())
                        members.insert(it.key(), pin);
                }
            }
        }
        // A fresh proof can restore a relation if its metadata expired
        // between probes without an offline transition.
        const bool expired = peer.profileClaimAt < 0 || clock_.elapsed() - peer.profileClaimAt >= options_.expiryMs;
        if (ownerId != peer.profileOwnerId || ownerPin != peer.profileOwnerPin || members != peer.linkedProfileMembers
                || (expired && (!ownerId.isEmpty() || !members.isEmpty()))) changed = true;
        peer.profileOwnerId = std::move(ownerId);
        peer.profileOwnerPin = std::move(ownerPin);
        peer.linkedProfileMembers = std::move(members);
        peer.profileClaimAt = clock_.elapsed();
    }
    if (metadata.contains("taskSyncPort")) {
        const int port = metadata.value("taskSyncPort").toInt(-1);
        if (port >= 0 && port <= 65535 && peer.authenticatedTaskPort != port) {
            peer.authenticatedTaskPort = port;
            changed = true;
        }
    }
    if (metadata.value("ds").isBool()) {
        const auto ready = metadata.value("ds").toBool();
        if (!peer.deviceSessionSupported || peer.deviceSessionReady != ready) {
            peer.deviceSessionSupported = true;
            peer.deviceSessionReady = ready;
            changed = true;
        }
    }
    const auto field = metadata.value("avatarVersion");
    const auto hash = validAvatarDigest(field);
    if (field.isString() && (field.toString().isEmpty() || !hash.isEmpty())) {
        if (!peer.trustedAvatarKnown || peer.trustedAvatarHash != hash) {
            peer.trustedAvatarHash = hash;
            peer.trustedAvatarKnown = true;
            peer.avatarRequestedAt = -1;
            // Do not discard the old photo unless the authenticated peer
            // explicitly removed it, or a verified replacement arrives.
            if (hash.isEmpty()) {
                peer.cachedAvatar.clear();
                peer.cachedAvatarHash.clear();
            }
            changed = true;
        }
    }
    savePeerMetadata(id, peer, firstSeen || changed);
    return firstSeen || changed;
}

void PeerHub::refreshPeerPhotos() {
    if (!active_) return;
    const auto now = clock_.elapsed();
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (avatarRequests_.size() >= 3) break;
        const auto expected = it->trustedAvatarKnown ? it->trustedAvatarHash : it->avatarHash;
        if (!it->online || !routeReady(*it) || avatarRequests_.contains(it.key())
                || expected == it->cachedAvatarHash
                || (it->avatarRequestedAt >= 0 && now - it->avatarRequestedAt < 30'000)) continue;
        it->avatarRequestedAt = now;
        avatarRequests_.insert(it.key());
        fetchProfilePhoto(it.key(), 6, true);
    }
}

void PeerHub::requestProfilePhoto(const QString &peerId) {
    auto peer = peers_.find(peerId);
    if (peer == peers_.end()) { emit profilePhotoReady(peerId, {}); return; }
    const auto expected = peer->trustedAvatarKnown ? peer->trustedAvatarHash : peer->avatarHash;
    if (!active_ || !peer->online || expected == peer->cachedAvatarHash
        || !localAddress(peer->address)) {
        emit profilePhotoReady(peerId, SharedAvatar::url(peer->cachedAvatar));
        return;
    }
    if (!avatarRequests_.contains(peerId) && avatarRequests_.size() >= 3) {
        emit profilePhotoReady(peerId, SharedAvatar::url(peer->cachedAvatar));
        return;
    }
    avatarSubscribers_.insert(peerId);
    if (avatarRequests_.contains(peerId)) return;
    peer->avatarRequestedAt = clock_.elapsed();
    avatarRequests_.insert(peerId);
    fetchProfilePhoto(peerId, 40, true);
}

void PeerHub::fetchProfilePhoto(const QString &peerId, int waitBudget, bool retry) {
    if (!avatarRequests_.contains(peerId)) return;
    const auto complete = [this, peerId](const QUrl &photo) {
        avatarRequests_.remove(peerId);
        if (avatarSubscribers_.remove(peerId))
            emit profilePhotoReady(peerId, photo.isEmpty() ? SharedAvatar::url(peers_.value(peerId).cachedAvatar) : photo);
    };
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->online
        || peer->securityConflict || peer->advertisedCertificate.isEmpty()
        || !localAddress(peer->address)) { complete({}); return; }

    // Seeing an avatar announcement does not mean the two-way TLS proof has
    // finished. Wait for the authenticated route, never fetch from the beacon alone.
    if (!routeReady(*peer) || nearbyPinnedCertificate(peerId).isEmpty()) {
        if (waitBudget <= 0) { complete({}); return; }
        probeKnownPeers();
        QTimer::singleShot(90, this, [this, peerId, waitBudget, retry] {
            fetchProfilePhoto(peerId, waitBudget - 1, retry);
        });
        return;
    }

    auto *socket = NearlineSecurity::newDirectSocket(this, nearbyPinnedCertificate(peerId));
    if (!socket) { complete({}); return; }
    socket->setReadBufferSize(SharedAvatar::maxEncoded + 1024);
    const auto messageId = newId();
    const auto finished = std::make_shared<bool>(false);
    const auto finish = [this, socket, peerId, finished, retry, complete](const QUrl &photo, bool transient = false) {
        if (std::exchange(*finished, true)) return;
        const bool mayRetry = transient && retry && !socket->property("nearlineTlsRejected").toBool();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        if (mayRetry) {
            QTimer::singleShot(120, this, [this, peerId] { fetchProfilePhoto(peerId, 20, false); });
        } else {
            complete(photo);
        }
    };
    connect(socket, &QSslSocket::encrypted, this, [this, socket, peerId, messageId, finish] {
        if (!socket->property("nearlineTlsVerified").toBool()) { finish({}); return; }
        const auto bytes = frame(QJsonObject{{"protocol", kProtocol}, {"type", "avatar-request"},
            {"from", id_}, {"to", peerId}, {"messageId", messageId}, {"fromToken", probeToken_}});
        if (socket->write(bytes) != bytes.size()) finish({}, true);
    });
    const auto pending = std::make_shared<QByteArray>();
    const auto consume = [this, socket, peerId, messageId, finish, pending, finished] {
        if (*finished) return;
        const auto state = readFrame(socket, *pending, SharedAvatar::maxEncoded + 1023);
        if (state == FrameStatus::Pending) return;
        if (state != FrameStatus::Ready) { finish({}); return; }
        const auto avatar = decode(pending->chopped(1), SharedAvatar::maxEncoded + 1023);
        if (avatar.value("protocol").toString() != kProtocol || avatar.value("type").toString() != "avatar-response"
            || avatar.value("from").toString() != peerId || avatar.value("to").toString() != id_
            || avatar.value("messageId").toString() != messageId) { finish({}); return; }
        const auto encoded = avatar.value("image");
        const auto jpeg = SharedAvatar::decode(encoded.toString());
        auto current = peers_.find(peerId);
        if (current == peers_.end() || current->securityConflict || !encoded.isString()) { finish({}); return; }
        const auto expected = current->trustedAvatarKnown ? current->trustedAvatarHash : current->avatarHash;
        const auto digest = photoDigest(jpeg);
        if ((jpeg.isEmpty() && (!encoded.toString().isEmpty() || !expected.isEmpty()))
            || (!jpeg.isEmpty() && digest != expected)) { finish({}); return; }
        if (current->cachedAvatar != jpeg) {
            current->cachedAvatar = jpeg;
            current->cachedAvatarHash = digest;
            savePeerMetadata(peerId, *current, true);
            emit peersChanged();
        }
        finish(SharedAvatar::url(jpeg));
    };
    const auto closed = [socket, consume, finish] {
        if (socket->bytesAvailable()) consume();
        finish({}, true);
    };
    connect(socket, &QTcpSocket::readyRead, this, consume);
    connect(socket, &QTcpSocket::disconnected, this, closed);
    connect(socket, &QTcpSocket::errorOccurred, this, [closed](QAbstractSocket::SocketError error) {
        // On Winsock a normal TLS close can precede the last readyRead.
        if (error != QAbstractSocket::RemoteHostClosedError) closed();
    });
    QTimer::singleShot(4500, socket, [finish] { finish({}, true); });
    const auto address = peer->address;
    if (!NearlineSecurity::bindDirectSource(socket, linkSource(address, 0, peer->localRoutes.value(address)))) {
        finish({}, true);
        return;
    }
    socket->connectToHostEncrypted(address.toString(), peer->port);
}

QVariantMap PeerHub::nearbyPairingPeer(const QString &peerId) const {
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->online || !peer->verifiedPairingSupport
        || !routeReady(*peer) || peer->securityConflict || nearbyPinnedCertificate(peerId).isEmpty())
        return {};
    return {{"id", peerId}, {"name", peer->verifiedPairingName}, {"type", peer->verifiedPairingType},
        {"version", peer->appVersion}, {"address", peer->address.toString()}};
}

bool PeerHub::sendNearbyPairingInvite(const QString &peerId, const QString &service,
                                      const QString &invite, const QString &expectedName) {
    const auto verified = nearbyPairingPeer(peerId);
    const auto peer = peers_.constFind(peerId);
    if (pairingDeviceType() != "desktop" || nearbyPairingFlight_ || verified.isEmpty() || verified.value("type") != QStringLiteral("mobile")
        || verified.value("name") != expectedName || displayName_ != expectedName
        || invite.size() != 43 || service.isEmpty() || service.size() > 400)
        return false;
    const auto address = peer->address;
    const auto port = peer->port;
    auto *socket = NearlineSecurity::newDirectSocket(this, nearbyPinnedCertificate(peerId));
    if (!socket) return false;
    if (!NearlineSecurity::bindDirectSource(socket, linkSource(address, 0, peer->localRoutes.value(address)))) {
        socket->deleteLater();
        return false;
    }
    socket->setReadBufferSize(2048);
    nearbyPairingFlight_ = socket;
    const auto nonce = newId();
    const auto bytes = frame({{"protocol", kProtocol}, {"type", "nearby-pair-invite"},
        {"from", id_}, {"to", peerId}, {"messageId", nonce}, {"fromToken", probeToken_},
        {"targetToken", peer->probeToken}, {"service", service}, {"invite", invite}});
    const auto finish = [this, socket, peerId](bool ok) {
        if (nearbyPairingFlight_ != socket) return;
        nearbyPairingFlight_.clear();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
        emit nearbyPairingInviteDelivered(peerId, ok);
    };
    QObject::connect(socket, &QSslSocket::encrypted, this, [socket, bytes, finish] {
        if (!socket->property("nearlineTlsVerified").toBool() || socket->write(bytes) != bytes.size()) finish(false);
    });
    const auto pending = std::make_shared<QByteArray>();
    const auto consume = [this, socket, pending, finish, peerId, nonce] {
        if (nearbyPairingFlight_ != socket) return;
        const auto result = readFrame(socket, *pending, 1024);
        if (result == FrameStatus::Pending) return;
        const auto reply = result == FrameStatus::Ready ? decode(pending->chopped(1), 1024) : QJsonObject{};
        finish(reply.value("protocol").toString() == kProtocol && reply.value("type").toString() == "nearby-pair-ack"
            && reply.value("from").toString() == peerId && reply.value("to").toString() == id_
            && reply.value("messageId").toString() == nonce);
    };
    const auto closed = [socket, consume, finish] {
        if (socket->bytesAvailable()) consume();
        finish(false);
    };
    connect(socket, &QTcpSocket::readyRead, this, consume);
    connect(socket, &QTcpSocket::disconnected, this, closed);
    connect(socket, &QTcpSocket::errorOccurred, this, [closed](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError) closed();
    });
    QTimer::singleShot(4500, socket, [finish] { finish(false); });
    socket->connectToHostEncrypted(address.toString(), port);
    return true;
}

QSslSocket *PeerHub::openNearbyPairingSocket(const QString &peerId, const QJsonObject &hello, int &failure) {
    failure = 1110;  // Nearby has no usable authenticated route to this device.
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->online || peer->securityConflict
            || !peer->port || peer->port != peer->offlinePairPort || peer->probeToken.isEmpty())
        return nullptr;
    const auto address = peer->address;
    if (!localTransferPeer(peerId, address) || PrivateHost::vpn(address)
            || (address.isLoopback() && options_.loopbackTargets.isEmpty())) return nullptr;
    const auto source = linkSource(address, 0, peer->localRoutes.value(address));
    if (source.isNull()) return nullptr;
    failure = 1111;  // Could not initialize or bind the encrypted Nearby socket.
    return openNearbySocket(peerId, address, peer->port, source, nearbyPinnedCertificate(peerId),
                            {{"type", "nearby-local-pair"}, {"targetToken", peer->probeToken}, {"hello", hello}});
}

PeerHub::NearbySessionFailure PeerHub::deviceSessionAvailability(const QString &id, const QByteArray &pin) const {
    using Failure = NearbySessionFailure;
    const auto peer = peers_.constFind(id);
    if (!active_ || peer == peers_.cend() || !peer->online || !peer->port || peer->probeToken.isEmpty())
        return Failure::NotReachable;
    if (peer->securityConflict || pin.size() != 32 || peer->advertisedCertificate != pin)
        return Failure::Identity;
    // Discovery can arrive before the first normal authenticated Nearby probe.
    if (nearbyPinnedCertificate(id) != pin) return Failure::NotReachable;
    if (!peer->deviceSessionSupported) return Failure::NotSupported;
    if (!peer->deviceSessionReady) return Failure::NotReady;
    const auto address = peer->address;
    if (!localTransferPeer(id, address) || PrivateHost::vpn(address)
            || (address.isLoopback() && options_.loopbackTargets.isEmpty())
            || linkSource(address, 0, peer->localRoutes.value(address)).isNull()) return Failure::NotReachable;
    return Failure::Ready;
}

QSslSocket *PeerHub::openDeviceSessionSocket(const QString &id, const QByteArray &pin,
                                            const QJsonObject &hello, NearbySessionFailure &failure) {
    failure = deviceSessionAvailability(id, pin);
    if (failure != NearbySessionFailure::Ready) return nullptr;
    const auto peer = peers_.constFind(id);
    const auto address = peer->address;
    const auto source = linkSource(address, 0, peer->localRoutes.value(address));
    failure = NearbySessionFailure::Socket;
    return openNearbySocket(id, address, peer->port, source, pin,
                            {{"type", "nearby-device-session"}, {"targetToken", peer->probeToken}, {"hello", hello}});
}

QSslSocket *PeerHub::openNearbySocket(const QString &id, const QHostAddress &address, quint16 port,
                                     const QHostAddress &source, const QByteArray &pin, const QJsonObject &envelope) {
    auto *socket = NearlineSecurity::newDirectSocket(this, pin);
    if (!socket) return nullptr;
    if (!NearlineSecurity::bindDirectSource(socket, source)) {
        socket->deleteLater();
        return nullptr;
    }
    auto packet = envelope;
    packet["protocol"] = kProtocol;
    packet["from"] = id_;
    packet["to"] = id;
    packet["messageId"] = newId();
    packet["fromToken"] = probeToken_;
    const auto bytes = frame(packet);
    QObject::connect(socket, &QSslSocket::encrypted, socket, [socket, bytes] {
        if (!socket->property("nearlineTlsVerified").toBool() || socket->write(bytes) != bytes.size())
            socket->abort();
    });
    QTimer::singleShot(0, socket, [socket, address, port] {
        socket->connectToHostEncrypted(address.toString(), port);
    });
    return socket;
}

void PeerHub::receiveConnections() {
    while (server_.hasPendingConnections()) {
        auto *socket = qobject_cast<QSslSocket *>(server_.nextPendingConnection());
        if (!socket) continue;
        if (!NearlineSecurity::validLocalCertificate(socket->peerCertificate()) || !active_ || activeInbound_ >= kMaxInbound || !localAddress(socket->peerAddress())) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++activeInbound_;
        socket->setParent(this);
        // The socket cap must admit every supported legacy inline frame.
        // On Winsock a filled tiny Qt read buffer can suspend socket read
        // notifications before the rest of the same frame has been drained.
        // Keep both the Qt socket and parser bounded by the protocol limit.
        socket->setReadBufferSize(kMaxFrame + 2);
        const auto inboundSlot = [this, held = std::make_shared<bool>(true)] {
            if (std::exchange(*held, false)) --activeInbound_;
        };
        connect(socket, &QObject::destroyed, this, inboundSlot);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(kAttachmentTimeoutMs, socket, [this, socket] {
            if (socket->parent() != this) return;  // A handed-off pairing session has its own deadlines.
            socket->abort();
            socket->deleteLater();
        });
        auto receive = [this, socket, inboundSlot, pending = QByteArray{}, done = false]() mutable {
            if (done || !active_) return;
            const auto result = readFrame(socket, pending, kMaxFrame);
            if (result == FrameStatus::Pending) return;
            done = true;
            const auto json = result == FrameStatus::Ready ? decode(pending.chopped(1), kMaxFrame) : QJsonObject{};
            pending.clear();
            const auto peerId = json.value("from").toString();
            const auto messageId = json.value("messageId").toString();
            const auto type = json.value("type").toString();
            if (type == "nearby-probe") {
                const auto local = linkSource(socket->peerAddress(), 0, socket->localAddress());
                const auto claimedId = json.value("id").toString();
                const auto print = NearlineSecurity::fingerprint(socket->peerCertificate());
                if (json.value("to").toString() == id_ && isId(messageId) && isId(claimedId) && claimedId != id_
                    && json.value("targetToken").toString() == probeToken_ && !displayName_.isEmpty()
                    && print == decodeFingerprint(json.value("tlsCertificate"))
                    && observePeer(json, socket->peerAddress(), local, 0, false)
                    && pinNearbyCertificate(claimedId, print)) {
                    const bool metadataChanged = observeAuthenticatedMetadata(claimedId, peers_[claimedId], json);
                    QJsonObject proof{{"protocol", kProtocol}, {"type", "nearby-proof"},
                        {"from", id_}, {"to", claimedId}, {"messageId", messageId}, {"probeToken", probeToken_},
                        {"avatarVersion", QString::fromLatin1(sharedAvatarHash_)},
                        {"appVersion", QCoreApplication::applicationVersion()}, {"taskSyncPort", nearbyTaskPort_},
                        {"maxChatTextBytes", advertisedTextLimit()},
                        {"nearbyPairing", true}, {"name", displayName_}, {"deviceType", pairingDeviceType()},
                        {"ds", deviceSessionReady_}};
                    appendLinkedProfileMetadata(proof);
                    socket->write(frame(proof));
                    if (metadataChanged) emit peersChanged();
                    socket->disconnectFromHost();
                } else {
                    socket->abort();
                    socket->deleteLater();
                }
                return;
            }
            const auto peer = peers_.find(peerId);
            const bool validRecentlyDiscovered = peer != peers_.end()
                && (peer->online || (peer->seen > 0 && clock_.elapsed() - peer->seen < options_.expiryMs * 3LL));
            const auto targetToken = json.value("targetToken").toString();
            const auto fromToken = json.value("fromToken").toString();
            const bool envelopeValid = json.value("protocol").toString() == kProtocol
                && json.value("to").toString() == id_ && isId(messageId)
                && validRecentlyDiscovered && matchesNearbyCertificate(peerId, socket->peerCertificate())
                && peer->sources.contains(socket->peerAddress())
                && (targetToken.isEmpty() || targetToken == probeToken_)
                && (type == "avatar-request" || !peer->sessionAcks || fromToken == peer->probeToken);
            if (type == "nearby-device-session") {
                if (envelopeValid && !targetToken.isEmpty() && !fromToken.isEmpty()
                    && fromToken == peer->probeToken && localTransferPeer(peerId, socket->peerAddress())
                    && !PrivateHost::vpn(socket->peerAddress())
                    && (!socket->peerAddress().isLoopback() || !options_.loopbackTargets.isEmpty())) {
                    const auto hello = json.value("hello").toObject();
                    if (hello.value("service").toString() == QStringLiteral("presenter-pdf"))
                        emit presenterSocketReceived(peerId, socket, hello);
                    else if (hello.value("service").toString() == QStringLiteral("linked-clipboard-v1"))
                        emit linkedClipboardSocketReceived(peerId, socket, hello);
                    else
                        emit deviceSessionSocketReceived(peerId, socket, hello);
                    if (socket->parent() != this) {
                        // Only the bounded, authenticated Device Tools lanes
                        // hand off their accepted sockets. They must not count
                        // against the two short-lived Nearby ingress slots.
                        if (socket->property("nearlineDedicatedToolSocket").toBool()) inboundSlot();
                        return;
                    }
                }
                socket->abort();
                socket->deleteLater();
                return;
            }
            if (type == "nearby-local-pair") {
                if (envelopeValid && !targetToken.isEmpty() && !fromToken.isEmpty()
                    && fromToken == peer->probeToken && localTransferPeer(peerId, socket->peerAddress())
                    && !PrivateHost::vpn(socket->peerAddress())
                    && (!socket->peerAddress().isLoopback() || !options_.loopbackTargets.isEmpty())) {
                    if (offlinePairingReady_) {
                        emit localPairingSocketReceived(peerId, socket, json.value("hello").toObject());
                        if (socket->parent() != this) return;  // Pairing took ownership.
                    }
                    socket->write(frame({{"op", "unavailable"}}));
                    socket->disconnectFromHost();
                } else {
                    socket->abort();
                    socket->deleteLater();
                }
                return;
            }
            if (envelopeValid && type == "avatar-request" && peer->online) {
                socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type", "avatar-response"},
                    {"from", id_}, {"to", peerId}, {"messageId", messageId},
                    {"image", QString::fromLatin1(sharedAvatar_.toBase64())}}));
                socket->disconnectFromHost();
                return;
            }
            if (envelopeValid && type == "nearby-pair-invite") {
                const auto invite = json.value("invite").toString();
                const auto url = json.value("service").toString();
                if (peer->verifiedPairingSupport && peer->verifiedPairingType == "desktop"
                    && peer->verifiedPairingName == displayName_ && pairingDeviceType() == "mobile"
                    && !targetToken.isEmpty() && fromToken == peer->probeToken
                    && invite.size() == 43 && !url.isEmpty() && url.size() <= 400) {
                    emit nearbyPairingInviteReceived(peerId, peer->verifiedPairingName, url, invite);
                    socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type", "nearby-pair-ack"},
                        {"from", id_}, {"to", peerId}, {"messageId", messageId}}));
                    socket->disconnectFromHost();
                } else {
                    socket->abort();
                    socket->deleteLater();
                }
                return;
            }
            if (envelopeValid && type == "interaction") {
                const auto event = json.value("event").toString();
                const bool mutation = event == QLatin1String("edit") || event == QLatin1String("delete");
                const bool accepted = mutation
                    ? json.value("targetOwner").toString() == peerId
                      && applyMessageMutation(peerId, json.value("targetId").toString(), json.value("text").toString(),
                                              event == QLatin1String("delete"), json.value("revision").toInt())
                    : peer->interactions && applyInteraction(peerId, json.value("targetId").toString(),
                        json.value("targetOwner").toString(), event,
                        json.value("emoji").toString(), json.value("revision").toInt());
                if (accepted) {
                    socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type", "ack"},
                        {"from", id_}, {"to", peerId}, {"messageId", messageId}, {"fromToken", probeToken_}}));
                    socket->disconnectFromHost();
                } else {
                    socket->abort();
                    socket->deleteLater();
                }
                return;
            }
            QVariantMap payload;
            if (envelopeValid && type == "message" && validText(json.value("text").toString())) {
                payload = {{"kind", "text"}, {"text", json.value("text").toString()}};
                const auto replyTo = json.value("replyTo").toString();
                if (isId(replyTo) && replyTo != messageId) payload["replyTo"] = replyTo;
            } else if (envelopeValid && type == "attachment") {
                const QVariantMap candidate{{"kind", json.value("kind").toString()}, {"name", json.value("name").toString()},
                                            {"data", json.value("data").toString()}};
                if (validAttachment(candidate)) payload = candidate;
            }
            if (payload.isEmpty() || !recordMessage(peerId, messageId, payload, false, "received")) {
                socket->abort();
                socket->deleteLater();
                return;
            }
            const auto live = peers_.find(peerId);
            if (live != peers_.end()) {
                const bool changed = !live->online;
                live->online = true;
                live->seen = clock_.elapsed();
                observeAuthenticatedMetadata(peerId, *live, {});
                if (changed) {
                    live->onlineSince = live->seen;
                    emit peerPresenceChanged(peerId, live->name, true);
                    emit peersChanged();
                    emit statusTextChanged();
                }
            }
            socket->write(frame(QJsonObject{{"protocol", kProtocol}, {"type","ack"},
                           {"from", id_}, {"to", peerId}, {"messageId", messageId}, {"fromToken", probeToken_}}));
            socket->disconnectFromHost();
            if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
        };
        connect(socket, &QTcpSocket::readyRead, this, receive);
        if (socket->bytesAvailable()) QMetaObject::invokeMethod(socket, "readyRead", Qt::QueuedConnection);
    }
}

bool PeerHub::send(const QString &message) { return sendReply(message, {}); }

bool PeerHub::sendReply(const QString &message, const QString &replyTo) {
    return sendTextTo(selected_, message, replyTo);
}

bool PeerHub::sendTo(const QString &recipient, const QString &message) {
    return sendTextTo(recipient, message, {});
}

bool PeerHub::sendTextTo(const QString &recipient, const QString &message, const QString &replyTo) {
    if (!replyTo.isEmpty() && !isId(replyTo)) return false;
    const auto text = message.trimmed();
    if (!validText(text)) {
        setNotice(tr("Enter plain text up to 256 KiB. For larger content, attach a text file. Your draft is unchanged."));
        return false;
    }
    const auto peerId = recipient;
    if (!active_ || peerId.isEmpty() || !peers_.contains(peerId)) {
        setNotice(tr("Select a Nearby chat to send a message."));
        return false;
    }
    const auto peer = peers_.constFind(peerId);
    // Without a fresh authenticated route, we don't know the receiver's
    // current version. Save a long message offline and negotiate when it
    // reconnects; only reject a confirmed incompatible online recipient.
    if (routeReady(*peer) && text.toUtf8().size() > peer->maxChatTextBytes) {
        setNotice(tr("The recipient needs a newer Nearline version for this message. Update both devices or attach the text as a file. Your draft is unchanged."));
        return false;
    }
    QVariantMap payload{{"kind", "text"}, {"text", text}, {"_nearbyQueued", true}, {"canCancel", true}};
    if (!replyTo.isEmpty()) payload["replyTo"] = replyTo;
    if (!recordMessage(peerId, newId(), payload, true, "queued")) {
        setNotice(tr("Could not save this message in the local outbox."));
        return false;
    }
    setNotice({});
    flushQueuedText();
    return true;
}

bool PeerHub::sendPayload(const QVariantMap &payload) {
    return sendPayloadTo(selected_, payload);
}

bool PeerHub::sendPayloadTo(const QString &recipient, const QVariantMap &payload) {
    const auto peerId = recipient;
    const QVariantMap safe{{"kind", payload.value("kind").toString()}, {"name", payload.value("name").toString()},
                           {"data", payload.value("data").toString()}};
    if (!validAttachment(safe)) {
        setNotice(tr("Choose a file up to 50 MB or a voice note up to 5 MiB."));
        return false;
    }
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend()) {
        setNotice(tr("Select a Nearby chat to send an attachment."));
        return false;
    }
    const auto size = NearlineAttachment::decodedSize(safe.value("data").toString());
    const auto count = std::count_if(peer->messages.cbegin(), peer->messages.cend(), [](const QVariant &entry) {
        const auto row = entry.toMap();
        return row.value("_nearbyQueued").toBool() && row.value("kind") != QStringLiteral("text");
    });
    qint64 pendingBytes = 0;
    for (const auto &recipient : std::as_const(peers_))
        for (const auto &entry : recipient.messages)
            pendingBytes += entry.toMap().value("_queueBytes").toLongLong();
    if (count >= kMaxQueuedAttachmentsPerChat || size <= 0 || pendingBytes + size > 100'000'000) {
        setNotice(tr("The attachment outbox is full. Wait for a queued file to deliver or cancel it."));
        return false;
    }
    auto row = safe;
    row["_nearbyQueued"] = true;
    row["_queueBytes"] = size;
    row["canCancel"] = true;
    if (!recordMessage(peerId, newId(), row, true, "queued")) {
        setNotice(tr("Could not save this attachment in the local outbox."));
        return false;
    }
    setNotice({});
    flushQueuedAttachments();
    return true;
}

bool PeerHub::cancelQueuedAttachment(const QString &messageId) {
    return cancelQueuedMessage(messageId);
}

bool PeerHub::cancelQueuedMessage(const QString &messageId) {
    const auto flight = textFlights_.value(selected_);
    if (flight && flight->property("nearlineTextMessage").toString() == messageId) return false;
    auto peer = peers_.find(selected_);
    if (peer == peers_.end() || !isId(messageId)) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != messageId || !row.value("outgoing").toBool()
            || !row.value("canCancel").toBool() || (row.value("delivery") != QStringLiteral("queued")
                && row.value("delivery") != QStringLiteral("preparing")))
            continue;
        const bool streamed = row.value("_streamQueued").toBool();
        row["delivery"] = QStringLiteral("canceled");
        row.remove("_streamQueued");
        row.remove("_streamSize");
        if (streamed) row.remove("archivePath");
        row.remove("_nearbyQueued");
        row.remove("_queueBytes");
        row.remove("canCancel");
        const auto peerId = selected_;
        if (!setInteractionRow(peerId, i, row, true)) return false;
        if (streamed) {
            emit queuedStreamCanceled(messageId);
            QFile::remove(history_.outgoingAttachmentPath(peerId, messageId));
        }
        return true;
    }
    return false;
}

void PeerHub::flushQueuedAttachments() {
    if (!active_ || activeOutbound_ >= kMaxSocketsPerDirection || activeAttachments_ >= kMaxActiveAttachments) return;
    for (const auto &peerId : peers_.keys()) {
        const auto peer = peers_.constFind(peerId);
        if (peer == peers_.cend() || !peer->online || !peer->canAttach || uploads_.contains(peerId)) continue;
        QVariantMap pending;
        for (const auto &entry : peer->messages) {
            const auto row = entry.toMap();
            if (row.value("_nearbyQueued").toBool() && row.value("kind") != QStringLiteral("text")
                && !row.value("_streamQueued").toBool() && row.value("delivery") == QStringLiteral("queued")) { pending = row; break; }
        }
        if (pending.isEmpty()) continue;
        const auto id = pending.value("messageId").toString();
        const auto size = pending.value("_queueBytes").toLongLong();
        if (!peer->largeFiles && size > NearlineAttachment::relayInlineBytes) {
            updateDelivery(peerId, id, "failed");
            if (peerId == selected_) setNotice(tr("This person needs to update Nearline to receive files larger than 5 MiB."));
            continue;
        }
        const QVariantMap payload{{"kind", pending.value("kind")}, {"name", pending.value("name")},
                                  {"data", history_.queuedAttachmentData(pending)}};
        if (!validAttachment(payload)) {
            updateDelivery(peerId, id, "failed");
            if (peerId == selected_) setNotice(tr("A queued attachment is no longer available on this device."));
            continue;
        }
        updateDelivery(peerId, id, "sending");
        if (transmit(peerId, id, payload, true)) return;
        updateDelivery(peerId, id, "queued");
    }
}

void PeerHub::flushQueuedText() {
    if (!active_) return;
    const auto ids = peers_.keys();
    for (const auto &peerId : ids) {
        if (activeOutbound_ >= kMaxSocketsPerDirection) return;
        const auto peer = peers_.constFind(peerId);
        if (peer == peers_.cend() || !peer->online || textFlights_.value(peerId)) continue;
        bool queuedText = false;
        for (const auto &entry : peer->messages) {
            const auto row = entry.toMap();
            if (!row.value("_nearbyQueued").toBool() || row.value("delivery") != QStringLiteral("queued")
                || row.value("kind") != QStringLiteral("text")) continue;
            const auto text = row.value("text").toString();
            const auto id = row.value("messageId").toString();
            // A formerly compatible receiver may downgrade while a message
            // is queued. Retain the unsent text and Cancel action, do not
            // repeatedly start a doomed transmission or block smaller rows.
            const auto textBytes = text.toUtf8().size();
            // Don't reorder a long queued message before capability proof
            // has finished. A confirmed legacy receiver may still receive
            // later short messages while the long one remains cancellable.
            if (textBytes > kLegacyTextBytes && !routeReady(*peer)) break;
            if (textBytes > peer->maxChatTextBytes) {
                if (peerId == selected_) setNotice(tr("A queued long message needs an updated recipient app. Update the recipient or cancel the queued message."));
                continue;
            }
            if (validText(text) && isId(id)) {
                QVariantMap payload{{"kind", "text"}, {"text", text}};
                if (isId(row.value("replyTo").toString())) payload["replyTo"] = row.value("replyTo");
                queuedText = transmit(peerId, id, payload, false);
            }
            break;
        }
        if (queuedText || !peer->interactions) continue;
        if (peer->messageMutation) {
            bool started = false;
            for (const auto &entry : peer->messages) {
                const auto row = entry.toMap();
                const auto operation = row.value("_nearbyMutationOp").toString();
                const auto id = row.value("messageId").toString();
                if (!row.value("outgoing").toBool() || !isId(operation) || !isId(id)) continue;
                const bool deleted = row.value("messageDeleted").toBool();
                if (!deleted && row.value("text").toString().toUtf8().size() > peer->maxChatTextBytes) continue;
                started = transmit(peerId, operation, {{"kind", "interaction"}, {"targetId", id},
                    {"targetOwner", id_}, {"event", deleted ? "delete" : "edit"},
                    {"text", deleted ? QVariant(QString()) : row.value("text")},
                    {"revision", row.value("_mutationRevision")}}, false);
                break;
            }
            if (started) continue;
        }
        for (const auto &entry : peer->messages) {
            const auto row = entry.toMap();
            const auto id = row.value("messageId").toString();
            const auto readOp = row.value("_nearbyReadOp").toString();
            const auto reactionOp = row.value("_nearbyReactionOp").toString();
            const bool read = !row.value("outgoing").toBool() && isId(readOp);
            if (!isId(id) || (!read && !isId(reactionOp))) continue;
            const auto owner = row.value("outgoing").toBool() ? id_ : peerId;
            const QVariantMap interaction{{"kind", "interaction"}, {"targetId", id}, {"targetOwner", owner},
                {"event", read ? "read" : "reaction"}, {"emoji", row.value("myReaction").toString()},
                {"revision", row.value("_myReactionRevision").toInt()}};
            transmit(peerId, read ? readOp : reactionOp, interaction, false);
            break;
        }
    }
    flushQueuedAttachments();
}

bool PeerHub::transmit(const QString &peerId, const QString &messageId, const QVariantMap &payload, bool attachment) {
    auto peer = peers_.find(peerId);
    if (!active_ || peer == peers_.end() || !peer->online || !peer->port) return false;
    const bool interaction = payload.value("kind") == QStringLiteral("interaction");
    auto envelope = QJsonObject::fromVariantMap(payload);
    envelope["protocol"] = kProtocol;
    envelope["type"] = attachment ? "attachment" : interaction ? "interaction" : "message";
    const auto expectedToken = peer->sessionAcks ? peer->probeToken : QString();
    envelope["from"] = id_;
    envelope["fromToken"] = probeToken_;
    envelope["to"] = peerId;
    if (!expectedToken.isEmpty()) envelope["targetToken"] = expectedToken;
    envelope["messageId"] = messageId;
    const auto bytes = frame(envelope);
    if (bytes.size() > (attachment ? kMaxFrame : kMaxChatTextFrame) + 1) return false;
    if (!attachment && payload.value("text").toString().toUtf8().size() > kLegacyTextBytes
            && (!routeReady(*peer) || payload.value("text").toString().toUtf8().size() > peer->maxChatTextBytes)) return false;
    auto address = peer->address;
    auto port = peer->port;
    if (!attachment && (peer->probeToken.isEmpty() || !routeReady(*peer))) {
        auto alternatives = peer->sources.values();
        alternatives.removeIf([&](const auto &candidate) { return !peer->routes.contains(candidate); });
        alternatives.removeAll(address);
        std::sort(alternatives.begin(), alternatives.end(), [](const auto &a, const auto &b) {
            return a.toIPv4Address() < b.toIPv4Address();
        });
        const auto offset = peer->routeOffset % (alternatives.size() + 1);
        peer->routeOffset = (offset + 1) % (alternatives.size() + 1);
        if (offset > 0) {
            address = alternatives.at(offset - 1);
            port = peer->routes.value(address);
        }
    }
    if (!port || !peer->sources.contains(address)) return false;
    const auto source = linkSource(address, 0, peer->localRoutes.value(address));
    if (source.isNull()) return false;

    auto *socket = NearlineSecurity::newDirectSocket(this, nearbyPinnedCertificate(peerId));
    if (!socket) return false;
    if (!NearlineSecurity::bindDirectSource(socket, source)) {
        socket->deleteLater();
        return false;
    }
    if (!attachment) {
        socket->setProperty("nearlineTargetIp", address.toIPv4Address());
        socket->setProperty("nearlineTargetPort", port);
        if (!interaction) socket->setProperty("nearlineTextMessage", messageId);
        textFlights_.insert(peerId, socket);
    }
    socket->setReadBufferSize(kMaxTextFrame + 2);
    ++activeOutbound_;
    if (attachment) ++activeAttachments_;
    connect(socket, &QObject::destroyed, this, [this, attachment] {
        --activeOutbound_;
        if (attachment) --activeAttachments_;
    });
    const auto completed = std::make_shared<bool>(false);
    const auto finish = [this, socket, completed, peerId, messageId, attachment,
                         interaction, address, port](bool accepted) {
        if (*completed) return;
        *completed = true;
        if (attachment) {
            const auto flight = uploads_.constFind(peerId);
            if (flight != uploads_.cend() && flight->id() == messageId) {
                uploads_.remove(peerId);
                if (peerId == selected_) emit attachmentUploadChanged();
            }
            updateDelivery(peerId, messageId, accepted ? "sent" : "queued");
            if (!accepted && active_ && selected_ == peerId)
                setNotice(tr("The attachment remains queued. Nearline will retry when the other device is reachable."));
            if (accepted) QTimer::singleShot(0, this, &PeerHub::flushQueuedAttachments);
        } else if (textFlights_.value(peerId) == socket) {
            textFlights_.remove(peerId);
            if (accepted) {
                auto peer = peers_.find(peerId);
                const bool clearedWarning = !interaction && peer != peers_.end() && peer->deliveryFailures >= 2;
                bool addressChanged = false;
                if (peer != peers_.end()) {
                    if (!interaction) peer->deliveryFailures = 0;
                    if (peer->online && peer->routes.value(address) == port) {
                        addressChanged = peer->address != address;
                        peer->address = address;
                        peer->port = port;
                        peer->seen = clock_.elapsed();
                    }
                    peer->routeOffset = 0;
                }
                if (interaction) acknowledgeInteraction(peerId, messageId);
                else updateDelivery(peerId, messageId, "sent");
                if (clearedWarning || addressChanged) emit peersChanged();
                if (clearedWarning && peerId == selected_) emit statusTextChanged();
                QTimer::singleShot(0, this, &PeerHub::flushQueuedText);
            } else if (active_) {
                if (!interaction && selected_ == peerId) emit messagesChanged();
                auto peer = peers_.find(peerId);
                if (!interaction && peer != peers_.end() && peer->online) {
                    const bool warn = peer->deliveryFailures == 1;
                    peer->deliveryFailures = qMin(2, peer->deliveryFailures + 1);
                    if (warn) {
                        emit peersChanged();
                        if (peerId == selected_) emit statusTextChanged();
                    }
                }
                qCDebug(nearbyDelivery) << "Nearby outbound operation remains queued; close before acknowledgement."
                                       << socket->error();
            }
        }
        socket->abort();
        socket->deleteLater();
    };
    if (attachment) {
        const auto kind = payload.value("kind").toString();
        uploads_[peerId].begin(messageId, peerId, kind, bytes.size());
        if (peerId == selected_) emit attachmentUploadChanged();
        connect(socket, &QTcpSocket::bytesWritten, this,
            [this, peerId, messageId, length = bytes.size(), done = qint64(0)](qint64 count) mutable {
                done += count;
                auto flight = uploads_.find(peerId);
                if (flight == uploads_.end() || flight->id() != messageId) return;
                if (flight->advance(qMin(done, length)) && peerId == selected_) emit attachmentUploadChanged();
            });
    }
    connect(socket, &QSslSocket::encrypted, this, [socket, bytes, finish] {
        if (!socket->property("nearlineTlsVerified").toBool() || socket->write(bytes) != bytes.size()) finish(false);
    });
    const auto pending = std::make_shared<QByteArray>();
    const auto consumeAck = [this, socket, pending, peerId, messageId, expectedToken, finish] {
        const auto result = readFrame(socket, *pending, kMaxTextFrame);
        if (result == FrameStatus::Pending) return;
        const auto ack = result == FrameStatus::Ready ? decode(pending->chopped(1)) : QJsonObject{};
        const auto current = peers_.constFind(peerId);
        finish(ack.value("protocol").toString() == kProtocol && ack.value("type").toString() == "ack"
               && ack.value("from").toString() == peerId && ack.value("to").toString() == id_
               && ack.value("messageId").toString() == messageId
               && (expectedToken.isEmpty() || (current != peers_.cend() && current->probeToken == expectedToken
                   && ack.value("fromToken").toString() == expectedToken)));
    };
    connect(socket, &QTcpSocket::readyRead, this, consumeAck);
    // Qt may report RemoteHostClosedError before disconnected. Drain an ACK
    // already buffered at shutdown before treating the close as delivery loss.
    const auto closed = [socket, consumeAck, finish] {
        if (socket->bytesAvailable()) consumeAck();
        finish(false);
    };
    connect(socket, &QTcpSocket::disconnected, this, closed);
    connect(socket, &QTcpSocket::errorOccurred, this, [closed](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError) closed();
    });
    QTimer::singleShot(attachment ? kAttachmentTimeoutMs : kSocketTimeoutMs, socket, [finish] { finish(false); });
    if (!attachment && !interaction && selected_ == peerId) emit messagesChanged();
    socket->connectToHostEncrypted(address.toString(), port);
    return true;
}
