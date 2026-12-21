#include "presenterhost.h"
#include "presenterpdf.h"
#include "devicecontrol_windows.h"

#include <QBackingStore>
#include <QBuffer>
#include <QAudioOutput>
#include <QImageReader>
#include <QMediaPlayer>
#include <QVideoFrame>
#include <QVideoSink>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <QThread>
#include <QWindow>
#include <QUuid>
#include <functional>
#include <utility>

namespace NearlinePresenter {
namespace {
bool unlocked()
{
    using Control = NearlineDeviceSession::WindowsDeviceControl;
    return Control::lockState() == Control::LockState::Unlocked;
}
QColor coverColor(Session::Cover cover)
{
    if (cover == Session::Cover::White) return Qt::white;
    if (cover == Session::Cover::Slate) return QColor(20, 25, 34);
    return Qt::black;
}
Session::Cover safeCover(int value)
{
    if (value == 1) return Session::Cover::White;
    if (value == 2) return Session::Cover::Slate;
    return Session::Cover::Black;
}
bool separate(const QScreen *screen)
{
    const auto *primary = QGuiApplication::primaryScreen();
    if (!screen || !primary || primary == screen || !screen->geometry().isValid()) return false;
    for (const auto *other : QGuiApplication::screens())
        if (other != screen && other->geometry().intersects(screen->geometry())) return false;
    return true;
}
QString identity(const QScreen *screen)
{
    const auto rect = screen->geometry();
    return QStringLiteral("%1/%2,%3,%4,%5").arg(screen->name()).arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
}
PdfPreview renderSource(const QString &path, int page, int width = 1200, int height = 900)
{
    const auto kind = sourceKind(path);
    if (kind == SourceKind::Pdf) return renderPdf(path, page, width, height);
    PdfPreview result;
    QFile file(path);
    if (page != 0 || !QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly)
        || !validSourceHeader(path, file.peek(12))) return result;
    if (kind == SourceKind::Photo) {
        QImageReader reader(&file);
        reader.setAutoTransform(true);
        const auto size = reader.size();
        if (!size.isValid() || qint64(size.width()) * size.height() > 48'000'000) return result;
        if (size.width() > width || size.height() > height)
            reader.setScaledSize(size.scaled(width, height, Qt::KeepAspectRatio));
        result.image = reader.read();
    } else if (kind == SourceKind::Audio || kind == SourceKind::Video) {
        // Private staging never plays audio or decodes live video.
        result.image = QImage(QSize(width, height), QImage::Format_RGB32);
        result.image.fill(QColor(20, 25, 34));
        QPainter painter(&result.image);
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF c(width / 2.0, height / 2.0);
        const qreal radius = qMin(width, height) * 0.18;
        painter.setBrush(QColor(55, 74, 102));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(c, radius, radius);
        painter.setBrush(Qt::white);
        QPolygonF play;
        play << QPointF(c.x() - radius/3, c.y() - radius/2)
             << QPointF(c.x() + radius/2, c.y())
             << QPointF(c.x() - radius/3, c.y() + radius/2);
        painter.drawPolygon(play);
    }
    if (!result.image.isNull()) result.pages = 1;
    return result;
}

}

class OutputWindow final : public QWindow {
public:
    OutputWindow(QScreen *target, QColor cover, std::function<void()> changed)
        : QWindow(target), store_(this), cover_(std::move(cover)), changed_(std::move(changed))
    {
        setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
        setSurfaceType(QSurface::RasterSurface);
        setGeometry(target->geometry());
    }

    bool coverPainted() const { return coverPainted_; }

    void updateFrame(const QColor &cover, const QImage &frame)
    {
        cover_ = cover;
        frame_ = frame;
        draw();
    }

protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::UpdateRequest || event->type() == QEvent::Expose
            || event->type() == QEvent::Resize) {
            const bool result = QWindow::event(event);
            draw();
            return result;
        }
        // Keep the output covered until the operator explicitly releases it
        // from the private control window.
        if (event->type() == QEvent::Close) { event->ignore(); return true; }
        return QWindow::event(event);
    }

private:
    void draw()
    {
        if (drawing_ || !isExposed() || size().isEmpty()) return;
        drawing_ = true;
        store_.resize(size());
        const QRect rect(QPoint(0, 0), size());
        store_.beginPaint(rect);
        QPainter painter(store_.paintDevice());
        painter.fillRect(rect, frame_.isNull() ? cover_ : QColor(Qt::black));
        if (!frame_.isNull()) {
            const auto scaled = frame_.size().scaled(size(), Qt::KeepAspectRatio);
            const QRect dst(QPoint((width() - scaled.width()) / 2, (height() - scaled.height()) / 2), scaled);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(dst, frame_);
        }
        painter.end();
        store_.endPaint();
        store_.flush(rect);
        if (!coverPainted_ && frame_.isNull()) {
            coverPainted_ = true;
            changed_();
        }
        drawing_ = false;
    }

    QBackingStore store_;
    QColor cover_;
    QImage frame_;
    std::function<void()> changed_;
    bool coverPainted_ = false;
    bool drawing_ = false;
};

