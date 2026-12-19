#include "sony/ldac/AvrcpMediaBridge.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initguid.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#ifndef WINRT_LEAN_AND_MEAN
#define WINRT_LEAN_AND_MEAN
#endif
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

#ifndef APPCOMMAND_MEDIA_FAST_FORWARD
#define APPCOMMAND_MEDIA_FAST_FORWARD 49
#endif
#ifndef APPCOMMAND_MEDIA_REWIND
#define APPCOMMAND_MEDIA_REWIND 50
#endif
#endif

namespace sony::ldac {

MediaTouchAction mapAvrcpOperationId(uint8_t operationId, bool buttonPressed) noexcept {
    if (!buttonPressed) {
        return MediaTouchAction::None;
    }

    switch (operationId) {
        case kAvrcpOpPlay:
        case kAvrcpOpPause:
            return MediaTouchAction::PlayPause;
        case kAvrcpOpForward:
            return MediaTouchAction::NextTrack;
        case kAvrcpOpBackward:
            return MediaTouchAction::PreviousTrack;
        case kAvrcpOpFastForward:
            return MediaTouchAction::FastForward;
        case kAvrcpOpRewind:
            return MediaTouchAction::Rewind;
        case kAvrcpOpStop:
            return MediaTouchAction::Stop;
        case kAvrcpOpVolumeUp:
            return MediaTouchAction::VolumeUp;
        case kAvrcpOpVolumeDown:
            return MediaTouchAction::VolumeDown;
        case kAvrcpOpMute:
            return MediaTouchAction::Mute;
        default:
            return MediaTouchAction::None;
    }
}

const char* mediaTouchActionName(MediaTouchAction action) noexcept {
    switch (action) {
        case MediaTouchAction::PlayPause:     return "PlayPause";
        case MediaTouchAction::NextTrack:     return "NextTrack";
        case MediaTouchAction::PreviousTrack: return "PreviousTrack";
        case MediaTouchAction::FastForward:   return "FastForward";
        case MediaTouchAction::Rewind:        return "Rewind";
        case MediaTouchAction::Stop:          return "Stop";
        case MediaTouchAction::VolumeUp:      return "VolumeUp";
        case MediaTouchAction::VolumeDown:    return "VolumeDown";
        case MediaTouchAction::Mute:          return "Mute";
        case MediaTouchAction::None:
        default:                              return "None";
    }
}

int64_t computeSeekTargetTicks(
    int64_t currentPositionTicks,
    int64_t minSeekTicks,
    int64_t maxSeekTicks,
    int64_t deltaTicks) noexcept
{
    if (maxSeekTicks < minSeekTicks) {
        std::swap(minSeekTicks, maxSeekTicks);
    }

    int64_t candidate = currentPositionTicks;
    if (deltaTicks > 0 && currentPositionTicks > (std::numeric_limits<int64_t>::max() - deltaTicks)) {
        candidate = std::numeric_limits<int64_t>::max();
    } else if (deltaTicks < 0 && currentPositionTicks < (std::numeric_limits<int64_t>::min() - deltaTicks)) {
        candidate = std::numeric_limits<int64_t>::min();
    } else {
        candidate = currentPositionTicks + deltaTicks;
    }

    return std::clamp(candidate, minSeekTicks, maxSeekTicks);
}

float avrcpAbsoluteVolumeToScalar(uint8_t avrcpVolume) noexcept {
    const uint8_t clamped = std::min<uint8_t>(avrcpVolume, 127u);
    return static_cast<float>(clamped) / 127.0f;
}

uint8_t scalarToAvrcpAbsoluteVolume(float scalar) noexcept {
    if (std::isnan(scalar)) {
        return 0u;
    }
    const float clamped = std::clamp(scalar, 0.0f, 1.0f);
    return static_cast<uint8_t>(std::lround(clamped * 127.0f));
}

#ifdef _WIN32

namespace {

// Context GUID used to tag volume changes written by Sony AVRCP sync so
// WindowsVolumeMonitor ignores echoes back to the headset.
constexpr GUID kSonyAvrcpVolumeEventContext = {
    0x6f39a1c4u, 0x8b1eu, 0x4c2du, {0x91u, 0xa2u, 0x55u, 0x3bu, 0x99u, 0xe4u, 0x12u, 0x07u}
};

class EndpointVolumeCallback final : public IAudioEndpointVolumeCallback {
public:
    explicit EndpointVolumeCallback(std::function<void(float, bool)> onNotify)
        : _onNotify(std::move(onNotify)) {}

