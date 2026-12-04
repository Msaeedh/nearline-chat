#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

class RelayClient final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY displayNameChanged)
    Q_PROPERTY(QVariantList peers READ peers NOTIFY peersChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString selectedPeerId READ selectedPeerId NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString selectedPeerName READ selectedPeerName NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)

public:
    explicit RelayClient(QObject *parent = nullptr);
    explicit RelayClient(bool allowLoopbackHttp, QObject *parent = nullptr);

    QString displayName() const { return name_; }
    void setDisplayName(const QString &name);
    QVariantList peers() const;
    QVariantList messages() const;
    QString selectedPeerId() const { return selected_; }
    QString selectedPeerName() const;
    QString statusText() const;
    QString state() const { return state_; }
    Q_INVOKABLE bool deviceHosted() const;
    // Native voice transport uses the same validated relay and member proof.
    // These are intentionally not Qt properties, slots, or QML invokables.
    QUrl voiceEndpoint() const;
    QJsonObject voiceCredentials() const;


    Q_INVOKABLE bool connectToRelay(const QUrl &url, const QString &room, const QString &token,
                                    const QString &name);
    Q_INVOKABLE void disconnectRelay();
    Q_INVOKABLE void selectPeer(const QString &id);
    Q_INVOKABLE bool send(const QString &message);
    Q_INVOKABLE bool sendPayload(const QVariantMap &payload);
    Q_INVOKABLE void refresh();

signals:
    void displayNameChanged();
    void peersChanged();
    void messagesChanged();
    void selectedPeerChanged();
    void statusTextChanged();
    void stateChanged();
    void incomingMessage(const QString &senderName, const QString &kind);
    void memberPresenceChanged(const QString &personName, bool online);
    void incomingCall(const QString &peerName);
    void groupCallStarted();

private:
    struct Peer {
        QString name;
        bool online = false;
        bool fileChunks = false;
        QVariantList messages;
    };

    struct IncomingFile {
        QString sender, id, name;
        QByteArray data;
        int bytes = 0, total = 0, next = 0;
        QElapsedTimer age;
    };

    bool enqueue(QJsonObject message);
    QJsonObject nextWireItem() const;
    void receiveFilePart(const QString &sender, const QJsonObject &item);
    void record(const QString &peerId, const QJsonObject &message, bool outgoing);
    void completeSend(const QString &id, bool accepted);
    void applyState(const QString &state, const QString &notice = {});
    void clearPresence();
    void clearRequest();
    void startSync();
    void finishSync(QNetworkReply *reply);
    bool applyResponse(const QJsonObject &response, const QString &sentId);
    void retry(const QString &notice);
    void trimHistories();

    const bool allowLoopbackHttp_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer poll_;
    QTimer deadline_;
    QUrl endpoint_;
    QString room_;
    QString token_;
    QString id_;
    QString key_;
    QString name_ = QStringLiteral("Nearby user");
    QString selected_;
    QString state_ = QStringLiteral("disconnected");
    QString notice_;
    QHash<QString, Peer> peers_;
    QList<QJsonObject> outbox_;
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
};
