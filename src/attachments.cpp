#include "attachments.h"
#include "attachmentpayload.h"
#include "profilephoto.h"

#include <QAudioDevice>
#include <QAudioInput>
#include <QAudioOutput>
#include <QCoreApplication>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QMediaFormat>
#include <QMediaPlayer>
#include <QMediaRecorder>
#include "microphoneaccess.h"
#include <QSaveFile>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QThread>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QHash>
#include <QLocale>
#include <utility>
#include <QTemporaryDir>
#include <QTemporaryFile>

#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shlobj.h>
#endif
#ifdef Q_OS_ANDROID
#include "incomingsharecache.h"
#include <QJniObject>
#include <QJniEnvironment>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFuture>
#endif

namespace {
// Bound local disk usage separately from the legacy voice transport limits.
constexpr qint64 kVoiceCaptureBytes = NearlineAttachment::maxBytes;
constexpr qint64 kVoiceCaptureReserve = 256 * 1024;
#ifdef Q_OS_ANDROID
QString incomingShareCacheRoot() {
    // Qt 6.8 returns a typed context wrapper; object-returning Java methods
    // are called on QJniObject, not on the typed Context façade.
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return {};
    const auto directory = context.callObjectMethod("getCacheDir", "()Ljava/io/File;");
    if (!directory.isValid()) return {};
    const auto path = directory.callObjectMethod("getAbsolutePath", "()Ljava/lang/String;").toString();
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) return {};
    return QFileInfo(QDir(path).filePath(QStringLiteral("incoming-share"))).canonicalFilePath();
}
#endif
QString filePath(const QUrl &url) {
    if (url.isLocalFile()) return url.toLocalFile();
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content")) return url.toString(QUrl::FullyEncoded);
#endif
    return {};
}
QVariantMap packet(const QString &kind, const QString &name, const QByteArray &bytes) {
    return {{"kind",kind}, {"name",name}, {"data",QString::fromLatin1(bytes.toBase64())}};
}
QString originalName(const QUrl &url, const QString &path) {
    QString name;
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content")) {
        const auto uri = QJniObject::fromString(path);
        name = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity", "documentName",
            "(Ljava/lang/String;)Ljava/lang/String;", uri.object<jstring>()).toString();
    }
#endif
    if (name.isEmpty()) name = QFileInfo(path).fileName();
    if (!NearlineAttachment::validName(name) && url.isLocalFile()) name = url.fileName();
    return NearlineAttachment::validName(name) ? name : QStringLiteral("Attachment");
}
QString exportName(const QString &candidate) {
    // Sanitize only filesystem-unsafe characters, not normal Unicode text.
    auto name = candidate.trimmed().left(160);
    for (auto i = name.size(); i > 0; --i) {
        const auto c = name.at(i - 1);
        if (QStringLiteral(R"(<>:\/"|?*)").contains(c) || c.category() == QChar::Other_Control
            || c.category() == QChar::Separator_Line || c.category() == QChar::Separator_Paragraph)
            name[i - 1] = '_';
    }
    while (name.endsWith('.') || name.endsWith(' ')) name.chop(1);
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral(".."))
        return QStringLiteral("Attachment");
    static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(?:[.]|$)"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(name).hasMatch()) name.prepend('_');
    return name;
}
struct QuickDestination {
    QString key;
    QString mime;
    QStandardPaths::StandardLocation desktop;
};

QString attachmentName(const QVariantMap &payload) {
    auto name = payload.value("name").toString();
    if (name.isEmpty()) name = payload.value("filename").toString();
    return exportName(name);
}

QuickDestination quickDestination(const QVariantMap &payload) {
    const auto name = attachmentName(payload);
    auto mime = QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension).name();
    if (mime.isEmpty()) mime = QStringLiteral("application/octet-stream");
    const auto kind = payload.value("kind").toString();
    if (name.endsWith(QStringLiteral(".m4a"), Qt::CaseInsensitive)) mime = QStringLiteral("audio/mp4");
    if (kind == "voice" || kind == "room-voice" || mime.startsWith(QStringLiteral("audio/"))) {
        if (!mime.startsWith(QStringLiteral("audio/"))) mime = QStringLiteral("audio/*");
        return {QStringLiteral("music"), mime, QStandardPaths::MusicLocation};
    }
    if (mime.startsWith(QStringLiteral("video/")))
        return {QStringLiteral("gallery"), mime, QStandardPaths::MoviesLocation};
    return {QStringLiteral("downloads"), mime, QStandardPaths::DownloadLocation};
}

struct ExportSource {
    QFile file;
    QByteArray bytes;
    qint64 count = 0;
    bool changed = false;

    explicit ExportSource(const QVariantMap &payload) {
        const auto archived = payload.value("archivePath").toString();
        const auto path = archived.isEmpty() ? payload.value("localCopy").toString() : archived;
        if (archived.isEmpty() && payload.contains(QStringLiteral("localSourceModified"))) {
            const QFileInfo original(path);
            changed = !original.isFile() || original.size() != payload.value("localSourceLength").toLongLong()
                || original.lastModified().toMSecsSinceEpoch() != payload.value("localSourceModified").toLongLong();
            if (changed) return;
        }
        if (!path.isEmpty()) {
            file.setFileName(path);
            if (file.open(QIODevice::ReadOnly)) count = file.size();
            if (count > 0) return;
            file.close();
        }
        const auto kind = payload.value("kind").toString();
        bytes = NearlineAttachment::decode(payload.value("data").toString(),
            kind == "voice" || kind == "room-voice" ? NearlineAttachment::maxVoiceBytes : NearlineAttachment::maxBytes);
        count = bytes.size();
    }

