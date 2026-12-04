#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QImageReader>
#include <QImageWriter>
#include <QUrl>

namespace SharedAvatar {
inline constexpr qsizetype maxBytes = 12 * 1024;
inline constexpr qsizetype maxEncoded = 16 * 1024;
inline QImage read(QByteArray bytes, const char *format, int maxSide) {
    QBuffer data(&bytes);
    if (!data.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&data, format);
    const auto size = reader.size();
    if (!size.isValid() || size.width() > maxSide || size.height() > maxSide) return {};
    return reader.read();
}
inline QByteArray encode(const QImage &image) {
    if (image.isNull()) return {};
    for (const int side : {192, 144, 96}) {
        auto resized = image.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        for (const int quality : {72, 54}) {
            QByteArray jpeg;
            QBuffer data(&jpeg);
            data.open(QIODevice::WriteOnly);
            QImageWriter writer(&data, "jpeg");
            writer.setQuality(quality);
            if (writer.write(resized) && jpeg.size() <= maxBytes) return jpeg;
        }
    }
    return {};
}
inline QByteArray fromLocalPng(const QUrl &url) {
    const auto text = url.toEncoded();
    static const QByteArray prefix("data:image/png;base64,");
    if (!text.startsWith(prefix) || text.size() > 730 * 1024) return {};
    const auto bytes = QByteArray::fromBase64(text.mid(prefix.size()), QByteArray::AbortOnBase64DecodingErrors);
    return encode(read(bytes, "png", 256));
}
inline QByteArray decode(const QString &value) {
    if (value.isEmpty() || value.size() > maxEncoded) return {};
    const auto bytes = QByteArray::fromBase64(value.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (bytes.size() > maxBytes || read(bytes, "jpeg", 192).isNull()) return {};
    return bytes;
}
inline QUrl url(const QByteArray &v) {
    return v.isEmpty() ? QUrl() : QUrl::fromEncoded("data:image/jpeg;base64," + v.toBase64());
}
}
