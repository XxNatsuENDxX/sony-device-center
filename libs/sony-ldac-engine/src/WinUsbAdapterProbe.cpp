#include "sony/ldac/WinUsbAdapterProbe.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <initguid.h>
#include <usbiodef.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <regex>

namespace sony::ldac {

namespace {
std::string wideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) {
        return {};
    }
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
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

std::wstring queryDeviceRegistryString(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, DWORD property) {
    DWORD regType = 0;
    DWORD neededBytes = 0;
    SetupDiGetDeviceRegistryPropertyW(devInfo, &devData, property, &regType, nullptr, 0, &neededBytes);
    if (neededBytes == 0) {
        return {};
    }
    std::wstring buf(neededBytes / sizeof(wchar_t) + 1u, L'\0');
    if (!SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            property,
            &regType,
            reinterpret_cast<PBYTE>(buf.data()),
            neededBytes,
            nullptr)) {
        return {};
    }
    const auto nullPos = buf.find(L'\0');
    if (nullPos != std::wstring::npos) {
        buf.resize(nullPos);
    }
    return buf;
}

std::vector<std::wstring> queryDeviceRegistryMultiString(HDEVINFO devInfo, SP_DEVINFO_DATA& devData, DWORD property) {
    std::vector<std::wstring> items;
    DWORD regType = 0;
    DWORD neededBytes = 0;
    SetupDiGetDeviceRegistryPropertyW(devInfo, &devData, property, &regType, nullptr, 0, &neededBytes);
    if (neededBytes == 0) {
        return items;
    }
    std::wstring buf(neededBytes / sizeof(wchar_t) + 2u, L'\0');
    if (!SetupDiGetDeviceRegistryPropertyW(
            devInfo,
            &devData,
            property,
            &regType,
            reinterpret_cast<PBYTE>(buf.data()),
            neededBytes,
            nullptr)) {
        return items;
    }
    size_t pos = 0;
    while (pos < buf.size()) {
        const size_t nextNull = buf.find(L'\0', pos);
        if (nextNull == std::wstring::npos) {
            if (pos < buf.size()) {
                items.push_back(buf.substr(pos));
            }
            break;
        }
        if (nextNull == pos) {
            break;
        }
        items.push_back(buf.substr(pos, nextNull - pos));
        pos = nextNull + 1;
    }
    return items;
}

bool containsIgnoreCaseAscii(std::wstring_view haystack, std::wstring_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::towlower(haystack[i + j]) != std::towlower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

bool isKnownBluetoothVendorId(uint16_t vid) {
    switch (vid) {
        case 0x8087u: // Intel
        case 0x0BDAu: // Realtek
        case 0x13D3u: // IMC / AzureWave (Realtek/MediaTek BT modules)
        case 0x0A5Cu: // Broadcom
        case 0x0A12u: // CSR (Cambridge Silicon Radio)
        case 0x0E8Du: // MediaTek
        case 0x0CF3u: // Qualcomm Atheros
        case 0x0B05u: // ASUS
        case 0x2357u: // TP-Link
        case 0x2FE3u: // Zephyr USB HCI
        case 0x0489u: // Foxconn / Hon Hai BT modules
        case 0x04CAu: // Lite-On BT modules
        case 0x0930u: // Toshiba BT
            return true;
        default:
            return false;
    }
}

void parseVidPidFromPath(const std::string& path, uint16_t& vidOut, uint16_t& pidOut) {
    static const std::regex kPattern("vid_([0-9a-fA-F]{4})&pid_([0-9a-fA-F]{4})", std::regex::icase);
    std::smatch match;
    if (std::regex_search(path, match, kPattern) && match.size() >= 3) {
        vidOut = static_cast<uint16_t>(std::stoul(match[1].str(), nullptr, 16));
        pidOut = static_cast<uint16_t>(std::stoul(match[2].str(), nullptr, 16));
    }
}
} // namespace

std::string identifyBluetoothChipset(uint16_t vendorId) {
    switch (vendorId) {
        case 0x8087u: return "Intel Wireless Bluetooth";
        case 0x0BDAu: return "Realtek Bluetooth";
        case 0x13D3u: return "AzureWave / Realtek Bluetooth";
        case 0x0A5Cu: return "Broadcom Bluetooth";
        case 0x0A12u: return "CSR Bluetooth";
        case 0x0E8Du: return "MediaTek Bluetooth";
        case 0x0CF3u: return "Qualcomm Atheros Bluetooth";
        case 0x0B05u: return "ASUS Bluetooth";
        case 0x2357u: return "TP-Link Bluetooth";
        case 0x2FE3u: return "Zephyr USB HCI";
        default:      return "Generic WinUSB Device";
    }
}

