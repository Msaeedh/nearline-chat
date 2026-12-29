#pragma once

#include <QObject>
#include <QHash>
#include <QSet>
#include <QVariantMap>
#include <QAudioSink>
#include <QAudioSource>
#include <QMediaDevices>
#include <QIODevice>
#include <QThread>
#include <QTemporaryFile>
#include <QFile>
#include <QProcess>
#include <QUrl>
#include "linkedstoragehost.h"
#include "playbackcapture_windows.h"
#include "playbackjitter.h"
#include <QString>
#include <QTimer>
#include <QVariantList>
#include "devicecontrol_windows.h"
#include "devicesessionwire.h"

class PeerHub;
class QTemporaryDir;

class DeviceCompanion final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(bool requestedStorage READ requestedStorage NOTIFY changed)
    Q_PROPERTY(bool explorerLabAvailable READ explorerLabAvailable CONSTANT)
    Q_PROPERTY(DeviceCompanion *deviceStorageLane READ deviceStorageLane CONSTANT)
    Q_PROPERTY(bool servingRemoteTool READ servingRemoteTool NOTIFY changed)
    Q_PROPERTY(QString sessionDeviceId READ sessionDeviceId NOTIFY changed)
    Q_PROPERTY(QVariantList storageRows READ storageRows NOTIFY changed)
    Q_PROPERTY(bool storageListingPartial READ storageListingPartial NOTIFY changed)
    Q_PROPERTY(QString storageLocation READ storageLocation NOTIFY changed)
    Q_PROPERTY(bool storageBusy READ storageBusy NOTIFY changed)
    Q_PROPERTY(QVariantMap storageTransfer READ storageTransfer NOTIFY changed)
    Q_PROPERTY(bool nativeStorageDrag READ nativeStorageDrag CONSTANT)
    Q_PROPERTY(QString storageDragName READ storageDragName NOTIFY changed)
    Q_PROPERTY(bool storageCanGoBack READ storageCanGoBack NOTIFY changed)
    Q_PROPERTY(bool storageVolumeList READ storageVolumeList NOTIFY changed)
    Q_PROPERTY(bool storageRenameAvailable READ storageRenameAvailable NOTIFY changed)
    Q_PROPERTY(bool storageComparisonAvailable READ storageComparisonAvailable NOTIFY changed)
    Q_PROPERTY(QVariantList storageComparisonRows READ storageComparisonRows NOTIFY storageComparisonChanged)
    Q_PROPERTY(QString storageComparisonState READ storageComparisonState NOTIFY storageComparisonChanged)
    Q_PROPERTY(bool requestedClipboard READ requestedClipboard NOTIFY changed)
    Q_PROPERTY(bool clipboardEnabled READ clipboardEnabled WRITE setClipboardEnabled NOTIFY changed)
    Q_PROPERTY(bool requestedAudio READ requestedAudio NOTIFY changed)
    Q_PROPERTY(QString playbackState READ playbackState NOTIFY changed)
    Q_PROPERTY(QString playbackMessage READ playbackMessage NOTIFY changed)
    Q_PROPERTY(QVariantList windowsPlaybackDevices READ windowsPlaybackOutputs NOTIFY systemMicOutputsChanged)
    Q_PROPERTY(QString playbackPeer READ playbackPeer NOTIFY changed)
    Q_PROPERTY(QString microphonePeer READ microphonePeer NOTIFY changed)
    Q_PROPERTY(QString microphoneState READ microphoneState NOTIFY changed)
    Q_PROPERTY(QString microphoneMessage READ microphoneMessage NOTIFY changed)
    Q_PROPERTY(QVariantList systemMicOutputs READ systemMicOutputs NOTIFY systemMicOutputsChanged)
    Q_PROPERTY(bool requestedLock READ requestedLock NOTIFY changed)
    Q_PROPERTY(bool androidLockAllowed READ androidLockAllowed NOTIFY changed)
    Q_PROPERTY(bool requestedPointer READ requestedPointer NOTIFY changed)
    Q_PROPERTY(bool requestedControl READ requestedControl NOTIFY changed)
    Q_PROPERTY(bool androidInputEnabled READ androidInputEnabled NOTIFY changed)
    Q_PROPERTY(bool androidTarget READ androidTarget NOTIFY changed)
    Q_PROPERTY(bool requestedExtendedDisplay READ requestedExtendedDisplay NOTIFY changed)
    Q_PROPERTY(QVariantList extendedDisplays READ extendedDisplays NOTIFY changed)
    Q_PROPERTY(bool controlling READ controlling NOTIFY changed)
    Q_PROPERTY(QString imageUrl READ imageUrl NOTIFY frameChanged)