    bool copy(QIODevice &target, const QString &path) {
        if (!file.isOpen()) return target.write(bytes) == bytes.size();
        const auto original = QFileInfo(file.fileName()).canonicalFilePath();
        if (path == file.fileName() || (!original.isEmpty() && QFileInfo(path).canonicalFilePath() == original)) return false;
        qint64 total = 0;
        while (total < count) {
            const auto part = file.read(std::min<qint64>(256 * 1024, count - total));
            if (part.isEmpty() || target.write(part) != part.size()) return false;
            total += part.size();
        }
        return !file.error() && file.atEnd();
    }
};

bool writeQuickSave(ExportSource &source, const QuickDestination &destination, const QString &name) {
#ifdef Q_OS_ANDROID
    const auto context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return false;
    constexpr auto bridge = "com/saeed/nearlinechat/NearlineQuickSave";
    const auto displayName = QJniObject::fromString(name);
    const auto mime = QJniObject::fromString(destination.mime);
    const auto category = QJniObject::fromString(destination.key);
    const auto row = QJniObject::callStaticObjectMethod(bridge, "begin",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        context.object(), displayName.object<jstring>(), mime.object<jstring>(), category.object<jstring>());
    const auto url = row.toString();
    if (!url.startsWith(QStringLiteral("content://media/"))) return false;
    QFile target(url);
    const bool copied = target.open(QIODevice::WriteOnly | QIODevice::Truncate) && source.copy(target, url) && target.flush();
    target.close();
    return QJniObject::callStaticMethod<jboolean>(bridge, "finish",
        "(Landroid/content/Context;Ljava/lang/String;Z)Z", context.object(), row.object<jstring>(),
        jboolean(copied && target.error() == QFileDevice::NoError));
#else
    const auto root = QStandardPaths::writableLocation(destination.desktop);
    if (root.isEmpty() || !QDir().mkpath(root)) return false;
    const auto dot = name.lastIndexOf('.');
    const auto stem = dot > 0 ? name.left(dot) : name;
    const auto suffix = dot > 0 ? name.mid(dot) : QString{};
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const auto candidate = attempt > 0 ? stem + QStringLiteral(" (%1)").arg(attempt) + suffix : name;
        const auto path = QDir(root).filePath(candidate);
        QFile target(path);
        // Do not truncate or overwrite files or follow existing symlinks,
        // even when concurrent downloads pick the same name.
        if (!target.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            const QFileInfo occupied(path);
            if (occupied.exists() || occupied.isSymLink()) continue;
            return false;
        }
        const bool copied = source.copy(target, path) && target.flush();
        target.close();
        if (copied && target.error() == QFileDevice::NoError) return true;
        target.remove();
        return false;
    }
    return false;
#endif
}

QByteArray readBounded(const QString &path, qsizetype limit = NearlineAttachment::maxBytes) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const auto reportedSize = f.size();
    if (reportedSize > limit) return {};
    QByteArray bytes;
    if (reportedSize > 0) bytes.reserve(reportedSize);
    // SAF providers on Android may not report a size, or may make short reads.
    // Read through EOF with a strict limit instead of trusting metadata.
    char chunk[64 * 1024];
    while (true) {
        const auto count = f.read(chunk, std::min<qint64>(sizeof(chunk), limit - bytes.size() + 1));
        if (count < 0 || bytes.size() + count > limit) return {};
        if (count == 0) return bytes;
        bytes.append(chunk, count);
    }
}
} // namespace

Attachments::Attachments(QObject *parent) : QObject(parent) {
#ifdef Q_OS_ANDROID
    savePickerPoll_.setInterval(150);
    connect(&savePickerPoll_, &QTimer::timeout, this, [this] {
        const auto result = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
            "takeSaveSelection", "()Ljava/lang/String;");
        if (!result.isValid()) return;
        savePickerPoll_.stop();
        const auto owner = std::exchange(savePickerOwner_, {});
        const auto value = result.toString();
        const QUrl url(value, QUrl::StrictMode);
        if (value.isEmpty()) emit saveDestinationChosen({}, owner, {});
        else if (url.isValid() && url.scheme() == QStringLiteral("content"))
            emit saveDestinationChosen(url, owner, {});
        else emit saveDestinationChosen({}, owner, tr("Could not choose a save destination."));
    });
    chatPickerPoll_.setInterval(150);
    connect(&chatPickerPoll_, &QTimer::timeout, this, [this] {
        const auto result = QJniObject::callStaticObjectMethod(
            "com/saeed/nearlinechat/NearlineActivity", "takeChatFileSelection",
            "()Ljava/lang/String;");
        if (!result.isValid()) return;
        chatPickerPoll_.stop();
        const auto text = result.toString();
        QList<QUrl> urls;
        QString error;
        if (text == QStringLiteral("limit")) error = tr("Choose up to 10 files at a time.");
        else if (text == QStringLiteral("unavailable")) error = tr("Could not open the system file picker.");
        else {
            const auto result = QJsonDocument::fromJson(text.toUtf8());
            if (!result.isArray() || result.array().size() > 10) error = tr("Could not read the file selection.");
            else for (const auto &entry : result.array()) {
                const QUrl url(entry.toString(), QUrl::StrictMode);
                if (!url.isValid() || url.scheme() != QStringLiteral("content")) {
                    error = tr("Could not read the file selection.");
                    urls.clear();
                    break;
                }
                urls.push_back(url);
            }
        }
        emit chatFilesChosen(urls, error);
    });
#endif
    tick_.setInterval(200);
    connect(&tick_, &QTimer::timeout, this, [this] {
        if (!recording_) return;
        const QString path = recorder_->actualLocation().toLocalFile();
        if (!path.isEmpty() && QFileInfo(path).size() >= kVoiceCaptureBytes - kVoiceCaptureReserve) {
            captureLimitReached_ = true;
            stopRecording();
        } else {
            emit stateChanged();
        }
    });
    noticeDeadline_.setSingleShot(true);
    connect(&noticeDeadline_, &QTimer::timeout, this, [this] { notice({}); });
    startDeadline_.setSingleShot(true);
    connect(&startDeadline_, &QTimer::timeout, this, [this] {
        if (!starting_) return;
        discard_ = true;
        starting_ = false;
        recorder_->stop();
        notice(tr("The microphone did not start."));
    });
}

