#include "sony/protocol/ProtocolV2.h"
#include "ProtocolHelpers.h"
#include "NoiseControlCodec.h"
#include <algorithm>
#include <cctype>

namespace sony::protocol {

using detail::clampEqValue;
using detail::clampEqValueRaw;
using detail::codecName;

namespace {

// Auto-power-off codes: 0=Off, 1=5min, 2=30min, 3=1h, 4=3h, 5=when-taken-off
const std::pair<uint8_t, uint8_t> APO_CODES[] = {
    { 0x11, 0x00 }, { 0x00, 0x00 }, { 0x01, 0x01 }, { 0x02, 0x02 }, { 0x03, 0x03 }, { 0x10, 0x00 }
};

int apoIndexFromCode(uint8_t c0, uint8_t c1) {
    for (int i = 0; i < 6; i++) {
        if (APO_CODES[i].first == c0 && APO_CODES[i].second == c1) {
            return i;
        }
    }
    return 0;
}

} // namespace

ProtocolV2::ProtocolV2(SonyProtocolSession& session, bool tenBandEqualizer, NoiseControlLayout noiseControlLayout,
                       bool detailedBattery, bool ultModeSupported)
    : _session(session), _tenBandEqualizer(tenBandEqualizer),
      _noiseControlLayout(noiseControlLayout), _detailedBattery(detailedBattery),
      _ultModeSupported(ultModeSupported) {}

void ProtocolV2::initDevice() {
    // V2 handshake init: 0x00 0x00 -> RET 0x01
    try {
        _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x00, 0x00} },
            0x01,
            -1,
            std::chrono::milliseconds(1000)
        );
    } catch (const SonyException&) {}

    // Enable fixed-message alerts (e.g. Multipoint / Connection Priority confirmations)
    // so settings changes that prompt for headset confirmation do not stall.
    try {
        _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = {0x94, 0x00, 0x01} });
    } catch (const SonyException&) {}
}

BatteryState ProtocolV2::getBattery() {
    // V2 battery request uses opcode 0x22
    BatteryState state;

    // 1. Single battery (over-ear / main): GET 22 00 -> RET 23 00 <level> <charging>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x22, 0x00} },
            0x23,
            0x00,
            std::chrono::milliseconds(1000)
        );
        if (resp.payload.size() >= 4) {
            const int level = static_cast<int>(resp.payload[2]);
            state.main = (level <= 100) ? std::optional<int>(level) : std::nullopt;
            state.charging = (resp.payload[3] == 1);
            if (!_detailedBattery) return state;
        }
    } catch (const SonyException&) {}

    // 2. Dual L/R battery for TWS earbuds: GET 22 09 -> RET 23 09 <Llvl> <Lchg> <Rlvl> <Rchg>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x22, 0x09} },
            0x23,
            0x09,
            std::chrono::milliseconds(1000)
        );
        if (resp.payload.size() >= 6) {
            const int left = static_cast<int>(resp.payload[2]);
            const int right = static_cast<int>(resp.payload[4]);
            state.left = (left <= 100) ? std::optional<int>(left) : std::nullopt;
            state.right = (right <= 100) ? std::optional<int>(right) : std::nullopt;
            if (state.left && state.right) {
                state.main = std::min(*state.left, *state.right);
            } else if (state.left) {
                state.main = *state.left;
            } else if (state.right) {
                state.main = *state.right;
            }
            state.charging = (resp.payload[3] == 1 || resp.payload[5] == 1);
        }
    } catch (const SonyException&) {}

    // 3. Case battery for TWS earbuds: GET 22 0a -> RET 23 0a <level> <chg>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x22, 0x0a} },
            0x23,
            0x0a,
            std::chrono::milliseconds(1000)
        );
        if (resp.payload.size() >= 4) {
            const int level = static_cast<int>(resp.payload[2]);
            state.caseBattery = (level <= 100) ? std::optional<int>(level) : std::nullopt;
        }
    } catch (const SonyException&) {}

    return state;
}

