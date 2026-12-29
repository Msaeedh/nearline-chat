#include "conversationoverview.h"
#include <QSslSocket>
#include "peerhub.h"
#include "accountmembershipevidence.h"
#include <limits>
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
#include <QSaveFile>
#include <QStandardPaths>
#include <QDir>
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
    linkedHistoryCaptureTimer_.setSingleShot(true);
    linkedHistoryCaptureTimer_.setInterval(250);
    connect(&linkedHistoryCaptureTimer_,&QTimer::timeout,this,[this]{
        if(linkedHistoryDirty_&&linkedTextHistoryEnabled_&&reconcileLinkedTextJournals(linkedHistoryDirty_))
            emit peersChanged();
    });
    connect(this,&PeerHub::peersChanged,this,[this]{if(experimentalUnifiedUi_)emit experimentalUnifiedChanged();});
    connect(this,&PeerHub::messagesChanged,this,[this]{if(experimentalUnifiedUi_)emit experimentalUnifiedChanged();});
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
    const auto savedPeers = history_.savedPeers();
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
            if(QByteArray::fromHex(stored.value("verifiedMutationPin").toString().toLatin1())==nearbyPinnedCertificate(it.key())){
                peer.verifiedMutationPin=nearbyPinnedCertificate(it.key());
                peer.verifiedMutationTextBytes=qBound(kLegacyTextBytes,stored.value("verifiedMutationTextBytes",kLegacyTextBytes).toInt(),kMaxTextBytes);
            }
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
            || (!PrivateHost::allowed(peer.address)&&!(peer.address.isLoopback()&&!options_.loopbackTargets.isEmpty())) || PrivateHost::vpn(peer.address)) continue;
        result.append(QVariantMap{{"address", peer.address.toString()}, {"port", port},
                                   {"fingerprint", peer.advertisedCertificate},
                                   {"reminders", verified || peer.nearbyTaskReminders},
                                   {"taskStatus", verified || peer.nearbyTaskStatus}, {"linkedTextSync", verified?peer.authenticatedLinkedTextSync:peer.linkedTextSync},
                                   {"linkedMemberEvidenceVerified",verified&&(peer.authenticatedLinkedTextSync==17||peer.authenticatedLinkedTextSync==18)}});
    }
    return result;
}

void PeerHub::setVerifiedAccountMembership(const QString &type,
        const QList<NearlineAccountIdentity::Pair> &verifiedPairs, const QString &preferredPc) {
    const auto nextMembership = NearlineAccountIdentity::Membership::resolve(
        {id_, NearlineSecurity::deviceFingerprint()}, type, verifiedPairs, preferredPc);
    const bool ownerChanged=accountMembership_.account()!=nextMembership.account();
    if(linkedTextHistoryEnabled_&&ownerChanged&&!accountMembership_.account().isEmpty()&&linkedHistoryDirty_)
        reconcileLinkedTextJournals(linkedHistoryDirty_);
    accountMembership_ = nextMembership;
    if (linkedTextHistoryEnabled_ && journalAccount_ != accountMembership_.account()) {
        linkedTextJournal_.reset();
        linkedReactionJournal_.reset();
        linkedPinJournal_.reset();
        linkedLongTextJournal_.reset();
        linkedReplyTextJournal_.reset();
        replyReceiptAccount_.clear();replyReceiptPaths_.clear();
        journalAccount_.clear();
        linkedHistoryCaptureTimer_.stop();linkedHistoryDirty_=0;
        openAccountJournal();
        refreshLinkedTextJournal();
    }
    emit experimentalUnifiedChanged();
}
bool PeerHub::accountLinkAllowed(const QString &id, const QByteArray &pin, const QByteArray &scope) const {
    return linkedTextHistoryEnabled_ && accountMembership_.allows({id,pin},scope);
}
QString PeerHub::memberCredentialPath()const{
    const auto account=accountMembership_.account(),root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return account.isEmpty()||root.isEmpty()?QString{}:QDir(root).filePath("linked-member-evidence-v1/"+account+".json");
}
QJsonObject PeerHub::accountMembershipOffer(const QString &peerId,const QByteArray &pin,const QByteArray &scope)const{
    if(!accountMemberEvidenceEnabled_||!accountLinkAllowed(peerId,pin,scope))return {};
    const auto now=QDateTime::currentMSecsSinceEpoch();
    const auto pair=accountMembership_.pair(peerId);const auto key=NearlineAccountIdentity::scopeProof(pair);
    const auto cached=memberOfferCache_.value(key);
    const auto checked=NearlineMembershipEvidence::verify(cached,accountMembership_.self(),{peerId,pin},now,key);
    if(checked.valid()&&checked.expires-now>NearlineMembershipEvidence::LifetimeMs/2)return cached;
    const auto offer=NearlineMembershipEvidence::issue(accountMembership_,{peerId,pin},scope,now);
    if(!offer.isEmpty())memberOfferCache_.insert(key,offer);
    return offer;
}
bool PeerHub::receiveAccountMembershipOffer(const QJsonObject &offer,const QString &peerId,const QByteArray &pin,const QByteArray &scope){
    if(!accountMemberEvidenceEnabled_||!accountLinkAllowed(peerId,pin,scope))return false;
    if(accountMembership_.owner()==accountMembership_.self())return offer.isEmpty();
    return NearlineMembershipEvidence::saveForMember(memberCredentialPath(),offer,accountMembership_,{peerId,pin},scope,QDateTime::currentMSecsSinceEpoch());
}
QJsonObject PeerHub::ownMemberCredential()const{
    return accountMemberEvidenceEnabled_&&linkedTextHistoryEnabled_?
        NearlineMembershipEvidence::loadForMember(memberCredentialPath(),accountMembership_,QDateTime::currentMSecsSinceEpoch()):QJsonObject{};
}
bool PeerHub::openAccountJournal() {
    if (!linkedTextHistoryEnabled_ || !options_.savePreferences || !options_.saveHistory
        || accountMembership_.account().isEmpty()) return false;
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (root.isEmpty()) return false;
    if (!accountIdentityIndex_)
        accountIdentityIndex_ = std::make_unique<NearlineAccountIdentity::Index>(QDir(root).filePath("account-identity-index-v1.json"));
    if (!accountIdentityIndex_->healthy()) return false;
    if (!linkedTextJournal_ || journalAccount_ != accountMembership_.account()) {
        journalAccount_ = accountMembership_.account();
        // Source sequence space belongs to the account principal, not the
        // physical device or a prior owner. Preserve the v2 log separately.
        linkedTextJournal_ = std::make_unique<LinkedTextJournal>(
            QDir(root).filePath("linked-text-journal-v3/" + journalAccount_ + ".json"));
        linkedReactionJournal_=std::make_unique<LinkedTextJournal>(
            QDir(root).filePath("linked-reaction-text-journal-v1/"+journalAccount_+".json"));
        linkedPinJournal_=std::make_unique<LinkedTextJournal>(QDir(root).filePath("linked-pin-text-journal-v1/"+journalAccount_+".json"));
        linkedLongTextJournal_=std::make_unique<LinkedTextJournal>(QDir(root).filePath("linked-long-text-journal-v1/"+journalAccount_+".json"),0,0,true);
        linkedReplyTextJournal_=std::make_unique<LinkedTextJournal>(QDir(root).filePath("linked-reply-text-journal-v1/"+journalAccount_+".json"),0,0,true,true);
    }
    return linkedTextJournal_->healthy();
}
bool PeerHub::redactAccountHistory(const QString &peerId, const QString &record) {
    // Explicit local clear/hide must redact derived bodies even from a
    // previously linked owner journal, not just the current owner's stream.
    if (!options_.savePreferences || !options_.saveHistory) return true;
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if(root.isEmpty())return false;
    for(const auto &name:QStringList{"linked-text-journal-v3","linked-reaction-text-journal-v1","linked-pin-text-journal-v1","linked-long-text-journal-v1","linked-reply-text-journal-v1"}){
        const QDir directory(QDir(root).filePath(name));
        auto *current=name=="linked-text-journal-v3"?linkedTextJournal_.get():name=="linked-reaction-text-journal-v1"?linkedReactionJournal_.get():name=="linked-pin-text-journal-v1"?linkedPinJournal_.get():name=="linked-long-text-journal-v1"?linkedLongTextJournal_.get():linkedReplyTextJournal_.get();
        QSet<QString> seen;
        for(const auto &file:directory.entryInfoList({"*.json","*.json.sqlite3","*.json.migrated"}, QDir::Files|QDir::NoSymLinks)){
            const auto id=file.fileName().section('.',0,0);
            if(seen.contains(id))continue;
            seen.insert(id);
            if(id.size()!=64||QByteArray::fromHex(id.toLatin1()).toHex()!=id.toLatin1())continue;
            if(current&&id==journalAccount_) { if(!current->redact(peerId,record))return false; }
            else {LinkedTextJournal previous(directory.filePath(id+".json"),0,0,(name=="linked-long-text-journal-v1"||name=="linked-reply-text-journal-v1"),name=="linked-reply-text-journal-v1");if(!previous.healthy()||!previous.redact(peerId,record))return false;}
        }
    }
    return true;
}
void PeerHub::setLinkedTextHistoryEnabled(bool enabled) {
    if (linkedTextHistoryEnabled_ == enabled) return;
    linkedTextHistoryEnabled_ = enabled;
    if(!enabled){linkedHistoryCaptureTimer_.stop();linkedHistoryDirty_=0;}
    else if(openAccountJournal())refreshLinkedTextJournal();
    emit experimentalUnifiedChanged();
}
bool PeerHub::observeAccountRecord(const QString &peerId, const QVariantMap &row, bool reassertedOrigin) {
    using namespace NearlineAccountIdentity;
    if (!accountIdentityIndex_) return false;
    const auto imported = row.value("_linkedHistoryOrigin").toString();
    const auto sourceId = imported.isEmpty() ? id_ : imported;
    const auto priorKey = recordKey(sourceId, peerId, row.value("messageId").toString(), row.value("outgoing").toBool());
    if (priorKey.isEmpty()) return false;
    const auto prior = accountIdentityIndex_->entry(priorKey);
    const auto pair = accountMembership_.pair(sourceId);
    Observation evidence;
    evidence.origin = imported.isEmpty() ? accountMembership_.self() : pair.device;
    evidence.accountPrincipal = accountMembership_.account();
    evidence.sourceProven = imported.isEmpty() || reassertedOrigin;
    // Historical v2 imports with no authenticated current source scope must
    // stay in the original local history, not be attributed to a new account.
    if (!imported.isEmpty() && !reassertedOrigin) {
        if (prior.isEmpty()) return true;
        evidence.origin = {prior.value("origin").toString(), QByteArray::fromHex(prior.value("originPin").toString().toLatin1())};
        evidence.accountPrincipal = prior.value("account").toString();
    }
    if (!evidence.origin.valid()) return false;
    if (reassertedOrigin) {
        if (pair.device.id != sourceId || !accountMembership_.allows(pair.device,pair.scope)) return false;
        evidence.pairingScope = pair.scope;
    }
    evidence.peerId = peerId;
    evidence.message = row.value("messageId").toString();
    evidence.outgoing = row.value("outgoing").toBool();
    // Independently pinned historical Nearby certificate only. Never copy
    // trust from a display name or a journal-supplied contact.
    evidence.peerPin = nearbyPinnedCertificate(peerId);
    const auto sourcePin=decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedPeerPin")));
    if(!imported.isEmpty() && !sourcePin.isEmpty()) {
        if(!evidence.peerPin.isEmpty()&&evidence.peerPin!=sourcePin)return false;
        if(evidence.peerPin.isEmpty())evidence.peerPin=sourcePin;
    }
    const auto peer = peers_.constFind(peerId);
    if (peer != peers_.cend() && evidence.peerPin.size() == 32) {
        const auto owner = verifiedLinkedProfileOwner(peerId,*peer);
        if (!owner.isEmpty()) evidence.remoteOwner = {owner,nearbyPinnedCertificate(owner)};
    }
    if(!imported.isEmpty()&&reassertedOrigin&&!evidence.remoteOwner.valid()) {
        // This is a verified same-account origin's archived group hint. It
        // changes only read-only grouping, never the active Nearby TLS pin or
        // the authority route of any edit/reaction/receipt.
        evidence.remoteOwner={row.value("_linkedRemoteOwner").toString(),
            decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedRemoteOwnerPin")))};
    }
    return accountIdentityIndex_->observe(evidence);
}
QJsonObject PeerHub::accountAttachmentCatalog(const QString &requester) const {
    QJsonArray rows;
    if(!linkedAttachmentCatalogEnabled_||!accountAttachmentMember(requester)||!accountIdentityIndex_)return {{"complete",false},{"records",rows}};
    QStringList ids;
    for(auto peer=peers_.cbegin();peer!=peers_.cend();++peer){
        const auto targetPin=nearbyPinnedCertificate(peer.key());
        if(peer->linkedChat||peer->securityConflict||targetPin.size()!=32||accountMembership_.ownGroup({peer.key(),targetPin}))continue;
        for(const auto &value:peer->messages){
            const auto row=value.toMap();const auto mid=row.value("messageId").toString();
            const auto outgoing=row.value("outgoing").toBool();
            if((row.value("kind")!="file"&&row.value("kind")!="voice")||row.contains("_linkedHistoryOrigin")||MessageViewFlags::hidden(row)
                ||row.value("messageDeleted").toBool()||row.value("fileRemoved").toBool())continue;
            const auto ref=accountIdentityIndex_->entry(NearlineAccountIdentity::recordKey(id_,peer.key(),mid,outgoing));
            if(ref.value("account")!=accountMembership_.account()||ref.value("peerPin")!=QString::fromLatin1(targetPin.toHex())
                ||history_.originalAttachmentArchive(peer.key(),mid,outgoing).isEmpty())continue;
            ids.append(peer.key()+mid+(outgoing?"1":"0"));
            if(ids.size()>512)return {{"complete",false},{"records",QJsonArray{}}};
        }
    }
    ids.removeDuplicates();ids.sort();for(const auto &id:ids)rows.append(id);
    return {{"complete",true},{"records",rows}};
}
bool PeerHub::accountAttachmentNeeds(const QString &origin,const QString &record) const {
    using namespace NearlineAccountIdentity;
    if(!linkedAttachmentCatalogEnabled_||!accountAttachmentMember(origin)||!accountIdentityIndex_||record.size()!=73
        ||!isId(record.left(36))||!isId(record.mid(36,36))||(record.back()!=u'0'&&record.back()!=u'1'))return false;
    const auto peerId=record.left(36),mid=record.mid(36,36);const bool outgoing=record.back()==u'1';
    if(peerId==id_||peerId==origin)return false;
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend())return true;
    if(peer->linkedChat||peer->securityConflict||peer->discardedIncoming.contains(mid))return false;
    for(const auto &v:peer->messages){
        const auto row=v.toMap();
        if(row.value("messageId")!=mid||row.value("outgoing").toBool()!=outgoing)continue;
        // Never replace another origin or revive a local removal.
        if(row.value("_linkedHistoryOrigin")!=origin||MessageViewFlags::hidden(row)||row.value("messageDeleted").toBool()||row.value("fileRemoved").toBool())return false;
        const auto key=recordKey(origin,peerId,mid,outgoing);
        const auto path=row.value("archivePath").toString();const QFileInfo file(path);
        const auto expected=row.value("_linkedAttachmentBytes",row.value("_fileSize",-1)).toLongLong();
        return accountIdentityIndex_->route(key,accountMembership_,{})!=Index::Route::PairedOriginRequired
            ||path.isEmpty()||!file.isFile()||file.isSymLink()||expected<0||file.size()!=expected
            ||decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedAttachmentHash"))).size()!=32;
    }
    return true;
}
bool PeerHub::accountAttachmentMember(const QString &requester) const {
    const auto member=accountMembership_.pair(requester);
    return linkedTextHistoryEnabled_&&accountMembership_.allows(member.device,member.scope);
}
LinkedAttachmentStore::Manifest PeerHub::accountAttachmentLookup(const QString &requester,const QString &record) {
    if(!accountAttachmentMember(requester)||record.size()!=73||!isId(record.left(36))||!isId(record.mid(36,36))
        ||(record.back()!=u'0'&&record.back()!=u'1'))return {};
    LinkedAttachmentStore::Manifest m;
    m.peer=record.left(36);m.message=record.mid(36,36);m.outgoing=record.back()==u'1';
    const auto original=history_.originalAttachmentArchive(m.peer,m.message,m.outgoing);
    if(original.isEmpty())return {};
    m.kind=original.value("kind").toString();m.name=original.value("name").toString();
    m=LinkedAttachmentStore::describeLocalArchive(m,original.value("archivePath").toString());
    return m.valid()&&!accountAttachmentMetadata(requester,m).isEmpty()?m:LinkedAttachmentStore::Manifest{};
}
QString PeerHub::accountAttachmentSource(const QString &requester,const LinkedAttachmentStore::Manifest &m) {
    if(accountAttachmentMetadata(requester,m).isEmpty())return {};
    return history_.originalAttachmentArchive(m.peer,m.message,m.outgoing).value("archivePath").toString();
}
QJsonObject PeerHub::accountAttachmentMetadata(const QString &requester,const LinkedAttachmentStore::Manifest &m) {
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!m.valid()||m.peer==id_)return {};
    const auto member=accountMembership_.pair(requester);
    const auto targetPin=nearbyPinnedCertificate(m.peer);
    if(!accountMembership_.allows(member.device,member.scope)||targetPin.size()!=32||accountMembership_.ownGroup({m.peer,targetPin}))return {};
    const auto original=history_.originalAttachmentArchive(m.peer,m.message,m.outgoing);
    if(original.isEmpty()||original.value("kind")!=m.kind||original.value("name")!=m.name)return {};
    const auto peer=peers_.constFind(m.peer);
    if(peer!=peers_.cend()&&(peer->linkedChat||peer->securityConflict))return {};
    NearlineAccountIdentity::Device owner;
    if(peer!=peers_.cend()){
        const auto ownerId=verifiedLinkedProfileOwner(m.peer,*peer);
        if(!ownerId.isEmpty())owner={ownerId,nearbyPinnedCertificate(ownerId)};
    }
    const auto self=accountMembership_.self();
    QJsonObject meta{{"peerName",original.value("peerName").toString()},{"at",original.value("at").toString()},{"read",original.value("read").toBool()},
        {"account",accountMembership_.account()},{"origin",self.id},{"originPin",QString::fromLatin1(self.pin.toHex())},
        {"peerPin",QString::fromLatin1(targetPin.toHex())},{"ownerId",owner.valid()?owner.id:QString{}},
        {"ownerPin",owner.valid()?QString::fromLatin1(owner.pin.toHex()):QString{}}};
    if(!LinkedAttachmentStore::validArchiveMetadata(meta,m))return {};
    NearlineAccountIdentity::Observation evidence{self,m.peer,targetPin,m.message,m.outgoing,accountMembership_.account(),owner,{},true};
    if(!accountIdentityIndex_->observe(evidence))return {};
    const auto ref=accountIdentityIndex_->entry(NearlineAccountIdentity::recordKey(id_,m.peer,m.message,m.outgoing));
    return ref.value("account")==accountMembership_.account()?meta:QJsonObject{};
}
bool PeerHub::accountAttachmentMetadataAllowed(const QString &origin,const LinkedAttachmentStore::Manifest &m,const QJsonObject &meta) const {
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!LinkedAttachmentStore::validArchiveMetadata(meta,m)
        ||meta.value("origin")!=origin||meta.value("account")!=accountMembership_.account()||m.peer==id_)return false;
    const auto member=accountMembership_.pair(origin);
    const auto sourcePin=decodeFingerprint(meta.value("originPin"));
    const auto targetPin=decodeFingerprint(meta.value("peerPin"));
    const auto knownPin=nearbyPinnedCertificate(m.peer);
    if(!accountMembership_.allows({origin,sourcePin},member.scope)||accountMembership_.ownGroup({m.peer,targetPin})
        ||(!knownPin.isEmpty()&&knownPin!=targetPin))return false;
    const Device owner{meta.value("ownerId").toString(),decodeFingerprint(meta.value("ownerPin"))};
    const auto knownOwner=nearbyPinnedCertificate(owner.id);
    if(owner.valid()&&((!knownOwner.isEmpty()&&knownOwner!=owner.pin)||accountMembership_.ownGroup(owner)))return false;
    const auto at=meta.value("at").toString().toLongLong();
    if(at<=QSettings().value("linkedHistoryClearBefore/"+m.peer,-1).toLongLong())return false;
    const auto key=recordKey(origin,m.peer,m.message,m.outgoing);
    const auto prior=accountIdentityIndex_->entry(key);
    if(!prior.isEmpty()&&(prior.value("account")!=accountMembership_.account()||prior.value("originPin")!=meta.value("originPin")
        ||(!prior.value("peerPin").toString().isEmpty()&&prior.value("peerPin")!=meta.value("peerPin"))))return false;
    return true;
}
bool PeerHub::materializeAccountAttachment(const LinkedAttachmentStore &store,const QString &scope,const LinkedAttachmentStore::Manifest &m,
        const QString &origin,const QJsonObject &meta,const LinkedAttachmentStore::Authorize &authorized) {
    using namespace NearlineAccountIdentity;
    if(!authorized||!authorized(scope,m)||!accountAttachmentMetadataAllowed(origin,m,meta))return false;
    const auto member=accountMembership_.pair(origin);
    const auto sourcePin=decodeFingerprint(meta.value("originPin"));
    const auto targetPin=decodeFingerprint(meta.value("peerPin"));
    const Device owner{meta.value("ownerId").toString(),decodeFingerprint(meta.value("ownerPin"))};
    const auto at=meta.value("at").toString().toLongLong();
    const auto key=recordKey(origin,m.peer,m.message,m.outgoing);
    const auto live=peers_.constFind(m.peer);
    if(live!=peers_.cend()&&(live->linkedChat||live->securityConflict||live->discardedIncoming.contains(m.message)))return false;
    bool duplicate=false;
    if(live!=peers_.cend())for(const auto &value:live->messages){
        const auto row=value.toMap();
        if(row.value("messageId")!=m.message||row.value("outgoing").toBool()!=m.outgoing)continue;
        if(row.value("_linkedHistoryOrigin")!=origin||row.value("_linkedAttachmentHash")!=QString::fromLatin1(m.sha256.toHex())
            ||row.value("kind")!=m.kind||row.value("name")!=m.name||row.value("receivedAt").toLongLong()!=at
            ||MessageViewFlags::hidden(row)||row.value("messageDeleted").toBool()||row.value("fileRemoved").toBool())return false;
        duplicate=true;break;
    }
    // Reserve identity evidence before durable bytes/index commit. The view
    // contains only materialized rows, not dangling index observations.
    Observation evidence{{origin,sourcePin},m.peer,targetPin,m.message,m.outgoing,accountMembership_.account(),owner,member.scope,true};
    if(!accountIdentityIndex_->observe(evidence)||accountIdentityIndex_->entry(key).value("account")!=accountMembership_.account())return false;
    if(!history_.materializeLinkedAttachment(store,scope,m,origin,meta,authorized)||!authorized(scope,m))return false;
    QVariantMap restored;
    for(const auto &value:history_.load(m.peer)){
        const auto row=value.toMap();
        if(row.value("messageId")==m.message&&row.value("outgoing").toBool()==m.outgoing&&row.value("_linkedHistoryOrigin")==origin){restored=row;break;}
    }
    if(restored.isEmpty()||restored.value("archivePath").toString().isEmpty())return false;
    auto &peer=peers_[m.peer];
    if(peer.name.isEmpty())peer.name=cleanName(meta.value("peerName").toString());
    // Do not reload or replace other live messages; materialize exactly one.
    for(qsizetype pos=0;pos<peer.messages.size();++pos){
        const auto row=peer.messages.at(pos).toMap();
        if(row.value("messageId")==m.message&&row.value("outgoing").toBool()==m.outgoing){
            restored["_sequence"]=row.value("_sequence",++sequence_);
            peer.messages[pos]=restored;
            emit peersChanged();if(selected_==m.peer)emit messagesChanged();return true;
        }
    }
    restored["_sequence"]=++sequence_;
    qsizetype pos=0;while(pos<peer.messages.size()&&peer.messages.at(pos).toMap().value("receivedAt").toLongLong()<=at)++pos;
    peer.messages.insert(pos,restored);peer.retainedChat=false;
    emit peersChanged();if(selected_==m.peer)emit messagesChanged();return true;
}
bool PeerHub::migrateAccountIndex() {
    if (!linkedTextHistoryEnabled_ || !openAccountJournal()) return false;
    for (auto it=peers_.cbegin(); it!=peers_.cend(); ++it) {
        if (it->linkedChat || it->securityConflict) continue;
        for (const auto &entry:it->messages) {
            const auto row=entry.toMap();
            if (MessageViewFlags::hidden(row) || (row.value("kind") != "text" && row.value("kind") != "file" && row.value("kind") != "voice")
                || row.value("fileRemoved").toBool() || row.value("_nearbyQueued").toBool() || row.contains("_nearbyMutationOp")) continue;
            if (!observeAccountRecord(it.key(),row)) return false;
        }
    }
    return true;
}
int PeerHub::linkedHistoryGeneration(int protocol){
    return protocol>=15?4:protocol>=11?3:protocol>=9?2:protocol>=7?1:0;
}
quint64 PeerHub::linkedHistoryCapturePasses(int protocol)const{
    return linkedHistoryPasses_[linkedHistoryGeneration(protocol)];
}
void PeerHub::scheduleLinkedHistoryCapture(){
    if(!linkedTextHistoryEnabled_||accountMembership_.account().isEmpty())return;
    linkedHistoryDirty_=0x1f;
    // Fixed window from first change; continuous activity cannot starve capture.
    if(!linkedHistoryCaptureTimer_.isActive())linkedHistoryCaptureTimer_.start();
}
void PeerHub::sourceHistoryPersisted(const QString &peerId,const QVariantMap &row){
    if(!linkedTextHistoryEnabled_||accountMembership_.account().isEmpty()||row.contains("_linkedHistoryOrigin"))return;
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend()||peer->linkedChat||peer->securityConflict)return;
    // Preserve original account evidence at durable source creation, rather
    // than assigning it after a possible asynchronous owner transition.
    if(!MessageViewFlags::hidden(row)&&(row.value("kind")=="text"||row.value("kind")=="file"||row.value("kind")=="voice")
       &&!row.value("fileRemoved").toBool()&&!row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")
       &&accountIdentityIndex_)
        observeAccountRecord(peerId,row); // failed observation retried by reconciliation
    scheduleLinkedHistoryCapture();
}
bool PeerHub::reconcileLinkedTextJournals(unsigned mask){
    ++linkedHistoryIdentityPasses_;
    if(!linkedTextHistoryEnabled_||!migrateAccountIndex()||!linkedTextJournal_)return false;
    bool ok=true;
    LinkedTextJournal *generations[]={linkedTextJournal_.get(),linkedReactionJournal_.get(),linkedPinJournal_.get(),linkedLongTextJournal_.get(),linkedReplyTextJournal_.get()};
    for(int i=0;i<5;++i){
        const unsigned bit=1u<<i;if(!(mask&bit))continue;
        ++linkedHistoryPasses_[i];
        const bool saved=generations[i]&&generations[i]->capture(exportLinkedTextHistory({},std::numeric_limits<int>::max(),i>=1,i>=2,i>=3,i>=4));
        if(saved)linkedHistoryDirty_&=~bit;else{linkedHistoryDirty_|=bit;ok=false;}
    }
    if(!linkedHistoryDirty_)linkedHistoryCaptureTimer_.stop();
    if(experimentalUnifiedUi_)emit experimentalUnifiedChanged();
    return ok;
}
bool PeerHub::refreshLinkedTextJournal(int protocol) {
    // At authenticated handshake always reconcile requested generation,
    // even if no live dirty signal was observed. Leave other generations pending.
    return reconcileLinkedTextJournals(protocol>=3?1u<<linkedHistoryGeneration(protocol):0x1f);
}
qint64 PeerHub::linkedTextJournalHead(bool reactions,bool pins,bool longText,bool replies) const {
    const auto *j=replies?linkedReplyTextJournal_.get():longText?linkedLongTextJournal_.get():pins?linkedPinJournal_.get():reactions?linkedReactionJournal_.get():linkedTextJournal_.get();
    return linkedTextHistoryEnabled_&&j&&j->captureReady()?j->head():-1;
}
qint64 PeerHub::linkedTextCheckpoint(const QString &scope,bool reactions,bool pins,bool longText,bool replies) const {
    const auto *j=replies?linkedReplyTextJournal_.get():longText?linkedLongTextJournal_.get():pins?linkedPinJournal_.get():reactions?linkedReactionJournal_.get():linkedTextJournal_.get();
    return linkedTextJournalHead(reactions,pins,longText,replies)<0?-1:j->checkpoint(scope);
}
QJsonArray PeerHub::linkedTextOperationPage(qint64 after,qint64 through,int limit,bool reactions,bool pins,bool longText,bool replies) const {
    const auto *j=replies?linkedReplyTextJournal_.get():longText?linkedLongTextJournal_.get():pins?linkedPinJournal_.get():reactions?linkedReactionJournal_.get():linkedTextJournal_.get();
    return linkedTextJournalHead(reactions,pins,longText,replies)<0?QJsonArray{}:j->page(after,through,limit);
}
bool PeerHub::receiveLinkedTextOperations(const QString &scope,const QJsonArray &operations,const QString &verifiedOrigin,bool reactions,bool pins,bool longText,bool replies) {
    auto *j=replies?linkedReplyTextJournal_.get():longText?linkedLongTextJournal_.get():pins?linkedPinJournal_.get():reactions?linkedReactionJournal_.get():linkedTextJournal_.get();
    const bool received=linkedTextJournalHead(reactions,pins,longText,replies)>=0&&j->receive(scope,operations,
        [this,&verifiedOrigin,reactions,pins,longText,replies](const QJsonObject &row){
            if(!importLinkedTextHistory(QJsonArray{row},verifiedOrigin,reactions,pins,longText,replies))return false;
            const auto peerId=row.value("peer").toString();const auto peer=peers_.constFind(peerId);
            if(peer==peers_.cend())return true;
            for(const auto &value:peer->messages){const auto existing=value.toMap();
                if(existing.value("messageId")==row.value("message").toString()&&existing.value("outgoing").toBool()==row.value("outgoing").toBool()
                    &&existing.value("_linkedHistoryOrigin")==verifiedOrigin){
                    if(!observeAccountRecord(peerId,existing,true))return false;
                    return !replies||rememberSettledReplyObservation(verifiedOrigin,peerId,existing);
                }}
            return true;
        });
    if(experimentalUnifiedUi_)emit experimentalUnifiedChanged();
    return received;
}
QString PeerHub::linkedTextJournalError(bool reactions,bool pins,bool longText,bool replies) const {
    if(accountIdentityIndex_&&!accountIdentityIndex_->lastError().isEmpty())return accountIdentityIndex_->lastError();
    const auto *j=replies?linkedReplyTextJournal_.get():longText?linkedLongTextJournal_.get():pins?linkedPinJournal_.get():reactions?linkedReactionJournal_.get():linkedTextJournal_.get();
    if(j&&!j->lastError().isEmpty())return j->lastError();
    for(const auto *other:{linkedTextJournal_.get(),linkedReactionJournal_.get(),linkedPinJournal_.get(),linkedLongTextJournal_.get(),linkedReplyTextJournal_.get()})
        if(other&&!other->lastError().isEmpty())return other->lastError();
    return QStringLiteral("Linked text journal unavailable");
}