Attachments::~Attachments() {
    if (player_) {
        player_->stop();
        player_->setSource({});
    }
    if (recorder_) {
        recorder_->disconnect(this);
        recorder_->stop();
    }
}

void Attachments::notice(const QString &message, int dismissAfterMs) {
    noticeDeadline_.stop();
    if (!message.isEmpty() && dismissAfterMs > 0) noticeDeadline_.start(dismissAfterMs);
    status_ = message;
    emit stateChanged();
}

void Attachments::dismissStatus() {
    if (statusDismissible()) notice({});
}

bool Attachments::isLocalDropFile(const QUrl &url) const {
    // Drop targets only accept a regular file from this computer. Do not feed
    // URLs, UNC shares, folders or special filesystem entries into readBounded.
    const auto path = url.toLocalFile();
    if (!url.isLocalFile() || !url.host().isEmpty() || url.hasQuery() || url.hasFragment()
        || path.startsWith(QStringLiteral("//")) || path.startsWith(QStringLiteral("\\\\")) || !QDir::isAbsolutePath(path))
        return false;
    const QFileInfo file(path);
    return file.isFile() && file.isReadable();
}

QVariantMap Attachments::takeIncomingShare() {
#ifdef Q_OS_ANDROID
    const auto value = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineIncomingShare",
        "take", "()Ljava/lang/String;").toString();
    if (value.isEmpty()) return {};
    if (value == QStringLiteral("unsupported"))
        return {{"error", tr("Share text, a link, or up to 10 files.")}};
    if (value == QStringLiteral("limit"))
        return {{"error", tr("The share is empty or exceeds the import limit. Try fewer or smaller files.")}};
    if (value == QStringLiteral("unavailable"))
        return {{"error", tr("Nearline could not read the shared file. Share it again from the original app, or attach it from Downloads.")}};
    if (value == QStringLiteral("busy"))
        return {{"error", tr("Some shares were not imported because too many were pending. Share them again after closing this preview.")}};
    const auto document = QJsonDocument::fromJson(value.toUtf8());
    if (document.isObject()) {
        const auto plain = document.object().value("text").toString().trimmed();
        if (!plain.isEmpty() && plain.toUtf8().size() <= 256 * 1024)
            return {{"text", plain}};
    }
    const auto array = document.array();
    QVariantList files;
    const auto base = incomingShareCacheRoot();
    QVariantList cleanup;
    for (const auto &entry : array) {
        const auto row = entry.toObject();
        const QFileInfo file(row.value("path").toString());
        if (!NearlineIncomingShareCache::contains(base, file)) continue;
        const auto url = QUrl::fromLocalFile(file.absoluteFilePath());
        cleanup.push_back(QVariantMap{{"url", url}});
        const auto size = file.size();
        if (size <= 0 || size != row.value("size").toInteger()
            || !NearlineAttachment::validName(file.fileName())) continue;
        files.push_back(QVariantMap{{"url", url}, {"name", file.fileName()},
             {"size", size}, {"image", row.value("image").toBool()}});
    }
    if (files.isEmpty() || files.size() != array.size() || files.size() > 10) {
        discardIncomingShare(cleanup);
        return {{"error", tr("The shared files could not be opened.")}};
    }
    return {{"files", files}};
#else
    return {};
#endif
}

void Attachments::discardIncomingShare(const QVariantList &files) {
#ifdef Q_OS_ANDROID
    const auto root = incomingShareCacheRoot();
    if (root.isEmpty()) return;
    for (const auto &entry : files) {
        const auto url = entry.toMap().value("url").toUrl();
        if (!url.isLocalFile()) continue;
        const QFileInfo file(url.toLocalFile()), folder(file.absolutePath());
        if (!NearlineIncomingShareCache::contains(root, file)) continue;
        if (QFile::remove(file.absoluteFilePath())) QDir(root).rmdir(folder.fileName());
    }
#else
    Q_UNUSED(files);
#endif
}

QUrl Attachments::sharedPhotoPreview(const QUrl &file) const {
    return NearlineProfilePhoto::imageUrl(NearlineProfilePhoto::prepare(file));
}

bool Attachments::chooseChatFiles() {
#ifdef Q_OS_ANDROID
    if (chatPickerPoll_.isActive() || !QJniObject::callStaticMethod<jboolean>(
            "com/saeed/nearlinechat/NearlineActivity", "openChatFilePicker", "()Z")) return false;
    chatPickerPoll_.start();
    return true;
#else
    return false;
#endif
}

QVariantMap Attachments::prepareFile(const QUrl &url) {
    const auto path = filePath(url);
    const auto bytes = path.isEmpty() ? QByteArray{} : readBounded(path);
    if (bytes.isEmpty()) {
        notice(tr("Choose a readable, non-empty file of up to 50 MB."));
        return {};
    }
    notice({});
    return packet("file", originalName(url, path), bytes);
}

QVariantMap Attachments::prepareFileWithLimit(const QUrl &url, int limit) {
    if (limit <= 0 || limit > NearlineAttachment::maxBytes) return {};
    const auto path = filePath(url);
    const auto bytes = path.isEmpty() ? QByteArray{} : readBounded(path, limit);
    if (bytes.isEmpty()) return {};
    auto payload = packet(QStringLiteral("file"), originalName(url, path), bytes);
    payload.insert(QStringLiteral("size"), bytes.size());
    return payload;
}

