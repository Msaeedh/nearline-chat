#pragma once

#include <QAudioFormat>
#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

class QAudioSource;
class QAudioSink;
class QIODevice;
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