std::vector<WinUsbAdapterInfo> enumerateWinUsbBluetoothAdapters() {
    std::vector<WinUsbAdapterInfo> result;

    HDEVINFO devInfo = SetupDiGetClassDevsW(
        &GUID_DEVINTERFACE_USB_DEVICE,
        nullptr,
        nullptr,
        DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (devInfo == INVALID_HANDLE_VALUE) {
        return result;
    }

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);
    for (DWORD idx = 0;
         SetupDiEnumDeviceInterfaces(devInfo, nullptr, &GUID_DEVINTERFACE_USB_DEVICE, idx, &ifData);
         ++idx) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, nullptr, 0, &needed, nullptr);
        if (needed == 0) {
            continue;
        }

        std::vector<uint8_t> detailBuf(needed, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        SP_DEVINFO_DATA devData{};
        devData.cbSize = sizeof(devData);
        if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, detail, needed, nullptr, &devData)) {
            continue;
        }

        const std::wstring service = queryDeviceRegistryString(devInfo, devData, SPDRP_SERVICE);
        if (!equalsIgnoreCaseAscii(service, L"WINUSB")) {
            continue;
        }

        WinUsbAdapterInfo info;
        info.devicePath = wideToUtf8(detail->DevicePath);
        parseVidPidFromPath(info.devicePath, info.vendorId, info.productId);
        info.knownBluetoothVendor = isKnownBluetoothVendorId(info.vendorId);
        info.chipsetHint = identifyBluetoothChipset(info.vendorId);

        std::wstring friendly = queryDeviceRegistryString(devInfo, devData, SPDRP_FRIENDLYNAME);
        if (friendly.empty()) {
            friendly = queryDeviceRegistryString(devInfo, devData, SPDRP_DEVICEDESC);
        }
        info.friendlyName = wideToUtf8(friendly.c_str());
        if (info.friendlyName.empty()) {
            info.friendlyName = info.chipsetHint;
        }

        result.push_back(std::move(info));
    }

    SetupDiDestroyDeviceInfoList(devInfo);

    std::sort(result.begin(), result.end(), [](const WinUsbAdapterInfo& a, const WinUsbAdapterInfo& b) {
        if (a.knownBluetoothVendor != b.knownBluetoothVendor) {
            return a.knownBluetoothVendor > b.knownBluetoothVendor;
        }
        return a.friendlyName < b.friendlyName;
    });
    return result;
}

std::vector<BluetoothUsbAdapterInfo> enumerateBluetoothUsbAdapters() {
    std::vector<BluetoothUsbAdapterInfo> result;

    HDEVINFO devInfo = SetupDiGetClassDevsW(
        &GUID_DEVINTERFACE_USB_DEVICE,
        nullptr,
        nullptr,
        DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (devInfo == INVALID_HANDLE_VALUE) {
        return result;
    }

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);
    for (DWORD idx = 0;
         SetupDiEnumDeviceInterfaces(devInfo, nullptr, &GUID_DEVINTERFACE_USB_DEVICE, idx, &ifData);
         ++idx) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, nullptr, 0, &needed, nullptr);
        if (needed == 0) {
            continue;
        }

        std::vector<uint8_t> detailBuf(needed, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detailBuf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        SP_DEVINFO_DATA devData{};
        devData.cbSize = sizeof(devData);
        if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, detail, needed, nullptr, &devData)) {
            continue;
        }

        wchar_t instanceBuf[512]{};
        if (!SetupDiGetDeviceInstanceIdW(devInfo, &devData, instanceBuf, 512, nullptr)) {
            continue;
        }
        const std::string instanceId = wideToUtf8(instanceBuf);
        if (instanceId.empty()) {
            continue;
        }

        const bool duplicate = std::any_of(result.begin(), result.end(), [&instanceId](const BluetoothUsbAdapterInfo& existing) {
            if (existing.instanceId.size() != instanceId.size()) {
                return false;
            }
            for (size_t i = 0; i < instanceId.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(existing.instanceId[i])) !=
                    std::tolower(static_cast<unsigned char>(instanceId[i]))) {
                    return false;
                }
            }
            return true;
        });
        if (duplicate) {
            continue;
        }

        const std::wstring service = queryDeviceRegistryString(devInfo, devData, SPDRP_SERVICE);
        const std::wstring className = queryDeviceRegistryString(devInfo, devData, SPDRP_CLASS);
        const auto compatIds = queryDeviceRegistryMultiString(devInfo, devData, SPDRP_COMPATIBLEIDS);

        uint16_t vid = 0;
        uint16_t pid = 0;
        parseVidPidFromPath(wideToUtf8(detail->DevicePath), vid, pid);
        if (vid == 0 && pid == 0) {
            parseVidPidFromPath(instanceId, vid, pid);
        }

        const bool usingWinUsb = equalsIgnoreCaseAscii(service, L"WINUSB");
        const bool isKnownVendor = isKnownBluetoothVendorId(vid);
        const bool isBtClass = equalsIgnoreCaseAscii(className, L"Bluetooth");
        const bool isBtService = equalsIgnoreCaseAscii(service, L"BTHUSB") ||
                                 equalsIgnoreCaseAscii(service, L"IBTUSB") ||
                                 equalsIgnoreCaseAscii(service, L"RtkBtFilter") ||
                                 equalsIgnoreCaseAscii(service, L"BthMini");
        bool hasBtCompatClass = false;
        for (const auto& cid : compatIds) {
            if (containsIgnoreCaseAscii(cid, L"Class_E0&SubClass_01&Prot_01")) {
                hasBtCompatClass = true;
                break;
            }
        }

        if (!isBtClass && !isBtService && !hasBtCompatClass && !(usingWinUsb && isKnownVendor)) {
            continue;
        }

        BluetoothUsbAdapterInfo info;
        info.instanceId = instanceId;
        info.vendorId = vid;
        info.productId = pid;
        info.knownBluetoothVendor = isKnownVendor;
        info.chipsetHint = identifyBluetoothChipset(vid);
        info.currentService = wideToUtf8(service.c_str());
        info.usingWinUsb = usingWinUsb;

        std::wstring friendly = queryDeviceRegistryString(devInfo, devData, SPDRP_FRIENDLYNAME);
        if (friendly.empty()) {
            friendly = queryDeviceRegistryString(devInfo, devData, SPDRP_DEVICEDESC);
        }
        info.friendlyName = wideToUtf8(friendly.c_str());
        if (info.friendlyName.empty()) {
            info.friendlyName = info.chipsetHint;
        }

        result.push_back(std::move(info));
    }

    SetupDiDestroyDeviceInfoList(devInfo);

    std::sort(result.begin(), result.end(), [](const BluetoothUsbAdapterInfo& a, const BluetoothUsbAdapterInfo& b) {
        if (a.usingWinUsb != b.usingWinUsb) {
            return a.usingWinUsb > b.usingWinUsb;
        }
        if (a.knownBluetoothVendor != b.knownBluetoothVendor) {
            return a.knownBluetoothVendor > b.knownBluetoothVendor;
        }
        return a.friendlyName < b.friendlyName;
    });
    return result;
}

