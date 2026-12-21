#include "presenterstaging.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#define CHECK(condition) do { if (!(condition)) { qCritical("Presenter staging check failed at %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    using namespace NearlinePresenter;
    PdfStaging upload;
    CHECK(!upload.begin("../../not.pdf", 16));
    CHECK(!upload.begin("test.txt", 16));
    CHECK(!upload.begin("large.pdf", PdfStaging::MaxBytes + 1));
    CHECK(upload.begin(QStringLiteral("نام فایل.pdf"), 12));
    CHECK(!upload.begin("another.pdf", 12));
    CHECK(!upload.append(1, "%PDF-"));
    CHECK(upload.append(0, "%PD"));
    CHECK(upload.append(3, "F-example"));
    CHECK(!upload.append(12, "extra"));
    CHECK(!upload.finish(11));
    auto staged = upload.finish(12);
    CHECK(staged && staged.title == QStringLiteral("نام فایل.pdf"));
    CHECK(QFileInfo(staged.path).fileName() == "document.pdf");
    {
        QFile f(staged.path);
        CHECK(f.open(QIODevice::ReadOnly));
        CHECK(f.readAll() == "%PDF-example");
    }
    const auto path = staged.path;
    CHECK(QFile::exists(path));
    auto lease = staged.directory;
    staged = {};
    CHECK(QFile::exists(path));
    CHECK(lease.use_count() == 1);
    lease.reset();
    CHECK(!QFile::exists(path));
    const auto prefix = QDir::temp().entryList({"nearline-presenter-*"}, QDir::Dirs);
    CHECK(upload.begin("cancel.pdf", 0));
    CHECK(!upload.append(0, "DISALLOWED"));
    upload.cancel();
    CHECK(QDir::temp().entryList({"nearline-presenter-*"}, QDir::Dirs) == prefix);
    CHECK(upload.begin("unknown.pdf", 0));
    CHECK(!upload.append(0, QByteArray(PdfStaging::ChunkBytes + 1, 'a')));
    CHECK(upload.append(0, "%PDF-fixture"));
    CHECK(upload.finish(12));
    CHECK(!upload.begin("page.html", 0));
    CHECK(!upload.begin("list.m3u", 0));
    CHECK(!upload.begin("nested/photo.png", 0));
    CHECK(sourceKind("My PHOTO.JPG") == SourceKind::Photo);
    CHECK(sourceKind("sound.m4a") == SourceKind::Audio);
    CHECK(sourceKind("movie.webm") == SourceKind::Video);
    CHECK(!validSourceHeader("fake.jpg", "<svg>"));
    const auto png = QByteArray::fromHex("89504e470d0a1a0a") + "body";
    CHECK(upload.begin("photo.png", int(png.size())));
    CHECK(upload.append(0, png.first(3)));
    CHECK(upload.append(3, png.sliced(3)));
    const auto photo = upload.finish(int(png.size()));
    CHECK(photo && QFileInfo(photo.path).fileName() == "document.png");
    CHECK(upload.begin("bad.mp4", 12));
    CHECK(!upload.append(0, "fake content"));
    upload.cancel();
    const auto audio = QByteArrayLiteral("RIFF1234WAVE");
    CHECK(upload.begin("track.wav", int(audio.size())));
    CHECK(upload.append(0, audio));
    CHECK(upload.finish(int(audio.size())));
}
