#include "playbackcapture_windows.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef Q_OS_WIN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <audioclient.h>
#  include <mmdeviceapi.h>
#  include <mmreg.h>
#endif

namespace Nearline {

struct WindowsPlaybackCapture::State
{
    Format output;
    QString endpointId;
#ifdef Q_OS_WIN
    IAudioClient *audioClient = nullptr;
    IAudioCaptureClient *captureClient = nullptr;
    int sampleBits = 0;
    int sourceChannels = 0;
    int sourceStride = 0;
    bool floatingPoint = false;
    bool initializedCom = false;
    bool started = false;

    ~State()
    {
        if (started)
            audioClient->Stop();
        if (captureClient)
            captureClient->Release();
        if (audioClient)
            audioClient->Release();
        if (initializedCom)
            CoUninitialize();
    }
#endif
};

WindowsPlaybackCapture::WindowsPlaybackCapture() = default;
WindowsPlaybackCapture::~WindowsPlaybackCapture() = default;

bool WindowsPlaybackCapture::start(bool localApproval, QString *error, StartFailure *failure, const QString &selectedEndpoint)
{
    stop();
    if (error)
        error->clear();
    if (failure)
        *failure = StartFailure::None;
    const auto fail = [error, failure](const QString &message, StartFailure reason = StartFailure::CaptureFailed) {
        if (error)
            *error = message;
        if (failure)
            *failure = reason;
        return false;
    };
    if (!localApproval)
        return fail(QStringLiteral("Playback sharing needs local approval."));
#ifndef Q_OS_WIN
    Q_UNUSED(selectedEndpoint)
    return fail(QStringLiteral("Windows playback capture is unavailable on this device."));
#else
    auto next = std::make_unique<State>();
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com) && com != RPC_E_CHANGED_MODE)
        return fail(QStringLiteral("Could not initialize Windows audio."));
    next->initializedCom = SUCCEEDED(com);

    IMMDeviceEnumerator *enumerator = nullptr;
    HRESULT result = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&enumerator));
    if (FAILED(result))
        return fail(QStringLiteral("Could not open Windows audio devices."));
    IMMDevice *device = nullptr;
    const HRESULT noEndpoint = HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
    if (!selectedEndpoint.isEmpty()) {
        const auto endpointId = selectedEndpoint.toStdWString();
        result = enumerator->GetDevice(endpointId.c_str(), &device);
        DWORD state = 0;
        if (FAILED(result) || !device || FAILED(device->GetState(&state)) || state != DEVICE_STATE_ACTIVE) {
            if (device) device->Release();
            enumerator->Release();
            return fail(QStringLiteral("The saved Windows playback output is unavailable."), StartFailure::NoOutput);
        }
    } else {
        result = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
        if (result == noEndpoint || (SUCCEEDED(result) && !device))
            result = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (result == noEndpoint || (SUCCEEDED(result) && !device)) {
            // A virtual or newly connected output can be active even before a
            // default is selected. Use it only when there is no ambiguity; never
            // pick an arbitrary device and relay the wrong output.
            IMMDeviceCollection *outputs = nullptr;
            result = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &outputs);
            if (SUCCEEDED(result) && outputs) {
                UINT count = 0;
                result = outputs->GetCount(&count);
                if (SUCCEEDED(result)) result = count == 1 ? outputs->Item(0, &device) : noEndpoint;
            }
            if (outputs) outputs->Release();
        }
    }
    enumerator->Release();
    if (result == noEndpoint || (SUCCEEDED(result) && !device))
        return fail(QStringLiteral("Select a Windows playback output in Sound settings."), StartFailure::NoOutput);
    if (FAILED(result))
        return fail(QStringLiteral("Could not read the Windows playback devices."));
    LPWSTR endpointId = nullptr;
    if (SUCCEEDED(device->GetId(&endpointId)) && endpointId)
        next->endpointId = QString::fromWCharArray(endpointId);
    CoTaskMemFree(endpointId);
    result = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                              reinterpret_cast<void **>(&next->audioClient));
    device->Release();
    if (FAILED(result))
        return fail(QStringLiteral("Could not open the default playback device."));

    WAVEFORMATEX *mixRaw = nullptr;
    result = next->audioClient->GetMixFormat(&mixRaw);
    const auto freeMix = [](WAVEFORMATEX *value) { CoTaskMemFree(value); };
    const std::unique_ptr<WAVEFORMATEX, decltype(freeMix)> mix(mixRaw, freeMix);
    if (FAILED(result) || !mix)
        return fail(QStringLiteral("Could not read the Windows playback format."));

    bool integer = mix->wFormatTag == WAVE_FORMAT_PCM;
    next->floatingPoint = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        mix->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
        const auto *extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(mix.get());
        static constexpr GUID pcmGuid {0x00000001, 0x0000, 0x0010,
                                       {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        static constexpr GUID floatGuid {0x00000003, 0x0000, 0x0010,
                                         {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        integer = IsEqualGUID(extensible->SubFormat, pcmGuid);
        next->floatingPoint = IsEqualGUID(extensible->SubFormat, floatGuid);
    }
    const int bits = mix->wBitsPerSample;
    if ((!integer && !next->floatingPoint) ||
        (next->floatingPoint ? bits != 32 : (bits != 8 && bits != 16 && bits != 24 && bits != 32)) ||
        mix->nChannels < 1 || mix->nChannels > 8 ||
        mix->nSamplesPerSec < 8000 || mix->nSamplesPerSec > 192000 ||
        mix->nBlockAlign != mix->nChannels * (bits / 8))
        return fail(QStringLiteral("The default Windows playback format is not supported."));
    next->sourceChannels = mix->nChannels;
    next->sampleBits = bits;
    next->sourceStride = mix->nBlockAlign;
    next->output = {int(mix->nSamplesPerSec), std::min(int(mix->nChannels), 2)};

    constexpr REFERENCE_TIME requestedBuffer = 1000000; // 100 ms in 100 ns units.
    result = next->audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                            AUDCLNT_STREAMFLAGS_LOOPBACK,
                                            requestedBuffer, 0, mix.get(), nullptr);
    if (FAILED(result))
        return fail(QStringLiteral("Windows could not start loopback capture on this device."));
    result = next->audioClient->GetService(IID_PPV_ARGS(&next->captureClient));
    if (FAILED(result))
        return fail(QStringLiteral("Could not access the Windows playback capture stream."));
    if (FAILED(next->audioClient->Start()))
        return fail(QStringLiteral("Could not start the Windows playback capture stream."));
    next->started = true;
    m_state = std::move(next);
    return true;
#endif
}

void WindowsPlaybackCapture::stop()
{
    m_state.reset();
}

WindowsPlaybackCapture::Format WindowsPlaybackCapture::format() const
{
    return m_state ? m_state->output : Format {};
}

QString WindowsPlaybackCapture::endpointId() const {
    return m_state ? m_state->endpointId : QString{};
}

WindowsPlaybackCapture::Read WindowsPlaybackCapture::read(Packet &packet, QString *error)
{
    packet = {};
    if (error)
        error->clear();
    if (!m_state)
        return Read::Stopped;
#ifndef Q_OS_WIN
    return Read::Stopped;
#else
    const auto fail = [this, error](const QString &message) {
        stop();
        if (error)
            *error = message;
        return Read::Error;
    };
    auto &state = *m_state;
    UINT32 available = 0;
    if (FAILED(state.captureClient->GetNextPacketSize(&available)))
        return fail(QStringLiteral("Windows playback capture was interrupted."));
    if (!available)
        return Read::NoData;

    BYTE *data = nullptr;
    UINT32 frames = 0;
    DWORD flags = 0;
    const HRESULT capture = state.captureClient->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
    if (capture == AUDCLNT_S_BUFFER_EMPTY)
        return Read::NoData;
    if (FAILED(capture))
        return fail(QStringLiteral("Windows playback capture was interrupted."));
    constexpr UINT32 maxPacketFrames = 4096;
    if (frames > maxPacketFrames || (!data && !(flags & AUDCLNT_BUFFERFLAGS_SILENT) && frames)) {
        state.captureClient->ReleaseBuffer(frames);
        return fail(QStringLiteral("Windows returned an unsupported playback packet."));
    }

    packet.discontinuity = flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY;
    packet.pcm16le.resize(qsizetype(frames) * state.output.channels * 2);
    if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
        packet.pcm16le.fill('\0');
    } else {
        const int stride = state.sampleBits / 8;
        auto *dest = reinterpret_cast<unsigned char *>(packet.pcm16le.data());
        for (UINT32 i = 0; i < frames; ++i) {
            for (int c = 0; c < state.output.channels; ++c) {
                const auto *sample = data + i * state.sourceStride + c * stride;
                quint16 value;
                if (state.floatingPoint) {
                    float f;
                    std::memcpy(&f, sample, sizeof(f));
                    const float limited = std::isfinite(f) ? std::clamp(f, -1.0f, 1.0f) : 0.0f;
                    value = quint16(int(std::lround(limited * (limited < 0 ? 32768.0f : 32767.0f))));
                } else if (stride == 1) {
                    // 8-bit PCM is unsigned, with silence at 128.
                    value = quint16((int(*sample) - 128) * 256);
                } else {
                    // PCM extensible valid bits are left-aligned inside the container.
                    value = quint16(sample[stride - 2]) | (quint16(sample[stride - 1]) << 8);
                }
                *dest++ = static_cast<unsigned char>(value & 0xff);
                *dest++ = static_cast<unsigned char>(value >> 8);
            }
        }
    }
    if (FAILED(state.captureClient->ReleaseBuffer(frames))) {
        packet = {};
        return fail(QStringLiteral("Windows playback capture could not continue."));
    }
    return frames ? Read::Packet : Read::NoData;
#endif
}

} // namespace Nearline
