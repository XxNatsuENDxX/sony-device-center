#pragma once

#include "sony/ldac/AacA2dpSpec.h"
#include "sony/ldac/AacEncoder.h"
#include "sony/ldac/AvrcpMediaBridge.h"
#include "sony/ldac/AudioResampler.h"
#include "sony/ldac/AudioRingBuffer.h"
#include "sony/ldac/LdacA2dpSpec.h"
#include "sony/ldac/LdacEncoder.h"
#include "sony/ldac/WasapiLoopbackCapture.h"
#include "sony/ldac/WinUsbAdapterProbe.h"
#include "sony/transport/NativeRfcommBridge.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace sony::ldac {

enum class PreferredA2dpCodec {
    Auto = 0, // LDAC -> AAC -> SBC
    Ldac = 1,
    Aac = 2,
    Sbc = 3
};

enum class ActiveA2dpCodec {
    None = 0,
    Ldac = 1,
    Aac = 2,
    Sbc = 3
};

enum class A2dpConnectFailureAction {
    Fail = 0,
    RetryKeepKey = 1,
    DropKeyAndRetry = 2
};

[[nodiscard]] bool isRecoverableHciAuthFailure(uint8_t authStatus) noexcept;
[[nodiscard]] A2dpConnectFailureAction classifyA2dpSignalingFailure(
    uint8_t status,
    int securityRetryCount,
    int busyRetryCount,
    bool generalRetryAttempted) noexcept;
[[nodiscard]] bool shouldRetryInquiryCancelWait(int inquiryCancelRetryCount) noexcept;
[[nodiscard]] bool shouldRetryAvdtpEstablishBusy(int avdtpBusyRetryCount, bool hasExistingAvdtp) noexcept;
[[nodiscard]] std::array<ActiveA2dpCodec, 3> codecSelectionOrder(PreferredA2dpCodec preferred) noexcept;
[[nodiscard]] bool shouldRenegotiateA2dpCodec(
    PreferredA2dpCodec preferred,
    ActiveA2dpCodec active,
    bool remoteSupportsLdac,
    bool remoteSupportsAac,
    bool remoteSupportsSbc) noexcept;
[[nodiscard]] bool isIncomingCodecAcceptableForPreference(
    PreferredA2dpCodec preferred,
    ActiveA2dpCodec incoming) noexcept;

struct DiscoveredBtDevice {
    std::string address;
    std::string name;
    int rssi{0};
    bool supportsAudioSink{false};
    bool isSonyCandidate{false};
    bool paired{false};
    bool seenInInquiry{false};
};

struct NativeLdacStatus {
    bool engineRunning{false};
    bool hciReady{false};
    bool scanning{false};
    bool connecting{false};
    bool streaming{false};
    std::string stateText{"Stopped"};
    std::string lastError;
    std::string localAdapterAddress;
    std::string targetAddress;
    LdacQualityMode qualityMode{LdacQualityMode::HighQuality};
    PreferredA2dpCodec preferredCodec{PreferredA2dpCodec::Auto};
    ActiveA2dpCodec activeCodec{ActiveA2dpCodec::None};
    uint32_t preferredSampleRateHz{96000u};
    uint32_t activeSampleRateHz{0u};
    uint32_t activeBitrateKbps{0u};
    std::string activeCodecSummary;
    uint64_t packetsSent{0};
    uint64_t connectGeneration{0};
    uint64_t preferredCodecGeneration{0};
    std::vector<WinUsbAdapterInfo> winUsbAdapters;
    std::vector<AudioOutputDeviceInfo> audioOutputDevices;
    std::vector<DiscoveredBtDevice> discoveredDevices;
};

/// Pure C/C++ experimental LDAC A2DP source + simultaneous Sony RFCOMM host built on C btstack + C libldac.
class NativeLdacEngine final : public sony::transport::INativeRfcommProvider {
public:
    using StatusCallback = std::function<void(const NativeLdacStatus&)>;

    NativeLdacEngine();
    ~NativeLdacEngine() override;

    NativeLdacEngine(const NativeLdacEngine&) = delete;
    NativeLdacEngine& operator=(const NativeLdacEngine&) = delete;

    void setStatusCallback(StatusCallback cb);