QVariantMap Attachments::prepareForwardedAttachment(const QVariantMap &payload, int limit, bool allowStream) {
    if (limit <= 0 || limit > NearlineAttachment::maxBytes) return {};
    const auto kind = payload.value("kind").toString();
    const bool voice = kind == QLatin1String("voice") || kind == QLatin1String("room-voice");
    if (!voice && kind != QLatin1String("file") && kind != QLatin1String("room-file")) return {};
    const auto name = attachmentName(payload);
    if (!(voice ? NearlineAttachment::validVoiceName(name) : NearlineAttachment::validName(name))) return {};

    ExportSource source(payload);
    if (source.changed || source.count <= 0) return {};
    if (allowStream && !voice && source.file.isOpen()) {
        const QFileInfo original(source.file.fileName());
        const auto localPath = original.isFile() && !original.isSymLink() ? original.canonicalFilePath() : QString{};
        if (!localPath.isEmpty())
            return {{"kind", "file"}, {"name", name}, {"size", source.count},
                    {"localSource", QUrl::fromLocalFile(localPath)}};
    }
    if (source.count > limit || (voice && source.count > NearlineAttachment::maxVoiceBytes)) return {};
    const auto bytes = source.file.isOpen() ? source.file.read(source.count + 1) : source.bytes;
    if (bytes.size() != source.count) return {};
    // Copy content only; the destination sends a fresh message with a new ID.
    auto result = packet(voice ? QStringLiteral("voice") : QStringLiteral("file"), name, bytes);
    result.insert(QStringLiteral("size"), bytes.size());
    return result;
}

QVariantMap Attachments::prepareClipboardPhoto(int limit) {
    // Only called by an explicit Paste action in the focused app. Never
    // follow a network or local file URL copied as ordinary text.
    if (limit <= 0 || limit > NearlineAttachment::maxBytes) return {};
    QImage photo;
#ifdef Q_OS_ANDROID
    const auto value = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
        "clipboardImageUri", "()Ljava/lang/String;").toString();
    if (value == QStringLiteral("unreadable")) return {{"clipboardImage", true}};
    const QUrl uri(value);
    if (uri.scheme() == QStringLiteral("content")) {
        const auto encodedUri = QJniObject::fromString(value);
        const auto imageBytes = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
            "readClipboardImage", "(Ljava/lang/String;)[B", encodedUri.object<jstring>());
        if (!imageBytes.isValid()) return {{"clipboardImage", true}};
        QJniEnvironment env;
        const auto nativeBytes = imageBytes.object<jbyteArray>();
        QByteArray bytes(env->GetArrayLength(nativeBytes), Qt::Uninitialized);
        if (bytes.isEmpty()) return {{"clipboardImage", true}};
        env->GetByteArrayRegion(nativeBytes, 0, bytes.size(), reinterpret_cast<jbyte *>(bytes.data()));
        QBuffer source;
        source.setData(bytes);
        if (!source.open(QIODevice::ReadOnly)) return {{"clipboardImage", true}};
        QImageReader reader(&source);
        reader.setDecideFormatFromContent(true);
        reader.setAutoTransform(true);
        const auto size = reader.size();
        if (size.isEmpty() || qint64(size.width()) * size.height() > 32'000'000)
            return {{"clipboardImage", true}};
        if (qMax(size.width(), size.height()) > 1920)
            reader.setScaledSize(size.scaled(1920, 1920, Qt::KeepAspectRatio));
        photo = reader.read();
        if (photo.isNull()) return {{"clipboardImage", true}};
    } else
