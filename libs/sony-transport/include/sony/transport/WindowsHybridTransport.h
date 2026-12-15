#pragma once

#if defined(_WIN32)

#include "sony/transport/IDeviceDiscovery.h"
#include "sony/transport/ITransport.h"

#include <atomic>
#include <memory>
#include <vector>

namespace sony::transport {

class HybridWindowsDiscovery final : public IDeviceDiscovery {
public:
    std::vector<DiscoveredDevice> discover() override;
};

class HybridWindowsTransport final : public ITransport {
public:
    HybridWindowsTransport();
    ~HybridWindowsTransport() override;

    void connect(const DeviceAddress& address) override;
    void disconnect() noexcept override;
    void cancelPending() noexcept override;
    [[nodiscard]] bool isConnected() const noexcept override;
    size_t send(std::span<const std::byte> data) override;
    size_t receive(std::span<std::byte> buffer) override;

private:
    enum class ActiveBackend {
        None,
        NativeLdacEngine,
        Native
    };

    std::unique_ptr<ITransport> _native;
    std::atomic<ActiveBackend> _active{ActiveBackend::None};
    std::atomic<bool> _cancelRequested{false};
};

} // namespace sony::transport

#endif // _WIN32