public:
    DeviceCompanion(LocalPairing *, PeerHub *, QObject * = nullptr);
    ~DeviceCompanion() override;
    bool supported() const;
    void setScheduleReceiver(DeviceSessionWire::ScheduleReceiver receiver) { wire_.setScheduleReceiver(std::move(receiver)); }
    bool requestedStorage() const { return requested_ == Policy::Storage; }
    DeviceCompanion *deviceStorageLane() const { return storageLane_.get(); }
    bool servingRemoteTool() const { return incomingTrustedSession_ && state_ != "idle"; }
    QString sessionDeviceId() const { return requestedDevice_; }
    QVariantList storageRows() const { return storageRows_; }
    bool storageListingPartial() const { return storageListingPartial_; }
    QString storageLocation() const { return storageLocation_; }
    bool storageBusy() const { return storageDragging_ || !storageAction_.isEmpty(); }
    bool storageCanGoBack() const { return storageCanGoBack_; }
    Q_INVOKABLE bool requestStorage(const QString &id);
    bool explorerLabAvailable() const;
    Q_INVOKABLE bool mountExplorerLab(const QString &id);
    bool storageVolumeList() const { return storageVolumeList_; }
    Q_INVOKABLE void storageRefresh();
    Q_INVOKABLE void storageEnter(const QString &name);
    Q_INVOKABLE void storageBack();
    Q_INVOKABLE void storageDownload(const QString &name);
    QString storageDragName() const;
    bool nativeStorageDrag() const;
    Q_INVOKABLE void startNativeStorageDrag(const QString &name);
    Q_INVOKABLE bool prepareStorageDrag(const QString &name);
    Q_INVOKABLE void startStorageDrag();
    Q_INVOKABLE void discardStorageDrag();
    Q_INVOKABLE bool storageUpload(const QUrl &source);
    Q_INVOKABLE bool storageUploadBatch(const QVariantList &sources);
    QVariantMap storageTransfer() const;
    Q_INVOKABLE void retryStorageTransfer();
    Q_INVOKABLE void storageCreateFolder(const QString &name);
    Q_INVOKABLE void storageRemove(const QString &name);
    bool storageRenameAvailable() const { return storageListingReady_ && storageRenameAvailable_; }
    Q_INVOKABLE bool storageRename(const QString &name, const QString &target);
    bool storageComparisonAvailable() const {
        return state_ == "storageBrowsing" && !storageBusy() && storageListingReady_ && !storageVolumeList_;
    }
    QVariantList storageComparisonRows() const { return storageComparisonRows_; }
    QString storageComparisonState() const { return storageComparisonState_; }
    Q_INVOKABLE void pickAndroidStorageComparisonFolder();
    Q_INVOKABLE void compareStorageFolder(const QUrl &folder);
    Q_INVOKABLE void clearStorageComparison();
    bool listening() const { return wire_.listening(); }
    QString state() const { return state_; }
    QString message() const { return message_; }
    QVariantList devices() const;
    bool requestedClipboard() const { return (requested_ & Policy::Clipboard) != 0; }
    bool clipboardEnabled() const { return clipboardEnabled_; }
    static NearlineDeviceLock::State localLockState();
    void setClipboardEnabled(bool value);
    bool requestedAudio() const { return requested_ == Policy::Audio; }
    bool requestedLock() const { return requested_ == Policy::Lock; }
    bool requestedPointer() const { return (requested_ & Policy::Pointer) != 0; }
    bool requestedControl() const { return (requested_ & Policy::Control) != 0; }
    bool androidInputEnabled() const { return androidInputEnabled_; }
    bool androidTarget() const { return androidTarget_; }
    bool controlling() const { return state_ == "viewing" && (granted_ & Policy::Control); }
    QString imageUrl() const { return imageUrl_; }
    bool requestedExtendedDisplay() const { return requested_ == Policy::ExtendedDisplay; }
    QVariantList extendedDisplays() const { return extendedDisplayOptions_; }
    Q_INVOKABLE bool requestExtendedDisplay(const QString &id);
    Q_INVOKABLE void approveExtendedDisplay(const QString &token);
    Q_INVOKABLE bool enableIncoming();
    Q_INVOKABLE int pairingCapabilityMask() const;
    Q_INVOKABLE int accessPermissions(const QString &id) const;
    Q_INVOKABLE bool setAccessPermissions(const QString &id, int permissions);
    Q_INVOKABLE QVariantList availableExtendedDisplays() const;
    Q_INVOKABLE QString accessDisplay(const QString &id) const;
    Q_INVOKABLE bool setAccessDisplay(const QString &id, const QString &token);
    Q_INVOKABLE bool requestAudio(const QString &id);
    QString playbackState() const;
    QString playbackMessage() const;
    QString playbackPeer() const;
    QString microphonePeer() const;
    Q_INVOKABLE QVariantList windowsPlaybackOutputs() const;
    Q_INVOKABLE QString accessPlaybackOutput(const QString &id) const;
    Q_INVOKABLE bool setAccessPlaybackOutput(const QString &id, const QString &token);
    Q_INVOKABLE void refreshSystemMicOutputs() { emit systemMicOutputsChanged(); }
    QString microphoneState() const;
    QString microphoneMessage() const;
    Q_INVOKABLE void stopPlayback();
    Q_INVOKABLE void stopMicrophone();
    Q_INVOKABLE bool requestSystemMic(const QString &id);
    QVariantList systemMicOutputs() const;
    Q_INVOKABLE QString accessSystemMicOutput(const QString &id) const;
    Q_INVOKABLE bool setAccessSystemMicOutput(const QString &id, const QString &token);
    Q_INVOKABLE void openSystemSoundSettings();
    Q_INVOKABLE bool requestLock(const QString &id);
    Q_INVOKABLE bool requestShutdown(const QString &id);
    Q_INVOKABLE void watchLockStatus(bool watch);
    Q_INVOKABLE void setAndroidLockPermission(bool enable);
    bool androidLockAllowed() const { return androidLockAllowed_; }
    Q_INVOKABLE bool startTouchpad(const QString &id);
    Q_INVOKABLE bool touchpadMove(int dx, int dy);
    Q_INVOKABLE bool touchpadClick(bool right);
    Q_INVOKABLE bool touchpadScroll(int steps);
    Q_INVOKABLE bool touchpadButton(bool down);
    Q_INVOKABLE bool touchpadGesture(int action);
    Q_INVOKABLE bool touchpadText(const QString &text);
    Q_INVOKABLE bool touchpadEditingKey(bool enter);
    Q_INVOKABLE void setViewerLandscape(bool enabled);
    Q_INVOKABLE bool startViewing(const QString &id, bool requestControl);
    Q_INVOKABLE void approve(bool control);
    Q_INVOKABLE void openAndroidInputSettings();
    Q_INVOKABLE void chooseAndroidInputApp();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void disable();
    Q_INVOKABLE bool tap(double x, double y);
    Q_INVOKABLE bool key(int code);
    Q_INVOKABLE bool androidNavigate(int action);
    Q_INVOKABLE bool androidSwipe(double x1, double y1, double x2, double y2);
    Q_INVOKABLE bool typeText(const QString &text);
