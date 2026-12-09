#pragma once

#include <QObject>
#include <QAudioSink>
#include <QIODevice>
#include <QThread>
#include <QTemporaryFile>
#include <QFile>
#include <QUrl>
#include "linkedstoragehost.h"
#include "playbackcapture_windows.h"
#include <QString>
#include <QTimer>
#include <QVariantList>
#include "devicecontrol_windows.h"
#include "devicesessionwire.h"

class PeerHub;

class DeviceCompanion final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(bool requestedStorage READ requestedStorage NOTIFY changed)
    Q_PROPERTY(QVariantList storageRows READ storageRows NOTIFY changed)
    Q_PROPERTY(QString storageLocation READ storageLocation NOTIFY changed)
    Q_PROPERTY(bool storageBusy READ storageBusy NOTIFY changed)
    Q_PROPERTY(bool storageCanGoBack READ storageCanGoBack NOTIFY changed)
    Q_PROPERTY(bool requestedClipboard READ requestedClipboard NOTIFY changed)
    Q_PROPERTY(bool clipboardEnabled READ clipboardEnabled WRITE setClipboardEnabled NOTIFY changed)
    Q_PROPERTY(bool requestedAudio READ requestedAudio NOTIFY changed)
    Q_PROPERTY(bool requestedWakeSetup READ requestedWakeSetup NOTIFY changed)
    Q_PROPERTY(bool requestedLock READ requestedLock NOTIFY changed)
    Q_PROPERTY(bool requestedPointer READ requestedPointer NOTIFY changed)
    Q_PROPERTY(bool requestedControl READ requestedControl NOTIFY changed)
    Q_PROPERTY(bool androidInputEnabled READ androidInputEnabled NOTIFY changed)
    Q_PROPERTY(bool androidTarget READ androidTarget NOTIFY changed)
    Q_PROPERTY(bool controlling READ controlling NOTIFY changed)
    Q_PROPERTY(QString imageUrl READ imageUrl NOTIFY frameChanged)
public:
    DeviceCompanion(AccountClient *, PeerHub *, QObject * = nullptr);
    ~DeviceCompanion() override;
    bool supported() const;
    bool requestedStorage() const { return requested_ == Policy::Storage; }
    QVariantList storageRows() const { return storageRows_; }
    QString storageLocation() const { return storageLocation_; }
    bool storageBusy() const { return !storageAction_.isEmpty(); }
    bool storageCanGoBack() const { return storageCanGoBack_; }
    Q_INVOKABLE bool requestStorage(const QString &id);
    Q_INVOKABLE void approveStorageFolder(const QUrl &folder);
    Q_INVOKABLE void storageRefresh();
    Q_INVOKABLE void storageEnter(const QString &name);
    Q_INVOKABLE void storageBack();
    Q_INVOKABLE void storageDownload(const QString &name);
    Q_INVOKABLE void storageUpload(const QUrl &source);
    Q_INVOKABLE void storageCreateFolder(const QString &name);
    Q_INVOKABLE void storageRemove(const QString &name);
    bool listening() const { return wire_.port() != 0; }
    QString state() const { return state_; }
    QString message() const { return message_; }
    QVariantList devices() const;
    bool requestedClipboard() const { return (requested_ & Policy::Clipboard) != 0; }
    bool clipboardEnabled() const { return clipboardEnabled_; }
    void setClipboardEnabled(bool value);
    bool requestedAudio() const { return requested_ == Policy::Audio; }
    bool requestedWakeSetup() const { return requested_ == Policy::WakeSetup; }
    bool requestedLock() const { return requested_ == Policy::Lock; }
    bool requestedPointer() const { return requested_ == Policy::Pointer; }
    bool requestedControl() const { return (requested_ & Policy::Control) != 0; }
    bool androidInputEnabled() const { return androidInputEnabled_; }
    bool androidTarget() const { return androidTarget_; }
    bool controlling() const { return state_ == "viewing" && (granted_ & Policy::Control); }
    QString imageUrl() const { return imageUrl_; }
    Q_INVOKABLE bool enableIncoming();
    Q_INVOKABLE bool requestAudio(const QString &id);
    Q_INVOKABLE bool configureWake(const QString &id);
    Q_INVOKABLE bool wakePc(const QString &id);
    Q_INVOKABLE void forgetWake(const QString &id);
    Q_INVOKABLE bool requestLock(const QString &id);
    Q_INVOKABLE bool startTouchpad(const QString &id);
    Q_INVOKABLE bool touchpadMove(int dx, int dy);
    Q_INVOKABLE bool touchpadClick(bool right);
    Q_INVOKABLE bool touchpadScroll(int steps);
    Q_INVOKABLE bool startViewing(const QString &id, bool requestControl);
    Q_INVOKABLE void approve(bool control);
    Q_INVOKABLE void openAndroidInputSettings();
    Q_INVOKABLE void chooseAndroidInputApp();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void disable();
    Q_INVOKABLE bool tap(double x, double y);
    Q_INVOKABLE bool key(int code);
    Q_INVOKABLE bool typeText(const QString &text);
signals:
    void changed();
    void frameChanged();
private:
    using Policy = NearlineDeviceSession::Policy;
    QString wakeKey(const QString &id) const;
    bool startSession(const QString &id, quint32 caps);
    void receive(quint32 cap, const QJsonObject &args);
    void tick();
    void audioTick();
    void beginStorageHost(const QString &folder, qint64 android);
    void serveStorage(const QJsonObject &request);
    void receiveStorage(const QJsonObject &response);
    bool sendStorage(const QString &action, const QJsonObject &args = {});
    void nextUpload();
    void resetStorage();
    void playAudio(const QByteArray &pcm, int rate, int channels);
    void setState(const QString &state, const QString &message);
    AccountClient *account_;
    PeerHub *peerHub_;
    DeviceSessionWire wire_;
    NearlineDeviceSession::WindowsDeviceControl windows_;
    QTimer tick_, audioTimer_;
    Nearline::WindowsPlaybackCapture audioCapture_;
    std::unique_ptr<QAudioSink> audioSink_;
    QIODevice *audioOutput_ = nullptr;
    qint64 audioSession_ = 0;
    QThread storageThread_;
    QObject *storageWorker_ = nullptr;
    std::shared_ptr<LinkedStorageHost> storageHost_;
    quint64 storageEpoch_ = 0;
    qint64 storageAndroidSession_ = 0, storageRemaining_ = 0;
    bool storageServing_ = false, storageCanGoBack_ = false;
    QString storageLocation_, storageAction_, storageDestination_;
    QVariantList storageRows_;
    std::unique_ptr<QFile> storageUpload_;
    std::unique_ptr<QTemporaryFile> storageDownload_;
    QElapsedTimer storageAge_, storageRequestAge_;
    QElapsedTimer androidApprovalAge_, lockAge_, wakeRate_;
    QString requestedDevice_;
    quint32 requested_ = 0, granted_ = 0;
    bool wantsListener_ = false;
    bool androidInputEnabled_ = false, androidTarget_ = false, androidWantsControl_ = false;
    bool androidStarted_ = false;
    bool clipboardEnabled_ = true, applyingClipboard_ = false;
    QString lastClipboardText_;
    qint64 androidSession_ = 0;
    QString state_ = QStringLiteral("idle");
    QString message_;
    QString imageUrl_;
};