SonyFrame ProtocolV2::_queryNoiseControl() {
    const auto inquired = static_cast<uint8_t>(_noiseControlLayout);
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x66, inquired} },
        0x67, inquired, std::chrono::milliseconds(1500));
    if (!detail::decodeNoiseControl(resp.payload))
        throw SonyException(SonyErrorCode::InvalidResponse, "Malformed noise-control response");
    return resp;
}

NoiseControlState ProtocolV2::getNoiseControl() {
    return *detail::decodeNoiseControl(_queryNoiseControl().payload);
}

void ProtocolV2::setNoiseControl(const NoiseControlState& state) {
    uint8_t effect = (state.mode == NoiseControlMode::Off) ? 0 : 1;
    uint8_t settingType = (state.mode == NoiseControlMode::Ambient) ? 1 : 0;
    uint8_t voice = state.focusOnVoice ? 1 : 0;
    uint8_t level = static_cast<uint8_t>(state.ambientLevel > 0 ? state.ambientLevel : 1);

    std::vector<uint8_t> payload = {
        0x68,
        0x17,
        0x01,
        effect,
        settingType,
        voice,
        level
    };

    if (_noiseControlLayout == NoiseControlLayout::Wf1000Xm4) {
        // Read before writing: byte 5 is the headset's wind setting. Preserve
        // it exactly, including non-default values; never invent one on failure.
        const auto current = _queryNoiseControl();
        payload[1] = 0x15;
        payload.insert(payload.begin() + 5, current.payload[5]);
    }
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

EqualizerState ProtocolV2::_queryUltEqualizer() {
    // ULT WEAR (WH-ULT900N): GET 56 03 -> RET 57 03 <preset> <ult_mode> 06 <bass+10> <b1..b5 +10>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x56, 0x03} },
        0x57,
        0x03,
        std::chrono::milliseconds(2000)
    );
    if (resp.payload.size() < 5 || resp.payload[1] != 0x03 || resp.payload[3] > 2) {
        throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete ULT equalizer response");
    }
    const size_t count = resp.payload[4];
    if (count < 1 || resp.payload.size() < 5 + count) {
        throw SonyException(SonyErrorCode::InvalidResponse, "Truncated ULT equalizer response");
    }

    EqualizerState state;
    state.preset = static_cast<int>(resp.payload[2]);
    state.ultMode = ultModeFromByte(resp.payload[3]);
    state.clearBass = static_cast<int>(resp.payload[5]) - 10;
    state.bands.assign(count - 1, 0);
    for (size_t i = 0; i + 1 < count; ++i) {
        state.bands[i] = static_cast<int>(resp.payload[6 + i]) - 10;
    }

    std::lock_guard lock(_mutex);
    _lastEqPreset = state.preset;
    _lastUltMode = state.ultMode;
    _lastClearBass = state.clearBass;
    if (!state.bands.empty()) {
        _lastEqBands = state.bands;
    }
    return state;
}

