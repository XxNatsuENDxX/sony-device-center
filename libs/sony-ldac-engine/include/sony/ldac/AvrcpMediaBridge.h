#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace sony::ldac {

/// High-level Windows media/volume action triggered by AVRCP headphone touch gestures.
enum class MediaTouchAction {
    None = 0,
    PlayPause,
    NextTrack,
    PreviousTrack,
    Stop,
    FastForward,
    Rewind,
    VolumeUp,
    VolumeDown,
    Mute
};

// AVRCP Pass-Through operation IDs (matches BTstack avrcp_operation_id_t in classic/avrcp.h).
inline constexpr uint8_t kAvrcpOpVolumeUp = 0x41u;
inline constexpr uint8_t kAvrcpOpVolumeDown = 0x42u;
inline constexpr uint8_t kAvrcpOpMute = 0x43u;
inline constexpr uint8_t kAvrcpOpPlay = 0x44u;
inline constexpr uint8_t kAvrcpOpStop = 0x45u;
inline constexpr uint8_t kAvrcpOpPause = 0x46u;
inline constexpr uint8_t kAvrcpOpRewind = 0x48u;
inline constexpr uint8_t kAvrcpOpFastForward = 0x49u;
inline constexpr uint8_t kAvrcpOpForward = 0x4Bu;
inline constexpr uint8_t kAvrcpOpBackward = 0x4Cu;

inline constexpr int64_t kWinRtTicksPerSecond = 10'000'000LL;

/// Map an incoming AVRCP Pass-Through operation to a Windows media action on key press.
[[nodiscard]] MediaTouchAction mapAvrcpOperationId(uint8_t operationId, bool buttonPressed) noexcept;

/// Return a short ASCII label describing a MediaTouchAction for diagnostics.
[[nodiscard]] const char* mediaTouchActionName(MediaTouchAction action) noexcept;

/// Convert AVRCP Absolute Volume (0..127) to a normalized WASAPI scalar in [0.0, 1.0].
[[nodiscard]] float avrcpAbsoluteVolumeToScalar(uint8_t avrcpVolume) noexcept;

/// Convert a normalized WASAPI volume scalar [0.0, 1.0] to AVRCP Absolute Volume (0..127).
[[nodiscard]] uint8_t scalarToAvrcpAbsoluteVolume(float scalar) noexcept;

/// Compute a clamped WinRT timeline target position in 100ns ticks without overflow.
[[nodiscard]] int64_t computeSeekTargetTicks(
    int64_t currentPositionTicks,
    int64_t minSeekTicks,
    int64_t maxSeekTicks,
    int64_t deltaTicks) noexcept;

/// Handle continuous AVRCP Fast-Forward (0x49) / Rewind (0x48) press and release asynchronously.
/// Safe to call from the real-time BTstack run loop without blocking audio streaming.
bool handleAvrcpSeekOperation(uint8_t operationId, bool buttonPressed) noexcept;

/// Stop any active AVRCP Fast-Forward / Rewind seek hold and restore normal playback rate.
void stopAvrcpSeek() noexcept;

/// Inject the matching Windows virtual media/volume key press+release via SendInput.
bool dispatchWindowsMediaAction(MediaTouchAction action) noexcept;

/// Query the current master volume scalar [0.0, 1.0] for the given WASAPI output endpoint (or default render device).
[[nodiscard]] std::optional<float> getWindowsOutputVolumeScalar(const std::string& audioDeviceId) noexcept;

/// Set the master volume scalar [0.0, 1.0] on the given WASAPI output endpoint (or default render device).
bool setWindowsOutputVolumeScalar(const std::string& audioDeviceId, float scalar) noexcept;

/// Callback invoked on Windows master volume changes that were not triggered by Sony AVRCP sync.
using WindowsVolumeChangedCallback = std::function<void(float scalar, bool muted)>;

/// Watches the active Windows render endpoint volume via WASAPI callbacks and notifies
/// listeners when the user or OS alters the system volume.
class WindowsVolumeMonitor {
public:
    WindowsVolumeMonitor();
    ~WindowsVolumeMonitor();

    WindowsVolumeMonitor(const WindowsVolumeMonitor&) = delete;
    WindowsVolumeMonitor& operator=(const WindowsVolumeMonitor&) = delete;

    bool start(const std::string& audioDeviceId, WindowsVolumeChangedCallback cb);
    void stop() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace sony::ldac
