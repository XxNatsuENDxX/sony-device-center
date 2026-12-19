#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sony::ldac {

/// Lock-free single-producer / single-consumer ring buffer for interleaved stereo float frames.
class AudioRingBuffer {
public:
    static constexpr size_t kChannels = 2u;

    explicit AudioRingBuffer(size_t capacityFrames = 16384u)
        : _capacity(normalizePowerOfTwo(capacityFrames)),
          _mask(_capacity - 1u),
          _buffer(_capacity * kChannels, 0.0f) {}

    [[nodiscard]] size_t capacityFrames() const noexcept {
        return _capacity;
    }

    [[nodiscard]] size_t availableFrames() const noexcept {
        const size_t w = _writeIndex.load(std::memory_order_acquire);
        const size_t r = _readIndex.load(std::memory_order_acquire);
        return w - r;
    }

    [[nodiscard]] size_t freeFrames() const noexcept {
        return _capacity - availableFrames();
    }

    void clear() noexcept {
        _readIndex.store(0u, std::memory_order_release);
        _writeIndex.store(0u, std::memory_order_release);
    }

    /// Consumer-side flush: advances read index to current write index (SPSC-safe).
    void discardAvailable() noexcept {
        const size_t w = _writeIndex.load(std::memory_order_acquire);
        _readIndex.store(w, std::memory_order_release);
    }

    /// Producer-side write. Drops newest excess frames and increments overrun count if full.
    size_t push(const float* interleavedStereo, size_t frameCount) noexcept {
        if (!interleavedStereo || frameCount == 0u) {
            return 0u;
        }
        const size_t w = _writeIndex.load(std::memory_order_relaxed);
        const size_t r = _readIndex.load(std::memory_order_acquire);
        const size_t writable = _capacity - (w - r);
        const size_t toWrite = std::min(frameCount, writable);
        if (toWrite < frameCount) {
            _overruns.fetch_add(1u, std::memory_order_relaxed);
        }
        if (toWrite == 0u) {
            return 0u;
        }

        const size_t startIdx = w & _mask;
        const size_t firstPart = std::min(toWrite, _capacity - startIdx);
        std::memcpy(&_buffer[startIdx * kChannels],
                    interleavedStereo,
                    firstPart * kChannels * sizeof(float));
        const size_t secondPart = toWrite - firstPart;
        if (secondPart > 0u) {
            std::memcpy(&_buffer[0],
                        interleavedStereo + firstPart * kChannels,
                        secondPart * kChannels * sizeof(float));
        }
        _writeIndex.store(w + toWrite, std::memory_order_release);
        return toWrite;
    }

    /// Consumer-side read. Returns frames read (zero-pads remainder only if zeroPadShort is true).
    size_t pop(float* outInterleavedStereo, size_t frameCount, bool zeroPadShort = false) noexcept {
        if (!outInterleavedStereo || frameCount == 0u) {
            return 0u;
        }
        const size_t r = _readIndex.load(std::memory_order_relaxed);
        const size_t w = _writeIndex.load(std::memory_order_acquire);
        const size_t available = w - r;
        const size_t toRead = std::min(frameCount, available);
        if (toRead < frameCount) {
            _underruns.fetch_add(1u, std::memory_order_relaxed);
        }

        if (toRead > 0u) {
            const size_t startIdx = r & _mask;
            const size_t firstPart = std::min(toRead, _capacity - startIdx);
            std::memcpy(outInterleavedStereo,
                        &_buffer[startIdx * kChannels],
                        firstPart * kChannels * sizeof(float));
            const size_t secondPart = toRead - firstPart;
            if (secondPart > 0u) {
                std::memcpy(outInterleavedStereo + firstPart * kChannels,
                            &_buffer[0],
                            secondPart * kChannels * sizeof(float));
            }
            _readIndex.store(r + toRead, std::memory_order_release);
        }

        if (zeroPadShort && toRead < frameCount) {
            std::fill(outInterleavedStereo + toRead * kChannels,
                      outInterleavedStereo + frameCount * kChannels,
                      0.0f);
        }
        return toRead;
    }

    [[nodiscard]] uint64_t overrunCount() const noexcept {
        return _overruns.load(std::memory_order_relaxed);
    }

    [[nodiscard]] uint64_t underrunCount() const noexcept {
        return _underruns.load(std::memory_order_relaxed);
    }

    void resetStats() noexcept {
        _overruns.store(0u, std::memory_order_relaxed);
        _underruns.store(0u, std::memory_order_relaxed);
    }

private:
    static size_t normalizePowerOfTwo(size_t value) noexcept {
        size_t cap = 1024u;
        while (cap < value) {
            cap <<= 1u;
        }
        return cap;
    }

    size_t _capacity;
    size_t _mask;
    std::vector<float> _buffer;
    alignas(64) std::atomic<size_t> _writeIndex{0};
    alignas(64) std::atomic<size_t> _readIndex{0};
    std::atomic<uint64_t> _overruns{0};
    std::atomic<uint64_t> _underruns{0};
};

} // namespace sony::ldac