    void invalidate() noexcept {
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        _onNotify = {};
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioEndpointVolumeCallback)) {
            *ppvObject = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return _refCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = _refCount.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
        if (count == 0u) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA pNotify) override {
        if (!pNotify) {
            return E_POINTER;
        }
        if (IsEqualGUID(pNotify->guidEventContext, kSonyAvrcpVolumeEventContext)) {
            return S_OK;
        }
        std::function<void(float, bool)> cb;
        {
            std::lock_guard<std::mutex> lock(_mtx);
            if (!_active || !_onNotify) {
                return S_OK;
            }
            cb = _onNotify;
        }
        cb(std::clamp(pNotify->fMasterVolume, 0.0f, 1.0f), pNotify->bMuted != FALSE);
        return S_OK;
    }

private:
    ~EndpointVolumeCallback() = default;
    std::atomic<ULONG> _refCount{1u};
    std::mutex _mtx;
    bool _active{true};
    std::function<void(float, bool)> _onNotify;
};

class DefaultEndpointNotifier final : public IMMNotificationClient {
public:
    explicit DefaultEndpointNotifier(std::function<void()> onDefaultChanged)
        : _onDefaultChanged(std::move(onDefaultChanged)) {}

    void invalidate() noexcept {
        std::lock_guard<std::mutex> lock(_mtx);
        _active = false;
        _onDefaultChanged = {};
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return _refCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = _refCount.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
        if (count == 0u) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow != eRender || (role != eConsole && role != eMultimedia)) {
            return S_OK;
        }
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(_mtx);
            if (!_active || !_onDefaultChanged) {
                return S_OK;
            }
            cb = _onDefaultChanged;
        }
        cb();
        return S_OK;
    }

private:
    ~DefaultEndpointNotifier() = default;
    std::atomic<ULONG> _refCount{1u};
    std::mutex _mtx;
    bool _active{true};
    std::function<void()> _onDefaultChanged;
};

using Microsoft::WRL::ComPtr;

struct ComScope {
    bool shouldUninit{false};
    explicit ComScope(DWORD coinitFlags = COINIT_MULTITHREADED) noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, coinitFlags);
        shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ComScope() {
        if (shouldUninit) {
            CoUninitialize();
        }
    }
};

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

WORD mediaActionToVirtualKey(MediaTouchAction action) noexcept {
    switch (action) {
        case MediaTouchAction::PlayPause:     return VK_MEDIA_PLAY_PAUSE;
        case MediaTouchAction::NextTrack:     return VK_MEDIA_NEXT_TRACK;
        case MediaTouchAction::PreviousTrack: return VK_MEDIA_PREV_TRACK;
        case MediaTouchAction::Stop:          return VK_MEDIA_STOP;
        case MediaTouchAction::VolumeUp:      return VK_VOLUME_UP;
        case MediaTouchAction::VolumeDown:    return VK_VOLUME_DOWN;
        case MediaTouchAction::Mute:          return VK_VOLUME_MUTE;
        case MediaTouchAction::None:
        default:                              return 0u;
    }
}

