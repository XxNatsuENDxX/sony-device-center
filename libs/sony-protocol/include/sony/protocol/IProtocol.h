#pragma once

#include "SemanticTypes.h"
#include "SonyError.h"
#include <string>
#include <vector>

namespace sony::protocol {

enum class ProtocolGeneration {
    V1,
    V2
};

class IProtocol {
public:
    virtual ~IProtocol() = default;

    [[nodiscard]] virtual ProtocolGeneration generation() const noexcept = 0;

    virtual void initDevice() = 0;

    virtual BatteryState getBattery() = 0;

    virtual NoiseControlState getNoiseControl() = 0;
    virtual void setNoiseControl(const NoiseControlState& state) = 0;

    virtual EqualizerState getEqualizer() = 0;
    virtual void setEqualizerPreset(int preset) = 0;
    // bands.size() is 5 for legacy devices, 10 for tenBandEqualizer devices
    // (clearBass is ignored by implementations in the latter case).
    virtual void setEqualizerCustom(int clearBass, const std::vector<int>& bands) = 0;

    virtual bool getDsee() = 0;
    virtual void setDsee(bool enabled) = 0;

    virtual std::string getFirmwareVersion() = 0;
    virtual std::string getCodec() = 0;
    virtual DeviceModelInfo getDeviceModelInfo() {
        return {};
    }

    virtual int getAutoPowerOff() = 0;
    virtual void setAutoPowerOff(int index) = 0;

    virtual bool getSpeakToChat() = 0;
    virtual void setSpeakToChat(bool enabled) = 0;

    virtual bool getAdaptiveVolume() = 0;
    virtual void setAdaptiveVolume(bool enabled) = 0;

    virtual WearingState getWearingState() {
        throw SonyException(SonyErrorCode::Unsupported, "Wearing status is not supported");
    }
    virtual bool getPauseWhenTakenOff() {
        throw SonyException(SonyErrorCode::Unsupported, "Pause when taken off is not supported");
    }
    virtual void setPauseWhenTakenOff(bool /*enabled*/) {
        throw SonyException(SonyErrorCode::Unsupported, "Pause when taken off is not supported");
    }

    virtual UltMode getUltMode() {
        throw SonyException(SonyErrorCode::Unsupported, "ULT mode is not supported");
    }
    virtual void setUltMode(UltMode /*mode*/) {
        throw SonyException(SonyErrorCode::Unsupported, "ULT mode is not supported");
    }
    virtual void syncEqualizerState(const EqualizerState& /*state*/) {}

    virtual int getExtraBassLevel() {
        throw SonyException(SonyErrorCode::Unsupported, "Dedicated Extra Bass control is not supported");
    }
    virtual void setExtraBassLevel(int /*level*/) {
        throw SonyException(SonyErrorCode::Unsupported, "Dedicated Extra Bass control is not supported");
    }

    virtual bool getMultipoint() {
        throw SonyException(SonyErrorCode::Unsupported, "Multipoint is not supported");
    }
    virtual void setMultipoint(bool /*enabled*/) {
        throw SonyException(SonyErrorCode::Unsupported, "Multipoint is not supported");
    }
    [[nodiscard]] virtual std::optional<uint8_t> multipointSettingSlot() const noexcept {
        return std::nullopt;
    }
    virtual ConnectionPriority getConnectionPriority() {
        throw SonyException(SonyErrorCode::Unsupported, "Connection priority is not supported");
    }
    virtual void setConnectionPriority(ConnectionPriority /*priority*/) {
        throw SonyException(SonyErrorCode::Unsupported, "Connection priority is not supported");
    }
    virtual std::string getDseeType() {
        return "DSEE";
    }
    virtual std::optional<bool> getDseeActive() {
        return std::nullopt;
    }
    virtual void confirmFixedMessageAlert(uint8_t /*messageType*/) {}
};

} // namespace sony::protocol
