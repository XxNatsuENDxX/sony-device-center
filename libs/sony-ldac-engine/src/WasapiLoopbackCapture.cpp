#include "sony/ldac/WasapiLoopbackCapture.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <propkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ksmedia.h>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace sony::ldac {

namespace {
struct ComScope {
    bool shouldUninit{false};
    explicit ComScope(DWORD coinitFlags = COINIT_MULTITHREADED) {
        const HRESULT hr = CoInitializeEx(nullptr, coinitFlags);
        shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ComScope() {
        if (shouldUninit) {
            CoUninitialize();
        }
    }
};

std::string wideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& str) {
    if (str.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), needed);
    return out;
}

bool isFloatFormat(const WAVEFORMATEX* wf) {
    if (!wf) {
        return false;
    }
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        return true;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) != 0;
    }
    return false;
}

bool isPcm16Format(const WAVEFORMATEX* wf) {
    if (!wf || wf->wBitsPerSample != 16) {
        return false;
    }
    if (wf->wFormatTag == WAVE_FORMAT_PCM) {
        return true;
    }
    if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(wf);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) != 0;
    }
    return false;
}

std::string readEndpointFriendlyName(IMMDevice* dev) {
    if (!dev) {
        return {};
    }
    ComPtr<IPropertyStore> props;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)) || !props) {
        return {};
    }
    PROPVARIANT varName;
    PropVariantInit(&varName);
    std::string result;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) &&
        varName.vt == VT_LPWSTR && varName.pwszVal) {
        result = wideToUtf8(varName.pwszVal);
    }
    PropVariantClear(&varName);
    return result;
}
} // namespace

WasapiLoopbackCapture::~WasapiLoopbackCapture() {
    stop();
}

std::vector<AudioOutputDeviceInfo> WasapiLoopbackCapture::enumerateOutputDevices() {
    ComScope com(COINIT_MULTITHREADED);
    std::vector<AudioOutputDeviceInfo> devices;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator))) ||
        !enumerator) {
        return devices;
    }

    std::string defaultId;
    ComPtr<IMMDevice> defaultDev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &defaultDev)) && defaultDev) {
        LPWSTR rawId = nullptr;
        if (SUCCEEDED(defaultDev->GetId(&rawId)) && rawId) {
            defaultId = wideToUtf8(rawId);
            CoTaskMemFree(rawId);
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return devices;
    }

    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return devices;
    }

    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(collection->Item(i, &dev)) || !dev) {
            continue;
        }
        LPWSTR rawId = nullptr;
        std::string id;
        if (SUCCEEDED(dev->GetId(&rawId)) && rawId) {
            id = wideToUtf8(rawId);
            CoTaskMemFree(rawId);
        }
        AudioOutputDeviceInfo info;
        info.id = id;
        info.name = readEndpointFriendlyName(dev.Get());
        if (info.name.empty()) {
            info.name = id;
        }
        info.isDefault = (!defaultId.empty() && id == defaultId);
        devices.push_back(std::move(info));
    }

    std::sort(devices.begin(), devices.end(), [](const AudioOutputDeviceInfo& a, const AudioOutputDeviceInfo& b) {
        if (a.isDefault != b.isDefault) {
            return a.isDefault > b.isDefault;
        }
        return a.name < b.name;
    });
    return devices;
}