bool PeerHub::uniqueOriginalReplyAnchor(const QString &peerId,const QString &id,bool outgoing,bool requireVisible) const {
    const auto peer=peers_.constFind(peerId);if(peer==peers_.cend()||!isId(id))return false;
    int count=0;bool valid=false;
    for(const auto &value:peer->messages){const auto row=value.toMap();
        if(row.value("messageId")!=id||row.contains("_linkedHistoryOrigin"))continue;
        ++count;
        if(row.value("outgoing").toBool()!=outgoing||row.value("kind")!="text")continue;
        if(requireVisible&&(MessageViewFlags::hidden(row)||row.value("_nearbyQueued").toBool()||row.contains("_nearbyMutationOp")||
            (outgoing&&row.value("delivery")!="sent"&&row.value("delivery")!="read")))continue;
        valid=true;
    }
    return count==1&&valid;
}
QString PeerHub::originalReplyTarget(const QString &peerId,const QVariantMap &row) const {
    using namespace NearlineAccountIdentity;
    const auto quote=row.value("replyTo").toString(),mid=row.value("messageId").toString();
    if(!isId(quote)||quote==mid||row.contains("_linkedHistoryOrigin")||!accountIdentityIndex_)return {};
    const auto peer=peers_.constFind(peerId);if(peer==peers_.cend())return {};
    const auto ref=accountIdentityIndex_->entry(recordKey(id_,peerId,mid,row.value("outgoing").toBool()));
    if(ref.isEmpty()||decodeFingerprint(ref.value("peerPin")).isEmpty())return {};
    QString result;int candidates=0;
    for(const auto &value:peer->messages){const auto target=value.toMap();
        if(target.value("messageId")!=quote||target.contains("_linkedHistoryOrigin"))continue;
        ++candidates;
        const auto key=recordKey(id_,peerId,quote,target.value("outgoing").toBool());
        const auto claim=accountIdentityIndex_->entry(key);
        if(!claim.isEmpty()&&claim.value("account")==ref.value("account")&&claim.value("peerPin")==ref.value("peerPin"))result=key;
    }
    return candidates==1?result:QString{};
}
bool PeerHub::accountReplyAvailable(const QString &peerId,const QString &targetKey,const QString &origin) const {
    if(targetKey.isEmpty()||!accountIdentityIndex_)return false;
    const auto peer=peers_.constFind(peerId);if(peer==peers_.cend())return false;
    const auto ref=accountIdentityIndex_->entry(targetKey);
    if(ref.isEmpty()||ref.value("origin")!=origin||ref.value("peer")!=peerId)return false;
    for(const auto &value:peer->messages){const auto row=value.toMap();
        if(row.value("_linkedHistoryOrigin",id_).toString()!=origin||
            NearlineAccountIdentity::recordKey(origin,peerId,row.value("messageId").toString(),row.value("outgoing").toBool())!=targetKey)continue;
        return !MessageViewFlags::hidden(row);
    }
    return false;
}
QJsonArray PeerHub::exportLinkedTextHistory(const QString &after, int limit,bool reactions,bool pins,bool longText,bool replies) const {
    // Limit this initial protocol to small already-delivered text. Source
    // remains authoritative; never forward imported history to an unverified
    // third account device. Distinguish peers by UUID, not display name.
    QMap<QString, QJsonObject> records;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
        if (it->linkedChat || !isId(it.key()) || it->securityConflict) continue;
        for (const auto &entry : it->messages) {
            const auto row = entry.toMap();
            const auto mid = row.value("messageId").toString();
            const auto text = row.value("text").toString();
            const bool outgoing = row.value("outgoing").toBool();
            const auto delivery = row.value("delivery").toString();
            const bool deleted = row.value("messageDeleted").toBool();
            if (!isId(mid) || row.value("kind") != "text" || row.contains("_linkedHistoryOrigin")
                || row.value("hiddenLocal").toBool() || row.value("_nearbyQueued").toBool()
                || row.contains("_nearbyMutationOp") || (!deleted && (!validText(text) || text.toUtf8().size() > (longText?kMaxTextBytes:8192)))
                || (outgoing && delivery != "sent" && delivery != "read")) continue;
            const auto key = it.key() + mid + (outgoing ? "1" : "0");
            if (key <= after) continue;
            QJsonObject identity;
            if (linkedTextHistoryEnabled_ && accountIdentityIndex_) {
                const auto ref = NearlineAccountIdentity::recordKey(id_,it.key(),mid,outgoing);
                identity=accountIdentityIndex_->entry(ref);
                if (identity.value("account").toString() != accountMembership_.account()) continue;
            }
            QJsonObject exported{{"id", key}, {"peer", it.key()}, {"message", mid},
                {"name", it->name.left(80)}, {"outgoing", outgoing}, {"text", deleted ? QString{} : text},
                {"deleted", deleted}, {"read", outgoing ? delivery == "read" : !row.value("homeUnread").toBool()},
                {"at", QString::number(row.value("receivedAt").toLongLong())},
                {"revision", row.value("_mutationRevision").toInt()},
                {"peerPin",identity.value("peerPin").toString()},
                {"ownerId",identity.value("remoteOwner").toString()},
                {"ownerPin",identity.value("remoteOwnerPin").toString()}};
            if(reactions){
                for(const auto &prefix:QStringList{"my","peer"}){
                    exported[prefix+"Reaction"]=deleted?QString{}:row.value(prefix+"Reaction").toString();
                    exported[prefix+"ReactionRevision"]=deleted?0:row.value("_"+prefix+"ReactionRevision").toInt();
                }
            }
            if(pins){
                exported["accountPinned"]=!deleted&&row.value("_accountPinned",row.value("pinnedLocal",false)).toBool();
                exported["accountPinRevision"]=deleted?0:row.value("_accountPinRevision").toInt();
            }
            if(replies){
                const auto raw=row.value("replyTo").toString();
                const bool valid=!deleted&&isId(raw)&&raw!=mid;
                exported["replyTo"]=valid?raw:QString{};
                exported["replyTarget"]=valid?originalReplyTarget(it.key(),row):QString{};
            }
            records.insert(key,exported);
        }
    }
    QJsonArray result;
    for (const auto &record : records) {
        if (result.size() >= qMax(0, limit)) break;
        result.append(record);
    }
    return result;
}

