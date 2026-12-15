#pragma once

#include "sony/ldac/AudioRingBuffer.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace sony::ldac {

struct AudioOutputDeviceInfo {
    std::string id;
    std::string name;
    bool isDefault{false};
};

/// Captures Windows system playback audio via WASAPI shared-mode loopback into AudioRingBuffer.
class WasapiLoopbackCapture {
public:
    WasapiLoopbackCapture() = default;
    ~WasapiLoopbackCapture();

    WasapiLoopbackCapture(const WasapiLoopbackCapture&) = delete;
    WasapiLoopbackCapture& operator=(const WasapiLoopbackCapture&) = delete;

    [[nodiscard]] static std::vector<AudioOutputDeviceInfo> enumerateOutputDevices();

    /// Starts loopback capture on the specified endpoint id (or default output when empty).
    bool start(const std::string& deviceId,
               AudioRingBuffer& targetRing,
               std::string* errorOut = nullptr);

    void stop() noexcept;

    [[nodiscard]] bool isRunning() const noexcept { return _running.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t sampleRateHz() const noexcept { return _sampleRateHz.load(std::memory_order_acquire); }
    [[nodiscard]] uint16_t sourceChannels() const noexcept { return _sourceChannels.load(std::memory_order_acquire); }

private:
    void _captureLoop(std::string deviceId, AudioRingBuffer* ring);

    std::thread _thread;
    std::atomic<bool> _stopRequested{false};
    std::atomic<bool> _running{false};
    std::atomic<uint32_t> _sampleRateHz{48000u};
    std::atomic<uint16_t> _sourceChannels{2u};
    std::atomic<bool> _initReady{false};
    bool _initSuccess{false};
    std::string _initError;
};

} // namespace sony::ldac