bool WasapiLoopbackCapture::start(const std::string& deviceId,
                                  AudioRingBuffer& targetRing,
                                  std::string* errorOut) {
    stop();

    _stopRequested.store(false, std::memory_order_release);
    _initReady.store(false, std::memory_order_release);
    _initSuccess = false;
    _initError.clear();

    _thread = std::thread(&WasapiLoopbackCapture::_captureLoop, this, deviceId, &targetRing);

    while (!_initReady.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (!_initSuccess) {
        if (errorOut) {
            *errorOut = _initError;
        }
        stop();
        return false;
    }
    return true;
}

void WasapiLoopbackCapture::stop() noexcept {
    _stopRequested.store(true, std::memory_order_release);
    if (_thread.joinable()) {
        _thread.join();
    }
    _running.store(false, std::memory_order_release);
}

void WasapiLoopbackCapture::_captureLoop(std::string deviceId, AudioRingBuffer* ring) {
    ComScope com(COINIT_MULTITHREADED);

    auto failInit = [this](const std::string& msg) {
        _initError = msg;
        _initSuccess = false;
        _initReady.store(true, std::memory_order_release);
    };

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator))) ||
        !enumerator) {
        failInit("Failed to create MMDeviceEnumerator");
        return;
    }

    ComPtr<IMMDevice> device;
    if (!deviceId.empty()) {
        const std::wstring wId = utf8ToWide(deviceId);
        if (FAILED(enumerator->GetDevice(wId.c_str(), &device))) {
            device.Reset();
        }
    }
    if (!device) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) || !device) {
            failInit("No active Windows audio playback endpoint found");
            return;
        }
    }

    ComPtr<IAudioClient> audioClient;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(audioClient.GetAddressOf()))) ||
        !audioClient) {
        failInit("Failed to activate WASAPI IAudioClient");
        return;
    }

    WAVEFORMATEX* mixFormat = nullptr;
    if (FAILED(audioClient->GetMixFormat(&mixFormat)) || !mixFormat) {
        failInit("Failed to query WASAPI mix format");
        return;
    }

    const bool useFloat = isFloatFormat(mixFormat);
    const bool usePcm16 = isPcm16Format(mixFormat);
    if (!useFloat && !usePcm16) {
        CoTaskMemFree(mixFormat);
        failInit("Unsupported WASAPI loopback mix format");
        return;
    }

    const uint32_t sampleRate = mixFormat->nSamplesPerSec;
    const uint16_t channels = mixFormat->nChannels;
    const REFERENCE_TIME bufferDuration = 800000; // 80 ms

    const HRESULT initHr = audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK,
        bufferDuration,
        0,
        mixFormat,
        nullptr);
    CoTaskMemFree(mixFormat);
    mixFormat = nullptr;

    if (FAILED(initHr)) {
        failInit("IAudioClient::Initialize(LOOPBACK) failed");
        return;
    }

    ComPtr<IAudioCaptureClient> captureClient;
    if (FAILED(audioClient->GetService(IID_PPV_ARGS(&captureClient))) || !captureClient) {
        failInit("Failed to acquire IAudioCaptureClient");
        return;
    }

    if (FAILED(audioClient->Start())) {
        failInit("IAudioClient::Start failed");
        return;
    }

    _sampleRateHz.store(sampleRate, std::memory_order_release);
    _sourceChannels.store(channels, std::memory_order_release);
    _running.store(true, std::memory_order_release);
    _initSuccess = true;
    _initReady.store(true, std::memory_order_release);

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);

    std::vector<float> stereoScratch;
    while (!_stopRequested.load(std::memory_order_acquire)) {
        UINT32 packetLength = 0;
        if (FAILED(captureClient->GetNextPacketSize(&packetLength))) {
            break;
        }
        if (packetLength == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        while (packetLength > 0 && !_stopRequested.load(std::memory_order_acquire)) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            const HRESULT hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                break;
            }

            if (numFrames > 0 && ring) {
                stereoScratch.resize(static_cast<size_t>(numFrames) * 2u);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr) {
                    std::fill(stereoScratch.begin(), stereoScratch.end(), 0.0f);
                } else if (useFloat) {
                    const auto* src = reinterpret_cast<const float*>(data);
                    for (UINT32 f = 0; f < numFrames; ++f) {
                        const float l = (channels >= 1) ? src[f * channels] : 0.0f;
                        const float r = (channels >= 2) ? src[f * channels + 1] : l;
                        stereoScratch[f * 2u] = std::clamp(l, -1.0f, 1.0f);
                        stereoScratch[f * 2u + 1u] = std::clamp(r, -1.0f, 1.0f);
                    }
                } else {
                    const auto* src = reinterpret_cast<const int16_t*>(data);
                    constexpr float invScale = 1.0f / 32768.0f;
                    for (UINT32 f = 0; f < numFrames; ++f) {
                        const float l = (channels >= 1) ? static_cast<float>(src[f * channels]) * invScale : 0.0f;
                        const float r = (channels >= 2) ? static_cast<float>(src[f * channels + 1]) * invScale : l;
                        stereoScratch[f * 2u] = std::clamp(l, -1.0f, 1.0f);
                        stereoScratch[f * 2u + 1u] = std::clamp(r, -1.0f, 1.0f);
                    }
                }
                ring->push(stereoScratch.data(), numFrames);
            }

            captureClient->ReleaseBuffer(numFrames);
            if (FAILED(captureClient->GetNextPacketSize(&packetLength))) {
                packetLength = 0;
            }
        }
    }

    if (mmcss) {
        AvRevertMmThreadCharacteristics(mmcss);
    }
    audioClient->Stop();
    _running.store(false, std::memory_order_release);
}

} // namespace sony::ldac
