#pragma once

#include <string>

namespace sony::ldac {

struct WinUsbDriverOpResult {
    bool success{false};
    bool rebootRequired{false};
    bool cancelled{false};
    std::string message;
};

struct WinUsbDriverPackageInfo {
    std::string driverDirectory;
    std::string localInfPath;
    std::string localSysPath;
    std::string localCatPath;
    std::string inboxInfPath;
    bool hasLocalBundle{false};
    bool hasLocalCatalog{false};
    bool hasInboxWinUsb{false};
    bool readyOffline{false};
};

/// Inspects `<appDir>/drivers/winusb` (or the current executable's `drivers/winusb` folder) and Windows inbox WinUSB.
[[nodiscard]] WinUsbDriverPackageInfo inspectWinUsbDriverPackage(const std::string& appDir = {});

/// Stages Windows's offline inbox WinUSB files (`winusb.inf`, `winusb.sys`, and any `.cat`) into `<appDir>/drivers/winusb`.
[[nodiscard]] WinUsbDriverOpResult stageLocalWinUsbDriverFiles(const std::string& appDir = {});

/// Read-only SetupAPI check verifying Windows can open and select `WinUsb Device` for this adapter via `DIOD_INHERIT_CLASSDRVS`.
[[nodiscard]] bool canSelectWinUsbDriverForAdapter(
    const std::string& instanceId,
    std::string* selectedDescriptionOut = nullptr);

/// Validates a Windows USB Bluetooth device instance ID before passing it to SetupAPI or UAC launch args.
[[nodiscard]] bool isValidUsbBluetoothInstanceId(const std::string& instanceId);

/// Installs WinUSB directly offline (using `DIOD_INHERIT_CLASSDRVS` and Windows WHQL `winusb.inf`) onto the given adapter.
/// Requires administrator privileges.
[[nodiscard]] WinUsbDriverOpResult installWinUsbDriverElevated(const std::string& instanceId, const std::string& appDir = {});

/// Uninstalls WinUSB (and any stale Zadig/libwdi OEM INF) and restores Windows Plug & Play Bluetooth driver.
/// Requires administrator privileges.
[[nodiscard]] WinUsbDriverOpResult uninstallWinUsbDriverElevated(const std::string& instanceId);

/// Runs install or uninstall in an elevated headless copy of helperExePath via UAC ("runas").
[[nodiscard]] WinUsbDriverOpResult runWinUsbDriverOperationViaUac(
    const std::string& helperExePath,
    bool install,
    const std::string& instanceId);

} // namespace sony::ldac