#endif
    {
        const auto clipboard = QGuiApplication::clipboard();
        const auto *mime = clipboard ? clipboard->mimeData() : nullptr;
        if (!mime || !mime->hasImage()) return {};
        photo = clipboard->image();
        if (photo.isNull() || qint64(photo.width()) * photo.height() > 32'000'000)
            return {{"clipboardImage", true}};
    }
    if (qMax(photo.width(), photo.height()) > 1920)
        photo = photo.scaled(1920, 1920, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const bool alpha = photo.hasAlphaChannel();
    for (int attempt = 0; attempt < 5; ++attempt) {
        QByteArray bytes;
        QBuffer encoded(&bytes);
        if (!encoded.open(QIODevice::WriteOnly)) break;
        QImageWriter writer(&encoded, alpha ? QByteArrayLiteral("png") : QByteArrayLiteral("jpeg"));
        if (!alpha) writer.setQuality(90);
        if (writer.write(photo) && bytes.size() <= limit) {
            auto payload = packet(QStringLiteral("file"), alpha ? QStringLiteral("Clipboard photo.png")
                                                                : QStringLiteral("Clipboard photo.jpg"), bytes);
            payload.insert(QStringLiteral("size"), bytes.size());
            payload.insert(QStringLiteral("clipboardPreview"),
                QString::fromLatin1(alpha ? "data:image/png;base64," : "data:image/jpeg;base64,")
                    + payload.value(QStringLiteral("data")).toString());
            return payload;
        }
        photo = photo.scaled(qMax(1, photo.width() * 3 / 4), qMax(1, photo.height() * 3 / 4),
                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return {{"clipboardImage", true}};
}

void Attachments::openMicrophoneSettings() {
    if (!MicrophoneAccess::openSettings())
        notice(tr("Open system Settings, choose Nearline, and allow microphone access."));
}

void Attachments::startRecording() {
    if (starting_ || recording_ || permissionPending_) return;
    if (microphoneNeedsSettings_) {
        microphoneNeedsSettings_ = false;
        emit stateChanged();
    }
    const auto epoch = ++permissionGeneration_;
    permissionPending_ = true;
    emit stateChanged();
    MicrophoneAccess::request(this, [this, epoch](MicrophoneAccess::Result result) {
        if (epoch != permissionGeneration_) return;
        permissionPending_ = false;
        if (result == MicrophoneAccess::Result::Granted) {
            recordAuthorized();
            return;
        }
        microphoneNeedsSettings_ = result == MicrophoneAccess::Result::SettingsRequired;
        if (microphoneNeedsSettings_) {
            notice(tr("Enable microphone access for Nearline in system settings, then try again."));
        } else if (result == MicrophoneAccess::Result::RetryableDenial) {
            notice(tr("Microphone access was denied. Tap Record to try again."));
        } else {
            notice(tr("The microphone permission request could not finish. Try again."));
        }
        emit stateChanged();
    });
}

void Attachments::recordAuthorized() {
    const auto microphone = QMediaDevices::defaultAudioInput();
    if (microphone.isNull()) {
        notice(tr("No microphone was found. Connect a microphone and try again."), 4500);
        return;
    }
    if (!recorder_) {
        input_ = new QAudioInput(this);
        capture_ = new QMediaCaptureSession(this);
        recorder_ = new QMediaRecorder(this);
        capture_->setAudioInput(input_);
        capture_->setRecorder(recorder_);
        connect(recorder_, &QMediaRecorder::recorderStateChanged, this, [this](QMediaRecorder::RecorderState state) {
            if (state == QMediaRecorder::RecordingState && !discard_) {
                starting_ = false;
                recording_ = true;
                elapsed_.start();
                startDeadline_.stop();
                tick_.start();
                notice(tr("Recording…"), 0);
            } else if (state == QMediaRecorder::StoppedState && (recording_ || starting_)) {
                completeRecording();
            }
        });
        connect(recorder_, &QMediaRecorder::errorOccurred, this, [this](QMediaRecorder::Error, const QString &) {
            discard_ = true;
            const bool active = starting_ || recording_;
            recorder_->stop();
            if (active && (starting_ || recording_)) completeRecording();
            notice(tr("The microphone could not record a voice note."));
        });
    }
    input_->setDevice(microphone);
    QMediaFormat format(QMediaFormat::Mpeg4Audio);
    format.setAudioCodec(QMediaFormat::AudioCodec::AAC);
    recordingName_ = QStringLiteral("Voice note.m4a");
    if (!format.isSupported(QMediaFormat::Encode)) {
        format.setFileFormat(QMediaFormat::Wave);
        format.setAudioCodec(QMediaFormat::AudioCodec::Wave);
        recordingName_ = QStringLiteral("Voice note.wav");
    }
    if (!format.isSupported(QMediaFormat::Encode)) {
        notice(tr("No supported voice recorder is available on this device."));
        return;
    }
    recordingDir_ = std::make_unique<QTemporaryDir>();
    if (!recordingDir_->isValid()) {
        recordingDir_.reset();
        notice(tr("Could not create temporary storage for a voice note."));
        return;
    }
    recorder_->setMediaFormat(format);
    // AAC-LC in M4A is the existing interoperable compressed format.
    // Set an explicit bitrate (not the default constant-quality mode, which can ignore it).
    recorder_->setEncodingMode(QMediaRecorder::AverageBitRateEncoding);
    recorder_->setAudioBitRate(96000);
    recorder_->setAudioChannelCount(1);
    recorder_->setAudioSampleRate(44100);
    recorder_->setOutputLocation(QUrl::fromLocalFile(recordingDir_->filePath(recordingName_)));
    voiceDraft_.clear();
    captureLimitReached_ = false;
    discard_ = false;
    starting_ = true;
    startDeadline_.start(3000);
    notice(tr("Starting microphone…"), 0);
    recorder_->record();
}

void Attachments::stopRecording() {
    if (!recorder_ || (!starting_ && !recording_)) return;
    if (starting_) discard_ = true;
    recorder_->stop();
    if (recorder_->recorderState() == QMediaRecorder::StoppedState && (starting_ || recording_))
        completeRecording();
}

void Attachments::cancelRecording() {
    ++permissionGeneration_;
    permissionPending_ = false;
    discard_ = true;
    stopRecording();
    clearVoiceDraft();
}

void Attachments::completeRecording() {
    tick_.stop();
    startDeadline_.stop();
    const bool captured = recording_ && !discard_ && elapsed_.isValid() && elapsed_.elapsed() >= 350;
    starting_ = recording_ = false;
    QString path;
    QByteArray bytes;
    qint64 size = 0;
    bool valid = false;
    if (captured) {
        path = recorder_->actualLocation().toLocalFile();
        if (path.isEmpty() && recordingDir_) path = recordingDir_->filePath(recordingName_);
        QFile original(path);
        if (original.open(QIODevice::ReadOnly)) {
            size = original.size();
            valid = NearlineAttachment::voiceContainerMatches(recordingName_, original.read(44));
        }
        if (valid && size <= NearlineAttachment::maxVoiceBytes)
            bytes = readBounded(path, NearlineAttachment::maxVoiceBytes);
    }
    if (!valid) {
        recordingDir_.reset();
        notice(discard_ ? QString{} : tr("No voice note was captured. Hold the recording a little longer."));
        emit recordingFinalized();
        return;
    }
    voiceDraft_ = packet("voice", recordingName_, bytes);
    voiceDraft_.insert("archivePath", path);
    voiceDraft_.insert("size", size);
    // Keep the original file until the user sends or explicitly discards it.
    // Oversized drafts remain playable and exportable without base64 expansion.
    if (bytes.isEmpty())
        notice(captureLimitReached_
            ? tr("Recording reached the local size limit. Save the original, then send it as a file.")
            : tr("This recording exceeds the 5 MiB voice-note limit. Save the original, then send it as a file."), 0);
    else
        notice(tr("Voice note ready to send."));
    emit recordingFinalized();
}

void Attachments::clearVoiceDraft() {
    if (playbackKey_ == QStringLiteral("@draft") || playbackKey_ == QStringLiteral("account-voice-draft")) clearPlayback();
    voiceDraft_.clear();
    recordingDir_.reset();
    notice({});
}

void Attachments::play(const QVariantMap &payload) {
    togglePlayback(payload, QStringLiteral("@draft"));
}

QString Attachments::playbackState() const {
    if (!player_) return QStringLiteral("stopped");
    switch (player_->playbackState()) {
    case QMediaPlayer::PlayingState: return QStringLiteral("playing");
    case QMediaPlayer::PausedState: return QStringLiteral("paused");
    default: return QStringLiteral("stopped");
    }
}

qint64 Attachments::playbackPosition() const { return player_ ? player_->position() : 0; }
qint64 Attachments::playbackDuration() const { return player_ ? player_->duration() : 0; }
bool Attachments::playbackSeekable() const { return player_ && player_->isSeekable(); }

void Attachments::togglePlayback(const QVariantMap &payload, const QString &key) {
    if (key.isEmpty()) return;
    if (player_ && playbackKey_ == key) {
        if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
        else {
            if (player_->mediaStatus() == QMediaPlayer::EndOfMedia) player_->setPosition(0);
            player_->play();
        }
        return;
    }
    playAs(payload, key);
}

void Attachments::stopPlayback() {
    if (!player_) return;
    player_->stop();
    player_->setPosition(0);
}

void Attachments::seekPlayback(qint64 milliseconds) {
    if (playbackSeekable())
        player_->setPosition(std::clamp(milliseconds, qint64(0), player_->duration()));
}

void Attachments::clearPlayback() {
    if (!player_) return;
    playbackKey_.clear();
    player_->stop();
    player_->setSource({});
    playbackFile_.reset();
    emit playbackChanged();
}

void Attachments::playAs(const QVariantMap &payload, const QString &key) {
    const auto name = payload.value("name").toString();
    if (payload.value("kind").toString() != "voice" || !NearlineAttachment::validVoiceName(name)) {
        notice(tr("This is not a supported voice note."));
        return;
    }
    auto bytes = NearlineAttachment::decode(payload.value("data").toString(), NearlineAttachment::maxVoiceBytes);
    if (bytes.isEmpty()) {
        QFile archived(payload.value("archivePath").toString());
        if (archived.open(QIODevice::ReadOnly) && archived.size() <= NearlineAttachment::maxVoiceBytes)
            bytes = archived.read(NearlineAttachment::maxVoiceBytes);
    }
    QUrl localDraft;
    const auto path = payload.value("archivePath").toString();
    if (bytes.isEmpty() && !path.isEmpty() && path == voiceDraft_.value("archivePath").toString()
            && recordingDir_) {
        QFile original(path);
        if (original.open(QIODevice::ReadOnly) && NearlineAttachment::voiceContainerMatches(name, original.read(44)))
            localDraft = QUrl::fromLocalFile(path);
    }
    if (localDraft.isEmpty() && !NearlineAttachment::voiceContainerMatches(name, bytes)) {
        notice(tr("This voice note is unavailable or uses an unsupported format."));
        return;
    }
    if (!player_) {
        output_ = new QAudioOutput(this);
        player_ = new QMediaPlayer(this);
        player_->setAudioOutput(output_);
        connect(player_, &QMediaPlayer::positionChanged, this, &Attachments::playbackChanged);
        connect(player_, &QMediaPlayer::durationChanged, this, &Attachments::playbackChanged);
        connect(player_, &QMediaPlayer::playbackStateChanged, this, &Attachments::playbackChanged);
        connect(player_, &QMediaPlayer::seekableChanged, this, &Attachments::playbackChanged);
        connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &) {
            playbackKey_.clear();
            emit playbackChanged();
            notice(tr("This voice note could not be played."), 4500);
        });
    }
    clearPlayback();
    if (!localDraft.isEmpty()) {
        notice({});
        playbackKey_ = key;
        emit playbackChanged();
        player_->setSource(localDraft);
        if (playbackKey_ == key) player_->play();
        return;
    }
    const auto suffix = name.endsWith(".wav", Qt::CaseInsensitive) ? ".wav" : ".m4a";
    playbackFile_ = std::make_unique<QTemporaryFile>(QDir::temp().filePath(QStringLiteral("nearline-XXXXXX") + suffix));
    if (!playbackFile_->open() || playbackFile_->write(bytes) != bytes.size() || !playbackFile_->flush()) {
        playbackFile_.reset();
        notice(tr("Could not prepare this voice note for playback."));
        return;
    }
    const auto url = QUrl::fromLocalFile(playbackFile_->fileName());
    playbackFile_->close();
    notice({});
    playbackKey_ = key;
    emit playbackChanged();
    player_->setSource(url);
    if (playbackKey_ == key) player_->play();
}

