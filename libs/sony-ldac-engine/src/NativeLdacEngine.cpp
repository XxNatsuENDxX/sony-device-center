#include "sony/ldac/AvrcpMediaBridge.h"
#include "sony/ldac/NativeLdacEngine.h"
#include "sony/ldac/PersistentBtstackTlv.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <avrt.h>
#include <mmsystem.h>

extern "C" {
#include "btstack_config.h"
#include "bluetooth.h"
#include "btstack_debug.h"
#include "btstack_event.h"
#include "btstack_memory.h"
#include "btstack_run_loop.h"
#include "btstack_run_loop_windows.h"
#include "btstack_tlv.h"
#include "btstack_util.h"
#include "classic/a2dp_source.h"
#include "classic/avdtp.h"
#include "classic/avdtp_source.h"
#include "classic/avdtp_util.h"
#include "classic/avrcp.h"
#include "classic/avrcp_controller.h"
#include "classic/avrcp_target.h"
#include "classic/btstack_link_key_db_tlv.h"
#include "classic/btstack_sbc.h"
#include "classic/rfcomm.h"
#include "classic/sdp_client.h"
#include "classic/sdp_client_rfcomm.h"
#include "classic/sdp_server.h"
#include "classic/sdp_util.h"
#include "gap.h"
#include "hci.h"
#include "hci_cmd.h"
#include "hci_dump.h"
#include "hci_dump_windows_stdout.h"
#include "hci_transport.h"
#include "hci_transport_usb.h"
#include "l2cap.h"
}

#include "sony/transport/SonyDeviceFilter.h"
#include "sony/transport/SonyError.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace sony::ldac {

namespace {

std::mutex gEngineRegistryMutex;
NativeLdacEngine* gActiveEngine{nullptr};

// Static BTstack C structs and callback registrations (single active engine per process).
btstack_packet_callback_registration_t gHciEventCbReg;
btstack_context_callback_registration_t gDrainTasksCbReg;
btstack_timer_source_t gMediaTimer;
bool gMediaTimerArmed{false};
btstack_timer_source_t gShutdownTimer;
bool gShutdownTimerArmed{false};
btstack_timer_source_t gSdpRetryTimer;
bool gSdpRetryTimerArmed{false};
btstack_timer_source_t gConnectDelayTimer;
bool gConnectDelayTimerArmed{false};
btstack_timer_source_t gAvrcpConnectTimer;
bool gAvrcpConnectTimerArmed{false};
btstack_timer_source_t gHciInitWatchdogTimer;
bool gHciInitWatchdogTimerArmed{false};
btstack_timer_source_t gHciRetryPowerOnTimer;
bool gHciRetryPowerOnTimerArmed{false};

std::string describeBtstackStatus(uint8_t status) {
    switch (status) {
        case ERROR_CODE_PAGE_TIMEOUT:
            return "Headset did not respond (page timeout, status=4). Ensure it is on and in range/pairing mode.";
        case ERROR_CODE_AUTHENTICATION_FAILURE:
            return "Bluetooth authentication failed (status=5). Put headset in pairing mode and retry.";
        case ERROR_CODE_PIN_OR_KEY_MISSING:
            return "Bluetooth pairing key mismatch or missing (status=6). Put headset in pairing mode and retry.";
        case ERROR_CODE_CONNECTION_TIMEOUT:
            return "Bluetooth connection timed out (status=8).";
        case ERROR_CODE_REMOTE_USER_TERMINATED_CONNECTION:
            return "Headset closed the connection (status=19).";
        case ERROR_CODE_PAIRING_NOT_ALLOWED:
            return "Headset is not accepting pairing right now (status=24). Put headset in pairing mode and retry.";
        case L2CAP_CONNECTION_PIN_OR_LINK_KEY_MISSING:
            return "Bluetooth link key rejected by headset (status=99). Put headset in pairing mode and retry.";
        case L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_SECURITY:
            return "Bluetooth security/pairing was refused by the headset (status=102). Put headset in pairing mode and retry.";
        case L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES:
            return "Headset refused A2DP audio channel (no resources, status=103). Disconnect other paired devices (e.g. phone/tablet) or keep the headset in pairing mode and retry.";
        case L2CAP_CONNECTION_RESPONSE_RESULT_RTX_TIMEOUT:
            return "Bluetooth L2CAP handshake timed out (status=105). Ensure no other PC/phone is holding the headset, or put it in pairing mode.";
        case L2CAP_CONNECTION_BASEBAND_DISCONNECT:
            return "Bluetooth link dropped during A2DP setup (status=106). Ensure headset is powered on and nearby.";
        default:
            return "status=" + std::to_string(status);
    }
}

void shutdownTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gShutdownTimerArmed = false;
    btstack_run_loop_trigger_exit();
    btstack_run_loop_poll_data_sources_from_irq();
}

std::array<uint8_t, 128> gSdpA2dpSourceRecord{};
std::array<uint8_t, 200> gSdpAvrcpTargetRecord{};
std::array<uint8_t, 200> gSdpAvrcpControllerRecord{};
std::array<uint8_t, 16> gActiveCodecScratch{};
std::array<uint8_t, kAacCodecInfoSize> gActiveAacCodecScratch{};
std::array<uint8_t, 4> gActiveSbcCodecScratch{};
constexpr std::array<uint8_t, 4> kLocalSbcCapabilities = { 0xFFu, 0xFFu, 2u, 53u };
btstack_sbc_encoder_state_t gSbcEncoderState{};
bool gSbcEncoderReady{false};

PersistentBtstackTlv gPersistentTlv;
const btstack_tlv_t* gTlvImpl{nullptr};
std::string gTlvFilePath;

// Sony 128-bit RFCOMM Service UUIDs in big-endian byte order for BTstack SDP queries.
constexpr std::array<uint8_t, 16> kSonyUuidV2 = {
    0x95, 0x6c, 0x7b, 0x26, 0xd4, 0x9a, 0x4b, 0xa8,
    0xb0, 0x3f, 0xb1, 0x7d, 0x39, 0x3c, 0xb6, 0xe2
};
constexpr std::array<uint8_t, 16> kSonyUuidV1 = {
    0x96, 0xcc, 0x20, 0x3e, 0x50, 0x68, 0x46, 0xad,
    0xb3, 0x2d, 0xe3, 0x16, 0xf5, 0xe0, 0x69, 0xba
};

std::string normalizeMacUpper(const std::string& mac) {
    std::string hex;
    hex.reserve(12);
    for (char ch : mac) {
        if (std::isxdigit(static_cast<unsigned char>(ch))) {
            hex.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (hex.size() != 12) {
        return mac;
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

bool evaluateSonyCandidate(const std::string& name, const std::string& address) {
    sony::transport::DiscoveredDevice td;
    td.name = name;
    td.address = sony::transport::DeviceAddress(address);
    return sony::transport::isSonyCandidate(td);
}

std::mutex gDiagLogMutex;
std::filesystem::path gDiagLogPath;

std::filesystem::path resolveAppDataDir() {
    wchar_t localAppData[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    std::filesystem::path dir = (len > 0 && len < MAX_PATH)
        ? (std::filesystem::path(localAppData) / L"SonyBridge" / L"Sony Device Center")
        : (std::filesystem::temp_directory_path() / L"sony-device-center");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void initBtDiagLog() {
    std::lock_guard<std::mutex> lock(gDiagLogMutex);
    gDiagLogPath = resolveAppDataDir() / L"native-btstack.log";
    std::error_code ec;
    const auto sz = std::filesystem::file_size(gDiagLogPath, ec);
    const wchar_t* mode = (!ec && sz > (256ull * 1024ull)) ? L"w" : L"a";
    std::FILE* f = _wfopen(gDiagLogPath.c_str(), mode);
    if (f) {
        std::fclose(f);
    }
}

void logBtDiag(const std::string& msg) {
    std::lock_guard<std::mutex> lock(gDiagLogMutex);
    if (gDiagLogPath.empty()) {
        gDiagLogPath = resolveAppDataDir() / L"native-btstack.log";
    }
    std::FILE* f = _wfopen(gDiagLogPath.c_str(), L"a");
    if (!f) {
        return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    std::fprintf(
        f,
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] %s\n",
        static_cast<unsigned>(st.wYear),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond),
        static_cast<unsigned>(st.wMilliseconds),
        msg.c_str());
    std::fclose(f);
}

std::string resolveTlvPath(const std::string& addrUpper) {
    std::string cleanAddr = addrUpper;
    std::replace(cleanAddr.begin(), cleanAddr.end(), ':', '-');
    return (resolveAppDataDir() / ("btstack-tlv-" + cleanAddr + ".tlv")).string();
}

bool hasStoredLinkKeyOnBtThread(const std::string& addrStr) {
    if (!gTlvImpl || addrStr.empty()) {
        return false;
    }
    const btstack_link_key_db_t* db = btstack_link_key_db_tlv_get_instance(gTlvImpl, &gPersistentTlv);
    if (!db || !db->get_link_key) {
        return false;
    }
    bd_addr_t bdAddr{};
    if (!sscanf_bd_addr(addrStr.c_str(), bdAddr)) {
        return false;
    }
    link_key_t key{};
    link_key_type_t type{};
    return db->get_link_key(bdAddr, key, &type) != 0;
}

void drainTasksTrampoline(void* context) {
    auto* engine = static_cast<NativeLdacEngine*>(context);
    if (engine) {
        engine->_onRunLoopDrainTasks();
    }
}

void hciPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onHciPacket(packetType, channel, packet, size);
    }
}

void a2dpPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onA2dpPacket(packetType, channel, packet, size);
    }
}

uint8_t a2dpMediaConfigValidatorTrampoline(const avdtp_stream_endpoint_t* stream_endpoint, const uint8_t* event, uint16_t size) {
    if (!stream_endpoint || !event || size < 3u) {
        return 0u;
    }
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (!engine) {
        return 0u;
    }
    const uint8_t localSeid = avdtp_local_seid(stream_endpoint);
    const uint8_t subeventId = event[2];
    return engine->_validateIncomingA2dpConfig(localSeid, subeventId);
}

void avrcpPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onAvrcpPacket(packetType, channel, packet, size);
    }
}

void avrcpTargetPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onAvrcpTargetPacket(packetType, channel, packet, size);
    }
}

void avrcpControllerPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onAvrcpControllerPacket(packetType, channel, packet, size);
    }
}

void avrcpConnectTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gAvrcpConnectTimerArmed = false;
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onAvrcpConnectTimer();
    }
}

void sdpRfcommTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onSdpRfcommEvent(packetType, channel, packet, size);
    }
}

void rfcommPacketTrampoline(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onRfcommPacket(packetType, channel, packet, size);
    }
}

void mediaTimerTrampoline(btstack_timer_source_t* ts) {
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onMediaTimerTick();
    }
    if (gMediaTimerArmed) {
        btstack_run_loop_set_timer(ts, 3);
        btstack_run_loop_add_timer(ts);
    }
}

void sdpRetryTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gSdpRetryTimerArmed = false;
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onSdpRetryTimer();
    }
}

void connectDelayTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gConnectDelayTimerArmed = false;
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onConnectDelayTimer();
    }
}

void hciInitWatchdogTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gHciInitWatchdogTimerArmed = false;
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onHciInitWatchdogTimer();
    }
}

void hciRetryPowerOnTimerTrampoline(btstack_timer_source_t* /*ts*/) {
    gHciRetryPowerOnTimerArmed = false;
    NativeLdacEngine* engine = nullptr;
    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        engine = gActiveEngine;
    }
    if (engine) {
        engine->_onHciRetryPowerOnTimer();
    }
}

} // namespace

bool isRecoverableHciAuthFailure(uint8_t authStatus) noexcept {
    switch (authStatus) {
        case ERROR_CODE_AUTHENTICATION_FAILURE:
        case ERROR_CODE_PIN_OR_KEY_MISSING:
        case ERROR_CODE_PAIRING_NOT_ALLOWED:
            return true;
        default:
            return false;
    }
}

bool shouldRetryInquiryCancelWait(int inquiryCancelRetryCount) noexcept {
    return inquiryCancelRetryCount < 3;
}

bool shouldRetryAvdtpEstablishBusy(int avdtpBusyRetryCount, bool hasExistingAvdtp) noexcept {
    return hasExistingAvdtp && avdtpBusyRetryCount < 4;
}

std::array<ActiveA2dpCodec, 3> codecSelectionOrder(PreferredA2dpCodec preferred) noexcept {
    switch (preferred) {
        case PreferredA2dpCodec::Aac:
            return { ActiveA2dpCodec::Aac, ActiveA2dpCodec::Sbc, ActiveA2dpCodec::Ldac };
        case PreferredA2dpCodec::Sbc:
            return { ActiveA2dpCodec::Sbc, ActiveA2dpCodec::Aac, ActiveA2dpCodec::Ldac };
        case PreferredA2dpCodec::Ldac:
        case PreferredA2dpCodec::Auto:
        default:
            return { ActiveA2dpCodec::Ldac, ActiveA2dpCodec::Aac, ActiveA2dpCodec::Sbc };
    }
}

bool shouldRenegotiateA2dpCodec(
    PreferredA2dpCodec preferred,
    ActiveA2dpCodec active,
    bool remoteSupportsLdac,
    bool remoteSupportsAac,
    bool remoteSupportsSbc) noexcept {
    if (active == ActiveA2dpCodec::None) {
        return false;
    }
    switch (preferred) {
        case PreferredA2dpCodec::Ldac:
            return remoteSupportsLdac && active != ActiveA2dpCodec::Ldac;
        case PreferredA2dpCodec::Aac:
            return remoteSupportsAac && active != ActiveA2dpCodec::Aac;
        case PreferredA2dpCodec::Sbc:
            return remoteSupportsSbc && active != ActiveA2dpCodec::Sbc;
        case PreferredA2dpCodec::Auto:
        default: {
            ActiveA2dpCodec best = ActiveA2dpCodec::None;
            if (remoteSupportsLdac) {
                best = ActiveA2dpCodec::Ldac;
            } else if (remoteSupportsAac) {
                best = ActiveA2dpCodec::Aac;
            } else if (remoteSupportsSbc) {
                best = ActiveA2dpCodec::Sbc;
            }
            return best != ActiveA2dpCodec::None && active != best;
        }
    }
}

bool isIncomingCodecAcceptableForPreference(
    PreferredA2dpCodec preferred,
    ActiveA2dpCodec incoming) noexcept {
    if (preferred == PreferredA2dpCodec::Auto || incoming == ActiveA2dpCodec::None) {
        return true;
    }
    switch (preferred) {
        case PreferredA2dpCodec::Ldac: return incoming == ActiveA2dpCodec::Ldac;
        case PreferredA2dpCodec::Aac:  return incoming == ActiveA2dpCodec::Aac;
        case PreferredA2dpCodec::Sbc:  return incoming == ActiveA2dpCodec::Sbc;
        default:                       return true;
    }
}

A2dpConnectFailureAction classifyA2dpSignalingFailure(
    uint8_t status,
    int securityRetryCount,
    int busyRetryCount,
    bool generalRetryAttempted) noexcept {
    if (status == L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES) {
        return (busyRetryCount < 3)
            ? A2dpConnectFailureAction::RetryKeepKey
            : A2dpConnectFailureAction::Fail;
    }

    switch (status) {
        case L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_SECURITY:
        case L2CAP_CONNECTION_PIN_OR_LINK_KEY_MISSING:
        case ERROR_CODE_PIN_OR_KEY_MISSING:
        case ERROR_CODE_AUTHENTICATION_FAILURE:
        case ERROR_CODE_PAIRING_NOT_ALLOWED:
            return (securityRetryCount < 2)
                ? A2dpConnectFailureAction::DropKeyAndRetry
                : A2dpConnectFailureAction::Fail;
        case L2CAP_CONNECTION_RESPONSE_RESULT_RTX_TIMEOUT:
        case L2CAP_CONNECTION_BASEBAND_DISCONNECT:
            return !generalRetryAttempted
                ? A2dpConnectFailureAction::RetryKeepKey
                : A2dpConnectFailureAction::Fail;
        default:
            return A2dpConnectFailureAction::Fail;
    }
}

NativeLdacEngine::NativeLdacEngine() {
    std::error_code ec;
    const auto dir = resolveAppDataDir();
    std::vector<DiscoveredBtDevice> preHydrated;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string fname = entry.path().filename().string();
        if (fname.rfind("btstack-tlv-", 0) != 0 || entry.path().extension() != ".tlv") {
            continue;
        }
        PersistentBtstackTlv tlv;
        if (!tlv.open(entry.path().string())) {
            continue;
        }
        for (const auto& [mac, name] : tlv.deviceNames()) {
            const std::string normMac = normalizeMacUpper(mac);
            if (!evaluateSonyCandidate(name, normMac)) {
                continue;
            }
            const bool dup = std::any_of(preHydrated.begin(), preHydrated.end(), [&normMac](const DiscoveredBtDevice& d) {
                return d.address == normMac;
            });
            if (!dup) {
                preHydrated.push_back(DiscoveredBtDevice{
                    .address = normMac,
                    .name = name,
                    .rssi = 0,
                    .supportsAudioSink = true,
                    .isSonyCandidate = true,
                    .paired = true,
                    .seenInInquiry = false
                });
            }
        }
    }
    std::lock_guard<std::mutex> lock(_stateMutex);
    _status.discoveredDevices = std::move(preHydrated);
}

NativeLdacEngine::~NativeLdacEngine() {
    stop();
}

void NativeLdacEngine::setStatusCallback(StatusCallback cb) {
    std::lock_guard<std::mutex> lock(_stateMutex);
    _statusCallback = std::move(cb);
}

NativeLdacStatus NativeLdacEngine::statusSnapshot() const {
    std::lock_guard<std::mutex> lock(_stateMutex);
    return _status;
}