bool openEndpointVolume(const std::string& audioDeviceId, ComPtr<IAudioEndpointVolume>& endpointOut) noexcept {
    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        IID_PPV_ARGS(&enumerator));
    if (FAILED(hr) || !enumerator) {
        return false;
    }

    ComPtr<IMMDevice> device;
    if (!audioDeviceId.empty()) {
        const std::wstring wideId = utf8ToWide(audioDeviceId);
        if (!wideId.empty()) {
            enumerator->GetDevice(wideId.c_str(), &device);
        }
    }
    if (!device) {
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr) || !device) {
            return false;
        }
    }

    hr = device->Activate(
        __uuidof(IAudioEndpointVolume),
        CLSCTX_ALL,
        nullptr,
        reinterpret_cast<void**>(endpointOut.GetAddressOf()));
    return SUCCEEDED(hr) && endpointOut != nullptr;
}

using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

constexpr int64_t kSeekStepSeconds = 5;
constexpr auto kSeekRepeatInterval = std::chrono::milliseconds(450);
constexpr auto kMaxHoldDuration = std::chrono::seconds(30);

GlobalSystemMediaTransportControlsSession selectTargetMediaSession(
    const GlobalSystemMediaTransportControlsSessionManager& mgr)
{
    if (!mgr) {
        return GlobalSystemMediaTransportControlsSession{nullptr};
    }
    if (auto cur = mgr.GetCurrentSession()) {
        if (auto pb = cur.GetPlaybackInfo();
            pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
            return cur;
        }
    }
    for (const auto& session : mgr.GetSessions()) {
        if (auto pb = session.GetPlaybackInfo();
            pb && pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
            return session;
        }
    }
    return mgr.GetCurrentSession();
}

void sendLegacyAppCommand(bool forward) noexcept {
    if (HWND hwnd = GetForegroundWindow()) {
        const LPARAM cmd = MAKELPARAM(0, forward ? APPCOMMAND_MEDIA_FAST_FORWARD : APPCOMMAND_MEDIA_REWIND);
        SendMessageTimeoutW(hwnd, WM_APPCOMMAND, reinterpret_cast<WPARAM>(hwnd), cmd, SMTO_ABORTIFHUNG, 100, nullptr);
    }
}

class WinAvrcpSeekWorker {
public:
    static WinAvrcpSeekWorker& instance() noexcept {
        static WinAvrcpSeekWorker sInstance;
        return sInstance;
    }

    ~WinAvrcpSeekWorker() {
        {
            std::lock_guard lock(_mtx);
            _exiting = true;
            _direction = 0;
        }
        _cv.notify_all();
        if (_thread.joinable()) {
            // Avoid blocking on thread exit while CRT/WinRT tears down.
            _thread.detach();
        }
    }

    void startHold(int direction) noexcept {
        std::lock_guard lock(_mtx);
        if (_exiting) {
            return;
        }
        if (!_threadStarted) {
            try {
                _thread = std::thread(&WinAvrcpSeekWorker::_workerLoop, this);
                _threadStarted = true;
            } catch (...) {
                return;
            }
        }
        _direction = direction;
        ++_holdEpoch;
        _holdDeadline = std::chrono::steady_clock::now() + kMaxHoldDuration;
        _cv.notify_all();
    }

    void stopHold() noexcept {
        std::lock_guard lock(_mtx);
        _direction = 0;
        ++_holdEpoch;
        _cv.notify_all();
    }

private:
    struct RateOverride {
        bool active{false};
        std::wstring appId;
        double originalRate{1.0};
    };

    void _restorePlaybackRate(RateOverride& overrideState) noexcept {
        if (!overrideState.active) {
            return;
        }
        try {
            auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            if (mgr) {
                GlobalSystemMediaTransportControlsSession target{nullptr};
                if (!overrideState.appId.empty()) {
                    const winrt::hstring wanted{overrideState.appId};
                    for (const auto& session : mgr.GetSessions()) {
                        if (session.SourceAppUserModelId() == wanted) {
                            target = session;
                            break;
                        }
                    }
                }
                if (!target) {
                    target = selectTargetMediaSession(mgr);
                }
                if (target) {
                    if (auto pb = target.GetPlaybackInfo();
                        pb && pb.Controls() && pb.Controls().IsPlaybackRateEnabled()) {
                        target.TryChangePlaybackRateAsync(overrideState.originalRate).get();
                    }
                }
            }
        } catch (...) {}
        overrideState.active = false;
        overrideState.appId.clear();
        overrideState.originalRate = 1.0;
    }

