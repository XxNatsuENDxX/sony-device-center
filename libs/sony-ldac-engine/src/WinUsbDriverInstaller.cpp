#include "sony/ldac/WinUsbDriverInstaller.h"

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <newdev.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <vector>

namespace sony::ldac {

namespace {

struct DevInfoGuard {
    HDEVINFO handle{INVALID_HANDLE_VALUE};
    ~DevInfoGuard() {
        if (handle != INVALID_HANDLE_VALUE) {
            SetupDiDestroyDeviceInfoList(handle);
        }
    }
};

std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (needed <= 1) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), needed);
    return out;
}

std::string wideToUtf8(const std::wstring& wide) {
    if (wide.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, out.data(), needed, nullptr, nullptr);
    return out;
}

bool equalsIgnoreCaseAscii(std::wstring_view a, std::wstring_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i])) {
            return false;
        }
    }
    return true;
}

bool startsWithIgnoreCaseAscii(std::wstring_view text, std::wstring_view prefix) {
    return text.size() >= prefix.size() && equalsIgnoreCaseAscii(text.substr(0, prefix.size()), prefix);
}

bool containsIgnoreCaseAscii(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        if (equalsIgnoreCaseAscii(haystack.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

std::string formatWin32Error(DWORD code) {
    wchar_t* msgBuf = nullptr;
    const DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr);
    std::string out;
    if (len > 0 && msgBuf) {
        std::wstring wide(msgBuf, len);
        while (!wide.empty() && (wide.back() == L'\r' || wide.back() == L'\n' || wide.back() == L' ')) {
            wide.pop_back();
        }
        out = wideToUtf8(wide);
    }
    if (msgBuf) {
        LocalFree(msgBuf);
    }
    if (out.empty()) {
        out = "Windows error " + std::to_string(code);
    } else {
        out += " (error " + std::to_string(code) + ")";
    }
    return out;
}

std::wstring queryDeviceRegistryString(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, DWORD property) {
    DWORD regType = 0;
    DWORD needed = 0;
    SetupDiGetDeviceRegistryPropertyW(devInfo, &devData, property, &regType, nullptr, 0, &needed);
    if (needed == 0) {
        return {};
    }
    std::wstring buf(needed / sizeof(wchar_t) + 1u, L'\0');
    if (!SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            property,
            &regType,
            reinterpret_cast<PBYTE>(buf.data()),
            needed,
            nullptr)) {
        return {};
    }
    const auto nullPos = buf.find(L'\0');
    if (nullPos != std::wstring::npos) {
        buf.resize(nullPos);
    }
    return buf;
}

std::wstring queryDevicePropertyString(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, const DEVPROPKEY& key) {
    DEVPROPTYPE propType = 0;
    DWORD needed = 0;
    SetupDiGetDevicePropertyW(devInfo, &devData, &key, &propType, nullptr, 0, &needed, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring buf(needed / sizeof(wchar_t) + 1u, L'\0');
    if (!SetupDiGetDevicePropertyW(
            devInfo,
            &devData,
            &key,
            &propType,
            reinterpret_cast<PBYTE>(buf.data()),
            needed,
            nullptr,
            0)) {
        return {};
    }
    const auto nullPos = buf.find(L'\0');
    if (nullPos != std::wstring::npos) {
        buf.resize(nullPos);
    }
    return buf;
}

bool openAdapterDevice(const std::string& instanceId, DevInfoGuard& devInfoOut, SP_DEVINFO_DATA& devDataOut, std::string& errorOut) {
    devInfoOut.handle = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devInfoOut.handle == INVALID_HANDLE_VALUE) {
        errorOut = "SetupDiCreateDeviceInfoList failed: " + formatWin32Error(GetLastError());
        return false;
    }

    devDataOut = SP_DEVINFO_DATA{};
    devDataOut.cbSize = sizeof(SP_DEVINFO_DATA);
    const std::wstring wideId = utf8ToWide(instanceId);
    if (!SetupDiOpenDeviceInfoW(devInfoOut.handle, wideId.c_str(), nullptr, 0, &devDataOut)) {
        errorOut = "Could not open Bluetooth USB device '" + instanceId + "': " + formatWin32Error(GetLastError());
        return false;
    }
    return true;
}

bool selectInfDriverMatchingHardwareId(
    const std::string& instanceId,
    const std::wstring& infPath,
    std::wstring_view preferredHardwareId,
    std::wstring_view fallbackDescSubstr,
    DevInfoGuard& devInfoOut,
    SP_DEVINFO_DATA& devDataOut,
    SP_DRVINFO_DATA_W& selectedDrvOut,
    std::string& errorOut) {
    devInfoOut.handle = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (devInfoOut.handle == INVALID_HANDLE_VALUE) {
        errorOut = "SetupDiCreateDeviceInfoList failed: " + formatWin32Error(GetLastError());
        return false;
    }

    // Build the INF class driver list globally (DeviceInfoData = nullptr), then open the adapter with
    // DIOD_INHERIT_CLASSDRVS so SetupAPI allows cross-class transitions (Bluetooth <-> USBDevice/WinUSB).
    SP_DEVINSTALL_PARAMS_W installParams{};
    installParams.cbSize = sizeof(SP_DEVINSTALL_PARAMS_W);
    if (!SetupDiGetDeviceInstallParamsW(devInfoOut.handle, nullptr, &installParams)) {
        errorOut = "SetupDiGetDeviceInstallParamsW failed: " + formatWin32Error(GetLastError());
        return false;
    }

    installParams.Flags |= DI_ENUMSINGLEINF | DI_QUIETINSTALL;
    installParams.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    wcsncpy_s(installParams.DriverPath, MAX_PATH, infPath.c_str(), _TRUNCATE);

    if (!SetupDiSetDeviceInstallParamsW(devInfoOut.handle, nullptr, &installParams)) {
        errorOut = "SetupDiSetDeviceInstallParamsW failed: " + formatWin32Error(GetLastError());
        return false;
    }

    SetupDiDestroyDriverInfoList(devInfoOut.handle, nullptr, SPDIT_CLASSDRIVER);
    if (!SetupDiBuildDriverInfoList(devInfoOut.handle, nullptr, SPDIT_CLASSDRIVER)) {
        errorOut = "SetupDiBuildDriverInfoList failed for " + wideToUtf8(infPath) + ": " + formatWin32Error(GetLastError());
        return false;
    }

    devDataOut = SP_DEVINFO_DATA{};
    devDataOut.cbSize = sizeof(SP_DEVINFO_DATA);
    const std::wstring wideId = utf8ToWide(instanceId);
    if (!SetupDiOpenDeviceInfoW(devInfoOut.handle, wideId.c_str(), nullptr, DIOD_INHERIT_CLASSDRVS, &devDataOut)) {
        errorOut = "Could not open Bluetooth USB device '" + instanceId + "': " + formatWin32Error(GetLastError());
        return false;
    }

    bool foundSelected = false;
    SP_DRVINFO_DATA_W fallbackDrv{};
    bool foundFallback = false;

    SP_DRVINFO_DATA_W drvData{};
    drvData.cbSize = sizeof(SP_DRVINFO_DATA_W);
    for (DWORD idx = 0; SetupDiEnumDriverInfoW(devInfoOut.handle, &devDataOut, SPDIT_CLASSDRIVER, idx, &drvData); ++idx) {
        DWORD needed = 0;
        SetupDiGetDriverInfoDetailW(devInfoOut.handle, &devDataOut, &drvData, nullptr, 0, &needed);
        std::wstring hwId;
        if (needed >= sizeof(SP_DRVINFO_DETAIL_DATA_W)) {
            std::vector<uint8_t> detailBuf(needed, 0);
            auto* detail = reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(detailBuf.data());
            detail->cbSize = sizeof(SP_DRVINFO_DETAIL_DATA_W);
            if (SetupDiGetDriverInfoDetailW(devInfoOut.handle, &devDataOut, &drvData, detail, needed, nullptr)) {
                hwId = detail->HardwareID;
            }
        }

        if (!preferredHardwareId.empty() && equalsIgnoreCaseAscii(hwId, preferredHardwareId)) {
            selectedDrvOut = drvData;
            foundSelected = true;
            break;
        }
        if (!foundFallback && !fallbackDescSubstr.empty() &&
            (containsIgnoreCaseAscii(drvData.Description, fallbackDescSubstr) ||
             containsIgnoreCaseAscii(hwId, fallbackDescSubstr))) {
            fallbackDrv = drvData;
            foundFallback = true;
        }
    }

    if (!foundSelected) {
        if (!foundFallback) {
            errorOut = "No matching driver entry found in " + wideToUtf8(infPath) + ".";
            return false;
        }
        selectedDrvOut = fallbackDrv;
    }

    if (!SetupDiSetSelectedDriverW(devInfoOut.handle, &devDataOut, &selectedDrvOut)) {
        errorOut = "SetupDiSetSelectedDriverW failed: " + formatWin32Error(GetLastError());
        return false;
    }
    return true;
}

WinUsbDriverOpResult installInfDriverMatchingHardwareId(
    const std::string& instanceId,
    const std::wstring& infPath,
    std::wstring_view preferredHardwareId,
    std::wstring_view fallbackDescSubstr) {
    WinUsbDriverOpResult res;
    DevInfoGuard devInfo;
    SP_DEVINFO_DATA devData{};
    SP_DRVINFO_DATA_W selectedDrv{};
    if (!selectInfDriverMatchingHardwareId(
            instanceId,
            infPath,
            preferredHardwareId,
            fallbackDescSubstr,
            devInfo,
            devData,
            selectedDrv,
            res.message)) {
        return res;
    }

    BOOL needReboot = FALSE;
    if (!DiInstallDevice(nullptr, devInfo.handle, &devData, &selectedDrv, 0, &needReboot)) {
        const DWORD err = GetLastError();
        res.cancelled = (err == ERROR_CANCELLED);
        res.message = "DiInstallDevice failed: " + formatWin32Error(err);
        return res;
    }

    res.success = true;
    res.rebootRequired = (needReboot != FALSE);
    return res;
}

void triggerParentUsbReenumeration(SP_DEVINFO_DATA& devData) {
    DEVINST parentInst = 0;
    if (CM_Get_Parent(&parentInst, devData.DevInst, 0) == CR_SUCCESS) {
        CM_Reenumerate_DevNode(parentInst, CM_REENUMERATE_SYNCHRONOUS);
    } else {
        CM_Reenumerate_DevNode(devData.DevInst, CM_REENUMERATE_SYNCHRONOUS);
    }
}

std::filesystem::path resolveAppDirPath(const std::string& appDir) {
    if (!appDir.empty()) {
        std::error_code ec;
        std::filesystem::path p(utf8ToWide(appDir));
        std::filesystem::path absPath = std::filesystem::weakly_canonical(p, ec);
        return ec ? p : absPath;
    }
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(std::wstring(exePath, len)).parent_path();
    }
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

std::filesystem::path resolveDriverDirectoryPath(const std::string& appDir) {
    return resolveAppDirPath(appDir) / L"drivers" / L"winusb";
}

std::wstring getWindowsRootDir() {
    wchar_t winDir[MAX_PATH]{};
    const UINT dirLen = GetWindowsDirectoryW(winDir, MAX_PATH);
    if (dirLen > 0 && dirLen < MAX_PATH) {
        return std::wstring(winDir, dirLen);
    }
    return L"C:\\Windows";
}

struct InboxWinUsbFiles {
    std::filesystem::path sourceDir;
    std::filesystem::path infPath;
    std::filesystem::path sysPath;
    std::vector<std::filesystem::path> catPaths;
    bool valid{false};
};

InboxWinUsbFiles locateInboxWinUsbFiles() {
    InboxWinUsbFiles found;
    const std::filesystem::path winRoot(getWindowsRootDir());
    const std::filesystem::path repoRoot = winRoot / L"System32" / L"DriverStore" / L"FileRepository";

    std::error_code ec;
    if (std::filesystem::exists(repoRoot, ec) && std::filesystem::is_directory(repoRoot, ec)) {
        std::filesystem::file_time_type newestTime{};
        bool haveTime = false;
        for (const auto& entry : std::filesystem::directory_iterator(repoRoot, ec)) {
            if (!entry.is_directory(ec)) {
                continue;
            }
            const std::wstring dirName = entry.path().filename().wstring();
            if (!startsWithIgnoreCaseAscii(dirName, L"winusb.inf_")) {
                continue;
            }
            const auto infCand = entry.path() / L"winusb.inf";
            const auto sysCand = entry.path() / L"winusb.sys";
            if (!std::filesystem::is_regular_file(infCand, ec) || !std::filesystem::is_regular_file(sysCand, ec)) {
                continue;
            }
            const auto mtime = entry.last_write_time(ec);
            if (!found.valid || (!haveTime && !ec) || (!ec && mtime > newestTime)) {
                found.sourceDir = entry.path();
                found.infPath = infCand;
                found.sysPath = sysCand;
                found.valid = true;
                if (!ec) {
                    newestTime = mtime;
                    haveTime = true;
                }
            }
        }
    }

    if (!found.valid) {
        const auto fallbackInf = winRoot / L"INF" / L"winusb.inf";
        const auto fallbackSys = winRoot / L"System32" / L"drivers" / L"winusb.sys";
        if (std::filesystem::is_regular_file(fallbackInf, ec) &&
            std::filesystem::is_regular_file(fallbackSys, ec)) {
            found.sourceDir = winRoot / L"INF";
            found.infPath = fallbackInf;
            found.sysPath = fallbackSys;
            found.valid = true;
        }
    }

    if (found.valid && !found.sourceDir.empty()) {
        for (const auto& entry : std::filesystem::directory_iterator(found.sourceDir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            if (equalsIgnoreCaseAscii(entry.path().extension().wstring(), L".cat")) {
                found.catPaths.push_back(entry.path());
            }
        }
    }
    return found;
}

} // namespace

WinUsbDriverPackageInfo inspectWinUsbDriverPackage(const std::string& appDir) {
    WinUsbDriverPackageInfo info;
    const std::filesystem::path driverDir = resolveDriverDirectoryPath(appDir);
    info.driverDirectory = wideToUtf8(driverDir.wstring());

    std::error_code ec;
    if (std::filesystem::exists(driverDir, ec) && std::filesystem::is_directory(driverDir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(driverDir, ec)) {
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const std::wstring name = entry.path().filename().wstring();
            const std::wstring ext = entry.path().extension().wstring();
            if (equalsIgnoreCaseAscii(name, L"winusb.inf")) {
                info.localInfPath = wideToUtf8(entry.path().wstring());
            } else if (info.localInfPath.empty() && equalsIgnoreCaseAscii(ext, L".inf")) {
                info.localInfPath = wideToUtf8(entry.path().wstring());
            } else if (equalsIgnoreCaseAscii(name, L"winusb.sys")) {
                info.localSysPath = wideToUtf8(entry.path().wstring());
            } else if (info.localCatPath.empty() && equalsIgnoreCaseAscii(ext, L".cat")) {
                info.localCatPath = wideToUtf8(entry.path().wstring());
            }
        }
    }

    const std::filesystem::path inboxInf = std::filesystem::path(getWindowsRootDir()) / L"INF" / L"winusb.inf";
    if (std::filesystem::is_regular_file(inboxInf, ec)) {
        info.inboxInfPath = wideToUtf8(inboxInf.wstring());
        info.hasInboxWinUsb = true;
    }

    info.hasLocalBundle = !info.localInfPath.empty() && !info.localSysPath.empty();
    info.hasLocalCatalog = !info.localInfPath.empty() && !info.localCatPath.empty();
    info.readyOffline = info.hasLocalBundle || info.hasInboxWinUsb;
    return info;
}

WinUsbDriverOpResult stageLocalWinUsbDriverFiles(const std::string& appDir) {
    WinUsbDriverOpResult res;
    const std::filesystem::path driverDir = resolveDriverDirectoryPath(appDir);
    std::error_code ec;
    std::filesystem::create_directories(driverDir, ec);
    if (ec) {
        res.message = "Failed to create WinUSB folder '" + wideToUtf8(driverDir.wstring()) + "': " + ec.message();
        return res;
    }

    const InboxWinUsbFiles inbox = locateInboxWinUsbFiles();
    if (!inbox.valid) {
        res.message = "Windows inbox WinUSB driver files were not found on this PC.";
        return res;
    }

    const auto dstInf = driverDir / L"winusb.inf";
    const auto dstSys = driverDir / L"winusb.sys";
    std::filesystem::copy_file(inbox.infPath, dstInf, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        res.message = "Failed to copy winusb.inf into '" + wideToUtf8(driverDir.wstring()) + "': " + ec.message();
        return res;
    }
    std::filesystem::copy_file(inbox.sysPath, dstSys, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        res.message = "Failed to copy winusb.sys into '" + wideToUtf8(driverDir.wstring()) + "': " + ec.message();
        return res;
    }
    for (const auto& cat : inbox.catPaths) {
        std::error_code catEc;
        std::filesystem::copy_file(cat, driverDir / cat.filename(), std::filesystem::copy_options::overwrite_existing, catEc);
    }

    std::ofstream manifest((driverDir / L"winusb-manifest.txt").c_str(), std::ios::binary | std::ios::trunc);
    if (manifest.is_open()) {
        manifest << "Sony Device Center - Bundled WinUSB Driver Package\n";
        manifest << "Source: " << wideToUtf8(inbox.sourceDir.wstring()) << "\n";
        manifest << "Inf: winusb.inf\n";
        manifest << "Sys: winusb.sys\n";
    }

    res.success = true;
    res.message = "Staged offline WinUSB driver files in " + wideToUtf8(driverDir.wstring());
    return res;
}

bool canSelectWinUsbDriverForAdapter(
    const std::string& instanceId,
    std::string* selectedDescriptionOut) {
    if (!isValidUsbBluetoothInstanceId(instanceId)) {
        return false;
    }
    const std::filesystem::path inboxInf = std::filesystem::path(getWindowsRootDir()) / L"INF" / L"winusb.inf";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(inboxInf, ec)) {
        return false;
    }

    DevInfoGuard devInfo;
    SP_DEVINFO_DATA devData{};
    SP_DRVINFO_DATA_W selectedDrv{};
    std::string err;
    if (!selectInfDriverMatchingHardwareId(
            instanceId,
            inboxInf.wstring(),
            L"USB\\MS_COMP_WINUSB",
            L"WinUsb",
            devInfo,
            devData,
            selectedDrv,
            err)) {
        return false;
    }
    if (selectedDescriptionOut) {
        *selectedDescriptionOut = wideToUtf8(selectedDrv.Description);
    }
    return true;
}

