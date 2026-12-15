#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct IMFTransform;

namespace sony::ldac {

/// RAII wrapper around Windows Media Foundation's built-in AAC-LC encoder MFT.
/// Produces raw AAC-LC access units (no ADTS/LOAS header) suitable for RFC 3016 LATM A2DP packing.
class AacEncoder {
public:
    AacEncoder() = default;
    ~AacEncoder();

    AacEncoder(const AacEncoder&) = delete;
    AacEncoder& operator=(const AacEncoder&) = delete;

    bool open(uint32_t sampleRateHz, uint32_t targetBitrateBps, std::string* errorOut = nullptr);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return _mft != nullptr; }
    [[nodiscard]] uint32_t sampleRateHz() const noexcept { return _sampleRateHz; }
    [[nodiscard]] uint32_t activeBitrateBps() const noexcept { return _activeBitrateBps; }
    [[nodiscard]] static constexpr size_t pcmFramesPerAccessUnit() noexcept { return 1024u; }

    /// Feeds one 1024-frame stereo float32 block (2048 floats) and collects any produced raw AAC frames.
    bool encode(std::span<const float> interleavedStereoPcm,
                std::vector<std::vector<uint8_t>>& outRawAacFrames,
                std::string* errorOut = nullptr);

    /// Drains any buffered AAC access units at stream end.
    bool flush(std::vector<std::vector<uint8_t>>& outRawAacFrames,
               std::string* errorOut = nullptr);

private:
    bool _drainOutput(std::vector<std::vector<uint8_t>>& outRawAacFrames, std::string* errorOut);

    IMFTransform* _mft{nullptr};
    uint32_t _sampleRateHz{48000u};
    uint32_t _activeBitrateBps{0u};
    int64_t _sampleTimeHns{0};
    bool _comInitialized{false};
    bool _mfStarted{false};
};

} // namespace sony::ldac
