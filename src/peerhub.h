#pragma once

#include "chathistory.h"
#include "uploadmeter.h"

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QSet>
#include "transportsecurity.h"
#include <QTcpSocket>
#include <QTimer>
#include <QPointer>
#include <QUrl>
#include <QUdpSocket>
#include <QVariantList>

class PeerHub final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY displayNameChanged)
    Q_PROPERTY(QString savedDisplayName READ savedDisplayName NOTIFY savedDisplayNameChanged)
    Q_PROPERTY(bool temporaryProfile READ temporaryProfile NOTIFY effectiveProfileChanged)
    Q_PROPERTY(QUrl temporaryProfilePhoto READ temporaryProfilePhoto NOTIFY effectiveProfileChanged)
    Q_PROPERTY(QVariantList peers READ peers NOTIFY peersChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString selectedPeerId READ selectedPeerId NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString selectedPeerName READ selectedPeerName NOTIFY selectedPeerChanged)
    Q_PROPERTY(bool selectedPeerSupportsInteractions READ selectedPeerSupportsInteractions NOTIFY selectedPeerChanged)
    Q_PROPERTY(bool selectedPeerSupportsMutation READ selectedPeerSupportsMutation NOTIFY selectedPeerChanged)
    Q_PROPERTY(QVariantMap attachmentUpload READ attachmentUpload NOTIFY attachmentUploadChanged)
    Q_PROPERTY(bool localLinkAvailable READ localLinkAvailable NOTIFY networkStateChanged)
    Q_PROPERTY(bool vpnDetected READ vpnDetected NOTIFY networkStateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)

