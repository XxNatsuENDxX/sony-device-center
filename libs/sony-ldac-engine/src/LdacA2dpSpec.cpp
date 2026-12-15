#include "sony/ldac/LdacA2dpSpec.h"

#include <array>

namespace sony::ldac {

bool LdacCapabilities::supportsSampleRate(uint32_t hz) const noexcept {
    const uint8_t bit = sampleRateToLdacMask(hz);
    return bit != 0u && (sampleRateMask & bit) != 0u;
}

bool LdacCapabilities::supportsChannelMode(uint8_t modeMask) const noexcept {
    return modeMask != 0u && (channelModeMask & modeMask) != 0u;
}

std::array<uint8_t, kLdacCodecInfoSize> buildLocalLdacCapabilities() noexcept {
    return {
        static_cast<uint8_t>(kLdacVendorId & 0xFFu),
        static_cast<uint8_t>((kLdacVendorId >> 8) & 0xFFu),
        static_cast<uint8_t>((kLdacVendorId >> 16) & 0xFFu),
        static_cast<uint8_t>((kLdacVendorId >> 24) & 0xFFu),
        static_cast<uint8_t>(kLdacCodecId & 0xFFu),
        static_cast<uint8_t>((kLdacCodecId >> 8) & 0xFFu),
        kLdacAllSampleRatesMask,
        kLdacAllChannelModesMask
    };
}

bool isLdacCodecInfo(std::span<const uint8_t> mediaCodecInfo) noexcept {
    if (mediaCodecInfo.size() < 6u) {
        return false;
    }
    const uint32_t vendorId =
        static_cast<uint32_t>(mediaCodecInfo[0]) |
        (static_cast<uint32_t>(mediaCodecInfo[1]) << 8) |
        (static_cast<uint32_t>(mediaCodecInfo[2]) << 16) |
        (static_cast<uint32_t>(mediaCodecInfo[3]) << 24);
    const uint16_t codecId = static_cast<uint16_t>(
        static_cast<uint16_t>(mediaCodecInfo[4]) |
        (static_cast<uint16_t>(mediaCodecInfo[5]) << 8));
    return vendorId == kLdacVendorId && codecId == kLdacCodecId;
}

std::optional<LdacCapabilities> parseLdacCapabilities(
    std::span<const uint8_t> mediaCodecInfo) noexcept {
    if (mediaCodecInfo.size() < kLdacCodecInfoSize || !isLdacCodecInfo(mediaCodecInfo)) {
        return std::nullopt;
    }
    LdacCapabilities caps;
    caps.vendorId = kLdacVendorId;
    caps.codecId = kLdacCodecId;
    caps.sampleRateMask = mediaCodecInfo[6] & kLdacAllSampleRatesMask;
    caps.channelModeMask = mediaCodecInfo[7] & kLdacAllChannelModesMask;
    if (!caps.isValid()) {
        return std::nullopt;
    }
    return caps;
}

std::optional<LdacNegotiatedConfig> negotiateLdacConfig(
    std::span<const uint8_t> remoteMediaCodecInfo,
    uint32_t preferredSampleRateHz,
    uint8_t preferredChannelModeMask) noexcept {
    const auto parsed = parseLdacCapabilities(remoteMediaCodecInfo);
    if (!parsed.has_value()) {
        return std::nullopt;
    }

    uint8_t chosenRateBit = sampleRateToLdacMask(preferredSampleRateHz);
    if (chosenRateBit == 0u || (parsed->sampleRateMask & chosenRateBit) == 0u) {
        chosenRateBit = 0u;
        constexpr std::array<uint8_t, 4> kFallbackOrder = {
            kLdacFreq96000, kLdacFreq48000, kLdacFreq88200, kLdacFreq44100
        };
        for (const uint8_t bit : kFallbackOrder) {
            if ((parsed->sampleRateMask & bit) != 0u) {
                chosenRateBit = bit;
                break;
            }
        }
    }
    if (chosenRateBit == 0u) {
        return std::nullopt;
    }

    uint8_t chosenChannelBit = 0u;
    if (preferredChannelModeMask != 0u &&
        (parsed->channelModeMask & preferredChannelModeMask) != 0u) {
        // Ensure a single channel bit is selected if a mask was passed.
        for (const uint8_t bit : {kLdacChannelStereo, kLdacChannelDual, kLdacChannelMono}) {
            if ((preferredChannelModeMask & bit) != 0u && (parsed->channelModeMask & bit) != 0u) {
                chosenChannelBit = bit;
                break;
            }
        }
    }
    if (chosenChannelBit == 0u) {
        for (const uint8_t bit : {kLdacChannelStereo, kLdacChannelDual, kLdacChannelMono}) {
            if ((parsed->channelModeMask & bit) != 0u) {
                chosenChannelBit = bit;
                break;
            }
        }
    }
    if (chosenChannelBit == 0u) {
        return std::nullopt;
    }

    LdacNegotiatedConfig config;
    config.mediaCodecInfo = buildLocalLdacCapabilities();
    config.mediaCodecInfo[6] = chosenRateBit;
    config.mediaCodecInfo[7] = chosenChannelBit;
    config.sampleRateBit = chosenRateBit;
    config.channelModeBit = chosenChannelBit;
    config.sampleRateHz = ldacMaskToSampleRate(chosenRateBit);
    config.valid = config.sampleRateHz != 0u;
    return config;
}

bool packLdacRtpMediaPayload(
    uint8_t frameCount,
    std::span<const uint8_t> encodedBytes,
    std::vector<uint8_t>& outPayload) {
    if (frameCount == 0u || frameCount > kLdacMaxFramesPerPacket || encodedBytes.empty()) {
        return false;
    }
    outPayload.clear();
    outPayload.reserve(1u + encodedBytes.size());
    outPayload.push_back(static_cast<uint8_t>(frameCount & 0x0Fu));
    outPayload.insert(outPayload.end(), encodedBytes.begin(), encodedBytes.end());
    return true;
}

uint8_t sampleRateToLdacMask(uint32_t sampleRateHz) noexcept {
    switch (sampleRateHz) {
        case 44100u: return kLdacFreq44100;
        case 48000u: return kLdacFreq48000;
        case 88200u: return kLdacFreq88200;
        case 96000u: return kLdacFreq96000;
        default: return 0u;
    }
}

uint32_t ldacMaskToSampleRate(uint8_t mask) noexcept {
    switch (mask) {
        case kLdacFreq44100: return 44100u;
        case kLdacFreq48000: return 48000u;
        case kLdacFreq88200: return 88200u;
        case kLdacFreq96000: return 96000u;
        default: return 0u;
    }
}

uint32_t qualityModeToBitrateKbps(
    LdacQualityMode mode,
    uint32_t sampleRateHz) noexcept {
    const bool base441 = (sampleRateHz == 44100u || sampleRateHz == 88200u);
    switch (mode) {
        case LdacQualityMode::HighQuality:
            return base441 ? 909u : 990u;
        case LdacQualityMode::Standard:
        case LdacQualityMode::Abr:
            return base441 ? 606u : 660u;
        case LdacQualityMode::Mobile:
            return base441 ? 303u : 330u;
    }
    return 660u;
}

std::string qualityModeLabel(LdacQualityMode mode) {
    switch (mode) {
        case LdacQualityMode::HighQuality: return "HQ";
        case LdacQualityMode::Standard: return "SQ";
        case LdacQualityMode::Mobile: return "MQ";
        case LdacQualityMode::Abr: return "ABR";
    }
    return "SQ";
}

} // namespace sony::ldac
