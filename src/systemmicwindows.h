#pragma once
#include <QAudioDevice>
#include <QList>
#include <QStringView>

namespace NearlineSystemMic {
// These are playback endpoints only; Windows apps record via matching CABLE Output.
QList<QAudioDevice> cablePlaybackDevices();
bool samePlaybackPath(QStringView first, QStringView second);
}