void ProtocolV2::_sendUltEqualizer(int preset, UltMode ultMode, int clearBass,
                                   const std::vector<int>& bands, bool sendBands) {
    // ULT WEAR:
    // - Built-in presets (and ULT switch on a built-in preset): 58 03 <preset> <ult_mode> 00
    // - Custom EQ (0xa0/0xa1/0xa2): 58 03 <preset> <ult_mode> 06 <bass+10> <b1..b5 +10>
    if (!sendBands) {
        std::vector<uint8_t> payload = {
            0x58,
            0x03,
            static_cast<uint8_t>(preset),
            static_cast<uint8_t>(ultMode),
            0x00
        };
        _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
        return;
    }

    std::vector<uint8_t> payload = {
        0x58,
        0x03,
        static_cast<uint8_t>(preset),
        static_cast<uint8_t>(ultMode),
        0x06,
        clampEqValue(clearBass)
    };
    for (size_t i = 0; i < 5; ++i) {
        const int val = (i < bands.size()) ? bands[i] : 0;
        payload.push_back(clampEqValue(val));
    }
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

EqualizerState ProtocolV2::getEqualizer() {
    if (_ultModeSupported) {
        return _queryUltEqualizer();
    }

    // Legacy: GET 56 00 -> RET 57 00 <preset> 06 <bass+10> <b1..b5 +10>
    // 10-band (e.g. WH-1000XM6): GET 56 04 -> RET 57 04 <preset> 0a <b1..b10>,
    // no separate Clear Bass slot. Reverse-engineered from a Sound Connect
    // btsnoop capture -- see issue #10.
    const uint8_t inquired = _tenBandEqualizer ? 0x04 : 0x00;
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x56, inquired} },
        0x57,
        static_cast<int>(inquired),
        std::chrono::milliseconds(1000)
    );

    if (resp.payload.size() < 4 || resp.payload[1] != inquired)
        throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete equalizer response");
    EqualizerState state;
    state.preset = static_cast<int>(resp.payload[2]);
    {
        std::lock_guard lock(_mutex);
        state.ultMode = _lastUltMode;
    }
    const size_t count = resp.payload[3];
    if (resp.payload.size() < 4 + count)
        throw SonyException(SonyErrorCode::InvalidResponse, "Truncated equalizer response");
    if (_tenBandEqualizer) {
        // <preset> 0a <b1..b10>, raw units, no bias.
        state.clearBass = 0;
        state.bands.assign(count, 0);
        for (size_t i = 0; i < count; ++i) {
            state.bands[i] = static_cast<int>(resp.payload[4 + i]);
        }
    } else if (count >= 1) {
        // <preset> 06 <bass+10> <b1..b5 +10>
        state.clearBass = static_cast<int>(resp.payload[4]) - 10;
        state.bands.assign(count - 1, 0);
        for (size_t i = 0; i + 1 < count; ++i) {
            state.bands[i] = static_cast<int>(resp.payload[5 + i]) - 10;
        }
        std::lock_guard lock(_mutex);
        _lastEqPreset = state.preset;
        _lastClearBass = state.clearBass;
        if (!state.bands.empty()) {
            _lastEqBands = state.bands;
        }
    }
    return state;
}