QByteArray PeerHub::linkedTextHistoryDigest() const {
    return QCryptographicHash::hash(QJsonDocument(exportLinkedTextHistory({}, std::numeric_limits<int>::max()))
        .toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
}

bool PeerHub::importLinkedTextHistory(const QJsonArray &rows, const QString &verifiedOrigin,bool reactions,bool pins,bool longText,bool replies) {
    if (!isId(verifiedOrigin) || rows.size() > 3 || (pins&&!reactions) || (longText&&(!pins||!reactions)) || (replies&&!longText)) return false;
    // The transport alone determines verifiedOrigin from the paired TLS
    // certificate. Never accept peer paths, credentials, delivery operations,
    // or a claimed origin in message payloads.
    for (const auto &entry : rows) {
        const auto obj = entry.toObject();
        const auto peerId = obj.value("peer").toString(), mid = obj.value("message").toString();
        const auto text = obj.value("text").toString();
        const bool outgoing = obj.value("outgoing").toBool(), deleted = obj.value("deleted").toBool();
        const int revision = obj.value("revision").toInt(-1);
        bool dateOk = false;
        const auto at = obj.value("at").toString().toLongLong(&dateOk);
        const bool legacyFixture = !reactions&&obj.size()==10&&!linkedTextHistoryEnabled_;
        const int expectedFields=replies?21:pins?19:reactions?17:13;
        if(replies){
            const auto raw=obj.value("replyTo").toString(),target=obj.value("replyTarget").toString();
            if(!obj.value("replyTo").isString()||!obj.value("replyTarget").isString()||
                (deleted&&(!raw.isEmpty()||!target.isEmpty()))||(!raw.isEmpty()&&(!isId(raw)||raw==mid))||
                (raw.isEmpty()&&!target.isEmpty()))return false;
            if(!target.isEmpty()&&target!=NearlineAccountIdentity::recordKey(verifiedOrigin,peerId,raw,false)&&
                target!=NearlineAccountIdentity::recordKey(verifiedOrigin,peerId,raw,true))return false;
            if(!target.isEmpty()&&accountIdentityIndex_){
                const auto claim=accountIdentityIndex_->entry(target);
                if(!claim.isEmpty()&&claim.value("account").toString()==accountMembership_.account()&&claim.value("peerPin")!=obj.value("peerPin"))return false;
            }
        }
        if(pins&&(!obj.value("accountPinned").isBool()||!obj.value("accountPinRevision").isDouble()||obj.value("accountPinRevision").toInt(-1)<0||obj.value("accountPinRevision").toInt(-1)>kMaxReactionRevision))return false;
        if(reactions)for(const auto &prefix:QStringList{"my","peer"}){
            const auto value=obj.value(prefix+"Reaction"), rev=obj.value(prefix+"ReactionRevision");
            const int n=rev.toInt(-1);
            if(!value.isString()||!validReaction(value.toString())||!rev.isDouble()||n<0||n>kMaxReactionRevision
                ||(n==0&&!value.toString().isEmpty()))return false;
        }
        const auto peerPin=decodeFingerprint(obj.value("peerPin"));
        const auto ownerPin=decodeFingerprint(obj.value("ownerPin"));
        const auto ownerId=obj.value("ownerId").toString();
        const auto knownPin=nearbyPinnedCertificate(peerId);
        if (!legacyFixture && (obj.size()!=expectedFields || !obj.value("peerPin").isString()
            || !obj.value("ownerPin").isString() || !obj.value("ownerId").isString()
            || (!obj.value("peerPin").toString().isEmpty()&&peerPin.size()!=32)
            || (!obj.value("ownerPin").toString().isEmpty()&&ownerPin.size()!=32)
            || (ownerId.isEmpty()!=ownerPin.isEmpty())
            || (!ownerId.isEmpty()&&(!isId(ownerId)||ownerId==peerId||peerPin.size()!=32))
            || (!knownPin.isEmpty()&&!peerPin.isEmpty()&&knownPin!=peerPin)))return false;
        if ((!legacyFixture && obj.size()!=expectedFields) || !isId(peerId) || !isId(mid) || !obj.value("outgoing").isBool()
            || !obj.value("deleted").isBool() || !obj.value("read").isBool()
            || obj.value("id").toString() != peerId + mid + (outgoing ? "1" : "0")
            || peerId == id_ || peerId == verifiedOrigin || !dateOk || at < 0
            || at > QDateTime::currentMSecsSinceEpoch() + 86400000LL
            || revision < 0 || revision > kMaxReactionRevision
            || (deleted ? !text.isEmpty() : (!validText(text) || text.toUtf8().size() > (longText?kMaxTextBytes:8192))))
            return false;
    }
    for (const auto &entry : rows) {
        const auto obj = entry.toObject();
        const auto peerId = obj.value("peer").toString(), mid = obj.value("message").toString();
        const bool outgoing = obj.value("outgoing").toBool(), deleted = obj.value("deleted").toBool();
        if (options_.savePreferences && obj.value("at").toString().toLongLong() <= QSettings().value("linkedHistoryClearBefore/" + peerId, -1).toLongLong()) continue;
        const bool isNew = !peers_.contains(peerId);
        if (isNew && deleted) continue;
        Peer peer = peers_.value(peerId);
        if (peer.linkedChat || peer.securityConflict || peer.discardedIncoming.contains(mid)) continue;
        if (isNew) peer.name = cleanName(obj.value("name").toString());
        bool modified = false, found = false;
        for (auto &rowEntry : peer.messages) {
            auto row = rowEntry.toMap();
            if (row.value("messageId") != mid || row.value("outgoing").toBool() != outgoing) continue;
            found = true;
            if (row.value("_linkedHistoryOrigin") != verifiedOrigin || row.value("messageDeleted").toBool()
                || row.value("hiddenLocal").toBool()) break;
            const auto oldPin=row.value("_linkedPeerPin").toString();
            const auto newPin=obj.value("peerPin").toString();
            if (!oldPin.isEmpty()&&!newPin.isEmpty()&&oldPin!=newPin) return false;
            if (oldPin.isEmpty()&&!newPin.isEmpty()) { row["_linkedPeerPin"]=newPin; modified=true; }
            const auto oldOwner=row.value("_linkedRemoteOwner").toString();
            const auto newOwner=obj.value("ownerId").toString();
            if (!oldOwner.isEmpty()&&!newOwner.isEmpty()&&(oldOwner!=newOwner||row.value("_linkedRemoteOwnerPin")!=obj.value("ownerPin").toString())) return false;
            if (oldOwner.isEmpty()&&!newOwner.isEmpty()) {
                row["_linkedRemoteOwner"]=newOwner;row["_linkedRemoteOwnerPin"]=obj.value("ownerPin").toString();modified=true;
            }
            const auto revision = obj.value("revision").toInt();
            if (revision > row.value("_mutationRevision").toInt()) {
                row["_mutationRevision"] = revision;
                if (deleted) MessageViewFlags::tombstone(row);
                else { row["text"] = obj.value("text").toString(); row["messageEdited"] = true; }
                modified = true;
            }
            if(replies&&!deleted&&revision>=row.value("_mutationRevision").toInt()){
                const auto raw=obj.value("replyTo").toString(),target=obj.value("replyTarget").toString();
                if(row.value("_linkedReplyKnown").toBool()&&row.value("_linkedReplyTo").toString()!=raw)return false;
                const auto prior=row.value("_linkedReplyTargetKey").toString(),evidence=row.value("_linkedReplyTargetEvidence",prior).toString();
                if(!evidence.isEmpty()&&!target.isEmpty()&&evidence!=target)return false;
                if(evidence.isEmpty()&&!target.isEmpty()){row["_linkedReplyTargetEvidence"]=target;modified=true;}
                if(!row.value("_linkedReplyKnown").toBool()||prior!=target){row["_linkedReplyKnown"]=true;row["_linkedReplyTo"]=raw;row["_linkedReplyTargetKey"]=target;modified=true;}
            }
            if(reactions&&!deleted)for(const auto &prefix:QStringList{"my","peer"}){
                const auto field=prefix+"Reaction",revField="_"+prefix+"ReactionRevision";
                const int incoming=obj.value(prefix+"ReactionRevision").toInt(), current=row.value(revField).toInt();
                const auto emoji=obj.value(field).toString();
                if(incoming==current&&row.value(field).toString()!=emoji)return false;
                if(incoming>current||!row.contains(revField)){
                    row[revField]=incoming;
                    if(emoji.isEmpty())row.remove(field);else row[field]=emoji;
                    modified=true;
                }
            }
            if(pins&&!deleted){
                const int incoming=obj.value("accountPinRevision").toInt(),current=row.value("_accountPinRevision").toInt();
                const bool incomingPinned=obj.value("accountPinned").toBool();
                if(row.contains("_accountPinRevision")&&incoming==current&&row.value("_accountPinned").toBool()!=incomingPinned)return false;
                if(!row.contains("_accountPinRevision")||incoming>current){row["_accountPinRevision"]=incoming;row["_accountPinned"]=incomingPinned;modified=true;}
            }
            if (obj.value("read").toBool()) {
                if (outgoing && row.value("delivery") != "read") { row["delivery"] = "read"; modified = true; }
                if (!outgoing && row.remove("homeUnread")) modified = true;
            }
            rowEntry = row;
            break;
        }
        // Never evict existing local records to import history.
        if (!found && !deleted) {
            const auto at = obj.value("at").toString().toLongLong();
            QVariantMap row{{"messageId", mid}, {"peerId", peerId}, {"kind", "text"}, {"text", obj.value("text").toString()},
                {"outgoing", outgoing}, {"delivery", outgoing && obj.value("read").toBool() ? "read" : "sent"},
                {"receivedAt", at}, {"time", QDateTime::fromMSecsSinceEpoch(at).toString("HH:mm")},
                {"_linkedHistoryOrigin", verifiedOrigin}, {"_mutationRevision", obj.value("revision").toInt()},
                {"_linkedPeerPin",obj.value("peerPin").toString()},{"_linkedRemoteOwner",obj.value("ownerId").toString()},
                {"_linkedRemoteOwnerPin",obj.value("ownerPin").toString()},
                {"_sequence", ++sequence_}};
            if(replies){row["_linkedReplyKnown"]=true;row["_linkedReplyTo"]=obj.value("replyTo").toString();row["_linkedReplyTargetKey"]=obj.value("replyTarget").toString();if(!obj.value("replyTarget").toString().isEmpty())row["_linkedReplyTargetEvidence"]=obj.value("replyTarget").toString();}
            if(reactions)for(const auto &prefix:QStringList{"my","peer"}){
                row["_"+prefix+"ReactionRevision"]=obj.value(prefix+"ReactionRevision").toInt();
                const auto emoji=obj.value(prefix+"Reaction").toString();if(!emoji.isEmpty())row[prefix+"Reaction"]=emoji;
            }
            if(pins){row["_accountPinRevision"]=obj.value("accountPinRevision").toInt();row["_accountPinned"]=obj.value("accountPinned").toBool();}
            if (!outgoing && !obj.value("read").toBool()) row["homeUnread"] = true;
            // Keep existing order; insert imported history by recorded time.
            qsizetype i = 0;
            while (i < peer.messages.size() && peer.messages.at(i).toMap().value("receivedAt").toLongLong() <= at) ++i;
            peer.messages.insert(i, row);
            modified = true;
        }
        if (!modified) continue;
        if (options_.savePreferences && options_.saveHistory && !history_.save(peerId, peer.name, peer.messages)) return false;
        peers_.insert(peerId, std::move(peer));
        emit peersChanged();
        if (selected_ == peerId) emit messagesChanged();
    }
    return true;
}

QVariantList PeerHub::experimentalAccountConversations() const {
    using namespace NearlineAccountIdentity;
    if (!linkedTextHistoryEnabled_ || !accountIdentityIndex_ || !accountIdentityIndex_->healthy()) return {};
    QMap<QString,QVariantMap> groups;
    QHash<QString,QHash<QString,QJsonObject>> mutationRequestsByAccount;
    for (auto it=peers_.cbegin();it!=peers_.cend();++it) for(const auto &value:it->messages) {
        auto row=value.toMap();
        if (MessageViewFlags::hidden(row))continue;
        const auto origin=row.value("_linkedHistoryOrigin",id_).toString();
        const auto key=recordKey(origin,it.key(),row.value("messageId").toString(),row.value("outgoing").toBool());
        const auto ref=accountIdentityIndex_->entry(key);
        if(ref.isEmpty())continue;
        auto &group=groups[ref.value("conversation").toString()];
        group["conversationId"]=ref.value("conversation").toString();
        group["accountPrincipal"]=ref.value("account").toString();
        group["peerPrincipal"]=ref.value("remote").toString();
        group["archived"]=ref.value("account").toString()!=accountMembership_.account();
        auto rows=group.value("messages").toList();
        row["sourceRecordKey"]=key;
        if(row.value("kind")=="text"){
            const bool original=!row.contains("_linkedHistoryOrigin");
            const bool deleted=row.value("messageDeleted").toBool();
            const auto raw=original?row.value("replyTo").toString():row.value("_linkedReplyTo").toString();
            auto target=original?originalReplyTarget(it.key(),row):row.value("_linkedReplyTargetKey").toString();
            const auto quotedRef=accountIdentityIndex_->entry(target);
            if(!quotedRef.isEmpty()&&(quotedRef.value("account")!=ref.value("account")||quotedRef.value("peerPin")!=ref.value("peerPin")||decodeFingerprint(ref.value("peerPin")).isEmpty()))target.clear();
            row["accountReplyKnown"]=!deleted&&(original||row.value("_linkedReplyKnown").toBool());
            row["accountReplyTo"]=!deleted&&isId(raw)?raw:QString{};
            row["replyTargetSourceRecordKey"]=!deleted?target:QString{};
            row["replyAvailable"]=!deleted&&accountReplyAvailable(it.key(),target,origin);
            const bool settled=!deleted&&!row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")&&
                (!row.value("outgoing").toBool()||row.value("delivery")=="sent"||row.value("delivery")=="read");
            row["canReplyFromAccount"]=settled&&(original?
                accountIdentityIndex_->route(key,accountMembership_,nearbyPinnedCertificate(it.key()))==Index::Route::LocalAuthority&&
                    uniqueOriginalReplyAnchor(it.key(),row.value("messageId").toString(),row.value("outgoing").toBool(),true):
                accountIdentityIndex_->route(key,accountMembership_,{})==Index::Route::PairedOriginRequired&&!decodeFingerprint(ref.value("peerPin")).isEmpty());
            row["accountPinKnown"]=!deleted&&(original||row.contains("_accountPinRevision"));
            row["accountPinned"]=!deleted&&(original?row.value("_accountPinned",row.value("pinnedLocal",false)).toBool():row.value("_accountPinned").toBool());
            row["accountPinRevision"]=row.value("_accountPinRevision").toInt();
            const auto account=ref.value("account").toString();
            if(!mutationRequestsByAccount.contains(account))mutationRequestsByAccount.insert(account,latestMutationRequests(account));
            const auto requestState=mutationRequestState(key,mutationRequestsByAccount.value(account).value(key));
            row["routedMutationPending"]=requestState.value("pending",false);
            row["routedMutationStatus"]=requestState.value("status");
            row["routedMutationOperation"]=requestState.value("operation");
            row["routedMutationReceiptStatus"]=requestState.value("receiptStatus");
            row["accountMutationRevision"]=row.value("_mutationRevision").toInt();
            row["accountMutationPending"]=original&&row.contains("_nearbyMutationOp");
            row["canRouteMutation"]=!original&&!deleted&&!requestState.value("pending").toBool()&&row.value("outgoing").toBool()&&
                (row.value("delivery")=="sent"||row.value("delivery")=="read")&&!row.value("_nearbyQueued").toBool()&&
                !decodeFingerprint(ref.value("peerPin")).isEmpty()&&accountIdentityIndex_->route(key,accountMembership_,{})==Index::Route::PairedOriginRequired;
        }
        rows.append(row);
        group["messages"]=rows;
        auto transportIds=group.value("transportPeerIds").toStringList();
        if(!transportIds.contains(it.key()))transportIds.append(it.key());
        group["transportPeerIds"]=transportIds;
    }
    QVariantList result;
    for(auto group:groups) {
        auto rows=group.value("messages").toList();
        std::stable_sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){
            return a.toMap().value("receivedAt").toLongLong()<b.toMap().value("receivedAt").toLongLong();
        });
        group["messages"]=rows;
        result.append(group);
    }
    return result;
}
QVariantMap PeerHub::experimentalAccountRoute(const QString &key) const {
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_)return {};
    const auto ref=accountIdentityIndex_->entry(key);
    const auto peerId=ref.value("peer").toString();
    const auto peer=peers_.constFind(peerId);
    const auto pin=peer!=peers_.cend()&&routeReady(*peer)?nearbyPinnedCertificate(peerId):QByteArray{};
    const auto route=accountIdentityIndex_->route(key,accountMembership_,pin);
    return {{"kind",route==Index::Route::LocalAuthority?"local-authority":
                    route==Index::Route::PairedOriginRequired?"paired-origin-required":"unavailable"},
            {"origin", ref.value("origin").toString()}, {"peer",peerId}, {"message",ref.value("message").toString()},
            {"outgoing",ref.value("outgoing").toBool()}};
}

