#include "../src/attachments.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMediaDevices>
#include <QAudioDevice>
#include <QElapsedTimer>
#include <QThread>
#include "../src/attachmentpayload.h"
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Quick save check failed at %d: %s\n", __LINE__, #condition); return 1; \
} } while (false)

int main(int argc, char **argv) {
    // Limit this execution test to Linux, where Qt honors an isolated XDG
    // destinations file. Never write into a real user's Downloads in CI.
    QTemporaryDir fixture;
    CHECK(fixture.isValid());
    QDir directory(fixture.path());
    CHECK(directory.mkpath("config"));
    QFile xdg(directory.filePath("config/user-dirs.dirs"));
    CHECK(xdg.open(QIODevice::WriteOnly));
    const auto source = QStringLiteral("XDG_DOWNLOAD_DIR=\"%1/Downloads\"\nXDG_MUSIC_DIR=\"%1/Music\"\nXDG_VIDEOS_DIR=\"%1/Videos\"\n")
        .arg(directory.path()).toUtf8();
    CHECK(xdg.write(source) == source.size());
    xdg.close();
    qputenv("XDG_CONFIG_HOME", directory.filePath("config").toLocal8Bit());
    qputenv("XDG_DATA_HOME", directory.filePath("data").toLocal8Bit());
    qputenv("XDG_CACHE_HOME", directory.filePath("cache").toLocal8Bit());
    QGuiApplication app(argc, argv);
    CHECK(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) == directory.filePath("Downloads"));
    CHECK(QStandardPaths::writableLocation(QStandardPaths::MusicLocation) == directory.filePath("Music"));
    CHECK(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) == directory.filePath("Videos"));

    Attachments attachments;
    if (app.arguments().contains(QStringLiteral("--long-recording"))) {
        // Opt-in test requires an isolated virtual source, never a real microphone.
        CHECK(QMediaDevices::defaultAudioInput().description().contains("Nearline Test Monitor"));
        auto waitUntil = [&](auto condition, int milliseconds) {
            QElapsedTimer timer;
            timer.start();
            while (!condition() && timer.elapsed() < milliseconds) {
                app.processEvents();
                QThread::msleep(20);
            }
            return condition();
        };
        attachments.startRecording();
        CHECK(waitUntil([&] { return attachments.recording(); }, 6000));
        CHECK(waitUntil([&] { return attachments.recordingSeconds() >= 33; }, 35500));
        CHECK(attachments.recording());
        attachments.stopRecording();
        CHECK(waitUntil([&] { return !attachments.recording() && !attachments.voiceDraft().isEmpty(); }, 6000));
        const auto draft = attachments.voiceDraft();
        CHECK(draft.value("kind").toString() == "voice");
        QFile original(draft.value("archivePath").toString());
        CHECK(original.open(QIODevice::ReadOnly));
        const auto bytes = original.readAll();
        CHECK(NearlineAttachment::voiceContainerMatches(draft.value("name").toString(), bytes));
        CHECK(QByteArray::fromBase64(draft.value("data").toByteArray()) == bytes);
        const auto saved = directory.filePath(draft.value("name").toString());
        CHECK(attachments.save(draft, QUrl::fromLocalFile(saved)));
        QFile exported(saved);
        CHECK(exported.open(QIODevice::ReadOnly) && exported.readAll() == bytes);
        attachments.play(draft);
        CHECK(waitUntil([&] { return attachments.playbackDuration() >= 30000; }, 6000));
        std::fprintf(stdout, "Recorded %s, %lld bytes, duration %lld ms; saved exact bytes and played back.\n",
                     qPrintable(draft.value("name").toString()), static_cast<long long>(bytes.size()),
                     static_cast<long long>(attachments.playbackDuration()));
        attachments.clearVoiceDraft();
        return 0;
    }
    auto save = [&](const QVariantMap &payload) {
        QEventLoop loop;
        QString message;
        const auto connection = QObject::connect(&attachments, &Attachments::quickSaveFinished, &loop,
            [&](const QString &result) { message = result; loop.quit(); });
        if (attachments.quickSave(payload)) {
            QTimer::singleShot(4000, &loop, &QEventLoop::quit);
            loop.exec();
        }
        QObject::disconnect(connection);
        return message;
    };
    const auto read = [&](const QString &relative) {
        QFile file(directory.filePath(relative));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const QByteArray text("Nearline document test bytes");
    const auto report = QStringLiteral("گزارش.pdf");
    const QVariantMap document{{"kind", "file"}, {"name", report}, {"data", QString::fromLatin1(text.toBase64())}};
    CHECK(attachments.quickSaveLabel(document) == QStringLiteral("Save to Downloads"));
    CHECK(save(document) == QStringLiteral("Saved to Downloads."));
    CHECK(read(QStringLiteral("Downloads/") + report) == text);
    const QByteArray revised("different document bytes");
    auto duplicate = document;
    duplicate["data"] = QString::fromLatin1(revised.toBase64());
    CHECK(save(duplicate) == QStringLiteral("Saved to Downloads."));
    CHECK(read(QStringLiteral("Downloads/گزارش (1).pdf")) == revised);
    CHECK(read(QStringLiteral("Downloads/") + report) == text);

    const QByteArray folderAudio("synthetic audio bytes for routing only");
    QFile archived(directory.filePath("incoming.bin"));
    CHECK(archived.open(QIODevice::WriteOnly) && archived.write(folderAudio) == folderAudio.size());
    archived.close();
    const QVariantMap music{{"kind", "file"}, {"filename", "clip.M4A"}, {"archivePath", archived.fileName()}};
    CHECK(attachments.quickSaveLabel(music) == QStringLiteral("Save to Music"));
    CHECK(save(music) == QStringLiteral("Saved to Music."));
    CHECK(read("Music/clip.M4A") == folderAudio);
    auto originalAttachment = music;
    originalAttachment["kind"] = "room-voice";
    originalAttachment["messageId"] = "original-message";
    originalAttachment["replyTo"] = "original-reply";
    originalAttachment["senderName"] = "Private sender";
    originalAttachment["activityAuthor"] = "private-account-id";
    const auto forwarded = attachments.prepareForwardedAttachment(originalAttachment, 1024, true);
    CHECK(forwarded.value("kind").toString() == "voice" && forwarded.value("name").toString() == "clip.M4A");
    CHECK(QByteArray::fromBase64(forwarded.value("data").toByteArray()) == folderAudio);
    CHECK(forwarded.size() == 4 && !forwarded.contains("archivePath") && !forwarded.contains("senderName"));
    CHECK(attachments.prepareForwardedAttachment(originalAttachment, 1, false).isEmpty());
    const auto streamed = attachments.prepareForwardedAttachment(music, 1, true);
    CHECK(streamed.value("localSource").toUrl().toLocalFile() == QFileInfo(archived).canonicalFilePath());
    CHECK(streamed.value("name").toString() == "clip.M4A" && !streamed.contains("data"));
    const QVariantMap video{{"kind", "file"}, {"name", "movie.mp4"}, {"data", QString::fromLatin1(text.toBase64())}};
    CHECK(attachments.quickSaveLabel(video) == QStringLiteral("Save to Videos"));
    CHECK(save(video) == QStringLiteral("Saved to Videos."));
    CHECK(read("Videos/movie.mp4") == text);
    CHECK(save({{"kind", "file"}, {"name", "broken.zip"}, {"data", "not-base64"}})
        == QStringLiteral("Could not save this attachment."));
    CHECK(!QFile::exists(directory.filePath("Downloads/broken.zip")));

    QEventLoop expiry;
    bool cleared = false;
    QObject::connect(&attachments, &Attachments::stateChanged, &expiry, [&] {
        if (attachments.statusText().isEmpty()) { cleared = true; expiry.quit(); }
    });
    CHECK(attachments.save(document, QUrl::fromLocalFile(directory.filePath("save-as.pdf"))));
    CHECK(attachments.statusText() == QStringLiteral("Attachment saved.") && attachments.statusDismissible());
    QTimer::singleShot(5500, &expiry, &QEventLoop::quit);
    expiry.exec();
    CHECK(cleared && attachments.statusText().isEmpty() && !attachments.statusDismissible());
    CHECK(read("save-as.pdf") == text);
    return 0;
}
