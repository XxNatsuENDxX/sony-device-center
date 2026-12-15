#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace sony::ldac {

/// Stateful interleaved-stereo float32 resampler using 4-tap cubic Hermite interpolation.
class AudioResampler {
public:
    void configure(uint32_t inputSampleRateHz, uint32_t outputSampleRateHz);
    void reset() noexcept;

    [[nodiscard]] uint32_t inputSampleRate() const noexcept { return _inRate; }
    [[nodiscard]] uint32_t outputSampleRate() const noexcept { return _outRate; }

    /// Estimates output frame count produced by converting inFrames input stereo frames.
    [[nodiscard]] size_t estimateOutputFrames(size_t inputFrames) const noexcept;

    /// Appends resampled stereo float frames to outInterleavedStereo (preserving history across calls).
    void process(std::span<const float> inInterleavedStereo,
                 std::vector<float>& outInterleavedStereo);

private:
    uint32_t _inRate{48000u};
    uint32_t _outRate{48000u};
    double _step{1.0};
    double _phase{0.0};
    std::vector<float> _history;
};

} // namespace sony::ldac
