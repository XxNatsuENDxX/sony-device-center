#pragma once

#include "DeviceEvents.h"
#include "SonyFrame.h"
#include "DeviceState.h"

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>
#include <unordered_map>

namespace sony::protocol {

class DeviceEventDispatcher {
public:
    using SubscriptionId = uint64_t;

    using BatteryHandler = std::function<void(const BatteryChanged&)>;
    using NoiseControlHandler = std::function<void(const NoiseControlChanged&)>;
    using EqualizerHandler = std::function<void(const EqualizerChanged&)>;
    using WearingHandler = std::function<void(const WearingStateChanged&)>;
    using ConnectionHandler = std::function<void(const ConnectionChanged&)>;
    using DeviceStateHandler = std::function<void(const DeviceStateChanged&)>;
    using FixedMessageAlertHandler = std::function<void(uint8_t messageType, uint8_t actionType)>;

    DeviceEventDispatcher() = default;
    ~DeviceEventDispatcher() = default;

    DeviceEventDispatcher(const DeviceEventDispatcher&) = delete;
    DeviceEventDispatcher& operator=(const DeviceEventDispatcher&) = delete;

    SubscriptionId onBatteryChanged(BatteryHandler handler);
    SubscriptionId onNoiseControlChanged(NoiseControlHandler handler);
    SubscriptionId onEqualizerChanged(EqualizerHandler handler);
    SubscriptionId onWearingStateChanged(WearingHandler handler);
    SubscriptionId onConnectionChanged(ConnectionHandler handler);
    SubscriptionId onStateChanged(DeviceStateHandler handler);
    void setFixedMessageAlertHandler(FixedMessageAlertHandler handler);

    void removeListener(SubscriptionId id);
    void clear();

    void dispatch(const BatteryChanged& evt);
    void dispatch(const NoiseControlChanged& evt);
    void dispatch(const EqualizerChanged& evt);
    void dispatch(const WearingStateChanged& evt);
    void dispatch(const ConnectionChanged& evt);
    void dispatch(const DeviceStateChanged& evt);

    // Parses an incoming unsolicited frame/payload, mutates the state, and dispatches events.
    // Returns true if the notification was recognized and handled.
    bool parseNotification(const SonyFrame& frame, DeviceState& inOutState, bool notify = true, bool isProtocolV1 = false);
    bool parseNotificationPayload(const std::vector<uint8_t>& payload, DeviceState& inOutState, bool notify = true, bool isProtocolV1 = false);

private:
    std::mutex _mutex;
    SubscriptionId _nextId{1};

    std::unordered_map<SubscriptionId, BatteryHandler> _batteryHandlers;
    std::unordered_map<SubscriptionId, NoiseControlHandler> _noiseControlHandlers;
    std::unordered_map<SubscriptionId, EqualizerHandler> _equalizerHandlers;
    std::unordered_map<SubscriptionId, WearingHandler> _wearingHandlers;
    std::unordered_map<SubscriptionId, ConnectionHandler> _connectionHandlers;
    std::unordered_map<SubscriptionId, DeviceStateHandler> _stateHandlers;
    FixedMessageAlertHandler _fixedMessageAlertHandler;
};

} // namespace sony::protocol