    bool _performSeekStep(
        int direction,
        uint64_t epoch,
        uint64_t& trackedEpoch,
        bool& haveTrackedPosition,
        int64_t& trackedPosTicks,
        std::wstring& trackedAppId,
        RateOverride& rateOverride) noexcept
    {
        try {
            auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            auto session = selectTargetMediaSession(mgr);
            if (!session) {
                sendLegacyAppCommand(direction > 0);
                return true;
            }

            const std::wstring appId(session.SourceAppUserModelId());
            if (epoch != trackedEpoch || appId != trackedAppId) {
                trackedEpoch = epoch;
                trackedAppId = appId;
                haveTrackedPosition = false;
            }

            auto pb = session.GetPlaybackInfo();
            auto controls = pb ? pb.Controls() : nullptr;

            if (controls && controls.IsPlaybackPositionEnabled()) {
                auto timeline = session.GetTimelineProperties();
                if (timeline) {
                    const int64_t minSeek = std::max<int64_t>(0, std::max(timeline.MinSeekTime().count(), timeline.StartTime().count()));
                    const int64_t maxSeek = std::max(timeline.MaxSeekTime().count(), timeline.EndTime().count());

                    if (maxSeek > minSeek) {
                        int64_t basePos = timeline.Position().count();
                        if (!haveTrackedPosition) {
                            if (pb.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                                const auto elapsed = winrt::clock::now() - timeline.LastUpdatedTime();
                                const int64_t elapsedTicks = elapsed.count();
                                if (elapsedTicks > 0 && elapsedTicks < (60LL * kWinRtTicksPerSecond)) {
                                    double rate = 1.0;
                                    if (auto r = pb.PlaybackRate()) {
                                        rate = std::clamp(r.Value(), 0.25, 4.0);
                                    }
                                    basePos = computeSeekTargetTicks(
                                        basePos,
                                        minSeek,
                                        maxSeek,
                                        static_cast<int64_t>(static_cast<double>(elapsedTicks) * rate));
                                }
                            }
                            trackedPosTicks = basePos;
                        }

                        const int64_t deltaTicks = static_cast<int64_t>(direction) * kSeekStepSeconds * kWinRtTicksPerSecond;
                        const int64_t nextPos = computeSeekTargetTicks(trackedPosTicks, minSeek, maxSeek, deltaTicks);
                        if (session.TryChangePlaybackPositionAsync(nextPos).get()) {
                            trackedPosTicks = nextPos;
                            haveTrackedPosition = true;
                            return true;
                        }
                    }
                }
            }

            if (direction > 0 && controls && controls.IsPlaybackRateEnabled()) {
                if (!rateOverride.active) {
                    double prevRate = 1.0;
                    if (auto r = pb.PlaybackRate()) {
                        prevRate = r.Value();
                    }
                    if (session.TryChangePlaybackRateAsync(2.0).get()) {
                        rateOverride.active = true;
                        rateOverride.appId = appId;
                        rateOverride.originalRate = (prevRate > 0.0) ? prevRate : 1.0;
                        return false; // Wait silently until release to restore normal speed.
                    }
                }
                return false;
            }

            if (direction > 0 && controls && controls.IsFastForwardEnabled()) {
                session.TryFastForwardAsync().get();
                return true;
            }
            if (direction < 0 && controls && controls.IsRewindEnabled()) {
                session.TryRewindAsync().get();
                return true;
            }

            sendLegacyAppCommand(direction > 0);
            return true;
        } catch (...) {
            sendLegacyAppCommand(direction > 0);
            return true;
        }
    }

