#pragma once

#include <QByteArray>
#include <QString>
#include <memory>

namespace Nearline {

// Pull-only capture for one explicitly approved session. Construct, use and
// destroy on the application thread; the caller owns authorization and UI.
class WindowsPlaybackCapture final
{
public:
    enum class Read { NoData, Packet, Stopped, Error };
    enum class StartFailure { None, NoOutput, CaptureFailed };
    struct Format { int sampleRate = 0; int channels = 0; };
    struct Packet {
        QByteArray pcm16le;
        bool discontinuity = false;
    };

    WindowsPlaybackCapture();
    ~WindowsPlaybackCapture();
    WindowsPlaybackCapture(const WindowsPlaybackCapture &) = delete;
    WindowsPlaybackCapture &operator=(const WindowsPlaybackCapture &) = delete;

    bool start(bool localApproval, QString *error = nullptr, StartFailure *failure = nullptr,
               const QString &selectedEndpoint = {});
    void stop();
    Format format() const;
    QString endpointId() const;
    Read read(Packet &packet, QString *error = nullptr);

private:
    struct State;
    std::unique_ptr<State> m_state;
};

} // namespace Nearline
