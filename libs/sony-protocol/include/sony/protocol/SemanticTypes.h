#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sony::protocol {

struct BatteryState {
    std::optional<int> main;
    std::optional<int> left;
    std::optional<int> right;
    std::optional<int> caseBattery;
    bool charging{false};
};

enum class NoiseControlMode {
    Off,
    NoiseCancelling,
    Ambient
};

struct NoiseControlState {
    NoiseControlMode mode{NoiseControlMode::Off};
    int ambientLevel{0};
    bool focusOnVoice{false};
};

enum class UltMode : uint8_t {
    Off = 0,
    Ult1 = 1,
    Ult2 = 2
};

[[nodiscard]] constexpr std::string_view to_string(UltMode mode) noexcept {
    switch (mode) {
        case UltMode::Off:  return "off";
        case UltMode::Ult1: return "ult1";
        case UltMode::Ult2: return "ult2";
    }
    return "off";
}

[[nodiscard]] constexpr UltMode ultModeFromByte(uint8_t value) noexcept {
    switch (value) {
        case 1: return UltMode::Ult1;
        case 2: return UltMode::Ult2;
        default: return UltMode::Off;
    }
}

struct EqualizerState {
    int preset{0};
    int clearBass{0};
    // 5 elements (+ clearBass) on legacy devices; 10 elements, no separate
    // clearBass, on newer devices such as the WH-1000XM6 -- see
    // DeviceCapabilities::tenBandEqualizer.
    std::vector<int> bands{0, 0, 0, 0, 0};
    // ULT WEAR (WH-ULT900N) ULT Power Sound mode multiplexed on EqEbb inquired type 0x03.
    UltMode ultMode{UltMode::Off};
};

enum class WearingState {
    Unknown,
    Worn,
    OffHead,
    LeftOff,
    RightOff
};

[[nodiscard]] constexpr std::string_view to_string(WearingState state) noexcept {
    switch (state) {
        case WearingState::Unknown: return "unknown";
        case WearingState::Worn: return "worn";
        case WearingState::OffHead: return "off_head";
        case WearingState::LeftOff: return "left_off";
        case WearingState::RightOff: return "right_off";
    }
    return "unknown";
}

enum class ConnectionPriority : uint8_t {
    Unknown = 0xff,
    SoundQuality = 0x00,
    StableConnection = 0x01,
};

enum class DeviceColor : uint8_t {
    Default = 0x00,
    Black = 0x01,
    White = 0x02,
    Silver = 0x03,
    Red = 0x04,
    Blue = 0x05,
    Pink = 0x06,
    Yellow = 0x07,
    Green = 0x08,
    Gray = 0x09,
    Gold = 0x0A,
    Cream = 0x0B,
    Orange = 0x0C,
    Brown = 0x0D,
    Violet = 0x0E,
};

[[nodiscard]] constexpr DeviceColor deviceColorFromByte(uint8_t value) noexcept {
    switch (value) {
        case 0x01: return DeviceColor::Black;
        case 0x02: return DeviceColor::White;
        case 0x03: return DeviceColor::Silver;
        case 0x04: return DeviceColor::Red;
        case 0x05: return DeviceColor::Blue;
        case 0x06: return DeviceColor::Pink;
        case 0x07: return DeviceColor::Yellow;
        case 0x08: return DeviceColor::Green;
        case 0x09: return DeviceColor::Gray;
        case 0x0A: return DeviceColor::Gold;
        case 0x0B: return DeviceColor::Cream;
        case 0x0C: return DeviceColor::Orange;
        case 0x0D: return DeviceColor::Brown;
        case 0x0E: return DeviceColor::Violet;
        default: return DeviceColor::Default;
    }
}

[[nodiscard]] constexpr std::string_view deviceColorToString(DeviceColor color) noexcept {
    switch (color) {
        case DeviceColor::Black:  return "black";
        case DeviceColor::White:  return "white";
        case DeviceColor::Silver: return "silver";
        case DeviceColor::Red:    return "red";
        case DeviceColor::Blue:   return "blue";
        case DeviceColor::Pink:   return "pink";
        case DeviceColor::Yellow: return "yellow";
        case DeviceColor::Green:  return "green";
        case DeviceColor::Gray:   return "gray";
        case DeviceColor::Gold:   return "gold";
        case DeviceColor::Cream:  return "cream";
        case DeviceColor::Orange: return "orange";
        case DeviceColor::Brown:  return "brown";
        case DeviceColor::Violet: return "violet";
        case DeviceColor::Default:return "default";
    }
    return "default";
}

struct DeviceModelInfo {
    std::string modelName;
    uint8_t series{0};
    DeviceColor color{DeviceColor::Default};
};

[[nodiscard]] constexpr std::string_view connectionPriorityToString(ConnectionPriority priority) noexcept {
    switch (priority) {
        case ConnectionPriority::SoundQuality: return "sound_quality";
        case ConnectionPriority::StableConnection: return "stable_connection";
        case ConnectionPriority::Unknown: return "unknown";
    }
    return "unknown";
}

} // namespace sony::protocol
