#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

#include "transportsecurity.h"

class QSslSocket;
class PeerHub;

// User-verified certificate pairing on a trusted local network. Discovery
// advertises connection candidates; it does not authorize them.
class LocalPairing final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString code READ code NOTIFY changed)
    Q_PROPERTY(QString peerName READ peerName NOTIFY changed)
    Q_PROPERTY(QVariantList candidates READ candidates NOTIFY candidatesChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QVariantList knownDevices READ knownDevices NOTIFY changed)
    Q_PROPERTY(QVariantList unpairedDevices READ unpairedDevices NOTIFY changed)
public:
    explicit LocalPairing(QObject *parent = nullptr);
#ifdef NEARLINE_PAIRING_SMOKE
    void shortenPhoneApprovalTimeoutForTest() { testShortApprovalTimeout_ = true; }
#endif
    ~LocalPairing() override;
    void setSelf(const QString &id, const QString &displayName, const QString &platform);
    void setRoutes(const QVariantList &routes);
    QString verifiedPeer(const QByteArray &certificatePin) const;
    QString localDeviceType() const { return selfType_; }
    QVariantList devices() const;
    QVariantList knownDevices() const;
    QVariantList unpairedDevices() const;
    QString rememberedPeer(const QByteArray &certificatePin) const;
    Q_INVOKABLE bool setPairingNickname(const QString &name);
    Q_INVOKABLE bool setDeviceNickname(const QString &peerId, const QString &name);
    Q_INVOKABLE bool setDeviceDisabled(const QString &peerId, bool disabled);
    Q_INVOKABLE int pairingTemplate() const;
    Q_INVOKABLE bool savePairingTemplate(int permissions);
    QVariantList candidates() const;
    QString state() const { return state_; }
    QString message() const { return message_; }
    QString code() const { return visibleCode_; }
    QString peerName() const { return peerName_; }
    bool phoneReady() const { return phase_ == Phase::Ready; }
    void useNearby(PeerHub *hub);

    Q_INVOKABLE bool enablePhonePairing();
    Q_INVOKABLE bool begin(const QString &peerId);
    Q_INVOKABLE bool confirm(const QString &sixDigits, int permissions);
    Q_INVOKABLE bool approvePhone(int permissions);
    int pairingPermissions(const QString &id) const;
    QByteArray pairingScope(const QString &id) const;
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool unpair(const QString &peerId);
    Q_INVOKABLE bool forget(const QString &peerId);

signals:
    void changed();
    void candidatesChanged();
    void linkEstablished(const QString &deviceId);

private:
    struct Route { QString id, name, type, address; QByteArray pin; quint16 port = 0; };
    struct Pair { QString name, type; QByteArray pin; QString suffix; int permissions = -1; bool pending = false; QByteArray scope; QString nickname; bool disabled = false; };
    struct Unpaired { QString name, type, suffix, nickname; };
    enum class Phase { Idle, Ready, Tls, Hello, Commit, PcReveal, PhoneReveal, Enter,
                       Show, PhoneApprove, Done, Receipt };
    static QString normalizedType(const QString &platform);
    static QString label(const QString &name, const QString &type, const QString &suffix);
    static QString freeSuffix(const QString &id, const QHash<QString, Pair> &rows);
    static bool validId(const QString &id);
    void acceptNearby(const QString &id, QSslSocket *socket, const QJsonObject &hello);
    QString error(int number, const QString &message) const;
    void attach(QSslSocket *socket, bool incoming);
    void encrypted();
    void read();
    bool consume(const QJsonObject &message);
    bool send(const QJsonObject &message);
    bool matchIncoming(const QString &id, const QString &name) const;
    QByteArray commitment(const QByteArray &nonce, bool pc) const;
    QString shortCode() const;
    void transition(Phase phase, const QString &state, const QString &message);
    void clear(const QString &message, bool paired = false, bool graceful = false);
    bool remember();
    bool persist(const QHash<QString, Pair> &rows, const QHash<QString, Unpaired> *archive = nullptr) const;
    void load();
    QString diskPath() const;

    QPointer<PeerHub> hub_;
    QPointer<QSslSocket> socket_;
    QTimer watchdog_;
    QElapsedTimer age_;
    QHash<QString, Route> routes_;
    QHash<QString, Pair> pairs_;
    QHash<QString, Unpaired> unpaired_;
    QString selfId_, selfName_, selfType_, peerId_, peerName_;
    QString state_ = QStringLiteral("idle");
    QString message_, visibleCode_, expectedCode_, pairingNickname_;
    QByteArray ownPin_, peerPin_, nonce_, peerNonce_, peerCommit_, buffer_;
    Phase phase_ = Phase::Idle;
    bool incoming_ = false;
    int attempts_ = 0;
#ifdef NEARLINE_PAIRING_SMOKE
    bool testShortApprovalTimeout_ = false;
#endif
    int pendingPermissions_ = -1;
    bool savedDuringHandshake_ = false;
};
