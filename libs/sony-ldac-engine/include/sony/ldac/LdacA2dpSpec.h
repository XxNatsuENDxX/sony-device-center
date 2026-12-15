#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sony::ldac {

inline constexpr uint32_t kLdacVendorId = 0x0000012Du;
inline constexpr uint16_t kLdacCodecId = 0x00AAu;
inline constexpr size_t kLdacCodecInfoSize = 8u;

inline constexpr uint8_t kLdacFreq44100 = 0x20u;
inline constexpr uint8_t kLdacFreq48000 = 0x10u;
inline constexpr uint8_t kLdacFreq88200 = 0x08u;
inline constexpr uint8_t kLdacFreq96000 = 0x04u;
inline constexpr uint8_t kLdacAllSampleRatesMask =
    kLdacFreq44100 | kLdacFreq48000 | kLdacFreq88200 | kLdacFreq96000;

inline constexpr uint8_t kLdacChannelMono = 0x04u;
inline constexpr uint8_t kLdacChannelDual = 0x02u;
inline constexpr uint8_t kLdacChannelStereo = 0x01u;
inline constexpr uint8_t kLdacAllChannelModesMask =
    kLdacChannelMono | kLdacChannelDual | kLdacChannelStereo;

inline constexpr uint8_t kLdacMaxFramesPerPacket = 15u;

enum class LdacQualityMode {
    HighQuality = 0, // 990 / 909 kbps (EQMID_HQ)
    Standard = 1,    // 660 / 606 kbps (EQMID_SQ)
    Mobile = 2,      // 330 / 303 kbps (EQMID_MQ)
    Abr = 3          // Adaptive Bit Rate (starts SQ/HQ and adapts via ABR)
};

struct LdacCapabilities {
    uint32_t vendorId{0};
    uint16_t codecId{0};
    uint8_t sampleRateMask{0};
    uint8_t channelModeMask{0};

    [[nodiscard]] bool isValid() const noexcept {
        return vendorId == kLdacVendorId &&
               codecId == kLdacCodecId &&
               (sampleRateMask & kLdacAllSampleRatesMask) != 0 &&
               (channelModeMask & kLdacAllChannelModesMask) != 0;
    }

    [[nodiscard]] bool supportsSampleRate(uint32_t hz) const noexcept;
    [[nodiscard]] bool supportsChannelMode(uint8_t modeMask) const noexcept;
};

struct LdacNegotiatedConfig {
    std::array<uint8_t, kLdacCodecInfoSize> mediaCodecInfo{};
    uint32_t sampleRateHz{0};
    uint8_t sampleRateBit{0};
    uint8_t channelModeBit{0};
    bool valid{false};
};

/// Returns the 8-byte AVDTP Non-A2DP LDAC media codec capabilities advertised by a source.
[[nodiscard]] std::array<uint8_t, kLdacCodecInfoSize> buildLocalLdacCapabilities() noexcept;

/// Returns true when the AVDTP Non-A2DP media codec info identifies Sony LDAC (VID 0x012D, CID 0x00AA).
[[nodiscard]] bool isLdacCodecInfo(std::span<const uint8_t> mediaCodecInfo) noexcept;

/// Parses an 8-byte (or longer) AVDTP Non-A2DP LDAC capability/configuration descriptor.
[[nodiscard]] std::optional<LdacCapabilities> parseLdacCapabilities(
    std::span<const uint8_t> mediaCodecInfo) noexcept;

/// Selects a single compatible sampling frequency and channel mode from remote LDAC capabilities.
[[nodiscard]] std::optional<LdacNegotiatedConfig> negotiateLdacConfig(
    std::span<const uint8_t> remoteMediaCodecInfo,
    uint32_t preferredSampleRateHz = 96000u,
    uint8_t preferredChannelModeMask = kLdacChannelStereo) noexcept;

/// Prepends the 1-byte LDAC A2DP RTP media payload header (low 4 bits = frameCount).
[[nodiscard]] bool packLdacRtpMediaPayload(
    uint8_t frameCount,
    std::span<const uint8_t> encodedBytes,
    std::vector<uint8_t>& outPayload);

/// Maps sampling frequency in Hz to the A2DP LDAC spec bitmask (or 0 if unsupported).
[[nodiscard]] uint8_t sampleRateToLdacMask(uint32_t sampleRateHz) noexcept;

/// Maps an A2DP LDAC single-bit sampling mask to Hz (or 0 if invalid).
[[nodiscard]] uint32_t ldacMaskToSampleRate(uint8_t mask) noexcept;

/// Returns nominal bitrate in kbps for a given quality mode and sampling rate.
[[nodiscard]] uint32_t qualityModeToBitrateKbps(
    LdacQualityMode mode,
    uint32_t sampleRateHz) noexcept;

/// Human-readable short quality label ("HQ", "SQ", "MQ", "ABR").
[[nodiscard]] std::string qualityModeLabel(LdacQualityMode mode);

} // namespace sony::ldac