    void _workerLoop() noexcept {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (...) {}

        uint64_t trackedEpoch = 0;
        bool haveTrackedPosition = false;
        int64_t trackedPosTicks = 0;
        std::wstring trackedAppId;
        RateOverride rateOverride;

        while (true) {
            int dir = 0;
            uint64_t epoch = 0;
            bool waitIndefinitely = false;

            {
                std::unique_lock lock(_mtx);
                _cv.wait(lock, [this]() {
                    return _exiting || (_direction != 0 && std::chrono::steady_clock::now() < _holdDeadline);
                });
                if (_exiting) {
                    break;
                }
                if (_direction == 0 || std::chrono::steady_clock::now() >= _holdDeadline) {
                    _direction = 0;
                    continue;
                }
                dir = _direction;
                epoch = _holdEpoch;
            }

            const bool shouldRepeat = _performSeekStep(
                dir, epoch, trackedEpoch, haveTrackedPosition, trackedPosTicks, trackedAppId, rateOverride);

            std::unique_lock lock(_mtx);
            if (_exiting) {
                break;
            }
            if (!shouldRepeat) {
                _cv.wait(lock, [this, epoch]() {
                    return _exiting || _direction == 0 || _holdEpoch != epoch ||
                           std::chrono::steady_clock::now() >= _holdDeadline;
                });
            } else {
                _cv.wait_for(lock, kSeekRepeatInterval, [this, epoch]() {
                    return _exiting || _direction == 0 || _holdEpoch != epoch ||
                           std::chrono::steady_clock::now() >= _holdDeadline;
                });
            }

            if (rateOverride.active && (_exiting || _direction == 0 || _holdEpoch != epoch ||
                                        std::chrono::steady_clock::now() >= _holdDeadline)) {
                lock.unlock();
                _restorePlaybackRate(rateOverride);
                lock.lock();
            }

            if (!_exiting && _direction != 0 && std::chrono::steady_clock::now() >= _holdDeadline) {
                _direction = 0;
            }
            (void)waitIndefinitely;
        }

        if (rateOverride.active) {
            _restorePlaybackRate(rateOverride);
        }
        try {
            winrt::uninit_apartment();
        } catch (...) {}
    }

    std::mutex _mtx;
    std::condition_variable _cv;
    std::thread _thread;
    bool _threadStarted{false};
    bool _exiting{false};
    int _direction{0};
    uint64_t _holdEpoch{0};
    std::chrono::steady_clock::time_point _holdDeadline{};
};

bool dispatchSingleStepSeek(bool forward) noexcept {
    bool comNeedUninit = false;
    try {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            comNeedUninit = true;
        } catch (...) {}

        auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        if (auto session = selectTargetMediaSession(mgr)) {
            auto pb = session.GetPlaybackInfo();
            auto controls = pb ? pb.Controls() : nullptr;
            if (controls && controls.IsPlaybackPositionEnabled()) {
                if (auto timeline = session.GetTimelineProperties()) {
                    const int64_t minSeek = std::max<int64_t>(0, std::max(timeline.MinSeekTime().count(), timeline.StartTime().count()));
                    const int64_t maxSeek = std::max(timeline.MaxSeekTime().count(), timeline.EndTime().count());
                    if (maxSeek > minSeek) {
                        const int64_t delta = (forward ? kSeekStepSeconds : -kSeekStepSeconds) * kWinRtTicksPerSecond;
                        const int64_t nextPos = computeSeekTargetTicks(timeline.Position().count(), minSeek, maxSeek, delta);
                        if (session.TryChangePlaybackPositionAsync(nextPos).get()) {
                            if (comNeedUninit) winrt::uninit_apartment();
                            return true;
                        }
                    }
                }
            }
            if (forward && controls && controls.IsFastForwardEnabled() && session.TryFastForwardAsync().get()) {
                if (comNeedUninit) winrt::uninit_apartment();
                return true;
            }
            if (!forward && controls && controls.IsRewindEnabled() && session.TryRewindAsync().get()) {
                if (comNeedUninit) winrt::uninit_apartment();
                return true;
            }
        }
    } catch (...) {}

    if (comNeedUninit) {
        try { winrt::uninit_apartment(); } catch (...) {}
    }
    sendLegacyAppCommand(forward);
    return true;
}

} // namespace

