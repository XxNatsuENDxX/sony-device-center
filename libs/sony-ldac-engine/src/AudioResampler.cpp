#include "sony/ldac/AudioResampler.h"

#include <algorithm>
#include <cmath>

namespace sony::ldac {

namespace {
float hermiteSample(float xm1, float x0, float x1, float x2, float t) noexcept {
    const float c0 = x0;
    const float c1 = 0.5f * (x1 - xm1);
    const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
    const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}
} // namespace

void AudioResampler::configure(uint32_t inputSampleRateHz, uint32_t outputSampleRateHz) {
    const uint32_t safeIn = inputSampleRateHz == 0u ? 48000u : inputSampleRateHz;
    const uint32_t safeOut = outputSampleRateHz == 0u ? 48000u : outputSampleRateHz;
    if (safeIn == _inRate && safeOut == _outRate) {
        return;
    }
    _inRate = safeIn;
    _outRate = safeOut;
    _step = static_cast<double>(_inRate) / static_cast<double>(_outRate);
    reset();
}

void AudioResampler::reset() noexcept {
    _phase = 1.0;
    _history.clear();
}

size_t AudioResampler::estimateOutputFrames(size_t inputFrames) const noexcept {
    if (_inRate == _outRate) {
        return inputFrames;
    }
    const double ratio = static_cast<double>(_outRate) / static_cast<double>(_inRate);
    return static_cast<size_t>(std::ceil(static_cast<double>(inputFrames) * ratio)) + 8u;
}

void AudioResampler::process(std::span<const float> inInterleavedStereo,
                             std::vector<float>& outInterleavedStereo) {
    outInterleavedStereo.clear();
    const size_t inputFrames = inInterleavedStereo.size() / 2u;
    if (inputFrames == 0u) {
        return;
    }

    if (_inRate == _outRate) {
        outInterleavedStereo.assign(inInterleavedStereo.begin(),
                                    inInterleavedStereo.begin() + static_cast<ptrdiff_t>(inputFrames * 2u));
        return;
    }

    if (_history.empty()) {
        // Seed initial left-edge padding with the very first frame so early taps don't dip toward zero.
        _history.push_back(inInterleavedStereo[0]);
        _history.push_back(inInterleavedStereo[1]);
        _phase = 1.0;
    }

    const size_t prevHistoryFrames = _history.size() / 2u;
    _history.insert(_history.end(),
                    inInterleavedStereo.begin(),
                    inInterleavedStereo.begin() + static_cast<ptrdiff_t>(inputFrames * 2u));
    const size_t totalFrames = prevHistoryFrames + inputFrames;
    if (totalFrames < 4u) {
        return;
    }

    outInterleavedStereo.reserve(estimateOutputFrames(inputFrames) * 2u);
    const size_t limit = totalFrames - 2u;
    while (_phase < static_cast<double>(limit)) {
        const size_t idx = static_cast<size_t>(_phase);
        const float frac = static_cast<float>(_phase - static_cast<double>(idx));

        const size_t i0 = idx - 1u;
        const size_t i1 = idx;
        const size_t i2 = idx + 1u;
        const size_t i3 = idx + 2u;

        const float l = hermiteSample(_history[i0 * 2u], _history[i1 * 2u], _history[i2 * 2u], _history[i3 * 2u], frac);
        const float r = hermiteSample(_history[i0 * 2u + 1u], _history[i1 * 2u + 1u], _history[i2 * 2u + 1u], _history[i3 * 2u + 1u], frac);

        outInterleavedStereo.push_back(std::clamp(l, -1.0f, 1.0f));
        outInterleavedStereo.push_back(std::clamp(r, -1.0f, 1.0f));
        _phase += _step;
    }

    // Keep the final 3 frames so the next call has continuous Hermite neighbors [idx-1..idx+2].
    const size_t keepFrames = 3u;
    if (totalFrames > keepFrames) {
        const size_t consumedFrames = totalFrames - keepFrames;
        _history.erase(_history.begin(), _history.begin() + static_cast<ptrdiff_t>(consumedFrames * 2u));
        _phase -= static_cast<double>(consumedFrames);
        if (_phase < 1.0) {
            _phase = 1.0;
        }
    }
}

} // namespace sony::ldac
