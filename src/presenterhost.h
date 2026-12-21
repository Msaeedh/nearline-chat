#pragma once

#include <QObject>
#include <QPointer>
#include <QImage>
#include <QUrl>
#include <QTimer>
#include <QVariantList>
#include <memory>
#include <functional>

#include "presentersession.h"
#include "presenterstaging.h"

class QScreen;
class QMediaPlayer;
class QAudioOutput;
class QVideoSink;
class QThread;

namespace NearlinePresenter {
class OutputWindow;

// Windows host for a separate, explicitly selected audience screen. This
// object is deliberately not a generic remote window/session controller.
class Host final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QVariantList outputs READ outputs NOTIFY changed)
    Q_PROPERTY(bool opened READ opened NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY changed)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QUrl preview READ preview NOTIFY changed)
public:
    explicit Host(QObject *parent = nullptr);
    ~Host() override;
    bool available() const;
    QVariantList outputs() const;
    bool opened() const;
    bool ready() const;
    bool busy() const;
    bool live() const;
    bool canStage() const { return ready() && !busy() && !live() && session_.state().audience < 0; }
    bool stageTransferred(StagedPdf file);
    QString deckId() const { return deckId_; }
    bool requestThumbnail(const QString &deck, int page, std::function<void(QUrl)> done);
    bool paused() const { return !live() && session_.state().audience >= 0; }
    unsigned long long revision() const { return session_.state().revision; }
    int pageCount() const { return session_.state().pages; }
    int page() const { return session_.state().preview; }
    QString title() const { return title_; }
    QString status() const { return status_; }
    QUrl preview() const { return preview_; }
    Q_INVOKABLE bool openOutput(const QString &token, int cover);
    Q_INVOKABLE void stage(const QUrl &file);
    Q_INVOKABLE void previewPage(int page);
    Q_INVOKABLE void start();
    Q_INVOKABLE void jump(int page);
    Q_INVOKABLE void pause(int cover);
    Q_INVOKABLE void resume();
    Q_INVOKABLE void endCovered(int cover);
    Q_INVOKABLE void closeOutput();
signals:
    void changed();
private:
    void updateScreenList();
    void render(const QString &file, int page, Session::Action action, bool staging = false, StagedPdf incoming = {});
    void updateOutput();
    bool isTimedMedia() const;
    void playMedia();
    void clearMedia();
    Session session_;
    QTimer screenSafety_;
    std::unique_ptr<OutputWindow> output_;
    QPointer<QScreen> target_;
    QPointer<QThread> renderThread_, thumbnailThread_;
    QImage frame_;
    QUrl preview_;
    QString title_, status_, file_, deckId_;
    StagedPdf sourceLease_;
    SourceKind sourceKind_ = SourceKind::Invalid;
    std::shared_ptr<QMediaPlayer> player_;
    std::shared_ptr<QAudioOutput> mediaAudio_;
    std::shared_ptr<QVideoSink> mediaVideo_;
};
}
