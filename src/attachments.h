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
    Q_PROPERTY(bool audioCaptureBusy READ fileStageBlockedByAudio NOTIFY stateChanged)
    Q_PROPERTY(int recordingSeconds READ recordingSeconds NOTIFY stateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap voiceDraft READ voiceDraft NOTIFY stateChanged)
    Q_PROPERTY(bool statusDismissible READ statusDismissible NOTIFY stateChanged)
    Q_PROPERTY(QString playbackKey READ playbackKey NOTIFY playbackChanged)
    Q_PROPERTY(QString playbackState READ playbackState NOTIFY playbackChanged)
    Q_PROPERTY(qint64 playbackPosition READ playbackPosition NOTIFY playbackChanged)
    Q_PROPERTY(qint64 playbackDuration READ playbackDuration NOTIFY playbackChanged)
    Q_PROPERTY(bool playbackSeekable READ playbackSeekable NOTIFY playbackChanged)
public:
    explicit Attachments(QObject *parent = nullptr);
    ~Attachments() override;
    bool recording() const { return recording_; }
    int recordingSeconds() const { return elapsed_.isValid() && recording_ ? int(elapsed_.elapsed() / 1000) : 0; }
    QString statusText() const { return status_; }
    QVariantMap voiceDraft() const { return voiceDraft_; }
    bool statusDismissible() const { return noticeDeadline_.isActive(); }
    QString playbackKey() const { return playbackKey_; }
    QString playbackState() const;
    qint64 playbackPosition() const;
    qint64 playbackDuration() const;
    bool playbackSeekable() const;

    Q_INVOKABLE bool chooseChatFiles();
    Q_INVOKABLE QVariantMap takeIncomingShare();
    Q_INVOKABLE void discardIncomingShare(const QVariantList &files);
    Q_INVOKABLE QUrl sharedPhotoPreview(const QUrl &file) const;
    Q_INVOKABLE QVariantMap prepareFile(const QUrl &url);
    Q_INVOKABLE QVariantMap prepareFileWithLimit(const QUrl &url, int limit);
    Q_INVOKABLE QVariantMap prepareForwardedAttachment(const QVariantMap &payload, int limit, bool allowStream);
    Q_INVOKABLE QVariantMap prepareClipboardPhoto(int limit);
    Q_INVOKABLE bool isLocalDropFile(const QUrl &url) const;
    Q_INVOKABLE bool fileStageBlockedByAudio() const { return recording_ || starting_ || permissionPending_; }
    bool microphoneNeedsSettings() const { return microphoneNeedsSettings_; }
    Q_INVOKABLE void openMicrophoneSettings();
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void cancelRecording();
    Q_INVOKABLE void clearVoiceDraft();
    Q_INVOKABLE void play(const QVariantMap &payload);
    Q_INVOKABLE void togglePlayback(const QVariantMap &payload, const QString &key);
    Q_INVOKABLE void stopPlayback();
    Q_INVOKABLE void seekPlayback(qint64 milliseconds);
    Q_INVOKABLE void clearPlayback();
    Q_INVOKABLE void dismissStatus();
    Q_INVOKABLE bool openSavedFile(const QString &name, const QUrl &file) {
        return file.isLocalFile() && openInViewer({{"name", name}, {"localCopy", file.toLocalFile()}});
    }
    Q_INVOKABLE bool openInViewer(const QVariantMap &payload);
    Q_INVOKABLE bool openWith(const QVariantMap &payload);
    Q_INVOKABLE bool openSavedFileWith(const QString &name, const QUrl &file);
    Q_INVOKABLE bool save(const QVariantMap &payload, const QUrl &url);
    Q_INVOKABLE QString quickSaveLabel(const QVariantMap &payload) const;
    Q_INVOKABLE bool quickSave(const QVariantMap &payload);
    Q_INVOKABLE QString displaySize(const QVariantMap &payload) const;
    Q_INVOKABLE QUrl suggestedSaveUrl(const QString &name, const QUrl &folder) const;
    Q_INVOKABLE bool chooseSaveDestination(const QString &name, const QString &owner);
signals:
    void stateChanged();
    void playbackChanged();
    void recordingFinalized();
    void quickSaveFinished(const QString &message);
    void saveDestinationChosen(const QUrl &url, const QString &owner, const QString &error);
    void chatFilesChosen(const QList<QUrl> &urls, const QString &error);
private:
    bool launchViewer(const QVariantMap &payload, bool chooseApp);
    // Most messages are transient. Active recording status opts out explicitly.
    void notice(const QString &message, int dismissAfterMs = 6000);
    void playAs(const QVariantMap &payload, const QString &key);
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
    bool captureLimitReached_ = false;
    bool quickSaveBusy_ = false;
    QElapsedTimer elapsed_;
    QTimer tick_;
    QTimer chatPickerPoll_, savePickerPoll_;
    QString savePickerOwner_;
    QTimer startDeadline_;
    QTimer noticeDeadline_;
    QString playbackKey_;
    QString recordingName_;
    std::unique_ptr<QTemporaryDir> recordingDir_;
    std::unique_ptr<QTemporaryFile> playbackFile_;
    std::unique_ptr<QTemporaryDir> previewDir_;
    int stagedPreviews_ = 0;
    QAudioInput *input_ = nullptr;
    QMediaCaptureSession *capture_ = nullptr;
    QMediaRecorder *recorder_ = nullptr;
    QAudioOutput *output_ = nullptr;
    QMediaPlayer *player_ = nullptr;
};
