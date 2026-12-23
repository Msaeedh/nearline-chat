#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <memory>
#include <functional>

#include "transportsecurity.h"
#include "diagnostics.h"
#include "devicelockstate.h"
#include "../release-dev/device_session_policy.h"

class LocalPairing;
class PeerHub;
class QSslSocket;

// A linked-device session shares the authenticated Nearby listener. All
// interactive capabilities still require explicit local configuration.
class DeviceSessionWire final : public QObject {
    Q_OBJECT
public:
    enum class Failure : int {
        None = 0, NotReady = int(NearlineDiagnostics::Code::LinkedDeviceNotAccepting), NotReachable = int(NearlineDiagnostics::Code::SessionNotReachable), UpdateBoth = int(NearlineDiagnostics::Code::SessionUpdateBoth), Identity = int(NearlineDiagnostics::Code::SessionIdentity), Socket = int(NearlineDiagnostics::Code::SessionSocket),
        RemoteUnavailable = int(NearlineDiagnostics::Code::SessionRemoteUnavailable), Busy = int(NearlineDiagnostics::Code::SessionBusy), ClosedBeforeApproval = int(NearlineDiagnostics::Code::SessionClosedBeforeApproval), ClosedAfterApproval = int(NearlineDiagnostics::Code::SessionClosedAfterApproval),
        TimedOut = int(NearlineDiagnostics::Code::SessionTimedOut), Declined = int(NearlineDiagnostics::Code::SessionDeclined), Backgrounded = int(NearlineDiagnostics::Code::SessionBackgrounded), Protocol = int(NearlineDiagnostics::Code::SessionProtocol), Tls = int(NearlineDiagnostics::Code::SessionTls),
        Send = int(NearlineDiagnostics::Code::SessionSend), CapabilityUnavailable = int(NearlineDiagnostics::Code::SessionCapabilityUnavailable), LockPermission = int(NearlineDiagnostics::Code::SessionLockPermission), NoExtendedDisplay = int(NearlineDiagnostics::Code::SessionNoExtendedDisplay),
        PairingRemoved = int(NearlineDiagnostics::Code::SessionPairingRemoved), PermissionNotConfigured = int(NearlineDiagnostics::Code::SessionPermissionNotConfigured), PermissionDisabled = int(NearlineDiagnostics::Code::SessionPermissionDisabled),
        PlatformPermission = int(NearlineDiagnostics::Code::SessionPlatformPermission), DisplaySelectionRequired = int(NearlineDiagnostics::Code::SessionDisplaySelectionRequired), SystemMicOutputRequired = int(NearlineDiagnostics::Code::SystemMicOutputRequired),
        WindowsPlaybackNeedsUnlockedPc = int(NearlineDiagnostics::Code::WindowsPlaybackNeedsUnlockedPc), WindowsPlaybackNoOutput = int(NearlineDiagnostics::Code::WindowsPlaybackNoOutput), WindowsPlaybackCaptureFailed = int(NearlineDiagnostics::Code::WindowsPlaybackCaptureFailed),
        AndroidPlaybackPermission = int(NearlineDiagnostics::Code::AndroidPlaybackPermission), SharedAudioOutputConflict = int(NearlineDiagnostics::Code::SharedAudioOutputConflict)
    };
    explicit DeviceSessionWire(LocalPairing *pairing, PeerHub *hub, bool incomingEndpoint = false, QObject *parent = nullptr);
    ~DeviceSessionWire() override;
    bool listenForOffers();
    void setAudioLanes(DeviceSessionWire *playback, DeviceSessionWire *microphone) {
        playbackLane_ = playback; microphoneLane_ = microphone;
    }
    void setStorageLane(DeviceSessionWire *storage) { storageLane_ = storage; }
    bool listening() const { return listening_; }
    void stopListening();
    void setLockStateProvider(std::function<NearlineDeviceLock::State()> provider) { lockState_ = std::move(provider); }
    // One-shot submission uses its own wire instance; it cannot start or alter
    // an interactive session. The handler must enforce the destination grant.
    using ScheduleReceiver = std::function<QJsonObject(const QByteArray &, const QJsonObject &)>;
    void setScheduleReceiver(ScheduleReceiver receiver) { scheduleReceiver_ = std::move(receiver); }
    bool submitSchedule(const QString &id, const QByteArray &peerPin, const QJsonObject &plan);
    bool connectToDevice(const QString &id, const QByteArray &peerPin, quint32 caps);
    bool probeLockState(const QString &id, const QByteArray &peerPin);
    Failure failure() const { return failure_; }
    bool incoming() const { return incoming_; }
    quint32 finishedCapabilities() const { return finishedCapabilities_; }
    void endVoluntarily();
    void refuse(Failure failure);
    bool approveLocally(quint32 capabilities);
    bool sendInput(quint32 capability, const QJsonObject &arguments);
    bool sendWakeSetup(const QJsonObject &endpoint);
    QHostAddress localEndpoint() const;
    QHostAddress peerEndpoint() const;
    QByteArray peerFingerprint() const { return peerPin_; }
    bool sendLockResult(bool confirmed);
    bool sendShutdownRequest();
    bool sendShutdownResult(bool submitted);
    bool sendStorageRequest(const QJsonObject &request);
    bool sendStorageReply(const QJsonObject &reply);
    void noteStorageProgress();
    bool sendClipboardText(const QString &text);
    bool sendPlayback(const QByteArray &pcm, int rate, int channels);
    bool sendSystemMic(const QByteArray &pcm);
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
    void systemMicReceived(const QByteArray &pcm);
    void frameReceived(const QByteArray &jpeg);
    void wakeSetupReceived(const QJsonObject &endpoint);
    void lockResultReceived(bool confirmed);
    void shutdownRequestReceived();
    void shutdownResultReceived(bool submitted);
    void lockStateReceived(NearlineDeviceLock::State state);
    void lockProbeFinished();
    void scheduleReply(const QByteArray &verifiedTarget, const QJsonObject &receipt);
    void scheduleSubmissionFinished();
    void sessionStopped();
private:
    using Policy = NearlineDeviceSession::Policy;
    static constexpr int maxControl = 64 * 1024;
    static constexpr int maxMedia = 2 * 1024 * 1024;
    enum Phase { WaitingTls, AwaitOffer, AwaitApproval, AwaitAnswer, Active, ProbeDone, Idle };
    bool connectImpl(const QString &, const QByteArray &, quint32, bool probe, const QJsonObject &plan = {});
    void acceptNearby(const QString &, QSslSocket *, const QJsonObject &);
    void acceptOffer(const QString &, QSslSocket *, const QJsonObject &);
    void finish(Failure failure, bool graceful = false);
    static bool writeControl(QSslSocket *, const QJsonObject &);
    bool attachSocket(QSslSocket *, bool incoming);
    void onEncrypted();
    void onReadable();
    bool consume(char kind, const QByteArray &payload);
    bool samePeer() const;
    bool sendRecord(char kind, const QByteArray &payload);
    bool sendControl(const QJsonObject &object);
    static bool validCaps(quint32);
    LocalPairing *pairing_;
    PeerHub *hub_;
    const bool incomingEndpoint_;
    bool listening_ = false;
    Failure failure_ = Failure::None;
    std::function<NearlineDeviceLock::State()> lockState_;
    ScheduleReceiver scheduleReceiver_;
    QJsonObject outgoingSchedule_;
    QPointer<DeviceSessionWire> playbackLane_, microphoneLane_, storageLane_;
    QPointer<QSslSocket> socket_;
    QTimer watchdog_;
    QByteArray pending_, peerPin_, ownPin_;
    QString peerId_;
    QElapsedTimer micRate_;
    int micFramesPerSecond_ = 0;
    std::unique_ptr<Policy> policy_;
    Policy::Identity identity_{};
    QElapsedTimer inputRate_;
    int inputsPerSecond_ = 0;
    Phase phase_ = Idle;
    quint32 finishedCapabilities_ = 0;
    bool incoming_ = false, lockProbe_ = false;
    bool shutdownResultHandled_ = false;
    quint32 offered_ = 0, granted_ = 0;
    quint64 sequence_ = 0;
    QElapsedTimer phaseAge_;
    QElapsedTimer sessionAge_;
};