public:
    // The test configuration sends discovery over deterministic loopback UDP
    // endpoints. Normal launches use the standard Nearline LAN broadcast port.
    struct DiscoveryOptions {
        quint16 bindPort = 45454;
        QList<quint16> loopbackTargets;
        int heartbeatMs = 2200;
        int expiryMs = 8500;
        bool savePreferences = true;
        bool saveHistory = true;
        // Deterministic regression: emulate a Wi-Fi stack dropping every
        // incoming discovery datagram while TCP on that link still works.
        bool dropLoopbackDiscovery = false;
        // Test the desktop/mobile handshake with two loopback peers.
        bool loopbackSimulatedPhone = false;
        bool loopbackLegacyTextLimit = false;
    };

    explicit PeerHub(QObject *parent = nullptr);
    explicit PeerHub(DiscoveryOptions options, QObject *parent = nullptr);
    bool active() const { return active_; }
    void setActive(bool active);
    QString displayName() const { return displayName_; }
    void setDisplayName(const QString &name);
    QString savedDisplayName() const { return savedDisplayName_; }
    bool temporaryProfile() const { return !profileOwner_.isEmpty(); }
    QUrl temporaryProfilePhoto() const;
    QByteArray effectiveProfilePhoto() const { return sharedAvatar_; }
    bool borrowLinkedProfile(const QString &id, const QByteArray &pin);
    void clearLinkedProfile();
    void setLinkedProfileMembers(const QVariantList &pairedDevices);
    Q_INVOKABLE QString normalizedDisplayName(const QString &name) const;
    QVariantList peers() const;
    QVariantList messages() const;
    QString selectedPeerId() const { return selected_; }
    QString selectedPeerName() const;
    bool selectedPeerSupportsInteractions() const;
    bool selectedPeerSupportsMutation() const;
    bool localLinkAvailable() const { return localLinkAvailable_; }
    bool vpnDetected() const { return vpnDetected_; }
    QString statusText() const;
    QVariantMap attachmentUpload() const { return uploads_.value(selected_).snapshot(); }
    quint16 discoveryPort() const { return discovery_.localPort(); }
    QString localTransferIdentity() const { return id_; }
    void setLocalTransferPort(quint16 port);
    void setDeviceSessionReady(bool ready);
    enum class NearbySessionFailure { Ready, NotReachable, NotSupported, NotReady, Identity, Socket };
    NearbySessionFailure deviceSessionAvailability(const QString &id, const QByteArray &pin) const;
    QSslSocket *openDeviceSessionSocket(const QString &id, const QByteArray &pin,
                                       const QJsonObject &hello, NearbySessionFailure &failure);
    void setOfflinePairingReady(bool ready);
    QSslSocket *openNearbyPairingSocket(const QString &peerId, const QJsonObject &hello, int &failure);
    void setNearbyTaskPort(quint16 port);
    QVariantList offlinePairingRoutes() const;
    QVariantList nearbyTaskRoutes() const;
    QVariantList deviceSessionRoutes() const;
    QPair<QHostAddress, quint16> localTransferRoute(const QString &peerId) const;
    bool localTransferPeer(const QString &peerId, const QHostAddress &source) const;
    QByteArray nearbyPinnedCertificate(const QString &peerId) const;
    bool matchesNearbyCertificate(const QString &peerId, const QSslCertificate &certificate) const;
    Q_INVOKABLE bool localTransferAvailable(const QString &peerId) const;
    bool beginStreamedFile(const QString &peerId, const QString &transferId, const QString &name,
                           bool outgoing, bool shared, qint64 size = 0);
    void finishStreamedFile(const QString &peerId, const QString &transferId, bool outgoing,
                            bool delivered, const QString &status, const QString &localCopy, bool retry = false);
    QString prepareStreamedFile(const QString &peerId, const QString &transferId, const QString &name, qint64 size);
    bool completeStreamedPreparation(const QString &peerId, const QString &transferId, bool success);
    QVariantList queuedStreamedFiles() const;
    bool didReceiveStreamedFile(const QString &peerId, const QString &transferId) const;
    QVariantMap failedStreamedFile(const QString &peerId, const QString &transferId, bool outgoing) const;


    bool sendNearbyPairingInvite(const QString &peerId, const QString &service,
                                 const QString &invite, const QString &expectedName);
    QVariantMap nearbyPairingPeer(const QString &peerId) const;

    void setSharedProfilePhoto(QByteArray jpeg);
    Q_INVOKABLE void requestProfilePhoto(const QString &peerId);

    Q_INVOKABLE qint64 nearbyLastSeenMilliseconds(const QString &id) const;
    Q_INVOKABLE qint64 nearbyOnlineMilliseconds(const QString &id) const;
    Q_INVOKABLE void selectPeer(const QString &id);
    Q_INVOKABLE bool setMessagePinnedHere(const QString &id, bool pinned);
    Q_INVOKABLE bool hideMessageHere(const QString &id);
    Q_INVOKABLE bool editMessageForEveryone(const QString &id, const QString &text);
    Q_INVOKABLE bool deleteMessageForEveryone(const QString &id);
    Q_INVOKABLE bool sendReply(const QString &message, const QString &replyTo);
    Q_INVOKABLE bool send(const QString &message);
    Q_INVOKABLE bool sendTo(const QString &recipient, const QString &message);
    Q_INVOKABLE bool sendPayloadTo(const QString &recipient, const QVariantMap &payload);
    Q_INVOKABLE void markHomeRead(const QString &messageId);
    Q_INVOKABLE bool markChatRead(const QString &peerId);
    Q_INVOKABLE bool markVisibleRead(const QString &peerId, const QStringList &ids);
    Q_INVOKABLE void notifyRead(const QString &messageId);
    Q_INVOKABLE bool react(const QString &messageId, const QString &emoji);
    Q_INVOKABLE bool sendPayload(const QVariantMap &payload);
    Q_INVOKABLE bool cancelQueuedAttachment(const QString &messageId);
    Q_INVOKABLE bool cancelQueuedMessage(const QString &messageId);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool deleteSelectedChat();
    Q_INVOKABLE bool clearSelectedChat();
    Q_INVOKABLE bool forgetReceivedFiles(const QString &peerId, const QStringList &ids);

