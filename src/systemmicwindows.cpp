#include "systemmicwindows.h"
#include "systemmicformat.h"
#include <QMediaDevices>

#if defined(Q_OS_WIN)
# ifndef NOMINMAX
#  define NOMINMAX
# endif
# include <windows.h>
# include <audioclient.h>
# include <cfgmgr32.h>
# include <mmdeviceapi.h>
# include <propsys.h>
# include <array>

namespace {
QString cableInstance(const wchar_t *instanceId) {
    if (!instanceId || !*instanceId) return {};
    DEVINST node = {};
    auto id = QString::fromWCharArray(instanceId).toStdWString();
    if (CM_Locate_DevNodeW(&node, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return {};
    // Query hardware IDs on PnP ancestry, never a user-renamable display label.
    for (int i = 0; i != 5; ++i) {
        std::array<wchar_t, 4096> values{};
        ULONG bytes = sizeof(values), type = 0;
        if (CM_Get_DevNode_Registry_PropertyW(node, CM_DRP_HARDWAREID, &type,
                 values.data(), &bytes, 0) == CR_SUCCESS
            && type == REG_MULTI_SZ && bytes <= sizeof(values) && bytes % sizeof(wchar_t) == 0) {
            const size_t count = bytes / sizeof(wchar_t);
            for (size_t first = 0, pos = 0; pos < count; ++pos) {
                if (values[pos]) continue;
                if (first == pos) break;
                if (NearlineSystemMic::allowedHardwareId(
                         QString::fromWCharArray(values.data() + first, qsizetype(pos - first)))) {
                    std::array<wchar_t, MAX_DEVICE_ID_LEN> instance{};
                    if (CM_Get_Device_IDW(node, instance.data(), ULONG(instance.size()), 0) == CR_SUCCESS)
                        return QString::fromWCharArray(instance.data());
                    return {};
                }
                first = pos + 1;
            }
        }
        DEVINST parent = {};
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS || parent == node) break;
        node = parent;
    }
    return {};
}
QString cableEndpointInstance(IMMDevice *endpoint) {
    IPropertyStore *properties = nullptr;
    QString match;
    if (SUCCEEDED(endpoint->OpenPropertyStore(STGM_READ, &properties))) {
        static constexpr PROPERTYKEY instanceKey =
            {{0x78c34fc8, 0x104a, 0x4aca, {0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x57}}, 256};
        static constexpr PROPERTYKEY interfaceInstanceKey =
            {{0x9c119480, 0xddc2, 0x4954, {0xa1, 0x50, 0x5b, 0xd2, 0x40, 0xd4, 0x54, 0xad}}, 2};
        for (const auto &key : {instanceKey, interfaceInstanceKey}) {
            PROPVARIANT value{};
            if (SUCCEEDED(properties->GetValue(key, &value)) && value.vt == VT_LPWSTR)
                match = cableInstance(value.pwszVal);
            PropVariantClear(&value);
            if (!match.isEmpty()) break;
        }
        properties->Release();
    }
    if (!match.isEmpty()) return match;

    // The properties may be absent or point at an intermediate device. A
    // software endpoint instance can also be found by its real Core Audio ID.
    // This is a locator only; cableInstance still requires the exact driver ID.
    LPWSTR endpointId = nullptr;
    if (SUCCEEDED(endpoint->GetId(&endpointId)) && endpointId && *endpointId) {
        const auto candidate = (QStringLiteral("SWD\\MMDEVAPI\\")
                                + QString::fromWCharArray(endpointId)).toStdWString();
        match = cableInstance(candidate.c_str());
    }
    CoTaskMemFree(endpointId);
    return match;
}

QString cableEndpointInstance(IMMDeviceEnumerator *enumerator, const QByteArray &qtId) {
    const auto id = QString::fromUtf8(qtId).toStdWString();
    IMMDevice *endpoint = nullptr;
    if (FAILED(enumerator->GetDevice(id.c_str(), &endpoint))) return {};
    const auto match = cableEndpointInstance(endpoint);
    endpoint->Release();
    return match;
}

bool readyForSharedPlayback(IMMDevice *endpoint) {
    IAudioClient *client = nullptr;
    if (FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                  reinterpret_cast<void **>(&client)))) return false;
    WAVEFORMATEX *mix = nullptr;
    const auto status = client->GetMixFormat(&mix);
    const bool ready = SUCCEEDED(status) && mix && mix->nChannels && mix->nSamplesPerSec;
    CoTaskMemFree(mix);
    client->Release();
    return ready;
}
} // namespace
#endif

QList<QAudioDevice> NearlineSystemMic::cablePlaybackDevices() {
    QList<QAudioDevice> result;
#if defined(Q_OS_WIN)
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return result;
    IMMDeviceEnumerator *enumerator = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator), reinterpret_cast<void **>(&enumerator)))) {
        for (const auto &device : QMediaDevices::audioOutputs()) {
            if (device.id().isEmpty()) continue;
            const auto id = QString::fromUtf8(device.id()).toStdWString();
            IMMDevice *endpoint = nullptr;
            if (FAILED(enumerator->GetDevice(id.c_str(), &endpoint))) continue;
            // Qt 6.8's Windows QAudioSink opens the shared-mode mix format and
            // converts the input PCM. Its generic format list is not proof
            // that a verified endpoint can or cannot play 48 kHz stereo PCM.
            if (!cableEndpointInstance(endpoint).isEmpty() && readyForSharedPlayback(endpoint))
                result.append(device);
            endpoint->Release();
        }
        enumerator->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
#endif
    return result;
}


bool NearlineSystemMic::samePlaybackPath(QStringView first, QStringView second) {
    if (first.isEmpty() || second.isEmpty()) return false;
    if (first.compare(second, Qt::CaseInsensitive) == 0) return true;
#if defined(Q_OS_WIN)
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return false;
    IMMDeviceEnumerator *enumerator = nullptr;
    bool same = false;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            __uuidof(IMMDeviceEnumerator), reinterpret_cast<void **>(&enumerator)))) {
        const auto firstCable = cableEndpointInstance(enumerator, first.toString().toUtf8());
        const auto secondCable = cableEndpointInstance(enumerator, second.toString().toUtf8());
        same = !firstCable.isEmpty() && firstCable.compare(secondCable, Qt::CaseInsensitive) == 0;
        enumerator->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return same;
#else
    return false;
#endif
}