void ProtocolV2::setEqualizerPreset(int preset) {
    if (_ultModeSupported) {
        UltMode ultMode = UltMode::Off;
        int clearBass = 0;
        std::vector<int> bands;
        {
            std::lock_guard lock(_mutex);
            _lastEqPreset = preset;
            ultMode = _lastUltMode;
            clearBass = _lastClearBass;
            bands = _lastEqBands;
        }
        _sendUltEqualizer(preset, ultMode, clearBass, bands, /*sendBands=*/false);
        return;
    }

    // SET preset: 58 <inquired> <preset> 00 -- same shape on both layouts,
    // only the inquired-type byte differs.
    std::vector<uint8_t> payload = {
        0x58,
        static_cast<uint8_t>(_tenBandEqualizer ? 0x04 : 0x00),
        static_cast<uint8_t>(preset),
        0x00
    };
    {
        std::lock_guard lock(_mutex);
        _lastEqPreset = preset;
    }
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

void ProtocolV2::setEqualizerCustom(int clearBass, const std::vector<int>& bands) {
    if (_ultModeSupported) {
        UltMode ultMode = UltMode::Off;
        {
            std::lock_guard lock(_mutex);
            _lastEqPreset = 0xa0;
            _lastClearBass = clearBass;
            _lastEqBands = bands;
            ultMode = _lastUltMode;
        }
        _sendUltEqualizer(0xa0, ultMode, clearBass, bands, /*sendBands=*/true);
        return;
    }

    if (_tenBandEqualizer) {
        // SET custom: 58 04 A0 <bands.size()> <b1..bN>, raw units, no bias,
        // no separate Clear Bass slot (clearBass is ignored).
        std::vector<uint8_t> payload = {
            0x58,
            0x04,
            0xa0,
            static_cast<uint8_t>(bands.size())
        };
        for (int b : bands) {
            payload.push_back(clampEqValueRaw(b));
        }
        _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
        return;
    }
    // SET custom: 58 00 A0 <1+bands.size()> <clearBass+10> <b1..bN +10>
    {
        std::lock_guard lock(_mutex);
        _lastEqPreset = 0xa0;
        _lastClearBass = clearBass;
        _lastEqBands = bands;
    }
    std::vector<uint8_t> payload = {
        0x58,
        0x00,
        0xa0,
        static_cast<uint8_t>(1 + bands.size()),
        clampEqValue(clearBass)
    };
    for (int b : bands) {
        payload.push_back(clampEqValue(b));
    }
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

bool ProtocolV2::getDsee() {
    // GET: e6 01 -> RET: e7 01 <enabled 0/1>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0xe6, 0x01} },
        0xe7,
        0x01,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() >= 3) {
        return resp.payload[2] != 0;
    }
    throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete Dsee response");
}

void ProtocolV2::setDsee(bool enabled) {
    // SET: e8 01 <enabled 0/1>
    std::vector<uint8_t> payload = {
        0xe8,
        0x01,
        static_cast<uint8_t>(enabled ? 0x01 : 0x00)
    };
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

std::string ProtocolV2::getFirmwareVersion() {
    // GET: 04 02 -> RET: 05 02 <ascii version...>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x04, 0x02} },
        0x05,
        -1,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() > 3) {
        return std::string(resp.payload.begin() + 3, resp.payload.end());
    }
    return "";
}

std::string ProtocolV2::getCodec() {
    // GET: 12 02 -> RET: 13 02 <codec>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x12, 0x02} },
        0x13,
        -1,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() >= 3) {
        return codecName(resp.payload[2]);
    }
    return "";
}

DeviceModelInfo ProtocolV2::getDeviceModelInfo() {
    DeviceModelInfo info;
    try {
        // COMMON_GET_DEVICE_INFO ModelName: 04 01 -> 05 01 <len> <ascii...>
        auto modelResp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x04, 0x01} },
            0x05,
            0x01,
            std::chrono::milliseconds(600));
        if (modelResp.payload.size() > 3) {
            const size_t avail = modelResp.payload.size() - 3;
            const size_t declared = static_cast<size_t>(modelResp.payload[2]);
            const size_t len = (declared > 0 && declared <= avail) ? declared : avail;
            info.modelName.assign(
                reinterpret_cast<const char*>(modelResp.payload.data() + 3),
                len);
            while (!info.modelName.empty() &&
                   (info.modelName.back() == '\0' || info.modelName.back() == ' ')) {
                info.modelName.pop_back();
            }
        }
    } catch (const SonyException&) {
    }

    try {
        // COMMON_GET_DEVICE_INFO SeriesAndColor: 04 03 -> 05 03 <series> <color>
        auto colorResp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x04, 0x03} },
            0x05,
            0x03,
            std::chrono::milliseconds(600));
        if (colorResp.payload.size() >= 4) {
            info.series = colorResp.payload[2];
            info.color = deviceColorFromByte(colorResp.payload[3]);
        }
    } catch (const SonyException&) {
    }
    return info;
}

int ProtocolV2::getAutoPowerOff() {
    // GET: 26 05 -> RET: 27 05 <c0> <c1>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0x26, 0x05} },
        0x27,
        -1,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() >= 4) {
        return apoIndexFromCode(resp.payload[2], resp.payload[3]);
    }
    throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete AutoPowerOff response");
}