bool handleAvrcpSeekOperation(uint8_t operationId, bool buttonPressed) noexcept {
    if (operationId != kAvrcpOpFastForward && operationId != kAvrcpOpRewind) {
        return false;
    }
    if (!buttonPressed) {
        WinAvrcpSeekWorker::instance().stopHold();
        return true;
    }
    WinAvrcpSeekWorker::instance().startHold(operationId == kAvrcpOpFastForward ? 1 : -1);
    return true;
}

void stopAvrcpSeek() noexcept {
    WinAvrcpSeekWorker::instance().stopHold();
}

bool dispatchWindowsMediaAction(MediaTouchAction action) noexcept {
    if (action == MediaTouchAction::FastForward) {
        return dispatchSingleStepSeek(true);
    }
    if (action == MediaTouchAction::Rewind) {
        return dispatchSingleStepSeek(false);
    }

    const WORD vk = mediaActionToVirtualKey(action);
    if (vk == 0u) {
        return false;
    }

    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;

    return SendInput(2u, inputs, sizeof(INPUT)) == 2u;
}

std::optional<float> getWindowsOutputVolumeScalar(const std::string& audioDeviceId) noexcept {
    ComScope com;
    ComPtr<IAudioEndpointVolume> endpointVol;
    if (!openEndpointVolume(audioDeviceId, endpointVol)) {
        return std::nullopt;
    }

    float level = 0.0f;
    if (FAILED(endpointVol->GetMasterVolumeLevelScalar(&level))) {
        return std::nullopt;
    }
    return std::clamp(level, 0.0f, 1.0f);
}

bool setWindowsOutputVolumeScalar(const std::string& audioDeviceId, float scalar) noexcept {
    if (std::isnan(scalar)) {
        return false;
    }
    const float clamped = std::clamp(scalar, 0.0f, 1.0f);

    ComScope com;
    ComPtr<IAudioEndpointVolume> endpointVol;
    if (!openEndpointVolume(audioDeviceId, endpointVol)) {
        return false;
    }

    if (clamped > 0.0f) {
        endpointVol->SetMute(FALSE, &kSonyAvrcpVolumeEventContext);
    }
    return SUCCEEDED(endpointVol->SetMasterVolumeLevelScalar(clamped, &kSonyAvrcpVolumeEventContext));
}

struct WindowsVolumeMonitor::Impl {
    std::mutex mtx;
    std::string audioDeviceId;
    WindowsVolumeChangedCallback callback;
    bool stopRequested{false};
    bool rebindRequested{false};
    HANDLE wakeEvent{nullptr};
    std::thread worker;
};

WindowsVolumeMonitor::WindowsVolumeMonitor() : _impl(std::make_unique<Impl>()) {}

WindowsVolumeMonitor::~WindowsVolumeMonitor() {
    stop();
}