signals:
    void changed();
    void frameChanged();
    void systemMicOutputsChanged();
    void storageComparisonChanged();
private:
    enum class Lane { Tools, Playback, Microphone, Storage };
    DeviceCompanion(LocalPairing *, PeerHub *, Lane lane, QObject *parent);
    void updateToolTick();
    void refreshIncomingListener();
    void refreshAndroidInputState();
    using Policy = NearlineDeviceSession::Policy;
    QString accessKey(const QString &id) const;
    void refreshTrustedAccess();
    bool startSession(const QString &id, quint32 caps);
    void receive(quint32 cap, const QJsonObject &args);
    bool sendTouchpad(const QJsonObject &args);
    void tick();
    void audioTick();
    void beginStorageHost(qint64 android = 0);
    void startExplorerWorker();
    void explorerWorkerRequest();
    void stopExplorerWorker();
    void serveStorage(const QJsonObject &request);
    void receiveStorage(const QJsonObject &response);
    bool sendStorage(const QString &action, const QJsonObject &args = {});
    void nextUpload();
    void resetStorage();
    void pollStorageComparisonFolder(quint64 token);
    void finishStorageComparison(quint64 token, const QVariantList &local, bool partial, bool available);
    void playAudio(const QByteArray &pcm, int rate, int channels);
    void drainPlayback();
    bool startSystemMicCable(const QString &peer);
    void startSystemMicCapture();
    void tickSystemMic();
    void playSystemMic(const QByteArray &pcm);
    void drainSystemMic();
    void failSystemMic(NearlineDiagnostics::Code code, const QString &message);
    void resetSystemMic();
    void setState(const QString &state, const QString &message);
    QVariantMap statusRoute(const QString &id) const;
    NearlineDeviceLock::State remoteLockState(const QString &id, const QVariantMap &route) const;
    void pollLockStates();
    void rememberLockState(const QString &id, const QVariantMap &route, NearlineDeviceLock::State state);
    LocalPairing *pairing_;
    PeerHub *peerHub_;
    const Lane lane_;
    DeviceSessionWire wire_, lockProbeWire_;
    std::unique_ptr<DeviceCompanion> playbackLane_, microphoneLane_, storageLane_;
    struct LockRecord {
        QVariantMap route;
        NearlineDeviceLock::State state = NearlineDeviceLock::State::Unknown;
        QElapsedTimer age;
    };
    QHash<QString, LockRecord> lockRecords_;
    QElapsedTimer lockPollAge_;
    QString lockProbeId_;
    QVariantMap lockProbeRoute_;
    int lockPollIndex_ = 0;
    bool watchLockStatus_ = false, androidLockAllowed_ = false;
    NearlineDeviceSession::WindowsDeviceControl windows_;
    QTimer tick_, audioTimer_;
    Nearline::WindowsPlaybackCapture audioCapture_;
    std::unique_ptr<QAudioSink> audioSink_;
    QIODevice *audioOutput_ = nullptr;
    Nearline::PlaybackJitter playbackJitter_;
    QElapsedTimer playbackClock_;
    qint64 audioSession_ = 0;
