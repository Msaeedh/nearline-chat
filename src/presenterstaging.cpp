#include "presenterstaging.h"

#include <QDir>

namespace NearlinePresenter {
QString PdfStaging::normalizedTitle(QString title)
{
    title = title.trimmed();
    if (!title.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive) || title.size() < 5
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
    const auto path = directory->filePath(QStringLiteral("document.pdf"));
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
    if (header_.size() < 5) {
        header_.append(bytes.first(qMin<qsizetype>(bytes.size(), 5 - header_.size())));
        if (!QByteArrayLiteral("%PDF-").startsWith(header_)) return false;
    }
    if (file_.write(bytes) != bytes.size()) return false;
    received_ += int(bytes.size());
    return true;
}

StagedPdf PdfStaging::finish(int size)
{
    if (!staged_ || size < 5 || size != received_ || (expected_ && size != expected_)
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