bool NativeLdacEngine::start(std::string* errorOut, bool waitForHci) {
    if (_btThreadRunning.load(std::memory_order_acquire)) {
        return true;
    }

    const auto adapters = enumerateWinUsbBluetoothAdapters();
    std::vector<AudioOutputDeviceInfo> audioDevs;
    if (waitForHci) {
        audioDevs = WasapiLoopbackCapture::enumerateOutputDevices();
    }
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.winUsbAdapters = adapters;
        if (!audioDevs.empty()) {
            _status.audioOutputDevices = audioDevs;
        }
        _status.lastError.clear();
    }

    if (adapters.empty()) {
        const std::string err =
            "No WinUSB Bluetooth USB device found. Install the built-in WinUSB driver for your Bluetooth USB adapter before starting the native C++ LDAC engine.";
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.engineRunning = false;
            _status.hciReady = false;
            _status.stateText = "No WinUSB Adapter";
            _status.lastError = err;
        }
        if (errorOut) {
            *errorOut = err;
        }
        _notifyStatus();
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        if (gActiveEngine != nullptr && gActiveEngine != this) {
            const std::string err = "Another native C++ LDAC engine instance is already running";
            if (errorOut) {
                *errorOut = err;
            }
            return false;
        }
        gActiveEngine = this;
    }

    _stopRequested.store(false, std::memory_order_release);
    _drainScheduled.store(false, std::memory_order_release);
    _hciReady.store(false, std::memory_order_release);
    _runLoopReady.store(false, std::memory_order_release);
    _hciInitRetryCount = 0;
    _btThreadRunning.store(true, std::memory_order_release);
    initBtDiagLog();
    logBtDiag("engine_start adapters=" + std::to_string(adapters.size()));

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.engineRunning = true;
        _status.hciReady = false;
        _status.stateText = "Starting BTstack WinUSB host...";
    }
    _notifyStatus();

    if (_btThread.joinable()) {
        _btThread.join();
    }
    _btThread = std::thread(&NativeLdacEngine::_btThreadMain, this);

    if (waitForHci) {
        // Wait briefly so obvious USB open / firmware hangs report clearly to caller.
        std::unique_lock<std::mutex> lk(_hciCvMutex);
        _hciCv.wait_for(lk, std::chrono::seconds(4), [this]() {
            return _hciReady.load(std::memory_order_acquire) || !_btThreadRunning.load(std::memory_order_acquire);
        });

        if (!_hciReady.load(std::memory_order_acquire) && _btThreadRunning.load(std::memory_order_acquire)) {
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                _status.stateText = "Waiting for BTstack HCI controller (may need cold USB firmware reset)...";
            }
            _notifyStatus();
        }
    }

    return true;
}

void NativeLdacEngine::stop() noexcept {
    _windowsVolumeMonitor.stop();
    if (!_btThreadRunning.load(std::memory_order_acquire) && !_btThread.joinable()) {
        return;
    }

    logBtDiag("engine_stop requested");
    cancelPending();
    _stopRequested.store(true, std::memory_order_release);
    _audioCapture.stop();

    if (_runLoopReady.load(std::memory_order_acquire)) {
        _postTask([this]() {
            _pendingNameRequests.clear();
            _nameRequestActive = false;
            _stopStreamingInternal(true);
            gMediaTimerArmed = false;
            btstack_run_loop_remove_timer(&gMediaTimer);
            gSdpRetryTimerArmed = false;
            btstack_run_loop_remove_timer(&gSdpRetryTimer);
            gConnectDelayTimerArmed = false;
            btstack_run_loop_remove_timer(&gConnectDelayTimer);
            gAvrcpConnectTimerArmed = false;
            btstack_run_loop_remove_timer(&gAvrcpConnectTimer);
            gHciInitWatchdogTimerArmed = false;
            btstack_run_loop_remove_timer(&gHciInitWatchdogTimer);
            gHciRetryPowerOnTimerArmed = false;
            btstack_run_loop_remove_timer(&gHciRetryPowerOnTimer);
            if (_inquiryActive) {
                gap_inquiry_stop();
            }
            _waitingAclDisconnectForRetry = false;
            _pendingDisconnectHandle = 0xFFFFu;
            _aclPreConnectPending = false;
            _pageRetryWithoutClockOffset = false;
            _inquiryActive = false;
            _inquiryCancelRetryCount = 0;
            _avdtpBusyRetryCount = 0;
            _nameRequestActive = false;
            _waitingInquiryCancelForConnect = false;
            _waitingNameCancelForConnect = false;
            _closingA2dpCid = 0;
            _pendingConnectMac.clear();

            btstack_run_loop_set_timer_handler(&gShutdownTimer, &shutdownTimerTrampoline);
            btstack_run_loop_set_timer(&gShutdownTimer, 2500);
            btstack_run_loop_add_timer(&gShutdownTimer);
            gShutdownTimerArmed = true;

            hci_power_control(HCI_POWER_OFF);
        });
    }

    if (_btThread.joinable()) {
        _btThread.join();
    }

    {
        std::lock_guard<std::mutex> lock(gEngineRegistryMutex);
        if (gActiveEngine == this) {
            gActiveEngine = nullptr;
        }
    }

    _hciReady.store(false, std::memory_order_release);
    _runLoopReady.store(false, std::memory_order_release);
    _drainScheduled.store(false, std::memory_order_release);
    _btThreadRunning.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _userAuthorizedPairMac.clear();
        _status.engineRunning = false;
        _status.hciReady = false;
        _status.scanning = false;
        _status.connecting = false;
        _status.streaming = false;
        _status.activeCodecSummary.clear();
        _status.activeBitrateKbps = 0u;
        _status.activeSampleRateHz = 0u;
        _status.stateText = "Stopped";
    }
    _notifyStatus();
}

void NativeLdacEngine::startScan() {
    if (!_hciReady.load(std::memory_order_acquire)) {
        return;
    }
    _postTask([this]() {
        if (!_pendingConnectMac.empty() ||
            gConnectDelayTimerArmed ||
            _waitingAclDisconnectForRetry ||
            _aclPreConnectPending ||
            _a2dpCid != 0 ||
            _a2dpStreaming) {
            return;
        }
        _pendingNameRequests.clear();
        _nameRequestActive = false;
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.scanning = true;
            _status.lastError.clear();
            _status.stateText = "Scanning Classic Bluetooth devices...";
        }
        _notifyStatus();
        const int inqErr = gap_inquiry_start(8);
        if (inqErr == ERROR_CODE_SUCCESS) {
            _inquiryActive = true;
        }
        logBtDiag("scan_start err=" + std::to_string(inqErr));
    });
}

void NativeLdacEngine::stopScan() {
    if (!_hciReady.load(std::memory_order_acquire)) {
        return;
    }
    _postTask([this]() {
        _pendingNameRequests.clear();
        _nameRequestActive = false;
        _waitingInquiryCancelForConnect = false;
        _waitingNameCancelForConnect = false;
        const int stopErr = gap_inquiry_stop();
        logBtDiag("scan_stop err=" + std::to_string(stopErr));
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.scanning = false;
            if (!_status.streaming) {
                _status.stateText = "HCI Ready";
            }
        }
        _notifyStatus();
    });
}

void NativeLdacEngine::connectAndStream(const std::string& macAddress,
                                        uint32_t preferredSampleRateHz,
                                        LdacQualityMode qualityMode,
                                        const std::string& audioDeviceId) {
    if (!_hciReady.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.lastError = "Start the native BTstack engine before streaming.";
        }
        _notifyStatus();
        return;
    }

    const std::string normMac = normalizeMacUpper(macAddress);
    if (!_isAllowedSonyAddress(normMac)) {
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.lastError = "Only Sony Bluetooth devices are supported (" + normMac + " is not a Sony device).";
            _status.stateText = "Blocked non-Sony device";
        }
        _notifyStatus();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        ++_status.connectGeneration;
        _userAuthorizedPairMac = normMac;
        _status.scanning = false;
        _status.connecting = true;
        _status.streaming = false;
        _status.targetAddress = normMac;
        _status.lastError.clear();
        _status.stateText = "Connecting A2DP (LDAC / AAC / SBC) to " + normMac + "...";
    }

    _postTask([this, normMac, preferredSampleRateHz, qualityMode, audioDeviceId]() {
        bd_addr_t targetBdAddr{};
        if (!sscanf_bd_addr(normMac.c_str(), targetBdAddr)) {
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                _status.connecting = false;
                _status.lastError = "Invalid Bluetooth MAC address: " + normMac;
            }
            _notifyStatus();
            return;
        }

        _cancelConnectTimer();
        _stopStreamingInternal(true);
        _preferredSampleRateHz = preferredSampleRateHz == 0u ? 96000u : preferredSampleRateHz;
        _qualityMode = qualityMode;
        _audioDeviceId = audioDeviceId;
        _remoteLdacSeid = 0;
        _remoteLdacCaps.clear();
        _remoteAacSeid = 0;
        _remoteAacCaps = {};
        _aacNegotiatedConfig = {};
        _remoteSbcSeid = 0;
        _remoteSbcFreqMask = 0;
        _remoteSbcMinBitpool = 2;
        _remoteSbcMaxBitpool = 53;
        _activeCodec = ActiveA2dpCodec::None;
        _activeLocalSeid = _localSeid;
        _connectRetryAttempted = false;
        _securityRetryCount = 0;
        _refusedResourcesRetryCount = 0;
        _inquiryCancelRetryCount = 0;
        _avdtpBusyRetryCount = 0;
        _waitingAclDisconnectForRetry = false;
        _pendingDisconnectHandle = 0xFFFFu;
        _aclPreConnectPending = false;
        _pageRetryWithoutClockOffset = false;
        _waitingInquiryCancelForConnect = false;
        _waitingNameCancelForConnect = false;
        _signalingFailedThisAttempt = false;
        _pendingConnectMac = normMac;

        const bool wasNameActive = _nameRequestActive;
        const bool wasInquiryActive = _inquiryActive;
        bool wasScanning = false;
        uint64_t connectGen = 0;
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _userAuthorizedPairMac = normMac;
            connectGen = _status.connectGeneration;
            wasScanning = _status.scanning;
            _status.scanning = false;
            _status.connecting = true;
            _status.streaming = false;
            _status.targetAddress = normMac;
            _status.preferredSampleRateHz = _preferredSampleRateHz;
            _status.qualityMode = _qualityMode;
            _status.activeCodec = ActiveA2dpCodec::None;
            _status.lastError.clear();
            _status.stateText = "Connecting A2DP (LDAC / AAC / SBC) to " + normMac + "...";
        }
        _notifyStatus();

        _pendingNameRequests.clear();
        int inqStopErr = -1;
        if (wasInquiryActive) {
            // Set before gap_inquiry_stop() because BTstack emits GAP_EVENT_INQUIRY_COMPLETE synchronously when pre-start.
            _waitingInquiryCancelForConnect = true;
            inqStopErr = gap_inquiry_stop();
            if (inqStopErr != ERROR_CODE_SUCCESS || !_inquiryActive) {
                _waitingInquiryCancelForConnect = false;
            }
        } else {
            inqStopErr = gap_inquiry_stop();
        }
        int nameCancelErr = -1;
        if (wasNameActive) {
            bd_addr_t activeAddr{};
            std::memcpy(activeAddr, _activeNameRequestAddr.data(), sizeof(activeAddr));
            if (hci_can_send_command_packet_now()) {
                nameCancelErr = hci_send_cmd(&hci_remote_name_request_cancel, activeAddr);
                if (nameCancelErr == ERROR_CODE_SUCCESS) {
                    _waitingNameCancelForConnect = true;
                }
            }
        }

        const bool hasKey = hasStoredLinkKeyOnBtThread(normMac);
        logBtDiag(
            "connect_request gen=" + std::to_string(connectGen) +
            " mac=" + normMac +
            " hasKey=" + std::to_string(hasKey ? 1 : 0) +
            " wasInquiry=" + std::to_string(wasInquiryActive ? 1 : 0) +
            " inqStopErr=" + std::to_string(inqStopErr) +
            " wasName=" + std::to_string(wasNameActive ? 1 : 0) +
            " nameCancelErr=" + std::to_string(nameCancelErr) +
            " wasScanning=" + std::to_string(wasScanning ? 1 : 0) +
            " closingCid=" + std::to_string(_closingA2dpCid));

        if (wasInquiryActive || _waitingInquiryCancelForConnect || _waitingNameCancelForConnect ||
            wasNameActive || wasScanning || _closingA2dpCid != 0) {
            // Give the WinUSB controller time (or wait for inquiry/name cancel completion) before paging ACL.
            _scheduleConnectTimer(1200u);
            return;
        }

        _onConnectDelayTimer();
    });
}

void NativeLdacEngine::_onHciInitWatchdogTimer() {
    if (_hciReady.load(std::memory_order_acquire) || _stopRequested.load(std::memory_order_acquire)) {
        return;
    }

    logBtDiag("hci_init_timeout attempt=" + std::to_string(_hciInitRetryCount));
    if (_hciInitRetryCount == 0) {
        ++_hciInitRetryCount;
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.stateText = "Resetting Bluetooth USB adapter...";
        }
        _notifyStatus();
        hci_power_control(HCI_POWER_OFF);
        btstack_run_loop_set_timer_handler(&gHciRetryPowerOnTimer, &hciRetryPowerOnTimerTrampoline);
        btstack_run_loop_set_timer(&gHciRetryPowerOnTimer, 1200);
        btstack_run_loop_add_timer(&gHciRetryPowerOnTimer);
        gHciRetryPowerOnTimerArmed = true;
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.stateText = "HCI Timeout";
        _status.lastError =
            "Bluetooth USB adapter did not respond to HCI Reset. Try toggling Bluetooth or replugging the adapter.";
    }
    _notifyStatus();
}

void NativeLdacEngine::_onHciRetryPowerOnTimer() {
    if (_hciReady.load(std::memory_order_acquire) || _stopRequested.load(std::memory_order_acquire)) {
        return;
    }

    const auto adapters = enumerateWinUsbBluetoothAdapters();
    for (const auto& info : adapters) {
        if (info.knownBluetoothVendor && !info.devicePath.empty()) {
            std::string resetDiag;
            const bool ok = resetWinUsbBluetoothPipes(info.devicePath, &resetDiag);
            logBtDiag(
                "reset_pipes_retry vid=" + std::to_string(info.vendorId) +
                " pid=" + std::to_string(info.productId) +
                " ok=" + std::to_string(ok ? 1 : 0) +
                " " + resetDiag);
        }
    }

    logBtDiag("hci_retry_power_on");
    btstack_run_loop_set_timer_handler(&gHciInitWatchdogTimer, &hciInitWatchdogTimerTrampoline);
    btstack_run_loop_set_timer(&gHciInitWatchdogTimer, 4500);
    btstack_run_loop_add_timer(&gHciInitWatchdogTimer);
    gHciInitWatchdogTimerArmed = true;
    hci_power_control(HCI_POWER_ON);
}

void NativeLdacEngine::_onConnectDelayTimer() {
    if (!_hciReady.load(std::memory_order_acquire) ||
        _stopRequested.load(std::memory_order_acquire) ||
        _pendingConnectMac.empty()) {
        return;
    }

    _waitingInquiryCancelForConnect = false;
    _waitingNameCancelForConnect = false;
    if (_inquiryActive) {
        if (shouldRetryInquiryCancelWait(_inquiryCancelRetryCount)) {
            ++_inquiryCancelRetryCount;
            const int stopErr = gap_inquiry_stop();
            logBtDiag(
                "connect_delay inquiry_still_active retry=" + std::to_string(_inquiryCancelRetryCount) +
                " stopErr=" + std::to_string(stopErr));
            _scheduleConnectTimer(300u);
            return;
        }
        logBtDiag("connect_delay inquiry cancel timeout after 3 retries; force-clearing _inquiryActive");
        _inquiryActive = false;
    }

    _waitingAclDisconnectForRetry = false;
    _pendingDisconnectHandle = 0xFFFFu;

    bd_addr_t targetBdAddr{};
    if (!sscanf_bd_addr(_pendingConnectMac.c_str(), targetBdAddr)) {
        _failPendingConnect("Invalid Bluetooth MAC address: " + _pendingConnectMac, "Invalid MAC address");
        return;
    }

    hci_connection_t* existing = hci_connection_for_bd_addr_and_type(targetBdAddr, BD_ADDR_TYPE_ACL);
    if (existing && existing->state == OPEN) {
        logBtDiag("connect_delay acl_already_open mac=" + _pendingConnectMac + " handle=" + std::to_string(existing->con_handle));
        _aclPreConnectPending = false;
        _startA2dpSignaling(targetBdAddr);
        return;
    }
    if (existing && existing->state == SENT_CREATE_CONNECTION) {
        logBtDiag("connect_delay acl_create_already_in_flight mac=" + _pendingConnectMac);
        _aclPreConnectPending = true;
        return;
    }

    if (!hci_can_send_command_packet_now()) {
        _scheduleConnectTimer(100u);
        return;
    }

    // Sony headsets (e.g. ULT WEAR) advertise Page_Scan_Repetition_Mode = R2 (2.56s);
    // using R2 avoids intermittent/persistent Page Timeout (status=4) from BTstack's R0 default.
    constexpr uint8_t pageScanRep = 2u;
    uint16_t clockOffset = 0u;
    if (!_pageRetryWithoutClockOffset) {
        const auto it = _cachedPageParams.find(_pendingConnectMac);
        if (it != _cachedPageParams.end() &&
            (std::chrono::steady_clock::now() - it->second.seenAt) <= std::chrono::seconds(45)) {
            clockOffset = it->second.clockOffset;
        }
    }

    _aclPreConnectPending = true;
    const uint8_t hciErr = hci_send_cmd(
        &hci_create_connection,
        targetBdAddr,
        hci_usable_acl_packet_types(),
        pageScanRep,
        0u,
        clockOffset,
        hci_get_allow_role_switch());
    logBtDiag(
        "hci_create_connection mac=" + _pendingConnectMac +
        " pageScanRep=2 clockOffset=" + std::to_string(clockOffset) +
        " hciErr=" + std::to_string(hciErr));
    if (hciErr == ERROR_CODE_ACL_CONNECTION_ALREADY_EXISTS) {
        _aclPreConnectPending = false;
        hci_connection_t* cur = hci_connection_for_bd_addr_and_type(targetBdAddr, BD_ADDR_TYPE_ACL);
        if (cur && cur->state == OPEN) {
            _startA2dpSignaling(targetBdAddr);
        } else {
            _scheduleConnectTimer(250u);
        }
    } else if (hciErr != ERROR_CODE_SUCCESS) {
        _aclPreConnectPending = false;
        _startA2dpSignaling(targetBdAddr);
    }
}

void NativeLdacEngine::stopStream() {
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _userAuthorizedPairMac.clear();
        _status.connecting = false;
    }
    if (!_runLoopReady.load(std::memory_order_acquire)) {
        _audioCapture.stop();
        return;
    }
    _postTask([this]() {
        _cancelConnectTimer();
        _waitingAclDisconnectForRetry = false;
        _pendingDisconnectHandle = 0xFFFFu;
        _aclPreConnectPending = false;
        _pageRetryWithoutClockOffset = false;
        _inquiryCancelRetryCount = 0;
        _avdtpBusyRetryCount = 0;
        _waitingInquiryCancelForConnect = false;
        _waitingNameCancelForConnect = false;
        _closingA2dpCid = 0;
        _pendingConnectMac.clear();
        logBtDiag("stop_stream called");
        _stopStreamingInternal(true);
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.connecting = false;
            _status.streaming = false;
            _status.activeCodec = ActiveA2dpCodec::None;
            _status.activeCodecSummary.clear();
            _status.activeBitrateKbps = 0u;
            _status.activeSampleRateHz = 0u;
            _status.stateText = _hciReady.load(std::memory_order_acquire) ? "HCI Ready" : "Stopped";
        }
        _notifyStatus();
    });
}

