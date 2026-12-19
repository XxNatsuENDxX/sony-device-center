#include "sony/protocol/DeviceEventDispatcher.h"
#include <algorithm>
#include "NoiseControlCodec.h"
#include "ProtocolHelpers.h"

namespace sony::protocol {

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onBatteryChanged(BatteryHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _batteryHandlers[id] = std::move(handler);
    return id;
}

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onNoiseControlChanged(NoiseControlHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _noiseControlHandlers[id] = std::move(handler);
    return id;
}

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onEqualizerChanged(EqualizerHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _equalizerHandlers[id] = std::move(handler);
    return id;
}

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onWearingStateChanged(WearingHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _wearingHandlers[id] = std::move(handler);
    return id;
}

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onConnectionChanged(ConnectionHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _connectionHandlers[id] = std::move(handler);
    return id;
}

DeviceEventDispatcher::SubscriptionId DeviceEventDispatcher::onStateChanged(DeviceStateHandler handler) {
    std::lock_guard lock(_mutex);
    auto id = _nextId++;
    _stateHandlers[id] = std::move(handler);
    return id;
}

void DeviceEventDispatcher::setFixedMessageAlertHandler(FixedMessageAlertHandler handler) {
    std::lock_guard lock(_mutex);
    _fixedMessageAlertHandler = std::move(handler);
}

void DeviceEventDispatcher::removeListener(SubscriptionId id) {
    std::lock_guard lock(_mutex);
    _batteryHandlers.erase(id);
    _noiseControlHandlers.erase(id);
    _equalizerHandlers.erase(id);
    _wearingHandlers.erase(id);
    _connectionHandlers.erase(id);
    _stateHandlers.erase(id);
}

void DeviceEventDispatcher::clear() {
    std::lock_guard lock(_mutex);
    _batteryHandlers.clear();
    _noiseControlHandlers.clear();
    _equalizerHandlers.clear();
    _wearingHandlers.clear();
    _connectionHandlers.clear();
    _stateHandlers.clear();
    _fixedMessageAlertHandler = {};
}

void DeviceEventDispatcher::dispatch(const BatteryChanged& evt) {
    std::vector<BatteryHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_batteryHandlers.size());
        for (const auto& [id, h] : _batteryHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

void DeviceEventDispatcher::dispatch(const NoiseControlChanged& evt) {
    std::vector<NoiseControlHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_noiseControlHandlers.size());
        for (const auto& [id, h] : _noiseControlHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

void DeviceEventDispatcher::dispatch(const EqualizerChanged& evt) {
    std::vector<EqualizerHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_equalizerHandlers.size());
        for (const auto& [id, h] : _equalizerHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

void DeviceEventDispatcher::dispatch(const WearingStateChanged& evt) {
    std::vector<WearingHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_wearingHandlers.size());
        for (const auto& [id, h] : _wearingHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

void DeviceEventDispatcher::dispatch(const ConnectionChanged& evt) {
    std::vector<ConnectionHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_connectionHandlers.size());
        for (const auto& [id, h] : _connectionHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

void DeviceEventDispatcher::dispatch(const DeviceStateChanged& evt) {
    std::vector<DeviceStateHandler> handlers;
    {
        std::lock_guard lock(_mutex);
        handlers.reserve(_stateHandlers.size());
        for (const auto& [id, h] : _stateHandlers) {
            handlers.push_back(h);
        }
    }
    for (const auto& h : handlers) {
        if (h) h(evt);
    }
}

bool DeviceEventDispatcher::parseNotification(const SonyFrame& frame, DeviceState& inOutState, bool notify, bool isProtocolV1) {
    if (frame.type == DataType::DataMdrNo2) {
        const auto& payload = frame.payload;
        if (payload.size() >= 3 && (payload[0] == 0xF3 || payload[0] == 0xF5) && payload[1] == 0x00) {
            switch (payload[2]) {
                case 0x00: inOutState.wearingState = WearingState::Worn; break;
                case 0x02: inOutState.wearingState = WearingState::LeftOff; break;
                case 0x03: inOutState.wearingState = WearingState::RightOff; break;
                case 0x04: inOutState.wearingState = WearingState::OffHead; break;
                default: inOutState.wearingState = WearingState::Unknown; break;
            }
            if (notify) dispatch(WearingStateChanged{inOutState.wearingState});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        return false;
    }
    return parseNotificationPayload(frame.payload, inOutState, notify, isProtocolV1);
}

bool DeviceEventDispatcher::parseNotificationPayload(const std::vector<uint8_t>& payload, DeviceState& inOutState, bool notify, bool isProtocolV1) {
    if (payload.empty()) {
        return false;
    }

    uint8_t opcode = payload[0];

    // Protocol V1 battery reply / notification: 0x11 or 0x13.
    // Must run before V2's 0x13 codec/DSEE handling so V1 frames never mis-route.
    if (isProtocolV1 && (opcode == 0x11 || opcode == 0x13)) {
        if (payload.size() >= 4 && payload[1] == 0x00) {
            const int level = static_cast<int>(payload[2]);
            if (level <= 100) {
                inOutState.battery.main = level;
                inOutState.battery.charging = (payload[3] == 1);
                if (notify) dispatch(BatteryChanged{inOutState.battery});
                if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
                return true;
            }
            return false;
        }
        if (payload.size() >= 6 && payload[1] == 0x01) {
            const int left = static_cast<int>(payload[2]);
            const int right = static_cast<int>(payload[4]);
            const bool charging = (payload[3] == 1 || payload[5] == 1);
            bool hasReading = false;
            if (right == 0 && left > 0 && left <= 100) {
                // Over-ear models (e.g. WH-1000XM4) echo their single cell into the left slot.
                inOutState.battery.main = left;
                hasReading = true;
            } else {
                inOutState.battery.left = (left <= 100) ? std::optional<int>(left) : std::nullopt;
                inOutState.battery.right = (right <= 100) ? std::optional<int>(right) : std::nullopt;
                if (inOutState.battery.left && inOutState.battery.right) {
                    inOutState.battery.main = std::min(*inOutState.battery.left, *inOutState.battery.right);
                    hasReading = true;
                } else if (inOutState.battery.left) {
                    inOutState.battery.main = *inOutState.battery.left;
                    hasReading = true;
                } else if (inOutState.battery.right) {
                    inOutState.battery.main = *inOutState.battery.right;
                    hasReading = true;
                }
            }
            if (hasReading) {
                inOutState.battery.charging = charging;
                if (notify) dispatch(BatteryChanged{inOutState.battery});
                if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
                return true;
            }
            return false;
        }
        if (payload.size() >= 4 && payload[1] == 0x02) {
            const int level = static_cast<int>(payload[2]);
            inOutState.battery.caseBattery = (level <= 100) ? std::optional<int>(level) : std::nullopt;
            if (notify) dispatch(BatteryChanged{inOutState.battery});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        return false;
    }

    // Battery notification: 0x25 or 0x23
    if (opcode == 0x25 || opcode == 0x23) {
        if (payload.size() >= 4 && payload[1] == 0x00) {
            const int level = static_cast<int>(payload[2]);
            inOutState.battery.main = (level <= 100) ? std::optional<int>(level) : std::nullopt;
            inOutState.battery.charging = (payload[3] == 1);
            if (notify) dispatch(BatteryChanged{inOutState.battery});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 6 && payload[1] == 0x09) {
            const int left = static_cast<int>(payload[2]);
            const int right = static_cast<int>(payload[4]);
            inOutState.battery.left = (left <= 100) ? std::optional<int>(left) : std::nullopt;
            inOutState.battery.right = (right <= 100) ? std::optional<int>(right) : std::nullopt;
            if (inOutState.battery.left && inOutState.battery.right) {
                inOutState.battery.main = std::min(*inOutState.battery.left, *inOutState.battery.right);
            } else if (inOutState.battery.left) {
                inOutState.battery.main = *inOutState.battery.left;
            } else if (inOutState.battery.right) {
                inOutState.battery.main = *inOutState.battery.right;
            }
            inOutState.battery.charging = (payload[3] == 1 || payload[5] == 1);
            if (notify) dispatch(BatteryChanged{inOutState.battery});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 4 && payload[1] == 0x0a) {
            const int level = static_cast<int>(payload[2]);
            inOutState.battery.caseBattery = (level <= 100) ? std::optional<int>(level) : std::nullopt;
            if (notify) dispatch(BatteryChanged{inOutState.battery});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
    }

    // NC / ASM notification: 0x67 or 0x69
    if (opcode == 0x67 || opcode == 0x69) {
        if (const auto state = detail::decodeNoiseControl(payload)) {
            inOutState.noiseControl = *state;

            if (notify) dispatch(NoiseControlChanged{inOutState.noiseControl});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
    }

    // Equalizer / ULT / EBB notification: 0x57 or 0x59. payload[1] is the inquired type:
    // - 0x00/0x01: legacy 5-band + Clear Bass layout
    // - 0x02: dedicated EBB (Extra Bass Boost, e.g. MDR-XB950N1/B1)
    // - 0x03: PRESET_EQ_AND_ULT (ULT WEAR: preset, ultMode, count, bass+10, b1..b5+10)
    // - 0x04: 10-band layout (WH-1000XM6), raw unbiased values -- see issue #10.
    if (opcode == 0x57 || opcode == 0x59) {
        if (payload.size() >= 3 && payload[1] == 0x02) {
            inOutState.extraBassLevel = std::clamp<int>(static_cast<int8_t>(payload[2]), -10, 10);
            inOutState.extraBass = (inOutState.extraBassLevel > 0);
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 2 && payload[1] == 0x03) {
            if (payload.size() < 5 || payload[3] > 2) {
                return false;
            }
            const size_t count = payload[4];
            if (count < 1 || payload.size() < 5 + count) {
                return false;
            }
            inOutState.equalizer.preset = static_cast<int>(payload[2]);
            inOutState.equalizer.ultMode = ultModeFromByte(payload[3]);
            inOutState.equalizer.clearBass = static_cast<int>(payload[5]) - 10;
            inOutState.equalizer.bands.assign(count - 1, 0);
            for (size_t i = 0; i + 1 < count; ++i) {
                inOutState.equalizer.bands[i] = static_cast<int>(payload[6 + i]) - 10;
            }
            if (notify) dispatch(EqualizerChanged{inOutState.equalizer});
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 4 && (payload[1] == 0x00 || payload[1] == 0x01 || payload[1] == 0x04)) {
            const size_t count = payload[3];
            if (payload.size() >= 4 + count) {
                inOutState.equalizer.preset = static_cast<int>(payload[2]);
                if (payload[1] == 0x04) {
                    inOutState.equalizer.clearBass = 0;
                    inOutState.equalizer.bands.assign(count, 0);
                    for (size_t i = 0; i < count; ++i) {
                        inOutState.equalizer.bands[i] = static_cast<int>(payload[4 + i]);
                    }
                } else if (count >= 1) {
                    inOutState.equalizer.clearBass = static_cast<int>(payload[4]) - 10;
                    inOutState.equalizer.bands.assign(count - 1, 0);
                    for (size_t i = 0; i + 1 < count; ++i) {
                        inOutState.equalizer.bands[i] = static_cast<int>(payload[5 + i]) - 10;
                    }
                }
                if (notify) dispatch(EqualizerChanged{inOutState.equalizer});
                if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
                return true;
            }
            return false;
        }
        return false;
    }

    // System param notification (Pause when taken off): 0xF7 or 0xF9
    // V2: [F7|F9, 0x01, onOff] where 0x00 = ON, 0x01 = OFF (inverted)
    // V1: [F7|F9, 0x03, 0x00, onOff] where non-zero = ON
    if (opcode == 0xF7 || opcode == 0xF9) {
        if (payload.size() >= 3 && payload[1] == 0x01) {
            inOutState.pauseWhenTakenOff = (payload[2] == 0x00);
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 4 && payload[1] == 0x03) {
            inOutState.pauseWhenTakenOff = (payload[3] != 0x00);
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
    }

    // Common status notifications (Audio Codec & Active DSEE effect): 0x13 / 0x15
    if (opcode == 0x13 || opcode == 0x15) {
        if (payload.size() >= 3 && payload[1] == 0x02) {
            const std::string codec = detail::codecName(payload[2]);
            if (!codec.empty()) {
                inOutState.codec = codec;
                inOutState.features["codec"] = {"valid", stateTimestamp(), {}};
                if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
                return true;
            }
        }
        if (payload.size() >= 4 && payload[1] == 0x03) {
            switch (payload[2]) {
                case 0x00: inOutState.dseeType = "DSEE HX"; break;
                case 0x01: inOutState.dseeType = "DSEE"; break;
                case 0x02: inOutState.dseeType = "DSEE Extreme"; break;
                case 0x03: inOutState.dseeType = "DSEE Ultimate"; break;
                default: break;
            }
            inOutState.dseeActive = (payload[3] == 0x01);
            inOutState.features["dsee"] = {"valid", stateTimestamp(), {}};
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
    }

    // Audio status notifications (DSEE enable/disable availability): 0xE3 / 0xE5
    if ((opcode == 0xE3 || opcode == 0xE5) && payload.size() >= 3 && payload[1] == 0x01) {
        if (payload[2] == 0x00) {
            inOutState.dseeActive = false;
        } else if (payload[2] == 0x01) {
            inOutState.dseeActive = inOutState.dsee;
        }
        inOutState.features["dsee"] = {"valid", stateTimestamp(), {}};
        if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
        return true;
    }

    // General Setting notifications (Multipoint on GENERAL_SETTING1..4): 0xD7 / 0xD9 <slot> 0x00 <0x00=ON|0x01=OFF>
    if ((opcode == 0xD7 || opcode == 0xD9) && payload.size() >= 4 && payload[2] == 0x00 &&
        inOutState.multipointSlot.has_value() && payload[1] == *inOutState.multipointSlot) {
        inOutState.multipoint = (payload[3] == 0x00);
        inOutState.features["multipoint"] = {"valid", stateTimestamp(), {}};
        if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
        return true;
    }

    // Audio param notifications (DSEE & Connection Priority): 0xE7 / 0xE9
    if (opcode == 0xE7 || opcode == 0xE9) {
        if (payload.size() >= 3 && (payload[1] == 0x00 || payload[1] == 0x02 || payload[1] == 0x05)) {
            if (payload[2] == 0x00) {
                inOutState.connectionPriority = ConnectionPriority::SoundQuality;
            } else if (payload[2] == 0x01) {
                inOutState.connectionPriority = ConnectionPriority::StableConnection;
            } else {
                inOutState.connectionPriority = ConnectionPriority::Unknown;
            }
            inOutState.features["connectionPriority"] = {"valid", stateTimestamp(), {}};
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
        if (payload.size() >= 3 && payload[1] == 0x01) {
            inOutState.dsee = (payload[2] != 0);
            if (!inOutState.dsee) {
                inOutState.dseeActive = false;
            }
            inOutState.features["dsee"] = {"valid", stateTimestamp(), {}};
            if (notify) dispatch(DeviceStateChanged{std::make_shared<const DeviceState>(inOutState)});
            return true;
        }
    }

    // Fixed-message alert notification: 0x99 0x00 <messageType> <actionType>
    if (opcode == 0x99 && payload.size() >= 4 && payload[1] == 0x00) {
        FixedMessageAlertHandler handler;
        {
            std::lock_guard lock(_mutex);
            handler = _fixedMessageAlertHandler;
        }
        if (handler) {
            handler(payload[2], payload[3]);
        }
        return true;
    }

    return false;
}

} // namespace sony::protocol
