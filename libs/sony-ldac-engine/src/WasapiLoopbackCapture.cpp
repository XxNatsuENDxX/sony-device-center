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
#include <atomic>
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

std::string readEndpointId(IMMDevice* dev) {
    if (!dev) {
        return {};
    }
    LPWSTR rawId = nullptr;
    std::string id;
    if (SUCCEEDED(dev->GetId(&rawId)) && rawId) {
        id = wideToUtf8(rawId);
        CoTaskMemFree(rawId);
    }
    return id;
}

ComPtr<IMMDevice> openDefaultRenderDevice(IMMDeviceEnumerator* enumerator, std::string* idOut = nullptr) {
    if (!enumerator) {
        return {};
    }
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) || !device) {
        device.Reset();
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device) {
            device.Reset();
        }
    }
    if (device && idOut) {
        *idOut = readEndpointId(device.Get());
    }
    return device;
}

class DefaultRenderNotificationClient final : public IMMNotificationClient {
public:
    DefaultRenderNotificationClient(bool trackDefault, std::atomic<bool>& rebindRequested)
        : _trackDefault(trackDefault)
        , _rebindRequested(rebindRequested) {}

    void invalidate() noexcept {
        _alive.store(false, std::memory_order_release);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const LONG count = _refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(count);
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (_alive.load(std::memory_order_acquire) &&
            _trackDefault &&
            flow == eRender &&
            (role == eMultimedia || role == eConsole)) {
            _rebindRequested.store(true, std::memory_order_release);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }

private:
    ~DefaultRenderNotificationClient() = default;

    std::atomic<LONG> _refCount{1};
    std::atomic<bool> _alive{true};
    bool _trackDefault{false};
    std::atomic<bool>& _rebindRequested;
};

class EndpointChangeNotificationClient final : public IMMNotificationClient {
public:
    explicit EndpointChangeNotificationClient(WasapiOutputDeviceMonitor::ChangedCallback onChanged)
        : _onChanged(std::move(onChanged)) {}

    void invalidate() noexcept {
        _alive.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(_cbMutex);
        _onChanged = {};
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const LONG count = _refCount.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
            return 0;
        }
        return static_cast<ULONG>(count);
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        _notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        _notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        _notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && (role == eMultimedia || role == eConsole)) {
            _notify();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }

private:
    ~EndpointChangeNotificationClient() = default;

    void _notify() {
        if (!_alive.load(std::memory_order_acquire)) {
            return;
        }
        WasapiOutputDeviceMonitor::ChangedCallback cb;
        {
            std::lock_guard<std::mutex> lock(_cbMutex);
            if (!_alive.load(std::memory_order_acquire)) {
                return;
            }
            cb = _onChanged;
        }
        if (cb) {
            cb();
        }
    }

