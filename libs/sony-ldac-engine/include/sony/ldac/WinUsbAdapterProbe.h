#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sony::ldac {

struct WinUsbAdapterInfo {
    uint16_t vendorId{0};
    uint16_t productId{0};
    std::string friendlyName;
    std::string chipsetHint;
    std::string devicePath;
    bool knownBluetoothVendor{false};
};

struct BluetoothUsbAdapterInfo {
    std::string instanceId;
    uint16_t vendorId{0};
    uint16_t productId{0};
    std::string friendlyName;
    std::string chipsetHint;
    std::string currentService;
    bool usingWinUsb{false};
    bool knownBluetoothVendor{false};
};

/// Enumerates present USB devices bound to the WinUSB driver service on Windows.
[[nodiscard]] std::vector<WinUsbAdapterInfo> enumerateWinUsbBluetoothAdapters();

/// Enumerates present Bluetooth USB adapters (both Windows BTHUSB/vendor drivers and WinUSB).
[[nodiscard]] std::vector<BluetoothUsbAdapterInfo> enumerateBluetoothUsbAdapters();

/// Returns a human-readable vendor/chipset hint for common Bluetooth USB Vendor IDs.
[[nodiscard]] std::string identifyBluetoothChipset(uint16_t vendorId);

/// Aborts stale WinUSB transfers, sends HCI_Inquiry_Cancel + HCI_Reset over EP0,
/// and drains buffered HCI events before BTstack opens the adapter.
bool resetWinUsbBluetoothPipes(const std::string& devicePath, std::string* diagOut = nullptr);

} // namespace sony::ldac