bool resetWinUsbBluetoothPipes(const std::string& devicePath, std::string* diagOut) {
    if (devicePath.empty()) {
        if (diagOut) {
            *diagOut = "empty device path";
        }
        return false;
    }

    HANDLE devHandle = CreateFileA(
        devicePath.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED,
        nullptr);
    if (devHandle == INVALID_HANDLE_VALUE) {
        if (diagOut) {
            *diagOut = "CreateFile failed err=" + std::to_string(GetLastError());
        }
        return false;
    }

    WINUSB_INTERFACE_HANDLE ifaceHandle = nullptr;
    if (!WinUsb_Initialize(devHandle, &ifaceHandle) || !ifaceHandle) {
        const DWORD err = GetLastError();
        CloseHandle(devHandle);
        if (diagOut) {
            *diagOut = "WinUsb_Initialize failed err=" + std::to_string(err);
        }
        return false;
    }

    HANDLE ovEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ovEvent) {
        WinUsb_Free(ifaceHandle);
        CloseHandle(devHandle);
        if (diagOut) {
            *diagOut = "CreateEvent failed";
        }
        return false;
    }

    UCHAR eventInPipe = 0x81u;
    USB_INTERFACE_DESCRIPTOR ifaceDesc{};
    if (WinUsb_QueryInterfaceSettings(ifaceHandle, 0, &ifaceDesc)) {
        for (UCHAR idx = 0; idx < ifaceDesc.bNumEndpoints; ++idx) {
            WINUSB_PIPE_INFORMATION pipe{};
            if (!WinUsb_QueryPipe(ifaceHandle, 0, idx, &pipe)) {
                continue;
            }
            WinUsb_AbortPipe(ifaceHandle, pipe.PipeId);
            WinUsb_FlushPipe(ifaceHandle, pipe.PipeId);
            if (pipe.PipeType == UsbdPipeTypeInterrupt && (pipe.PipeId & 0x80u) != 0u) {
                eventInPipe = pipe.PipeId;
            }
        }
    }

    auto waitOverlapped = [&](OVERLAPPED& ov, DWORD timeoutMs, DWORD& transferred, DWORD& lastErr) -> bool {
        if (GetLastError() != ERROR_IO_PENDING) {
            lastErr = GetLastError();
            return false;
        }
        const DWORD waitRc = WaitForSingleObject(ov.hEvent, timeoutMs);
        if (waitRc == WAIT_OBJECT_0) {
            if (WinUsb_GetOverlappedResult(ifaceHandle, &ov, &transferred, FALSE) != FALSE) {
                return true;
            }
            lastErr = GetLastError();
            return false;
        }
        lastErr = (waitRc == WAIT_TIMEOUT) ? ERROR_TIMEOUT : GetLastError();
        CancelIoEx(devHandle, &ov);
        DWORD ignored = 0u;
        WinUsb_GetOverlappedResult(ifaceHandle, &ov, &ignored, TRUE);
        return false;
    };

    auto sendHciCtrl = [&](const std::array<uint8_t, 3>& cmd, DWORD& transferred, DWORD& lastErr) -> bool {
        WINUSB_SETUP_PACKET setup{};
        setup.RequestType = static_cast<UCHAR>((0x01u << 5) | 0x00u); // Class | Device
        setup.Request = 0u;
        setup.Value = 0u;
        setup.Index = 0u;
        setup.Length = static_cast<USHORT>(cmd.size());
        std::array<uint8_t, 3> buf = cmd;
        ResetEvent(ovEvent);
        OVERLAPPED ov{};
        ov.hEvent = ovEvent;
        transferred = 0u;
        lastErr = ERROR_SUCCESS;
        if (WinUsb_ControlTransfer(
                ifaceHandle,
                setup,
                buf.data(),
                static_cast<ULONG>(buf.size()),
                &transferred,
                &ov) != FALSE) {
            return true;
        }
        return waitOverlapped(ov, 500u, transferred, lastErr);
    };

    auto readInterruptPacket = [&](uint8_t* dst, DWORD dstLen, DWORD timeoutMs, DWORD& outRead) -> bool {
        ResetEvent(ovEvent);
        OVERLAPPED ov{};
        ov.hEvent = ovEvent;
        outRead = 0u;
        if (WinUsb_ReadPipe(ifaceHandle, eventInPipe, dst, dstLen, &outRead, &ov) != FALSE) {
            return outRead > 0u;
        }
        DWORD dummyErr = 0u;
        return waitOverlapped(ov, timeoutMs, outRead, dummyErr) && outRead > 0u;
    };

    uint8_t drainBuf[260]{};
    int drainedEvents = 0;

    // 1) Cancel any active inquiry left behind by an unclean process exit.
    DWORD inqCancelBytes = 0u;
    DWORD inqCancelErr = 0u;
    const bool inqCancelOk = sendHciCtrl({0x02u, 0x04u, 0x00u}, inqCancelBytes, inqCancelErr);
    for (int attempt = 0; attempt < 8; ++attempt) {
        DWORD bytesRead = 0u;
        if (!readInterruptPacket(drainBuf, sizeof(drainBuf), 50u, bytesRead)) {
            break;
        }
        ++drainedEvents;
    }

    // 2) Issue HCI_Reset so the controller starts cleanly before BTstack's hci_power_control(HCI_POWER_ON).
    DWORD resetBytes = 0u;
    DWORD resetErr = 0u;
    bool hciResetOk = sendHciCtrl({0x03u, 0x0Cu, 0x00u}, resetBytes, resetErr);
    bool gotResetComplete = false;
    auto drainForResetComplete = [&]() {
        for (int attempt = 0; attempt < 24; ++attempt) {
            DWORD bytesRead = 0u;
            if (!readInterruptPacket(drainBuf, sizeof(drainBuf), 80u, bytesRead)) {
                break;
            }
            ++drainedEvents;
            if (bytesRead >= 6u && drainBuf[0] == 0x0Eu && drainBuf[3] == 0x03u && drainBuf[4] == 0x0Cu) {
                gotResetComplete = true;
                break;
            }
        }
    };
    drainForResetComplete();

    // 3) If Event IN pipe was halted, clear halt and try HCI_Reset once more.
    if (!gotResetComplete) {
        WinUsb_ResetPipe(ifaceHandle, eventInPipe);
        WinUsb_FlushPipe(ifaceHandle, eventInPipe);
        hciResetOk = sendHciCtrl({0x03u, 0x0Cu, 0x00u}, resetBytes, resetErr);
        drainForResetComplete();
    }

    WinUsb_FlushPipe(ifaceHandle, eventInPipe);
    CloseHandle(ovEvent);
    WinUsb_Free(ifaceHandle);
    CloseHandle(devHandle);

    if (diagOut) {
        *diagOut = "inqCancel=" + std::to_string(inqCancelOk ? 1 : 0) +
                   " hciReset=" + std::to_string(hciResetOk ? 1 : 0) +
                   " resetErr=" + std::to_string(resetErr) +
                   " resetCC=" + std::to_string(gotResetComplete ? 1 : 0) +
                   " drained=" + std::to_string(drainedEvents);
    }
    return hciResetOk;
}

} // namespace sony::ldac