void NativeLdacEngine::unpairDevice(const std::string& macAddress) {
    const std::string normMac = normalizeMacUpper(macAddress);
    if (normMac.empty()) {
        return;
    }

    auto removeLocalState = [this, normMac]() {
        std::lock_guard<std::mutex> lock(_stateMutex);
        if (_userAuthorizedPairMac == normMac) {
            _userAuthorizedPairMac.clear();
        }
        std::erase_if(_status.discoveredDevices, [&normMac](const DiscoveredBtDevice& d) {
            return d.address == normMac;
        });
        if (_status.targetAddress == normMac) {
            _status.targetAddress.clear();
            _status.streaming = false;
            _status.activeCodec = ActiveA2dpCodec::None;
            _status.activeCodecSummary.clear();
            _status.activeBitrateKbps = 0u;
            _status.activeSampleRateHz = 0u;
        }
        if (!_status.streaming) {
            _status.stateText = "Unpaired " + normMac;
        }
    };

    if (!_runLoopReady.load(std::memory_order_acquire)) {
        removeLocalState();
        _notifyStatus();
        return;
    }

    _postTask([this, normMac, removeLocalState]() {
        bd_addr_t targetBdAddr{};
        if (sscanf_bd_addr(normMac.c_str(), targetBdAddr)) {
            if (_status.targetAddress == normMac) {
                _stopStreamingInternal(true);
            }
            uint16_t cidToDisconnect = 0;
            {
                std::lock_guard<std::mutex> lock(_rfcommMutex);
                if (_rfcommTargetAddr == normMac) {
                    cidToDisconnect = _rfcommCid;
                    _rfcommCid = 0;
                    _rfcommConnected = false;
                    _rfcommConnecting = false;
                    _rfcommTxQueue.clear();
                    _rfcommRxQueue.clear();
                    _rfcommTxPending = false;
                    _rfcommCv.notify_all();
                }
            }
            if (cidToDisconnect != 0) {
                rfcomm_disconnect(cidToDisconnect);
            }
            if (hci_connection_t* conn = hci_connection_for_bd_addr_and_type(targetBdAddr, BD_ADDR_TYPE_ACL)) {
                gap_disconnect(conn->con_handle);
            }
            gap_drop_link_key_for_bd_addr(targetBdAddr);
        }
        gPersistentTlv.removeDeviceName(normMac);

        removeLocalState();
        _notifyStatus();
    });
}

void NativeLdacEngine::setQualityMode(LdacQualityMode qualityMode) {
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.qualityMode = qualityMode;
    }
    if (!_runLoopReady.load(std::memory_order_acquire)) {
        _qualityMode = qualityMode;
        _notifyStatus();
        return;
    }
    _postTask([this, qualityMode]() {
        _qualityMode = qualityMode;
        if (_ldacEncoder.isOpen()) {
            _ldacEncoder.setQualityMode(qualityMode);
            const uint32_t rate = _negotiatedConfig.sampleRateHz != 0u ? _negotiatedConfig.sampleRateHz : _preferredSampleRateHz;
            const int br = _ldacEncoder.currentBitrateKbps();
            const uint32_t reportedBr = br > 0 ? static_cast<uint32_t>(br) : qualityModeToBitrateKbps(qualityMode, rate);
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.qualityMode = qualityMode;
            _status.activeBitrateKbps = reportedBr;
            _status.activeCodecSummary = "LDAC " + qualityModeLabel(qualityMode) + " (" + std::to_string(reportedBr) + " kbps)";
        }
        _notifyStatus();
    });
}

void NativeLdacEngine::setPreferredSampleRate(uint32_t sampleRateHz) {
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.preferredSampleRateHz = sampleRateHz;
        _preferredSampleRateHz = sampleRateHz;
    }
    _notifyStatus();
}

void NativeLdacEngine::setPreferredCodec(PreferredA2dpCodec codec) {
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.preferredCodec = codec;
        ++_status.preferredCodecGeneration;
    }
    if (!_runLoopReady.load(std::memory_order_acquire)) {
        _preferredCodec = codec;
        _notifyStatus();
        return;
    }
    _postTask([this, codec]() {
        _preferredCodec = codec;
        const bool haveActiveA2dp =
            (_a2dpCid != 0) && (_a2dpStreaming || _a2dpStreamEstablished);
        const bool allRemoteUnknown =
            (_remoteLdacSeid == 0 && _remoteAacSeid == 0 && _remoteSbcSeid == 0);
        const bool needRenegotiate = haveActiveA2dp && shouldRenegotiateA2dpCodec(
            codec,
            _activeCodec,
            allRemoteUnknown ? true : (_remoteLdacSeid != 0),
            allRemoteUnknown ? true : (_remoteAacSeid != 0),
            allRemoteUnknown ? true : (_remoteSbcSeid != 0));

        logBtDiag(
            "set_preferred_codec pref=" + std::to_string(static_cast<int>(codec)) +
            " active=" + std::to_string(static_cast<int>(_activeCodec)) +
            " a2dpCid=" + std::to_string(_a2dpCid) +
            " renegotiate=" + std::to_string(needRenegotiate ? 1 : 0));

        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            _status.preferredCodec = codec;
        }
        if (needRenegotiate) {
            _renegotiateA2dpForPreferredCodec();
            return;
        }
        _notifyStatus();
    });
}

void NativeLdacEngine::setAudioDeviceId(const std::string& audioDeviceId) {
    if (!_runLoopReady.load(std::memory_order_acquire)) {
        _audioDeviceId = audioDeviceId;
        return;
    }
    _postTask([this, audioDeviceId]() {
        if (_audioDeviceId == audioDeviceId) {
            return;
        }
        _audioDeviceId = audioDeviceId;
        if (!_audioCapture.isRunning() || !_a2dpStreaming) {
            return;
        }
        _audioCapture.stop();
        _ringBuffer.clear();
        _ringBuffer.resetStats();
        std::string wasapiErr;
        if (!_audioCapture.start(_audioDeviceId, _ringBuffer, &wasapiErr)) {
            logBtDiag("hot_switch_audio_capture_failed err=" + wasapiErr);
            return;
        }
        uint32_t outRate = (_negotiatedConfig.sampleRateHz != 0u) ? _negotiatedConfig.sampleRateHz : 96000u;
        if (_activeCodec == ActiveA2dpCodec::Aac) {
            outRate = (_aacNegotiatedConfig.sampleRateHz != 0u) ? _aacNegotiatedConfig.sampleRateHz : 48000u;
        } else if (_activeCodec == ActiveA2dpCodec::Sbc) {
            outRate = (_sbcSampleRateHz != 0u) ? _sbcSampleRateHz : 48000u;
        }
        _captureSampleRateHz = _audioCapture.sampleRateHz();
        _captureFormatGeneration = _audioCapture.formatGeneration();
        _resampler.configure(_captureSampleRateHz, outRate);
        _resampledAccumulator.clear();
        logBtDiag("hot_switch_audio_capture_ok sr=" + std::to_string(_captureSampleRateHz));
    });
}

void NativeLdacEngine::_renegotiateA2dpForPreferredCodec() {
    std::string targetMac = _pendingConnectMac;
    if (targetMac.empty()) {
        std::lock_guard<std::mutex> lock(_stateMutex);
        targetMac = _status.targetAddress;
    }
    if (targetMac.empty()) {
        _notifyStatus();
        return;
    }

    _cancelConnectTimer();
    _stopStreamingInternal(/*closeSignaling=*/true);
    _remoteLdacSeid = 0;
    _remoteLdacCaps.clear();
    _remoteAacSeid = 0;
    _remoteAacCaps = {};
    _aacNegotiatedConfig = {};
    _remoteSbcSeid = 0;
    _remoteSbcFreqMask = 0;
    _remoteSbcMinBitpool = 2;
    _remoteSbcMaxBitpool = 53;
    _activeCodec = ActiveA2dpCodec::None;
    _activeLocalSeid = _localSeid;
    _connectRetryAttempted = false;
    _securityRetryCount = 0;
    _refusedResourcesRetryCount = 0;
    _inquiryCancelRetryCount = 0;
    _avdtpBusyRetryCount = 0;
    _waitingAclDisconnectForRetry = false;
    _pendingDisconnectHandle = 0xFFFFu;
    _aclPreConnectPending = false;
    _pageRetryWithoutClockOffset = false;
    _waitingInquiryCancelForConnect = false;
    _waitingNameCancelForConnect = false;
    _signalingFailedThisAttempt = false;
    _pendingConnectMac = targetMac;

    const char* targetCodecLabel = "Auto (LDAC / AAC / SBC)";
    if (_preferredCodec == PreferredA2dpCodec::Ldac) {
        targetCodecLabel = "LDAC";
    } else if (_preferredCodec == PreferredA2dpCodec::Aac) {
        targetCodecLabel = "AAC";
    } else if (_preferredCodec == PreferredA2dpCodec::Sbc) {
        targetCodecLabel = "SBC";
    }

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        ++_status.connectGeneration;
        _userAuthorizedPairMac = targetMac;
        _status.scanning = false;
        _status.connecting = true;
        _status.streaming = false;
        _status.activeCodec = ActiveA2dpCodec::None;
        _status.activeCodecSummary.clear();
        _status.activeBitrateKbps = 0u;
        _status.activeSampleRateHz = 0u;
        _status.lastError.clear();
        _status.stateText = std::string("Switching A2DP codec to ") + targetCodecLabel + "...";
    }
    logBtDiag("renegotiate_a2dp target=" + targetMac + " pref=" + std::to_string(static_cast<int>(_preferredCodec)));
    _notifyStatus();
    _scheduleConnectTimer(700u);
}

uint8_t NativeLdacEngine::_validateIncomingA2dpConfig(uint8_t localSeid, uint8_t subeventId) const noexcept {
    ActiveA2dpCodec incoming = ActiveA2dpCodec::None;
    if (localSeid != 0 && localSeid == _localSeid) {
        incoming = ActiveA2dpCodec::Ldac;
    } else if (localSeid != 0 && localSeid == _localAacSeid) {
        incoming = ActiveA2dpCodec::Aac;
    } else if (localSeid != 0 && localSeid == _localSbcSeid) {
        incoming = ActiveA2dpCodec::Sbc;
    } else if (subeventId == A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_OTHER_CONFIGURATION) {
        incoming = ActiveA2dpCodec::Ldac;
    } else if (subeventId == A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CONFIGURATION) {
        incoming = ActiveA2dpCodec::Aac;
    } else if (subeventId == A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION) {
        incoming = ActiveA2dpCodec::Sbc;
    }

    if (!isIncomingCodecAcceptableForPreference(_preferredCodec, incoming)) {
        return AVDTP_ERROR_CODE_SEP_IN_USE;
    }
    return 0u;
}

bool NativeLdacEngine::isActive() const noexcept {
    return _hciReady.load(std::memory_order_acquire);
}

bool NativeLdacEngine::_isAllowedSonyAddress(const std::string& normMac) const {
    if (normMac.empty()) {
        return false;
    }
    if (sony::transport::hasSonyOui(normMac)) {
        return true;
    }
    std::lock_guard<std::mutex> lock(_stateMutex);
    for (const auto& d : _status.discoveredDevices) {
        if (d.address == normMac && d.isSonyCandidate) {
            return true;
        }
    }
    return false;
}

bool NativeLdacEngine::_isUserAuthorizedPairTarget(const std::string& normMac) const {
    if (normMac.empty()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(_stateMutex);
    return _userAuthorizedPairMac == normMac;
}

std::vector<sony::transport::DiscoveredDevice> NativeLdacEngine::discoveredDevices() const {
    std::lock_guard<std::mutex> lock(_stateMutex);
    std::vector<sony::transport::DiscoveredDevice> out;
    out.reserve(_status.discoveredDevices.size() + 1u);
    for (const auto& d : _status.discoveredDevices) {
        if (!d.isSonyCandidate) {
            continue;
        }
        sony::transport::DiscoveredDevice dev;
        dev.name = d.name;
        dev.address = sony::transport::DeviceAddress(d.address);
        dev.paired = d.paired;
        dev.connected = (!_status.targetAddress.empty() && d.address == _status.targetAddress && _status.streaming);
        out.push_back(std::move(dev));
    }
    return out;
}

void NativeLdacEngine::open(const sony::transport::DeviceAddress& address) {
    if (!_hciReady.load(std::memory_order_acquire)) {
        throw sony::SonyException(
            sony::SonyErrorCode::Disconnected,
            "Native BTstack WinUSB host is not running");
    }

    const std::string normMac = normalizeMacUpper(address.str());
    if (!_isAllowedSonyAddress(normMac)) {
        throw sony::SonyException(
            sony::SonyErrorCode::Unsupported,
            "Only Sony Bluetooth devices are supported (" + normMac + ")");
    }
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _userAuthorizedPairMac = normMac;
    }
    {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        _rfcommConnecting = true;
        _rfcommConnected = false;
        _rfcommCancelled = false;
        _rfcommTriedV1Fallback = false;
        _rfcommFoundChannel = 0;
        _rfcommSdpRetryCount = 0;
        _rfcommCid = 0;
        _rfcommError.clear();
        _rfcommTargetAddr = normMac;
        _rfcommTxQueue.clear();
        _rfcommRxQueue.clear();
        _rfcommTxPending = false;
    }

    logBtDiag("rfcomm_open target=" + normMac);
    _postTask([this]() {
        _pendingNameRequests.clear();
        _nameRequestActive = false;
        _sendNextSdpUuidQuery();
    });

    std::unique_lock<std::mutex> lk(_rfcommMutex);
    const bool done = _rfcommCv.wait_for(lk, std::chrono::seconds(15), [this]() {
        return !_rfcommConnecting || _rfcommConnected || _rfcommCancelled || !_rfcommError.empty();
    });
    if (_rfcommCancelled) {
        _rfcommConnecting = false;
        throw sony::SonyException(sony::SonyErrorCode::Disconnected, "Native RFCOMM connect cancelled");
    }
    if (!done || !_rfcommConnected) {
        _rfcommConnecting = false;
        const std::string msg = _rfcommError.empty() ? "Native BTstack Sony RFCOMM connect timed out" : _rfcommError;
        logBtDiag("rfcomm_open_failed target=" + normMac + " err=\"" + msg + "\"");
        throw sony::SonyException(sony::SonyErrorCode::TransportFailure, msg);
    }
    logBtDiag("rfcomm_open_ok target=" + normMac + " cid=" + std::to_string(_rfcommCid));
}

void NativeLdacEngine::close() noexcept {
    uint16_t cidToClose = 0;
    {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        cidToClose = _rfcommCid;
        _rfcommCid = 0;
        _rfcommConnecting = false;
        _rfcommConnected = false;
        _rfcommTxQueue.clear();
        _rfcommRxQueue.clear();
        _rfcommTxPending = false;
        _rfcommCv.notify_all();
    }
    if (_runLoopReady.load(std::memory_order_acquire)) {
        _postTask([this, cidToClose]() {
            if (cidToClose != 0) {
                rfcomm_disconnect(cidToClose);
            }
            if (_a2dpCid == 0 &&
                !_a2dpStreaming &&
                _pendingConnectMac.empty() &&
                !gConnectDelayTimerArmed &&
                !_waitingAclDisconnectForRetry &&
                !_aclPreConnectPending) {
                std::lock_guard<std::mutex> lock(_stateMutex);
                _userAuthorizedPairMac.clear();
            }
        });
    } else {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _userAuthorizedPairMac.clear();
    }
}

void NativeLdacEngine::cancelPending() noexcept {
    {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        _rfcommCancelled = true;
        _rfcommConnecting = false;
        _rfcommCv.notify_all();
    }
}

bool NativeLdacEngine::isConnected() const noexcept {
    std::lock_guard<std::mutex> lock(_rfcommMutex);
    return _rfcommConnected && _rfcommCid != 0;
}

size_t NativeLdacEngine::send(std::span<const std::byte> data) {
    if (data.empty()) {
        return 0;
    }
    uint16_t cid = 0;
    bool needRequest = false;
    {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        if (!_rfcommConnected || _rfcommCid == 0) {
            throw sony::SonyException(sony::SonyErrorCode::Disconnected, "Native RFCOMM not connected");
        }
        cid = _rfcommCid;
        const auto* bytes = reinterpret_cast<const uint8_t*>(data.data());
        _rfcommTxQueue.insert(_rfcommTxQueue.end(), bytes, bytes + data.size());
        if (!_rfcommTxPending) {
            _rfcommTxPending = true;
            needRequest = true;
        }
    }
    if (needRequest) {
        _postTask([cid]() {
            rfcomm_request_can_send_now_event(cid);
        });
    }
    return data.size();
}

size_t NativeLdacEngine::receive(std::span<std::byte> buffer) {
    if (buffer.empty()) {
        return 0;
    }
    std::unique_lock<std::mutex> lk(_rfcommMutex);
    const bool ready = _rfcommCv.wait_for(lk, std::chrono::milliseconds(2500), [this]() {
        return !_rfcommRxQueue.empty() || !_rfcommConnected || _rfcommCancelled;
    });
    if (!ready) {
        throw sony::SonyException(sony::SonyErrorCode::Timeout, "Native RFCOMM receive timed out");
    }
    if (_rfcommRxQueue.empty()) {
        throw sony::SonyException(sony::SonyErrorCode::Disconnected, "Native RFCOMM closed");
    }

    const size_t count = std::min(buffer.size(), _rfcommRxQueue.size());
    auto* dst = reinterpret_cast<uint8_t*>(buffer.data());
    for (size_t i = 0; i < count; ++i) {
        dst[i] = _rfcommRxQueue.front();
        _rfcommRxQueue.pop_front();
    }
    return count;
}

