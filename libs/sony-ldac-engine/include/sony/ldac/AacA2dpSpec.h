#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sony::ldac {

inline constexpr size_t kAacCodecInfoSize = 6u;
inline constexpr uint32_t kAacPcmFramesPerAccessUnit = 1024u;

// BTstack A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CAPABILITY object_type_bitmap values
// (BTstack stores wire byte[0] >> 1 into event object_type_bitmap).
inline constexpr uint8_t kAacEventObjMpeg2Lc = 0x40u;
inline constexpr uint8_t kAacEventObjMpeg4Lc = 0x20u;

// BTstack A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CAPABILITY sampling_frequency_bitmap values.
inline constexpr uint16_t kAacEventFreq44100 = 0x0010u;
inline constexpr uint16_t kAacEventFreq48000 = 0x0008u;

// BTstack A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CAPABILITY channels_bitmap values.
inline constexpr uint8_t kAacEventChanMono = 0x08u;
inline constexpr uint8_t kAacEventChanStereo = 0x04u;

enum class AacObjectType : uint8_t {
    Mpeg2Lc = 1, // AVDTP_AAC_MPEG2_LC
    Mpeg4Lc = 2, // AVDTP_AAC_MPEG4_LC
};

struct AacRemoteCapabilities {
    uint8_t objectTypeBitmap{0};
    uint16_t samplingFrequencyBitmap{0};
    uint8_t channelsBitmap{0};
    uint32_t maxBitrateBps{0};
    bool vbrSupported{false};
};

struct AacNegotiatedConfig {
    bool valid{false};
    AacObjectType objectType{AacObjectType::Mpeg2Lc};
    uint32_t sampleRateHz{48000u};
    uint8_t channels{2u};
    uint32_t bitrateBps{192000u};
    bool vbr{false};
};

/// Returns the 6-byte AVDTP MPEG-2,4 AAC media codec capabilities advertised by a source.
[[nodiscard]] std::array<uint8_t, kAacCodecInfoSize> buildLocalAacCapabilities() noexcept;

/// Selects a Windows Media Foundation stereo AAC-LC CBR bitrate compatible with the sink and MTU.
[[nodiscard]] uint32_t selectWindowsMfAacBitrateBps(
    uint32_t remoteMaxBitrateBps,
    uint32_t maxMediaPayloadBytes,
    uint32_t sampleRateHz) noexcept;

/// Selects a single compatible MPEG-2/4 AAC configuration from remote AVDTP capabilities.
[[nodiscard]] std::optional<AacNegotiatedConfig> negotiateAacConfig(
    const AacRemoteCapabilities& remote,
    uint32_t preferredSampleRateHz = 48000u,
    uint32_t maxMediaPayloadBytes = 680u) noexcept;

/// Wraps one raw AAC-LC access unit into an RFC 3016 LATM AudioMuxElement(muxConfigPresent=1) RTP payload.
[[nodiscard]] bool packAacLatmRtpPayload(
    uint32_t sampleRateHz,
    uint8_t channels,
    std::span<const uint8_t> rawAacFrame,
    std::vector<uint8_t>& outPayload);

} // namespace sony::ldac
