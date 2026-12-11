#pragma once

#include <QAudioFormat>
#include <QByteArray>
#include <QCapturableWindow>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

class QAudioSource;
class QAudioSink;
class QIODevice;
class QCamera;
class QMediaCaptureSession;
class QVideoSink;
class QVideoFrame;
class QWindowCapture;
class RelayClient;

class VoiceClient final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(QString peerName READ peerName NOTIFY changed)
    Q_PROPERTY(QVariantList participants READ participants NOTIFY changed)
    Q_PROPERTY(bool groupActive READ groupActive NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(bool microphoneNeedsSettings READ microphoneNeedsSettings NOTIFY changed)
    Q_PROPERTY(bool canRetryMicrophone READ canRetryMicrophone NOTIFY changed)
    Q_PROPERTY(bool videoSupported READ videoSupported NOTIFY changed)
    Q_PROPERTY(bool videoCall READ videoCall NOTIFY changed)
    Q_PROPERTY(bool groupVideoActive READ groupVideoActive NOTIFY changed)
    Q_PROPERTY(bool cameraOn READ cameraOn NOTIFY videoChanged)
    Q_PROPERTY(bool cameraCanSwitch READ cameraCanSwitch NOTIFY videoChanged)
    Q_PROPERTY(QUrl localVideo READ localVideo NOTIFY videoChanged)
    Q_PROPERTY(QVariantList remoteVideo READ remoteVideo NOTIFY videoChanged)
    Q_PROPERTY(bool presentationAvailable READ presentationAvailable NOTIFY presentationChanged)
    Q_PROPERTY(bool canPresentWindow READ canPresentWindow NOTIFY presentationChanged)
    Q_PROPERTY(QString presentationStage READ presentationStage NOTIFY presentationChanged)
    Q_PROPERTY(QString presenterName READ presenterName NOTIFY presentationChanged)
    Q_PROPERTY(QString presentationStatus READ presentationStatus NOTIFY presentationChanged)
    Q_PROPERTY(QUrl presentationImage READ presentationImage NOTIFY presentationChanged)
    Q_PROPERTY(QVariantList presentationWindows READ presentationWindows NOTIFY presentationChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY changed)
public:
    explicit VoiceClient(QObject *parent = nullptr);
    ~VoiceClient() override;
    void setRelay(RelayClient *relay);
    void suspend();
    void resume();

    QString state() const { return state_; }
    QString mode() const { return mode_; }
    QString peerName() const { return peerName_; }
    QVariantList participants() const { return participants_; }
    bool groupActive() const { return groupActive_; }
    bool videoSupported() const { return videoSupported_; }
    bool videoCall() const { return videoCall_; }
    bool groupVideoActive() const { return groupVideoActive_; }
    bool cameraOn() const;
    bool cameraCanSwitch() const;
    QUrl localVideo() const { return localVideo_; }
    QVariantList remoteVideo() const { return remoteVideo_; }
    Q_INVOKABLE void dialVideo(const QString &peerId);
    Q_INVOKABLE void joinGroupVideo();
    Q_INVOKABLE void setCameraOn(bool on);
    Q_INVOKABLE void switchCamera();
    bool presentationAvailable() const { return presentationSupport_ && state_ == "active" && videoCall_ && mode_ == "group"; }
    bool canPresentWindow() const;
    QString presentationStage() const { return presentationStage_; }
    QString presenterName() const { return presenterName_; }
    QString presentationStatus() const { return presentationStatus_; }
    QUrl presentationImage() const { return presentationImage_; }
    QVariantList presentationWindows() const;
    Q_INVOKABLE void refreshPresentationWindows();
    Q_INVOKABLE void previewPresentationWindow(int index);
    Q_INVOKABLE void goLivePresentation();
    Q_INVOKABLE void pausePresentation();
    Q_INVOKABLE void resumePresentation();
    Q_INVOKABLE void stopPresentation();
    bool muted() const { return muted_; }
    QString statusText() const;

    bool microphoneNeedsSettings() const { return microphoneNeedsSettings_; }
    bool canRetryMicrophone() const { return captureUnavailable_ && !microphoneNeedsSettings_ && !muted_; }
    Q_INVOKABLE void openMicrophoneSettings();
    Q_INVOKABLE void retryMicrophone();
    Q_INVOKABLE void dial(const QString &peerId);
    Q_INVOKABLE void accept();
    Q_INVOKABLE void decline();
    Q_INVOKABLE void joinGroup();
    Q_INVOKABLE void leave();
    Q_INVOKABLE void setMuted(bool muted);
signals:
    void changed();
    void videoChanged();
    void presentationChanged();

private:
    void command(const QString &action, const QString &peer = {});
    void schedule(int delay = -1);
    void request();
    void finish(QNetworkReply *reply, const QString &action);
    void clearRequest();
    void reset();
    void bestEffortLeave();
    void preparePlayback();
    void prepareCapture();
    void startAudioSource();
    void stopCapture();
    void stopMedia();
    void onCaptureReady();
    void handleAudio(const QString &encoded);
    void pumpOutput();
    bool secureVideoRoute(const QUrl &url) const;
    bool videoMayCapture() const;
    void openCamera();
    void stopVideo();
    void cameraFrame(const QVideoFrame &frame);
    void receiveVideo(const QJsonArray &frames);
    void clearRemoteVideo();
    bool openPresentationCapture();
    bool verifyPresentationSource();
    void closePresentationCapture();
    void clearPresentation();
    void presentationFrame(const QVideoFrame &frame);
    void receivePresentation(const QJsonObject &presentation);

    QPointer<RelayClient> relay_;
    QMetaObject::Connection relayState_, relayDestroyed_;
    QElapsedTimer lastRequest_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QTimer poll_, pump_;
    QString command_, peerId_;
    QByteArray response_;
    bool oversized_ = false, inFlightAction_ = false;
    bool suspended_ = false, intended_ = false, muted_ = false, groupActive_ = false;
    bool mediaOpened_ = false, permissionPending_ = false, captureUnavailable_ = false;
    bool microphoneNeedsSettings_ = false;
    quint64 generation_ = 0;
    QCamera *camera_ = nullptr;
    QMediaCaptureSession *videoSession_ = nullptr;
    QVideoSink *videoSink_ = nullptr;
    QElapsedTimer videoCadence_;
    bool videoSupported_ = false, videoCall_ = false, groupVideoActive_ = false;
    bool cameraPermissionPending_ = false;
    quint64 cameraGeneration_ = 0;
    int cameraIndex_ = -1;
    QByteArray sendVideo_;
    QUrl localVideo_;
    QVariantList remoteVideo_;
    QWindowCapture *presentationCapture_ = nullptr;
    QMediaCaptureSession *presentationSession_ = nullptr;
    QVideoSink *presentationSink_ = nullptr;
    QElapsedTimer presentationCadence_, presentationSourceVerify_;
    QList<QCapturableWindow> presentationWindows_;
    QCapturableWindow presentationWindow_;
    QUrl presentationImage_;
    QByteArray presentationSend_;
    QString presentationStage_ = QStringLiteral("off");
    QString presenterName_, presenterId_, presentationStatus_;
    bool presentationSupport_ = false, remotePresenter_ = false;
    int failures_ = 0;
    QString state_ = QStringLiteral("idle");
    QString mode_, peerName_, notice_, mediaNotice_;
    QVariantList participants_;

    QAudioSource *source_ = nullptr;
    QAudioSink *sink_ = nullptr;
    QIODevice *microphone_ = nullptr;
    QIODevice *speaker_ = nullptr;
    QAudioFormat inputFormat_, outputFormat_;
    QByteArray captureRaw_, sendAudio_, playback_;
    int inputPhase_ = 0, outputPhase_ = 0;
};