bool isValidUsbBluetoothInstanceId(const std::string& instanceId) {
    if (instanceId.size() < 12u || instanceId.size() > 256u) {
        return false;
    }
    const std::string prefix = instanceId.substr(0, 8);
    std::string upperPrefix;
    upperPrefix.reserve(8);
    for (char c : prefix) {
        upperPrefix.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    if (upperPrefix != "USB\\VID_") {
        return false;
    }
    for (unsigned char ch : instanceId) {
        const bool ok = std::isalnum(ch) || ch == '\\' || ch == '_' || ch == '&' || ch == '-' || ch == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

WinUsbDriverOpResult installWinUsbDriverElevated(const std::string& instanceId, const std::string& appDir) {
    WinUsbDriverOpResult res;
    if (!isValidUsbBluetoothInstanceId(instanceId)) {
        res.message = "Invalid USB Bluetooth adapter instance ID.";
        return res;
    }

    {
        DevInfoGuard devInfo;
        SP_DEVINFO_DATA devData{};
        if (!openAdapterDevice(instanceId, devInfo, devData, res.message)) {
            return res;
        }

        const std::wstring currentService = queryDeviceRegistryString(devInfo.handle, devData, SPDRP_SERVICE);
        if (equalsIgnoreCaseAscii(currentService, L"WINUSB")) {
            res.success = true;
            res.message = "WinUSB is already active on this adapter.";
            return res;
        }
    }

    WinUsbDriverPackageInfo pkg = inspectWinUsbDriverPackage(appDir);
    if (!pkg.hasLocalBundle && pkg.hasInboxWinUsb) {
        (void)stageLocalWinUsbDriverFiles(appDir);
        pkg = inspectWinUsbDriverPackage(appDir);
    }

    bool infInstalled = false;
    if (pkg.hasLocalCatalog && !pkg.localInfPath.empty()) {
        res = installInfDriverMatchingHardwareId(
            instanceId,
            utf8ToWide(pkg.localInfPath),
            L"USB\\MS_COMP_WINUSB",
            L"WinUsb");
        infInstalled = res.success;
    }

    if (!infInstalled && !res.cancelled && pkg.hasInboxWinUsb && !pkg.inboxInfPath.empty()) {
        res = installInfDriverMatchingHardwareId(
            instanceId,
            utf8ToWide(pkg.inboxInfPath),
            L"USB\\MS_COMP_WINUSB",
            L"WinUsb");
        infInstalled = res.success;
    }

    if (!infInstalled && !res.cancelled && pkg.hasLocalBundle && !pkg.localInfPath.empty()) {
        res = installInfDriverMatchingHardwareId(
            instanceId,
            utf8ToWide(pkg.localInfPath),
            L"USB\\MS_COMP_WINUSB",
            L"WinUsb");
        infInstalled = res.success;
    }

    if (!infInstalled) {
        if (res.message.empty()) {
            res.message = "Offline WinUSB driver files were not available on this PC.";
        }
        return res;
    }

    DevInfoGuard verifyDevInfo;
    SP_DEVINFO_DATA verifyDevData{};
    if (!openAdapterDevice(instanceId, verifyDevInfo, verifyDevData, res.message)) {
        return res;
    }

    const std::wstring afterService = queryDeviceRegistryString(verifyDevInfo.handle, verifyDevData, SPDRP_SERVICE);
    if (!equalsIgnoreCaseAscii(afterService, L"WINUSB")) {
        triggerParentUsbReenumeration(verifyDevData);
    }

    const std::wstring verifiedService = queryDeviceRegistryString(verifyDevInfo.handle, verifyDevData, SPDRP_SERVICE);
    if (!equalsIgnoreCaseAscii(verifiedService, L"WINUSB") && !res.rebootRequired) {
        res.success = false;
        res.message = "Driver install finished, but device service is still '" + wideToUtf8(verifiedService) + "'.";
        return res;
    }

    res.success = true;
    res.message = res.rebootRequired
        ? "WinUSB installed (Windows requested a reboot to finish switching the driver)."
        : "WinUSB installed directly on the Bluetooth USB adapter.";
    return res;
}

WinUsbDriverOpResult uninstallWinUsbDriverElevated(const std::string& instanceId) {
    WinUsbDriverOpResult res;
    if (!isValidUsbBluetoothInstanceId(instanceId)) {
        res.message = "Invalid USB Bluetooth adapter instance ID.";
        return res;
    }

    BOOL needReboot = FALSE;
    std::wstring afterService;
    {
        DevInfoGuard devInfo;
        SP_DEVINFO_DATA devData{};
        if (!openAdapterDevice(instanceId, devInfo, devData, res.message)) {
            return res;
        }

        const std::wstring currentService = queryDeviceRegistryString(devInfo.handle, devData, SPDRP_SERVICE);
        if (!equalsIgnoreCaseAscii(currentService, L"WINUSB")) {
            res.success = true;
            res.message = "Windows Bluetooth driver is already active (" + wideToUtf8(currentService) + ").";
            return res;
        }

        // Remove any third-party OEM WinUSB INF so Plug & Play selects the real vendor/inbox Bluetooth driver.
        const std::wstring infPath = queryDevicePropertyString(devInfo.handle, devData, DEVPKEY_Device_DriverInfPath);
        const std::wstring provider = queryDevicePropertyString(devInfo.handle, devData, DEVPKEY_Device_DriverProvider);
        if (startsWithIgnoreCaseAscii(infPath, L"oem") &&
            (containsIgnoreCaseAscii(provider, L"libwdi") ||
             containsIgnoreCaseAscii(provider, L"Zadig") ||
             containsIgnoreCaseAscii(provider, L"WinUsb"))) {
            SetupUninstallOEMInfW(infPath.c_str(), SUOI_FORCEDELETE, nullptr);
        }

        // Let Plug & Play choose the highest-ranking Bluetooth driver from Driver Store (OEM Intel/Realtek or inbox bth.inf).
        const BOOL autoInstalled = DiInstallDevice(nullptr, devInfo.handle, &devData, nullptr, 0, &needReboot);
        afterService = queryDeviceRegistryString(devInfo.handle, devData, SPDRP_SERVICE);
        if (!autoInstalled) {
            afterService = L"WINUSB";
        }
    }

    if (equalsIgnoreCaseAscii(afterService, L"WINUSB")) {
        const std::wstring bthInf = getWindowsRootDir() + L"\\INF\\bth.inf";
        WinUsbDriverOpResult bthRes = installInfDriverMatchingHardwareId(
            instanceId,
            bthInf,
            L"USB\\Class_E0&SubClass_01&Prot_01",
            L"Generic Bluetooth Adapter");
        needReboot = needReboot || (bthRes.rebootRequired ? TRUE : FALSE);
    }

    DevInfoGuard verifyDevInfo;
    SP_DEVINFO_DATA verifyDevData{};
    if (openAdapterDevice(instanceId, verifyDevInfo, verifyDevData, res.message)) {
        afterService = queryDeviceRegistryString(verifyDevInfo.handle, verifyDevData, SPDRP_SERVICE);
        if (equalsIgnoreCaseAscii(afterService, L"WINUSB")) {
            triggerParentUsbReenumeration(verifyDevData);
            afterService = queryDeviceRegistryString(verifyDevInfo.handle, verifyDevData, SPDRP_SERVICE);
        }
    }

    res.rebootRequired = (needReboot != FALSE);
    if (equalsIgnoreCaseAscii(afterService, L"WINUSB") && !res.rebootRequired) {
        res.success = false;
        res.message = "Could not restore Windows Bluetooth driver automatically (service is still WINUSB).";
        return res;
    }

    res.success = true;
    res.message = res.rebootRequired
        ? "Windows Bluetooth driver restored (a reboot is required to complete switching)."
        : "Windows Bluetooth driver restored (" + wideToUtf8(afterService) + ").";
    return res;
}

WinUsbDriverOpResult runWinUsbDriverOperationViaUac(
    const std::string& helperExePath,
    bool install,
    const std::string& instanceId) {
    WinUsbDriverOpResult res;
    if (helperExePath.empty() || !isValidUsbBluetoothInstanceId(instanceId)) {
        res.message = "Invalid helper path or Bluetooth USB instance ID.";
        return res;
    }

    wchar_t tempDir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, tempDir) == 0) {
        res.message = "Failed to resolve %TEMP% for UAC driver operation.";
        return res;
    }
    const std::wstring resultFile =
        std::wstring(tempDir) + L"sony-winusb-op-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(GetTickCount64()) + L".txt";
    DeleteFileW(resultFile.c_str());

    const std::wstring wideExe = utf8ToWide(helperExePath);
    const std::wstring wideAction = install ? L"--install-winusb" : L"--uninstall-winusb";
    const std::wstring wideId = utf8ToWide(instanceId);
    const std::wstring params =
        wideAction + L" \"" + wideId + L"\" --result-file \"" + resultFile + L"\"";

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(SHELLEXECUTEINFOW);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = wideExe.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        res.cancelled = (err == ERROR_CANCELLED);
        res.message = res.cancelled
            ? "Administrator permission request was cancelled."
            : ("Failed to launch elevated driver helper: " + formatWin32Error(err));
        return res;
    }

    DWORD exitCode = 1;
    if (sei.hProcess) {
        const DWORD waitRc = WaitForSingleObject(sei.hProcess, 90000);
        if (waitRc == WAIT_TIMEOUT) {
            CloseHandle(sei.hProcess);
            DeleteFileW(resultFile.c_str());
            res.message = "Timed out waiting for elevated WinUSB driver operation.";
            return res;
        }
        GetExitCodeProcess(sei.hProcess, &exitCode);
        CloseHandle(sei.hProcess);
    }

    std::ifstream in(resultFile.c_str(), std::ios::binary);
    if (in.is_open()) {
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.rfind("ok=", 0) == 0) {
                res.success = (line.substr(3) == "1");
            } else if (line.rfind("reboot=", 0) == 0) {
                res.rebootRequired = (line.substr(7) == "1");
            } else if (line.rfind("cancelled=", 0) == 0) {
                res.cancelled = (line.substr(10) == "1");
            } else if (line.rfind("message=", 0) == 0) {
                res.message = line.substr(8);
            }
        }
        in.close();
    } else {
        res.success = (exitCode == 0);
    }
    DeleteFileW(resultFile.c_str());

    if (res.message.empty()) {
        res.message = res.success
            ? (install ? "WinUSB installed." : "Windows Bluetooth restored.")
            : ("Elevated WinUSB operation failed (exit code " + std::to_string(exitCode) + ").");
    }
    return res;
}

} // namespace sony::ldac