    std::atomic<LONG> _refCount{1};
    std::atomic<bool> _alive{true};
    std::mutex _cbMutex;
    WasapiOutputDeviceMonitor::ChangedCallback _onChanged;
};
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
    (void)openDefaultRenderDevice(enumerator.Get(), &defaultId);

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

    const bool trackDefault = deviceId.empty();
    _rebindRequested.store(false, std::memory_order_release);
    auto* notifier = new DefaultRenderNotificationClient(trackDefault, _rebindRequested);
    const bool notifierRegistered = SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(notifier));

    DWORD taskIndex = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);

    bool hasOpenedOnce = false;
    std::vector<float> stereoScratch;

    while (!_stopRequested.load(std::memory_order_acquire)) {
        _rebindRequested.store(false, std::memory_order_release);

        ComPtr<IMMDevice> device;
        std::string activeEndpointId;
        if (!deviceId.empty()) {
            const std::wstring wId = utf8ToWide(deviceId);
            if (FAILED(enumerator->GetDevice(wId.c_str(), &device))) {
                device.Reset();
            } else if (device) {
                activeEndpointId = readEndpointId(device.Get());
            }
        }
        if (!device && (trackDefault || !hasOpenedOnce)) {
            device = openDefaultRenderDevice(enumerator.Get(), &activeEndpointId);
        }
        if (!device) {
            if (!hasOpenedOnce) {
                failInit("No active Windows audio playback endpoint found");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        ComPtr<IAudioClient> audioClient;
        if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(audioClient.GetAddressOf()))) ||
            !audioClient) {
            if (!hasOpenedOnce) {
                failInit("Failed to activate WASAPI IAudioClient");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        WAVEFORMATEX* mixFormat = nullptr;
        if (FAILED(audioClient->GetMixFormat(&mixFormat)) || !mixFormat) {
            if (!hasOpenedOnce) {
                failInit("Failed to query WASAPI mix format");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        const bool useFloat = isFloatFormat(mixFormat);
        const bool usePcm16 = isPcm16Format(mixFormat);
        if (!useFloat && !usePcm16) {
            CoTaskMemFree(mixFormat);
            if (!hasOpenedOnce) {
                failInit("Unsupported WASAPI loopback mix format");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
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
            if (!hasOpenedOnce) {
                failInit("IAudioClient::Initialize(LOOPBACK) failed");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        ComPtr<IAudioCaptureClient> captureClient;
        if (FAILED(audioClient->GetService(IID_PPV_ARGS(&captureClient))) || !captureClient) {
            if (!hasOpenedOnce) {
                failInit("Failed to acquire IAudioCaptureClient");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        if (FAILED(audioClient->Start())) {
            if (!hasOpenedOnce) {
                failInit("IAudioClient::Start failed");
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        _sampleRateHz.store(sampleRate, std::memory_order_release);
        _sourceChannels.store(channels, std::memory_order_release);
        _formatGeneration.fetch_add(1u, std::memory_order_release);
        _running.store(true, std::memory_order_release);

        if (!hasOpenedOnce) {
            hasOpenedOnce = true;
            _initSuccess = true;
            _initReady.store(true, std::memory_order_release);
        }

        bool rebindNow = false;
        while (!_stopRequested.load(std::memory_order_acquire)) {
            if (_rebindRequested.exchange(false, std::memory_order_acq_rel)) {
                if (trackDefault) {
                    std::string nextDefaultId;
                    ComPtr<IMMDevice> nextDefaultDev = openDefaultRenderDevice(enumerator.Get(), &nextDefaultId);
                    if (!nextDefaultDev || nextDefaultId != activeEndpointId) {
                        rebindNow = true;
                        break;
                    }
                } else {
                    rebindNow = true;
                    break;
                }
            }

            UINT32 packetLength = 0;
            const HRESULT nextHr = captureClient->GetNextPacketSize(&packetLength);
            if (FAILED(nextHr)) {
                if (nextHr == AUDCLNT_E_DEVICE_INVALIDATED) {
                    rebindNow = true;
                }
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
                    if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                        rebindNow = true;
                    }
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
                const HRESULT nextPacketHr = captureClient->GetNextPacketSize(&packetLength);
                if (FAILED(nextPacketHr)) {
                    if (nextPacketHr == AUDCLNT_E_DEVICE_INVALIDATED) {
                        rebindNow = true;
                    }
                    packetLength = 0;
                }
            }

            if (rebindNow) {
                break;
            }
        }

        audioClient->Stop();
        captureClient.Reset();
        audioClient.Reset();
        device.Reset();

        if (!rebindNow || _stopRequested.load(std::memory_order_acquire)) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    if (mmcss) {
        AvRevertMmThreadCharacteristics(mmcss);
    }
    if (notifierRegistered) {
        enumerator->UnregisterEndpointNotificationCallback(notifier);
    }
    notifier->invalidate();
    notifier->Release();
    _running.store(false, std::memory_order_release);
}

WasapiOutputDeviceMonitor::~WasapiOutputDeviceMonitor() {
    stop();
}

bool WasapiOutputDeviceMonitor::start(ChangedCallback onChanged) {
    stop();
    {
        std::lock_guard<std::mutex> lock(_mtx);
        _stopRequested = false;
        _initReady = false;
        _initSuccess = false;
    }
    _thread = std::thread(&WasapiOutputDeviceMonitor::_watchLoop, this, std::move(onChanged));

    std::unique_lock<std::mutex> lock(_mtx);
    _cv.wait(lock, [this]() { return _initReady; });
    const bool ok = _initSuccess;
    lock.unlock();

    if (!ok) {
        stop();
    }
    return ok;
}

void WasapiOutputDeviceMonitor::stop() noexcept {
    {
        std::lock_guard<std::mutex> lock(_mtx);
        _stopRequested = true;
    }
    _cv.notify_all();
    if (_thread.joinable()) {
        _thread.join();
    }
}

void WasapiOutputDeviceMonitor::_watchLoop(ChangedCallback onChanged) {
    ComScope com(COINIT_MULTITHREADED);

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator))) ||
        !enumerator) {
        std::lock_guard<std::mutex> lock(_mtx);
        _initSuccess = false;
        _initReady = true;
        _cv.notify_all();
        return;
    }

    auto* notifier = new EndpointChangeNotificationClient(std::move(onChanged));
    if (FAILED(enumerator->RegisterEndpointNotificationCallback(notifier))) {
        notifier->invalidate();
        notifier->Release();
        std::lock_guard<std::mutex> lock(_mtx);
        _initSuccess = false;
        _initReady = true;
        _cv.notify_all();
        return;
    }

    {
        std::unique_lock<std::mutex> lock(_mtx);
        _initSuccess = true;
        _initReady = true;
        _cv.notify_all();
        _cv.wait(lock, [this]() { return _stopRequested; });
    }

    enumerator->UnregisterEndpointNotificationCallback(notifier);
    notifier->invalidate();
    notifier->Release();
}

} // namespace sony::ldac