bool Attachments::openInViewer(const QVariantMap &payload) {
    return launchViewer(payload, false);
}

bool Attachments::openWith(const QVariantMap &payload) {
    return launchViewer(payload, true);
}

bool Attachments::openSavedFileWith(const QString &name, const QUrl &file) {
    if (file.isLocalFile()) return openWith({{"name", name}, {"localCopy", file.toLocalFile()}});
#ifdef Q_OS_ANDROID
    if (file.scheme() == QStringLiteral("content"))
        return openWith({{"name", name}, {"localCopy", file.toString(QUrl::FullyEncoded)}});
#endif
    return false;
}

bool Attachments::launchViewer(const QVariantMap &payload, bool chooseApp) {
#if !defined(Q_OS_WIN) && !defined(Q_OS_ANDROID)
    if (chooseApp) {
        notice(tr("The system app chooser is unavailable. Use Open or Save as."), 4500);
        return false;
    }
#endif
    const auto name = payload.value("name").toString();
    const auto suffix = QFileInfo(name).suffix().toLower();
    static const QHash<QString, QString> types{
        {"txt","text/plain"}, {"log","text/plain"}, {"csv","text/csv"}, {"pdf","application/pdf"},
        {"png","image/png"}, {"jpg","image/jpeg"}, {"jpeg","image/jpeg"}, {"gif","image/gif"},
        {"webp","image/webp"}, {"bmp","image/bmp"}, {"tiff","image/tiff"}, {"tif","image/tiff"},
        {"mp3","audio/mpeg"}, {"m4a","audio/mp4"}, {"wav","audio/wav"}, {"ogg","audio/ogg"},
        {"flac","audio/flac"}, {"mp4","video/mp4"}, {"webm","video/webm"}, {"mov","video/quicktime"},
        {"zip","application/zip"}, {"7z","application/x-7z-compressed"}, {"rar","application/vnd.rar"},
        {"docx","application/vnd.openxmlformats-officedocument.wordprocessingml.document"},
        {"xlsx","application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"},
        {"pptx","application/vnd.openxmlformats-officedocument.presentationml.presentation"}
    };
    auto mime = types.value(suffix);
    // Keep normal Open restricted to passive known types. Unknown files are
    // only handed to an explicit system chooser, never executed directly.
    static const QRegularExpression safeSuffix(QStringLiteral("^[a-z0-9]{1,24}$"));
    static const QStringList activeSuffixes{
        "exe", "com", "bat", "cmd", "msi", "msp", "lnk", "url", "scr", "pif", "cpl",
        "hta", "ps1", "reg", "vbs", "jse", "wsf", "wsh", "appx", "msix", "apk", "apks", "xapk"
    };
    const bool eligible = NearlineAttachment::validName(name) && !activeSuffixes.contains(suffix);
    if (!eligible || (!chooseApp && mime.isEmpty())) {
        notice(tr("Nearline opens common documents and media. Use Save as for this file type."), 4500);
        return false;
    }
    if (mime.isEmpty()) {
        // Android unknown types are handed to the explicit chooser as a
        // generic file so the provider never advertises an installer type.
        mime = QStringLiteral("application/octet-stream");
    }
    const auto chooserSuffix = safeSuffix.match(suffix).hasMatch() ? suffix : QStringLiteral("bin");
    const auto archive = payload.value("archivePath").toString();
    auto source = !archive.isEmpty() ? archive : payload.value("localCopy").toString();
    QFileInfo original(source);
    if (archive.isEmpty() && payload.contains(QStringLiteral("localSourceModified"))
        && (original.size() != payload.value(QStringLiteral("localSourceLength")).toLongLong()
            || original.lastModified().toMSecsSinceEpoch() != payload.value(QStringLiteral("localSourceModified")).toLongLong())) {
        notice(tr("The original file has moved or changed."), 4500);
        return false;
    }
#ifdef Q_OS_ANDROID
    const auto contentSource = chooseApp && archive.isEmpty() && source.startsWith(QStringLiteral("content:"))
        ? source : QString{};
#endif
    source = original.isFile() && !original.isSymLink() ? original.canonicalFilePath() : QString{};
    bool needsPreview = source.isEmpty();
#ifdef Q_OS_ANDROID
    // A native read-only content grant can use archived .bin files as-is.
    const auto files = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const auto appFiles = QFileInfo(files).canonicalFilePath();
    needsPreview = needsPreview || appFiles.isEmpty()
        || !(source.startsWith(QDir(appFiles).filePath("history-v1") + '/')
             || source.startsWith(QDir(appFiles).filePath("local-downloads") + '/'));
#else
    needsPreview = needsPreview || QFileInfo(source).suffix().compare(suffix, Qt::CaseInsensitive) != 0;
#endif
    if (needsPreview) {
        if (stagedPreviews_ >= 24) {
            notice(tr("Too many files were opened from temporary copies. Save this file first."), 4500);
            return false;
        }
        if (!previewDir_) {
            const auto directory = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
                .filePath(QStringLiteral("open-previews"));
            if (QDir().mkpath(directory))
                previewDir_ = std::make_unique<QTemporaryDir>(QDir(directory).filePath(QStringLiteral("session-XXXXXX")));
        }
        if (!previewDir_ || !previewDir_->isValid()) {
            notice(tr("Could not prepare a preview for this file."), 4500);
            return false;
        }
        // Fixed filename stem avoids special shell names, alternate streams and
        // confusion between the selected viewer and a differently named file.
        const auto target = previewDir_->filePath(QStringLiteral("Attachment-%1.%2").arg(stagedPreviews_ + 1).arg(chooserSuffix));
        bool materialized = false;
        if (!source.isEmpty()) {
            materialized = QFileInfo(source).size() <= NearlineAttachment::maxBytes && QFile::copy(source, target);
        }
#ifdef Q_OS_ANDROID
        else if (!contentSource.isEmpty()) {
            QFile input(contentSource);
            if (input.open(QIODevice::ReadOnly)) {
                const auto bytes = input.read(NearlineAttachment::maxBytes + 1);
                if (input.atEnd() && input.error() == QFileDevice::NoError
                    && bytes.size() <= NearlineAttachment::maxBytes) {
                    QSaveFile save(target);
                    materialized = save.open(QIODevice::WriteOnly) && save.write(bytes) == bytes.size() && save.commit();
                }
            }
        }
#endif
        else {
            const auto bytes = NearlineAttachment::decode(payload.value("data").toString());
            if (!bytes.isEmpty()) {
                QSaveFile save(target);
                materialized = save.open(QIODevice::WriteOnly) && save.write(bytes) == bytes.size() && save.commit();
            }
        }
        if (!materialized) {
            notice(tr("This file is unavailable to open. Try downloading it again or using Save as."), 4500);
            return false;
        }
        ++stagedPreviews_;
        source = target;
    }
#ifdef Q_OS_ANDROID
    notice({});
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([source, name, mime, chooseApp]() -> QVariant {
        const auto context = QNativeInterface::QAndroidApplication::context();
        return context.isValid() && QJniObject::callStaticMethod<jboolean>(
            "com/saeed/nearlinechat/NearlineFilePreview", "open",
            "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Z)Z",
            context.object(), QJniObject::fromString(source).object<jstring>(),
            QJniObject::fromString(name).object<jstring>(), QJniObject::fromString(mime).object<jstring>(),
            jboolean(chooseApp));
    }).then(this, [this](const QVariant &result) {
        if (!result.toBool()) notice(tr("No app could open this file. You can still use Save as."), 4500);
    });
    return true;
#else
#ifdef Q_OS_WIN
    if (chooseApp) {
        const auto nativePath = QDir::toNativeSeparators(source).toStdWString();
        OPENASINFO info{};
        info.pcszFile = nativePath.c_str();
        // Request a one-time application choice, without exposing registration.
        info.oaifInFlags = OAIF_EXEC;
        const auto result = SHOpenWithDialog(GetActiveWindow(), &info);
        if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return false;
        notice(SUCCEEDED(result) ? QString{} : tr("Could not open the Windows app chooser."),
            SUCCEEDED(result) ? 0 : 4500);
        return SUCCEEDED(result);
    }
#endif
    const auto launched = QDesktopServices::openUrl(QUrl::fromLocalFile(source));
    notice(launched ? QString{} : tr("No app could open this file. You can still use Save as."), launched ? 0 : 4500);
    return launched;
#endif
}

