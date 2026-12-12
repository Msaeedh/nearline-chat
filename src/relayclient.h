#pragma once

#include "chathistory.h"
#include "messageviewflags.h"
#include "uploadmeter.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QTimer>
#include <QSet>
#include <QUrl>
#include <QVariantList>

class RelayClient final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY displayNameChanged)
    Q_PROPERTY(QVariantList peers READ peers NOTIFY peersChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString selectedPeerId READ selectedPeerId NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString selectedPeerName READ selectedPeerName NOTIFY selectedPeerChanged)
    Q_PROPERTY(QVariantMap attachmentUpload READ attachmentUpload NOTIFY attachmentUploadChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool roomChatSupported READ roomChatSupported NOTIFY roomInfoChanged)
    Q_PROPERTY(bool roomOwner READ roomOwner NOTIFY roomInfoChanged)
    Q_PROPERTY(bool roomAdministration READ roomAdministration NOTIFY roomAdministrationChanged)
    Q_PROPERTY(bool roomMessageMutation READ roomMessageMutation NOTIFY roomAdministrationChanged)
    Q_PROPERTY(bool roomModerator READ roomModerator NOTIFY roomAdministrationChanged)
    Q_PROPERTY(QVariantList managedInvites READ managedInvites NOTIFY roomAdministrationChanged)
    Q_PROPERTY(QVariantList roomPins READ roomPins NOTIFY roomAdministrationChanged)
    Q_PROPERTY(bool roomAdminBusy READ roomAdminBusy NOTIFY roomAdministrationChanged)

    Q_PROPERTY(QString roomTitle READ roomTitle NOTIFY roomInfoChanged)
    Q_PROPERTY(QString roomDescription READ roomDescription NOTIFY roomInfoChanged)
    Q_PROPERTY(bool roomFilesSupported READ roomFilesSupported NOTIFY roomInfoChanged)
    Q_PROPERTY(bool roomVoiceNotes READ roomVoiceNotes NOTIFY roomInfoChanged)
    Q_PROPERTY(bool roomGroupCalls READ roomGroupCalls NOTIFY roomInfoChanged)
    Q_PROPERTY(QVariantList roomMessages READ roomMessages NOTIFY roomMessagesChanged)
    Q_PROPERTY(bool externalSharingSupported READ externalSharingSupported NOTIFY externalSharesChanged)
    Q_PROPERTY(bool externalShareAutoApprove READ externalShareAutoApprove NOTIFY externalSharesChanged)
    Q_PROPERTY(bool messageActivitySupported READ messageActivitySupported NOTIFY messageActivitySupportedChanged)

