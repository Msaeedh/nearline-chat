#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <memory>

#include "transportsecurity.h"
#include "devicelockstate.h"
#include "../release-dev/device_session_policy.h"

class LocalPairing;
class QSslSocket;

// One temporary peer session at a time. Never start the listener without a
// local opt-in. The only trusted party identity is the TLS certificate from
// the socket resolved against a fresh authenticated account roster.
class DeviceSessionWire final : public QObject {
    Q_OBJECT
public:
    explicit DeviceSessionWire(LocalPairing *account, QObject *parent = nullptr);
    ~DeviceSessionWire() override;
    bool listenForOffers();
    quint16 port() const { return server_.serverPort(); }
    void stopListening();
    bool connectToDevice(const QHostAddress &address, quint16 port, const QByteArray &peerPin, quint32 caps);
    bool probeLockState(const QHostAddress &address, quint16 port, const QByteArray &peerPin);
    bool sendLockState(NearlineDeviceLock::State state);
    bool approveLocally(quint32 capabilities);
    bool sendInput(quint32 capability, const QJsonObject &arguments);
    bool sendWakeSetup(const QJsonObject &endpoint);
    QHostAddress localEndpoint() const;
    QHostAddress peerEndpoint() const;
    QByteArray peerFingerprint() const { return peerPin_; }
    bool sendLockResult(bool confirmed);
    bool sendStorageRequest(const QJsonObject &request);
    bool sendStorageReply(const QJsonObject &reply);
    bool sendClipboardText(const QString &text);
    bool sendPlayback(const QByteArray &pcm, int rate, int channels);
    bool sendFrame(const QByteArray &jpeg);
    void stop();
signals:
    void incomingOffer(const QString &verifiedDeviceId, quint32 capabilities);
    void sessionStarted(quint32 granted, bool producing);
    void inputReceived(quint32 capability, const QJsonObject &arguments);
    void storageRequestReceived(const QJsonObject &request);
    void storageReplyReceived(const QJsonObject &reply);
    void clipboardTextReceived(const QString &text);
    void playbackReceived(const QByteArray &pcm, int rate, int channels);
    void frameReceived(const QByteArray &jpeg);
    void wakeSetupReceived(const QJsonObject &endpoint);
    void lockResultReceived(bool confirmed);
    void lockProbeRequested();
    void lockStateReceived(NearlineDeviceLock::State state);
    void lockProbeFinished();
    void sessionStopped();
private:
    using Policy = NearlineDeviceSession::Policy;
    static constexpr int maxControl = 64 * 1024;
    static constexpr int maxMedia = 2 * 1024 * 1024;
    enum Phase { WaitingTls, AwaitOffer, AwaitApproval, AwaitAnswer, Active, ProbeDone, Idle };
    bool connectImpl(const QHostAddress &, quint16, const QByteArray &, quint32, bool probe);
    bool attachSocket(QSslSocket *, bool incoming);
    void onEncrypted();
    void onReadable();
    bool consume(char kind, const QByteArray &payload);
    bool samePeer() const;
    bool sendRecord(char kind, const QByteArray &payload);
    bool sendControl(const QJsonObject &object);
    static bool validCaps(quint32);
    static bool onLan(const QHostAddress &remote, const QHostAddress &local = {});
    LocalPairing *pairing_;
    NearlineSecurity::BoundedTlsServer server_;
    QPointer<QSslSocket> socket_;
    QTimer watchdog_;
    QByteArray pending_, peerPin_, ownPin_;
    QString peerId_;
    std::unique_ptr<Policy> policy_;
    Policy::Identity identity_{};
    QElapsedTimer inputRate_;
    int inputsPerSecond_ = 0;
    Phase phase_ = Idle;
    bool incoming_ = false, lockProbe_ = false;
    quint32 offered_ = 0, granted_ = 0;
    quint64 sequence_ = 0;
    QElapsedTimer phaseAge_;
    QElapsedTimer sessionAge_;
};