bool WindowsVolumeMonitor::start(const std::string& audioDeviceId, WindowsVolumeChangedCallback cb) {
    stop();
    if (!cb) {
        return false;
    }

    _impl->wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!_impl->wakeEvent) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(_impl->mtx);
        _impl->audioDeviceId = audioDeviceId;
        _impl->callback = std::move(cb);
        _impl->stopRequested = false;
        _impl->rebindRequested = true;
    }

    Impl* impl = _impl.get();
    _impl->worker = std::thread([impl]() {
        ComScope com(COINIT_MULTITHREADED);

        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) ||
            !enumerator) {
            return;
        }

        ComPtr<IAudioEndpointVolume> boundEndpoint;
        EndpointVolumeCallback* volCb = new EndpointVolumeCallback([impl](float scalar, bool muted) {
            WindowsVolumeChangedCallback cbCopy;
            {
                std::lock_guard<std::mutex> lock(impl->mtx);
                if (impl->stopRequested || !impl->callback) {
                    return;
                }
                cbCopy = impl->callback;
            }
            cbCopy(scalar, muted);
        });

        DefaultEndpointNotifier* devNotifier = nullptr;
        std::string targetId;
        {
            std::lock_guard<std::mutex> lock(impl->mtx);
            targetId = impl->audioDeviceId;
        }
        if (targetId.empty()) {
            devNotifier = new DefaultEndpointNotifier([impl]() {
                {
                    std::lock_guard<std::mutex> lock(impl->mtx);
                    impl->rebindRequested = true;
                }
                if (impl->wakeEvent) {
                    SetEvent(impl->wakeEvent);
                }
            });
            enumerator->RegisterEndpointNotificationCallback(devNotifier);
        }

        auto attachEndpoint = [&]() {
            if (boundEndpoint) {
                boundEndpoint->UnregisterControlChangeNotify(volCb);
                boundEndpoint.Reset();
            }
            if (!openEndpointVolume(targetId, boundEndpoint) || !boundEndpoint) {
                return;
            }
            boundEndpoint->RegisterControlChangeNotify(volCb);
        };

        attachEndpoint();

        while (true) {
            const DWORD waitRes = WaitForSingleObject(impl->wakeEvent, INFINITE);
            (void)waitRes;
            bool shouldStop = false;
            bool shouldRebind = false;
            {
                std::lock_guard<std::mutex> lock(impl->mtx);
                shouldStop = impl->stopRequested;
                shouldRebind = impl->rebindRequested;
                impl->rebindRequested = false;
            }
            if (shouldStop) {
                break;
            }
            if (shouldRebind) {
                attachEndpoint();
            }
        }

        if (boundEndpoint) {
            boundEndpoint->UnregisterControlChangeNotify(volCb);
            boundEndpoint.Reset();
        }
        volCb->invalidate();
        volCb->Release();

        if (devNotifier) {
            enumerator->UnregisterEndpointNotificationCallback(devNotifier);
            devNotifier->invalidate();
            devNotifier->Release();
        }
    });

    return true;
}

void WindowsVolumeMonitor::stop() noexcept {
    if (!_impl) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(_impl->mtx);
        _impl->stopRequested = true;
        _impl->callback = {};
    }
    if (_impl->wakeEvent) {
        SetEvent(_impl->wakeEvent);
    }
    if (_impl->worker.joinable()) {
        if (std::this_thread::get_id() != _impl->worker.get_id()) {
            _impl->worker.join();
        } else {
            _impl->worker.detach();
        }
    }
    if (_impl->wakeEvent) {
        CloseHandle(_impl->wakeEvent);
        _impl->wakeEvent = nullptr;
    }
}

#else

bool handleAvrcpSeekOperation(uint8_t operationId, bool /*buttonPressed*/) noexcept {
    return operationId == kAvrcpOpFastForward || operationId == kAvrcpOpRewind;
}

void stopAvrcpSeek() noexcept {}

bool dispatchWindowsMediaAction(MediaTouchAction /*action*/) noexcept {
    return false;
}

std::optional<float> getWindowsOutputVolumeScalar(const std::string& /*audioDeviceId*/) noexcept {
    return std::nullopt;
}

bool setWindowsOutputVolumeScalar(const std::string& /*audioDeviceId*/, float /*scalar*/) noexcept {
    return false;
}

struct WindowsVolumeMonitor::Impl {};
WindowsVolumeMonitor::WindowsVolumeMonitor() = default;
WindowsVolumeMonitor::~WindowsVolumeMonitor() = default;
bool WindowsVolumeMonitor::start(const std::string&, WindowsVolumeChangedCallback) { return false; }
void WindowsVolumeMonitor::stop() noexcept {}

#endif

} // namespace sony::ldac
