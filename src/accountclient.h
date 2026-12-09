#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <functional>

// Optional HTTPS-backed account access. The QML interface never exposes a
// device credential or pairing claim secret. Nearby stays independent.
class AccountClient final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString serviceUrl READ serviceUrl NOTIFY changed)
    Q_PROPERTY(bool authenticated READ authenticated NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(QString accountId READ accountId NOTIFY changed)
    Q_PROPERTY(QString deviceId READ deviceId NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(QString avatar READ avatar NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QVariantList contacts READ contacts NOTIFY changed)
    Q_PROPERTY(QString preferredDevice READ preferredDevice NOTIFY changed)
    Q_PROPERTY(QString pairCode READ pairCode NOTIFY changed)
    Q_PROPERTY(QString nearbyPairingState READ nearbyPairingState NOTIFY changed)
    Q_PROPERTY(QVariantMap nearbyPairingInfo READ nearbyPairingInfo NOTIFY changed)
    Q_PROPERTY(QString nearbyPairingCode READ nearbyPairingCode NOTIFY changed)
    Q_PROPERTY(QVariantList pendingPairings READ pendingPairings NOTIFY changed)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY changed)
    Q_PROPERTY(bool messageMutationSupported READ messageMutationSupported NOTIFY changed)
    Q_PROPERTY(bool accountReplySupported READ accountReplySupported NOTIFY changed)
    Q_PROPERTY(QString selectedAccount READ selectedAccount NOTIFY changed)
    Q_PROPERTY(QVariantMap contactDetails READ contactDetails NOTIFY changed)

public:
    explicit AccountClient(QString storageRoot, QString deviceType, QString version, QObject *parent = nullptr);
    ~AccountClient() override;

    QString serviceUrl() const { return service_.toString(QUrl::FullyEncoded); }
    bool authenticated() const { return !token_.isEmpty() && !revoked_; }
    bool busy() const { return busy_; }
    QString state() const;
    QString statusText() const { return status_; }
    QString accountId() const { return accountId_; }
    QString deviceId() const { return deviceId_; }
    QString name() const { return name_; }
    QString avatar() const { return avatar_; }
    QVariantList devices() const { return devices_; }
    QVariantList contacts() const;
    QString preferredDevice() const { return preferredDevice_; }
    QString pairCode() const { return pairCode_; }
    QString nearbyPairingState() const { return nearbyPairingState_; }
    QVariantMap nearbyPairingInfo() const { return nearbyPairingInfo_; }
    QString nearbyPairingCode() const { return nearbyPin_; }
    void useNearbyPairing(std::function<QString()> displayName,
                          std::function<QVariantMap(const QString &)> peer,
                          std::function<bool(const QString &, const QString &, const QString &, const QString &)> send);
    void receiveNearbyPairing(const QString &peerId, const QString &name,
                              const QString &url, const QString &invite);
    void nearbyPairingDelivered(const QString &peerId, bool ok);
    // Native device-session code only. Call enrollment after explicit local
    // opt-in, using the installation's LAN TLS certificate fingerprint.
    bool registerLanIdentity(const QByteArray &fingerprint);
    bool hasVerifiedLanIdentity(const QByteArray &fingerprint) const;
    QString verifiedLanPeer(const QByteArray &localFingerprint,
                            const QByteArray &authenticatedPeerFingerprint) const;
    QVariantList pendingPairings() const { return pendingPairings_; }
    QVariantList messages() const;
    bool accountReplySupported() const { return authenticated() && accountReplySupported_; }
    bool messageMutationSupported() const { return authenticated() && messageMutationSupported_; }
    QString selectedAccount() const { return selectedAccount_; }
    QVariantMap contactDetails() const { return contactDetails_; }

    Q_INVOKABLE bool configure(const QString &url);
    Q_INVOKABLE bool createAccount(const QString &name, const QString &deviceName);
    Q_INVOKABLE bool createAccount(const QString &name, const QString &deviceName, const QString &enrollmentKey);
    Q_INVOKABLE bool startPairing();
    Q_INVOKABLE bool startNearbyPairing(const QString &peerId);
    Q_INVOKABLE bool acceptNearbyPairing();
    Q_INVOKABLE bool verifyNearbyPairing(const QString &pin);
    Q_INVOKABLE void cancelNearbyPairing();
    Q_INVOKABLE bool signOutCurrentDevice();
    Q_INVOKABLE bool requestPairing(const QString &code, const QString &deviceName);
    Q_INVOKABLE bool approvePairing(const QString &requestId);
    Q_INVOKABLE bool lookup(const QString &accountId);
    Q_INVOKABLE bool setProfile(const QString &name, const QString &avatarDataUrl);
    Q_INVOKABLE bool setPreferredDevice(const QString &deviceId);
    Q_INVOKABLE bool revokeDevice(const QString &deviceId);
    Q_INVOKABLE bool selectAccount(const QString &accountId);
    Q_INVOKABLE bool sendText(const QString &accountId, const QString &text);
    Q_INVOKABLE bool sendReply(const QString &accountId, const QString &text, const QString &replyId);
    Q_INVOKABLE bool sendPayload(const QString &accountId, const QVariantMap &payload);
    Q_INVOKABLE bool sendToDevice(const QString &deviceId, const QVariantMap &payload);
    Q_INVOKABLE bool retry(const QString &messageId);
    Q_INVOKABLE bool setMessagePinnedHere(const QString &id, bool pinned);
    Q_INVOKABLE bool hideMessageHere(const QString &id);
    Q_INVOKABLE bool editMessageForEveryone(const QString &id, const QString &text);
    Q_INVOKABLE bool deleteMessageForEveryone(const QString &id);
    Q_INVOKABLE bool markRead(const QString &accountId);
    Q_INVOKABLE bool markMessageRead(const QString &accountId, const QString &messageId);
    Q_INVOKABLE bool markVisibleRead(const QString &accountId, const QStringList &ids);
    Q_INVOKABLE bool markAllChatsRead();
    Q_INVOKABLE QVariantMap receivedPayload(const QString &messageId) const;
    Q_INVOKABLE bool removeReceived(const QString &messageId);
    Q_INVOKABLE bool clearReceived(const QString &conversationAccountId);
    Q_INVOKABLE bool forgetReceivedFiles(const QString &peerId, const QStringList &ids);
    Q_INVOKABLE void setSyncEnabled(bool enabled);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void signOut();

signals:
    void changed();
    void receivedMessage(const QVariantMap &message);
    void receivedMessageRead(const QString &fromAccount, const QString &messageId);
    void deliveryFailed(const QString &messageId, const QString &reason);
    void messageDeleteFinished(const QString &id, bool ok);

private:
    friend class TaskStore;
    struct Response {
        int status = 0;
        QJsonObject data;
        bool ok() const { return status >= 200 && status < 300; }
    };
    using Callback = std::function<void(const Response &)>;
    void post(const QString &operation, const QJsonObject &payload, bool authorized, Callback done);
    bool action(const QString &operation, const QJsonObject &payload, bool authorized,
                std::function<void(const QJsonObject &)> success, const QString &successNotice = {},
                std::function<void()> failure = {});
    bool reject(const QString &message);
    void applyCredential(const QJsonObject &response);
    void pollClaim();
    void clearNearbyPairing();
    void pollRoster();
    void pollContacts();
    void pollSync();
    void flushReadAcks();
    bool markReadRows(const QString &accountId, const QStringList &ids, bool allAccounts, bool allMessages);
    void applyReadReceipts(const QJsonArray &receipts);
    void flushOutgoing();
    void acceptMessage(const QJsonObject &message);
    bool setMessageViewFlag(const QString &id, const QString &key, bool value);
    bool sendMessageMutation(const QString &id, bool deleting, const QString &text);
    bool applyMessageMutation(const QJsonObject &mutation);
    void applyReceipt(const QJsonObject &receipt);
    bool stageOutgoing(const QString &account, const QString &target, const QString &kind,
                       const QString &body, const QString &filename = {}, const QString &replyId = {});
    bool stagePayload(const QString &account, const QString &target, const QVariantMap &payload);
    void applyRoster(const QJsonObject &response);
    bool applyContact(const QString &account, const QJsonObject &response);
    bool loadInstall();
    bool saveInstall() const;
    void loadJournal();
    bool saveJournal() const;
    QString journalDirectory() const;
    QString bodyPath(const QString &key) const;
    QString keyFor(const QString &id, const QString &from, const QString &direction) const;
    QString accountFor(const QJsonObject &row) const;
    QString findMessage(const QString &id, const QString &direction) const;
    QVariantMap visibleRow(const QJsonObject &row) const;
    void resetSession();
    static bool validId(const QString &id);
    static bool validCredential(const QString &secret);
    static QString normalizedName(const QString &name);
    static QString safeAvatar(const QString &data);
    static QUrl normalizedService(const QString &url);
    static QString errorText(const Response &response);
    static qint64 now();
    static qint64 timestamp(const QJsonValue &value);

    QString root_;
    QString deviceType_;
    QString version_;
    QUrl service_;
    QString accountId_, deviceId_, token_;
    QString name_, avatar_, preferredDevice_, selectedAccount_, status_;
    QString pairCode_, claimId_, claimSecret_;
    std::function<QString()> nearbyDisplayName_;
    std::function<QVariantMap(const QString &)> nearbyPeer_;
    std::function<bool(const QString &, const QString &, const QString &, const QString &)> sendNearbyInvite_;
    QString nearbyPairingState_, nearbyInvite_, nearbyPin_;
    QVariantMap nearbyPairingInfo_;
    qint64 nearbyExpires_ = 0;
    bool claimNearby_ = false;
    qint64 pairCodeExpires_ = 0, claimExpires_ = 0;
    QVariantList devices_, pendingPairings_;
    QHash<QString, QByteArray> lanIdentityPins_;
    QElapsedTimer lanRosterAge_;
    qint64 rosterRevision_ = -1;
    bool lanIdentityRegistrationActive_ = false;
    QVariantMap contactDetails_;
    QHash<QString, QJsonObject> contacts_, journal_;
    QSet<QString> activeReadAcks_;
    QNetworkAccessManager network_;
    QTimer pulse_;
    qint64 lastRoster_ = 0, lastContacts_ = 0, nextUploadAt_ = 0;
    int uploadBackoff_ = 1;
    unsigned generation_ = 0;
    bool messageMutationSupported_ = false, accountReplySupported_ = false;
    bool enabled_ = true, journalUsable_ = true, busy_ = false, reachable_ = false, revoked_ = false, rosterActive_ = false,
        contactActive_ = false, syncActive_ = false, claimActive_ = false, uploadActive_ = false;
};
