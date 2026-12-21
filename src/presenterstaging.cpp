#include "presenterstaging.h"

#include <QDir>

namespace NearlinePresenter {
namespace {
QString extension(const QString &name) { return name.section(QLatin1Char('.'), -1).toLower(); }
}
SourceKind sourceKind(const QString &name)
{
    if (!name.contains(QLatin1Char('.'))) return SourceKind::Invalid;
    const auto ext = extension(name);
    if (ext == "pdf") return SourceKind::Pdf;
    if (ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp") return SourceKind::Photo;
    if (ext == "mp4" || ext == "webm") return SourceKind::Video;
    if (ext == "wav" || ext == "mp3" || ext == "m4a" || ext == "ogg" || ext == "flac") return SourceKind::Audio;
    return SourceKind::Invalid;
}

bool validSourceHeader(const QString &name, const QByteArray &header)
{
    const auto ext = extension(name);
    if (ext == "pdf") return header.startsWith("%PDF-");
    if (ext == "jpg" || ext == "jpeg") return header.startsWith(QByteArray::fromHex("ffd8ff"));
    if (ext == "png") return header.startsWith(QByteArray::fromHex("89504e470d0a1a0a"));
    if (ext == "webp") return header.startsWith("RIFF") && header.mid(8, 4) == "WEBP";
    if (ext == "wav") return header.startsWith("RIFF") && header.mid(8, 4) == "WAVE";
    if (ext == "mp4" || ext == "m4a") return header.mid(4, 4) == "ftyp";
    if (ext == "webm") return header.startsWith(QByteArray::fromHex("1a45dfa3"));
    if (ext == "ogg") return header.startsWith("OggS");
    if (ext == "flac") return header.startsWith("fLaC");
    if (ext == "mp3") return header.startsWith("ID3") || (header.size() >= 2
        && quint8(header[0]) == 0xff && (quint8(header[1]) & 0xe0) == 0xe0);
    return false;
}

QString PdfStaging::normalizedTitle(QString title)
{
    title = title.trimmed();
    if (sourceKind(title) == SourceKind::Invalid || title.size() < 5
        || title.size() > 150) return {};
    for (const auto c : title) {
        if (QStringLiteral(R"(<>:\/"|?*)").contains(c) || c.category() == QChar::Other_Control
            || c.category() == QChar::Other_Format || c.category() == QChar::Separator_Line
            || c.category() == QChar::Separator_Paragraph) return {};
    }
    return title;
}

bool PdfStaging::begin(const QString &title, int size)
{
    if (staged_ || size < 0 || size > MaxBytes || (size != 0 && size < 5)) return false;
    const auto name = normalizedTitle(title);
    if (name.isEmpty()) return false;
    auto directory = std::make_shared<QTemporaryDir>(QDir::temp().filePath(QStringLiteral("nearline-presenter-XXXXXX")));
    if (!directory->isValid()) return false;
    // The title is never a filename on the receiving computer.
    const auto path = directory->filePath(QStringLiteral("document.") + extension(name));
    file_.setFileName(path);
    if (!file_.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    staged_ = {std::move(directory), path, name};
    expected_ = size;
    return true;
}

bool PdfStaging::append(int offset, const QByteArray &bytes)
{
    if (!staged_ || !file_.isOpen() || offset != received_ || bytes.isEmpty() || bytes.size() > ChunkBytes
        || bytes.size() > MaxBytes - received_ || (expected_ && bytes.size() > expected_ - received_))
        return false;
    if (header_.size() < 12) {
        header_.append(bytes.first(qMin<qsizetype>(bytes.size(), 12 - header_.size())));
        if (sourceKind(staged_.title) == SourceKind::Pdf
            && !QByteArrayLiteral("%PDF-").startsWith(header_.left(5))) return false;
        if (header_.size() == 12 && !validSourceHeader(staged_.title, header_)) return false;
    }
    if (file_.write(bytes) != bytes.size()) return false;
    received_ += int(bytes.size());
    return true;
}

StagedPdf PdfStaging::finish(int size)
{
    if (!staged_ || !validSourceHeader(staged_.title, header_) || size < 5 || size != received_ || (expected_ && size != expected_)
        || !file_.flush()) return {};
    file_.close();
    if (file_.error() != QFileDevice::NoError) return {};
    auto completed = std::move(staged_);
    cancel();
    return completed;
}

void PdfStaging::cancel()
{
    file_.close();
    file_.setFileName({});
    staged_ = {};
    header_.clear();
    expected_ = received_ = 0;
}
}
