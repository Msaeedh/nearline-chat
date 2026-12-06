#pragma once

#include <QByteArray>
#include <QString>
#include <utility>

namespace NearlineAttachment {
inline constexpr qsizetype maxBytes = 50'000'000; // 50 MB (decimal)
inline constexpr qsizetype maxVoiceBytes = 5 * 1024 * 1024;
inline constexpr qsizetype relayInlineBytes = maxVoiceBytes;
inline constexpr qsizetype relayPartBytes = 4'500'000;
inline constexpr qsizetype relayPartChars = 4 * (relayPartBytes / 3);
inline constexpr qsizetype maxEncodedFor(qsizetype bytes) { return 4 * ((bytes + 2) / 3); }
inline constexpr qsizetype maxEncoded = 4 * ((maxBytes + 2) / 3);
// Inspect canonical base64 without materializing another encoded and decoded copy.
inline qsizetype decodedSize(QStringView data, qsizetype limit = maxBytes) {
    if (data.isEmpty() || data.size() > maxEncodedFor(limit) || data.size() % 4) return 0;
    const auto sextet = [](ushort c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    const int padding = data.back() != '=' ? 0 : data[data.size()-2] == '=' ? 2 : 1;
    const auto count = data.size() - padding;
    const auto size = (data.size() / 4) * 3 - padding;
    if (size <= 0 || size > limit) return 0;
    for (qsizetype i = 0; i < count; ++i)
        if (sextet(data[i].unicode()) < 0) return 0;
    const auto final = sextet(data[count-1].unicode());
    if ((padding == 1 && (final & 3)) || (padding == 2 && (final & 15))) return 0;
    return size;
}

inline QByteArray decode(const QString &data, qsizetype limit = maxBytes) {
    if (!decodedSize(data, limit)) return {};
    auto result = QByteArray::fromBase64Encoding(data.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    return result ? std::move(result.decoded) : QByteArray{};
}

inline bool validName(const QString &name) {
    if (name.isEmpty() || name.size() > 160 || name != name.trimmed() || name == "." || name == "..")
        return false;
    for (const auto ch : name) {
        const auto cat = ch.category();
        if (ch == '/' || ch == '\\' || ch == ':' || cat == QChar::Other_Control
            || (cat == QChar::Other_Format && ch != QChar(0x200c) && ch != QChar(0x200d)) || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph)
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