QString Attachments::displaySize(const QVariantMap &payload) const {
    qint64 size = payload.value("size").toLongLong();
    if (size <= 0) size = payload.value("_streamSize").toLongLong();
    if (size <= 0) size = payload.value("_fileSize").toLongLong();
    if (size <= 0) return {};
    return QLocale().formattedDataSize(size, 1, QLocale::DataSizeSIFormat);
}

QUrl Attachments::suggestedSaveUrl(const QString &name, const QUrl &folder) const {
    auto root = folder.isLocalFile() ? folder.toLocalFile() : QString{};
    if (!QFileInfo(root).isDir()) root = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (!QFileInfo(root).isDir()) root = QDir::homePath();
    return QUrl::fromLocalFile(QDir(root).filePath(exportName(name)));
}

bool Attachments::chooseSaveDestination(const QString &name, const QString &owner) {
#ifdef Q_OS_ANDROID
    if (owner.isEmpty() || !savePickerOwner_.isEmpty()) return false;
    const auto title = QJniObject::fromString(exportName(name));
    if (!QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineActivity",
            "openSavePicker", "(Ljava/lang/String;)Z", title.object<jstring>())) return false;
    savePickerOwner_ = owner;
    savePickerPoll_.start();
    return true;
#else
    Q_UNUSED(name);
    Q_UNUSED(owner);
    return false;
