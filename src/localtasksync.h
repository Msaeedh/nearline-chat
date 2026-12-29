#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QHash>
#include <QTimer>
#include <QVariantList>

#include "transportsecurity.h"
#include "linkedattachmentstore.h"

class LocalPairing;
class TaskStore;
class PeerHub;

// One direct LAN session per device. Peer identity comes from the approved
// pairing roster and the TLS peer certificate, never from discovery metadata.
class LocalTaskSync final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList deviceStatuses READ deviceStatuses NOTIFY deviceStatusesChanged)
public:
    explicit LocalTaskSync(TaskStore *store, LocalPairing *pairing, QObject *parent = nullptr);
    ~LocalTaskSync() override;
    void setEnabled(bool enabled);
    void useLinkedTextHistory(PeerHub *hub);
    QString chatSyncError() const { return chatError_; }
    qsizetype chatRowsSent() const { return chatRowsSent_; }
    qsizetype chatRowsReceived() const { return chatRowsReceived_; }
    qsizetype unchangedChatSessions() const { return unchangedChatSessions_; }
    // Development-only lane: caller must supply a trusted local manifest
    // policy and resolve original archive paths locally. Main can enable
    // the account callback set only with both experimental flags.
    using AttachmentManifest = LinkedAttachmentStore::Manifest;
    using AttachmentPolicy = std::function<bool(const QString &verifiedPeer, const AttachmentManifest &)>;
    using AttachmentSource = std::function<QString(const QString &verifiedPeer, const AttachmentManifest &)>;
    using AttachmentLookup = std::function<AttachmentManifest(const QString &verifiedPeer, const QString &record)>;
    using AttachmentMetadata = std::function<QJsonObject(const QString &verifiedPeer, const AttachmentManifest &)>;
    using AttachmentMaterialize = std::function<bool(const QString &verifiedPeer, const QString &scope,
        const AttachmentManifest &, const QJsonObject &, const LinkedAttachmentStore::Authorize &)>;
    void useAccountAttachmentHistory(LinkedAttachmentStore *store);
    void useLinkedAttachments(LinkedAttachmentStore *store, AttachmentPolicy policy, AttachmentSource source,
                              AttachmentLookup lookup = {}, AttachmentMetadata metadata = {},
                              AttachmentMaterialize materialize = {});
    // Experimental discovery of a manifest from an exact, already-known
    // history record, over the authenticated paired connection.
    bool requestLinkedAttachmentRecord(const QString &peer, const QString &record);
    bool requestLinkedAttachment(const QString &peer, const AttachmentManifest &manifest);
    QString verifiedLinkedAttachment() const;
    QString attachmentError() const { return attachmentError_; }
    qsizetype attachmentChunksReceived() const { return attachmentChunksReceived_; }
    qsizetype automaticAttachmentRequests() const { return automaticAttachmentRequests_; }
    qsizetype automaticCatalogsReceived() const { return automaticCatalogsReceived_; }
    void setRoutes(const QVariantList &routes);
    void setNotificationState(int state) { notificationState_ = state; }
    QVariantList deviceStatuses() const;
    quint16 port() const { return server_.serverPort(); }

signals:
    void portChanged();
    void deviceStatusesChanged();

private:
    enum class Phase { Idle, Tls, Hello, Actions, Push, Pull, Finished };
    void tick();
    void attach(QSslSocket *socket, bool outgoing);
    void encrypted();
    void read();
    void record(const QJsonObject &object);
    bool write(const QJsonObject &object);
    int currentFrameLimit() const;
    QString chatGreeting(bool reply) const;
    void sendPush();
    void finishChatGreeting();
    bool authorized() const;
    QJsonArray exportRows() const;
    bool importRows(const QJsonArray &rows);
    bool prepareChatJournal();
    void refreshAccountMembership();
    bool advancePage(const QJsonArray &rows, bool sending);
    bool sendPage(const QString &op, const QJsonArray &rows);
    void chatFail(const QString &reason);
    void stop();
    QString attachmentScopeFor(const QString &peer, const QByteArray &pin) const;
    bool attachmentAuthorized(const QString &scope, const AttachmentManifest &manifest) const;
    bool bindAttachmentRequest(const QString &peer);
    bool beginAttachmentSession();
    bool materializeAttachment();
    void attachmentRecord(const QJsonObject &object);
    void attachmentFail(const QString &reason);
    bool rememberAttachmentCatalog(const QJsonObject &catalog);
    QString nextAutomaticAttachment(const QString &scope,const QString &origin) const;
    bool persistAttachmentCatalog(const QString &scope,const QStringList &records,const QJsonObject &retry);
    void deferAutomaticAttachment();

    TaskStore *store_;
    PeerHub *hub_ = nullptr;
    LocalPairing *pairing_;
    NearlineSecurity::BoundedTlsServer server_;
    QPointer<QSslSocket> socket_;
    QVariantList routes_;
    QTimer tick_;
    QElapsedTimer age_;
    QByteArray expectedPin_, ownPin_, peerPin_;
    QString peerId_, cursor_;
    Phase phase_ = Phase::Idle;
    struct Ack { QByteArray digest; qint64 at = 0; int notifications = 0; bool reminders = false; };
    QHash<QString, Ack> acks_;
    int notificationState_ = 0;
    bool notificationProtocol_ = false;
    bool enabled_ = false, outgoing_ = false, pushEnded_ = false, reminders_ = false;
    int pages_ = 0, routeIndex_ = 0;
    bool memberMode_ = false;
    bool chatMode_ = false, actionMode_ = false, sendMode_ = false, reactionMode_=false,pinMode_=false,replyMode_=false,mutationMode_=false,longMode_=false,longFrameReady_=false,longNeedReverse_=false,longActionReceived_=false;
    bool attachmentMode_ = false;
    LinkedAttachmentStore *attachments_ = nullptr;
    AttachmentPolicy attachmentPolicy_;
    AttachmentSource attachmentSource_;
    AttachmentLookup attachmentLookup_;
    AttachmentMetadata attachmentMetadata_;
    AttachmentMaterialize attachmentMaterialize_;
    bool attachmentRequireMetadata_ = false;
    bool inventoryMode_ = false, automaticAttachment_ = false, reverseIncoming_ = false;
    QString yieldScope_, reverseTurnScope_;
    qint64 yieldUntil_=0, reverseTurnUntil_=0;
    QHash<QString,QStringList> attachmentCatalogs_;
    QHash<QString,QJsonObject> attachmentRetry_;
    qsizetype automaticAttachmentRequests_=0, automaticCatalogsReceived_=0;
    QJsonObject activeAttachmentMetadata_;
    QString attachmentPeer_, attachmentScope_, attachmentRequestScope_, attachmentError_, pendingAttachmentRecord_;
    AttachmentManifest pendingAttachment_, activeAttachment_;
    qint64 attachmentOffset_ = 0;
    bool attachmentPending_ = false, attachmentComplete_ = false, attachmentDoneSent_ = false;
    qsizetype attachmentChunksReceived_ = 0;
    QJsonObject pendingReadIntent_;
    QHash<QByteArray, bool> nextChat_;
    QString chatScope_, chatError_, chatAccount_;
    qint64 localHead_ = -1, localHave_ = -1, remoteHead_ = -1, remoteHave_ = -1;
    qsizetype chatRowsSent_ = 0, chatRowsReceived_ = 0, unchangedChatSessions_ = 0;
};