void ProtocolV2::setAutoPowerOff(int index) {
    if (index < 0 || index >= 6) {
        return;
    }
    // SET: 28 05 <c0> <c1>
    std::vector<uint8_t> payload = {
        0x28,
        0x05,
        APO_CODES[index].first,
        APO_CODES[index].second
    };
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

bool ProtocolV2::getSpeakToChat() {
    // GET: f6 0c -> RET: f7 0c <inverted_enabled>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0xf6, 0x0c} },
        0xf7,
        0x0c,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() >= 3) {
        return resp.payload[2] == 0;
    }
    throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete SpeakToChat response");
}

void ProtocolV2::setSpeakToChat(bool enabled) {
    // SET: f8 0c <inverted_enabled> 01
    std::vector<uint8_t> payload = {
        0xf8,
        0x0c,
        static_cast<uint8_t>(enabled ? 0x00 : 0x01),
        0x01
    };
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

bool ProtocolV2::getAdaptiveVolume() {
    // GET: f6 0a -> RET: f7 0a <inverted_enabled>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0xf6, 0x0a} },
        0xf7,
        0x0a,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() >= 3) {
        return resp.payload[2] == 0;
    }
    throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete AdaptiveVolume response");
}

void ProtocolV2::setAdaptiveVolume(bool enabled) {
    // SET: f8 0a <inverted_enabled>
    std::vector<uint8_t> payload = {
        0xf8,
        0x0a,
        static_cast<uint8_t>(enabled ? 0x00 : 0x01)
    };
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

WearingState ProtocolV2::getWearingState() {
    // Table 2 WEARING_STATUS_CHECKER: GET f2 00 -> RET f3 00 <code>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdrNo2, .payload = {0xf2, 0x00} },
        0xf3,
        0x00,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() < 3 || resp.payload[1] != 0x00) {
        throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete WearingState response");
    }
    switch (resp.payload[2]) {
        case 0x00: return WearingState::Worn;
        case 0x02: return WearingState::LeftOff;
        case 0x03: return WearingState::RightOff;
        case 0x04: return WearingState::OffHead;
        default: return WearingState::Unknown;
    }
}

bool ProtocolV2::getPauseWhenTakenOff() {
    // Table 1 CONTROL_BY_WEARING: GET f6 01 -> RET f7 01 <inverted_enabled>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0xf6, 0x01} },
        0xf7,
        0x01,
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() < 3 || resp.payload[1] != 0x01) {
        throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete PauseWhenTakenOff response");
    }
    return resp.payload[2] == 0x00;
}

void ProtocolV2::setPauseWhenTakenOff(bool enabled) {
    // Table 1 CONTROL_BY_WEARING: SET f8 01 <0x00|0x01> (inverted)
    _session.send(SonyFrame{
        .type = DataType::DataMdr,
        .payload = {0xf8, 0x01, static_cast<uint8_t>(enabled ? 0x00 : 0x01)}
    });
}

UltMode ProtocolV2::getUltMode() {
    if (!_ultModeSupported) {
        throw SonyException(SonyErrorCode::Unsupported, "ULT mode is not supported");
    }
    return _queryUltEqualizer().ultMode;
}

void ProtocolV2::setUltMode(UltMode mode) {
    if (!_ultModeSupported) {
        throw SonyException(SonyErrorCode::Unsupported, "ULT mode is not supported");
    }
    int preset = 0;
    int clearBass = 0;
    std::vector<int> bands;
    {
        std::lock_guard lock(_mutex);
        _lastUltMode = mode;
        preset = _lastEqPreset;
        clearBass = _lastClearBass;
        bands = _lastEqBands;
    }
    const bool isCustomSlot = (preset == 0xa0 || preset == 0xa1 || preset == 0xa2);
    _sendUltEqualizer(preset, mode, clearBass, bands, isCustomSlot);
}