signals:
    void activeChanged();
    void displayNameChanged();
    void savedDisplayNameChanged();
    void effectiveProfileChanged();
    void peersChanged();
    void messagesChanged();
    void attachmentUploadChanged();
    void queuedStreamCanceled(const QString &transferId);
    void selectedPeerChanged();
    void statusTextChanged();
    void networkStateChanged();
    void incomingMessage(const QString &senderName, const QString &kind);
    void incomingMessageDetail(const QString &peerId, const QString &senderName,
                               const QString &kind, const QString &body);
    void peerPresenceChanged(const QString &id, const QString &name, bool online);
    void deliveryFailed(const QString &name);
    void nearbyPairingInviteReceived(const QString &peerId, const QString &verifiedName,
                                     const QString &service, const QString &invite);
    void linkedClipboardSocketReceived(const QString &peerId, QSslSocket *socket, const QJsonObject &hello);
    void presenterSocketReceived(const QString &peerId, QSslSocket *socket, const QJsonObject &hello);
    void deviceSessionSocketReceived(const QString &peerId, QSslSocket *socket, const QJsonObject &hello);
    void localPairingSocketReceived(const QString &peerId, QSslSocket *socket, const QJsonObject &hello);
    void nearbyPairingInviteDelivered(const QString &peerId, bool delivered);
    void profilePhotoReady(const QString &peerId, const QUrl &photo);

