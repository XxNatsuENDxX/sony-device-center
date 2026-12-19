#include "sony/core/SonyDevice.h"
#include "sony/protocol/DeviceProfileRegistry.h"
#include "sony/protocol/EqualizerPresets.h"
#include "sony/protocol/ProtocolV1.h"
#include "sony/protocol/ProtocolV2.h"
#include "sony/transport/Logger.h"

#include <algorithm>

namespace sony::core {

namespace {

void syncExtraBassFromEqualizer(const protocol::EqualizerState& eq, protocol::DeviceState& state) noexcept {
    const bool presetBass = (eq.preset == static_cast<int>(protocol::EqualizerPreset::BassBoost));
    state.extraBassLevel = eq.clearBass;
    state.extraBass = presetBass || (eq.clearBass > 0);
}

} // namespace

SonyDevice::SonyDevice(
    std::shared_ptr<transport::ITransport> transport,
    SonyProtocolVersion version)
    : _transport(std::move(transport)), _version(version) {
    auto defaultProf = protocol::DeviceProfileRegistry::getProfile(protocol::SonyModel::Unknown);
    _profile = defaultProf.value_or(protocol::DeviceProfile{});
    _capabilities = _profile.capabilities;
    _name = std::string(to_string(_profile.model));
}

SonyDevice::~SonyDevice() {
    disconnect();
}

void SonyDevice::connect(const transport::DeviceAddress& address, std::string_view deviceName) {
    if (!_transport) {
        throw SonyException(SonyErrorCode::TransportFailure, "No transport configured");
    }

    if (isConnected()) {
        disconnect();
    }

    // Resolve the generation on every connect, including when no name is
    // supplied. An unknown name yields the V1 fallback profile, which is the
    // safe direction: opcode 0x22 requests the battery on V2 but means POWER
    // OFF on V1, so a V1 device driven as V2 switches itself off. Carrying a
    // stale V2 version over from a previously connected device would do the
    // same, which is why this no longer runs only for a non-empty name.
    _profile = protocol::DeviceProfileRegistry::getProfileForDevice(deviceName);
    _capabilities = _profile.capabilities;
    _version = _profile.protocol;
    _name = deviceName.empty() ? std::string(to_string(_profile.model))
                               : std::string(deviceName);

    // Tear the previous session down *before* opening the new connection.
    // ~SonyProtocolSession disconnects the transport, and assigning over the
    // unique_ptr in _setupSession() destroys the old session only after the new
    // one exists — which would drop the link that was just established. This is
    // what makes reconnecting, or switching to a second device, work at all.
    _stopAlertWorker();
    _protocol.reset();
    _session.reset();

    {
        std::lock_guard lock(_stateMutex);
        _state = {}; _refreshStep = 0;
        _deviceInfoQueried = false;
        _lastUltWriteTime = {};
        _lastEqWriteTime = {};
        _alertConfirmDeadlineMs.store(0);
        const auto& c = _capabilities;
        for (const auto& [name, supported] : std::initializer_list<std::pair<std::string, bool>>{
            {"battery",c.battery},{"noiseControl",c.noiseCancelling || c.ambientSound},
            {"equalizer",c.equalizer},{"ultMode",c.ultMode},{"extraBass",c.extraBass},
            {"dsee",c.dsee},{"codec",c.codecInfo},{"firmware",c.firmwareInfo},
            {"speakToChat",c.speakToChat},{"adaptiveVolume",c.adaptiveVolume},{"autoPowerOff",c.autoPowerOff},
            {"wearingStatus", c.wearSensor && _version == SonyProtocolVersion::V2},
            {"pauseWhenTakenOff", c.wearSensor},
            {"multipoint", c.multipoint && _version == SonyProtocolVersion::V2},
            {"connectionPriority", c.connectionPriority && _version == SonyProtocolVersion::V2}})
            _state.features[name].availability = supported ? "unknown" : "unsupported";
    }
    _transport->connect(address);
    _setupSession();

    if (_protocol) {
        try {
            _protocol->initDevice();
        } catch (const SonyException& ex) {
            Logger::warn(LogCategory::Device, "Device init handshake failed: " + std::string(ex.what()));
        }
    }

    refreshAll();

    _dispatcher.dispatch(protocol::ConnectionChanged{
        .connected = true,
        .deviceAddress = address.str()
    });
}

void SonyDevice::disconnect() noexcept {
    if (_session) {
        _session->disconnect();
    }
    _stopAlertWorker();
    if (_transport && _transport->isConnected()) {
        _transport->disconnect();
    }
    {
        std::lock_guard lock(_stateMutex);
        for (auto& [name, status] : _state.features)
            if (status.availability == "valid") status.availability = "stale";
    }
    _dispatcher.dispatch(protocol::ConnectionChanged{
        .connected = false,
        .deviceAddress = ""
    });
}

bool SonyDevice::isConnected() const noexcept {
    return _session && _session->isConnected();
}

SonyProtocolVersion SonyDevice::protocolVersion() const noexcept {
    return _version;
}

const std::string& SonyDevice::name() const noexcept {
    return _name;
}

const protocol::DeviceProfile& SonyDevice::profile() const noexcept {
    return _profile;
}

const protocol::DeviceCapabilities& SonyDevice::capabilities() const noexcept {
    return _capabilities;
}

protocol::DeviceState SonyDevice::state() const {
    std::lock_guard lock(_stateMutex);
    return _state;
}

protocol::DeviceStateSnapshot SonyDevice::snapshot() const {
    std::lock_guard lock(_stateMutex);
    return std::make_shared<const protocol::DeviceState>(_state);
}

protocol::DeviceEventDispatcher& SonyDevice::events() noexcept {
    return _dispatcher;
}

void SonyDevice::_setupSession() {
    _session = std::make_unique<protocol::SonyProtocolSession>(_transport.get());
    if (_version == SonyProtocolVersion::V1) {
        _protocol = std::make_unique<protocol::ProtocolV1>(*_session);
    } else {
        _protocol = std::make_unique<protocol::ProtocolV2>(*_session, _capabilities.tenBandEqualizer,
                                                           _capabilities.noiseControlLayout,
            _capabilities.dualBattery,
            _capabilities.ultMode);
    }

    _dispatcher.setFixedMessageAlertHandler([this](uint8_t messageType, uint8_t actionType) {
        Logger::info(LogCategory::Device,
            "Received fixed-message alert type=" + std::to_string(messageType) +
            " actionType=" + std::to_string(actionType));
        // Auto-confirm disconnect/reconnect alerts triggered right after a user
        // changed Multipoint or Connection Priority (0x00, 0x06, 0x07).
        if (messageType != 0x00 && messageType != 0x06 && messageType != 0x07) {
            return;
        }
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (nowMs > _alertConfirmDeadlineMs.load()) {
            return;
        }
        {
            std::lock_guard lock(_alertMtx);
            _alertQueue.push_back(messageType);
        }
        _alertCv.notify_one();
    });

    _startAlertWorker();

    _session->onNotification([this](const protocol::SonyFrame& frame) {
        _onNotification(frame);
    });

    _session->start();
}

void SonyDevice::_startAlertWorker() {
    _stopAlertWorker();
    {
        std::lock_guard lock(_alertMtx);
        _stopAlert = false;
        _alertQueue.clear();
    }
    _alertWorker = std::thread([this]() {
        while (true) {
            uint8_t msg = 0;
            {
                std::unique_lock lock(_alertMtx);
                _alertCv.wait(lock, [this]() { return _stopAlert || !_alertQueue.empty(); });
                if (_stopAlert && _alertQueue.empty()) {
                    return;
                }
                msg = _alertQueue.front();
                _alertQueue.pop_front();
            }
            if (_protocol && isConnected()) {
                try {
                    _protocol->confirmFixedMessageAlert(msg);
                } catch (const SonyException& ex) {
                    Logger::debug(LogCategory::Device, "Alert confirmation failed: " + std::string(ex.what()));
                }
            }
        }
    });
}

void SonyDevice::_stopAlertWorker() noexcept {
    {
        std::lock_guard lock(_alertMtx);
        _stopAlert = true;
    }
    _alertCv.notify_all();
    if (_alertWorker.joinable()) {
        if (std::this_thread::get_id() != _alertWorker.get_id()) {
            _alertWorker.join();
        }
    }
}

void SonyDevice::_onNotification(const protocol::SonyFrame& frame) {
    protocol::DeviceStateSnapshot updated;
    protocol::EqualizerState eqCopy;
    bool syncProtocolEq = false;
    std::string feature;
    {
        std::lock_guard lock(_stateMutex);
        const bool isV1 = (_version == SonyProtocolVersion::V1);
        if (!_dispatcher.parseNotification(frame, _state, false, isV1)) return;
        if (frame.payload.empty()) return;
        const auto opcode = frame.payload[0];
        if (opcode == 0x99) {
            return;
        }
        if (frame.type == protocol::DataType::DataMdrNo2) {
            feature = "wearingStatus";
        } else if (opcode == 0x23 || opcode == 0x25 || (isV1 && (opcode == 0x11 || opcode == 0x13))) {
            feature = "battery";
        } else if (opcode == 0x13 || opcode == 0x15) {
            feature = (frame.payload.size() >= 2 && frame.payload[1] == 0x02) ? "codec" : "dsee";
        } else if (opcode == 0x67 || opcode == 0x69) {
            feature = "noiseControl";
        } else if (opcode == 0xd7 || opcode == 0xd9) {
            feature = "multipoint";
        } else if (opcode == 0xe3 || opcode == 0xe5) {
            feature = "dsee";
        } else if (opcode == 0xe7 || opcode == 0xe9) {
            if (frame.payload.size() >= 2 && frame.payload[1] == 0x01) {
                feature = "dsee";
            } else {
                feature = "connectionPriority";
            }
        } else if (opcode == 0xf7 || opcode == 0xf9) {
            feature = "pauseWhenTakenOff";
        } else if ((opcode == 0x57 || opcode == 0x59) && frame.payload.size() >= 2 && frame.payload[1] == 0x02) {
            feature = "extraBass";
        } else {
            feature = "equalizer";
            eqCopy = _state.equalizer;
            syncProtocolEq = true;
            if (_capabilities.ultMode && frame.payload.size() >= 2 && frame.payload[1] == 0x03) {
                _markSuccess("ultMode");
            }
            if (_capabilities.extraBass && !_capabilities.dedicatedEbb) {
                syncExtraBassFromEqualizer(_state.equalizer, _state);
                _markSuccess("extraBass");
            }
        }
        _markSuccess(feature);
        updated = std::make_shared<const protocol::DeviceState>(_state);
    }
    if (syncProtocolEq && _protocol) {
        _protocol->syncEqualizerState(eqCopy);
    }
    if (feature == "battery") _dispatcher.dispatch(protocol::BatteryChanged{updated->battery});
    if (feature == "noiseControl") _dispatcher.dispatch(protocol::NoiseControlChanged{updated->noiseControl});
    if (feature == "equalizer") _dispatcher.dispatch(protocol::EqualizerChanged{updated->equalizer});
    if (feature == "wearingStatus") _dispatcher.dispatch(protocol::WearingStateChanged{updated->wearingState});
    _dispatcher.dispatch(protocol::DeviceStateChanged{updated});
}

void SonyDevice::refreshAll() {
    refreshBattery();
    refreshCodec();
    refreshNoiseControl();
    refreshEqualizer();
    refreshExtraBass();
    refreshDsee();
    refreshMultipoint();
    refreshConnectionPriority();
}

void SonyDevice::refreshCodec() {
    if (!_protocol || !_capabilities.codecInfo) return;
    try {
        auto value = _protocol->getCodec();
        if (value.empty()) {
            throw SonyException(SonyErrorCode::InvalidResponse, "Codec not reported");
        }
        {
            std::lock_guard lock(_stateMutex);
            _state.codec = std::move(value);
            _markSuccess("codec");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("codec", ex);
        Logger::debug(LogCategory::Device, "refreshCodec error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshBattery() {
    if (!_protocol) return;
    if (!_capabilities.battery) return;
    try {
        auto bat = _protocol->getBattery();
        if (!bat.main && !bat.left && !bat.right && !bat.caseBattery)
            throw SonyException(SonyErrorCode::InvalidResponse, "No battery reading received");
        {
            std::lock_guard lock(_stateMutex);
            _state.battery = bat;
        _markSuccess("battery");
        }
        _dispatcher.dispatch(protocol::BatteryChanged{bat});
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("battery", ex);
        Logger::debug(LogCategory::Device, "refreshBattery error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshNoiseControl() {
    if (!_protocol) return;
    if (!_capabilities.noiseCancelling && !_capabilities.ambientSound) return;
    try {
        auto nc = _protocol->getNoiseControl();
        {
            std::lock_guard lock(_stateMutex);
            _state.noiseControl = nc;
        _markSuccess("noiseControl");
        }
        _dispatcher.dispatch(protocol::NoiseControlChanged{nc});
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("noiseControl", ex);
        Logger::debug(LogCategory::Device, "refreshNoiseControl error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshEqualizer() {
    if (!_protocol) return;
    if (!_capabilities.equalizer) return;
    try {
        auto eq = _protocol->getEqualizer();
        {
            std::lock_guard lock(_stateMutex);
            _state.equalizer = eq;
            _markSuccess("equalizer");
            if (_capabilities.ultMode) {
                _markSuccess("ultMode");
            }
            if (_capabilities.extraBass && !_capabilities.dedicatedEbb) {
                syncExtraBassFromEqualizer(eq, _state);
                _markSuccess("extraBass");
            }
        }
        _dispatcher.dispatch(protocol::EqualizerChanged{eq});
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("equalizer", ex);
        if (_capabilities.ultMode) {
            _markError("ultMode", ex);
        }
        Logger::debug(LogCategory::Device, "refreshEqualizer error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshExtraBass() {
    if (!_protocol) return;
    if (!_capabilities.extraBass || !_capabilities.dedicatedEbb) return;
    try {
        const int level = _protocol->getExtraBassLevel();
        {
            std::lock_guard lock(_stateMutex);
            _state.extraBassLevel = level;
            _state.extraBass = (level > 0);
            _markSuccess("extraBass");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("extraBass", ex);
        Logger::debug(LogCategory::Device, "refreshExtraBass error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshDsee() {
    if (!_protocol) return;
    if (!_capabilities.dsee) return;
    try {
        bool dsee = _protocol->getDsee();
        std::string dseeType = _protocol->getDseeType();
        if (dseeType.empty()) dseeType = "DSEE";
        const auto activeOpt = _protocol->getDseeActive();
        {
            std::lock_guard lock(_stateMutex);
            _state.dsee = dsee;
            _state.dseeType = std::move(dseeType);
            _state.dseeActive = dsee && (activeOpt.has_value() ? *activeOpt : (_state.codec != "LDAC"));
            _markSuccess("dsee");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("dsee", ex);
        Logger::debug(LogCategory::Device, "refreshDsee error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshMultipoint() {
    if (!_protocol) return;
    if (!_capabilities.multipoint || _version != SonyProtocolVersion::V2) return;
    try {
        const bool enabled = _protocol->getMultipoint();
        const auto slot = _protocol->multipointSettingSlot();
        {
            std::lock_guard lock(_stateMutex);
            _state.multipoint = enabled;
            _state.multipointSlot = slot;
            _markSuccess("multipoint");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("multipoint", ex);
        Logger::debug(LogCategory::Device, "refreshMultipoint error: " + std::string(ex.what()));
    }
}

void SonyDevice::refreshConnectionPriority() {
    if (!_protocol) return;
    if (!_capabilities.connectionPriority || _version != SonyProtocolVersion::V2) return;
    try {
        const auto priority = _protocol->getConnectionPriority();
        {
            std::lock_guard lock(_stateMutex);
            _state.connectionPriority = priority;
            _markSuccess("connectionPriority");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    } catch (const SonyException& ex) {
        _markError("connectionPriority", ex);
        Logger::debug(LogCategory::Device, "refreshConnectionPriority error: " + std::string(ex.what()));
    }
}

void SonyDevice::setNoiseControl(const protocol::NoiseControlState& nc) {
    if (!_protocol) return;
    _protocol->setNoiseControl(nc);
    {
        std::lock_guard lock(_stateMutex);
        _state.noiseControl = nc;
        _markSuccess("noiseControl");
    }
    _dispatcher.dispatch(protocol::NoiseControlChanged{nc});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setAnc(bool enabled) {
    protocol::NoiseControlState nc;
    nc.mode = enabled ? protocol::NoiseControlMode::NoiseCancelling : protocol::NoiseControlMode::Off;
    nc.ambientLevel = 0;
    nc.focusOnVoice = false;
    setNoiseControl(nc);
}

void SonyDevice::setAmbient(int level, bool focusOnVoice) {
    protocol::NoiseControlState nc;
    nc.mode = protocol::NoiseControlMode::Ambient;
    nc.ambientLevel = level;
    nc.focusOnVoice = focusOnVoice;
    setNoiseControl(nc);
}

void SonyDevice::setEqualizerPreset(int preset) {
    if (preset < 0 || preset > 255) return;
    if (!_protocol) return;
    _protocol->setEqualizerPreset(preset);
    {
        std::lock_guard lock(_stateMutex);
        _state.equalizer.preset = preset;
        _lastEqWriteTime = std::chrono::steady_clock::now();
        _markSuccess("equalizer");
    }
    // Best-effort readback so band sliders update to the headset's real preset curve.
    try {
        auto readback = _protocol->getEqualizer();
        if (readback.preset == preset && !readback.bands.empty()) {
            {
                std::lock_guard lock(_stateMutex);
                _state.equalizer = readback;
                _markSuccess("equalizer");
                if (_capabilities.ultMode) {
                    _markSuccess("ultMode");
                }
                if (_capabilities.extraBass && !_capabilities.dedicatedEbb) {
                    syncExtraBassFromEqualizer(_state.equalizer, _state);
                    _markSuccess("extraBass");
                }
            }
            _protocol->syncEqualizerState(readback);
        }
    } catch (const SonyException&) {}
    _dispatcher.dispatch(protocol::EqualizerChanged{snapshot()->equalizer});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setEqualizerCustom(int clearBass, const std::vector<int>& bands) {
    if (!_protocol) return;
    _protocol->setEqualizerCustom(clearBass, bands);
    {
        std::lock_guard lock(_stateMutex);
        _state.equalizer.preset = 0xa0; // MANUAL
        _state.equalizer.clearBass = clearBass;
        _state.equalizer.bands = bands;
        _lastEqWriteTime = std::chrono::steady_clock::now();
        _markSuccess("equalizer");
        if (_capabilities.extraBass && !_capabilities.dedicatedEbb) {
            syncExtraBassFromEqualizer(_state.equalizer, _state);
            _markSuccess("extraBass");
        }
    }
    _dispatcher.dispatch(protocol::EqualizerChanged{snapshot()->equalizer});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setUltMode(protocol::UltMode mode) {
    if (!_protocol) return;
    _protocol->setUltMode(mode);
    {
        std::lock_guard lock(_stateMutex);
        _state.equalizer.ultMode = mode;
        _lastUltWriteTime = std::chrono::steady_clock::now();
        _markSuccess("ultMode");
        _markSuccess("equalizer");
    }
    _dispatcher.dispatch(protocol::EqualizerChanged{snapshot()->equalizer});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setExtraBass(bool enabled) {
    if (!_protocol) return;
    if (_capabilities.dedicatedEbb) {
        int targetLevel = 0;
        if (enabled) {
            std::lock_guard lock(_stateMutex);
            targetLevel = (_state.extraBassLevel > 0) ? _state.extraBassLevel : 6;
        }
        setExtraBassLevel(targetLevel);
        return;
    }

    const int preset = enabled
        ? static_cast<int>(protocol::EqualizerPreset::BassBoost)
        : static_cast<int>(protocol::EqualizerPreset::Off);
    _protocol->setEqualizerPreset(preset);
    {
        std::lock_guard lock(_stateMutex);
        _state.equalizer.preset = preset;
        if (!enabled) {
            _state.equalizer.clearBass = 0;
            _state.extraBassLevel = 0;
        }
        _state.extraBass = enabled;
        _markSuccess("extraBass");
        _markSuccess("equalizer");
    }
    _dispatcher.dispatch(protocol::EqualizerChanged{snapshot()->equalizer});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setExtraBassLevel(int level) {
    if (!_protocol) return;
    const int clamped = std::clamp(level, -10, 10);
    if (_capabilities.dedicatedEbb) {
        _protocol->setExtraBassLevel(clamped);
        {
            std::lock_guard lock(_stateMutex);
            _state.extraBassLevel = clamped;
            _state.extraBass = (clamped > 0);
            _markSuccess("extraBass");
        }
        _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
        return;
    }

    std::vector<int> bands;
    {
        std::lock_guard lock(_stateMutex);
        bands = (_state.equalizer.bands.size() == 5)
            ? _state.equalizer.bands
            : std::vector<int>{0, 0, 0, 0, 0};
    }
    _protocol->setEqualizerCustom(clamped, bands);
    {
        std::lock_guard lock(_stateMutex);
        _state.equalizer.preset = static_cast<int>(protocol::EqualizerPreset::Manual);
        _state.equalizer.clearBass = clamped;
        _state.equalizer.bands = bands;
        _state.extraBassLevel = clamped;
        _state.extraBass = (clamped > 0);
        _markSuccess("extraBass");
        _markSuccess("equalizer");
    }
    _dispatcher.dispatch(protocol::EqualizerChanged{snapshot()->equalizer});
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setDsee(bool enabled) {
    if (!_protocol) return;
    _protocol->setDsee(enabled);
    std::optional<bool> activeOpt;
    if (enabled) {
        try {
            activeOpt = _protocol->getDseeActive();
        } catch (const SonyException&) {}
    }
    {
        std::lock_guard lock(_stateMutex);
        _state.dsee = enabled;
        _state.dseeActive = enabled && (activeOpt.has_value() ? *activeOpt : (_state.codec != "LDAC"));
        _markSuccess("dsee");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setMultipoint(bool enabled) {
    if (!_protocol) return;
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    _alertConfirmDeadlineMs.store(nowMs + 8000);
    _protocol->setMultipoint(enabled);
    {
        std::lock_guard lock(_stateMutex);
        _state.multipoint = enabled;
        _state.multipointSlot = _protocol->multipointSettingSlot();
        _markSuccess("multipoint");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setConnectionPriority(protocol::ConnectionPriority priority) {
    if (!_protocol) return;
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    _alertConfirmDeadlineMs.store(nowMs + 5000);
    _protocol->setConnectionPriority(priority);
    {
        std::lock_guard lock(_stateMutex);
        _state.connectionPriority = priority;
        _markSuccess("connectionPriority");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setAutoPowerOff(int index) {
    if (!_protocol) return;
    _protocol->setAutoPowerOff(index);
    {
        std::lock_guard lock(_stateMutex);
        _state.autoPowerOff = index;
        _markSuccess("autoPowerOff");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setSpeakToChat(bool enabled) {
    if (!_protocol) return;
    _protocol->setSpeakToChat(enabled);
    {
        std::lock_guard lock(_stateMutex);
        _state.speakToChat = enabled;
        _markSuccess("speakToChat");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setAdaptiveVolume(bool enabled) {
    if (!_protocol) return;
    _protocol->setAdaptiveVolume(enabled);
    {
        std::lock_guard lock(_stateMutex);
        _state.adaptiveVolume = enabled;
        _markSuccess("adaptiveVolume");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::setPauseWhenTakenOff(bool enabled) {
    if (!_protocol) return;
    _protocol->setPauseWhenTakenOff(enabled);
    {
        std::lock_guard lock(_stateMutex);
        _state.pauseWhenTakenOff = enabled;
        _markSuccess("pauseWhenTakenOff");
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}

void SonyDevice::_markSuccess(const std::string& feature) {
    std::lock_guard lock(_stateMutex);
    _state.features[feature] = {"valid", protocol::stateTimestamp(), {}};
}
void SonyDevice::_markError(const std::string& feature, const SonyException& ex) {
    std::lock_guard lock(_stateMutex);
    auto& status = _state.features[feature];
    status.availability = ex.code() == SonyErrorCode::Unsupported ? "unsupported" : status.lastSuccessMs ? "stale" : "unknown";
    status.error = ex.what();
}
void SonyDevice::refreshDeviceInfo() {
    if (!_protocol || !isConnected()) return;
    const auto info = _protocol->getDeviceModelInfo();
    bool upgradedProfile = false;
    {
        std::lock_guard lock(_stateMutex);
        if (!info.modelName.empty()) {
            _state.modelName = info.modelName;
        }
        _state.deviceColor = info.color;
        _deviceInfoQueried = true;

        if (_profile.model == protocol::SonyModel::Unknown && !info.modelName.empty()) {
            const auto identified = protocol::DeviceProfileRegistry::getProfileForDevice(info.modelName);
            // Safety gate: never switch V1 -> V2 mid-session (opcode 0x22 is POWER OFF on V1).
            if (identified.model != protocol::SonyModel::Unknown && identified.protocol == _version) {
                _profile = identified;
                _capabilities = identified.capabilities;
                const bool isMacName = (_name.size() == 17 && _name[2] == ':' && _name[5] == ':' &&
                                        _name[8] == ':' && _name[11] == ':' && _name[14] == ':');
                if (_name.empty() || _name == "Unknown" || isMacName) {
                    _name = info.modelName;
                }
                const auto& c = _capabilities;
                for (const auto& [featName, supported] : std::initializer_list<std::pair<std::string, bool>>{
                    {"battery", c.battery}, {"noiseControl", c.noiseCancelling || c.ambientSound},
                    {"equalizer", c.equalizer}, {"ultMode", c.ultMode}, {"extraBass", c.extraBass},
                    {"dsee", c.dsee}, {"codec", c.codecInfo}, {"firmware", c.firmwareInfo},
                    {"speakToChat", c.speakToChat}, {"adaptiveVolume", c.adaptiveVolume}, {"autoPowerOff", c.autoPowerOff},
                    {"wearingStatus", c.wearSensor && _version == SonyProtocolVersion::V2},
                    {"pauseWhenTakenOff", c.wearSensor},
                    {"multipoint", c.multipoint && _version == SonyProtocolVersion::V2},
                    {"connectionPriority", c.connectionPriority && _version == SonyProtocolVersion::V2}}) {
                    auto& avail = _state.features[featName].availability;
                    if (supported && avail == "unsupported") {
                        avail = "unknown";
                    }
                }
                upgradedProfile = true;
            }
        }
    }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
    if (upgradedProfile) {
        refreshBattery();
    }
}

void SonyDevice::refreshSettingsStep() {
    if (!_protocol || !isConnected()) return;
    if (!_deviceInfoQueried) {
        refreshDeviceInfo();
        return;
    }
    // Fourteen steps, each scheduled separately. Optional features are never probed
    // on profiles that don't advertise them.
    const auto step = _refreshStep++ % 14;
    if (step == 0) { refreshNoiseControl(); return; }
    if (step == 1) {
        {
            std::lock_guard lock(_stateMutex);
            const auto now = std::chrono::steady_clock::now();
            if (_lastEqWriteTime.time_since_epoch().count() != 0 &&
                (now - _lastEqWriteTime) < std::chrono::milliseconds(1500)) {
                return;
            }
            if (_capabilities.ultMode &&
                _lastUltWriteTime.time_since_epoch().count() != 0 &&
                (now - _lastUltWriteTime) < std::chrono::milliseconds(2000)) {
                return;
            }
        }
        refreshEqualizer();
        return;
    }
    if (step == 2) { refreshDsee(); return; }
    if (step == 10) { refreshMultipoint(); return; }
    if (step == 11) { refreshExtraBass(); return; }
    if (step == 12) { refreshConnectionPriority(); return; }
    std::string feature;
    try {
        if (step == 3 && _capabilities.codecInfo) {
            feature = "codec"; auto value = _protocol->getCodec();
            if (value.empty()) throw SonyException(SonyErrorCode::InvalidResponse, "Codec not reported");
            std::lock_guard lock(_stateMutex); _state.codec = value; _markSuccess(feature);
        } else if (step == 4 && _capabilities.firmwareInfo) {
            feature = "firmware"; auto value = _protocol->getFirmwareVersion();
            if (value.empty()) throw SonyException(SonyErrorCode::InvalidResponse, "Firmware not reported");
            std::lock_guard lock(_stateMutex); _state.firmware = value; _markSuccess(feature);
        } else if (step == 5 && _capabilities.speakToChat) {
            feature = "speakToChat"; auto value = _protocol->getSpeakToChat();
            std::lock_guard lock(_stateMutex); _state.speakToChat = value; _markSuccess(feature);
        } else if (step == 6 && _capabilities.adaptiveVolume) {
            feature = "adaptiveVolume"; auto value = _protocol->getAdaptiveVolume();
            std::lock_guard lock(_stateMutex); _state.adaptiveVolume = value; _markSuccess(feature);
        } else if (step == 7 && _capabilities.autoPowerOff) {
            feature = "autoPowerOff"; auto value = _protocol->getAutoPowerOff();
            std::lock_guard lock(_stateMutex); _state.autoPowerOff = value; _markSuccess(feature);
        } else if (step == 8 && _capabilities.wearSensor && _version == SonyProtocolVersion::V2) {
            feature = "wearingStatus"; auto value = _protocol->getWearingState();
            std::lock_guard lock(_stateMutex); _state.wearingState = value; _markSuccess(feature);
        } else if (step == 9 && _capabilities.wearSensor) {
            feature = "pauseWhenTakenOff"; auto value = _protocol->getPauseWhenTakenOff();
            std::lock_guard lock(_stateMutex); _state.pauseWhenTakenOff = value; _markSuccess(feature);
        }
    } catch (const SonyException& ex) { if (!feature.empty()) _markError(feature, ex); }
    _dispatcher.dispatch(protocol::DeviceStateChanged{snapshot()});
}
} // namespace sony::core
