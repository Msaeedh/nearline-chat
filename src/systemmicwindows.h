#pragma once
#include <QAudioDevice>
#include <QList>

namespace NearlineSystemMic {
// These are playback endpoints only; Windows apps record via matching CABLE Output.
QList<QAudioDevice> cablePlaybackDevices();
}