namespace {
QString actionDirectory(const QString &account, const QString &kind) {
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return root.isEmpty()||decodeFingerprint(account).isEmpty()?QString{}:QDir(root).filePath("linked-read-actions-v1/"+account+"/"+kind);
}
QJsonObject actionReadFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)||f.size()>2*1024*1024)return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}
bool actionWriteFile(const QString &path,const QJsonObject &row) {
    const auto dir=QFileInfo(path).absolutePath();
    if(!QDir().mkpath(dir))return false;
    if(!QFileInfo::exists(path)&&QDir(dir).entryList({"*.json"},QDir::Files|QDir::NoSymLinks).size()>=4096)return false;
    const auto b=QJsonDocument(row).toJson(QJsonDocument::Compact);
    qint64 bytes=b.size();for(const auto &file:QDir(dir).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks))if(file.absoluteFilePath()!=path)bytes+=file.size();
    if(bytes>32LL*1024*1024)return false;
    QSaveFile f(path);f.setDirectWriteFallback(false);
    return b.size()<=2*1024*1024&&f.open(QIODevice::WriteOnly)&&f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)&&f.write(b)==b.size()&&f.commit();
}
QString actionScope(const QByteArray &scope) {return QString::fromLatin1(QCryptographicHash::hash(scope,QCryptographicHash::Sha256).toHex());}
bool validActionIntent(const QJsonObject &i, bool allowSend,bool allowReaction=false,bool allowPin=false,bool allowLongText=false,bool allowMutation=false,bool allowReply=false) {
    const bool reply=i.value("action")=="send-reply",send=i.value("action")=="send-text"||reply, reaction=i.value("action")=="reaction",pinAction=i.value("action")=="pin",edit=i.value("action")=="edit-text",erase=i.value("action")=="delete-text",mutation=edit||erase;
    const auto text=i.value("text").toString(),emoji=i.value("emoji").toString();const auto rev=i.value("revision");
    const int revision=rev.toInt(-1);
    const bool body=send?(allowSend&&(!reply||allowReply&&allowLongText)&&i.size()==7&&i.value("outgoing").isBool()&&i.value("text").isString()&&validText(text)&&text.trimmed()==text&&text.toUtf8().size()<=(allowLongText?kMaxTextBytes:3072))
        :reaction?(allowReaction&&i.size()==8&&i.value("outgoing").isBool()&&i.value("emoji").isString()&&validReaction(emoji)&&rev.isDouble()&&revision>=0&&revision<kMaxReactionRevision)
        :pinAction?(allowPin&&i.size()==8&&i.value("outgoing").isBool()&&i.value("pinned").isBool()&&rev.isDouble()&&revision>=0&&revision<kMaxReactionRevision)
        :mutation?(allowMutation&&allowLongText&&i.size()==8&&i.value("outgoing")==QJsonValue(true)&&i.value("text").isString()
            &&(erase?text.isEmpty():validText(text)&&text.trimmed()==text)&&rev.isDouble()&&revision>=0&&revision<kMaxReactionRevision)
        :(i.size()==5&&i.value("action")=="read");
    return body&&isId(i.value("operation").toString())&&isId(i.value("peer").toString())&&isId(i.value("message").toString())
        &&decodeFingerprint(i.value("peerPin")).size()==32;
}
}
void PeerHub::setExperimentalUnifiedUi(bool enabled) {
    if (experimentalUnifiedUi_ == enabled) return;
    experimentalUnifiedUi_ = enabled;
    emit experimentalUnifiedChanged();
}
QVariantList PeerHub::experimentalUnifiedGroups() const {
    // No ambiguous, stale-account or name-derived grouping. The ordinary
    // Nearby list remains the source of physical device routing and tools.
    if (!experimentalUnifiedUi_ || !linkedTextHistoryEnabled_) return {};
    auto groups = experimentalAccountConversations();
    const auto pendingReplies=accountReplyOutbox();
    QHash<QString,int> references;
    for (const auto &v : groups) {
        const auto g=v.toMap();
        for(const auto &id:g.value("transportPeerIds").toStringList()) ++references[id];
    }
    QVariantList result;
    for(const auto &v:groups) {
        auto g=v.toMap();
        if(g.value("archived").toBool())continue;
        auto ids=g.value("transportPeerIds").toStringList(); ids.sort();
        bool eligible=!ids.isEmpty(), hasReplica=false;
        for(const auto &id:ids) {
            const auto it=peers_.constFind(id);
            if(references[id]!=1 || it==peers_.cend() || it->linkedChat || it->securityConflict || !it->listed()) eligible=false;
        }
        auto rows=g.value("messages").toList();
        for(const auto &entry:rows) if(entry.toMap().contains("_linkedHistoryOrigin")) hasReplica=true;
        if(!eligible || (!hasReplica && ids.size()<2))continue;
        // Don't hide unindexed/queued/oversize historical messages. Preserve
        // local original rows from each uniquely allocated physical peer.
        QSet<QString> keys;
        for(const auto &entry:rows) keys.insert(entry.toMap().value("sourceRecordKey").toString());
        for(const auto &id:ids) {
            const auto &peer=peers_[id];
            for(const auto &entry:peer.messages) {
                auto row=entry.toMap();
                if(MessageViewFlags::hidden(row)||row.contains("_linkedHistoryOrigin"))continue;
                const auto key=NearlineAccountIdentity::recordKey(id_,id,row.value("messageId").toString(),row.value("outgoing").toBool());
                if(key.isEmpty()||keys.contains(key))continue;
                // Unindexed original rows are visible, but may not be routed.
                row["sourceRecordKey"]=key; rows.append(row);keys.insert(key);
            }
        }
        // Keep durable local send intents visible until the source journal
        // explicitly materializes the original row, not just an origin receipt.
        const auto directory=actionDirectory(accountMembership_.account(),"outbox");
        if(!directory.isEmpty())for(const auto &file:QDir(directory).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks)){
            const auto item=actionReadFile(file.absoluteFilePath()), i=item.value("intent").toObject();
            const auto action=i.value("action").toString();
            if(action!="send-text"&&action!="reaction"&&action!="pin")continue;
            const auto key=NearlineAccountIdentity::recordKey(item.value("origin").toString(),i.value("peer").toString(),i.value("message").toString(),i.value("outgoing").toBool());
            if(!keys.contains(key))continue;
            if(action=="pin"){
                const auto status=accountReadStatus(i.value("operation").toString());
                for(auto &entry:rows){
                    auto row=entry.toMap();
                    if(row.value("sourceRecordKey")!=key||row.value("accountPinRevision").toInt()>i.value("revision").toInt())continue;
                    if(status=="pending"||status=="origin-applied")row["pinPending"]=true;
                    else if(status=="conflict"||status=="revoked")row["pinFailed"]=true;
                    entry=row;break;
                }
                continue;
            }
            if(action=="reaction"){
                const auto status=accountReadStatus(i.value("operation").toString());
                for(auto &entry:rows){
                    auto row=entry.toMap();
                    if(row.value("sourceRecordKey")!=key||row.value("_myReactionRevision").toInt()>i.value("revision").toInt())continue;
                    if(status=="pending"||status=="origin-queued"){
                        row["reactionPending"]=true;row["pendingReactionEmoji"]=i.value("emoji").toString();
                    }else if(status=="conflict"||status=="revoked")row["reactionFailed"]=true;
                    entry=row;break;
                }
                continue;
            }
            const auto source=NearlineAccountIdentity::recordKey(item.value("origin").toString(),i.value("peer").toString(),item.value("sourceMessage").toString(),true);
            if(!source.isEmpty()&&keys.contains(source))continue;
            const auto op=i.value("operation").toString();
            const auto status=accountReadStatus(op);
            if(status.isEmpty())continue;
            rows.append(QVariantMap{{"kind","text"},{"text",i.value("text").toString()},{"outgoing",true},
                {"sourceRecordKey","intent:"+op},{"pendingOnly",true},{"delivery",status},
                {"receivedAt",item.value("queuedAt").toString().toLongLong()},{"messageId",op}});
        }
        for(const auto &value:pendingReplies){
            const auto reply=value.toMap();const auto target=reply.value("targetRecordKey").toString();
            if(!keys.contains(target)||reply.value("status")=="source-updated")continue;
            const auto operation=reply.value("operation").toString();
            if(!isId(operation))continue;
            const auto source=NearlineAccountIdentity::recordKey(reply.value("origin").toString(),reply.value("peer").toString(),reply.value("sourceMessage").toString(),true);
            if(!source.isEmpty()&&keys.contains(source))continue;
            const auto ref=accountIdentityIndex_->entry(target);
            rows.append(QVariantMap{{"kind","text"},{"text",reply.value("text")},{"outgoing",true},
                {"sourceRecordKey","intent:"+operation},{"pendingOnly",true},{"delivery",reply.value("status")},
                {"receivedAt",reply.value("queuedAt").toLongLong()},{"messageId",operation},
                {"accountReplyKnown",true},{"accountReplyTo",ref.value("message").toString()},
                {"replyTargetSourceRecordKey",target},{"replyAvailable",reply.value("replyAvailable")}});
        }
        for(auto &entry:rows){
            auto row=entry.toMap();
            if(row.value("kind")=="text"&&!row.value("pendingOnly").toBool()&&!row.value("messageDeleted").toBool()
                    &&!row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")&&!row.value("reactionPending").toBool()){
                const auto route=experimentalAccountRoute(row.value("sourceRecordKey").toString());
                const auto peer=peers_.constFind(route.value("peer").toString());
                row["reactionEnabled"]=(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")&&row.contains("_myReactionRevision"))
                    ||(route.value("kind")=="local-authority"&&!row.contains("_linkedHistoryOrigin")&&peer!=peers_.cend()&&peer->interactions);
            }
            if(row.value("kind")=="text"&&row.value("accountPinKnown").toBool()&&!row.value("pinPending").toBool()
                    &&!row.value("pendingOnly").toBool()&&!row.value("messageDeleted").toBool()&&!row.value("_nearbyQueued").toBool()
                    &&!row.contains("_nearbyMutationOp")&&(!row.value("outgoing").toBool()||row.value("delivery")=="sent"||row.value("delivery")=="read")){
                const auto key=row.value("sourceRecordKey").toString();
                const auto ref=accountIdentityIndex_->entry(key);
                const auto route=experimentalAccountRoute(key);
                row["pinEnabled"]=(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")&&row.contains("_accountPinRevision"))
                    ||(!row.contains("_linkedHistoryOrigin")&&ref.value("account")==accountMembership_.account()&&ref.value("origin")==id_);
            }
            if(row.value("kind")=="text"&&!row.contains("_linkedHistoryOrigin")&&!row.value("pendingOnly").toBool()
                    &&row.value("outgoing").toBool()&&!row.value("messageDeleted").toBool()&&!row.value("_nearbyQueued").toBool()
                    &&!row.contains("_nearbyMutationOp")&&(row.value("delivery")=="sent"||row.value("delivery")=="read")){
                const auto route=experimentalAccountRoute(row.value("sourceRecordKey").toString());
                const auto peer=peers_.constFind(route.value("peer").toString());
                row["localMutationEnabled"]=route.value("kind")=="local-authority"&&peer!=peers_.cend()&&peer->messageMutation&&routeReady(*peer);
                row["accountMutationRevision"]=row.value("_mutationRevision").toInt();
            }
            entry=row;
        }
        std::stable_sort(rows.begin(),rows.end(),[](const auto &a,const auto &b){
            const auto left=a.toMap(),right=b.toMap();
            const auto at=left.value("receivedAt").toLongLong(),bt=right.value("receivedAt").toLongLong();
            return at==bt?left.value("sourceRecordKey").toString()<right.value("sourceRecordKey").toString():at<bt;
        });
        g["messages"]=rows;
        g["representative"]=ids.first();
        g["name"]=peers_.value(ids.first()).name;
        qint64 activity=0; int unread=0; bool online=false;
        for(const auto &entry:rows){
            const auto row=entry.toMap();
            activity=qMax(activity,row.value("receivedAt").toLongLong());
            if(!row.value("outgoing").toBool()&&row.value("homeUnread").toBool())++unread;
        }
        for(const auto &id:ids) online=online||peers_.value(id).online;
        g["lastActivity"]=activity;g["unread"]=unread;g["online"]=online;
        result.append(g);
    }
    return result;
}
QString PeerHub::sendExperimentalUnified(const QString &conversation,const QString &text) {
    const auto body=text.trimmed();
    if(!validText(body))return {};
    for(const auto &v:experimentalUnifiedGroups()){
        const auto g=v.toMap();if(g.value("conversationId")!=conversation)continue;
        const auto rows=g.value("messages").toList();
        // A linked member creates a single local operation, even if delivery
        // must wait for renewal. Never bypass grouping evidence through the
        // ordinary physical-peer send path after the first successful send.
        if(accountMemberEvidenceEnabled_&&accountMembership_.owner()!=accountMembership_.self()){
            QString pendingAnchor;
            for(auto it=rows.crbegin();it!=rows.crend();++it){
                const auto row=it->toMap();
                if(row.value("kind")!="text"||row.value("pendingOnly").toBool()||row.value("messageDeleted").toBool())continue;
                const auto key=row.value("sourceRecordKey").toString();
                const auto target=accountIdentityIndex_->entry(key).value("peer").toString();
                if(!directAccountReferenceEligible(target,key))continue;
                if(directAccountTextAuthority(target,key))return sendAccountTextDirect(key,body,newId());
                if(pendingAnchor.isEmpty())pendingAnchor=key;
            }
            return pendingAnchor.isEmpty()?QString{}:sendAccountTextDirect(pendingAnchor,body,newId());
        }
        QString pairedAnchor;
        for(auto it=rows.crbegin();it!=rows.crend();++it){
            const auto row=it->toMap();
            if(row.value("kind")!="text"||row.value("pendingOnly").toBool()||row.value("messageDeleted").toBool())continue;
            const auto key=row.value("sourceRecordKey").toString();
            const auto route=experimentalAccountRoute(key);
            if(route.value("kind")=="local-authority"&&!row.contains("_linkedHistoryOrigin")){
                const auto target=route.value("peer").toString();
                if(accountMemberEvidenceEnabled_){
                    const auto peer=peers_.constFind(target);
                    if(peer==peers_.cend()||!routeReady(*peer))continue;
                    // Historical membership can retain a merged timeline, but
                    // selecting an alias for a new message requires fresh proof.
                    auto anchor=target;
                    const auto liveOwner=verifiedLinkedProfileOwner(target,*peer);
                    if(!liveOwner.isEmpty())anchor=liveOwner;
                    if(NearlineAccountIdentity::principal({anchor,nearbyPinnedCertificate(anchor)})!=g.value("peerPrincipal").toString())continue;
                }
                if(sendTo(target,body))return QStringLiteral("local-queued");
                return {};
            }
            if(pairedAnchor.isEmpty()&&route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin"))pairedAnchor=key;
        }
        if(!pairedAnchor.isEmpty()){
            const auto op=queueAccountText(pairedAnchor,body);
            if(!op.isEmpty()){emit experimentalUnifiedChanged();return op;}
        }
        return {};
    }
    return {};
}
QString PeerHub::sendExperimentalUnifiedReply(const QString &conversation,const QString &key,const QString &text) {
    const auto body=text.trimmed();if(!validText(body))return {};
    for(const auto &value:experimentalUnifiedGroups()){
        const auto group=value.toMap();if(group.value("conversationId")!=conversation)continue;
        for(const auto &v:group.value("messages").toList()){
            const auto row=v.toMap();
            if(row.value("sourceRecordKey")!=key||row.value("kind")!="text"||!row.value("canReplyFromAccount").toBool()
                ||row.value("pendingOnly").toBool()||row.value("messageDeleted").toBool())continue;
            const auto route=experimentalAccountRoute(key);
            if(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")){
                const auto op=queueAccountReply(key,body);if(!op.isEmpty())emit experimentalUnifiedChanged();return op;
            }
            if(route.value("kind")!="local-authority"||row.contains("_linkedHistoryOrigin")||!sendAccountReply(key,body))return {};
            emit experimentalUnifiedChanged();return QStringLiteral("local-queued");
        }
    }
    return {};
}
bool PeerHub::readExperimentalUnified(const QString &conversation,const QString &key) {
    for(const auto &v:experimentalUnifiedGroups()){
        const auto group=v.toMap();if(group.value("conversationId")!=conversation)continue;
        for(const auto &value:group.value("messages").toList()){
            const auto row=value.toMap();
            if(row.value("sourceRecordKey")!=key||row.value("kind")!="text"||row.value("outgoing").toBool()||!row.value("homeUnread").toBool())continue;
            const auto route=experimentalAccountRoute(key);
            if(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")){
                // A read already queued for the same immutable record need not
                // generate another intent on every UI refresh/restart.
                const auto directory=actionDirectory(accountMembership_.account(),"outbox");
                if(!directory.isEmpty())for(const auto &file:QDir(directory).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks)){
                    const auto item=actionReadFile(file.absoluteFilePath()), i=item.value("intent").toObject();
                    if(i.value("action")=="read"&&i.value("peer")==route.value("peer").toString()&&i.value("message")==route.value("message").toString()
                            &&item.value("origin")==route.value("origin").toString()){
                        const auto status=accountReadStatus(i.value("operation").toString());
                        if(status=="pending"||status=="origin-queued")return true;
                    }
                }
                return !queueAccountRead(key).isEmpty();
            }
            if(route.value("kind")=="local-authority"&&!row.contains("_linkedHistoryOrigin")){
                const auto peerId=route.value("peer").toString(), mid=route.value("message").toString();
                const auto peer=peers_.constFind(peerId);
                if(peer==peers_.cend())return false;
                for(qsizetype n=0;n<peer->messages.size();++n){
                    auto original=peer->messages[n].toMap();
                    if(original.value("messageId")!=mid||original.value("outgoing").toBool()||original.contains("_linkedHistoryOrigin"))continue;
                    original.remove("homeUnread");
                    if(peer->interactions&&!original.value("_nearbyReadConfirmed").toBool()&&!original.contains("_nearbyReadOp"))original["_nearbyReadOp"]=newId();
                    if(!setInteractionRow(peerId,n,original,true))return false;
                    emit peersChanged();flushQueuedText();return true;
                }
            }
        }
    }
    return false;
}
bool PeerHub::reactExperimentalUnified(const QString &conversation,const QString &key,const QString &emoji) {
    if(!validReaction(emoji))return false;
    for(const auto &value:experimentalUnifiedGroups()){
        const auto group=value.toMap();if(group.value("conversationId")!=conversation)continue;
        for(const auto &v:group.value("messages").toList()){
            const auto row=v.toMap();
            if(row.value("sourceRecordKey")!=key||!row.value("reactionEnabled").toBool())continue;
            if(row.value("myReaction").toString()==emoji)return true;
            const auto route=experimentalAccountRoute(key);
            if(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")){
                const auto operation=queueAccountReaction(key,emoji);
                if(operation.isEmpty())return false;
                emit experimentalUnifiedChanged();return true;
            }
            if(route.value("kind")!="local-authority"||row.contains("_linkedHistoryOrigin"))return false;
            const auto id=route.value("peer").toString(),mid=route.value("message").toString();
            const auto peer=peers_.constFind(id);
            if(peer==peers_.cend()||!peer->interactions||!routeReady(*peer))return false;
            for(qsizetype n=0;n<peer->messages.size();++n){
                auto original=peer->messages[n].toMap();
                if(original.value("messageId")!=mid||original.value("outgoing").toBool()!=route.value("outgoing").toBool()
                        ||original.contains("_linkedHistoryOrigin")||original.value("kind")!="text")continue;
                const int revision=original.value("_myReactionRevision").toInt()+1;
                if(revision<1||revision>kMaxReactionRevision)return false;
                if(emoji.isEmpty())original.remove("myReaction");else original["myReaction"]=emoji;
                original["_myReactionRevision"]=revision;original["_nearbyReactionOp"]=newId();
                for(const auto &suffix:QStringList{"Receipt","PeerPin","Account","Requester","RequesterPin","Scope"})
                    original.remove("_linkedReaction"+suffix);
                if(!setInteractionRow(id,n,original,true))return false;
                flushQueuedText();emit experimentalUnifiedChanged();return true;
            }
            return false;
        }
    }
    return false;
}
bool PeerHub::pinExperimentalUnified(const QString &conversation,const QString &key,bool pinned) {
    for(const auto &value:experimentalUnifiedGroups()){
        const auto group=value.toMap();if(group.value("conversationId")!=conversation)continue;
        for(const auto &v:group.value("messages").toList()){
            const auto row=v.toMap();
            if(row.value("sourceRecordKey")!=key||!row.value("pinEnabled").toBool())continue;
            if(row.value("accountPinned").toBool()==pinned)return true;
            const auto route=experimentalAccountRoute(key);
            if(route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")){
                const auto operation=queueAccountPin(key,pinned);
                if(operation.isEmpty())return false;
                emit experimentalUnifiedChanged();return true;
            }
            // Pin is an account-local preference, so a verified original in
            // the current account may be changed offline, without a network
            // route or a third-party wire mutation.
            const auto ref=accountIdentityIndex_->entry(key);
            if(row.contains("_linkedHistoryOrigin")||ref.value("account")!=accountMembership_.account()||ref.value("origin")!=id_)return false;
            const auto peerId=ref.value("peer").toString(),mid=ref.value("message").toString();
            const auto peer=peers_.constFind(peerId);
            if(peer==peers_.cend()||peer->securityConflict||peer->linkedChat)return false;
            for(qsizetype n=0;n<peer->messages.size();++n){
                auto original=peer->messages[n].toMap();
                if(original.value("messageId")!=mid||original.value("outgoing").toBool()!=ref.value("outgoing").toBool()
                        ||original.contains("_linkedHistoryOrigin")||original.value("kind")!="text")continue;
                if(MessageViewFlags::hidden(original)||original.value("messageDeleted").toBool()||original.value("_nearbyQueued").toBool()
                    ||original.contains("_nearbyMutationOp")||(original.value("outgoing").toBool()&&original.value("delivery")!="sent"&&original.value("delivery")!="read"))return false;
                const auto revision=original.value("_accountPinRevision").toInt();
                if(revision<0||revision>=kMaxReactionRevision)return false;
                original["_accountPinned"]=pinned;original["pinnedLocal"]=pinned;original["_accountPinRevision"]=revision+1;
                original.remove("_linkedPinReceipt");original.remove("_linkedPinOperation");
                if(!setInteractionRow(peerId,n,original,true))return false;
                emit experimentalUnifiedChanged();return true;
            }
            return false;
        }
    }
    return false;
}
QString PeerHub::mutateExperimentalUnified(const QString &conversation,const QString &key,const QString &text,bool deleted,int expectedRevision) {
    const auto body=text.trimmed();
    if(expectedRevision<0||expectedRevision>=kMaxReactionRevision||(!deleted&&!validText(body)))return {};
    for(const auto &value:experimentalUnifiedGroups()){
        const auto group=value.toMap();if(group.value("conversationId")!=conversation)continue;
        for(const auto &v:group.value("messages").toList()){
            const auto row=v.toMap();
            if(row.value("sourceRecordKey")!=key||row.value("kind")!="text"||!row.value("outgoing").toBool()
                    ||row.value("messageDeleted").toBool()||row.value("pendingOnly").toBool()||row.value("accountMutationPending").toBool()
                    ||row.value("routedMutationPending").toBool()||row.value("accountMutationRevision").toInt()!=expectedRevision)continue;
            if(!deleted&&row.value("text")==body)return QStringLiteral("unchanged");
            const auto route=experimentalAccountRoute(key);
            if(row.value("canRouteMutation").toBool()&&route.value("kind")=="paired-origin-required"&&row.contains("_linkedHistoryOrigin")){
                const auto operation=deleted?queueAccountDelete(key):queueAccountEdit(key,body);
                if(!operation.isEmpty())emit experimentalUnifiedChanged();
                return operation;
            }
            if(!row.value("localMutationEnabled").toBool()||route.value("kind")!="local-authority"||row.contains("_linkedHistoryOrigin"))return {};
            const auto peer=route.value("peer").toString(),mid=route.value("message").toString();
            if(!mutateOutgoingForPeer(peer,mid,body,deleted))return {};
            emit experimentalUnifiedChanged();
            return QStringLiteral("local-queued");
        }
    }
    return {};
}
QString PeerHub::queueAccountRead(const QString &key) {return queueAccountIntent(key,{},false);}
QString PeerHub::queueAccountText(const QString &key,const QString &text) {return queueAccountIntent(key,text.trimmed(),true);}
QString PeerHub::queueAccountReply(const QString &key,const QString &text){return queueAccountIntent(key,text.trimmed(),true,true);}
bool PeerHub::sendAccountReply(const QString &key,const QString &text){
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_)return false;
    const auto ref=accountIdentityIndex_->entry(key);const auto peerId=ref.value("peer").toString(),mid=ref.value("message").toString();
    if(accountIdentityIndex_->route(key,accountMembership_,nearbyPinnedCertificate(peerId))!=Index::Route::LocalAuthority||
        ref.value("origin")!=id_||!uniqueOriginalReplyAnchor(peerId,mid,ref.value("outgoing").toBool(),true))return false;
    return sendTextTo(peerId,text,mid,key);
}
bool PeerHub::rememberSettledReplyObservation(const QString &origin,const QString &peerId,const QVariantMap &row){
    if(!row.value("outgoing").toBool()||row.value("_linkedHistoryOrigin")!=origin||
        (!row.value("messageDeleted").toBool()&&(!row.value("_linkedReplyKnown").toBool()||row.value("_linkedReplyTo").toString().isEmpty())))return true;
    const auto account=accountMembership_.account(),dir=actionDirectory(account,"outbox");
    if(dir.isEmpty())return false;
    if(replyReceiptAccount_!=account){
        replyReceiptPaths_.clear();replyReceiptAccount_=account;
        for(const auto &file:QDir(dir).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks)){
            const auto request=actionReadFile(file.absoluteFilePath()),intent=request.value("intent").toObject();
            if(intent.value("action")=="send-reply"&&request.value("status")=="origin-queued"&&isId(request.value("sourceMessage").toString()))
                replyReceiptPaths_[request.value("origin").toString()+intent.value("peer").toString()+request.value("sourceMessage").toString()]=file.absoluteFilePath();
        }
    }
    const auto key=origin+peerId+row.value("messageId").toString(),path=replyReceiptPaths_.value(key);
    if(path.isEmpty())return true;
    auto request=actionReadFile(path);const auto intent=request.value("intent").toObject();
    const auto pair=accountMembership_.pair(origin);
    if(!validActionIntent(intent,true,true,true,true,true,true)||intent.value("action")!="send-reply"||
        request.value("origin")!=origin||request.value("sourceMessage")!=row.value("messageId").toString()||intent.value("peer")!=peerId||
        request.value("status")!="origin-queued"||request.value("pin")!=QString::fromLatin1(pair.device.pin.toHex())||
        request.value("scope")!=actionScope(pair.scope)||!accountMembership_.allows(pair.device,pair.scope))return false;
    if(!row.value("messageDeleted").toBool()&&row.value("_linkedReplyTo")!=intent.value("message").toString())return false;
    if(request.value("sourceObserved")==QJsonValue(true))return true;
    // This records a durably observed settled replica, not an external
    // acknowledgement attributable to this specific operation.
    request["sourceObserved"]=true;return actionWriteFile(path,request);
}
QVariantList PeerHub::accountReplyOutbox(const QString &targetKey) const {
    using namespace NearlineAccountIdentity;
    QVariantList result;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_)return result;
    const auto account=targetKey.isEmpty()?accountMembership_.account():accountIdentityIndex_->entry(targetKey).value("account").toString();
    const auto dir=actionDirectory(account,"outbox");if(dir.isEmpty())return result;
    for(const auto &file:QDir(dir).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time|QDir::Reversed)){
        const auto row=actionReadFile(file.absoluteFilePath()),intent=row.value("intent").toObject();
        if(intent.value("action")!="send-reply"||!validActionIntent(intent,true,true,true,true,true,true))continue;
        const auto origin=row.value("origin").toString(),peerId=intent.value("peer").toString();
        const auto target=recordKey(origin,peerId,intent.value("message").toString(),intent.value("outgoing").toBool());
        if(target.isEmpty()||(!targetKey.isEmpty()&&targetKey!=target))continue;
        const auto ref=accountIdentityIndex_->entry(target);if(ref.isEmpty()||ref.value("account")!=account)continue;
        const auto pair=accountMembership_.pair(origin);
        const auto rawStatus=row.value("status").toString();auto status=rawStatus;const auto source=row.value("sourceMessage").toString();
        bool pending=status=="pending"||status=="origin-queued";
        if(status=="origin-queued"&&row.value("sourceObserved")==QJsonValue(true)){status="source-updated";pending=false;}
        if(status=="origin-queued"&&isId(source)){
            const auto peer=peers_.constFind(peerId);
            if(peer!=peers_.cend())for(const auto &v:peer->messages){const auto message=v.toMap();
                if(message.value("_linkedHistoryOrigin")==origin&&message.value("messageId")==source&&message.value("outgoing").toBool()&&
                    (message.value("messageDeleted").toBool()||(message.value("_linkedReplyKnown").toBool()&&message.value("_linkedReplyTo")==intent.value("message").toString()))){
                    status="source-updated";pending=false;break;
                }
            }
        }
        if(pending&&(account!=accountMembership_.account()||!accountMembership_.allows(pair.device,pair.scope)||row.value("scope")!=actionScope(pair.scope)||
            row.value("pin")!=QString::fromLatin1(pair.device.pin.toHex()))){status="revoked";pending=false;}
        result.append(QVariantMap{{"operation",intent.value("operation").toString()},{"targetRecordKey",target},{"text",intent.value("text").toString()},
            {"origin",origin},{"peer",peerId},{"status",status},{"receiptStatus",rawStatus},{"pending",pending},{"sourceMessage",source},
            {"replyAvailable",accountReplyAvailable(peerId,target,origin)},{"queuedAt",row.value("queuedAt").toString().toLongLong()}});
    }
    return result;
}
QString PeerHub::queueAccountIntent(const QString &key,const QString &text,bool send,bool reply) {
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!options_.saveHistory)return {};
    const auto r=accountIdentityIndex_->entry(key);
    const auto origin=r.value("origin").toString();
    const auto pair=accountMembership_.pair(origin);
    if((!send&&r.value("outgoing").toBool())||(send&&(!validText(text)||text.toUtf8().size()>kMaxTextBytes))||decodeFingerprint(r.value("peerPin")).isEmpty()
        ||accountIdentityIndex_->route(key,accountMembership_,{})!=NearlineAccountIdentity::Index::Route::PairedOriginRequired)return {};
    const auto peer=peers_.constFind(r.value("peer").toString());
    bool visible=false;
    if(peer!=peers_.cend())for(const auto &v:peer->messages){const auto row=v.toMap();if(row.value("_linkedHistoryOrigin")==origin&&row.value("messageId")==r.value("message").toString()
        &&row.value("outgoing").toBool()==r.value("outgoing").toBool()&&!MessageViewFlags::hidden(row)&&!row.value("messageDeleted").toBool())visible=true;}
    if(!visible)return {};
    if(reply){
        bool settled=false;
        for(const auto &v:peer->messages){const auto row=v.toMap();
            if(row.value("_linkedHistoryOrigin")==origin&&row.value("messageId")==r.value("message").toString()&&
                row.value("outgoing").toBool()==r.value("outgoing").toBool()&&row.value("kind")=="text"&&!MessageViewFlags::hidden(row)&&
                !row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")&&
                (!row.value("outgoing").toBool()||row.value("delivery")=="sent"||row.value("delivery")=="read"))settled=true;}
        if(!settled)return {};
        for(const auto &v:accountReplyOutbox(key)){const auto row=v.toMap();if(row.value("pending").toBool()&&row.value("text")==text)return row.value("operation").toString();}
    }
    const auto dir=actionDirectory(accountMembership_.account(),"outbox");
    if(dir.isEmpty())return {};
    const auto op=newId();
    QJsonObject intent{{"operation",op},{"peer",r.value("peer")},{"message",r.value("message")},{"peerPin",r.value("peerPin")},{"action",reply?"send-reply":send?"send-text":"read"}};
    if(send){intent["outgoing"]=r.value("outgoing");intent["text"]=text;}
    return actionWriteFile(QDir(dir).filePath(op+".json"),{{"intent",intent},{"origin",origin},{"pin",r.value("originPin")},
        {"scope",actionScope(pair.scope)},{"status","pending"},{"queuedAt",QString::number(QDateTime::currentMSecsSinceEpoch())}})?op:QString{};
}
QString PeerHub::queueAccountReaction(const QString &key,const QString &emoji) {
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!options_.saveHistory||!validReaction(emoji))return {};
    const auto ref=accountIdentityIndex_->entry(key);
    const auto origin=ref.value("origin").toString(),peerId=ref.value("peer").toString();
    const auto pair=accountMembership_.pair(origin);
    if(decodeFingerprint(ref.value("peerPin")).isEmpty()||accountIdentityIndex_->route(key,accountMembership_,{})!=Index::Route::PairedOriginRequired)return {};
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend())return {};
    for(const auto &value:peer->messages){
        const auto row=value.toMap();
        if(row.value("_linkedHistoryOrigin")!=origin||row.value("messageId")!=ref.value("message").toString()
            ||row.value("outgoing").toBool()!=ref.value("outgoing").toBool()||row.value("kind")!="text")continue;
        if(!row.contains("_myReactionRevision")||MessageViewFlags::hidden(row)||row.value("messageDeleted").toBool())return {};
        const auto revision=row.value("_myReactionRevision").toInt();
        if(revision<0||revision>=kMaxReactionRevision)return {};
        const auto dir=actionDirectory(accountMembership_.account(),"outbox"),op=newId();if(dir.isEmpty())return {};
        QJsonObject intent{{"operation",op},{"peer",ref.value("peer")},{"message",ref.value("message")},{"peerPin",ref.value("peerPin")},
            {"action","reaction"},{"outgoing",ref.value("outgoing")},{"emoji",emoji},{"revision",revision}};
        return actionWriteFile(QDir(dir).filePath(op+".json"),{{"intent",intent},{"origin",origin},{"pin",ref.value("originPin")},
            {"scope",actionScope(pair.scope)},{"status","pending"}})?op:QString{};
    }
    return {};
}
QString PeerHub::queueAccountPin(const QString &key,bool pinned) {
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!options_.saveHistory)return {};
    const auto ref=accountIdentityIndex_->entry(key);
    const auto origin=ref.value("origin").toString(),peerId=ref.value("peer").toString();
    const auto pair=accountMembership_.pair(origin);
    if(decodeFingerprint(ref.value("peerPin")).isEmpty()||accountIdentityIndex_->route(key,accountMembership_,{})!=Index::Route::PairedOriginRequired)return {};
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend())return {};
    for(const auto &value:peer->messages){
        const auto row=value.toMap();
        if(row.value("_linkedHistoryOrigin")!=origin||row.value("messageId")!=ref.value("message").toString()
            ||row.value("outgoing").toBool()!=ref.value("outgoing").toBool()||row.value("kind")!="text")continue;
        if(!row.contains("_accountPinRevision")||!row.contains("_accountPinned")||MessageViewFlags::hidden(row)||row.value("messageDeleted").toBool())return {};
        const auto revision=row.value("_accountPinRevision").toInt();
        if(revision<0||revision>=kMaxReactionRevision)return {};
        const auto dir=actionDirectory(accountMembership_.account(),"outbox"),op=newId();if(dir.isEmpty())return {};
        QJsonObject intent{{"operation",op},{"peer",ref.value("peer")},{"message",ref.value("message")},{"peerPin",ref.value("peerPin")},
            {"action","pin"},{"outgoing",ref.value("outgoing")},{"pinned",pinned},{"revision",revision}};
        return actionWriteFile(QDir(dir).filePath(op+".json"),{{"intent",intent},{"origin",origin},{"pin",ref.value("originPin")},
            {"scope",actionScope(pair.scope)},{"status","pending"}})?op:QString{};
    }
    return {};
}
QHash<QString,QJsonObject> PeerHub::latestMutationRequests(const QString &account) const {
    QHash<QString,QJsonObject> result;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_)return result;
    const auto dir=actionDirectory(account.isEmpty()?accountMembership_.account():account,"outbox");if(dir.isEmpty())return result;
    for(const auto &file:QDir(dir).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time)){
        const auto request=actionReadFile(file.absoluteFilePath()),intent=request.value("intent").toObject();
        if((intent.value("action")!="edit-text"&&intent.value("action")!="delete-text")||!validActionIntent(intent,true,true,true,true,true))continue;
        const auto key=NearlineAccountIdentity::recordKey(request.value("origin").toString(),intent.value("peer").toString(),intent.value("message").toString(),true);
        if(!result.contains(key))result.insert(key,request);
    }
    return result;
}
QVariantMap PeerHub::mutationRequestState(const QString &key,const QJsonObject &request) const {
    if(request.isEmpty()||!accountIdentityIndex_)return {};
    const auto intent=request.value("intent").toObject(),ref=accountIdentityIndex_->entry(key);
    if(ref.isEmpty())return {};
    const auto origin=request.value("origin").toString();const auto pair=accountMembership_.pair(origin);
    const auto receiptStatus=request.value("status").toString();auto status=receiptStatus;
    bool pending=status=="pending"||status=="origin-queued";
    if(pending&&receiptStatus=="origin-queued"){
        const auto peer=peers_.constFind(intent.value("peer").toString());
        if(peer!=peers_.cend())for(const auto &value:peer->messages){const auto row=value.toMap();
            if(row.value("_linkedHistoryOrigin")!=origin||row.value("messageId")!=intent.value("message").toString()||!row.value("outgoing").toBool())continue;
            const int expected=intent.value("revision").toInt()+1,actual=row.value("_mutationRevision").toInt();
            if(actual>=expected){
                const bool deleted=intent.value("action")=="delete-text";
                const bool exact=actual==expected&&row.value("messageDeleted").toBool()==deleted&&
                    (deleted||row.value("text").toString()==intent.value("text").toString());
                status=exact?"source-updated":"superseded";pending=false;
            }
            break;
        }
    }
    if(pending&&(ref.value("account")!=accountMembership_.account()||!accountMembership_.allows(pair.device,pair.scope)||request.value("pin")!=QString::fromLatin1(pair.device.pin.toHex())||request.value("scope")!=actionScope(pair.scope))){
        status="revoked";pending=false;
    }
    return {{"operation",intent.value("operation").toString()},{"status",status},{"receiptStatus",receiptStatus},{"pending",pending}};
}
QVariantMap PeerHub::routedMutationStatus(const QString &key) const {
    if(!accountIdentityIndex_)return {};
    const auto ref=accountIdentityIndex_->entry(key);if(ref.isEmpty())return {};
    return mutationRequestState(key,latestMutationRequests(ref.value("account").toString()).value(key));
}
QString PeerHub::queueAccountEdit(const QString &key,const QString &text){return queueAccountMutation(key,text.trimmed(),false);}
QString PeerHub::queueAccountDelete(const QString &key){return queueAccountMutation(key,{},true);}
QString PeerHub::queueAccountMutation(const QString &key,const QString &text,bool deleted){
    using namespace NearlineAccountIdentity;
    if(!linkedTextHistoryEnabled_||!accountIdentityIndex_||!options_.saveHistory||
        (deleted?!text.isEmpty():!validText(text)||text.trimmed()!=text))return {};
    const auto ref=accountIdentityIndex_->entry(key);
    const auto origin=ref.value("origin").toString(),peerId=ref.value("peer").toString();
    const auto pair=accountMembership_.pair(origin);
    if(ref.value("outgoing")!=QJsonValue(true)||decodeFingerprint(ref.value("peerPin")).isEmpty()||
        accountIdentityIndex_->route(key,accountMembership_,{})!=Index::Route::PairedOriginRequired)return {};
    const auto request=latestMutationRequests().value(key);const auto state=mutationRequestState(key,request);
    if(state.value("pending").toBool()){
        const auto intent=request.value("intent").toObject();
        return intent.value("action")==QJsonValue(deleted?"delete-text":"edit-text")&&intent.value("text").toString()==text?
            intent.value("operation").toString():QString{};
    }
    const auto peer=peers_.constFind(peerId);if(peer==peers_.cend())return {};
    for(const auto &value:peer->messages){const auto row=value.toMap();
        if(row.value("_linkedHistoryOrigin")!=origin||row.value("messageId")!=ref.value("message").toString()||
            !row.value("outgoing").toBool()||row.value("kind")!="text")continue;
        if(MessageViewFlags::hidden(row)||row.value("_nearbyQueued").toBool()||row.contains("_nearbyMutationOp")||
            (row.value("delivery")!="sent"&&row.value("delivery")!="read"))return {};
        if(!deleted&&row.value("text")==text)return {}; // already identical, no new action
        const int revision=row.value("_mutationRevision").toInt();if(revision<0||revision>=kMaxReactionRevision)return {};
        const auto dir=actionDirectory(accountMembership_.account(),"outbox"),op=newId();if(dir.isEmpty())return {};
        QJsonObject intent{{"operation",op},{"peer",ref.value("peer")},{"message",ref.value("message")},{"peerPin",ref.value("peerPin")},
            {"action",deleted?"delete-text":"edit-text"},{"outgoing",true},{"text",text},{"revision",revision}};
        return actionWriteFile(QDir(dir).filePath(op+".json"),{{"intent",intent},{"origin",origin},{"pin",ref.value("originPin")},
            {"scope",actionScope(pair.scope)},{"status","pending"}})?op:QString{};
    }
    return {};
}
QString PeerHub::accountReadStatus(const QString &op) const {
    if(!linkedTextHistoryEnabled_||!isId(op))return {};
    const auto dir=actionDirectory(accountMembership_.account(),"outbox");
    if(dir.isEmpty())return {};
    const auto row=actionReadFile(QDir(dir).filePath(op+".json"));
    const auto pair=accountMembership_.pair(row.value("origin").toString());
    if(row.value("status")=="pending"&&(!accountMembership_.allows(pair.device,pair.scope)||row.value("scope")!=actionScope(pair.scope)
        ||row.value("pin")!=QString::fromLatin1(pair.device.pin.toHex())))return "revoked";
    return row.value("status").toString();
}
QString PeerHub::accountTextSourceMessage(const QString &op) const {
    if(!linkedTextHistoryEnabled_||!isId(op))return {};
    const auto dir=actionDirectory(accountMembership_.account(),"outbox");
    if(dir.isEmpty())return {};
    const auto row=actionReadFile(QDir(dir).filePath(op+".json"));
    return row.value("status")=="origin-queued"&&(row.value("intent").toObject().value("action")=="send-text"||row.value("intent").toObject().value("action")=="send-reply")?row.value("sourceMessage").toString():QString{};
}
bool PeerHub::experimentalRoutedTextAuthority(const QString &peerId,const QString &messageId) const {
    if(!linkedTextHistoryEnabled_||!isId(peerId)||!isId(messageId))return false;
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend()||peer->securityConflict||peer->linkedChat)return false;
    for(const auto &value:peer->messages){
        const auto row=value.toMap();
        if(row.value("messageId")!=messageId||!row.value("outgoing").toBool()||row.value("kind")!="text"||!row.value("_nearbyQueued").toBool())continue;
        const auto owner=row.value("_linkedSendAccount").toString();
        const auto requester=row.value("_linkedSendRequester").toString();
        const auto pair=accountMembership_.pair(requester);
        const auto targetPin=decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedSendPeerPin")));
        const auto receiptKey=row.value("_linkedSendReceipt").toString();
        const auto directory=actionDirectory(owner,"receipts");
        if(directory.isEmpty()||owner!=accountMembership_.account()||!accountMembership_.allows(pair.device,pair.scope)
            ||row.value("_linkedSendRequesterPin")!=QString::fromLatin1(pair.device.pin.toHex())||row.value("_linkedSendScope")!=actionScope(pair.scope)
            ||targetPin.isEmpty()||accountMembership_.ownGroup({peerId,targetPin})||nearbyPinnedCertificate(peerId)!=targetPin||decodeFingerprint(receiptKey).isEmpty())return false;
        const auto reservation=actionReadFile(QDir(directory).filePath(receiptKey+".json"));
        const auto intent=reservation.value("intent").toObject();
        const auto receipt=reservation.value("receipt").toObject();
        const auto expectedKey=QString::fromLatin1(QCryptographicHash::hash(requester.toUtf8()+pair.device.pin+pair.scope+intent.value("operation").toString().toUtf8(),QCryptographicHash::Sha256).toHex());
        return receiptKey==expectedKey&&validActionIntent(intent,true,false,false,true,false,true)&&reservation.value("sourceOperation").toString()==messageId
            &&receipt.value("status")=="origin-queued"&&receipt.value("sourceMessage")==messageId&&receipt.value("operation")==intent.value("operation")
            &&((intent.value("action")=="send-text"&&row.value("replyTo").toString().isEmpty())||
                (intent.value("action")=="send-reply"&&row.value("replyTo")==intent.value("message").toString()&&
                    row.value("_linkedSendReplyTargetKey")==NearlineAccountIdentity::recordKey(id_,peerId,intent.value("message").toString(),intent.value("outgoing").toBool())&&
                    uniqueOriginalReplyAnchor(peerId,intent.value("message").toString(),intent.value("outgoing").toBool(),false)))&&intent.value("peer")==peerId&&intent.value("peerPin")==QString::fromLatin1(targetPin.toHex())
            &&intent.value("text")==row.value("text").toString();
    }
    return false;
}
bool PeerHub::experimentalRoutedReactionAuthority(const QString &peerId,const QString &mid,bool outgoing) const {
    if(!linkedTextHistoryEnabled_||!isId(peerId)||!isId(mid))return false;
    const auto peer=peers_.constFind(peerId);
    if(peer==peers_.cend()||peer->securityConflict||peer->linkedChat)return false;
    for(const auto &value:peer->messages){
        const auto row=value.toMap();
        if(row.value("messageId")!=mid||row.value("outgoing").toBool()!=outgoing||row.value("kind")!="text"||row.contains("_linkedHistoryOrigin"))continue;
        const auto owner=row.value("_linkedReactionAccount").toString(),requester=row.value("_linkedReactionRequester").toString();
        const auto pair=accountMembership_.pair(requester);
        const auto targetPin=decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedReactionPeerPin")));
        const auto receiptKey=row.value("_linkedReactionReceipt").toString(),operation=row.value("_nearbyReactionOp").toString();
        const auto directory=actionDirectory(owner,"receipts");
        if(directory.isEmpty()||owner!=accountMembership_.account()||!accountMembership_.allows(pair.device,pair.scope)||!isId(operation)
            ||row.value("_linkedReactionRequesterPin")!=QString::fromLatin1(pair.device.pin.toHex())||row.value("_linkedReactionScope")!=actionScope(pair.scope)
            ||targetPin.isEmpty()||accountMembership_.ownGroup({peerId,targetPin})||nearbyPinnedCertificate(peerId)!=targetPin||decodeFingerprint(receiptKey).isEmpty())return false;
        const auto reserved=actionReadFile(QDir(directory).filePath(receiptKey+".json"));
        const auto i=reserved.value("intent").toObject(),r=reserved.value("receipt").toObject();
        const auto key=QString::fromLatin1(QCryptographicHash::hash(requester.toUtf8()+pair.device.pin+pair.scope+i.value("operation").toString().toUtf8(),QCryptographicHash::Sha256).toHex());
        return receiptKey==key&&validActionIntent(i,true,true)&&i.value("action")=="reaction"&&reserved.value("sourceOperation")==operation
            &&r.value("status")=="origin-queued"&&r.value("operation")==i.value("operation")&&i.value("peer")==peerId&&i.value("message")==mid
            &&i.value("outgoing").toBool()==outgoing&&i.value("peerPin")==QString::fromLatin1(targetPin.toHex())
            &&i.value("emoji")==row.value("myReaction").toString()&&i.value("revision").toInt()+1==row.value("_myReactionRevision").toInt();
    }
    return false;
}
bool PeerHub::experimentalRoutedMutationAuthority(const QString &peerId,const QString &mid) const {
    if(!linkedTextHistoryEnabled_||!isId(peerId)||!isId(mid))return false;
    const auto peer=peers_.constFind(peerId);if(peer==peers_.cend()||peer->securityConflict||peer->linkedChat)return false;
    for(const auto &value:peer->messages){const auto row=value.toMap();
        if(row.value("messageId")!=mid||!row.value("outgoing").toBool()||row.value("kind")!="text"||row.contains("_linkedHistoryOrigin"))continue;
        const auto account=row.value("_linkedMutationAccount").toString(),requester=row.value("_linkedMutationRequester").toString();
        const auto pair=accountMembership_.pair(requester);const auto targetPin=decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedMutationPeerPin")));
        const auto receiptKey=row.value("_linkedMutationReceipt").toString(),operation=row.value("_nearbyMutationOp").toString();
        const auto directory=actionDirectory(account,"receipts");
        if(directory.isEmpty()||account!=accountMembership_.account()||!accountMembership_.allows(pair.device,pair.scope)||!isId(operation)||
            row.value("_linkedMutationRequesterPin")!=QString::fromLatin1(pair.device.pin.toHex())||row.value("_linkedMutationScope")!=actionScope(pair.scope)||
            targetPin.isEmpty()||accountMembership_.ownGroup({peerId,targetPin})||nearbyPinnedCertificate(peerId)!=targetPin||
            peer->verifiedMutationPin!=targetPin||decodeFingerprint(receiptKey).isEmpty())return false;
        const auto reservation=actionReadFile(QDir(directory).filePath(receiptKey+".json"));
        const auto intent=reservation.value("intent").toObject(),receipt=reservation.value("receipt").toObject();
        const auto expectedKey=QString::fromLatin1(QCryptographicHash::hash(requester.toUtf8()+pair.device.pin+pair.scope+intent.value("operation").toString().toUtf8(),QCryptographicHash::Sha256).toHex());
        const bool erased=row.value("messageDeleted").toBool();
        return receiptKey==expectedKey&&validActionIntent(intent,true,true,true,true,true)&&
            intent.value("action")==QJsonValue(erased?"delete-text":"edit-text")&&intent.value("peer")==peerId&&intent.value("message")==mid&&
            intent.value("peerPin")==QString::fromLatin1(targetPin.toHex())&&intent.value("text").toString()==(erased?QString{}:row.value("text").toString())&&
            intent.value("revision").toInt()+1==row.value("_mutationRevision").toInt()&&
            reservation.value("sourceOperation")==operation&&receipt.value("operation")==intent.value("operation")&&receipt.value("status")=="origin-queued";
    }
    return false;
}
QJsonObject PeerHub::nextAccountRead(const QString &origin,const QByteArray &pin,const QByteArray &scope,bool allowSend,bool allowReaction,bool allowPin,bool allowLongText,bool allowMutation,bool allowReply) const {
    if(!accountLinkAllowed(origin,pin,scope))return {};
    const auto dir=actionDirectory(accountMembership_.account(),"outbox");if(dir.isEmpty())return {};
    for(const auto &file:QDir(dir).entryInfoList({"*.json"},QDir::Files|QDir::NoSymLinks,QDir::Time|QDir::Reversed)){
        const auto row=actionReadFile(file.absoluteFilePath());const auto i=row.value("intent").toObject();
        if(row.value("origin")==origin&&row.value("pin")==QString::fromLatin1(pin.toHex())&&row.value("scope")==actionScope(scope)
            &&row.value("status")=="pending"&&validActionIntent(i,allowSend,allowReaction,allowPin,allowLongText,allowMutation,allowReply))return i;
    }
    return {};
}
QJsonObject PeerHub::acceptAccountRead(const QJsonObject &i,const QString &requester,const QByteArray &pin,const QByteArray &scope,bool allowSend,bool allowReaction,bool allowPin,bool allowLongText,bool allowMutation,bool allowReply) {
    if(i.isEmpty())return {};
    if(!accountLinkAllowed(requester,pin,scope)||!validActionIntent(i,allowSend,allowReaction,allowPin,allowLongText,allowMutation,allowReply)||!accountIdentityIndex_||!options_.saveHistory)return {};
    const auto op=i.value("operation").toString();
    const auto dir=actionDirectory(accountMembership_.account(),"receipts");if(dir.isEmpty())return {};
    const auto path=QDir(dir).filePath(QString::fromLatin1(QCryptographicHash::hash(requester.toUtf8()+pin+scope+op.toUtf8(),QCryptographicHash::Sha256).toHex())+".json");
    const bool reply=i.value("action")=="send-reply",send=i.value("action")=="send-text"||reply,reaction=i.value("action")=="reaction",pinAction=i.value("action")=="pin",edit=i.value("action")=="edit-text",erase=i.value("action")=="delete-text",mutation=edit||erase;
    QString sourceOperation;
    const auto receipt=[&](const QString &status){
        QJsonObject r{{"operation",op},{"status",status}};
        if(send&&status=="origin-queued")r["sourceMessage"]=sourceOperation;
        return r;
    };
    if(QFileInfo::exists(path)){
        const auto prior=actionReadFile(path);
        if(prior.value("intent").toObject()!=i)return receipt("conflict");
        sourceOperation=prior.value("sourceOperation").toString();
        if(!isId(sourceOperation))return receipt("retry");
        const auto priorReceipt=prior.value("receipt").toObject();
        if(!priorReceipt.isEmpty())return priorReceipt;
    }else {
        // Never allow a requester-selected UUID to collide with an unrelated
        // existing Nearby read/reaction/edit ID at the source.
        sourceOperation=newId();
        if(!actionWriteFile(path,{{"intent",i},{"sourceOperation",sourceOperation},{"receipt",QJsonObject{}}}))return receipt("retry");
    }
    // Reserve the UUID with its immutable intent before touching history. A crash
    // after history save but before receipt save can only replay the same action.
    const auto peerId=i.value("peer").toString(),mid=i.value("message").toString();
    const bool originalOutgoing=(send||reaction||pinAction||mutation)&&i.value("outgoing").toBool();
    const auto ref=accountIdentityIndex_->entry(NearlineAccountIdentity::recordKey(id_,peerId,mid,originalOutgoing));
    auto status=QStringLiteral("conflict");
    const auto targetPin=decodeFingerprint(i.value("peerPin"));
    const auto peer=peers_.constFind(peerId);
    if(!ref.isEmpty()&&ref.value("account")==accountMembership_.account()&&ref.value("origin")==id_
        &&ref.value("originPin")==QString::fromLatin1(accountMembership_.self().pin.toHex())&&ref.value("peerPin")==i.value("peerPin")
        &&nearbyPinnedCertificate(peerId)==targetPin&&peer!=peers_.cend()&&!peer->securityConflict&&!peer->linkedChat
        &&(!(send||reaction||pinAction||mutation)||!accountMembership_.ownGroup({peerId,targetPin}))){
        bool existingSend=false;
        if(send){
            const auto receiptKey=QFileInfo(path).completeBaseName();
            const auto text=i.value("text").toString();
            for(const auto &value:peer->messages){
                const auto recorded=value.toMap();
                if(recorded.value("messageId")!=sourceOperation||!recorded.value("outgoing").toBool())continue;
                existingSend=true;
                status=recorded.value("_linkedSendReceipt")==receiptKey&&recorded.value("_linkedSendPeerPin")==i.value("peerPin").toString()
                    &&recorded.value("_linkedSendAccount")==accountMembership_.account()&&recorded.value("_linkedSendRequester")==requester
                    &&recorded.value("_linkedSendRequesterPin")==QString::fromLatin1(pin.toHex())&&recorded.value("_linkedSendScope")==actionScope(scope)
                    &&recorded.value("kind")=="text"&&recorded.value("text")==text&&
                    (reply?(recorded.value("replyTo")==mid&&recorded.value("_linkedSendReplyTargetKey")==NearlineAccountIdentity::recordKey(id_,peerId,mid,originalOutgoing)):recorded.value("replyTo").toString().isEmpty())&&recorded.value("_nearbyQueued").toBool()
                    &&recorded.value("delivery")=="queued"&&!MessageViewFlags::hidden(recorded)?"origin-queued":"conflict";
                break;
            }
        }
        // A durable pending source row is proof that its original anchor was
        // validated before the crash. It may have aged out of settled history.
        for(qsizetype n=0;!existingSend&&n<peer->messages.size();++n){auto row=peer->messages.at(n).toMap();
            if(row.value("messageId")!=mid||row.value("outgoing").toBool()!=originalOutgoing||row.contains("_linkedHistoryOrigin")||row.value("kind")!="text")continue;
            if(mutation){
                const int expected=i.value("revision").toInt(),current=row.value("_mutationRevision").toInt();
                const auto text=i.value("text").toString(),receiptKey=QFileInfo(path).completeBaseName();
                if(row.value("_linkedMutationReceipt")==receiptKey&&row.value("_nearbyMutationOp")==sourceOperation&&
                    current==expected+1&&row.value("messageDeleted").toBool()==erase&&(erase||row.value("text")==text)){
                    status="origin-queued";break;
                }
                if(MessageViewFlags::hidden(row)||current!=expected||row.value("_nearbyQueued").toBool()||
                    (row.value("delivery")!="sent"&&row.value("delivery")!="read"))break;
                if(row.contains("_nearbyMutationOp")){status="retry";break;}
                if(peer->verifiedMutationPin!=targetPin){status="retry";break;}
                if(!erase&&text.toUtf8().size()>peer->verifiedMutationTextBytes){status="retry";break;}
                if(!erase&&row.value("text")==text){status="origin-queued";break;}
                if(erase&&!redactAccountHistory(peerId,peerId+mid+"1")){status="retry";break;}
                row["_mutationRevision"]=current+1;row["_nearbyMutationOp"]=sourceOperation;
                row["_linkedMutationReceipt"]=receiptKey;row["_linkedMutationPeerPin"]=QString::fromLatin1(targetPin.toHex());
                row["_linkedMutationAccount"]=accountMembership_.account();row["_linkedMutationRequester"]=requester;
                row["_linkedMutationRequesterPin"]=QString::fromLatin1(pin.toHex());row["_linkedMutationScope"]=actionScope(scope);
                if(erase)MessageViewFlags::tombstone(row);else{row["text"]=text;row["messageEdited"]=true;}
                status=setInteractionRow(peerId,n,row,true)?"origin-queued":"retry";
                break;
            }
            if(MessageViewFlags::hidden(row)||row.value("messageDeleted").toBool())break;
            if(send){
                if(reply&&!uniqueOriginalReplyAnchor(peerId,mid,originalOutgoing,true))break;
                const auto receiptKey=QFileInfo(path).completeBaseName();
                QVariantMap payload{{"kind","text"},{"text",i.value("text").toString()},{"_nearbyQueued",true},{"canCancel",true},
                    {"_linkedSendReceipt",receiptKey},{"_linkedSendPeerPin",i.value("peerPin").toString()},
                    {"_linkedSendAccount",accountMembership_.account()},{"_linkedSendRequester",requester},
                    {"_linkedSendRequesterPin",QString::fromLatin1(pin.toHex())},{"_linkedSendScope",actionScope(scope)}};
                if(reply){payload["replyTo"]=mid;payload["_linkedSendReplyTargetKey"]=NearlineAccountIdentity::recordKey(id_,peerId,mid,originalOutgoing);}
                status=recordMessage(peerId,sourceOperation,payload,true,"queued")?"origin-queued":"retry";
                break;
            }
            if(pinAction){
                if(row.value("_nearbyQueued").toBool()||row.contains("_nearbyMutationOp")||(row.value("outgoing").toBool()&&row.value("delivery")!="sent"&&row.value("delivery")!="read"))break;
                const bool desired=i.value("pinned").toBool(),prior=row.value("_accountPinned",row.value("pinnedLocal",false)).toBool();
                const int expected=i.value("revision").toInt(),current=row.value("_accountPinRevision").toInt();
                const auto receiptKey=QFileInfo(path).completeBaseName();
                if(row.value("_linkedPinReceipt")==receiptKey&&row.value("_linkedPinOperation")==sourceOperation&&current==expected+1&&prior==desired){status="origin-applied";break;}
                if(current!=expected)break;
                if(prior==desired){status="origin-applied";break;}
                // Source-only account pin. No Nearby interaction/outbox or
                // third-party mutation is generated for this local preference.
                row["_accountPinned"]=desired;row["_accountPinRevision"]=current+1;row["pinnedLocal"]=desired;
                row["_linkedPinReceipt"]=receiptKey;row["_linkedPinOperation"]=sourceOperation;
                status=setInteractionRow(peerId,n,row,true)?"origin-applied":"retry";
                break;
            }
            if(reaction){
                const auto emoji=i.value("emoji").toString();const int expected=i.value("revision").toInt(),current=row.value("_myReactionRevision").toInt();
                const auto receiptKey=QFileInfo(path).completeBaseName();
                if(row.value("_linkedReactionReceipt")==receiptKey&&row.value("_nearbyReactionOp")==sourceOperation
                    &&current==expected+1&&row.value("myReaction").toString()==emoji){status="origin-queued";break;}
                if(current!=expected)break; // another device or local action won
                if(row.value("myReaction").toString()==emoji){status="origin-queued";break;}
                if(emoji.isEmpty())row.remove("myReaction");else row["myReaction"]=emoji;
                row["_myReactionRevision"]=current+1;row["_nearbyReactionOp"]=sourceOperation;
                row["_linkedReactionReceipt"]=receiptKey;row["_linkedReactionPeerPin"]=QString::fromLatin1(targetPin.toHex());
                row["_linkedReactionAccount"]=accountMembership_.account();row["_linkedReactionRequester"]=requester;
                row["_linkedReactionRequesterPin"]=QString::fromLatin1(pin.toHex());row["_linkedReactionScope"]=actionScope(scope);
                status=setInteractionRow(peerId,n,row,true)?"origin-queued":"retry";
                break;
            }
            // Accept means durably queued by the original owner, not that the third party acknowledged.
            // Original TLS pin is retained until actual wire ACK; no alias is used.
            row.remove("homeUnread");
            if(!row.value("_nearbyReadConfirmed").toBool()&&!row.contains("_nearbyReadOp"))row["_nearbyReadOp"]=sourceOperation;
            if(row.contains("_nearbyReadOp"))row["_linkedReadPeerPin"]=QString::fromLatin1(targetPin.toHex());
            status=setInteractionRow(peerId,n,row,true)?"origin-queued":"retry";
            if(status=="origin-queued"){emit peersChanged();flushQueuedText();}
            break;
        }
    }
    if(status=="retry")return receipt(status);
    const auto result=receipt(status);
    if(!actionWriteFile(path,{{"intent",i},{"sourceOperation",sourceOperation},{"receipt",result}}))return receipt("retry");
    if((send||reaction||mutation)&&status=="origin-queued")flushQueuedText();
    return result;
}
bool PeerHub::confirmAccountRead(const QJsonObject &i,const QJsonObject &r,const QString &origin,const QByteArray &pin,const QByteArray &scope,bool allowSend,bool allowReaction,bool allowPin,bool allowLongText,bool allowMutation,bool allowReply) {
    if(i.isEmpty())return r.isEmpty();
    if(!accountLinkAllowed(origin,pin,scope)||!validActionIntent(i,allowSend,allowReaction,allowPin,allowLongText,allowMutation,allowReply)||r.value("operation")!=i.value("operation"))return false;
    const auto status=r.value("status").toString();
    const bool hasSource=(i.value("action")=="send-text"||i.value("action")=="send-reply")&&status=="origin-queued";
    if(r.size()!=(hasSource?3:2)||(hasSource&&!isId(r.value("sourceMessage").toString())))return false;
    if(status!="conflict"&&status!="retry"&&(i.value("action")=="pin"?status!="origin-applied":status!="origin-queued"))return false;
    const auto dir=actionDirectory(accountMembership_.account(),"outbox");if(dir.isEmpty())return false;
    const auto path=QDir(dir).filePath(i.value("operation").toString()+".json");
    auto row=actionReadFile(path);
    if(row.value("intent").toObject()!=i||row.value("origin")!=origin||row.value("pin")!=QString::fromLatin1(pin.toHex())||row.value("scope")!=actionScope(scope))return false;
    if(status=="retry")return true;
    row["status"]=status;if(hasSource)row["sourceMessage"]=r.value("sourceMessage");
    if(!actionWriteFile(path,row))return false;
    bool observed=true;
    if(hasSource&&i.value("action")=="send-reply"){
        const auto peerId=i.value("peer").toString(),source=r.value("sourceMessage").toString();
        if(replyReceiptAccount_==accountMembership_.account())replyReceiptPaths_[origin+peerId+source]=path;
        const auto peer=peers_.constFind(peerId);
        if(peer!=peers_.cend())for(const auto &value:peer->messages){const auto replica=value.toMap();
            if(replica.value("messageId")==source&&replica.value("_linkedHistoryOrigin")==origin){
                observed=rememberSettledReplyObservation(origin,peerId,replica);break;
            }
        }
    }
    if(experimentalUnifiedUi_)emit experimentalUnifiedChanged();
    return observed;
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
    scheduleLinkedHistoryCapture();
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
        const auto prior=entry;entry = row;
        const bool persisted=history_.save(peerId, name, peer->messages);
        if(options_.savePreferences&&options_.saveHistory&&!persisted){entry=prior;return;}
        if(persisted)sourceHistoryPersisted(peerId,row);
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
    int activePhones=0;
    for (const auto &entry : devices) {
        const auto row = entry.toMap();
        const auto id = row.value("device_id").toString();
        const auto pin = row.value("fingerprint").toByteArray();
        if (!isId(id) || id == id_ || pin.size() != 32) continue;
        linkedChats.insert(id);
        // A locally saved pairing identifies a durable conversation, not a
        // live transport route. Restore its local history even when discovery
        // has not yet seen the device (including after a restart).
        if (!peers_.contains(id)) {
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
        if(row.value("device_type")=="phone"&&!row.value("device_disabled").toBool())++activePhones;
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
    memberRosterComplete_=pairingDeviceType()=="desktop"&&activePhones==members.size();
    const bool membershipChanged=linkedProfileMembers_!=members;
    linkedProfileMembers_ = std::move(members);
    if(addedHistory||membershipChanged)scheduleLinkedHistoryCapture();
    if (addedHistory) emit peersChanged();
}

void PeerHub::appendLinkedProfileMetadata(QJsonObject &metadata,bool peerSupportsEvidence) const {
    if(accountMemberEvidenceEnabled_){
        metadata["accountGroupingEvidence"]=true;
        if(memberRosterComplete_&&pairingDeviceType()=="desktop"){metadata["memberRosterComplete"]=true;metadata["linkedProfileMembers"]=QJsonObject{};}
        if(peerSupportsEvidence){const auto credential=ownMemberCredential();
            if(!credential.isEmpty())metadata["linkedAccountMembership"]=credential;}
    }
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

QString PeerHub::verifiedLinkedProfileOwner(const QString &id,const Peer &peer) const {
    if(peer.verifiedPairingType!="mobile"||!routeReady(peer))return {};
    const auto pin=nearbyPinnedCertificate(id);
    const auto owner=peers_.constFind(peer.profileOwnerId);
    if(!peer.profileOwnerPin.isEmpty()&&peer.profileClaimAt>=0&&clock_.elapsed()-peer.profileClaimAt<options_.expiryMs
        &&owner!=peers_.cend()&&owner->verifiedPairingType=="desktop"&&routeReady(*owner)
        &&owner->profileClaimAt>=0&&clock_.elapsed()-owner->profileClaimAt<options_.expiryMs
        &&nearbyPinnedCertificate(owner.key())==peer.profileOwnerPin&&!pin.isEmpty()&&owner->linkedProfileMembers.value(id)==pin)
        return owner.key();
    // Independently pinned owner and freshly authenticated member. The
    // short-lived owner signature is grouping evidence, not route authority.
    if(!accountMemberEvidenceEnabled_||peer.memberOwnerId.isEmpty()||pin.size()!=32
        ||peer.memberEvidenceExpires<=QDateTime::currentMSecsSinceEpoch()
        ||nearbyPinnedCertificate(peer.memberOwnerId)!=peer.memberOwnerPin
        ||QSettings().value("linkedMemberRevokedScopes/"+peer.memberScopeCommitment,false).toBool())return {};
    const auto knownOwner=peers_.constFind(peer.memberOwnerId);
    if(knownOwner!=peers_.cend()&&routeReady(*knownOwner)&&knownOwner->profileClaimAt>=0
        &&clock_.elapsed()-knownOwner->profileClaimAt<options_.expiryMs
        &&knownOwner->memberRosterAuthoritative&&knownOwner->linkedProfileMembers.value(id)!=pin)return {};
    return peer.memberOwnerId;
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
    if (it == peers_.end()) return false;
    if (!redactAccountHistory(peerId)) return false;
    if (options_.savePreferences) {
        QSettings settings;
        settings.setValue("linkedHistoryClearBefore/" + peerId, QDateTime::currentMSecsSinceEpoch());
        settings.sync();
        if (settings.status() != QSettings::NoError) return false;
    }
    if (options_.savePreferences && options_.saveHistory && !history_.clear(peerId)) return false;
    for (const auto &row : std::as_const(it->messages)) removeAttachmentBytes(row);
    it->messages.clear();
    scheduleLinkedHistoryCapture();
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
    if (!redactAccountHistory(peerId)) return false;
    if (options_.savePreferences) {
        QSettings settings;
        settings.setValue("linkedHistoryClearBefore/" + peerId, QDateTime::currentMSecsSinceEpoch());
        settings.sync();
        if (settings.status() != QSettings::NoError) return false;
    }
    const auto discarded = ChatHistory::includeDiscarded(it->discardedIncoming, it->messages);
    if (options_.savePreferences && options_.saveHistory && !history_.clearContents(peerId, it->name, discarded))
        return false;
    it->discardedIncoming = discarded;
    it->retainedChat = true;
    for (const auto &row : std::as_const(it->messages)) removeAttachmentBytes(row);
    it->messages.clear();
    scheduleLinkedHistoryCapture();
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
    if(ok)scheduleLinkedHistoryCapture();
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
    if (options_.loopbackSimulatedPhone && (!options_.savePreferences||options_.loopbackMemberEvidenceFixture) && !options_.loopbackTargets.isEmpty())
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
    if (linkedTextHistoryEnabled_ && announcement.contains("tp")) { fitPort("tc", linkedAttachmentCatalogEnabled_?10:9); if(announcement.contains("tc"))fitPort("tl",linkedAttachmentCatalogEnabled_?12:11); if(announcement.contains("tl"))fitPort("tm",linkedAttachmentCatalogEnabled_?14:13); if(announcement.contains("tm"))fitPort("tq",linkedAttachmentCatalogEnabled_?16:15); if(accountMemberEvidenceEnabled_&&announcement.contains("tq"))fitPort("tk",linkedAttachmentCatalogEnabled_?18:17); }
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
        // Bound only ephemeral discovery entries, not durable conversations.
        const auto transient=std::count_if(peers_.cbegin(),peers_.cend(),[](const Peer &p){return p.messages.isEmpty()&&!p.retainedChat&&!p.linkedChat;});
        if (transient >= kMaxPeers) {
            auto oldest = peers_.end();
            for (auto it = peers_.begin(); it != peers_.end(); ++it) {
                const bool outbox = std::any_of(it->messages.cbegin(), it->messages.cend(), [](const QVariant &entry) {
                    return entry.toMap().value("_nearbyQueued").toBool();
                });
                if (!it->online && !it->linkedChat && !it->retainedChat && it->messages.isEmpty() && !outbox && it.key() != selected_
                    && (oldest == peers_.end() || it->seen < oldest->seen)) oldest = it;
            }
            if (oldest == peers_.end()) return false;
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
    const int linkedTextSync = nearbyTaskPort ? (readPort("tk")==18&&readPort("tq")==16&&readPort("tm")==14&&readPort("tl")==12&&readPort("tc")==10?18:readPort("tk")==17&&readPort("tq")==15&&readPort("tm")==13&&readPort("tl")==11&&readPort("tc")==9?17:readPort("tq")==16&&readPort("tm")==14&&readPort("tl")==12&&readPort("tc")==10?16:readPort("tq")==15&&readPort("tm")==13&&readPort("tl")==11&&readPort("tc")==9?15:readPort("tm")==14&&readPort("tl")==12&&readPort("tc")==10?14:readPort("tm")==13&&readPort("tl")==11&&readPort("tc")==9?13:readPort("tl")==12&&readPort("tc")==10?12:readPort("tl")==11&&readPort("tc")==9?11:readPort("tc")==10?10:readPort("tc")==9?9:readPort("tc")==8?8:readPort("tc")==7?7:readPort("tc")==6?6:readPort("tc")==5?5:readPort("tc")==4?4:readPort("tc")==3?3:0) : 0;
    const auto announcedPhoto = validAvatarDigest(json.value("avatarVersion"));
    const bool interactions = json.value("interactions").toInt() == kInteractionProtocolVersion;
    const bool mutation = json.value("messageMutation").toBool() && interactions;
    const auto type = validDeviceType(json.value("deviceType"));
    const bool changed = found->securityConflict || found->deviceType != type || (preferSender && found->address != sender)
        || found->avatarHash != announcedPhoto || becameOnline || found->name != name
        || found->transferPort != transferPort || found->deviceSessionReady != deviceSessionReady || found->deviceSessionSupported != deviceSessionSupported
        || found->interactions != interactions || found->offlinePairPort != offlinePairPort || found->nearbyTaskPort != nearbyTaskPort
        || found->nearbyTaskReminders != nearbyTaskReminders || found->nearbyTaskStatus != nearbyTaskStatus || found->linkedTextSync != linkedTextSync || found->messageMutation != mutation || endpointChanged;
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
    found->linkedTextSync = linkedTextSync;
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
    request["linkedTextSync"] = linkedTextHistoryEnabled_ ? (linkedAttachmentCatalogEnabled_?10:9) : 0;
    request["linkedLongTextSync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?12:11):0;
    request["linkedMutationSync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?14:13):0;
    request["linkedReplySync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?16:15):0;
    if(accountMemberEvidenceEnabled_&&linkedTextHistoryEnabled_)request["linkedMemberSync"]=linkedAttachmentCatalogEnabled_?18:17;
    request["verifiedMutation"]=true;
    request["appVersion"] = QCoreApplication::applicationVersion();
    request["maxChatTextBytes"] = advertisedTextLimit();
    request["to"] = peerId;
    request["messageId"] = challenge;
    request["targetToken"] = token;
    const auto existing=peers_.constFind(peerId);
    appendLinkedProfileMetadata(request,existing!=peers_.cend()&&existing->memberEvidenceSupported);
    if(accountMemberEvidenceEnabled_&&existing!=peers_.cend()&&existing->memberEvidenceSupported&&!existing->memberOwnerId.isEmpty()
        &&existing->memberEvidenceExpires>QDateTime::currentMSecsSinceEpoch()
        &&!QSettings().value("linkedMemberRevokedScopes/"+existing->memberScopeCommitment,false).toBool())
        {request["acceptedAccountPrincipal"]=NearlineAccountIdentity::principal({existing->memberOwnerId,existing->memberOwnerPin});
         request["acceptedMembershipScope"]=existing->memberScopeCommitment;
         request["acceptedMembershipExpires"]=QString::number(existing->memberEvidenceExpires);}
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
            scheduleLinkedHistoryCapture();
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
                if (row.value("data").toString().isEmpty() || !QFileInfo(row.value("archivePath").toString()).isFile() || (oldestSequence && seq >= oldestSequence)) continue;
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
    attachmentHistoryBytes_ += row.value("data").toString().size();
    const auto name = it->name;
    const bool firstMessage = it->messages.isEmpty();
    it->messages = std::move(next);
    if (firstMessage) savePeerMetadata(peerId, *it, true);
    if(saved)sourceHistoryPersisted(peerId,row);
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
            if(entry.toMap()==row)return;
            const auto prior=entry;entry = row;
            const bool saved = history_.save(peerId, it->name, it->messages);
            if(options_.savePreferences&&options_.saveHistory&&!saved){entry=prior;return;}
            if(saved)sourceHistoryPersisted(peerId,row);
            if (delivery == QStringLiteral("failed")) emit deliveryFailed(it->name);
            if (selected_ == peerId) emit messagesChanged();
            break;
        }
    }
}

bool PeerHub::setInteractionRow(const QString &peerId, qsizetype position, const QVariantMap &row, bool notify) {
    auto peer = peers_.find(peerId);
    if (peer == peers_.end() || position < 0 || position >= peer->messages.size()) return false;
    if(peer->messages.at(position).toMap()==row)return true;
    auto next = peer->messages;
    next[position] = row;
    if (options_.savePreferences && options_.saveHistory && !history_.save(peerId, peer->name, next)) return false;
    auto clean = row;
    clean.remove("_newArchive");
    next[position] = clean;
    peer->messages = std::move(next);
    sourceHistoryPersisted(peerId,clean);
    if (notify && selected_ == peerId) emit messagesChanged();
    return true;
}

bool PeerHub::setMessagePinnedHere(const QString &id, bool pinned) {
    const auto peer = peers_.constFind(selected_);
    if (!isId(id) || peer == peers_.cend()) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        auto row = peer->messages.at(i).toMap();
        if (row.value("messageId") != id || MessageViewFlags::hidden(row)) continue;
        if(pinned&&row.value("messageDeleted").toBool())return false;
        const auto ref=accountIdentityIndex_?accountIdentityIndex_->entry(NearlineAccountIdentity::recordKey(id_,selected_,id,row.value("outgoing").toBool())):QJsonObject{};
        if(linkedTextHistoryEnabled_&&!row.contains("_linkedHistoryOrigin")&&ref.value("account")==accountMembership_.account()&&ref.value("origin")==id_
            &&row.value("kind")=="text"&&!row.value("messageDeleted").toBool()&&!row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")
            &&(!row.value("outgoing").toBool()||row.value("delivery")=="sent"||row.value("delivery")=="read")){
            const auto prior=row.value("_accountPinned",row.value("pinnedLocal",false)).toBool();
            const auto revision=row.value("_accountPinRevision").toInt();
            if(prior!=pinned){
                if(revision<0||revision>=kMaxReactionRevision)return false;
                row["_accountPinRevision"]=revision+1;row.remove("_linkedPinReceipt");row.remove("_linkedPinOperation");
            }else if(!row.contains("_accountPinRevision"))row["_accountPinRevision"]=revision;
            row["_accountPinned"]=pinned;
        }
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
        const auto key = selected_ + id + (row.value("outgoing").toBool() ? "1" : "0");
        if (!redactAccountHistory(selected_,key)) return false;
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
    return mutateOutgoingForPeer(selected_,id,text,deleted);
}
bool PeerHub::mutateOutgoingForPeer(const QString &peerId,const QString &id,const QString &text,bool deleted) {
    const auto peer = peers_.constFind(peerId);
    if (!active_ || peer == peers_.cend() || !peer->messageMutation || !isId(id)
        || (!deleted && (!validText(text) || text.toUtf8().size() > peer->maxChatTextBytes))) return false;
    for (qsizetype i = 0; i < peer->messages.size(); ++i) {
        const auto before = peer->messages.at(i);
        auto row = before.toMap();
        if (row.value("messageId") != id || !row.value("outgoing").toBool()
            || MessageViewFlags::hidden(row)) continue;
        const auto delivery = row.value("delivery").toString();
        if (row.contains("_linkedHistoryOrigin") || (delivery != QStringLiteral("sent") && delivery != QStringLiteral("read"))) return false;
        if (!deleted && row.value("kind") != QStringLiteral("text")) return false;
        if (!deleted && row.value("text") == text) return true;
        const int revision = row.value("_mutationRevision").toInt() + 1;
        if (revision < 1 || revision > kMaxReactionRevision) return false;
        row["_mutationRevision"] = revision;
        row["_nearbyMutationOp"] = newId();
        for(const auto &key:QStringList{"Receipt","PeerPin","Account","Requester","RequesterPin","Scope"})row.remove("_linkedMutation"+key);
        if (deleted && !redactAccountHistory(peerId,peerId+id+"1")) return false;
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
        if (deleted && !redactAccountHistory(peerId,peerId+id+"0")) return false;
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
    bool modified = false, originalModified = false;
    for (auto &entry : next) {
        auto row = entry.toMap();
        const auto id = row.value("messageId").toString();
        if (!row.value("homeUnread").toBool() || row.value("outgoing").toBool()
            || (!all && !selected.contains(id))) continue;
        row.remove("homeUnread");
        if (!row.contains("_linkedHistoryOrigin") && peer->interactions && isId(id) && !row.value("_nearbyReadConfirmed").toBool()
            && !row.contains("_nearbyReadOp")) row["_nearbyReadOp"] = newId();
        entry = row;
        modified = true;
        originalModified|=!row.contains("_linkedHistoryOrigin");
    }
    if (!modified) return true;
    if (options_.savePreferences && options_.saveHistory && !history_.save(peerId, peer->name, next)) return false;
    peer->messages = std::move(next);
    if(originalModified)scheduleLinkedHistoryCapture();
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
        if (row.contains("_linkedHistoryOrigin") || row.value("_nearbyReadConfirmed").toBool() || row.contains("_nearbyReadOp")) return;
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
        if (row.contains("_linkedHistoryOrigin")) return false;
        if (row.value("myReaction").toString() == emoji) return true;
        const int revision = row.value("_myReactionRevision").toInt() + 1;
        if (revision < 1 || revision > kMaxReactionRevision) return false;
        if (emoji.isEmpty()) row.remove("myReaction");
        else row["myReaction"] = emoji;
        row["_myReactionRevision"] = revision;
        row["_nearbyReactionOp"] = newId();
        for(const auto &key:QStringList{"Receipt","PeerPin","Account","Requester","RequesterPin","Scope"})row.remove("_linkedReaction"+key);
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
        if(row.contains("_linkedHistoryOrigin"))return true; // authoritative source alone accepts external operations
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
            row.remove("_linkedReadPeerPin");
            row["_nearbyReadConfirmed"] = true;
        } else if (row.value("_nearbyReactionOp") == operationId) {
            row.remove("_nearbyReactionOp");
            for(const auto &key:QStringList{"Receipt","PeerPin","Account","Requester","RequesterPin","Scope"})row.remove("_linkedReaction"+key);
        } else if (row.value("_nearbyMutationOp") == operationId) {
            row.remove("_nearbyMutationOp");
            for(const auto &key:QStringList{"Receipt","PeerPin","Account","Requester","RequesterPin","Scope"})row.remove("_linkedMutation"+key);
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
        {"photo", QString::fromLatin1(peer.cachedAvatar.toBase64())},{"verifiedMutationPin",QString::fromLatin1(peer.verifiedMutationPin.toHex())},{"verifiedMutationTextBytes",peer.verifiedMutationTextBytes}});
    peer.metadataSavedAt = clock_.elapsed();
}

bool PeerHub::observeAuthenticatedMetadata(const QString &id, Peer &peer, const QJsonObject &metadata) {
    const bool firstSeen = !peer.lastSeenWallMs;
    bool historyEvidenceChanged=false;
    peer.lastSeenWallMs = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;
    if (!metadata.isEmpty()) {
        const auto version = DeviceVersion::validated(metadata.value("appVersion"));
        if (peer.appVersion != version) { peer.appVersion = version; changed = true; }
        const int maxText = qBound(kLegacyTextBytes, metadata.value("maxChatTextBytes").toInt(kLegacyTextBytes), kMaxTextBytes);
        if (peer.maxChatTextBytes != maxText) { peer.maxChatTextBytes = maxText; changed = true; }
        const auto verified=metadata.value("verifiedMutation")==QJsonValue(true)?nearbyPinnedCertificate(id):QByteArray{};
        if(peer.verifiedMutationPin!=verified||peer.verifiedMutationTextBytes!=maxText){
            peer.verifiedMutationPin=verified;peer.verifiedMutationTextBytes=maxText;changed=true;
        }
    }
    if (metadata.contains("nearbyPairing") || metadata.contains("appVersion")) {
        const auto verifiedName = normalizedDisplayName(metadata.value("name").toString());
        const auto verifiedType = metadata.value("deviceType").toString();
        const auto capable = metadata.value("nearbyPairing").toBool() && !verifiedName.isEmpty()
            && (verifiedType == "desktop" || verifiedType == "mobile");
        if (peer.verifiedPairingName != verifiedName || peer.verifiedPairingType != verifiedType
            || peer.verifiedPairingSupport != capable) {
            historyEvidenceChanged|=peer.verifiedPairingType!=verifiedType||peer.verifiedPairingName!=verifiedName;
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
                || (expired && (!ownerId.isEmpty() || !members.isEmpty()))) {changed = true;historyEvidenceChanged=true;}
        peer.profileOwnerId = std::move(ownerId);
        peer.profileOwnerPin = std::move(ownerPin);
        peer.linkedProfileMembers = std::move(members);
        peer.profileClaimAt = clock_.elapsed();
    }
    if(!metadata.isEmpty()){
        const bool supports=metadata.value("accountGroupingEvidence")==QJsonValue(true);
        const auto accepted=metadata.value("acceptedAccountPrincipal").toString();
        QString ownerId,scope,acceptedAccount,acceptedScope;
        QByteArray ownerPin;qint64 expiry=0,acceptedExpires=0;
        bool authoritativeRoster=supports&&peer.verifiedPairingType=="desktop"
            &&metadata.value("memberRosterComplete")==QJsonValue(true)&&metadata.value("linkedProfileMembers").isObject();
        if(authoritativeRoster){const auto roster=metadata.value("linkedProfileMembers").toObject();
            if(roster.size()>kMaxProfileMembers||roster.size()!=peer.linkedProfileMembers.size())authoritativeRoster=false;}

        if(accountMemberEvidenceEnabled_&&supports){
            const auto own=ownMemberCredential().value("claims").toObject();
            if(!own.isEmpty()&&accepted==accountMembership_.account()&&metadata.value("acceptedMembershipScope")==own.value("scope")
                &&metadata.value("acceptedMembershipExpires")==own.value("expires")){
                acceptedAccount=accepted;acceptedScope=own.value("scope").toString();acceptedExpires=own.value("expires").toString().toLongLong();}

            const auto credential=metadata.value("linkedAccountMembership").toObject();
            const auto claimedOwner=credential.value("claims").toObject().value("ownerId").toString();
            const auto knownPin=nearbyPinnedCertificate(claimedOwner);
            const auto checked=NearlineMembershipEvidence::verify(credential,{claimedOwner,knownPin},{id,nearbyPinnedCertificate(id)},QDateTime::currentMSecsSinceEpoch());
            if(checked.valid()&&peer.verifiedPairingType=="mobile"&&!QSettings().value("linkedMemberRevokedScopes/"+checked.scopeCommitment,false).toBool()){
                const auto issuer=peers_.constFind(claimedOwner);
                const bool liveDenial=issuer!=peers_.cend()&&routeReady(*issuer)&&issuer->memberRosterAuthoritative
                    &&issuer->profileClaimAt>=0&&clock_.elapsed()-issuer->profileClaimAt<options_.expiryMs
                    &&issuer->linkedProfileMembers.value(id)!=checked.member.pin;
                if(liveDenial){QSettings settings;settings.setValue("linkedMemberRevokedScopes/"+checked.scopeCommitment,true);settings.sync();}
                else{ownerId=checked.owner.id;ownerPin=checked.owner.pin;scope=checked.scopeCommitment;expiry=checked.expires;}
            }
        }
        if(peer.memberEvidenceSupported!=supports||peer.memberOwnerId!=ownerId||peer.memberOwnerPin!=ownerPin
            ||peer.memberScopeCommitment!=scope||peer.memberEvidenceExpires!=expiry||peer.acceptedAccountPrincipal!=acceptedAccount
            ||peer.acceptedMembershipScope!=acceptedScope||peer.acceptedMembershipExpires!=acceptedExpires||peer.memberRosterAuthoritative!=authoritativeRoster){
            peer.memberEvidenceSupported=supports;peer.memberOwnerId=ownerId;peer.memberOwnerPin=ownerPin;
            peer.memberScopeCommitment=scope;peer.memberEvidenceExpires=expiry;peer.acceptedAccountPrincipal=acceptedAccount;
            peer.acceptedMembershipScope=acceptedScope;peer.acceptedMembershipExpires=acceptedExpires;peer.memberRosterAuthoritative=authoritativeRoster;
            changed=true;historyEvidenceChanged=true;
        }
        // An authenticated owner roster revokes previously accepted member
        // scopes it explicitly omits. A changed scope after re-pair is distinct.
        if(accountMemberEvidenceEnabled_&&authoritativeRoster){
            for(auto it=peers_.begin();it!=peers_.end();++it){
                if(it->memberOwnerId==id&&it->memberOwnerPin==nearbyPinnedCertificate(id)
                    &&peer.linkedProfileMembers.value(it.key())!=nearbyPinnedCertificate(it.key())){
                    QSettings settings;settings.setValue("linkedMemberRevokedScopes/"+it->memberScopeCommitment,true);settings.sync();
                    it->memberOwnerId.clear();it->memberOwnerPin.clear();it->memberEvidenceExpires=0;
                    historyEvidenceChanged=true;changed=true;
                }
            }
        }
    }
    if (metadata.contains("taskSyncPort")) {
        const int legacy=metadata.value("linkedTextSync").toInt(),longCap=metadata.value("linkedLongTextSync").toInt(),mutationCap=metadata.value("linkedMutationSync").toInt(),replyCap=metadata.value("linkedReplySync").toInt();
        const int memberCap=metadata.value("linkedMemberSync").toInt();
        const int sync = (memberCap==18&&replyCap==16&&mutationCap==14&&longCap==12&&legacy==10?18:memberCap==17&&replyCap==15&&mutationCap==13&&longCap==11&&legacy==9?17:replyCap==16&&mutationCap==14&&longCap==12&&legacy==10?16:replyCap==15&&mutationCap==13&&longCap==11&&legacy==9?15:mutationCap==14&&longCap==12&&legacy==10?14:mutationCap==13&&longCap==11&&legacy==9?13:
            longCap==12&&legacy==10?12:longCap==11&&legacy==9?11:metadata.value("linkedTextSync").toInt()==10?10:metadata.value("linkedTextSync").toInt()==9?9:metadata.value("linkedTextSync").toInt()==8?8:metadata.value("linkedTextSync").toInt()==7?7:metadata.value("linkedTextSync").toInt()==6?6:metadata.value("linkedTextSync").toInt()==5?5:metadata.value("linkedTextSync").toInt()==4?4:metadata.value("linkedTextSync").toInt()==3?3:0);
        if (peer.authenticatedLinkedTextSync != sync) { peer.authenticatedLinkedTextSync = sync; changed = true; }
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
    if(historyEvidenceChanged)scheduleLinkedHistoryCapture();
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
                        {"appVersion", QCoreApplication::applicationVersion()}, {"taskSyncPort", nearbyTaskPort_}, {"linkedTextSync", linkedTextHistoryEnabled_ ? (linkedAttachmentCatalogEnabled_?10:9) : 0},
                        {"maxChatTextBytes", advertisedTextLimit()},
                        {"nearbyPairing", true}, {"name", displayName_}, {"deviceType", pairingDeviceType()},
                        {"ds", deviceSessionReady_}};
                    proof["linkedLongTextSync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?12:11):0;
                    proof["linkedMutationSync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?14:13):0;
                    proof["linkedReplySync"]=linkedTextHistoryEnabled_?(linkedAttachmentCatalogEnabled_?16:15):0;
                    if(accountMemberEvidenceEnabled_&&linkedTextHistoryEnabled_)proof["linkedMemberSync"]=linkedAttachmentCatalogEnabled_?18:17;
                    proof["verifiedMutation"]=true;
                    const auto &claim=peers_[claimedId];
                    appendLinkedProfileMetadata(proof,claim.memberEvidenceSupported);
                    if(accountMemberEvidenceEnabled_&&claim.memberEvidenceSupported&&!claim.memberOwnerId.isEmpty()&&claim.memberEvidenceExpires>QDateTime::currentMSecsSinceEpoch()){
                        proof["acceptedAccountPrincipal"]=NearlineAccountIdentity::principal({claim.memberOwnerId,claim.memberOwnerPin});
                        proof["acceptedMembershipScope"]=claim.memberScopeCommitment;
                        proof["acceptedMembershipExpires"]=QString::number(claim.memberEvidenceExpires);
                    }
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

bool PeerHub::directAccountReferenceEligible(const QString &peerId,const QString &reference)const{
    using namespace NearlineAccountIdentity;
    if(!accountMemberEvidenceEnabled_||!linkedTextHistoryEnabled_||!accountIdentityIndex_)return false;
    const auto owner=accountMembership_.owner(),self=accountMembership_.self();
    if(owner==self||!accountMembership_.allows(owner,accountMembership_.pair(owner.id).scope))return false;
    const auto ref=accountIdentityIndex_->entry(reference);
    if(ref.value("account")!=accountMembership_.account()||ref.value("peer")!=peerId)return false;
    const auto peer=peers_.constFind(peerId);const auto pin=nearbyPinnedCertificate(peerId);
    if(peer==peers_.cend()||peer->linkedChat||peer->securityConflict||pin.size()!=32||accountMembership_.ownGroup({peerId,pin})
        ||ref.value("peerPin")!=QString::fromLatin1(pin.toHex()))return false;
    const bool local=ref.value("origin")==self.id;
    if(local?accountIdentityIndex_->route(reference,accountMembership_,pin)!=Index::Route::LocalAuthority:
        (ref.value("origin")!=owner.id||accountIdentityIndex_->route(reference,accountMembership_,{})!=Index::Route::PairedOriginRequired))return false;
    for(const auto &v:peer->messages){const auto row=v.toMap();
        if((local?!row.contains("_linkedHistoryOrigin"):row.value("_linkedHistoryOrigin")==owner.id)
            &&row.value("messageId")==ref.value("message").toString()&&row.value("outgoing").toBool()==ref.value("outgoing").toBool()
            &&!MessageViewFlags::hidden(row)&&!row.value("_nearbyQueued").toBool()&&!row.contains("_nearbyMutationOp")
            &&(!row.value("outgoing").toBool()||row.value("delivery")=="sent"||row.value("delivery")=="read"))return true;}
    return false;
}
bool PeerHub::directAccountTextAuthority(const QString &peerId,const QString &reference) const{
    if(!directAccountReferenceEligible(peerId,reference))return false;
    const auto claims=ownMemberCredential().value("claims").toObject();if(claims.isEmpty())return false;
    const auto peer=peers_.constFind(peerId);
    auto peerAnchor=peerId;
    if(const auto owner=verifiedLinkedProfileOwner(peerId,*peer);!owner.isEmpty())peerAnchor=owner;
    const auto ref=accountIdentityIndex_->entry(reference);
    if(NearlineAccountIdentity::principal({peerAnchor,nearbyPinnedCertificate(peerAnchor)})!=ref.value("remote").toString())return false;
    return routeReady(*peer)&&peer->memberEvidenceSupported
        &&peer->acceptedAccountPrincipal==accountMembership_.account()&&peer->acceptedMembershipScope==claims.value("scope").toString()
        &&peer->acceptedMembershipExpires==claims.value("expires").toString().toLongLong();
}
QString PeerHub::sendAccountTextDirect(const QString &reference,const QString &message,const QString &operation){
    const auto text=message.trimmed();
    if(!isId(operation)||!validText(text)||!accountMemberEvidenceEnabled_||!accountIdentityIndex_
        ||!options_.saveHistory||!options_.savePreferences)return {};
    const auto ref=accountIdentityIndex_->entry(reference);
    const auto target=ref.value("peer").toString();
    if(target.isEmpty()||ref.value("account")!=accountMembership_.account())return {};
    // Same operation cannot be reused for a different destination or body.
    // Existing settled or queued own row is returned without new delivery.
    for(auto peer=peers_.cbegin();peer!=peers_.cend();++peer)for(const auto &v:peer->messages){
        const auto row=v.toMap();if(row.value("messageId")!=operation||!row.value("outgoing").toBool())continue;
        return peer.key()==target&&row.value("_accountDirectReference")==reference&&row.value("text")==text
            &&!row.contains("_linkedHistoryOrigin")?operation:QString{};
    }
    if(!directAccountReferenceEligible(target,reference))return {};
    const auto peer=peers_.constFind(target);
    if(routeReady(*peer)&&text.toUtf8().size()>peer->maxChatTextBytes)return {};
    // Without fresh valid membership evidence or recipient acceptance, keep
    // this local own-device outbox row queued; never silently route via PC.
    QVariantMap payload{{"kind","text"},{"text",text},{"_nearbyQueued",true},{"canCancel",true},{"_accountDirectReference",reference}};
    if(!recordMessage(target,operation,payload,true,"queued"))return {};
    flushQueuedText();return operation;
}
bool PeerHub::sendTextTo(const QString &recipient, const QString &message, const QString &replyTo,const QString &sourceReplyKey) {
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
    if(!sourceReplyKey.isEmpty())payload["_accountNativeReplyTargetKey"]=sourceReplyKey;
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
            if(row.contains("_accountDirectReference")&&!directAccountTextAuthority(peerId,row.value("_accountDirectReference").toString()))continue;
            if(row.contains("_linkedSendReceipt")&&(!routeReady(*peer)||!experimentalRoutedTextAuthority(peerId,id)))continue;
            if(row.contains("_accountNativeReplyTargetKey")){
                if(!linkedTextHistoryEnabled_||!accountIdentityIndex_)continue;
                const auto ref=accountIdentityIndex_->entry(row.value("_accountNativeReplyTargetKey").toString());
                if(accountIdentityIndex_->route(row.value("_accountNativeReplyTargetKey").toString(),accountMembership_,nearbyPinnedCertificate(peerId))!=NearlineAccountIdentity::Index::Route::LocalAuthority||
                    ref.value("peer")!=peerId||ref.value("message").toString()!=row.value("replyTo").toString()||
                    !uniqueOriginalReplyAnchor(peerId,row.value("replyTo").toString(),ref.value("outgoing").toBool(),false))continue;
            }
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
                if(row.contains("_linkedMutationReceipt")&&(!routeReady(*peer)||!experimentalRoutedMutationAuthority(peerId,id)))continue;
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
            if(read&&row.contains("_linkedReadPeerPin")&&(!routeReady(*peer)||nearbyPinnedCertificate(peerId)!=decodeFingerprint(QJsonValue::fromVariant(row.value("_linkedReadPeerPin")))))continue;
            if (!isId(id) || (!read && !isId(reactionOp))) continue;
            if(!read&&row.contains("_linkedReactionReceipt")&&(!routeReady(*peer)||!experimentalRoutedReactionAuthority(peerId,id,row.value("outgoing").toBool())))continue;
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
