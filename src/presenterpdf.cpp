#include "presenterpdf.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QSize>
#include <QtMath>
#include <utility>

#if defined(Q_OS_WIN) && defined(_MSC_VER) && __has_include(<winrt/Windows.Data.Pdf.h>)
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#define NEARLINE_WIN_PDF 1
#endif

namespace NearlinePresenter {
bool nativePdfAvailable()
{
#ifdef NEARLINE_WIN_PDF
    return true;
#else
    return false;
#endif
}

PdfPreview renderPdf(const QString &path, int page, int width, int height)
{
#ifdef NEARLINE_WIN_PDF
    using namespace winrt;
    using namespace Windows::Data::Pdf;
    using namespace Windows::Storage;
    using namespace Windows::Storage::Streams;
    if (width < 1 || height < 1 || width > 1200 || height > 900) return {{}, {}, QStringLiteral("size")};
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable() || file.isSymLink() || file.canonicalFilePath() != file.absoluteFilePath()
        || file.absoluteFilePath().startsWith(QStringLiteral("//")) || file.suffix().compare(QStringLiteral("pdf"), Qt::CaseInsensitive)
        || file.size() < 5 || file.size() > 80LL * 1024 * 1024)
        return {{}, {}, QStringLiteral("file")};

    struct Apartment {
        Apartment() { init_apartment(apartment_type::multi_threaded); }
        ~Apartment() { uninit_apartment(); }
    };
    try {
        Apartment apartment;
        const auto localFile = StorageFile::GetFileFromPathAsync(QDir::toNativeSeparators(file.absoluteFilePath()).toStdWString()).get();
        const auto pdf = PdfDocument::LoadFromFileAsync(localFile).get();
        const uint32_t count = pdf.PageCount();
        if (count < 1 || count > 512 || page < 0 || uint32_t(page) >= count)
            return {{}, {}, QStringLiteral("pages")};

        const auto slide = pdf.GetPage(uint32_t(page));
        const auto size = slide.Size();
        if (!qIsFinite(size.Width) || !qIsFinite(size.Height) || size.Width <= 0 || size.Height <= 0)
            return {{}, {}, QStringLiteral("page size")};
        PdfPageRenderOptions options;
        const auto rendered = QSize(qBound(1, qRound(qMin(double(width), double(height) * size.Width / size.Height)), width),
                                    qBound(1, qRound(qMin(double(height), double(width) * size.Height / size.Width)), height));
        options.DestinationWidth(uint32_t(rendered.width()));
        options.DestinationHeight(uint32_t(rendered.height()));
        InMemoryRandomAccessStream buffer;
        slide.RenderToStreamAsync(buffer, options).get();
        if (buffer.Size() < 10 || buffer.Size() > 5 * 1024 * 1024)
            return {{}, {}, QStringLiteral("image size")};
        DataReader reader(buffer.GetInputStreamAt(0));
        const auto length = uint32_t(buffer.Size());
        if (reader.LoadAsync(length).get() != length)
            return {{}, {}, QStringLiteral("image data")};
        QByteArray bytes(qsizetype(length), Qt::Uninitialized);
        auto *begin = reinterpret_cast<uint8_t *>(bytes.data());
        reader.ReadBytes(array_view<uint8_t>(begin, begin + length));
        QBuffer source(&bytes);
        source.open(QIODevice::ReadOnly);
        QImageReader imageReader(&source);
        const auto pixels = imageReader.size();
        if (!pixels.isValid() || pixels.width() > width || pixels.height() > height)
            return {{}, {}, QStringLiteral("image size")};
        auto image = imageReader.read();
        if (image.isNull()) return {{}, {}, QStringLiteral("image data")};
        return {int(count), std::move(image), {}};
    } catch (const winrt::hresult_error &) {
        return {{}, {}, QStringLiteral("render")};
    }
#else
    Q_UNUSED(path)
    Q_UNUSED(page)
    Q_UNUSED(width)
    Q_UNUSED(height)
    return {{}, {}, QStringLiteral("unavailable")};
#endif
}
}
