#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sony::protocol {

enum class SonyProtocolVersion : signed char
{
    V1 = 0,
    V2 = 1
};

enum class SonyModel
{
    Unknown,

    WH1000XM3,
    WH1000XM4,
    WH1000XM5,
    WH1000XM6,

    WF1000XM4,
    WF1000XM5,
    WF1000XM6,

    WHCH720N,
    ULTWear,
    LinkBudsS,
    WHXB910N,
    WHXB900N,
    WHXB700,
    MDRXB950N1,

    // Additional Sony MDR V2 models
    WHCH520,
    WFC700N,
    WFC710N,
    WFC500,
    WFC510,
    LinkBuds,
    LinkBudsFit,
    LinkBudsOpen,
    INZONEBuds,
    FloatRun,

    // Additional Sony MDR V1 classic models
    MDR1000X,
    WH1000XM2,
    WF1000X,
    WF1000XM3,
    WI1000X,
    WI1000XM2,
    WHH900N,
    WHH910N,
    WHH800,
    WHCH700N,
    WHCH710N,
    WHCH510,
    WIC600N,
    WFSP800N,
    WFSP700N,
    WFXB700,
    MDRXB950BT
};

enum class NoiseControlLayout : uint8_t { Standard = 0x17, Wf1000Xm4 = 0x15, Wh1000Xm6 = 0x19 };

struct DeviceCapabilities
{
    bool battery = false;
    bool dualBattery = false;

    bool noiseCancelling = false;
    bool ambientSound = false;
    bool focusOnVoice = false;

    bool equalizer = false;
    bool clearBass = false;
    // True on devices that speak the newer 10-band equalizer layout (inquired
    // type 0x04, no separate Clear Bass slot) instead of the legacy 5-band +
    // Clear Bass layout (inquired type 0x00/0x01). Verified on the WH-1000XM6
    // via a Sound Connect btsnoop capture -- see issue #10.
    bool tenBandEqualizer = false;
    // Model-specific GET layouts; XM6 retains the standard 0x17 SET path.
    NoiseControlLayout noiseControlLayout = NoiseControlLayout::Standard;

    bool dsee = false;

    bool speakToChat = false;
    bool adaptiveVolume = false;

    bool autoPowerOff = false;

    bool firmwareInfo = false;
    bool codecInfo = false;
    bool ldac = false;

    bool wearSensor = false;

    bool multipoint = false;
    bool connectionPriority = false;

    bool ultMode = false;
    bool extraBass = false;
    bool dedicatedEbb = false;
};

struct DeviceProfile
{
    SonyModel model{SonyModel::Unknown};
    SonyProtocolVersion protocol{SonyProtocolVersion::V1};
    DeviceCapabilities capabilities{};
};

[[nodiscard]] constexpr std::string_view to_string(SonyModel model) noexcept {
    switch (model) {
        case SonyModel::WH1000XM3: return "WH-1000XM3";
        case SonyModel::WH1000XM4: return "WH-1000XM4";
        case SonyModel::WH1000XM5: return "WH-1000XM5";
        case SonyModel::WH1000XM6: return "WH-1000XM6";
        case SonyModel::WF1000XM4: return "WF-1000XM4";
        case SonyModel::WF1000XM5: return "WF-1000XM5";
        case SonyModel::WF1000XM6: return "WF-1000XM6";
        case SonyModel::WHCH720N:  return "WH-CH720N";
        case SonyModel::ULTWear:    return "ULT WEAR";
        case SonyModel::LinkBudsS:  return "LinkBuds S";
        case SonyModel::WHXB910N:   return "WH-XB910N";
        case SonyModel::WHXB900N:   return "WH-XB900N";
        case SonyModel::WHXB700:    return "WH-XB700";
        case SonyModel::MDRXB950N1: return "MDR-XB950N1";
        case SonyModel::WHCH520:    return "WH-CH520";
        case SonyModel::WFC700N:    return "WF-C700N";
        case SonyModel::WFC710N:    return "WF-C710N";
        case SonyModel::WFC500:     return "WF-C500";
        case SonyModel::WFC510:     return "WF-C510";
        case SonyModel::LinkBuds:   return "LinkBuds";
        case SonyModel::LinkBudsFit:  return "LinkBuds Fit";
        case SonyModel::LinkBudsOpen: return "LinkBuds Open";
        case SonyModel::INZONEBuds:   return "INZONE Buds";
        case SonyModel::FloatRun:     return "Float Run";
        case SonyModel::MDR1000X:     return "MDR-1000X";
        case SonyModel::WH1000XM2:    return "WH-1000XM2";
        case SonyModel::WF1000X:      return "WF-1000X";
        case SonyModel::WF1000XM3:    return "WF-1000XM3";
        case SonyModel::WI1000X:      return "WI-1000X";
        case SonyModel::WI1000XM2:    return "WI-1000XM2";
        case SonyModel::WHH900N:      return "WH-H900N";
        case SonyModel::WHH910N:      return "WH-H910N";
        case SonyModel::WHH800:       return "WH-H800";
        case SonyModel::WHCH700N:     return "WH-CH700N";
        case SonyModel::WHCH710N:     return "WH-CH710N";
        case SonyModel::WHCH510:      return "WH-CH510";
        case SonyModel::WIC600N:      return "WI-C600N";
        case SonyModel::WFSP800N:     return "WF-SP800N";
        case SonyModel::WFSP700N:     return "WF-SP700N";
        case SonyModel::WFXB700:      return "WF-XB700";
        case SonyModel::MDRXB950BT:   return "MDR-XB950BT";
        case SonyModel::Unknown:   return "Unknown";
    }
    return "Unknown";
}

[[nodiscard]] constexpr std::string_view to_string(SonyProtocolVersion version) noexcept {
    switch (version) {
        case SonyProtocolVersion::V1: return "V1";
        case SonyProtocolVersion::V2: return "V2";
    }
    return "Unknown";
}

} // namespace sony::protocol