public:
    explicit RelayClient(QObject *parent = nullptr);
    explicit RelayClient(bool allowLoopbackHttp, QObject *parent = nullptr, bool persistLoopbackHistory = false);

    QString displayName() const { return name_; }
    void setSharedProfilePhoto(const QByteArray &jpeg) { sharedAvatarEncoded_ = QString::fromLatin1(jpeg.toBase64()); }
    void setDisplayName(const QString &name);
    QVariantList peers() const;
    QVariantList messages() const;
    int unreadMessageCount() const;
    QString selectedPeerId() const { return selected_; }
    QString selectedPeerName() const;
    QString statusText() const;
    QVariantMap attachmentUpload() const { return upload_.snapshot(); }
    QString state() const { return state_; }
    Q_INVOKABLE bool deviceHosted() const;
    bool roomChatSupported() const { return roomChatSupported_; }
    bool roomOwner() const { return roomOwner_; }
    bool roomAdministration() const { return roomAdministration_; }
    bool roomMessageMutation() const { return roomMessageMutation_; }
    Q_INVOKABLE bool mutateRoomMessage(const QString &id, bool roomWide, const QString &text, bool deleted);

    bool roomModerator() const { return roomModerator_; }
    QVariantList managedInvites() const { return managedInvites_; }
    QVariantList roomPins() const { return roomPins_; }
    bool roomAdminBusy() const { return !roomAdminRequest_.isEmpty(); }
    Q_INVOKABLE bool roomAdmin(const QString &action, const QVariantMap &fields);

    QString roomTitle() const { return roomTitle_; }
    QString roomDescription() const { return roomDescription_; }
    bool roomFilesSupported() const { return roomFilesSupported_; }
    bool roomVoiceNotes() const { return roomVoiceNotes_; }
    bool roomGroupCalls() const { return roomGroupCalls_; }
    void setInteractive(bool interactive);
    Q_INVOKABLE bool sendRoomFiles(const QVariantList &payloads);
    Q_INVOKABLE bool sendRoomPayload(const QVariantMap &payload);
    QVariantList roomMessages() const { return MessageViewFlags::visible(roomMessages_); }
    void setRoomOwnerKey(const QString &key);
    Q_INVOKABLE bool sendRoomText(const QString &message);
    Q_INVOKABLE bool sendRoomReply(const QString &message, const QString &replyTo);
    Q_INVOKABLE bool updateRoomOptions(const QString &title, const QString &description);
    Q_INVOKABLE bool updateRoomOptions(const QString &title, const QString &description,
                                       bool voiceNotes, bool groupCalls);
    // Native voice transport uses the same validated relay and member proof.
    // These are intentionally not Qt properties, slots, or QML invokables.
    QUrl voiceEndpoint() const;
    QJsonObject voiceCredentials() const;


    Q_INVOKABLE bool connectToRelay(const QUrl &url, const QString &room, const QString &token,
                                    const QString &name);
    Q_INVOKABLE void disconnectRelay();
    Q_INVOKABLE void selectPeer(const QString &id);
    Q_INVOKABLE bool send(const QString &message);
    Q_INVOKABLE bool sendReply(const QString &message, const QString &replyTo);
    Q_INVOKABLE bool sendPayload(const QVariantMap &payload);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool deleteSelectedChat();
    Q_INVOKABLE bool clearSelectedChat();
    Q_INVOKABLE bool forgetReceivedFiles(const QString &peerId, const QStringList &ids);
    Q_INVOKABLE bool setMessagePinnedHere(const QString &id, bool pinned, bool roomWide);
    Q_INVOKABLE bool hideMessageHere(const QString &id, bool roomWide);
    Q_INVOKABLE bool clearRoomChat();
    Q_INVOKABLE bool cancelQueuedAttachment(const QString &messageId);
    Q_INVOKABLE bool cancelQueuedMessage(const QString &messageId);
    bool externalSharingSupported() const { return externalSharingSupported_; }
    bool externalShareAutoApprove() const;
    Q_INVOKABLE void setExternalShareAutoApprove(bool enabled);
    Q_INVOKABLE QVariantMap externalShareState(const QString &peer) const;
    Q_INVOKABLE bool offerExternalShare(const QString &peer, const QVariantMap &payload);
    Q_INVOKABLE bool offerExternalCatalogShare(const QString &peer, QObject *catalog, const QString &entryId);
    Q_INVOKABLE bool requestExternalShare(const QString &peer);
    Q_INVOKABLE bool resolveExternalShare(const QString &peer, bool approve);
    Q_INVOKABLE bool withdrawExternalShare(const QString &peer);
    bool messageActivitySupported() const { return messageActivitySupported_; }
    Q_INVOKABLE void markHomeRead(const QString &messageId, bool roomWide);
    Q_INVOKABLE bool markChatRead(const QString &peerId);
    Q_INVOKABLE bool markVisibleRead(const QString &peerId, const QStringList &ids);
    void markAllChatsRead();
    Q_INVOKABLE bool markMessageSeen(const QString &messageId, bool roomWide);
    Q_INVOKABLE bool setMessageReaction(const QString &messageId, const QString &emoji, bool roomWide);

signals:
    void displayNameChanged();
    void peersChanged();
    void messagesChanged();
    void attachmentUploadChanged();
    void messageActivitySupportedChanged();
    void selectedPeerChanged();
    void statusTextChanged();
    void stateChanged();
    void roomInfoChanged();
    void roomMessagesChanged();
    void roomAdministrationChanged();
    void roomAdminFinished(bool ok, const QString &invite);
    void roomMessageMutationFinished(bool ok, bool roomWide);
    void messageDeleteFinished(const QString &id, bool ok, bool roomWide);

    void externalSharesChanged();
    void incomingMessage(const QString &senderName, const QString &kind);
    void incomingRoomMessage(const QString &senderName, const QString &kind, const QString &text);
    void incomingMessageDetail(const QString &peerId, const QString &senderName,
                               const QString &kind, const QString &body);
    void memberPresenceChanged(const QString &personName, bool online);
    void incomingCall(const QString &peerName);
    void groupCallStarted();