void NativeLdacEngine::_btThreadMain() {
    struct AudioThreadPriorityAndTimerGuard {
        bool timerActive{false};
        HANDLE mmcssHandle{nullptr};
        int prevPriority{THREAD_PRIORITY_NORMAL};
        bool restoredPriority{false};

        AudioThreadPriorityAndTimerGuard() noexcept {
            timerActive = (timeBeginPeriod(1u) == TIMERR_NOERROR);
            DWORD taskIdx = 0;
            mmcssHandle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
            if (!mmcssHandle) {
                prevPriority = GetThreadPriority(GetCurrentThread());
                if (SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST)) {
                    restoredPriority = true;
                }
            }
        }
        ~AudioThreadPriorityAndTimerGuard() {
            if (mmcssHandle) {
                AvRevertMmThreadCharacteristics(mmcssHandle);
            } else if (restoredPriority) {
                SetThreadPriority(GetCurrentThread(), prevPriority);
            }
            if (timerActive) {
                timeEndPeriod(1u);
            }
        }
    } rtGuard;

    btstack_memory_init();
    btstack_run_loop_init(btstack_run_loop_windows_get_instance());

    char hciDumpEnv[8]{};
    const DWORD envLen = GetEnvironmentVariableA("SONY_BTSTACK_HCI_DUMP", hciDumpEnv, sizeof(hciDumpEnv));
    if (envLen == 1 && hciDumpEnv[0] == '1') {
        hci_dump_init(hci_dump_windows_stdout_get_instance());
    }

    const auto adapters = enumerateWinUsbBluetoothAdapters();
    for (const auto& info : adapters) {
        if (info.vendorId != 0 && info.productId != 0) {
            if (info.knownBluetoothVendor && !info.devicePath.empty()) {
                std::string resetDiag;
                const bool ok = resetWinUsbBluetoothPipes(info.devicePath, &resetDiag);
                logBtDiag(
                    "reset_pipes vid=" + std::to_string(info.vendorId) +
                    " pid=" + std::to_string(info.productId) +
                    " ok=" + std::to_string(ok ? 1 : 0) +
                    " " + resetDiag);
            }
            hci_transport_usb_add_device(info.vendorId, info.productId);
        }
    }

    const hci_transport_t* transport = hci_transport_usb_instance();
    hci_init(transport, nullptr);
    hci_set_master_slave_policy(0);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);

    gHciEventCbReg.callback = &hciPacketTrampoline;
    hci_add_event_handler(&gHciEventCbReg);

    l2cap_init();
    sdp_init();
    rfcomm_init();

    // Register Class/GAP behavior suitable for dual-profile Audio Source + Sony RFCOMM client.
    gap_set_class_of_device(0x00100104u); // Desktop + Audio
    gap_set_local_name("Sony Device Center");
    gap_discoverable_control(0);
    gap_connectable_control(1);
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);
    gap_ssp_set_auto_accept(0);
    gap_set_security_level(LEVEL_2);
    gap_set_bondable_mode(1);
    gap_ssp_set_enable(1);

    a2dp_source_init();
    a2dp_source_register_packet_handler(&a2dpPacketTrampoline);
    a2dp_source_register_media_config_validator(&a2dpMediaConfigValidatorTrampoline);

    const auto localCaps = buildLocalLdacCapabilities();
    gActiveCodecScratch.fill(0);
    std::copy(localCaps.begin(), localCaps.end(), gActiveCodecScratch.begin());
    avdtp_stream_endpoint_t* sep = a2dp_source_create_stream_endpoint(
        AVDTP_AUDIO,
        AVDTP_CODEC_NON_A2DP,
        localCaps.data(),
        static_cast<uint16_t>(localCaps.size()),
        gActiveCodecScratch.data(),
        static_cast<uint16_t>(localCaps.size()));
    if (sep) {
        _localSeid = avdtp_local_seid(sep);
    }

    const auto localAacCaps = buildLocalAacCapabilities();
    gActiveAacCodecScratch = localAacCaps;
    avdtp_stream_endpoint_t* aacSep = a2dp_source_create_stream_endpoint(
        AVDTP_AUDIO,
        AVDTP_CODEC_MPEG_2_4_AAC,
        localAacCaps.data(),
        static_cast<uint16_t>(localAacCaps.size()),
        gActiveAacCodecScratch.data(),
        static_cast<uint16_t>(gActiveAacCodecScratch.size()));
    if (aacSep) {
        _localAacSeid = avdtp_local_seid(aacSep);
    }

    gActiveSbcCodecScratch.fill(0);
    std::copy(kLocalSbcCapabilities.begin(), kLocalSbcCapabilities.end(), gActiveSbcCodecScratch.begin());
    avdtp_stream_endpoint_t* sbcSep = a2dp_source_create_stream_endpoint(
        AVDTP_AUDIO,
        AVDTP_CODEC_SBC,
        kLocalSbcCapabilities.data(),
        static_cast<uint16_t>(kLocalSbcCapabilities.size()),
        gActiveSbcCodecScratch.data(),
        static_cast<uint16_t>(gActiveSbcCodecScratch.size()));
    if (sbcSep) {
        _localSbcSeid = avdtp_local_seid(sbcSep);
    }
    _activeLocalSeid = _localSeid;

    std::memset(gSdpA2dpSourceRecord.data(), 0, gSdpA2dpSourceRecord.size());
    a2dp_source_create_sdp_record(
        gSdpA2dpSourceRecord.data(),
        sdp_create_service_record_handle(),
        AVDTP_SOURCE_FEATURE_MASK_PLAYER,
        "Sony Device Center LDAC",
        "Sony Device Center");
    sdp_register_service(gSdpA2dpSourceRecord.data());

    // Register AVRCP Target + Controller so Sony headphone touch controls (play/pause, skip, volume) work on Windows.
    avrcp_init();
    avrcp_register_packet_handler(&avrcpPacketTrampoline);
    avrcp_target_init();
    avrcp_target_register_packet_handler(&avrcpTargetPacketTrampoline);
    avrcp_controller_init();
    avrcp_controller_register_packet_handler(&avrcpControllerPacketTrampoline);

    std::memset(gSdpAvrcpTargetRecord.data(), 0, gSdpAvrcpTargetRecord.size());
    avrcp_target_create_sdp_record(
        gSdpAvrcpTargetRecord.data(),
        sdp_create_service_record_handle(),
        AVRCP_FEATURE_MASK_CATEGORY_PLAYER_OR_RECORDER,
        "Sony Device Center AVRCP Target",
        "Sony Device Center");
    sdp_register_service(gSdpAvrcpTargetRecord.data());

    std::memset(gSdpAvrcpControllerRecord.data(), 0, gSdpAvrcpControllerRecord.size());
    avrcp_controller_create_sdp_record(
        gSdpAvrcpControllerRecord.data(),
        sdp_create_service_record_handle(),
        AVRCP_FEATURE_MASK_CATEGORY_MONITOR_OR_AMPLIFIER,
        "Sony Device Center AVRCP Controller",
        "Sony Device Center");
    sdp_register_service(gSdpAvrcpControllerRecord.data());

    gDrainTasksCbReg.callback = &drainTasksTrampoline;
    gDrainTasksCbReg.context = this;

    btstack_run_loop_set_timer_handler(&gMediaTimer, &mediaTimerTrampoline);

    btstack_run_loop_set_timer_handler(&gHciInitWatchdogTimer, &hciInitWatchdogTimerTrampoline);
    btstack_run_loop_set_timer(&gHciInitWatchdogTimer, 4500);
    btstack_run_loop_add_timer(&gHciInitWatchdogTimer);
    gHciInitWatchdogTimerArmed = true;

    _runLoopReady.store(true, std::memory_order_release);
    hci_power_control(HCI_POWER_ON);
    btstack_run_loop_execute();

    if (gHciInitWatchdogTimerArmed) {
        gHciInitWatchdogTimerArmed = false;
        btstack_run_loop_remove_timer(&gHciInitWatchdogTimer);
    }
    if (gHciRetryPowerOnTimerArmed) {
        gHciRetryPowerOnTimerArmed = false;
        btstack_run_loop_remove_timer(&gHciRetryPowerOnTimer);
    }

    if (gShutdownTimerArmed) {
        gShutdownTimerArmed = false;
        btstack_run_loop_remove_timer(&gShutdownTimer);
    }
    if (gSdpRetryTimerArmed) {
        gSdpRetryTimerArmed = false;
        btstack_run_loop_remove_timer(&gSdpRetryTimer);
    }
    if (gConnectDelayTimerArmed) {
        gConnectDelayTimerArmed = false;
        btstack_run_loop_remove_timer(&gConnectDelayTimer);
    }
    if (gAvrcpConnectTimerArmed) {
        gAvrcpConnectTimerArmed = false;
        btstack_run_loop_remove_timer(&gAvrcpConnectTimer);
    }
    _pendingConnectMac.clear();

    _audioCapture.stop();
    _ldacEncoder.close();
    _aacEncoder.close();
    gSbcEncoderReady = false;
    if (gTlvImpl) {
        gPersistentTlv.close();
        gTlvImpl = nullptr;
    }
    btstack_run_loop_deinit();
    _runLoopReady.store(false, std::memory_order_release);
    _drainScheduled.store(false, std::memory_order_release);
    _btThreadRunning.store(false, std::memory_order_release);
}

void NativeLdacEngine::_postTask(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(_taskMutex);
        _tasks.push_back(std::move(task));
    }
    if (_runLoopReady.load(std::memory_order_acquire) &&
        !_drainScheduled.exchange(true, std::memory_order_acq_rel)) {
        btstack_run_loop_execute_on_main_thread(&gDrainTasksCbReg);
    }
}

void NativeLdacEngine::_onRunLoopDrainTasks() {
    while (true) {
        _drainScheduled.store(false, std::memory_order_release);
        std::deque<std::function<void()>> batch;
        {
            std::lock_guard<std::mutex> lock(_taskMutex);
            batch.swap(_tasks);
        }
        if (batch.empty()) {
            break;
        }
        while (!batch.empty()) {
            auto fn = std::move(batch.front());
            batch.pop_front();
            if (fn) {
                try {
                    fn();
                } catch (...) {
                    // Never allow task exceptions to terminate the BTstack worker thread.
                }
            }
        }
    }
}

void NativeLdacEngine::_notifyStatus() {
    StatusCallback cb;
    NativeLdacStatus snapshot;
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        cb = _statusCallback;
        snapshot = _status;
    }
    if (cb) {
        cb(snapshot);
    }
}