#endif
}

QString Attachments::quickSaveLabel(const QVariantMap &payload) const {
#ifdef Q_OS_ANDROID
    if (QNativeInterface::QAndroidApplication::sdkVersion() < 29) return {};
#endif
    const auto destination = quickDestination(payload);
    if (destination.key == "music") return tr("Save to Music");
    if (destination.key == "gallery") {
#ifdef Q_OS_ANDROID
        return tr("Save to Gallery");
#else
        return tr("Save to Videos");
#endif
    }
    return tr("Save to Downloads");
}

bool Attachments::quickSave(const QVariantMap &payload) {
    const auto label = quickSaveLabel(payload);
    if (label.isEmpty() || quickSaveBusy_) {
        emit quickSaveFinished(quickSaveBusy_ ? tr("Another attachment is being saved.") : tr("Use Save as on this device."));
        return false;
    }
    quickSaveBusy_ = true;
    const auto destination = quickDestination(payload);
    const auto name = attachmentName(payload);
    const auto result = std::make_shared<int>(0);
    auto *worker = QThread::create([payload, name, destination, result] {
        ExportSource source(payload);
        *result = source.changed ? 2 : (source.count > 0 && writeQuickSave(source, destination, name) ? 1 : 0);
    });
    connect(worker, &QThread::finished, this, [this, result, destination] {
        quickSaveBusy_ = false;
        QString message;
        if (*result == 2) message = tr("The original file has moved or changed.");
        else if (*result != 1) message = tr("Could not save this attachment.");
        else if (destination.key == "music") message = tr("Saved to Music.");
        else if (destination.key == "gallery") {
#ifdef Q_OS_ANDROID
            message = tr("Saved to Gallery.");
#else
            message = tr("Saved to Videos.");
#endif
        } else message = tr("Saved to Downloads.");
        emit quickSaveFinished(message);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return true;
}

bool Attachments::save(const QVariantMap &payload, const QUrl &url) {
    const auto path = filePath(url);
    ExportSource source(payload);
    if (source.changed) {
        notice(tr("The original file has moved or changed."));
        return false;
    }
    if (path.isEmpty() || source.count <= 0) {
        notice(tr("Choose a destination for an available attachment."));
        return false;
    }
    bool written = false;
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content")) {
        QFile f(path);
        written = f.open(QIODevice::WriteOnly | QIODevice::Truncate) && source.copy(f, path) && f.flush();
    } else
#endif
    {
        QSaveFile f(path);
        written = f.open(QIODevice::WriteOnly) && source.copy(f, path) && f.commit();
    }
    notice(written ? tr("Attachment saved.") : tr("Could not save this attachment."), written ? 4000 : 6000);
    return written;
}