#ifdef Q_OS_ANDROID
    qint64 playbackListeningSession_ = 0;
    void stopPlaybackListening();
#endif
    QMediaDevices micDevices_;
    std::unique_ptr<QAudioSource> systemMicSource_;
    QIODevice *systemMicInput_ = nullptr;
    QByteArray systemMicPartial_;
    bool systemMicNative_ = false;
    QByteArray systemMicEndpoint_;
    QElapsedTimer systemMicLastPacket_;
    quint64 systemMicConsentEpoch_ = 0;
    bool systemMicPermissionGranted_ = false;
    QString systemMicPendingPeer_;
    bool explorerRequested_ = false, explorerMounted_ = false;
    QString explorerDrive_;
    QProcess *explorerWorker_ = nullptr;
    QThread storageThread_;
    QObject *storageWorker_ = nullptr;
    std::shared_ptr<LinkedStorageHost> storageHost_;
    quint64 storageEpoch_ = 0;
    qint64 storageAndroidSession_ = 0, storageRemaining_ = 0;
    struct StorageBatch {
        QList<QUrl> remaining;
        QString location;
        int count = 0;
        int copied = 0;
    } storageBatch_;
    struct StorageTransfer {
        QString name;
        QString location;
        QUrl source;
        qint64 total = -1;
        qint64 bytes = 0;
        bool upload = false;
        bool retry = false;
        bool drag = false;
    } storageTransfer_;
    bool storageServing_ = false, storageCanGoBack_ = false, storageVolumeList_ = true;
    bool storageRenameAvailable_ = false;
    QString storageLocation_, storageAction_, storageDestination_, storageCompletion_;
    QVariantList storageRows_;
    bool storageListingPartial_ = false, storageListingReady_ = false, storageCompareAndroidPending_ = false;
    quint64 storageComparisonToken_ = 0;
    QElapsedTimer storageComparisonAge_;
    QVariantList storageComparisonRows_;
    QString storageComparisonState_;
    std::unique_ptr<QFile> storageUpload_;
    void beginStorageDownload(const QString &name, const QString &dir, bool forDrag);
    void clearStorageDrag();
#ifdef Q_OS_WIN
    struct NativeStorageDrag;
    std::shared_ptr<NativeStorageDrag> nativeDrag_;
    bool nativeDragCurrent(const NativeStorageDrag &drag) const;
    bool sendNativeDragRead(const QString &action, const QJsonObject &args);
    void receiveNativeDragRead(const QString &action, const QJsonObject &response);
#endif
    std::unique_ptr<QTemporaryFile> storageDownload_;
    std::shared_ptr<QTemporaryDir> storageDragDir_;
    QString storageDragFile_;
    bool storageDragging_ = false, storagePreparingDrag_ = false;
    int storageDragHandOffs_ = 0;
    quint64 storageDragGeneration_ = 0;
    QElapsedTimer storageAge_, storageRequestAge_;
    QElapsedTimer androidApprovalAge_, lockAge_, shutdownAge_;
    QString requestedDevice_;
    quint32 requested_ = 0, granted_ = 0;
    QSet<QString> trustedAccessKeys_;
    bool incomingTrustedSession_ = false;
    quint32 incomingTrustedPermissions_ = 0;
    bool wantsListener_ = false;
    bool androidInputEnabled_ = false, androidTarget_ = false, androidWantsControl_ = false;
    bool androidStarted_ = false;
    bool clipboardEnabled_ = false;
    qint64 androidSession_ = 0;
    QString state_ = QStringLiteral("idle");
    QString message_;
    QVariantList extendedDisplayOptions_;
    QString imageUrl_;
};