void NativeLdacEngine::_onHciPacket(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet) {
        return;
    }

    const uint8_t eventType = hci_event_packet_get_type(packet);
    switch (eventType) {
        case BTSTACK_EVENT_STATE: {
            const uint8_t state = btstack_event_state_get_state(packet);
            logBtDiag("hci_state=" + std::to_string(state));
            if (state == HCI_STATE_WORKING) {
                if (gHciInitWatchdogTimerArmed) {
                    gHciInitWatchdogTimerArmed = false;
                    btstack_run_loop_remove_timer(&gHciInitWatchdogTimer);
                }
                if (gHciRetryPowerOnTimerArmed) {
                    gHciRetryPowerOnTimerArmed = false;
                    btstack_run_loop_remove_timer(&gHciRetryPowerOnTimer);
                }
                _hciInitRetryCount = 0;
                bd_addr_t localAddr{};
                gap_local_bd_addr(localAddr);
                const std::string addrStr = bd_addr_to_str(localAddr);
                gTlvFilePath = resolveTlvPath(addrStr);
                gPersistentTlv.open(gTlvFilePath);
                gTlvImpl = gPersistentTlv.btstackTlv();
                std::vector<DiscoveredBtDevice> hydratedPaired;
                if (gTlvImpl) {
                    btstack_tlv_set_instance(gTlvImpl, &gPersistentTlv);
                    hci_set_link_key_db(btstack_link_key_db_tlv_get_instance(gTlvImpl, &gPersistentTlv));

                    btstack_link_key_iterator_t it{};
                    if (gap_link_key_iterator_init(&it) != 0) {
                        bd_addr_t keyAddr{};
                        link_key_t key{};
                        link_key_type_t keyType{};
                        while (gap_link_key_iterator_get_next(&it, keyAddr, key, &keyType) != 0) {
                            const std::string normMac = normalizeMacUpper(bd_addr_to_str(keyAddr));
                            const std::string savedName = gPersistentTlv.getDeviceName(normMac);
                            if (!evaluateSonyCandidate(savedName, normMac)) {
                                continue;
                            }
                            hydratedPaired.push_back(DiscoveredBtDevice{
                                .address = normMac,
                                .name = savedName,
                                .rssi = 0,
                                .supportsAudioSink = true,
                                .isSonyCandidate = true,
                                .paired = true,
                                .seenInInquiry = false
                            });
                        }
                        gap_link_key_iterator_done(&it);
                    }
                }

                _hciReady.store(true, std::memory_order_release);
                logBtDiag(
                    "hci_working localAddr=" + addrStr +
                    " hydratedPaired=" + std::to_string(hydratedPaired.size()) +
                    " tlv=" + gTlvFilePath);
                for (const auto& hydrated : hydratedPaired) {
                    logBtDiag("  hydrated paired mac=" + hydrated.address + " name=\"" + hydrated.name + "\"");
                }
                {
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    for (const auto& hydrated : hydratedPaired) {
                        auto it = std::find_if(
                            _status.discoveredDevices.begin(),
                            _status.discoveredDevices.end(),
                            [&hydrated](const DiscoveredBtDevice& d) {
                                return normalizeMacUpper(d.address) == hydrated.address;
                            });
                        if (it == _status.discoveredDevices.end()) {
                            _status.discoveredDevices.push_back(hydrated);
                        } else {
                            it->paired = true;
                            it->supportsAudioSink = true;
                            it->isSonyCandidate = true;
                            if (it->name.empty() && !hydrated.name.empty()) {
                                it->name = hydrated.name;
                            }
                        }
                    }
                    _status.hciReady = true;
                    _status.localAdapterAddress = addrStr;
                    _status.stateText = "HCI Ready (" + addrStr + ")";
                }
                _hciCv.notify_all();
                _notifyStatus();
            } else if (state == HCI_STATE_OFF) {
                _hciReady.store(false, std::memory_order_release);
                _hciCv.notify_all();
                if (_stopRequested.load(std::memory_order_acquire)) {
                    if (gShutdownTimerArmed) {
                        gShutdownTimerArmed = false;
                        btstack_run_loop_remove_timer(&gShutdownTimer);
                    }
                    btstack_run_loop_trigger_exit();
                    btstack_run_loop_poll_data_sources_from_irq();
                } else if (_hciInitRetryCount > 0 && gHciRetryPowerOnTimerArmed) {
                    btstack_run_loop_remove_timer(&gHciRetryPowerOnTimer);
                    btstack_run_loop_set_timer(&gHciRetryPowerOnTimer, 100);
                    btstack_run_loop_add_timer(&gHciRetryPowerOnTimer);
                }
            }
            break;
        }

        case GAP_EVENT_INQUIRY_RESULT: {
            bd_addr_t addr{};
            gap_event_inquiry_result_get_bd_addr(packet, addr);
            const std::string addrStr = bd_addr_to_str(addr);
            const uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
            const bool hasAudioSink = (cod & 0x200400u) != 0u || ((cod >> 8) & 0x1Fu) == 0x04u;
            const int rssi = gap_event_inquiry_result_get_rssi_available(packet)
                ? static_cast<int>(static_cast<int8_t>(gap_event_inquiry_result_get_rssi(packet)))
                : 0;
            std::string name;
            if (gap_event_inquiry_result_get_name_available(packet)) {
                const uint8_t nlen = gap_event_inquiry_result_get_name_len(packet);
                const uint8_t* raw = gap_event_inquiry_result_get_name(packet);
                if (raw && nlen > 0) {
                    name.assign(reinterpret_cast<const char*>(raw), nlen);
                }
            }

            const std::string normMac = normalizeMacUpper(addrStr);
            CachedPageParams pageParams;
            pageParams.pageScanRepetitionMode =
                std::min<uint8_t>(gap_event_inquiry_result_get_page_scan_repetition_mode(packet), 2u);
            pageParams.clockOffset = static_cast<uint16_t>(gap_event_inquiry_result_get_clock_offset(packet) | 0x8000u);
            pageParams.seenAt = std::chrono::steady_clock::now();
            _cachedPageParams[normMac] = pageParams;

            bool needsName = false;
            std::string persistedName;
            const bool isPaired = hasStoredLinkKeyOnBtThread(normMac);
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                auto it = std::find_if(_status.discoveredDevices.begin(), _status.discoveredDevices.end(),
                                       [&addrStr](const DiscoveredBtDevice& d) { return d.address == addrStr; });
                if (it == _status.discoveredDevices.end()) {
                    const bool isSony = evaluateSonyCandidate(name, addrStr);
                    _status.discoveredDevices.push_back(DiscoveredBtDevice{
                        .address = addrStr,
                        .name = name,
                        .rssi = rssi,
                        .supportsAudioSink = hasAudioSink,
                        .isSonyCandidate = isSony,
                        .paired = isPaired,
                        .seenInInquiry = true
                    });
                    if (isSony) {
                        logBtDiag(
                            "inquiry_found mac=" + addrStr +
                            " name=\"" + name + "\" paired=" + std::to_string(isPaired ? 1 : 0));
                    }
                    needsName = name.empty();
                    if (isPaired && !name.empty()) {
                        persistedName = name;
                    }
                } else {
                    if (!name.empty()) {
                        it->name = name;
                    }
                    if (rssi != 0) {
                        it->rssi = rssi;
                    }
                    it->supportsAudioSink = it->supportsAudioSink || hasAudioSink;
                    it->isSonyCandidate = evaluateSonyCandidate(it->name, it->address);
                    it->paired = it->paired || isPaired;
                    it->seenInInquiry = true;
                    needsName = it->name.empty();
                    if (it->paired && !it->name.empty()) {
                        persistedName = it->name;
                    }
                }
            }
            if (!persistedName.empty()) {
                gPersistentTlv.setDeviceName(normMac, persistedName);
            }

            // Do not invoke gap_remote_name_request() while inquiry or a connection attempt is active:
            // controllers like Intel 7260 reject concurrent Remote_Name_Request or delay ACL paging.
            const bool connectInProgress =
                !_pendingConnectMac.empty() ||
                _aclPreConnectPending ||
                gConnectDelayTimerArmed ||
                _waitingAclDisconnectForRetry;
            if (!needsName || connectInProgress) {
                std::erase_if(_pendingNameRequests, [&addrStr](const PendingNameRequest& req) {
                    return req.addressStr == addrStr;
                });
            } else {
                const bool alreadyQueued = std::any_of(
                    _pendingNameRequests.begin(),
                    _pendingNameRequests.end(),
                    [&addrStr](const PendingNameRequest& req) { return req.addressStr == addrStr; });
                if (!alreadyQueued) {
                    PendingNameRequest req;
                    std::memcpy(req.addr.data(), addr, req.addr.size());
                    req.addressStr = addrStr;
                    req.pageScanRepetitionMode = gap_event_inquiry_result_get_page_scan_repetition_mode(packet);
                    req.clockOffset = static_cast<uint16_t>(gap_event_inquiry_result_get_clock_offset(packet) | 0x8000u);
                    _pendingNameRequests.push_back(std::move(req));
                }
            }

            _notifyStatus();
            break;
        }

        case GAP_EVENT_INQUIRY_COMPLETE: {
            _inquiryActive = false;
            logBtDiag(
                "inquiry_complete pendingMac=" + _pendingConnectMac +
                " waitCancel=" + std::to_string(_waitingInquiryCancelForConnect ? 1 : 0) +
                " pendingNames=" + std::to_string(_pendingNameRequests.size()));
            if (!_pendingConnectMac.empty() ||
                _aclPreConnectPending ||
                _waitingAclDisconnectForRetry ||
                _a2dpCid != 0 ||
                _a2dpStreaming) {
                _pendingNameRequests.clear();
                {
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    _status.scanning = false;
                }
                _notifyStatus();
                if (_waitingInquiryCancelForConnect) {
                    _waitingInquiryCancelForConnect = false;
                    if (!_waitingNameCancelForConnect) {
                        _scheduleConnectTimer(150u);
                    }
                }
                break;
            }
            const bool hasPendingNames = !_pendingNameRequests.empty();
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                if (hasPendingNames) {
                    _status.scanning = true;
                    if (!_status.streaming) {
                        _status.stateText = "Resolving device names...";
                    }
                } else {
                    _status.scanning = false;
                    if (!_status.streaming) {
                        _status.stateText = "Scan complete (" + std::to_string(_status.discoveredDevices.size()) + " devices)";
                    }
                }
            }
            _notifyStatus();
            if (hasPendingNames) {
                _startNextPendingNameRequest();
            }
            break;
        }

        case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: {
            _nameRequestActive = false;
            if (packet[2] == 0) {
                bd_addr_t addr{};
                reverse_bd_addr(&packet[3], addr);
                const std::string addrStr = bd_addr_to_str(addr);
                const char* rawName = reinterpret_cast<const char*>(&packet[9]);
                const size_t maxLen = 248u;
                const size_t actualLen = strnlen(rawName, maxLen);
                if (actualLen > 0) {
                    const std::string resolvedNormMac = normalizeMacUpper(addrStr);
                    std::string resolvedPairedName;
                    {
                        std::lock_guard<std::mutex> lock(_stateMutex);
                        for (auto& d : _status.discoveredDevices) {
                            if (d.address == addrStr) {
                                d.name.assign(rawName, actualLen);
                                d.isSonyCandidate = evaluateSonyCandidate(d.name, d.address);
                                if (d.paired) {
                                    resolvedPairedName = d.name;
                                }
                                break;
                            }
                        }
                    }
                    if (!resolvedPairedName.empty()) {
                        gPersistentTlv.setDeviceName(resolvedNormMac, resolvedPairedName);
                    }
                    _notifyStatus();
                }
            }
            if (!_pendingConnectMac.empty() ||
                _aclPreConnectPending ||
                _waitingAclDisconnectForRetry ||
                _a2dpCid != 0 ||
                _a2dpStreaming) {
                _pendingNameRequests.clear();
                if (_waitingNameCancelForConnect) {
                    _waitingNameCancelForConnect = false;
                    if (!_waitingInquiryCancelForConnect) {
                        _scheduleConnectTimer(150u);
                    }
                }
                break;
            }
            _startNextPendingNameRequest();
            break;
        }

        case HCI_EVENT_LINK_KEY_NOTIFICATION: {
            bd_addr_t addr{};
            hci_event_link_key_request_get_bd_addr(packet, addr);
            const std::string normMac = normalizeMacUpper(bd_addr_to_str(addr));
            std::string knownName = gPersistentTlv.getDeviceName(normMac);
            logBtDiag("link_key_notification mac=" + normMac + " knownName=\"" + knownName + "\"");
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                bool found = false;
                for (auto& d : _status.discoveredDevices) {
                    if (normalizeMacUpper(d.address) == normMac) {
                        d.paired = true;
                        if (!d.name.empty()) {
                            knownName = d.name;
                        } else if (!knownName.empty()) {
                            d.name = knownName;
                        }
                        found = true;
                        break;
                    }
                }
                if (!found && evaluateSonyCandidate(knownName, normMac)) {
                    _status.discoveredDevices.push_back(DiscoveredBtDevice{
                        .address = normMac,
                        .name = knownName,
                        .rssi = 0,
                        .supportsAudioSink = true,
                        .isSonyCandidate = true,
                        .paired = true,
                        .seenInInquiry = false
                    });
                }
            }
            if (!knownName.empty()) {
                gPersistentTlv.setDeviceName(normMac, knownName);
            }
            _notifyStatus();
            break;
        }

        case HCI_EVENT_PIN_CODE_REQUEST: {
            bd_addr_t addr{};
            hci_event_pin_code_request_get_bd_addr(packet, addr);
            const std::string normMac = normalizeMacUpper(bd_addr_to_str(addr));
            const bool allow = _isAllowedSonyAddress(normMac) && _isUserAuthorizedPairTarget(normMac);
            logBtDiag("pin_code_request mac=" + normMac + " allow=" + std::to_string(allow ? 1 : 0));
            if (allow) {
                gap_pin_code_response(addr, "0000");
            } else {
                gap_pin_code_negative(addr);
            }
            break;
        }

        case HCI_EVENT_USER_CONFIRMATION_REQUEST: {
            bd_addr_t addr{};
            hci_event_user_confirmation_request_get_bd_addr(packet, addr);
            const std::string normMac = normalizeMacUpper(bd_addr_to_str(addr));
            const bool allow = _isAllowedSonyAddress(normMac) && _isUserAuthorizedPairTarget(normMac);
            logBtDiag("user_confirmation_request mac=" + normMac + " allow=" + std::to_string(allow ? 1 : 0));
            if (allow) {
                gap_ssp_confirmation_response(addr);
            } else {
                gap_ssp_confirmation_negative(addr);
            }
            break;
        }

        case HCI_EVENT_AUTHENTICATION_COMPLETE: {
            const uint8_t authStatus = hci_event_authentication_complete_get_status(packet);
            const uint16_t handle = hci_event_authentication_complete_get_connection_handle(packet);
            logBtDiag(
                "auth_complete handle=" + std::to_string(handle) +
                " status=" + std::to_string(authStatus) +
                " secRetry=" + std::to_string(_securityRetryCount));
            if (isRecoverableHciAuthFailure(authStatus) &&
                _securityRetryCount < 2 &&
                !_pendingConnectMac.empty() &&
                !gConnectDelayTimerArmed &&
                !_waitingAclDisconnectForRetry) {
                hci_connection_t* conn = hci_connection_for_handle(handle);
                const std::string connMac = conn
                    ? normalizeMacUpper(bd_addr_to_str(conn->address))
                    : _pendingConnectMac;
                if (connMac == _pendingConnectMac && _isUserAuthorizedPairTarget(_pendingConnectMac)) {
                    ++_securityRetryCount;
                    _signalingFailedThisAttempt = false;
                    _scheduleLinkKeyRefreshRetry(
                        "Refreshing stale Bluetooth link key and retrying (" + std::to_string(_securityRetryCount) + "/2)...",
                        700u);
                }
            }
            break;
        }

        case HCI_EVENT_DISCONNECTION_COMPLETE: {
            const uint8_t discStatus = hci_event_disconnection_complete_get_status(packet);
            const uint16_t handle = hci_event_disconnection_complete_get_connection_handle(packet);
            const uint8_t reason = hci_event_disconnection_complete_get_reason(packet);
            logBtDiag(
                "disconnect_complete handle=" + std::to_string(handle) +
                " status=" + std::to_string(discStatus) +
                " reason=" + std::to_string(reason) +
                " waitRetry=" + std::to_string(_waitingAclDisconnectForRetry ? 1 : 0));
            if (_waitingAclDisconnectForRetry &&
                (_pendingDisconnectHandle == 0xFFFFu || handle == _pendingDisconnectHandle)) {
                _waitingAclDisconnectForRetry = false;
                _pendingDisconnectHandle = 0xFFFFu;
                _scheduleConnectTimer(700u);
            }
            break;
        }

        case HCI_EVENT_COMMAND_STATUS: {
            if (_aclPreConnectPending &&
                hci_event_command_status_get_command_opcode(packet) == HCI_OPCODE_HCI_CREATE_CONNECTION) {
                const uint8_t cmdStatus = hci_event_command_status_get_status(packet);
                if (cmdStatus != ERROR_CODE_SUCCESS) {
                    _aclPreConnectPending = false;
                    logBtDiag("create_conn_cmd_status err=" + std::to_string(cmdStatus));
                    if (cmdStatus == ERROR_CODE_COMMAND_DISALLOWED) {
                        _scheduleConnectTimer(400u);
                    } else {
                        _failPendingConnect(
                            "A2DP signaling connection failed: " + describeBtstackStatus(cmdStatus),
                            "A2DP connect failed");
                    }
                }
            }
            break;
        }

        case HCI_EVENT_CONNECTION_COMPLETE: {
            if (hci_event_connection_complete_get_link_type(packet) == 1u) {
                bd_addr_t addr{};
                hci_event_connection_complete_get_bd_addr(packet, addr);
                const std::string connMac = normalizeMacUpper(bd_addr_to_str(addr));
                const uint8_t connStatus = hci_event_connection_complete_get_status(packet);
                const uint16_t connHandle = hci_event_connection_complete_get_connection_handle(packet);
                logBtDiag(
                    "acl_conn_complete mac=" + connMac +
                    " status=" + std::to_string(connStatus) +
                    " handle=" + std::to_string(connHandle) +
                    " preConnect=" + std::to_string(_aclPreConnectPending ? 1 : 0));
                if (_aclPreConnectPending &&
                    !_pendingConnectMac.empty() &&
                    connMac == _pendingConnectMac) {
                    _aclPreConnectPending = false;
                    if (connStatus == ERROR_CODE_SUCCESS) {
                        _startA2dpSignaling(addr);
                    } else if (connStatus == ERROR_CODE_PAGE_TIMEOUT && !_pageRetryWithoutClockOffset) {
                        _pageRetryWithoutClockOffset = true;
                        {
                            std::lock_guard<std::mutex> lock(_stateMutex);
                            _status.connecting = true;
                            _status.lastError.clear();
                            _status.stateText = "Headset paging timed out, retrying with R2 scan...";
                        }
                        _notifyStatus();
                        _scheduleConnectTimer(400u);
                    } else {
                        _failPendingConnect(
                            "A2DP signaling connection failed: " + describeBtstackStatus(connStatus),
                            "A2DP connect failed");
                    }
                }
            }
            break;
        }

        default:
            break;
    }
}