    [[nodiscard]] NativeLdacStatus statusSnapshot() const;

    bool start(std::string* errorOut = nullptr, bool waitForHci = true);
    void stop() noexcept;

    void startScan();
    void stopScan();

    void connectAndStream(const std::string& macAddress,
                          uint32_t preferredSampleRateHz,
                          LdacQualityMode qualityMode,
                          const std::string& audioDeviceId);
    void stopStream();
    void unpairDevice(const std::string& macAddress);

    void setQualityMode(LdacQualityMode qualityMode);
    void setPreferredSampleRate(uint32_t sampleRateHz);
    void setPreferredCodec(PreferredA2dpCodec codec);
    void setAudioDeviceId(const std::string& audioDeviceId);

    // sony::transport::INativeRfcommProvider
    [[nodiscard]] bool isActive() const noexcept override;
    [[nodiscard]] std::vector<sony::transport::DiscoveredDevice> discoveredDevices() const override;
    void open(const sony::transport::DeviceAddress& address) override;
    void close() noexcept override;
    void cancelPending() noexcept override;
    [[nodiscard]] bool isConnected() const noexcept override;
    size_t send(std::span<const std::byte> data) override;
    size_t receive(std::span<std::byte> buffer) override;

    // Internal BTstack callback trampoline accessors (not part of external API).
    void _onRunLoopDrainTasks();
    void _onHciPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onA2dpPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onAvrcpPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onAvrcpTargetPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onAvrcpControllerPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onAvrcpConnectTimer();
    void _onSdpRfcommEvent(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onRfcommPacket(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size);
    void _onMediaTimerTick();
    void _onSdpRetryTimer();
    void _onConnectDelayTimer();
    void _onHciInitWatchdogTimer();
    void _onHciRetryPowerOnTimer();
    [[nodiscard]] uint8_t _validateIncomingA2dpConfig(uint8_t localSeid, uint8_t subeventId) const noexcept;

private:
    struct EncodedRtpPacket {
        std::vector<uint8_t> payload;
        uint32_t rtpTimestamp{0};
        uint8_t marker{0};
    };

    struct PendingNameRequest {
        std::array<uint8_t, 6> addr{};
        std::string addressStr;
        uint8_t pageScanRepetitionMode{0};
        uint16_t clockOffset{0};
    };

    struct CachedPageParams {
        uint8_t pageScanRepetitionMode{2u};
        uint16_t clockOffset{0u};
        std::chrono::steady_clock::time_point seenAt{};
    };

    void _btThreadMain();
    void _postTask(std::function<void()> task);
    void _notifyStatus();
    void _stopStreamingInternal(bool closeSignaling);
    void _cancelConnectTimer();
    void _scheduleConnectTimer(uint32_t delayMs);
    void _failPendingConnect(const std::string& errorMsg, const std::string& stateText);
    void _scheduleLinkKeyRefreshRetry(const std::string& reasonText, uint32_t settleDelayMs);
    void _startA2dpSignaling(const uint8_t bdAddr[6]);
    void _renegotiateA2dpForPreferredCodec();
    void _pumpAudioIntoRtpQueue();
    void _sendNextSdpUuidQuery();
    void _startNextPendingNameRequest();
    [[nodiscard]] bool _isAllowedSonyAddress(const std::string& normMac) const;
    [[nodiscard]] bool _isUserAuthorizedPairTarget(const std::string& normMac) const;

    mutable std::mutex _stateMutex;
    StatusCallback _statusCallback;
    NativeLdacStatus _status;
    std::string _userAuthorizedPairMac;

    std::mutex _taskMutex;
    std::deque<std::function<void()>> _tasks;
    std::atomic<bool> _drainScheduled{false};
    std::atomic<bool> _btThreadRunning{false};
    std::atomic<bool> _runLoopReady{false};
    std::atomic<bool> _hciReady{false};
    std::atomic<bool> _stopRequested{false};
    std::thread _btThread;
    std::condition_variable _hciCv;
    std::mutex _hciCvMutex;

    // BTstack A2DP / LDAC + AAC + SBC audio state (accessed on BTstack thread except atomic/locked status)
    uint8_t _localSeid{0};
    uint8_t _localAacSeid{0};
    uint8_t _localSbcSeid{0};
    uint8_t _activeLocalSeid{0};
    uint16_t _a2dpCid{0};
    uint16_t _avrcpCid{0};
    uint8_t _avrcpPlaybackStatus{1u};
    int _avrcpLastSyncedAbsVolume{-1};
    std::chrono::steady_clock::time_point _avrcpLastHostVolumeSentAt{};
    WindowsVolumeMonitor _windowsVolumeMonitor;
    uint8_t _remoteLdacSeid{0};
    std::vector<uint8_t> _remoteLdacCaps;
    uint8_t _remoteAacSeid{0};
    AacRemoteCapabilities _remoteAacCaps{};
    AacNegotiatedConfig _aacNegotiatedConfig{};
    uint8_t _remoteSbcSeid{0};
    uint8_t _remoteSbcFreqMask{0};
    uint8_t _remoteSbcMinBitpool{2};
    uint8_t _remoteSbcMaxBitpool{53};
    ActiveA2dpCodec _activeCodec{ActiveA2dpCodec::None};
    PreferredA2dpCodec _preferredCodec{PreferredA2dpCodec::Auto};
    uint32_t _sbcSampleRateHz{48000u};
    uint8_t _sbcBitpool{53u};
    LdacNegotiatedConfig _negotiatedConfig;
    std::string _audioDeviceId;
    uint32_t _preferredSampleRateHz{96000u};
    LdacQualityMode _qualityMode{LdacQualityMode::HighQuality};
    bool _a2dpStreamEstablished{false};
    bool _a2dpStreaming{false};
    bool _canSendNowPending{false};
    int _avdtpMaxPayloadBytes{680};
    std::string _pendingConnectMac;
    uint16_t _closingA2dpCid{0};
    bool _connectRetryAttempted{false};
    int _securityRetryCount{0};
    int _refusedResourcesRetryCount{0};
    int _inquiryCancelRetryCount{0};
    int _avdtpBusyRetryCount{0};
    bool _waitingAclDisconnectForRetry{false};
    uint16_t _pendingDisconnectHandle{0xFFFFu};
    bool _aclPreConnectPending{false};
    bool _pageRetryWithoutClockOffset{false};
    bool _inquiryActive{false};
    bool _waitingInquiryCancelForConnect{false};
    bool _waitingNameCancelForConnect{false};
    bool _signalingFailedThisAttempt{false};
    int _hciInitRetryCount{0};

    // BTstack-thread-only queued post-inquiry remote name lookups & page parameter cache
    std::deque<PendingNameRequest> _pendingNameRequests;
    bool _nameRequestActive{false};
    std::array<uint8_t, 6> _activeNameRequestAddr{};
    std::unordered_map<std::string, CachedPageParams> _cachedPageParams;

    AudioRingBuffer _ringBuffer{32768u};
    WasapiLoopbackCapture _audioCapture;
    AudioResampler _resampler;
    uint32_t _captureSampleRateHz{48000u};
    uint32_t _captureFormatGeneration{0u};
    LdacEncoder _ldacEncoder;
    AacEncoder _aacEncoder;
    std::vector<float> _resampledAccumulator;
    std::deque<EncodedRtpPacket> _rtpTxQueue;
    uint32_t _rtpTimestamp{0};
    std::chrono::steady_clock::time_point _streamStartTime{};
    std::chrono::steady_clock::time_point _prebufferStartTime{};
    bool _prebuffering{false};
    uint64_t _pcmFramesSent{0};

    // BTstack RFCOMM bridge state (shared with Sony transport worker thread)
    mutable std::mutex _rfcommMutex;
    std::condition_variable _rfcommCv;
    bool _rfcommConnecting{false};
    bool _rfcommConnected{false};
    bool _rfcommCancelled{false};
    bool _rfcommTriedV1Fallback{false};
    uint16_t _rfcommCid{0};
    uint16_t _rfcommMaxFrame{128u};
    uint8_t _rfcommFoundChannel{0};
    int _rfcommSdpRetryCount{0};
    std::string _rfcommTargetAddr;
    std::string _rfcommError;
    std::deque<uint8_t> _rfcommTxQueue;
    std::deque<uint8_t> _rfcommRxQueue;
    bool _rfcommTxPending{false};
};

} // namespace sony::ldac
