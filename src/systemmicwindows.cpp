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
QString cableEndpointInstance(IMMDeviceEnumerator *enumerator, const QByteArray &qtId) {
    const auto id = QString::fromUtf8(qtId).toStdWString();
    IMMDevice *endpoint = nullptr;
    if (FAILED(enumerator->GetDevice(id.c_str(), &endpoint))) return {};
    IPropertyStore *properties = nullptr;
    const auto opened = endpoint->OpenPropertyStore(STGM_READ, &properties);
    endpoint->Release();
    if (FAILED(opened)) return {};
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
    QString match = hasInstance ? cableInstance(value.pwszVal) : QString{};
    PropVariantClear(&value);
    if (!hasInstance) {
        PROPVARIANT fallback{};
        const auto readFallback = properties->GetValue(interfaceInstanceKey, &fallback);
        match = SUCCEEDED(readFallback) && fallback.vt == VT_LPWSTR
            ? cableInstance(fallback.pwszVal) : QString{};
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
                    && !cableEndpointInstance(enumerator, device.id()).isEmpty())
                result.append(device);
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