void NativeLdacEngine::_onA2dpPacket(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet || hci_event_packet_get_type(packet) != HCI_EVENT_A2DP_META) {
        return;
    }

    const uint8_t subevent = hci_event_a2dp_meta_get_subevent_code(packet);
    switch (subevent) {
        case A2DP_SUBEVENT_SIGNALING_CONNECTION_ESTABLISHED: {
            const uint8_t status = a2dp_subevent_signaling_connection_established_get_status(packet);
            const uint16_t cid = a2dp_subevent_signaling_connection_established_get_a2dp_cid(packet);
            logBtDiag(
                "a2dp_signaling_established cid=" + std::to_string(cid) +
                " status=" + std::to_string(status) +
                " pendingMac=" + _pendingConnectMac);
            if (status != ERROR_CODE_SUCCESS) {
                if (gConnectDelayTimerArmed || _waitingAclDisconnectForRetry) {
                    return;
                }

                const A2dpConnectFailureAction action = _pendingConnectMac.empty()
                    ? A2dpConnectFailureAction::Fail
                    : classifyA2dpSignalingFailure(
                          status,
                          _securityRetryCount,
                          _refusedResourcesRetryCount,
                          _connectRetryAttempted);

                if (action == A2dpConnectFailureAction::RetryKeepKey) {
                    _signalingFailedThisAttempt = false;
                    if (status == L2CAP_CONNECTION_RESPONSE_RESULT_REFUSED_RESOURCES) {
                        ++_refusedResourcesRetryCount;
                        // Keep the fresh pairing link key intact; backoff lets the headset release L2CAP resources or finish role glare.
                        if (_refusedResourcesRetryCount == 3) {
                            bd_addr_t targetBdAddr{};
                            if (sscanf_bd_addr(_pendingConnectMac.c_str(), targetBdAddr)) {
                                if (hci_connection_t* conn = hci_connection_for_bd_addr_and_type(targetBdAddr, BD_ADDR_TYPE_ACL)) {
                                    gap_disconnect(conn->con_handle);
                                }
                            }
                        }
                        {
                            std::lock_guard<std::mutex> lock(_stateMutex);
                            _status.connecting = true;
                            _status.lastError.clear();
                            _status.stateText = "Headset A2DP busy (status=103), retrying (" +
                                std::to_string(_refusedResourcesRetryCount) + "/3)...";
                        }
                        _notifyStatus();
                        const uint32_t delayMs = (_refusedResourcesRetryCount == 1)
                            ? 1000u
                            : (_refusedResourcesRetryCount == 2 ? 1800u : 2600u);
                        _scheduleConnectTimer(delayMs);
                    } else {
                        _connectRetryAttempted = true;
                        {
                            std::lock_guard<std::mutex> lock(_stateMutex);
                            _status.connecting = true;
                            _status.lastError.clear();
                            _status.stateText = (status == L2CAP_CONNECTION_RESPONSE_RESULT_RTX_TIMEOUT)
                                ? "Bluetooth handshake timed out (status=105), retrying..."
                                : "Bluetooth link dropped, retrying...";
                        }
                        _notifyStatus();
                        _scheduleConnectTimer(900u);
                    }
                    return;
                }

                if (action == A2dpConnectFailureAction::DropKeyAndRetry) {
                    _signalingFailedThisAttempt = false;
                    if (status == L2CAP_CONNECTION_RESPONSE_RESULT_RTX_TIMEOUT) {
                        _connectRetryAttempted = true;
                        _scheduleLinkKeyRefreshRetry("Bluetooth handshake timed out, refreshing pairing and retrying...", 700u);
                    } else {
                        ++_securityRetryCount;
                        _scheduleLinkKeyRefreshRetry(
                            "Refreshing Bluetooth pairing and retrying (" + std::to_string(_securityRetryCount) + "/2)...",
                            700u);
                    }
                    return;
                }

                _signalingFailedThisAttempt = true;
                _failPendingConnect(
                    "A2DP signaling connection failed: " + describeBtstackStatus(status),
                    "A2DP connect failed");
                return;
            }
            _cancelConnectTimer();
            _waitingAclDisconnectForRetry = false;
            _pendingDisconnectHandle = 0xFFFFu;
            _aclPreConnectPending = false;
            _securityRetryCount = 0;
            _refusedResourcesRetryCount = 0;
            _connectRetryAttempted = false;
            _signalingFailedThisAttempt = false;
            _closingA2dpCid = 0;
            _a2dpCid = cid;
            _remoteLdacSeid = 0;
            _remoteLdacCaps.clear();
            _remoteAacSeid = 0;
            _remoteAacCaps = {};
            _aacNegotiatedConfig = {};
            _remoteSbcSeid = 0;
            _remoteSbcFreqMask = 0;
            _remoteSbcMinBitpool = 2;
            _remoteSbcMaxBitpool = 53;
            _activeCodec = ActiveA2dpCodec::None;
            const bool hasStoredKey = !_pendingConnectMac.empty() && hasStoredLinkKeyOnBtThread(_pendingConnectMac);
            std::string knownName;
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                for (auto& d : _status.discoveredDevices) {
                    if (normalizeMacUpper(d.address) == _pendingConnectMac) {
                        if (hasStoredKey) {
                            d.paired = true;
                        }
                        if (!d.name.empty()) {
                            knownName = d.name;
                        }
                        break;
                    }
                }
                _status.stateText = "Discovering headset audio codecs (LDAC / AAC / SBC)...";
            }
            if (hasStoredKey && !knownName.empty()) {
                gPersistentTlv.setDeviceName(_pendingConnectMac, knownName);
            }
            _notifyStatus();
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CAPABILITY: {
            if (_remoteSbcSeid == 0) {
                _remoteSbcSeid = a2dp_subevent_signaling_media_codec_sbc_capability_get_remote_seid(packet);
                _remoteSbcFreqMask = a2dp_subevent_signaling_media_codec_sbc_capability_get_sampling_frequency_bitmap(packet);
                _remoteSbcMinBitpool = a2dp_subevent_signaling_media_codec_sbc_capability_get_min_bitpool_value(packet);
                _remoteSbcMaxBitpool = a2dp_subevent_signaling_media_codec_sbc_capability_get_max_bitpool_value(packet);
            }
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CAPABILITY: {
            if (_remoteAacSeid == 0) {
                _remoteAacSeid = a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_remote_seid(packet);
                _remoteAacCaps.objectTypeBitmap =
                    a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_object_type_bitmap(packet);
                _remoteAacCaps.samplingFrequencyBitmap =
                    a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_sampling_frequency_bitmap(packet);
                _remoteAacCaps.channelsBitmap =
                    a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_channels_bitmap(packet);
                _remoteAacCaps.maxBitrateBps =
                    a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_bit_rate(packet);
                _remoteAacCaps.vbrSupported =
                    a2dp_subevent_signaling_media_codec_mpeg_aac_capability_get_vbr(packet) != 0;
            }
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_OTHER_CAPABILITY: {
            const uint16_t len = a2dp_subevent_signaling_media_codec_other_capability_get_media_codec_information_len(packet);
            const uint8_t* info = a2dp_subevent_signaling_media_codec_other_capability_get_media_codec_information(packet);
            if (info && len >= kLdacCodecInfoSize &&
                isLdacCodecInfo(std::span<const uint8_t>(info, len))) {
                _remoteLdacSeid = a2dp_subevent_signaling_media_codec_other_capability_get_remote_seid(packet);
                _remoteLdacCaps.assign(info, info + len);
            }
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_SBC_CONFIGURATION: {
            const uint8_t localSeid = a2dp_subevent_signaling_media_codec_sbc_configuration_get_local_seid(packet);
            const uint16_t srate = a2dp_subevent_signaling_media_codec_sbc_configuration_get_sampling_frequency(packet);
            const uint8_t maxBp = a2dp_subevent_signaling_media_codec_sbc_configuration_get_max_bitpool_value(packet);
            if (_activeCodec == ActiveA2dpCodec::None || a2dp_subevent_signaling_media_codec_sbc_configuration_get_reconfigure(packet)) {
                _activeCodec = ActiveA2dpCodec::Sbc;
                _activeLocalSeid = (localSeid != 0) ? localSeid : _localSbcSeid;
                _sbcSampleRateHz = (srate == 44100u || srate == 48000u) ? static_cast<uint32_t>(srate) : 48000u;
                _sbcBitpool = std::clamp<uint8_t>(maxBp, 2u, 53u);
            }
            logBtDiag(
                "a2dp_config_sbc localSeid=" + std::to_string(localSeid) +
                " rate=" + std::to_string(_sbcSampleRateHz) +
                " maxBp=" + std::to_string(_sbcBitpool));
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_MPEG_AAC_CONFIGURATION: {
            const uint8_t localSeid = a2dp_subevent_signaling_media_codec_mpeg_aac_configuration_get_local_seid(packet);
            const uint32_t srate = a2dp_subevent_signaling_media_codec_mpeg_aac_configuration_get_sampling_frequency(packet);
            const uint32_t bitrate = a2dp_subevent_signaling_media_codec_mpeg_aac_configuration_get_bit_rate(packet);
            const uint8_t objType = a2dp_subevent_signaling_media_codec_mpeg_aac_configuration_get_object_type(packet);
            if (_activeCodec == ActiveA2dpCodec::None || a2dp_subevent_signaling_media_codec_mpeg_aac_configuration_get_reconfigure(packet)) {
                _activeCodec = ActiveA2dpCodec::Aac;
                _activeLocalSeid = (localSeid != 0) ? localSeid : _localAacSeid;
                _aacNegotiatedConfig.valid = true;
                _aacNegotiatedConfig.sampleRateHz = (srate == 44100u || srate == 48000u) ? srate : 48000u;
                _aacNegotiatedConfig.channels = 2u;
                _aacNegotiatedConfig.objectType = (objType == AVDTP_AAC_MPEG4_LC)
                    ? AacObjectType::Mpeg4Lc
                    : AacObjectType::Mpeg2Lc;
                _aacNegotiatedConfig.bitrateBps = selectWindowsMfAacBitrateBps(
                    bitrate,
                    static_cast<uint32_t>(_avdtpMaxPayloadBytes),
                    _aacNegotiatedConfig.sampleRateHz);
            }
            logBtDiag(
                "a2dp_config_aac localSeid=" + std::to_string(localSeid) +
                " rate=" + std::to_string(_aacNegotiatedConfig.sampleRateHz) +
                " bps=" + std::to_string(_aacNegotiatedConfig.bitrateBps));
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_MEDIA_CODEC_OTHER_CONFIGURATION: {
            const uint8_t localSeid = a2dp_subevent_signaling_media_codec_other_configuration_get_local_seid(packet);
            const uint16_t len = a2dp_subevent_signaling_media_codec_other_configuration_get_media_codec_information_len(packet);
            const uint8_t* info = a2dp_subevent_signaling_media_codec_other_configuration_get_media_codec_information(packet);
            if (info && len >= kLdacCodecInfoSize &&
                isLdacCodecInfo(std::span<const uint8_t>(info, len)) &&
                (_activeCodec == ActiveA2dpCodec::None ||
                 a2dp_subevent_signaling_media_codec_other_configuration_get_reconfigure(packet))) {
                _activeCodec = ActiveA2dpCodec::Ldac;
                _activeLocalSeid = (localSeid != 0) ? localSeid : _localSeid;
                if (const auto parsed = negotiateLdacConfig(
                        std::span<const uint8_t>(info, len),
                        _preferredSampleRateHz,
                        kLdacChannelStereo)) {
                    _negotiatedConfig = *parsed;
                }
            }
            logBtDiag("a2dp_config_other localSeid=" + std::to_string(localSeid) + " len=" + std::to_string(len));
            break;
        }

        case A2DP_SUBEVENT_COMMAND_REJECTED: {
            const uint8_t sigId = a2dp_subevent_command_rejected_get_signal_identifier(packet);
            logBtDiag(
                "a2dp_command_rejected sig=" + std::to_string(sigId) +
                " established=" + std::to_string(_a2dpStreamEstablished ? 1 : 0));
            if (!_a2dpStreamEstablished && !_pendingConnectMac.empty()) {
                _failPendingConnect(
                    "Headset rejected A2DP codec configuration",
                    "A2DP config rejected");
            }
            break;
        }

        case A2DP_SUBEVENT_SIGNALING_CAPABILITIES_COMPLETE: {
            const std::array<ActiveA2dpCodec, 3> order = codecSelectionOrder(_preferredCodec);
            logBtDiag(
                "a2dp_caps_complete pref=" + std::to_string(static_cast<int>(_preferredCodec)) +
                " remoteLdac=" + std::to_string(_remoteLdacSeid) +
                " remoteAac=" + std::to_string(_remoteAacSeid) +
                " remoteSbc=" + std::to_string(_remoteSbcSeid));

            bool configured = false;
            for (ActiveA2dpCodec candidate : order) {
                if (candidate == ActiveA2dpCodec::Ldac &&
                    _remoteLdacSeid != 0 && _localSeid != 0 && !_remoteLdacCaps.empty()) {
                    const auto negotiated = negotiateLdacConfig(_remoteLdacCaps, _preferredSampleRateHz, kLdacChannelStereo);
                    if (!negotiated.has_value() || !negotiated->valid) {
                        continue;
                    }
                    _activeCodec = ActiveA2dpCodec::Ldac;
                    _activeLocalSeid = _localSeid;
                    _negotiatedConfig = *negotiated;
                    std::copy(_negotiatedConfig.mediaCodecInfo.begin(),
                              _negotiatedConfig.mediaCodecInfo.end(),
                              gActiveCodecScratch.begin());
                    const uint8_t err = a2dp_source_set_config_other(
                        _a2dpCid,
                        _activeLocalSeid,
                        _remoteLdacSeid,
                        _negotiatedConfig.mediaCodecInfo.data(),
                        static_cast<uint8_t>(_negotiatedConfig.mediaCodecInfo.size()));
                    if (err != ERROR_CODE_SUCCESS) {
                        logBtDiag("a2dp_set_config_other_err=" + std::to_string(err));
                        _failPendingConnect(
                            "a2dp_source_set_config_other failed (err=" + std::to_string(err) + ")",
                            "LDAC config failed");
                    }
                    configured = true;
                    break;
                }

                if (candidate == ActiveA2dpCodec::Aac &&
                    _remoteAacSeid != 0 && _localAacSeid != 0) {
                    const auto negotiated = negotiateAacConfig(
                        _remoteAacCaps,
                        _preferredSampleRateHz,
                        static_cast<uint32_t>(_avdtpMaxPayloadBytes));
                    if (!negotiated.has_value() || !negotiated->valid) {
                        continue;
                    }
                    _activeCodec = ActiveA2dpCodec::Aac;
                    _activeLocalSeid = _localAacSeid;
                    _aacNegotiatedConfig = *negotiated;

                    avdtp_configuration_mpeg_aac_t aacCfg{};
                    aacCfg.object_type = (negotiated->objectType == AacObjectType::Mpeg4Lc)
                        ? AVDTP_AAC_MPEG4_LC
                        : AVDTP_AAC_MPEG2_LC;
                    aacCfg.sampling_frequency = negotiated->sampleRateHz;
                    aacCfg.channels = negotiated->channels;
                    aacCfg.bit_rate = negotiated->bitrateBps;
                    aacCfg.vbr = negotiated->vbr ? 1u : 0u;
                    aacCfg.drc = false;

                    const uint8_t err = a2dp_source_set_config_mpeg_aac(
                        _a2dpCid,
                        _activeLocalSeid,
                        _remoteAacSeid,
                        &aacCfg);
                    if (err != ERROR_CODE_SUCCESS) {
                        logBtDiag("a2dp_set_config_aac_err=" + std::to_string(err));
                        _failPendingConnect(
                            "a2dp_source_set_config_mpeg_aac failed (err=" + std::to_string(err) + ")",
                            "AAC config failed");
                    }
                    configured = true;
                    break;
                }

                if (candidate == ActiveA2dpCodec::Sbc &&
                    _remoteSbcSeid != 0 && _localSbcSeid != 0) {
                    _activeCodec = ActiveA2dpCodec::Sbc;
                    _activeLocalSeid = _localSbcSeid;
                    // AVDTP SBC freq bitmap: bit 0 = 48 kHz, bit 1 = 44.1 kHz, bit 2 = 32 kHz, bit 3 = 16 kHz.
                    _sbcSampleRateHz = (_remoteSbcFreqMask & 0x01u) ? 48000u : 44100u;
                    const uint8_t lo = std::clamp<uint8_t>(_remoteSbcMinBitpool, 2u, 53u);
                    const uint8_t hi = std::clamp<uint8_t>(_remoteSbcMaxBitpool, lo, 53u);
                    _sbcBitpool = hi;

                    avdtp_configuration_sbc_t sbcCfg{};
                    sbcCfg.sampling_frequency = static_cast<uint16_t>(_sbcSampleRateHz);
                    sbcCfg.channel_mode = AVDTP_CHANNEL_MODE_JOINT_STEREO;
                    sbcCfg.block_length = AVDTP_SBC_BLOCK_LENGTH_16;
                    sbcCfg.subbands = AVDTP_SBC_SUBBANDS_8;
                    sbcCfg.allocation_method = AVDTP_SBC_ALLOCATION_METHOD_LOUDNESS;
                    sbcCfg.min_bitpool_value = lo;
                    sbcCfg.max_bitpool_value = _sbcBitpool;

                    const uint8_t err = a2dp_source_set_config_sbc(_a2dpCid, _activeLocalSeid, _remoteSbcSeid, &sbcCfg);
                    if (err != ERROR_CODE_SUCCESS) {
                        logBtDiag("a2dp_set_config_sbc_err=" + std::to_string(err));
                        _failPendingConnect(
                            "a2dp_source_set_config_sbc failed (err=" + std::to_string(err) + ")",
                            "SBC config failed");
                    }
                    configured = true;
                    break;
                }
            }

            if (!configured) {
                _failPendingConnect(
                    "Remote headset did not advertise LDAC, AAC, or SBC support",
                    "No compatible A2DP codec");
            }
            break;
        }

        case A2DP_SUBEVENT_STREAM_ESTABLISHED: {
            const uint8_t status = a2dp_subevent_stream_established_get_status(packet);
            logBtDiag(
                "a2dp_stream_established cid=" + std::to_string(_a2dpCid) +
                " codec=" + std::to_string(static_cast<int>(_activeCodec)) +
                " status=" + std::to_string(status));
            if (status != ERROR_CODE_SUCCESS) {
                if (_signalingFailedThisAttempt) {
                    _signalingFailedThisAttempt = false;
                    return;
                }
                if (gConnectDelayTimerArmed || _waitingAclDisconnectForRetry) {
                    return;
                }
                const char* codecTag = (_activeCodec == ActiveA2dpCodec::Aac)
                    ? "A2DP AAC"
                    : (_activeCodec == ActiveA2dpCodec::Sbc ? "A2DP SBC" : "A2DP LDAC");
                _failPendingConnect(
                    std::string(codecTag) + " stream open failed: " + describeBtstackStatus(status),
                    "A2DP stream failed");
                return;
            }

            _a2dpStreamEstablished = true;
            if (_activeLocalSeid == 0) {
                if (_activeCodec == ActiveA2dpCodec::Aac) {
                    _activeLocalSeid = _localAacSeid;
                } else if (_activeCodec == ActiveA2dpCodec::Sbc) {
                    _activeLocalSeid = _localSbcSeid;
                } else {
                    _activeLocalSeid = _localSeid;
                }
            }
            const int maxMediaPayload = avdtp_max_media_payload_size(_a2dpCid, _activeLocalSeid);
            _avdtpMaxPayloadBytes = std::clamp(maxMediaPayload, 340, 1020);
            uint32_t targetOutRate = _negotiatedConfig.sampleRateHz;
            if (_activeCodec == ActiveA2dpCodec::Aac) {
                targetOutRate = _aacNegotiatedConfig.sampleRateHz;
            } else if (_activeCodec == ActiveA2dpCodec::Sbc) {
                targetOutRate = _sbcSampleRateHz;
            }

            if (_activeCodec == ActiveA2dpCodec::Sbc) {
                btstack_sbc_encoder_init(
                    &gSbcEncoderState,
                    SBC_MODE_STANDARD,
                    16,
                    8,
                    SBC_ALLOCATION_METHOD_LOUDNESS,
                    static_cast<int>(_sbcSampleRateHz),
                    static_cast<int>(_sbcBitpool),
                    SBC_CHANNEL_MODE_JOINT_STEREO);
                gSbcEncoderReady = true;
            } else if (_activeCodec == ActiveA2dpCodec::Aac) {
                const uint32_t targetBr = selectWindowsMfAacBitrateBps(
                    _aacNegotiatedConfig.bitrateBps,
                    static_cast<uint32_t>(_avdtpMaxPayloadBytes),
                    _aacNegotiatedConfig.sampleRateHz);
                std::string encErr;
                if (!_aacEncoder.open(_aacNegotiatedConfig.sampleRateHz, targetBr, &encErr)) {
                    _stopStreamingInternal(true);
                    _failPendingConnect(encErr, "Windows AAC encoder init failed");
                    return;
                }
            } else {
                const int ldacL2capMtu = std::clamp(maxMediaPayload + 12, 679, 1024);
                std::string encErr;
                if (!_ldacEncoder.open(
                        _negotiatedConfig.sampleRateHz,
                        _negotiatedConfig.channelModeBit,
                        ldacL2capMtu,
                        _qualityMode,
                        &encErr)) {
                    _stopStreamingInternal(true);
                    _failPendingConnect(encErr, "libldac init failed");
                    return;
                }
            }

            _ringBuffer.clear();
            _ringBuffer.resetStats();
            std::string wasapiErr;
            if (!_audioCapture.start(_audioDeviceId, _ringBuffer, &wasapiErr)) {
                _stopStreamingInternal(true);
                _failPendingConnect(wasapiErr, "WASAPI loopback failed");
                return;
            }

            _captureSampleRateHz = _audioCapture.sampleRateHz();
            _captureFormatGeneration = _audioCapture.formatGeneration();
            _resampler.configure(_captureSampleRateHz, targetOutRate);
            _resampledAccumulator.clear();
            _rtpTxQueue.clear();
            _canSendNowPending = false;

            const uint8_t startErr = a2dp_source_start_stream(_a2dpCid, _activeLocalSeid);
            if (startErr != ERROR_CODE_SUCCESS) {
                _stopStreamingInternal(true);
                _failPendingConnect(
                    "a2dp_source_start_stream failed (err=" + std::to_string(startErr) + ")",
                    "A2DP start stream failed");
            }
            break;
        }

        case A2DP_SUBEVENT_STREAM_STARTED: {
            _a2dpStreaming = true;
            logBtDiag(
                "a2dp_stream_started cid=" + std::to_string(_a2dpCid) +
                " codec=" + std::to_string(static_cast<int>(_activeCodec)));
            _prebuffering = true;
            _prebufferStartTime = std::chrono::steady_clock::now();
            _streamStartTime = _prebufferStartTime;
            _pcmFramesSent = 0;
            _rtpTimestamp = 0;
            gMediaTimerArmed = true;
            btstack_run_loop_set_timer(&gMediaTimer, 3);
            btstack_run_loop_add_timer(&gMediaTimer);

            if (_activeCodec == ActiveA2dpCodec::Sbc) {
                const uint32_t sbcFrameBytes = 13u + 2u * static_cast<uint32_t>(_sbcBitpool);
                const uint32_t sbcBitrateKbps = static_cast<uint32_t>((8ull * sbcFrameBytes * _sbcSampleRateHz) / (128ull * 1000ull));
                {
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    _status.connecting = false;
                    _status.streaming = true;
                    _status.lastError.clear();
                    _status.activeCodec = ActiveA2dpCodec::Sbc;
                    _status.activeSampleRateHz = _sbcSampleRateHz;
                    _status.activeBitrateKbps = sbcBitrateKbps;
                    _status.activeCodecSummary = "SBC (" + std::to_string(sbcBitrateKbps) + " kbps)";
                    _status.stateText = "Streaming SBC (" + std::to_string(_sbcSampleRateHz / 1000u) + " kHz)";
                }
            } else if (_activeCodec == ActiveA2dpCodec::Aac) {
                const uint32_t aacBitrateKbps = _aacEncoder.activeBitrateBps() / 1000u;
                {
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    _status.connecting = false;
                    _status.streaming = true;
                    _status.lastError.clear();
                    _status.activeCodec = ActiveA2dpCodec::Aac;
                    _status.activeSampleRateHz = _aacNegotiatedConfig.sampleRateHz;
                    _status.activeBitrateKbps = aacBitrateKbps;
                    _status.activeCodecSummary = "AAC (" + std::to_string(aacBitrateKbps) + " kbps)";
                    _status.stateText = "Streaming AAC (" + std::to_string(_aacNegotiatedConfig.sampleRateHz / 1000u) + " kHz)";
                }
            } else {
                const int encBr = _ldacEncoder.currentBitrateKbps();
                const uint32_t br = encBr > 0
                    ? static_cast<uint32_t>(encBr)
                    : qualityModeToBitrateKbps(_qualityMode, _negotiatedConfig.sampleRateHz);
                {
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    _status.connecting = false;
                    _status.streaming = true;
                    _status.lastError.clear();
                    _status.activeCodec = ActiveA2dpCodec::Ldac;
                    _status.activeSampleRateHz = _negotiatedConfig.sampleRateHz;
                    _status.activeBitrateKbps = br;
                    _status.activeCodecSummary = "LDAC " + qualityModeLabel(_qualityMode) + " (" + std::to_string(br) + " kbps)";
                    _status.stateText = "Streaming LDAC (" + std::to_string(_negotiatedConfig.sampleRateHz / 1000u) + " kHz)";
                }
            }
            _notifyStatus();

            _avrcpPlaybackStatus = static_cast<uint8_t>(AVRCP_PLAYBACK_STATUS_PLAYING);
            if (_avrcpCid != 0) {
                avrcp_target_set_playback_status(_avrcpCid, AVRCP_PLAYBACK_STATUS_PLAYING);
            } else if (!gAvrcpConnectTimerArmed) {
                btstack_run_loop_set_timer_handler(&gAvrcpConnectTimer, &avrcpConnectTimerTrampoline);
                btstack_run_loop_set_timer(&gAvrcpConnectTimer, 600);
                btstack_run_loop_add_timer(&gAvrcpConnectTimer);
                gAvrcpConnectTimerArmed = true;
            }
            break;
        }

        case A2DP_SUBEVENT_STREAMING_CAN_SEND_MEDIA_PACKET_NOW: {
            _canSendNowPending = false;
            if (!_a2dpStreaming || _rtpTxQueue.empty()) {
                return;
            }
            EncodedRtpPacket& pkt = _rtpTxQueue.front();
            if (pkt.payload.empty()) {
                _rtpTxQueue.pop_front();
            } else {
                const uint8_t sendErr = a2dp_source_stream_send_media_payload_rtp(
                    _a2dpCid,
                    _activeLocalSeid,
                    pkt.marker,
                    pkt.rtpTimestamp,
                    pkt.payload.data(),
                    static_cast<uint16_t>(pkt.payload.size()));
                if (sendErr == ERROR_CODE_SUCCESS) {
                    _rtpTxQueue.pop_front();
                    std::lock_guard<std::mutex> lock(_stateMutex);
                    ++_status.packetsSent;
                } else if (sendErr == BTSTACK_ACL_BUFFERS_FULL) {
                    // Preserve packet order at front of queue until controller HCI ACL buffers free up.
                } else {
                    _rtpTxQueue.pop_front();
                }
            }
            if (!_rtpTxQueue.empty()) {
                _canSendNowPending = true;
                a2dp_source_stream_endpoint_request_can_send_now(_a2dpCid, _activeLocalSeid);
            }
            break;
        }

        case A2DP_SUBEVENT_STREAM_SUSPENDED:
        case A2DP_SUBEVENT_STREAM_RELEASED:
        case A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED: {
            const bool connReleased = (subevent == A2DP_SUBEVENT_SIGNALING_CONNECTION_RELEASED);
            logBtDiag(
                "a2dp_release subevent=" + std::to_string(subevent) +
                " a2dpCid=" + std::to_string(_a2dpCid) +
                " closingCid=" + std::to_string(_closingA2dpCid));
            if (connReleased) {
                const uint16_t releasedCid = a2dp_subevent_signaling_connection_released_get_a2dp_cid(packet);
                if (releasedCid != 0 && releasedCid == _closingA2dpCid) {
                    _closingA2dpCid = 0;
                    if (!_pendingConnectMac.empty() && gConnectDelayTimerArmed) {
                        _scheduleConnectTimer(180u);
                    }
                    return;
                }
                if (releasedCid != 0 && _a2dpCid != 0 && releasedCid != _a2dpCid) {
                    return;
                }
            }
            _stopStreamingInternal(!connReleased);
            if (connReleased) {
                _a2dpCid = 0;
                _activeCodec = ActiveA2dpCodec::None;
            }
            const bool retryActive = gConnectDelayTimerArmed || _waitingAclDisconnectForRetry || _aclPreConnectPending;
            {
                std::lock_guard<std::mutex> lock(_stateMutex);
                if (connReleased && !retryActive) {
                    _userAuthorizedPairMac.clear();
                    _pendingConnectMac.clear();
                    _status.connecting = false;
                } else {
                    _status.connecting = retryActive;
                }
                _status.streaming = false;
                _status.activeCodec = ActiveA2dpCodec::None;
                _status.activeCodecSummary.clear();
                _status.activeBitrateKbps = 0u;
                _status.activeSampleRateHz = 0u;
                if (!retryActive) {
                    _status.stateText = _hciReady.load(std::memory_order_acquire) ? "HCI Ready" : "Stopped";
                }
            }
            _notifyStatus();
            break;
        }

        default:
            break;
    }
}

void NativeLdacEngine::_onAvrcpConnectTimer() {
    if (!_a2dpStreaming || _avrcpCid != 0) {
        return;
    }
    std::string targetMac = _pendingConnectMac;
    if (targetMac.empty()) {
        std::lock_guard<std::mutex> lock(_stateMutex);
        targetMac = _status.targetAddress;
    }
    if (targetMac.empty()) {
        return;
    }
    bd_addr_t targetBdAddr{};
    if (!sscanf_bd_addr(targetMac.c_str(), targetBdAddr)) {
        return;
    }
    uint16_t outCid = 0;
    const uint8_t err = avrcp_connect(targetBdAddr, &outCid);
    if (err == ERROR_CODE_SUCCESS && outCid != 0) {
        _avrcpCid = outCid;
    }
}

void NativeLdacEngine::_onAvrcpPacket(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) {
        return;
    }

    const uint8_t subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    switch (subevent) {
        case AVRCP_SUBEVENT_CONNECTION_ESTABLISHED: {
            const uint8_t status = avrcp_subevent_connection_established_get_status(packet);
            const uint16_t cid = avrcp_subevent_connection_established_get_avrcp_cid(packet);
            if (gAvrcpConnectTimerArmed) {
                gAvrcpConnectTimerArmed = false;
                btstack_run_loop_remove_timer(&gAvrcpConnectTimer);
            }
            if (status != ERROR_CODE_SUCCESS) {
                if (cid == _avrcpCid) {
                    _avrcpCid = 0;
                }
                return;
            }
            _avrcpCid = cid;
            _avrcpLastSyncedAbsVolume = -1;
            avrcp_target_support_event(_avrcpCid, AVRCP_NOTIFICATION_EVENT_PLAYBACK_STATUS_CHANGED);
            avrcp_target_support_event(_avrcpCid, AVRCP_NOTIFICATION_EVENT_TRACK_CHANGED);
            avrcp_target_support_event(_avrcpCid, AVRCP_NOTIFICATION_EVENT_NOW_PLAYING_CONTENT_CHANGED);
            _avrcpPlaybackStatus = static_cast<uint8_t>(
                _a2dpStreaming ? AVRCP_PLAYBACK_STATUS_PLAYING : AVRCP_PLAYBACK_STATUS_PAUSED);
            avrcp_target_set_playback_status(
                _avrcpCid,
                static_cast<avrcp_playback_status_t>(_avrcpPlaybackStatus));
            avrcp_controller_enable_notification(_avrcpCid, AVRCP_NOTIFICATION_EVENT_VOLUME_CHANGED);
            _windowsVolumeMonitor.start(_audioDeviceId, [this](float scalar, bool muted) {
                if (_stopRequested.load(std::memory_order_acquire) || !_runLoopReady.load(std::memory_order_acquire)) {
                    return;
                }
                const uint8_t targetAbs = muted ? 0u : scalarToAvrcpAbsoluteVolume(scalar);
                _postTask([this, targetAbs]() {
                    if (_avrcpCid == 0) {
                        return;
                    }
                    if (static_cast<int>(targetAbs) == _avrcpLastSyncedAbsVolume) {
                        return;
                    }
                    _avrcpLastSyncedAbsVolume = static_cast<int>(targetAbs);
                    _avrcpLastHostVolumeSentAt = std::chrono::steady_clock::now();
                    avrcp_controller_set_absolute_volume(_avrcpCid, targetAbs);
                });
            });
            break;
        }

        case AVRCP_SUBEVENT_CONNECTION_RELEASED: {
            const uint16_t cid = avrcp_subevent_connection_released_get_avrcp_cid(packet);
            if (cid == _avrcpCid) {
                _windowsVolumeMonitor.stop();
                stopAvrcpSeek();
                _avrcpCid = 0;
                _avrcpLastSyncedAbsVolume = -1;
            }
            break;
        }

        default:
            break;
    }
}

void NativeLdacEngine::_onAvrcpTargetPacket(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) {
        return;
    }
    if (_avrcpCid == 0) {
        return;
    }

    const uint8_t subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    switch (subevent) {
        case AVRCP_SUBEVENT_PLAY_STATUS_QUERY:
            avrcp_target_play_status(
                _avrcpCid,
                0xFFFFFFFFu,
                0xFFFFFFFFu,
                static_cast<avrcp_playback_status_t>(_avrcpPlaybackStatus));
            break;

        case AVRCP_SUBEVENT_OPERATION: {
            const uint8_t opId = avrcp_subevent_operation_get_operation_id(packet);
            const bool pressed = avrcp_subevent_operation_get_button_pressed(packet) != 0;

            if (handleAvrcpSeekOperation(opId, pressed)) {
                if (pressed) {
                    avrcp_target_set_playback_status(
                        _avrcpCid,
                        opId == kAvrcpOpFastForward
                            ? AVRCP_PLAYBACK_STATUS_FWD_SEEK
                            : AVRCP_PLAYBACK_STATUS_REV_SEEK);
                } else {
                    avrcp_target_set_playback_status(
                        _avrcpCid,
                        static_cast<avrcp_playback_status_t>(_avrcpPlaybackStatus));
                }
                break;
            }

            const MediaTouchAction action = mapAvrcpOperationId(opId, pressed);
            if (action == MediaTouchAction::None) {
                break;
            }

            // Keep headset play-state tracking in sync so double-tap toggles reliably without stopping A2DP audio.
            if (opId == kAvrcpOpPlay) {
                _avrcpPlaybackStatus = static_cast<uint8_t>(AVRCP_PLAYBACK_STATUS_PLAYING);
                avrcp_target_set_playback_status(_avrcpCid, AVRCP_PLAYBACK_STATUS_PLAYING);
            } else if (opId == kAvrcpOpPause) {
                _avrcpPlaybackStatus = static_cast<uint8_t>(AVRCP_PLAYBACK_STATUS_PAUSED);
                avrcp_target_set_playback_status(_avrcpCid, AVRCP_PLAYBACK_STATUS_PAUSED);
            } else if (opId == kAvrcpOpStop) {
                _avrcpPlaybackStatus = static_cast<uint8_t>(AVRCP_PLAYBACK_STATUS_STOPPED);
                avrcp_target_set_playback_status(_avrcpCid, AVRCP_PLAYBACK_STATUS_STOPPED);
            }

            dispatchWindowsMediaAction(action);
            break;
        }

        default:
            break;
    }
}

void NativeLdacEngine::_onAvrcpControllerPacket(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet || hci_event_packet_get_type(packet) != HCI_EVENT_AVRCP_META) {
        return;
    }
    if (_avrcpCid == 0) {
        return;
    }

    const uint8_t subevent = hci_event_avrcp_meta_get_subevent_code(packet);
    if (subevent == AVRCP_SUBEVENT_NOTIFICATION_VOLUME_CHANGED) {
        const uint8_t ctype = avrcp_subevent_notification_volume_changed_get_command_type(packet);
        const uint8_t absVol = avrcp_subevent_notification_volume_changed_get_absolute_volume(packet);

        if (ctype == AVRCP_CTYPE_RESPONSE_INTERIM) {
            // Sync current Windows endpoint volume to headset instead of letting headset startup volume override Windows.
            const auto winVol = getWindowsOutputVolumeScalar(_audioDeviceId);
            if (winVol.has_value()) {
                const uint8_t targetAbs = scalarToAvrcpAbsoluteVolume(*winVol);
                _avrcpLastSyncedAbsVolume = static_cast<int>(targetAbs);
                if (targetAbs != absVol) {
                    avrcp_controller_set_absolute_volume(_avrcpCid, targetAbs);
                }
            }
        } else if (ctype == AVRCP_CTYPE_RESPONSE_CHANGED_STABLE) {
            const auto now = std::chrono::steady_clock::now();
            const bool recentHostWrite =
                _avrcpLastHostVolumeSentAt.time_since_epoch().count() != 0 &&
                (now - _avrcpLastHostVolumeSentAt) < std::chrono::milliseconds(350) &&
                std::abs(static_cast<int>(absVol) - _avrcpLastSyncedAbsVolume) <= 2;
            if (!recentHostWrite && static_cast<int>(absVol) != _avrcpLastSyncedAbsVolume) {
                _avrcpLastSyncedAbsVolume = static_cast<int>(absVol);
                setWindowsOutputVolumeScalar(_audioDeviceId, avrcpAbsoluteVolumeToScalar(absVol));
            }
        }
    }
}

void NativeLdacEngine::_onMediaTimerTick() {
    if (!_a2dpStreaming) {
        return;
    }
    _pumpAudioIntoRtpQueue();
    if (!_canSendNowPending && !_rtpTxQueue.empty()) {
        _canSendNowPending = true;
        a2dp_source_stream_endpoint_request_can_send_now(_a2dpCid, _activeLocalSeid);
    }
}

void NativeLdacEngine::_pumpAudioIntoRtpQueue() {
    uint32_t outRate = (_negotiatedConfig.sampleRateHz != 0u) ? _negotiatedConfig.sampleRateHz : 96000u;
    if (_activeCodec == ActiveA2dpCodec::Aac) {
        outRate = (_aacNegotiatedConfig.sampleRateHz != 0u) ? _aacNegotiatedConfig.sampleRateHz : 48000u;
    } else if (_activeCodec == ActiveA2dpCodec::Sbc) {
        outRate = (_sbcSampleRateHz != 0u) ? _sbcSampleRateHz : 48000u;
    }

    const uint32_t capGen = _audioCapture.formatGeneration();
    const uint32_t capRate = _audioCapture.sampleRateHz();
    if (capRate != 0u && (capGen != _captureFormatGeneration || capRate != _captureSampleRateHz)) {
        _captureFormatGeneration = capGen;
        _captureSampleRateHz = capRate;
        _ringBuffer.discardAvailable();
        _resampler.configure(capRate, outRate);
        _resampledAccumulator.clear();
    }

    // Drain all available captured WASAPI frames before checking pacing/prebuffer thresholds.
    const size_t availIn = _ringBuffer.availableFrames();
    if (availIn > 0u) {
        const size_t maxPop = std::min<size_t>(availIn, 8192u);
        std::vector<float> inScratch(maxPop * 2u);
        const size_t got = _ringBuffer.pop(inScratch.data(), maxPop, false);
        if (got > 0u) {
            std::vector<float> resampledChunk;
            _resampler.process(std::span<const float>(inScratch.data(), got * 2u), resampledChunk);
            _resampledAccumulator.insert(_resampledAccumulator.end(), resampledChunk.begin(), resampledChunk.end());
        }
    }

    // Cap accumulated PCM latency if producer temporarily outruns BT transmission.
    const size_t maxAccFrames = (outRate * 120u) / 1000u;
    const size_t targetTrimFrames = (outRate * 40u) / 1000u;
    const size_t accFramesBeforeCap = _resampledAccumulator.size() / 2u;
    if (accFramesBeforeCap > maxAccFrames && accFramesBeforeCap > targetTrimFrames) {
        const size_t dropFrames = accFramesBeforeCap - targetTrimFrames;
        _resampledAccumulator.erase(
            _resampledAccumulator.begin(),
            _resampledAccumulator.begin() + static_cast<ptrdiff_t>(dropFrames * 2u));
    }

    const auto now = std::chrono::steady_clock::now();
    if (_prebuffering) {
        const size_t prebufferTargetFrames = (outRate * 25u) / 1000u;
        const auto prebufElapsedMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - _prebufferStartTime).count();
        if ((_resampledAccumulator.size() / 2u) < prebufferTargetFrames && prebufElapsedMs < 60) {
            return;
        }
        _prebuffering = false;
        _streamStartTime = now;
        _pcmFramesSent = 0;
    }

    const auto elapsedUs =
        std::chrono::duration_cast<std::chrono::microseconds>(now - _streamStartTime).count();
    uint64_t targetTotalFrames =
        (elapsedUs > 0) ? (static_cast<uint64_t>(elapsedUs) * outRate) / 1000000ull : 0ull;

    // Recover cleanly if a long OS pause created excessive clock drift without bursting old audio.
    const uint64_t maxDriftFrames = (outRate * 80u) / 1000u;
    if (targetTotalFrames > _pcmFramesSent + maxDriftFrames) {
        _streamStartTime = now - std::chrono::milliseconds(20);
        _pcmFramesSent = 0;
        targetTotalFrames = (outRate * 20u) / 1000u;
    }

    if (_pcmFramesSent >= targetTotalFrames) {
        return;
    }

    constexpr size_t kMaxRtpQueue = 20u;
    const uint64_t silenceThresholdFrames = (outRate * 20u) / 1000u;

    if (_activeCodec == ActiveA2dpCodec::Aac && _aacEncoder.isOpen()) {
        constexpr size_t kAacFrames = kAacPcmFramesPerAccessUnit;
        const size_t currentAccFrames = _resampledAccumulator.size() / 2u;
        if (currentAccFrames < kAacFrames && (targetTotalFrames - _pcmFramesSent) >= silenceThresholdFrames) {
            const size_t padFrames = kAacFrames - currentAccFrames;
            _resampledAccumulator.resize((currentAccFrames + padFrames) * 2u, 0.0f);
        }

        std::vector<std::vector<uint8_t>> rawAacFrames;
        std::vector<uint8_t> latmPayload;
        const size_t maxChunk = static_cast<size_t>(std::max(64, _avdtpMaxPayloadBytes));
        while ((_resampledAccumulator.size() / 2u) >= kAacFrames && _rtpTxQueue.size() < kMaxRtpQueue) {
            if (!_aacEncoder.encode(
                    std::span<const float>(_resampledAccumulator.data(), kAacFrames * 2u),
                    rawAacFrames,
                    nullptr)) {
                break;
            }
            const size_t samplesToErase = kAacFrames * 2u;
            _resampledAccumulator.erase(_resampledAccumulator.begin(),
                                        _resampledAccumulator.begin() + static_cast<ptrdiff_t>(samplesToErase));
            _pcmFramesSent += static_cast<uint64_t>(kAacFrames);

            for (const auto& rawFrame : rawAacFrames) {
                if (!packAacLatmRtpPayload(outRate, 2u, rawFrame, latmPayload) || latmPayload.empty()) {
                    continue;
                }
                for (size_t offset = 0u; offset < latmPayload.size(); offset += maxChunk) {
                    const size_t chunkLen = std::min(maxChunk, latmPayload.size() - offset);
                    EncodedRtpPacket pkt;
                    pkt.payload.assign(
                        latmPayload.begin() + static_cast<ptrdiff_t>(offset),
                        latmPayload.begin() + static_cast<ptrdiff_t>(offset + chunkLen));
                    pkt.rtpTimestamp = _rtpTimestamp;
                    pkt.marker = (offset + chunkLen >= latmPayload.size()) ? 1u : 0u;
                    _rtpTxQueue.push_back(std::move(pkt));
                }
                _rtpTimestamp += kAacPcmFramesPerAccessUnit;
            }

            if (_pcmFramesSent >= targetTotalFrames) {
                break;
            }
        }
        return;
    }

    if (_activeCodec == ActiveA2dpCodec::Sbc && gSbcEncoderReady) {
        const size_t framesPerSbc = std::max<size_t>(1u, static_cast<size_t>(btstack_sbc_encoder_num_audio_frames()));
        const size_t expectedSbcFrameBytes = 13u + 2u * static_cast<size_t>(_sbcBitpool);
        if (expectedSbcFrameBytes == 0u || expectedSbcFrameBytes > 256u) {
            return;
        }
        const size_t currentAccFrames = _resampledAccumulator.size() / 2u;
        if (currentAccFrames < framesPerSbc && (targetTotalFrames - _pcmFramesSent) >= silenceThresholdFrames) {
            const size_t padFrames = framesPerSbc - currentAccFrames;
            _resampledAccumulator.resize((currentAccFrames + padFrames) * 2u, 0.0f);
        }

        const size_t maxFramesPerPacket = std::clamp<size_t>(
            static_cast<size_t>((std::max(64, _avdtpMaxPayloadBytes) - 1) / static_cast<int>(expectedSbcFrameBytes)),
            1u,
            15u);

        std::vector<int16_t> pcm16(framesPerSbc * 2u);
        while ((_resampledAccumulator.size() / 2u) >= framesPerSbc && _rtpTxQueue.size() < kMaxRtpQueue) {
            std::vector<uint8_t> rtpPayload(1u, 0u);
            uint8_t numFrames = 0;
            while (numFrames < maxFramesPerPacket && (_resampledAccumulator.size() / 2u) >= framesPerSbc) {
                for (size_t i = 0; i < framesPerSbc * 2u; ++i) {
                    const float clamped = std::clamp(_resampledAccumulator[i] * 32767.0f, -32768.0f, 32767.0f);
                    pcm16[i] = static_cast<int16_t>(clamped);
                }
                btstack_sbc_encoder_process_data(pcm16.data());
                const uint8_t* encBuf = btstack_sbc_encoder_sbc_buffer();
                const uint16_t encLen = btstack_sbc_encoder_sbc_buffer_length();
                if (encBuf && encLen > 0) {
                    rtpPayload.insert(rtpPayload.end(), encBuf, encBuf + encLen);
                    ++numFrames;
                }
                const size_t samplesToErase = framesPerSbc * 2u;
                _resampledAccumulator.erase(_resampledAccumulator.begin(),
                                            _resampledAccumulator.begin() + static_cast<ptrdiff_t>(samplesToErase));
                _pcmFramesSent += static_cast<uint64_t>(framesPerSbc);
                if (_pcmFramesSent >= targetTotalFrames) {
                    break;
                }
            }
            if (numFrames > 0) {
                rtpPayload[0] = numFrames;
                EncodedRtpPacket pkt;
                pkt.payload = std::move(rtpPayload);
                pkt.rtpTimestamp = _rtpTimestamp;
                _rtpTxQueue.push_back(std::move(pkt));
                _rtpTimestamp += static_cast<uint32_t>(numFrames * framesPerSbc);
            }
            if (_pcmFramesSent >= targetTotalFrames) {
                break;
            }
        }
        return;
    }

    const size_t lsuFrames = static_cast<size_t>(_ldacEncoder.pcmFramesPerCall());
    const size_t currentAccFrames = _resampledAccumulator.size() / 2u;
    if (currentAccFrames < lsuFrames && (targetTotalFrames - _pcmFramesSent) >= silenceThresholdFrames) {
        // Only inject silence once the stream is genuinely starved for >20ms during idle Windows audio.
        const size_t padFrames = lsuFrames - currentAccFrames;
        _resampledAccumulator.resize((currentAccFrames + padFrames) * 2u, 0.0f);
    }

    if (_qualityMode == LdacQualityMode::Abr) {
        _ldacEncoder.notifyQueueDepth(static_cast<uint32_t>(_rtpTxQueue.size()));
    }

    const uint32_t ldacFrameSamples = static_cast<uint32_t>(_ldacEncoder.pcmFramesPerEncodedFrame());
    std::vector<uint8_t> encodedBytes;
    std::vector<uint8_t> rtpPayload;
    while ((_resampledAccumulator.size() / 2u) >= lsuFrames && _rtpTxQueue.size() < kMaxRtpQueue) {
        int outFrames = 0;
        int consumed = 0;
        if (!_ldacEncoder.encode(
                std::span<const float>(_resampledAccumulator.data(), lsuFrames * 2u),
                encodedBytes,
                outFrames,
                consumed,
                nullptr)) {
            break;
        }
        const int framesToErase = consumed > 0 ? consumed : static_cast<int>(lsuFrames);
        const size_t samplesToErase = std::min(_resampledAccumulator.size(), static_cast<size_t>(framesToErase) * 2u);
        _resampledAccumulator.erase(_resampledAccumulator.begin(),
                                    _resampledAccumulator.begin() + static_cast<ptrdiff_t>(samplesToErase));
        _pcmFramesSent += static_cast<uint64_t>(framesToErase);

        if (!encodedBytes.empty() && outFrames > 0) {
            if (packLdacRtpMediaPayload(static_cast<uint8_t>(outFrames), encodedBytes, rtpPayload)) {
                EncodedRtpPacket pkt;
                pkt.payload = std::move(rtpPayload);
                pkt.rtpTimestamp = _rtpTimestamp;
                _rtpTxQueue.push_back(std::move(pkt));
                _rtpTimestamp += static_cast<uint32_t>(outFrames) * ldacFrameSamples;
            }
        }
        if (_pcmFramesSent >= targetTotalFrames) {
            break;
        }
    }
}

