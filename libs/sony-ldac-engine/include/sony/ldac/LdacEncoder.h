#pragma once

#include "sony/ldac/LdacA2dpSpec.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sony::ldac {

/// RAII C++ wrapper over upstream C libldac (encoder + ABR controller).
class LdacEncoder {
public:
    LdacEncoder() = default;
    ~LdacEncoder();

    LdacEncoder(const LdacEncoder&) = delete;
    LdacEncoder& operator=(const LdacEncoder&) = delete;

    /// Initializes or re-initializes the encoder handle for float32 stereo PCM.
    bool open(uint32_t sampleRateHz,
              uint8_t channelModeBit,
              int avdtpMtuBytes,
              LdacQualityMode qualityMode,
              std::string* errorOut = nullptr);

    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return _handle != nullptr; }
    [[nodiscard]] int pcmFramesPerCall() const noexcept;
    [[nodiscard]] int pcmFramesPerEncodedFrame() const noexcept;
    [[nodiscard]] uint32_t sampleRateHz() const noexcept { return _sampleRateHz; }
    [[nodiscard]] LdacQualityMode qualityMode() const noexcept { return _qualityMode; }
    [[nodiscard]] int currentBitrateKbps() const noexcept;

    bool setQualityMode(LdacQualityMode mode);

    /// Reports current transport queue depth when in ABR mode.
    void notifyQueueDepth(uint32_t queuedPackets);

    /// Feeds up to pcmFramesPerCall() stereo float32 frames (or fewer when draining)
    /// and returns any flushed encoded LDAC bytes + frame count.
    bool encode(std::span<const float> interleavedStereoFloat,
                std::vector<uint8_t>& outEncodedBytes,
                int& outFrameCount,
                int& outPcmFramesConsumed,
                std::string* errorOut = nullptr);

private:
    void* _handle{nullptr};
    void* _abrHandle{nullptr};
    uint32_t _sampleRateHz{96000u};
    uint8_t _channelModeBit{kLdacChannelStereo};
    int _mtuBytes{679};
    LdacQualityMode _qualityMode{LdacQualityMode::HighQuality};
};

} // namespace sony::ldac
