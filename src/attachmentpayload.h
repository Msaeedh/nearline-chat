#pragma once

#include <QByteArray>
#include <QString>
#include <utility>

namespace NearlineAttachment {
inline constexpr qsizetype maxBytes = 5 * 1024 * 1024;
inline constexpr qsizetype maxEncoded = 4 * ((maxBytes + 2) / 3);
inline QByteArray decode(const QString &data) {
    if (data.isEmpty() || data.size() > maxEncoded || data.size() % 4) return {};
    const auto encoded = data.toLatin1();
    auto result = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (!result || result.decoded.isEmpty() || result.decoded.size() > maxBytes
        || result.decoded.toBase64() != encoded) return {};
    return std::move(result.decoded);
}

inline bool validName(const QString &name) {
    if (name.isEmpty() || name.size() > 160 || name != name.trimmed() || name == "." || name == "..")
        return false;
    for (const auto ch : name) {
        const auto cat = ch.category();
        if (ch == '/' || ch == '\\' || ch == ':' || cat == QChar::Other_Control
            || cat == QChar::Other_Format || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph)
            return false;
    }
    return true;
}

inline bool validVoiceName(const QString &name) {
    return validName(name) && (name.endsWith(QStringLiteral(".m4a"), Qt::CaseInsensitive)
                              || name.endsWith(QStringLiteral(".wav"), Qt::CaseInsensitive));
}

inline bool voiceContainerMatches(const QString &name, const QByteArray &bytes) {
    if (name.endsWith(QStringLiteral(".wav"), Qt::CaseInsensitive))
        return bytes.size() >= 44 && bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WAVE";
    if (name.endsWith(QStringLiteral(".m4a"), Qt::CaseInsensitive))
        return bytes.size() >= 16 && bytes.mid(4, 4) == "ftyp";
    return false;
}

} // namespace NearlineAttachment
