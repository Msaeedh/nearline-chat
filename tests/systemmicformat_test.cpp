#include "systemmicformat.h"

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
    if (!allowedHardwareId(u"VBAudioVACWDM") || !allowedHardwareId(u"vbaudiovacwdm")
        || allowedHardwareId(u"not VBAudioVACWDM") || allowedHardwareId(u"VBAudioVACAWDM")
        || allowedHardwareId(u"CABLE Input (VB-Audio Virtual Cable)")) return 4;
    return 0;
}