private:
    bool sendTextTo(const QString &recipient, const QString &message, const QString &replyTo);
    bool markReadRows(const QString &peerId, const QStringList &ids, bool all);
    struct Peer {
        QString name;
        QString deviceType;
        QHostAddress address;
        QSet<QHostAddress> sources;
        QHash<QHostAddress, quint16> routes;
        QHash<QHostAddress, quint16> discoveryRoutes;
        QHash<QHostAddress, QHostAddress> localRoutes;
        QString probeToken;
        QString waitingReplacementToken;
        bool sessionAcks = false;
        QHostAddress verifiedAddress;
        qint64 lastProbeAt = -1;
        qint64 routeObservedAt = -1;
        qint64 proofAt = -1;
        qint64 recoveryUntil = -1;
        qsizetype probeRouteOffset = 0;
        int probeFailures = 0;
        int deliveryFailures = 0;
        qsizetype routeOffset = 0;
        quint16 port = 0;
        qint64 seen = 0;
        qint64 onlineSince = 0;
        bool online = false;
        bool canAttach = false;
        bool largeFiles = false;
        bool messageMutation = false;
        int maxChatTextBytes = 3072;
        bool interactions = false;
        quint16 transferPort = 0;
        quint16 offlinePairPort = 0, nearbyTaskPort = 0;
        bool nearbyTaskReminders = false;
        bool nearbyTaskStatus = false;
        int authenticatedTaskPort = -1; // -1 until the running peer supplies a TLS proof.
        bool deviceSessionSupported = false, deviceSessionReady = false;
        QByteArray avatarHash, advertisedCertificate;
        QByteArray trustedAvatarHash, cachedAvatar, cachedAvatarHash;
        QString appVersion, verifiedPairingName, verifiedPairingType;
        QString profileOwnerId;
        QByteArray profileOwnerPin;
        QHash<QString, QByteArray> linkedProfileMembers;
        qint64 profileClaimAt = -1;
        bool verifiedPairingSupport = false;
        qint64 lastSeenWallMs = 0;
        qint64 metadataSavedAt = -1;
        qint64 avatarRequestedAt = -1;
        bool trustedAvatarKnown = false;
        bool securityConflict = false;
        QVariantList messages;
        QStringList discardedIncoming;
        bool retainedChat = false;

        // A live Nearby device is discoverable independently of local chat
        // history. An offline device is listed only if it has a conversation.
        bool linkedChat = false;
        bool listed() const { return online || linkedChat || retainedChat || !messages.isEmpty(); }
    };
    QString pairingDeviceType() const;
    int advertisedTextLimit() const;
    QJsonObject discoveryAnnouncement() const;
    QByteArray discoveryStamp() const;
    void appendLinkedProfileMetadata(QJsonObject &) const;
    QString verifiedLinkedProfileOwner(const QString &, const Peer &) const;
    bool observePeer(const QJsonObject &announcement, const QHostAddress &sender,
                     const QHostAddress &local, quint16 discoveryPort, bool trustedRoute);
    void probeKnownPeers();
    bool observeAuthenticatedMetadata(const QString &id, Peer &peer, const QJsonObject &metadata);
    void savePeerMetadata(const QString &id, Peer &peer, bool force = false);
    void refreshPeerPhotos();
    void fetchProfilePhoto(const QString &peerId, int waitBudget, bool retry);
    void probePeer(const QString &peerId, const QHostAddress &address, quint16 port,
                   const QHostAddress &source, const QString &token);
    QSslSocket *openNearbySocket(const QString &id, const QHostAddress &address, quint16 port,
                                 const QHostAddress &source, const QByteArray &pin, const QJsonObject &envelope);
    bool routeReady(const Peer &peer) const;
    bool pinNearbyCertificate(const QString &peerId, const QByteArray &print);
    QString peerStatus(const Peer &peer) const;
    void broadcast();
    void updateNetworkState();
    void updateMulticastMemberships();
    void flushQueuedText();
    bool transmit(const QString &peerId, const QString &messageId, const QVariantMap &payload, bool attachment);
    void receiveDiscovery();
    void expirePeers();
    void receiveConnections();
    bool recordMessage(const QString &peerId, const QString &messageId, const QVariantMap &payload,
                       bool outgoing, const QString &delivery);
    void flushQueuedAttachments();
    void pruneAttachments();
    void removeAttachmentBytes(const QVariant &entry);
    bool applyInteraction(const QString &peerId, const QString &targetId, const QString &targetOwner,
                          const QString &event, const QString &emoji, int revision);
    bool mutateOutgoing(const QString &messageId, const QString &text, bool deleted);
    bool applyMessageMutation(const QString &peerId, const QString &messageId,
                              const QString &text, bool deleted, int revision);
    void acknowledgeInteraction(const QString &peerId, const QString &operationId);
    bool setInteractionRow(const QString &peerId, qsizetype position, const QVariantMap &row, bool notify);
    void updateDelivery(const QString &peerId, const QString &messageId, const QString &delivery);
    void setNotice(const QString &notice);
    bool listen();

    DiscoveryOptions options_;
    ChatHistory history_;
    QElapsedTimer clock_;
    QHash<QString, UploadMeter> uploads_;
    QTimer heartbeat_;
    NearlineSecurity::BoundedTlsServer server_;
    QUdpSocket discovery_;
    QSet<int> multicastInterfaces_;
    bool multicastDefault_ = false;
    qint64 multicastCheckedAt_ = -1;
    QHash<QString, Peer> peers_;
    QHash<QString, QByteArray> nearbyPins_;
    QHash<QString, QPointer<QTcpSocket>> textFlights_;
    QHash<QString, QPointer<QTcpSocket>> probeFlights_;
    QString id_;
    QString probeToken_;
    void applyEffectiveProfile(const QString &name, const QByteArray &photo, const QString &owner);
    QString displayName_, savedDisplayName_, profileOwner_;
    QHash<QString, QByteArray> linkedProfileMembers_;
    QByteArray savedSharedAvatar_;
    QByteArray sharedAvatar_;
    QByteArray sharedAvatarHash_;
    QSet<QString> avatarRequests_;
    QPointer<QTcpSocket> nearbyPairingFlight_;
    QSet<QString> avatarSubscribers_;
    QString selected_;
    QString notice_;
    bool active_ = true;
    bool localLinkAvailable_ = true;
    bool vpnDetected_ = false;
    int activeAttachments_ = 0;
    quint16 localTransferPort_ = 0;
    quint16 nearbyTaskPort_ = 0;
    bool deviceSessionReady_ = false;
    bool offlinePairingReady_ = false;
    quint64 sequence_ = 0;
    qsizetype attachmentHistoryBytes_ = 0;
    int activeInbound_ = 0;
    int activeOutbound_ = 0;
};
