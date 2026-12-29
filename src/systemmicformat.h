#pragma once
#include <QByteArray>
#include <QStringView>
#include <QtEndian>
#include <algorithm>

namespace NearlineSystemMic {
inline constexpr int Rate = 48000;
inline constexpr int PacketBytes = 1920; // 20 ms, mono, signed PCM16 little endian
inline constexpr int QueueLimitBytes = 8 * PacketBytes;
inline constexpr int PacketsPerSecondLimit = 96;
// A brief burst of valid frames may follow an event-loop or network stall.
// Discard excess real-time speech instead of closing a healthy connection;
// a large sustained flood is still rejected.
enum class PacketRate { Accept, Drop, Reject };
inline constexpr PacketRate packetRate(int count) {
    return count <= PacketsPerSecondLimit ? PacketRate::Accept
         : count <= 2 * PacketsPerSecondLimit ? PacketRate::Drop
         : PacketRate::Reject;
}
// A brief WLAN stall is not a request to stop the microphone. Never keep
// transmitting indefinitely if the stream ceases to deliver packets.
inline constexpr int PacketTimeoutMs = 12000;
inline constexpr bool packetTimedOut(qint64 elapsedMs) {
    return elapsedMs >= PacketTimeoutMs;
}

inline bool validPacket(const QByteArray &pcm) { return pcm.size() == PacketBytes; }

// Approximately +2.3 dB for ordinary speech. Compress only the top of
// the range, without wraparound or hard clipping on loud peaks.
inline qint16 boostedSample(qint16 sample) {
    constexpr int knee = 26000;
    const int value = int(sample) * 13 / 10;
    const int magnitude = std::abs(value);
    const int limited = magnitude <= knee ? magnitude : knee + (magnitude - knee) / 3;
    return qint16(std::clamp(value < 0 ? -limited : limited, -32768, 32767));
}

inline QByteArray stereoPacket(const QByteArray &mono, bool boost = false) {
    if (!validPacket(mono)) return {};
    QByteArray stereo(PacketBytes * 2, Qt::Uninitialized);
    for (int i = 0; i < PacketBytes; i += 2) {
        auto sample = qFromLittleEndian<qint16>(mono.constData() + i);
        if (boost) sample = boostedSample(sample);
        qToLittleEndian<qint16>(sample, stereo.data() + 2 * i);
        qToLittleEndian<qint16>(sample, stereo.data() + 2 * i + 2);
    }
    return stereo;
}

inline bool allowedHardwareId(QStringView id) {
    return id.compare(u"VBAudioVACWDM", Qt::CaseInsensitive) == 0;
}
} // namespace NearlineSystemMic
