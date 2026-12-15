#include "sony/transport/WindowsHybridTransport.h"

#if defined(_WIN32)

#include "sony/transport/BluetoothConnectorTransport.h"
#include "sony/transport/Logger.h"
#include "sony/transport/NativeRfcommBridge.h"
#include "sony/transport/SonyError.h"
#include "IBluetoothConnector.h"
#include "WindowsBluetoothConnector.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace sony::transport {

namespace {

std::string normalizeMacUpper(std::string_view mac) {
    std::string hex;
    hex.reserve(12);
    for (char ch : mac) {
        if (std::isxdigit(static_cast<unsigned char>(ch))) {
            hex.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (hex.size() != 12) {
        return std::string(mac);
    }
    std::string out;
    out.reserve(17);
    for (size_t i = 0; i < 12; i += 2) {
        if (i > 0) {
            out.push_back(':');
        }
        out.push_back(hex[i]);
        out.push_back(hex[i + 1]);
    }
    return out;
}

} // namespace

std::vector<DiscoveredDevice> HybridWindowsDiscovery::discover() {
    std::vector<DiscoveredDevice> merged;
    auto* nativeLdac = getNativeRfcommProvider();
    const bool nativeLdacActive = (nativeLdac && nativeLdac->isActive());
    if (nativeLdacActive) {
        merged = nativeLdac->discoveredDevices();
    }

    std::string nativeError;
    bool nativeNoRadio = false;

    try {
        WindowsBluetoothConnector nativeConnector;
        for (const auto& d : nativeConnector.getConnectedDevices()) {
            std::string addr = normalizeMacUpper(d.mac);
            auto it = std::find_if(merged.begin(), merged.end(), [&addr](const DiscoveredDevice& existing) {
                return existing.address == DeviceAddress(addr);
            });
            if (it == merged.end()) {
                merged.push_back(DiscoveredDevice{
                    .name = d.name,
                    .address = DeviceAddress(addr),
                    .paired = d.paired,
                    .connected = d.connected
                });
            }
        }
    } catch (const RecoverableException& ex) {
        nativeError = ex.what();
        if (nativeError == NO_BLUETOOTH_DEVICES_ERROR) {
            nativeNoRadio = true;
        }
    } catch (const std::exception& ex) {
        nativeError = ex.what();
    }

    if (nativeLdacActive) {
        return merged;
    }

    if (merged.empty() && nativeNoRadio) {
        throw RecoverableException(nativeError);
    }
    return merged;
}

HybridWindowsTransport::HybridWindowsTransport()
    : _native(std::make_unique<BluetoothConnectorTransport>(std::make_unique<WindowsBluetoothConnector>())) {}

HybridWindowsTransport::~HybridWindowsTransport() {
    disconnect();
}

void HybridWindowsTransport::connect(const DeviceAddress& address) {
    disconnect();
    _cancelRequested = false;

    if (auto* nativeLdac = getNativeRfcommProvider(); nativeLdac && nativeLdac->isActive()) {
        // While the WinUSB BTstack engine owns the adapter, Windows Bluetooth Sockets return WSAENETDOWN (10050).
        // Propagate the real BTstack error instead of masking it with a Winsock fallback failure.
        nativeLdac->open(address);
        _active = ActiveBackend::NativeLdacEngine;
        Logger::info(LogCategory::Transport, "Connected via native WinUSB BTstack RFCOMM bridge");
        return;
    }

    _native->connect(address);
    _active = ActiveBackend::Native;
}

void HybridWindowsTransport::disconnect() noexcept {
    if (_active.load() == ActiveBackend::NativeLdacEngine) {
        if (auto* nativeLdac = getNativeRfcommProvider()) {
            nativeLdac->close();
        }
    }
    _native->disconnect();
    _active = ActiveBackend::None;
}

void HybridWindowsTransport::cancelPending() noexcept {
    _cancelRequested = true;
    if (auto* nativeLdac = getNativeRfcommProvider()) {
        nativeLdac->cancelPending();
    }
    _native->cancelPending();
}

bool HybridWindowsTransport::isConnected() const noexcept {
    switch (_active.load()) {
        case ActiveBackend::NativeLdacEngine: {
            auto* nativeLdac = getNativeRfcommProvider();
            return nativeLdac && nativeLdac->isConnected();
        }
        case ActiveBackend::Native:
            return _native->isConnected();
        case ActiveBackend::None:
            return false;
    }
    return false;
}

size_t HybridWindowsTransport::send(std::span<const std::byte> data) {
    switch (_active.load()) {
        case ActiveBackend::NativeLdacEngine: {
            auto* nativeLdac = getNativeRfcommProvider();
            if (!nativeLdac) {
                throw SonyException(SonyErrorCode::Disconnected, "Native WinUSB RFCOMM provider unavailable");
            }
            return nativeLdac->send(data);
        }
        case ActiveBackend::Native:
            return _native->send(data);
        case ActiveBackend::None:
            throw SonyException(SonyErrorCode::Disconnected, "Transport not connected");
    }
    return 0;
}

size_t HybridWindowsTransport::receive(std::span<std::byte> buffer) {
    switch (_active.load()) {
        case ActiveBackend::NativeLdacEngine: {
            auto* nativeLdac = getNativeRfcommProvider();
            if (!nativeLdac) {
                throw SonyException(SonyErrorCode::Disconnected, "Native WinUSB RFCOMM provider unavailable");
            }
            return nativeLdac->receive(buffer);
        }
        case ActiveBackend::Native:
            return _native->receive(buffer);
        case ActiveBackend::None:
            throw SonyException(SonyErrorCode::Disconnected, "Transport not connected");
    }
    return 0;
}

} // namespace sony::transport

#endif // _WIN32