void NativeLdacEngine::_stopStreamingInternal(bool closeSignaling) {
    stopAvrcpSeek();
    _a2dpStreaming = false;
    _prebuffering = false;
    gMediaTimerArmed = false;
    btstack_run_loop_remove_timer(&gMediaTimer);
    _audioCapture.stop();
    _ldacEncoder.close();
    _aacEncoder.close();
    gSbcEncoderReady = false;
    _resampledAccumulator.clear();
    _rtpTxQueue.clear();
    _canSendNowPending = false;

    if (gAvrcpConnectTimerArmed) {
        gAvrcpConnectTimerArmed = false;
        btstack_run_loop_remove_timer(&gAvrcpConnectTimer);
    }

    if (closeSignaling && _avrcpCid != 0) {
        _windowsVolumeMonitor.stop();
        avrcp_disconnect(_avrcpCid);
        _avrcpCid = 0;
        _avrcpLastSyncedAbsVolume = -1;
    }

    if (closeSignaling && _a2dpCid != 0) {
        _closingA2dpCid = _a2dpCid;
        if (_a2dpStreamEstablished) {
            a2dp_source_disconnect(_a2dpCid);
        } else {
            avdtp_disconnect(_a2dpCid);
        }
        _a2dpStreamEstablished = false;
        _a2dpCid = 0;
    } else {
        _a2dpStreamEstablished = false;
    }
}