Host::Host(QObject *parent) : QObject(parent)
{
    if (!available()) return;
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &Host::updateScreenList);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &Host::updateScreenList);
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, &Host::updateScreenList);
    screenSafety_.setInterval(500);
    connect(&screenSafety_, &QTimer::timeout, this, [this] {
        if (opened() && live() && !unlocked()) pause(0);
    });
    updateScreenList();
}

Host::~Host() { clearMedia(); }
bool Host::available() const { return nativePdfAvailable(); }
bool Host::opened() const { return output_ != nullptr; }
bool Host::ready() const { return output_ && output_->coverPainted() && unlocked(); }
bool Host::busy() const { return bool(renderThread_); }
bool Host::live() const { return session_.state().output == Session::Output::Live; }

QVariantList Host::outputs() const
{
    QVariantList rows;
    if (!available()) return rows;
    for (const auto *screen : QGuiApplication::screens()) {
        if (!separate(screen)) continue;
        const auto token = identity(screen);
        rows.append(QVariantMap{{QStringLiteral("label"), screen->name()}, {QStringLiteral("token"), token}});
    }
    return rows;
}

void Host::updateScreenList()
{
    for (auto *screen : QGuiApplication::screens())
        connect(screen, &QScreen::geometryChanged, this, &Host::updateScreenList, Qt::UniqueConnection);
    if (output_ && (!separate(target_) || !QGuiApplication::screens().contains(target_) || output_->screen() != target_)) {
        closeOutput();
        status_ = tr("The selected display disconnected or is no longer extended.");
    }
    emit changed();
}

bool Host::openOutput(const QString &token, int cover)
{
    if (!available() || output_ || token.isEmpty() || !unlocked()) return false;
    QScreen *selected = nullptr;
    for (auto *screen : QGuiApplication::screens()) {
        if (!separate(screen) || identity(screen) != token) continue;
        if (selected) return false;
        selected = screen;
    }
    if (!selected) return false;
    target_ = selected;
    session_.open(safeCover(cover));
    status_.clear();
    output_ = std::make_unique<OutputWindow>(selected, coverColor(session_.state().cover), [this] { emit changed(); });
    // The operator stays on the primary display.
    output_->showFullScreen();
    screenSafety_.start();
    emit changed();
    return true;
}

void Host::stage(const QUrl &file)
{
    if (!canStage()) return;
    if (!file.isLocalFile() || sourceKind(file.toLocalFile()) == SourceKind::Invalid) {
        status_ = tr("Choose a supported local PDF, photo, video, or audio file. Websites and HTML are not supported.");
        emit changed();
        return;
    }
    render(file.toLocalFile(), 0, Session::Action::SelectPreview, true);
}
bool Host::stageTransferred(StagedPdf file)
{
    if (!canStage() || !file) return false;
    const auto path = file.path;
    render(path, 0, Session::Action::SelectPreview, true, std::move(file));
    return true;
}

void Host::previewPage(int page)
{
    if (!ready() || busy() || live() || page < 0 || page >= pageCount()) return;
    render(file_, page, Session::Action::SelectPreview);
}
void Host::jump(int page)
{
    if (!ready() || busy() || !live() || page < 0 || page >= pageCount()) return;
    render(file_, page, Session::Action::Jump);
}
void Host::start()
{
    if (!ready() || busy() || frame_.isNull()) return;
    if (session_.apply(session_.state().revision, Session::Action::Start)) {
        updateOutput();
        if (isTimedMedia()) playMedia();
    }
}
void Host::pause(int cover)
{
    if (session_.apply(session_.state().revision, Session::Action::Pause, -1, safeCover(cover))) {
        if (player_) {
            mediaAudio_->setMuted(true);
            player_->pause();
        }
        updateOutput();
    }
}
void Host::resume()
{
    if (!ready() || busy() || session_.state().audience < 0 || live()) return;
    if (isTimedMedia()) {
        if (session_.apply(session_.state().revision, Session::Action::Resume)) {
            updateOutput();
            playMedia();
        }
        return;
    }
    render(file_, session_.state().audience, Session::Action::Resume);
}
void Host::endCovered(int cover)
{
    if (!opened()) return;
    if (!session_.apply(session_.state().revision, Session::Action::EndCovered, -1, safeCover(cover))) return;
    clearMedia();
    frame_ = {};
    preview_ = QUrl();
    file_.clear();
    sourceLease_ = {};
    title_.clear();
    deckId_.clear();
    status_.clear();
    updateOutput();
}
void Host::closeOutput()
{
    session_.close();
    screenSafety_.stop();
    if (output_) {
        output_->updateFrame(Qt::black, {});
        output_->hide();
    }
    output_.reset();
    target_.clear();
    clearMedia();
    frame_ = {};
    preview_ = QUrl();
    file_.clear();
    sourceLease_ = {};
    title_.clear();
    deckId_.clear();
    status_.clear();
    emit changed();
}

