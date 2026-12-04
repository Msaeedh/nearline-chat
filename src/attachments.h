#pragma once

#include <QObject>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <memory>

class QAudioInput;
class QAudioOutput;
class QMediaCaptureSession;
class QMediaPlayer;
class QMediaRecorder;
class QTemporaryDir;
class QTemporaryFile;

class Attachments final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool microphoneNeedsSettings READ microphoneNeedsSettings NOTIFY stateChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY stateChanged)
    Q_PROPERTY(int recordingSeconds READ recordingSeconds NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap voiceDraft READ voiceDraft NOTIFY stateChanged)
public:
    explicit Attachments(QObject *parent = nullptr);
    ~Attachments() override;
    bool recording() const { return recording_; }
    int recordingSeconds() const { return elapsed_.isValid() && recording_ ? int(elapsed_.elapsed() / 1000) : 0; }
    QString statusText() const { return status_; }
    QVariantMap voiceDraft() const { return voiceDraft_; }

    Q_INVOKABLE QVariantMap prepareFile(const QUrl &url);
    bool microphoneNeedsSettings() const { return microphoneNeedsSettings_; }
    Q_INVOKABLE void openMicrophoneSettings();
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void cancelRecording();
    Q_INVOKABLE void clearVoiceDraft();
    Q_INVOKABLE void play(const QVariantMap &payload);
    Q_INVOKABLE bool save(const QVariantMap &payload, const QUrl &url);
signals:
    void stateChanged();
private:
    void notice(const QString &message);
    void recordAuthorized();
    void completeRecording();
    QString status_;
    QVariantMap voiceDraft_;
    bool starting_ = false;
    bool permissionPending_ = false;
    bool microphoneNeedsSettings_ = false;
    quint64 permissionGeneration_ = 0;
    bool recording_ = false;
    bool discard_ = false;
    QElapsedTimer elapsed_;
    QTimer tick_;
    QTimer startDeadline_;
    QString recordingName_;
    std::unique_ptr<QTemporaryDir> recordingDir_;
    std::unique_ptr<QTemporaryFile> playbackFile_;
    QAudioInput *input_ = nullptr;
    QMediaCaptureSession *capture_ = nullptr;
    QMediaRecorder *recorder_ = nullptr;
    QAudioOutput *output_ = nullptr;
    QMediaPlayer *player_ = nullptr;
};
