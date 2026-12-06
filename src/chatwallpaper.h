#pragma once

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace NearlineChatWallpaper {
inline constexpr qsizetype maxFileBytes = 15 * 1024 * 1024;

inline QString savedPath(const QString &theme) {
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return root.isEmpty() ? QString() : QDir(root).filePath(QStringLiteral("chat-wallpaper-%1.jpg").arg(theme));
}

inline bool importImage(const QUrl &url, const QString &destination) {
    QString path;
    if (url.isLocalFile()) path = url.toLocalFile();
#ifdef Q_OS_ANDROID
    else if (url.scheme() == QStringLiteral("content")) path = url.toString(QUrl::FullyEncoded);
#endif
    if (path.isEmpty() || destination.isEmpty()) return false;
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly) || source.size() > maxFileBytes) return false;
    auto bytes = source.read(maxFileBytes + 1);
    if (bytes.isEmpty() || bytes.size() > maxFileBytes) return false;
    QBuffer input(&bytes);
    if (!input.open(QIODevice::ReadOnly)) return false;
    QImageReader reader(&input);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    const auto format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "jpg") return false;
    const auto size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0 ||
        size.width() > 16384 || size.height() > 16384 ||
        qint64(size.width()) * size.height() > 32'000'000) return false;
    reader.setScaledSize(size.scaled(size.boundedTo(QSize(1920, 1920)), Qt::KeepAspectRatio));
    const auto imported = reader.read();
    if (imported.isNull()) return false;

    // Copy only pixels into a fresh RGB image, excluding camera/location metadata.
    QImage rgb(imported.size(), QImage::Format_RGB32);
    if (rgb.isNull()) return false;
    rgb.fill(Qt::black);
    QPainter painter(&rgb);
    painter.drawImage(0, 0, imported);
    painter.end();

    if (!QDir().mkpath(QFileInfo(destination).absolutePath())) return false;
    QSaveFile target(destination);
    if (!target.open(QIODevice::WriteOnly)) return false;
    target.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QImageWriter writer(&target, "jpeg");
    writer.setQuality(86);
    return writer.write(rgb) && target.commit();
}
} // namespace NearlineChatWallpaper
