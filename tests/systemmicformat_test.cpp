#include "systemmicformat.h"
#include "playbackjitter.h"

int main() {
    using namespace NearlineSystemMic;
    QByteArray packet(PacketBytes, Qt::Uninitialized);
    for (int i = 0; i < PacketBytes; ++i) packet[i] = char((i * 193) & 255);
    if (!validPacket(packet) || validPacket(packet.left(PacketBytes - 2))
        || validPacket(packet + "00") || !stereoPacket({}).isEmpty()) return 1;
    const auto stereo = stereoPacket(packet);
    if (stereo.size() != 2 * PacketBytes) return 2;
    for (int i = 0; i < PacketBytes; i += 2)
        if (stereo[2*i] != packet[i] || stereo[2*i+1] != packet[i+1]
            || stereo[2*i+2] != packet[i] || stereo[2*i+3] != packet[i+1]) return 3;
    // PCM16 conversion is explicit and positive/negative samples stay symmetric.
    QByteArray voice(PacketBytes, Qt::Uninitialized);
    const qint16 samples[] = {0, 1000, -1000, 10000, -10000, 32767, -32768};
    for (int i = 0; i < PacketBytes / 2; ++i)
        qToLittleEndian<qint16>(samples[i % 7], voice.data() + 2 * i);
    const auto boosted = stereoPacket(voice, true);
    for (int i = 0; i < PacketBytes / 2; ++i) {
        const auto expected = boostedSample(samples[i % 7]);
        if (qFromLittleEndian<qint16>(boosted.constData() + 4*i) != expected
                || qFromLittleEndian<qint16>(boosted.constData() + 4*i + 2) != expected) return 11;
    }
    if (boostedSample(1000) != 1300 || boostedSample(-1000) != -1300
            || boostedSample(0) != 0 || boostedSample(32767) <= 26000
            || boostedSample(32767) >= 32767 || boostedSample(-32768) <= -32768) return 12;
    if (!allowedHardwareId(u"VBAudioVACWDM") || !allowedHardwareId(u"vbaudiovacwdm")
        || allowedHardwareId(u"not VBAudioVACWDM") || allowedHardwareId(u"VBAudioVACAWDM")
        || allowedHardwareId(u"CABLE Input (VB-Audio Virtual Cable)")) return 4;
    // A microphone frame uses the same bounded partial-write FIFO as playback.
    Nearline::PlaybackJitter mic;
    mic.reset(Rate, 2);
    for (int i = 0; i < 3; ++i)
        if (!mic.append(stereo, i * 20)) return 5;
    const auto available = mic.bytesForMs(75);
    if (mic.budget(available, 0, true, 40) <= 0) return 6;
    mic.consume(1);
    if (mic.size() != 3 * stereo.size() - 1 || mic.data()[0] != stereo[1]) return 7;
    // In a short network stall keep the same session, but bound no-data capture.
    if (packetTimedOut(5000) || packetTimedOut(PacketTimeoutMs - 1) || !packetTimedOut(PacketTimeoutMs)) return 8;
    if (packetRate(50) != PacketRate::Accept ||
        packetRate(PacketsPerSecondLimit + 1) != PacketRate::Drop ||
        packetRate(2 * PacketsPerSecondLimit + 1) != PacketRate::Reject) return 10;
    mic.reset(Rate, 2, 80, 200, 90);
    // 80 ms prebuffer, 90 ms hardware target, and 200 ms bounded queue.
    for (int i = 0; i < 3; ++i)
        if (!mic.append(stereo, i * 20)) return 13;
    if (mic.budget(mic.bytesForMs(110), 0, true, 40) != 0) return 14;
    if (!mic.append(stereo, 60) || mic.budget(mic.bytesForMs(110), 0, true, 60) != 4*stereo.size()) return 15;
    for (int i = 0; i < 12; ++i)
        if (!mic.append(stereo, 70 + i*20)) return 16;
    if (mic.size() > mic.bytesForMs(200) ||
            mic.budget(mic.bytesForMs(110), mic.bytesForMs(90), false, 300) != 0) return 17;
    mic.reset();
    if (mic.size() != 0) return 9;
    return 0;
}
