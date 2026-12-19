#include "systemmicwindows.h"
#include "systemmicformat.h"
#include <QAudioFormat>
#include <QMediaDevices>

#if defined(Q_OS_WIN)
# ifndef NOMINMAX
#  define NOMINMAX
# endif
# include <windows.h>
# include <cfgmgr32.h>
# include <mmdeviceapi.h>
# include <propsys.h>
# include <array>

namespace {
bool isCableInstance(const wchar_t *instanceId) {
    if (!instanceId || !*instanceId) return false;
    DEVINST node = {};
    auto id = QString::fromWCharArray(instanceId).toStdWString();
    if (CM_Locate_DevNodeW(&node, id.data(), CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return false;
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
                         QString::fromWCharArray(values.data() + first, qsizetype(pos - first))))
                    return true;
                first = pos + 1;
            }
        }
        DEVINST parent = {};
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS || parent == node) break;
        node = parent;
    }
    return false;
}
bool isCableEndpoint(IMMDeviceEnumerator *enumerator, const QByteArray &qtId) {
    const auto id = QString::fromUtf8(qtId).toStdWString();
    IMMDevice *endpoint = nullptr;
    if (FAILED(enumerator->GetDevice(id.c_str(), &endpoint))) return false;
    IPropertyStore *properties = nullptr;
    const auto opened = endpoint->OpenPropertyStore(STGM_READ, &properties);
    endpoint->Release();
    if (FAILED(opened)) return false;
    static constexpr PROPERTYKEY instanceKey =
        {{0x78c34fc8, 0x104a, 0x4aca, {0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x57}}, 256}; // PKEY_Device_InstanceId
    // Some Windows builds return VT_EMPTY for PKEY_Device_InstanceId in
    // the audio property store. The endpoint can still expose its software
    // PnP instance as an audio-interface property. This is only a locator:
    // isCableInstance must still prove the exact driver ID in PnP ancestry.
    static constexpr PROPERTYKEY interfaceInstanceKey =
        {{0x9c119480, 0xddc2, 0x4954, {0xa1, 0x50, 0x5b, 0xd2, 0x40, 0xd4, 0x54, 0xad}}, 2};
    PROPVARIANT value{};
    const auto read = properties->GetValue(instanceKey, &value);
    const bool hasInstance = SUCCEEDED(read) && value.vt == VT_LPWSTR
        && value.pwszVal && *value.pwszVal;
    bool match = hasInstance && isCableInstance(value.pwszVal);
    PropVariantClear(&value);
    if (!hasInstance) {
        PROPVARIANT fallback{};
        const auto readFallback = properties->GetValue(interfaceInstanceKey, &fallback);
        match = SUCCEEDED(readFallback) && fallback.vt == VT_LPWSTR
            && isCableInstance(fallback.pwszVal);
        PropVariantClear(&fallback);
    }
    properties->Release();
    return match;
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
        QAudioFormat format;
        format.setSampleRate(Rate);
        format.setChannelCount(2);
        format.setSampleFormat(QAudioFormat::Int16);
        for (const auto &device : QMediaDevices::audioOutputs()) {
            if (!device.id().isEmpty() && device.isFormatSupported(format)
                    && isCableEndpoint(enumerator, device.id()))
                result.append(device);
        }
        enumerator->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
#endif
    return result;
}
