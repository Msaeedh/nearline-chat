#pragma once

#include "relayclient.h"

#include <QNetworkAccessManager>
#include <QPointer>
#include <QVariantList>

class RoomHub final : public QObject {
    Q_OBJECT
    Q_PROPERTY(RelayClient* active READ active NOTIFY activeChanged)
    Q_PROPERTY(QVariantList roomList READ roomList NOTIFY roomListChanged)
    Q_PROPERTY(QVariantList mentions READ mentions NOTIFY roomListChanged)
    Q_PROPERTY(int unreadMentions READ unreadMentions NOTIFY roomListChanged)
    Q_PROPERTY(bool joining READ joining NOTIFY joiningChanged)
    Q_PROPERTY(int roomCapacity READ roomCapacity CONSTANT)
    Q_PROPERTY(bool creating READ creating NOTIFY creatingChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString inviteAddress READ inviteAddress NOTIFY inviteChanged)
    Q_PROPERTY(QString inviteRoom READ inviteRoom NOTIFY inviteChanged)
    Q_PROPERTY(QString inviteTitle READ inviteTitle NOTIFY inviteChanged)
    Q_PROPERTY(QString inviteKey READ inviteKey NOTIFY inviteChanged)

public:
    explicit RoomHub(QObject *parent = nullptr);
    explicit RoomHub(bool allowLoopbackHttp, QObject *parent = nullptr);
    RoomHub(bool allowLoopbackHttp, bool rememberRooms, QObject *parent = nullptr);

    RelayClient *active() const;
    QVariantList roomList() const;
    QVariantList mentions() const;
    int unreadMentions() const;
    Q_INVOKABLE bool markMentionsSeen(const QString &roomId, const QStringList &messageIds);
    Q_INVOKABLE QString notificationMode(const QString &roomId) const;
    Q_INVOKABLE void setNotificationMode(const QString &roomId, const QString &mode);
    static bool mentionsName(const QString &text, const QString &displayName);
    int roomCapacity() const;
    bool joining() const { return !pendingJoinId_.isEmpty(); }
    bool creating() const { return createReply_ != nullptr; }
    QString statusText() const { return statusText_; }
    QString inviteAddress() const { return inviteAddress_; }
    QString inviteRoom() const { return inviteRoom_; }
    QString inviteTitle() const { return inviteTitle_; }
    QString inviteKey() const { return inviteKey_; }

    Q_INVOKABLE bool join(const QUrl &url, const QString &room, const QString &token,
                          const QString &name);
    Q_INVOKABLE bool joinLocalVerified(const QUrl &url, const QString &room, const QString &token,
                                       const QString &name);
    Q_INVOKABLE void cancelJoin();
    Q_INVOKABLE bool create(const QUrl &url, const QString &name);
    Q_INVOKABLE bool activate(const QString &roomId);
    Q_INVOKABLE bool sendForwardedText(const QString &roomId, const QString &text);
    Q_INVOKABLE bool sendForwardedPayload(const QString &roomId, const QVariantMap &payload);
    Q_INVOKABLE void refreshRooms();
    Q_INVOKABLE void restoreRooms(const QString &name);
    Q_INVOKABLE void setViewedRoom(const QString &roomId);
    Q_INVOKABLE bool markChatRead(const QString &roomId, const QString &peerId);
    Q_INVOKABLE void markAllChatsRead();
    Q_INVOKABLE bool leave(const QString &roomId);
    Q_INVOKABLE void leaveAll();
    void stopForQuit();
    void setSharedProfilePhoto(const QByteArray &jpeg);
    Q_INVOKABLE void setDisplayName(const QString &name);
    Q_INVOKABLE bool showInvite(const QString &roomId = {});
    Q_INVOKABLE void clearInvite();

signals:
    void activeChanged();
    void roomListChanged();
    void creatingChanged();
    void joiningChanged();
    void joinFinished(bool joined);
    void statusTextChanged();
    void inviteChanged();
    void incomingMessage(const QString &roomId, const QString &roomName, const QString &senderName,
                         const QString &kind);
    void incomingMessageDetail(const QString &roomId, const QString &roomName, const QString &peerId,
                               const QString &senderName, const QString &kind, const QString &body);
    void connectionChanged(const QString &roomId, const QString &roomName, const QString &state);
    void memberPresenceChanged(const QString &roomId, const QString &roomName,
                               const QString &personName, bool online);
    void incomingCall(const QString &roomId, const QString &roomName, const QString &peerName);
    void groupCallStarted(const QString &roomId, const QString &roomName);

private:
    struct Room {
        QString id;
        QUrl base;
        QString name;
        QString token;
        RelayClient *client;
        QString lastTitle;
        bool verified = true;
        QString notifyMode;
    };

    QUrl normalizedBase(const QUrl &input) const;
    bool joinRemembering(const QUrl &url, const QString &room, const QString &token,
                         const QString &name, const QString &storedId, const QString &title, bool verify = false);
    void finishJoin(bool accepted, const QString &reason = {});
    void saveRooms() const;
    QString roomFor(const RelayClient *client) const;
    bool showInviteFor(const Room &room);
    void finishCreate(QNetworkReply *reply);
    void setStatus(const QString &status);

    const bool allowLoopbackHttp_;
    const bool rememberRooms_;
    bool restored_ = false, restoring_ = false;
    RelayClient *const idle_;
    RelayClient *selected_ = nullptr;
    QList<Room> rooms_;
    QNetworkAccessManager network_;
    QPointer<QNetworkReply> createReply_;
    QUrl createBase_;
    QString createName_;
    QByteArray createBuffer_;
    bool responseOversize_ = false;
    QByteArray sharedAvatar_;
    QString statusText_;
    QString pendingJoinId_;
    QString inviteAddress_;
    QString inviteRoom_;
    QString inviteTitle_;
    QString inviteKey_;
    QString revealedId_;
    QString viewedRoom_;
};