private:
    bool markReadRows(const QString &peerId, const QStringList &ids, bool all);
    struct Peer {
        QString name;
        bool online = false;
        bool roomMember = false;
        bool roomModerator = false;
        bool roomCreator = false;

        bool fileChunks = false;
        bool externalShares = false;
        QString avatarEncoded, appVersion;
        qint64 lastSeenWallMs = 0, contactSavedWallMs = 0;
        QUrl avatar;
        QVariantList messages;
        QStringList discardedIncoming;
        bool retainedChat = false;
    };

    struct IncomingFile {
        QString sender, id, name;
        QByteArray data;
        int bytes = 0, total = 0, next = 0;
        QElapsedTimer age;
    };

    void applyRoomEdits(const QJsonArray &edits);
    void savePeerMetadata(const QString &id, Peer &peer, bool force = false);
    bool removeSelectedChat(bool keepConversation);
    void cancelChatOutbox(const QString &recipient);
    bool enqueue(QJsonObject message, const QString &recipient = {});
    struct PrivateShare {
        QString id, peer, name, state, messageId;
        QElapsedTimer age;
        QString approvalEpoch, catalogId;
        QPointer<QObject> catalog;
        QByteArray fingerprint;
        QVariantMap payload;
    };
    void resetExternalShares();
    void expireExternalShares();
    void receiveExternalShare(const QString &peer, const QJsonObject &item);
    bool sendExternalControl(const QString &peer, const QString &action, const QString &id,
                             const QString &filename = {});
    bool externalPeerReady(const QString &peer) const;
    void finishExternalTransfer(const QString &peer, const QString &id, bool accepted);
    bool externalSharingSupported_ = false;
    PrivateShare outgoingShare_;
    QHash<QString, PrivateShare> receivedShares_;

    QJsonObject nextWireItem() const;
    void receiveFilePart(const QString &sender, const QJsonObject &item);
    bool record(const QString &peerId, const QJsonObject &message, bool outgoing);
    void restoreQueuedAttachments();
    qsizetype readyOutboxIndex() const;
    void resetSendingAttachment();
    void completeSend(const QString &id, bool accepted);
    bool updateLocalMessageFlag(const QString &id, bool roomWide, bool hide, bool pinned);
    void recordRoomText(const QJsonObject &message, const QString &name, bool outgoing);
    void applyState(const QString &state, const QString &notice = {});
    void clearPresence();
    void clearRequest();
    void startSync();
    void expediteSync();
    int regularPollMs() const;
    void finishSync(QNetworkReply *reply);
    bool applyResponse(const QJsonObject &response, const QString &sentId);
    void retry(const QString &notice);
    void trimHistories();

    void setPendingCancelable(const QString &peerId, const QString &id, bool cancelable);
    const bool allowLoopbackHttp_;
    const bool persistHistory_;
    ChatHistory history_;
    QString startedOutboxId_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer poll_;
    QElapsedTimer syncStarted_;
    UploadMeter upload_;
    void clearUpload();
    bool interactive_ = true;
    QTimer deadline_;
    QUrl endpoint_;
    QString room_;
    QString token_;
    QString id_;
    QString key_;
    QString sharedAvatarEncoded_;
    QString name_ = QStringLiteral("Nearby user");
    QString selected_;
    QString state_ = QStringLiteral("disconnected");
    QString notice_;
    QHash<QString, Peer> peers_;
    QList<QJsonObject> outbox_;
    QString droppedOutboxId_;
    bool roomChatSupported_ = false, roomOwner_ = false;
    bool roomFilesSupported_ = false;
    bool roomVoiceNotes_ = false, roomGroupCalls_ = true;
    QString roomOwnerKey_, roomTitle_, roomDescription_;
    QVariantList roomMessages_;
    QStringList discardedRoomMessages_;
    qint64 roomDiscardBefore_ = 0;
    QJsonObject roomOptions_, sentRoomOptions_;
    bool roomAdministration_ = false, roomModerator_ = false, roomMessageMutation_ = false;
    QJsonObject roomAdminRequest_;
    QVariantList managedInvites_, roomPins_;

    IncomingFile incomingFile_;
    int outgoingPart_ = 0;
    QString outgoingPartId_;
    QByteArray response_;
    qsizetype responseLimit_ = 0;
    bool responseOversize_ = false;
    int unacceptedSyncs_ = 0;
    int failures_ = 0;
    qint64 cursor_ = 0;
    QString sentId_;
    QString incomingCallId_;
    bool groupPresent_ = false;
    bool hasVoiceRoster_ = false;

    QJsonObject activityTarget(const QString &messageId, bool roomWide) const;
    void attachMessageActivity(QJsonObject &content);
    void applyMessageActivity(const QJsonObject &response);
    QList<QJsonObject> activityPending_;
    QSet<QString> activitySeen_;
    int activityInFlight_ = 0;
    qsizetype activityRound_ = 0;
    bool messageActivitySupported_ = false;
};
