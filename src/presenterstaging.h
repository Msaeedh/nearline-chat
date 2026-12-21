#pragma once

#include <QFile>
#include <QTemporaryDir>
#include <memory>

namespace NearlinePresenter {

enum class SourceKind { Invalid, Pdf, Photo, Video, Audio };
SourceKind sourceKind(const QString &name);
bool validSourceHeader(const QString &name, const QByteArray &header);

struct StagedPdf {
    std::shared_ptr<QTemporaryDir> directory;
    QString path;
    QString title;
    explicit operator bool() const { return bool(directory); }
};

class PdfStaging final {
public:
    ~PdfStaging() { cancel(); }
    static constexpr int MaxBytes = 80 * 1024 * 1024;
    static constexpr int ChunkBytes = 64 * 1024;
    static QString normalizedTitle(QString title);
    bool begin(const QString &title, int size);  // size 0: source length unavailable
    bool append(int offset, const QByteArray &bytes);
    StagedPdf finish(int size);
    int received() const { return received_; }
    void cancel();
private:
    QFile file_;
    StagedPdf staged_;
    QByteArray header_;
    int expected_ = 0, received_ = 0;
};
}