void Host::render(const QString &file, int page, Session::Action action, bool staging, StagedPdf incoming)
{
    const auto revision = session_.state().revision;
    auto rendered = std::make_shared<PdfPreview>();
    const auto lease = staging ? incoming.directory : sourceLease_.directory;
    auto *worker = QThread::create([file, page, rendered, lease] {
        Q_UNUSED(lease)
        *rendered = renderSource(file, page);
    });
    renderThread_ = worker;
    status_ = tr("Preparing private preview…");
    connect(worker, &QThread::finished, this, [this, revision, file, page, action, staging, rendered, incoming = std::move(incoming)]() mutable {
        renderThread_.clear();
        if (!ready() || revision != session_.state().revision) {
            status_.clear();
            emit changed();
            return;
        }
        if (!rendered->error.isEmpty() || rendered->image.isNull()
            || (!staging && rendered->pages != pageCount())) {
            status_ = tr("This file or page could not be opened. Check the file format and contents.");
            emit changed();
            return;
        }
        QByteArray thumb;
        QBuffer buffer(&thumb);
        if (!buffer.open(QIODevice::WriteOnly)
            || !rendered->image.scaled(640, 480, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(&buffer, "JPEG", 83)) {
            status_ = tr("The private preview could not be prepared.");
            emit changed();
            return;
        }
        if (staging ? !session_.installDeck(rendered->pages) : !session_.apply(revision, action, page)) {
            status_.clear();
            emit changed();
            return;
        }
        if (staging) {
            clearMedia();
            sourceKind_ = sourceKind(file);
            file_ = file;
            title_ = incoming ? incoming.title : QFileInfo(file).fileName();
            sourceLease_ = std::move(incoming);
            deckId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        frame_ = rendered->image;
        preview_ = QUrl(QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(thumb.toBase64()));
        status_.clear();
        updateOutput();
    });
    connect(worker, &QThread::finished, worker, &QThread::deleteLater);
    worker->start();
    emit changed();
}
bool Host::requestThumbnail(const QString &deck, int page, std::function<void(QUrl)> done)
{
    if (!ready() || busy() || thumbnailThread_ || deck.isEmpty() || deck != deckId_
        || page < 0 || page >= pageCount() || !done) return false;
    const auto path = file_;
    const auto lease = sourceLease_.directory;
    auto rendered = std::make_shared<PdfPreview>();
    auto *worker = QThread::create([path, lease, page, rendered] {
        Q_UNUSED(lease)
        *rendered = renderSource(path, page, 192, 144);
    });
    thumbnailThread_ = worker;
    connect(worker, &QThread::finished, this, [this, deck, rendered, done = std::move(done)] {
        thumbnailThread_.clear();
        if (!ready() || deck != deckId_ || rendered->pages != pageCount() || rendered->image.isNull()) {
            done({});
            return;
        }
        QByteArray thumb;
        QBuffer buffer(&thumb);
        if (!buffer.open(QIODevice::WriteOnly) || !rendered->image.save(&buffer, "JPEG", 80) || thumb.size() > 24 * 1024) {
            done({});
            return;
        }
        done(QUrl(QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(thumb.toBase64())));
    });
    connect(worker, &QThread::finished, worker, &QThread::deleteLater);
    worker->start();
    return true;
}

bool Host::isTimedMedia() const
{
    return sourceKind_ == SourceKind::Audio || sourceKind_ == SourceKind::Video;
}

void Host::playMedia()
{
    if (!live() || !ready() || !isTimedMedia()) return;
    if (!player_) {
        mediaAudio_ = std::make_shared<QAudioOutput>();
        mediaVideo_ = std::make_shared<QVideoSink>();
        player_ = std::make_shared<QMediaPlayer>();
        player_->setAudioOutput(mediaAudio_.get());
        if (sourceKind_ == SourceKind::Video) player_->setVideoSink(mediaVideo_.get());
        connect(mediaVideo_.get(), &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &video) {
            if (!live() || !unlocked() || !output_ || !video.isValid()
                || video.width() > 4096 || video.height() > 4096
                || qint64(video.width()) * video.height() > 9'000'000) return;
            const auto image = video.toImage();
            if (!image.isNull()) output_->updateFrame(Qt::black, image);
        });
        connect(player_.get(), &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &) {
            if (live()) pause(static_cast<int>(session_.state().cover));
            status_ = tr("Windows could not play this media file. Check its format and available codecs.");
            emit changed();
        });
        connect(player_.get(), &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia && live())
                pause(static_cast<int>(session_.state().cover));
        });
        player_->setSource(QUrl::fromLocalFile(file_));
    }
    if (!live()) return;
    mediaAudio_->setMuted(false);
    player_->play();
}

void Host::clearMedia()
{
    if (mediaAudio_) mediaAudio_->setMuted(true);
    player_.reset();
    mediaVideo_.reset();
    mediaAudio_.reset();
    sourceKind_ = SourceKind::Invalid;
}

void Host::updateOutput()
{
    if (output_)
        output_->updateFrame(coverColor(session_.state().cover), live() && !isTimedMedia() ? frame_ : QImage());
    emit changed();
}
}
