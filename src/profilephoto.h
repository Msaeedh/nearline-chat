#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace NearlineProfilePhoto {
inline constexpr qsizetype maxFileBytes = 12 * 1024 * 1024;
inline constexpr qsizetype maxSavedBytes = 512 * 1024;
inline constexpr int photoSide = 256;

inline QString savedPath() {
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return root.isEmpty() ? QString() : QDir(root).filePath(QStringLiteral("profile-photo.png"));
}

inline QUrl imageUrl(const QByteArray &png) {
    return png.isEmpty() ? QUrl()
        : QUrl(QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64()));
}

inline QByteArray load() {
    QFile file(savedPath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.read(maxSavedBytes + 1);
    return bytes.size() <= maxSavedBytes && bytes.startsWith("\x89PNG\r\n\x1a\n") ? bytes : QByteArray();
}

inline QByteArray prepare(const QUrl &url) {
    QString path;
    if (url.isLocalFile()) path = url.toLocalFile();
#ifdef Q_OS_ANDROID
    else if (url.scheme() == QStringLiteral("content")) path = url.toString(QUrl::FullyEncoded);
#endif
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxFileBytes) return {};
    auto bytes = file.read(maxFileBytes + 1);
    if (bytes.isEmpty() || bytes.size() > maxFileBytes) return {};

    QBuffer input(&bytes);
    if (!input.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&input);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const auto format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "jpg") return {};
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0
        || size.width() > 16384 || size.height() > 16384
        || qint64(size.width()) * size.height() > 32'000'000) return {};
    // Scale during decoding when the image plugin supports it. The limit
    // above also bounds allocations for plugins that scale after decoding.
    if (qMax(size.width(), size.height()) > 1024)
        reader.setScaledSize(size.scaled(1024, 1024, Qt::KeepAspectRatio));
    const auto image = reader.read();
    if (image.isNull()) return {};

    const int side = qMin(image.width(), image.height());
    const QRect crop((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    const auto square = image.copy(crop).scaled(photoSide, photoSide, Qt::IgnoreAspectRatio,
        Qt::SmoothTransformation);
    // Construct a fresh image to leave camera metadata behind. The transparent
    // corners match the built-in avatar tile, including on the software renderer.
    QImage avatar(photoSide, photoSide, QImage::Format_ARGB32_Premultiplied);
    avatar.fill(Qt::transparent);
    {
        QPainter paint(&avatar);
        paint.setRenderHint(QPainter::Antialiasing);
        QPainterPath shape;
        shape.addRoundedRect(QRectF(avatar.rect()), photoSide * 0.29, photoSide * 0.29);
        paint.setBrushOrigin(0, 0);
        paint.fillPath(shape, QBrush(square));
    }
    QByteArray png;
    QBuffer output(&png);
    if (!output.open(QIODevice::WriteOnly) || !QImageWriter(&output, "png").write(avatar)
        || png.size() > maxSavedBytes) return {};
    return png;
}

inline bool save(const QByteArray &png) {
    const auto path = savedPath();
    if (path.isEmpty()) return false;
    if (png.isEmpty()) return !QFile::exists(path) || QFile::remove(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return file.write(png) == png.size() && file.commit();
}
} // namespace NearlineProfilePhoto
