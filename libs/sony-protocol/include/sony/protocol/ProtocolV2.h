#pragma once

#include "IProtocol.h"
#include "DeviceProfile.h"
#include "SonyProtocolSession.h"
#include <mutex>

namespace sony::protocol {

class ProtocolV2 : public IProtocol {
public:
    // tenBandEqualizer selects the newer 10-band equalizer wire format
    // (inquired type 0x04, no separate Clear Bass slot) used by devices such
    // as the WH-1000XM6, instead of the legacy 5-band + Clear Bass format
    // (inquired type 0x00) shared with ProtocolV1. See DeviceProfile.h and
    // issue #10. The noise-control layout is selected from the model profile.
    // detailedBattery collects L/R/case even when the aggregate reply succeeds.
    explicit ProtocolV2(SonyProtocolSession& session, bool tenBandEqualizer = false,
                        NoiseControlLayout noiseControlLayout = NoiseControlLayout::Standard,
                        bool detailedBattery = false,
                        bool ultModeSupported = false);
    ~ProtocolV2() override = default;

    [[nodiscard]] ProtocolGeneration generation() const noexcept override {
        return ProtocolGeneration::V2;
    }

    void initDevice() override;

    // V2 uses opcode 0x22 for battery inquiries
    BatteryState getBattery() override;

    NoiseControlState getNoiseControl() override;
    void setNoiseControl(const NoiseControlState& state) override;

    EqualizerState getEqualizer() override;
    void setEqualizerPreset(int preset) override;
    void setEqualizerCustom(int clearBass, const std::vector<int>& bands) override;

    bool getDsee() override;
    void setDsee(bool enabled) override;

    std::string getFirmwareVersion() override;
    std::string getCodec() override;
    DeviceModelInfo getDeviceModelInfo() override;

    int getAutoPowerOff() override;
    void setAutoPowerOff(int index) override;

    bool getSpeakToChat() override;
    void setSpeakToChat(bool enabled) override;

    bool getAdaptiveVolume() override;
    void setAdaptiveVolume(bool enabled) override;

    WearingState getWearingState() override;
    bool getPauseWhenTakenOff() override;
    void setPauseWhenTakenOff(bool enabled) override;

    UltMode getUltMode() override;
    void setUltMode(UltMode mode) override;
    void syncEqualizerState(const EqualizerState& state) override;

    bool getMultipoint() override;
    void setMultipoint(bool enabled) override;
    [[nodiscard]] std::optional<uint8_t> multipointSettingSlot() const noexcept override;
    ConnectionPriority getConnectionPriority() override;
    void setConnectionPriority(ConnectionPriority priority) override;
    std::string getDseeType() override;
    std::optional<bool> getDseeActive() override;
    void confirmFixedMessageAlert(uint8_t messageType) override;

private:
    SonyProtocolSession& _session;
    std::mutex _mutex;
    bool _tenBandEqualizer;
    NoiseControlLayout _noiseControlLayout;
    bool _detailedBattery;
    bool _ultModeSupported{false};
    int _lastEqPreset{0};
    int _lastClearBass{0};
    std::vector<int> _lastEqBands{0, 0, 0, 0, 0};
    UltMode _lastUltMode{UltMode::Off};
    uint8_t _connectionModeSubtype{0x00};
    std::optional<uint8_t> _multipointGsSlot;
    bool _multipointSlotProbed{false};
    std::optional<uint8_t> _findMultipointSlot();
    SonyFrame _queryNoiseControl();
    EqualizerState _queryUltEqualizer();
    void _sendUltEqualizer(int preset, UltMode ultMode, int clearBass,
                           const std::vector<int>& bands, bool sendBands);
};

} // namespace sony::protocol
