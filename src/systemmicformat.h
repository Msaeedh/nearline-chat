#pragma once
#include <QByteArray>
#include <QStringView>

namespace NearlineSystemMic {
inline constexpr int Rate = 48000;
inline constexpr int PacketBytes = 1920; // 20 ms, mono, signed PCM16 little endian
inline constexpr int QueueLimitBytes = 5 * PacketBytes;
inline constexpr int PacketsPerSecondLimit = 96;

inline bool validPacket(const QByteArray &pcm) { return pcm.size() == PacketBytes; }

inline QByteArray stereoPacket(const QByteArray &mono) {
    if (!validPacket(mono)) return {};
    QByteArray stereo(PacketBytes * 2, Qt::Uninitialized);
    for (int i = 0; i < PacketBytes; i += 2) {
        stereo[2 * i] = stereo[2 * i + 2] = mono[i];
        stereo[2 * i + 1] = stereo[2 * i + 3] = mono[i + 1];
    }
    return stereo;
}

inline bool allowedHardwareId(QStringView id) {
    return id.compare(u"VBAudioVACWDM", Qt::CaseInsensitive) == 0;
}
} // namespace NearlineSystemMic
