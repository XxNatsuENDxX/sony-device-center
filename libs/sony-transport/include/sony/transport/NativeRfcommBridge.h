#pragma once

#include "sony/transport/IDeviceDiscovery.h"

#include <cstddef>
#include <span>
#include <vector>

namespace sony::transport {

/// Optional in-process RFCOMM provider registered by sony-ldac-engine when
/// BTstack holds a WinUSB Bluetooth radio (allowing Sony control alongside LDAC audio).
class INativeRfcommProvider {
public:
    virtual ~INativeRfcommProvider() = default;

    [[nodiscard]] virtual bool isActive() const noexcept = 0;
    [[nodiscard]] virtual std::vector<DiscoveredDevice> discoveredDevices() const = 0;

    virtual void open(const DeviceAddress& address) = 0;
    virtual void close() noexcept = 0;
    virtual void cancelPending() noexcept = 0;
    [[nodiscard]] virtual bool isConnected() const noexcept = 0;
    virtual size_t send(std::span<const std::byte> data) = 0;
    virtual size_t receive(std::span<std::byte> buffer) = 0;
};

/// Registers or clears the global in-process native RFCOMM provider (non-owning).
void registerNativeRfcommProvider(INativeRfcommProvider* provider) noexcept;

/// Returns the registered provider if non-null; callers must check isActive().
[[nodiscard]] INativeRfcommProvider* getNativeRfcommProvider() noexcept;

} // namespace sony::transport
