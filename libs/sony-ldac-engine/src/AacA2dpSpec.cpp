#include "sony/ldac/AacA2dpSpec.h"

#include <algorithm>

namespace sony::ldac {

namespace {

class BitWriter {
public:
    explicit BitWriter(std::vector<uint8_t>& out) : _out(out) {
        _out.clear();
    }

    void writeBits(uint32_t value, int bitCount) {
        for (int shift = bitCount - 1; shift >= 0; --shift) {
            const uint8_t bit = static_cast<uint8_t>((value >> shift) & 0x01u);
            _currentByte = static_cast<uint8_t>((_currentByte << 1) | bit);
            ++_bitsInByte;
            if (_bitsInByte == 8) {
                _out.push_back(_currentByte);
                _currentByte = 0;
                _bitsInByte = 0;
            }
        }
    }

    void writeBytes(std::span<const uint8_t> bytes) {
        if (_bitsInByte == 0) {
            _out.insert(_out.end(), bytes.begin(), bytes.end());
            return;
        }
        for (uint8_t b : bytes) {
            writeBits(b, 8);
        }
    }

    void byteAlign() {
        if (_bitsInByte > 0) {
            _currentByte = static_cast<uint8_t>(_currentByte << (8 - _bitsInByte));
            _out.push_back(_currentByte);
            _currentByte = 0;
            _bitsInByte = 0;
        }
    }

private:
    std::vector<uint8_t>& _out;
    uint8_t _currentByte{0};
    int _bitsInByte{0};
};

} // namespace

std::array<uint8_t, kAacCodecInfoSize> buildLocalAacCapabilities() noexcept {
    // Byte 0: MPEG-2 AAC LC (0x80) | MPEG-4 AAC LC (0x40), DRC = 0
    // Byte 1: 44.1 kHz (bit 0 = 0x01 in byte 1 -> bitmap bit 4)
    // Byte 2: 48 kHz (0x80) | 2 channels stereo (0x04)
    // Bytes 3..5: VBR supported (0x80) | max bitrate 320000 bps (0x04E200)
    return {0xC0u, 0x01u, 0x84u, 0x84u, 0xE2u, 0x00u};
}

uint32_t selectWindowsMfAacBitrateBps(
    uint32_t remoteMaxBitrateBps,
    uint32_t maxMediaPayloadBytes,
    uint32_t sampleRateHz) noexcept {
    constexpr std::array<uint32_t, 4> kSupportedBitrates = {192000u, 160000u, 128000u, 96000u};

    uint32_t effectiveCap = 192000u;
    if (remoteMaxBitrateBps > 0u) {
        effectiveCap = std::min(effectiveCap, remoteMaxBitrateBps);
    }

    if (maxMediaPayloadBytes > 32u && sampleRateHz > 0u) {
        const uint64_t mtuCap =
            (static_cast<uint64_t>(maxMediaPayloadBytes - 16u) * 8ull * static_cast<uint64_t>(sampleRateHz) * 85ull) /
            (static_cast<uint64_t>(kAacPcmFramesPerAccessUnit) * 100ull);
        if (mtuCap > 0u) {
            effectiveCap = static_cast<uint32_t>(std::min<uint64_t>(effectiveCap, mtuCap));
        }
    }

    for (uint32_t candidate : kSupportedBitrates) {
        if (candidate <= effectiveCap) {
            return candidate;
        }
    }
    return 96000u;
}

std::optional<AacNegotiatedConfig> negotiateAacConfig(
    const AacRemoteCapabilities& remote,
    uint32_t preferredSampleRateHz,
    uint32_t maxMediaPayloadBytes) noexcept {
    if ((remote.channelsBitmap & kAacEventChanStereo) == 0u) {
        return std::nullopt;
    }

    AacObjectType objectType = AacObjectType::Mpeg2Lc;
    if ((remote.objectTypeBitmap & kAacEventObjMpeg2Lc) != 0u) {
        objectType = AacObjectType::Mpeg2Lc;
    } else if ((remote.objectTypeBitmap & kAacEventObjMpeg4Lc) != 0u) {
        objectType = AacObjectType::Mpeg4Lc;
    } else {
        return std::nullopt;
    }

    const bool has441 = (remote.samplingFrequencyBitmap & kAacEventFreq44100) != 0u;
    const bool has48 = (remote.samplingFrequencyBitmap & kAacEventFreq48000) != 0u;
    if (!has441 && !has48) {
        return std::nullopt;
    }

    uint32_t chosenRate = 0u;
    if (preferredSampleRateHz == 44100u || preferredSampleRateHz == 88200u) {
        chosenRate = has441 ? 44100u : 48000u;
    } else {
        chosenRate = has48 ? 48000u : 44100u;
    }

    AacNegotiatedConfig cfg;
    cfg.valid = true;
    cfg.objectType = objectType;
    cfg.sampleRateHz = chosenRate;
    cfg.channels = 2u;
    cfg.bitrateBps = selectWindowsMfAacBitrateBps(remote.maxBitrateBps, maxMediaPayloadBytes, chosenRate);
    cfg.vbr = false;
    return cfg;
}

bool packAacLatmRtpPayload(
    uint32_t sampleRateHz,
    uint8_t channels,
    std::span<const uint8_t> rawAacFrame,
    std::vector<uint8_t>& outPayload) {
    if (rawAacFrame.empty() || channels != 2u) {
        return false;
    }

    uint32_t freqIndex = 0u;
    if (sampleRateHz == 48000u) {
        freqIndex = 3u;
    } else if (sampleRateHz == 44100u) {
        freqIndex = 4u;
    } else {
        return false;
    }

    const size_t estLenBytes = (rawAacFrame.size() / 255u) + 1u;
    outPayload.reserve(6u + estLenBytes + rawAacFrame.size());

    BitWriter bw(outPayload);
    // AudioMuxElement(muxConfigPresent=1): useSameStreamMux = 0
    bw.writeBits(0u, 1);
    // StreamMuxConfig (audioMuxVersion = 0):
    bw.writeBits(0u, 1);    // audioMuxVersion = 0
    bw.writeBits(1u, 1);    // allStreamsSameTimeFraming = 1
    bw.writeBits(0u, 6);    // numSubFrames = 0 (1 subframe)
    bw.writeBits(0u, 4);    // numProgram = 0 (1 program)
    bw.writeBits(0u, 3);    // numLayer = 0 (1 layer)
    // AudioSpecificConfig (16 bits): AAC-LC, 48k/44.1k, stereo, GASpecificConfig=0
    bw.writeBits(2u, 5);         // audioObjectType = 2 (AAC-LC)
    bw.writeBits(freqIndex, 4);  // samplingFrequencyIndex (3=48k, 4=44.1k)
    bw.writeBits(2u, 4);         // channelConfiguration = 2 (stereo)
    bw.writeBits(0u, 3);         // GASpecificConfig: frameLengthFlag=0, dependsOnCoreCoder=0, extensionFlag=0
    // Remaining StreamMuxConfig fields
    bw.writeBits(0u, 3);     // frameLengthType = 0 (variable length)
    bw.writeBits(0xFFu, 8);  // latmBufferFullness = 0xFF
    bw.writeBits(0u, 1);     // otherDataPresent = 0
    bw.writeBits(0u, 1);     // crcCheckPresent = 0

    // PayloadLengthInfo()
    size_t rem = rawAacFrame.size();
    while (rem >= 255u) {
        bw.writeBits(0xFFu, 8);
        rem -= 255u;
    }
    bw.writeBits(static_cast<uint32_t>(rem), 8);

    // PayloadMux()
    bw.writeBytes(rawAacFrame);
    bw.byteAlign();
    return true;
}

} // namespace sony::ldac