std::optional<uint8_t> ProtocolV2::_findMultipointSlot() {
    {
        std::lock_guard lock(_mutex);
        if (_multipointSlotProbed) {
            return _multipointGsSlot;
        }
    }

    constexpr uint8_t slots[] = {0xd1, 0xd2, 0xd3, 0xd4};
    std::optional<uint8_t> matched;
    for (uint8_t slot : slots) {
        try {
            // GENERAL_SETTING_GET_CAPABILITY (0xD0) with English display language (0x01)
            auto resp = _session.sendAndAwaitResponse(
                SonyFrame{ .type = DataType::DataMdr, .payload = {0xd0, slot, 0x01} },
                0xd1,
                static_cast<int>(slot),
                std::chrono::milliseconds(500)
            );
            // GsRetCapabilityBoolean: [0]=0xD1, [1]=slot, [2]=settingType(0x00 BOOLEAN),
            // [3]=stringFormat, [4]=subjectLen, [5..5+len)=subject
            if (resp.payload.size() >= 5 && resp.payload[1] == slot && resp.payload[2] == 0x00) {
                const size_t subjLen = resp.payload[4];
                if (resp.payload.size() >= 5 + subjLen) {
                    std::string upperSubject;
                    upperSubject.reserve(subjLen);
                    for (size_t i = 0; i < subjLen; ++i) {
                        upperSubject.push_back(static_cast<char>(
                            std::toupper(static_cast<unsigned char>(resp.payload[5 + i]))));
                    }
                    if (upperSubject.find("MULTIPOINT") != std::string::npos ||
                        upperSubject.find("2 DEVICES") != std::string::npos) {
                        matched = slot;
                        break;
                    }
                }
            }
        } catch (const SonyException&) {
            // Try next general setting slot
        }
    }

    std::lock_guard lock(_mutex);
    _multipointGsSlot = matched;
    _multipointSlotProbed = true;
    return _multipointGsSlot;
}

std::optional<uint8_t> ProtocolV2::multipointSettingSlot() const noexcept {
    // Unlocked atomic read isn't needed because mutex is non-mutable only on non-const;
    // const_cast on internal cache mutex or safe read:
    return const_cast<ProtocolV2*>(this)->_findMultipointSlot();
}

bool ProtocolV2::getMultipoint() {
    const auto slot = _findMultipointSlot();
    if (!slot) {
        throw SonyException(SonyErrorCode::Unsupported, "Multipoint general setting not found");
    }
    // Table 1 GENERAL_SETTING_GET_PARAM (0xD6): RET 0xD7 <slot> <0x00 BOOLEAN> <GsSettingValue: 0x00=ON, 0x01=OFF>
    auto resp = _session.sendAndAwaitResponse(
        SonyFrame{ .type = DataType::DataMdr, .payload = {0xd6, *slot} },
        0xd7,
        static_cast<int>(*slot),
        std::chrono::milliseconds(1000)
    );
    if (resp.payload.size() < 4 || resp.payload[1] != *slot || resp.payload[2] != 0x00) {
        throw SonyException(SonyErrorCode::InvalidResponse, "Incomplete Multipoint response");
    }
    return resp.payload[3] == 0x00;
}

void ProtocolV2::setMultipoint(bool enabled) {
    const auto slot = _findMultipointSlot();
    if (!slot) {
        throw SonyException(SonyErrorCode::Unsupported, "Multipoint general setting not found");
    }
    // Table 1 GENERAL_SETTING_SET_PARAM (0xD8): <slot> <0x00 BOOLEAN> <GsSettingValue: 0x00=ON, 0x01=OFF>
    _session.send(SonyFrame{
        .type = DataType::DataMdr,
        .payload = {0xd8, *slot, 0x00, static_cast<uint8_t>(enabled ? 0x00 : 0x01)}
    });
}