void NativeLdacEngine::_cancelConnectTimer() {
    if (gConnectDelayTimerArmed) {
        gConnectDelayTimerArmed = false;
        btstack_run_loop_remove_timer(&gConnectDelayTimer);
    }
}

void NativeLdacEngine::_scheduleConnectTimer(uint32_t delayMs) {
    _cancelConnectTimer();
    btstack_run_loop_set_timer_handler(&gConnectDelayTimer, &connectDelayTimerTrampoline);
    btstack_run_loop_set_timer(&gConnectDelayTimer, delayMs);
    btstack_run_loop_add_timer(&gConnectDelayTimer);
    gConnectDelayTimerArmed = true;
}

void NativeLdacEngine::_failPendingConnect(const std::string& errorMsg, const std::string& stateText) {
    const std::string failedMac = _pendingConnectMac;
    _cancelConnectTimer();
    _pendingConnectMac.clear();
    _aclPreConnectPending = false;
    _pageRetryWithoutClockOffset = false;
    _waitingInquiryCancelForConnect = false;
    _waitingNameCancelForConnect = false;
    _waitingAclDisconnectForRetry = false;
    _pendingDisconnectHandle = 0xFFFFu;
    _inquiryCancelRetryCount = 0;
    _avdtpBusyRetryCount = 0;
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.connecting = false;
        _status.lastError = errorMsg;
        _status.stateText = stateText;
    }
    logBtDiag("connect_fail mac=" + failedMac + " err=\"" + errorMsg + "\"");
    _notifyStatus();
}

void NativeLdacEngine::_scheduleLinkKeyRefreshRetry(const std::string& reasonText, uint32_t settleDelayMs) {
    _aclPreConnectPending = false;
    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        for (auto& d : _status.discoveredDevices) {
            if (normalizeMacUpper(d.address) == _pendingConnectMac) {
                d.paired = false;
                break;
            }
        }
        _status.connecting = true;
        _status.lastError.clear();
        _status.stateText = reasonText;
    }
    _notifyStatus();

    bd_addr_t targetBdAddr{};
    if (sscanf_bd_addr(_pendingConnectMac.c_str(), targetBdAddr)) {
        gap_drop_link_key_for_bd_addr(targetBdAddr);
        if (hci_connection_t* conn = hci_connection_for_bd_addr_and_type(targetBdAddr, BD_ADDR_TYPE_ACL)) {
            _waitingAclDisconnectForRetry = true;
            _pendingDisconnectHandle = conn->con_handle;
            gap_disconnect(conn->con_handle);
            // Fallback timer in case HCI_EVENT_DISCONNECTION_COMPLETE is delayed or missed.
            _scheduleConnectTimer(2000u);
            return;
        }
    }

    _waitingAclDisconnectForRetry = false;
    _pendingDisconnectHandle = 0xFFFFu;
    _aclPreConnectPending = false;
    _scheduleConnectTimer(settleDelayMs);
}

void NativeLdacEngine::_startA2dpSignaling(const uint8_t bdAddr[6]) {
    bd_addr_t targetBdAddr{};
    std::memcpy(targetBdAddr, bdAddr, sizeof(targetBdAddr));
    const uint8_t err = a2dp_source_establish_stream(targetBdAddr, &_a2dpCid);
    logBtDiag(
        "a2dp_establish_stream mac=" + normalizeMacUpper(bd_addr_to_str(targetBdAddr)) +
        " err=" + std::to_string(err) +
        " cid=" + std::to_string(_a2dpCid));
    if (err != ERROR_CODE_SUCCESS) {
        avdtp_connection_t* existingAvdtp = avdtp_get_connection_for_bd_addr(targetBdAddr);
        if (err == ERROR_CODE_COMMAND_DISALLOWED &&
            shouldRetryAvdtpEstablishBusy(_avdtpBusyRetryCount, existingAvdtp != nullptr)) {
            ++_avdtpBusyRetryCount;
            if (existingAvdtp->avdtp_cid != 0 && _closingA2dpCid == 0) {
                _closingA2dpCid = existingAvdtp->avdtp_cid;
                avdtp_disconnect(existingAvdtp->avdtp_cid);
            }
            logBtDiag(
                "a2dp_establish_busy_retry attempt=" + std::to_string(_avdtpBusyRetryCount) +
                " existingCid=" + std::to_string(existingAvdtp->avdtp_cid));
            _scheduleConnectTimer(450u);
            return;
        }
        _failPendingConnect(
            "a2dp_source_establish_stream failed (err=" + std::to_string(err) + ")",
            "A2DP connect failed");
    }
}

void NativeLdacEngine::_onSdpRetryTimer() {
    _sendNextSdpUuidQuery();
}

void NativeLdacEngine::_sendNextSdpUuidQuery() {
    std::string targetAddr;
    bool tryV1 = false;
    {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        if (_rfcommCancelled || !_rfcommConnecting) {
            return;
        }
        targetAddr = _rfcommTargetAddr;
        tryV1 = _rfcommTriedV1Fallback;
    }

    bd_addr_t bdAddr{};
    if (!sscanf_bd_addr(targetAddr.c_str(), bdAddr)) {
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        _rfcommError = "Invalid target MAC for Sony RFCOMM: " + targetAddr;
        _rfcommConnecting = false;
        _rfcommCv.notify_all();
        return;
    }

    const uint8_t* uuidBytes = tryV1 ? kSonyUuidV1.data() : kSonyUuidV2.data();
    const uint8_t err = sdp_client_query_rfcomm_channel_and_name_for_uuid128(
        &sdpRfcommTrampoline,
        bdAddr,
        uuidBytes);
    if (err != ERROR_CODE_SUCCESS) {
        bool retryScheduled = false;
        if (err == SDP_QUERY_BUSY || err == BTSTACK_BUSY) {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            if (_rfcommSdpRetryCount < 25 && !_rfcommCancelled) {
                ++_rfcommSdpRetryCount;
                retryScheduled = true;
            }
        }
        if (retryScheduled) {
            if (gSdpRetryTimerArmed) {
                gSdpRetryTimerArmed = false;
                btstack_run_loop_remove_timer(&gSdpRetryTimer);
            }
            btstack_run_loop_set_timer_handler(&gSdpRetryTimer, &sdpRetryTimerTrampoline);
            btstack_run_loop_set_timer(&gSdpRetryTimer, 300);
            btstack_run_loop_add_timer(&gSdpRetryTimer);
            gSdpRetryTimerArmed = true;
            return;
        }
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        _rfcommError = "SDP query busy or failed (err=" + std::to_string(err) + ")";
        _rfcommConnecting = false;
        _rfcommCv.notify_all();
    }
}

void NativeLdacEngine::_onSdpRfcommEvent(uint8_t packetType, uint16_t /*channel*/, uint8_t* packet, uint16_t /*size*/) {
    if (packetType != HCI_EVENT_PACKET || !packet) {
        return;
    }
    const uint8_t eventType = hci_event_packet_get_type(packet);
    if (eventType == SDP_EVENT_QUERY_RFCOMM_SERVICE) {
        const uint8_t ch = sdp_event_query_rfcomm_service_get_rfcomm_channel(packet);
        if (ch > 0) {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            if (_rfcommFoundChannel == 0) {
                _rfcommFoundChannel = ch;
            }
        }
    } else if (eventType == SDP_EVENT_QUERY_COMPLETE) {
        const uint8_t status = sdp_event_query_complete_get_status(packet);
        uint8_t foundChannel = 0;
        bool canTryV1 = false;
        std::string targetAddr;
        {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            foundChannel = _rfcommFoundChannel;
            canTryV1 = (foundChannel == 0 && !_rfcommTriedV1Fallback && !_rfcommCancelled);
            if (canTryV1) {
                _rfcommTriedV1Fallback = true;
            }
            targetAddr = _rfcommTargetAddr;
        }

        if (canTryV1) {
            _sendNextSdpUuidQuery();
            return;
        }
        if (foundChannel == 0) {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            _rfcommError = "Sony SPP/RFCOMM service UUID not found on " + targetAddr +
                           " (SDP status=" + std::to_string(status) + ")";
            _rfcommConnecting = false;
            _rfcommCv.notify_all();
            logBtDiag("rfcomm_sdp_missing " + _rfcommError);
            return;
        }

        bd_addr_t bdAddr{};
        sscanf_bd_addr(targetAddr.c_str(), bdAddr);
        uint16_t outCid = 0;
        const uint8_t err = rfcomm_create_channel(&rfcommPacketTrampoline, bdAddr, foundChannel, &outCid);
        logBtDiag(
            "rfcomm_create_channel target=" + targetAddr +
            " ch=" + std::to_string(foundChannel) +
            " err=" + std::to_string(err));
        if (err != ERROR_CODE_SUCCESS) {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            _rfcommError = "rfcomm_create_channel failed (err=" + std::to_string(err) + ")";
            _rfcommConnecting = false;
            _rfcommCv.notify_all();
        }
    }
}

void NativeLdacEngine::_onRfcommPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    if (packetType == RFCOMM_DATA_PACKET) {
        if (packet && size > 0) {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            if (channel == _rfcommCid) {
                _rfcommRxQueue.insert(_rfcommRxQueue.end(), packet, packet + size);
                _rfcommCv.notify_all();
            }
        }
        return;
    }

    if (packetType != HCI_EVENT_PACKET || !packet) {
        return;
    }

    const uint8_t eventType = hci_event_packet_get_type(packet);
    if (eventType == RFCOMM_EVENT_CHANNEL_OPENED) {
        const uint8_t status = rfcomm_event_channel_opened_get_status(packet);
        const uint16_t cid = rfcomm_event_channel_opened_get_rfcomm_cid(packet);
        const uint16_t maxFrame = rfcomm_event_channel_opened_get_max_frame_size(packet);
        logBtDiag(
            "rfcomm_channel_opened status=" + std::to_string(status) +
            " cid=" + std::to_string(cid) +
            " maxFrame=" + std::to_string(maxFrame));
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        _rfcommConnecting = false;
        if (status == 0) {
            _rfcommCid = cid;
            _rfcommMaxFrame = maxFrame > 0 ? maxFrame : 128u;
            _rfcommConnected = true;
            _rfcommError.clear();
        } else {
            _rfcommConnected = false;
            _rfcommCid = 0;
            _rfcommError = "RFCOMM channel open failed (status=" + std::to_string(status) + ")";
        }
        _rfcommCv.notify_all();
    } else if (eventType == RFCOMM_EVENT_CAN_SEND_NOW) {
        const uint16_t cid = rfcomm_event_can_send_now_get_rfcomm_cid(packet);
        std::vector<uint8_t> chunk;
        bool sendMore = false;
        {
            std::lock_guard<std::mutex> lock(_rfcommMutex);
            if (cid != _rfcommCid || !_rfcommConnected || _rfcommTxQueue.empty()) {
                _rfcommTxPending = false;
                return;
            }
            const size_t n = std::min<size_t>(_rfcommTxQueue.size(), _rfcommMaxFrame);
            chunk.resize(n);
            for (size_t i = 0; i < n; ++i) {
                chunk[i] = _rfcommTxQueue.front();
                _rfcommTxQueue.pop_front();
            }
            sendMore = !_rfcommTxQueue.empty();
            _rfcommTxPending = sendMore;
        }
        if (!chunk.empty()) {
            rfcomm_send(cid, chunk.data(), static_cast<uint16_t>(chunk.size()));
        }
        if (sendMore) {
            rfcomm_request_can_send_now_event(cid);
        }
    } else if (eventType == RFCOMM_EVENT_CHANNEL_CLOSED) {
        const uint16_t cid = rfcomm_event_channel_closed_get_rfcomm_cid(packet);
        logBtDiag("rfcomm_channel_closed cid=" + std::to_string(cid));
        std::lock_guard<std::mutex> lock(_rfcommMutex);
        if (cid == _rfcommCid) {
            _rfcommConnected = false;
            _rfcommCid = 0;
            _rfcommTxPending = false;
            _rfcommCv.notify_all();
        }
    }
}

void NativeLdacEngine::_startNextPendingNameRequest() {
    if (!_pendingConnectMac.empty() ||
        _aclPreConnectPending ||
        gConnectDelayTimerArmed ||
        _waitingAclDisconnectForRetry ||
        _a2dpCid != 0 ||
        _a2dpStreaming) {
        return;
    }
    if (_nameRequestActive) {
        return;
    }

    while (!_pendingNameRequests.empty()) {
        PendingNameRequest req = std::move(_pendingNameRequests.front());
        _pendingNameRequests.pop_front();

        bool alreadyNamed = false;
        {
            std::lock_guard<std::mutex> lock(_stateMutex);
            for (const auto& d : _status.discoveredDevices) {
                if (d.address == req.addressStr && !d.name.empty()) {
                    alreadyNamed = true;
                    break;
                }
            }
        }
        if (alreadyNamed) {
            continue;
        }

        _nameRequestActive = true;
        _activeNameRequestAddr = req.addr;
        bd_addr_t addr{};
        std::memcpy(addr, req.addr.data(), req.addr.size());
        gap_remote_name_request(addr, req.pageScanRepetitionMode, req.clockOffset);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_stateMutex);
        _status.scanning = false;
        if (!_status.streaming) {
            _status.stateText = "Scan complete (" + std::to_string(_status.discoveredDevices.size()) + " devices)";
        }
    }
    _notifyStatus();
}

} // namespace sony::ldac
