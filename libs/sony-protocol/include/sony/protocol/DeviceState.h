#pragma once

#include "SemanticTypes.h"
#include <memory>
#include <map>
#include <chrono>

namespace sony::protocol {

struct FeatureStatus {
    std::string availability{"unknown"};
    int64_t lastSuccessMs{0};
    std::string error;
};
inline int64_t stateTimestamp() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
struct DeviceState {
    std::map<std::string, FeatureStatus> features;
    BatteryState battery;
    NoiseControlState noiseControl;
    EqualizerState equalizer;

    bool dsee{false};
    bool dseeActive{false};
    std::string dseeType{"DSEE"};
    bool extraBass{false};
    int extraBassLevel{0};
    bool multipoint{false};
    std::optional<uint8_t> multipointSlot;
    ConnectionPriority connectionPriority{ConnectionPriority::Unknown};

    std::string modelName;
    DeviceColor deviceColor{DeviceColor::Default};
    std::string firmware;
    std::string codec;

    int autoPowerOff{0};
    bool speakToChat{false};
    bool adaptiveVolume{false};
    WearingState wearingState{WearingState::Unknown};
    bool pauseWhenTakenOff{false};
};

using DeviceStateSnapshot = std::shared_ptr<const DeviceState>;

} // namespace sony::protocol