ConnectionPriority ProtocolV2::getConnectionPriority() {
    // Table 1 CONNECTION_MODE: probe 0x00, 0x02 (with LDAC status), 0x05 (Classic/LE Audio)
    constexpr uint8_t subtypes[] = {0x00, 0x02, 0x05};
    for (uint8_t subtype : subtypes) {
        try {
            auto resp = _session.sendAndAwaitResponse(
                SonyFrame{ .type = DataType::DataMdr, .payload = {0xe6, subtype} },
                0xe7,
                static_cast<int>(subtype),
                std::chrono::milliseconds(700)
            );
            if (resp.payload.size() >= 3 && resp.payload[1] == subtype) {
                {
                    std::lock_guard lock(_mutex);
                    _connectionModeSubtype = subtype;
                }
                if (resp.payload[2] == 0x00) {
                    return ConnectionPriority::SoundQuality;
                }
                if (resp.payload[2] == 0x01) {
                    return ConnectionPriority::StableConnection;
                }
                return ConnectionPriority::Unknown;
            }
        } catch (const SonyException&) {
            // Try next subtype
        }
    }
    throw SonyException(SonyErrorCode::Unsupported, "Connection priority is not supported");
}

void ProtocolV2::setConnectionPriority(ConnectionPriority priority) {
    if (priority == ConnectionPriority::Unknown) {
        return;
    }
    uint8_t subtype = 0x00;
    {
        std::lock_guard lock(_mutex);
        subtype = _connectionModeSubtype;
    }
    const uint8_t value = (priority == ConnectionPriority::StableConnection) ? 0x01 : 0x00;
    std::vector<uint8_t> payload = {0xe8, subtype, value};
    if (subtype == 0x05) {
        payload.push_back(0x00);
    }
    _session.send(SonyFrame{ .type = DataType::DataMdr, .payload = std::move(payload) });
}

std::string ProtocolV2::getDseeType() {
    // AUDIO_GET_CAPABILITY UPSCALING: e0 01 -> e1 01 <upscalingType>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0xe0, 0x01} },
            0xe1,
            0x01,
            std::chrono::milliseconds(700)
        );
        if (resp.payload.size() >= 3 && resp.payload[1] == 0x01) {
            switch (resp.payload[2]) {
                case 0x00: return "DSEE HX";
                case 0x01: return "DSEE";
                case 0x02: return "DSEE Extreme";
                case 0x03: return "DSEE Ultimate";
                default: break;
            }
        }
    } catch (const SonyException&) {}
    return "DSEE";
}

std::optional<bool> ProtocolV2::getDseeActive() {
    // Primary: COMMON_GET_STATUS UPSCALING_EFFECT (0x12 0x03) -> 0x13 0x03 <effectType> <effectStatus: 0=OFF, 1=VALID, 2=INVALID>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0x12, 0x03} },
            0x13,
            0x03,
            std::chrono::milliseconds(600)
        );
        if (resp.payload.size() >= 4 && resp.payload[1] == 0x03) {
            return resp.payload[3] == 0x01;
        }
    } catch (const SonyException&) {}

    // Fallback: AUDIO_GET_STATUS UPSCALING (0xE2 0x01) -> 0xE3 0x01 <EnableDisable: 0=DISABLE, 1=ENABLE>
    try {
        auto resp = _session.sendAndAwaitResponse(
            SonyFrame{ .type = DataType::DataMdr, .payload = {0xe2, 0x01} },
            0xe3,
            0x01,
            std::chrono::milliseconds(600)
        );
        if (resp.payload.size() >= 3 && resp.payload[1] == 0x01) {
            return resp.payload[2] == 0x01;
        }
    } catch (const SonyException&) {}

    return std::nullopt;
}

void ProtocolV2::confirmFixedMessageAlert(uint8_t messageType) {
    _session.send(SonyFrame{
        .type = DataType::DataMdr,
        .payload = {0x98, 0x00, messageType, 0x01}
    });
}

void ProtocolV2::syncEqualizerState(const EqualizerState& state) {
    std::lock_guard lock(_mutex);
    _lastEqPreset = state.preset;
    _lastClearBass = state.clearBass;
    if (!state.bands.empty()) {
        _lastEqBands = state.bands;
    }
    if (_ultModeSupported) {
        _lastUltMode = state.ultMode;
    }
}

} // namespace sony::protocol
