#include "sony/core/JsonProtocol.h"
#include "sony/protocol/EqualizerPresets.h"
#include <cctype>
namespace sony::core {
using Json = JsonProtocol::Json;
namespace {
template<class T> Json optional(const std::optional<T>& value) { return value ? Json(*value) : Json(nullptr); }
int integer(const Json& params, const char* name, int lo, int hi) {
    const auto& v = params.at(name);
    if (!v.is_number_integer() || v.get<int64_t>() < lo || v.get<int64_t>() > hi)
        throw std::invalid_argument(std::string(name) + " is out of range");
    return v.get<int>();
}
void supported(bool yes) { if (!yes) throw SonyException(SonyErrorCode::Unsupported, "Feature not supported by this device"); }
}
Json JsonProtocol::snapshot(IDeviceService& service) {
    const bool connected = service.isConnected();
    auto* dev = service.activeDevice();
    auto s = service.snapshot();
    const auto c = dev ? dev->capabilities() : protocol::DeviceCapabilities{};
    Json features = Json::object();
    for (const auto& [name, status] : s->features) {
        features[name] = {{"availability", !connected && status.availability == "valid" ? "stale" : status.availability},
            {"lastSuccessMs", status.lastSuccessMs}, {"error", status.error}};
    }
    return {
        {"connected", connected}, {"connectionState", service.connectionState()},
        {"address", service.selectedAddress()}, {"name", dev ? dev->name() : ""},
        {"lastError", service.lastError()}, {"protocol", dev ? std::string(protocol::to_string(dev->protocolVersion())) : "unknown"},
        {"capabilities", {{"anc", c.noiseCancelling}, {"ambient", c.ambientSound}, {"focusOnVoice", c.focusOnVoice},
            {"equalizer", c.equalizer}, {"clearBass", c.clearBass}, {"tenBandEqualizer", c.tenBandEqualizer},
            {"ultMode", c.ultMode}, {"extraBass", c.extraBass}, {"dedicatedEbb", c.dedicatedEbb},
            {"dsee", c.dsee}, {"battery", c.battery}, {"dualBattery", c.dualBattery},
            {"codecInfo", c.codecInfo}, {"firmwareInfo", c.firmwareInfo}, {"ldac", c.ldac},
            {"speakToChat", c.speakToChat}, {"adaptiveVolume", c.adaptiveVolume}, {"autoPowerOff", c.autoPowerOff},
            {"wearSensor", c.wearSensor},
            {"multipoint", c.multipoint && (!dev || dev->protocolVersion() == protocol::SonyProtocolVersion::V2)},
            {"connectionPriority", c.connectionPriority && (!dev || dev->protocolVersion() == protocol::SonyProtocolVersion::V2)}}},
        {"features", features},
        {"battery", {{"main", optional(s->battery.main)}, {"left", optional(s->battery.left)}, {"right", optional(s->battery.right)},
            {"case", optional(s->battery.caseBattery)}, {"charging", s->battery.charging}}},
        {"noiseControl", {{"mode", s->noiseControl.mode == protocol::NoiseControlMode::NoiseCancelling ? "cancelling" :
            s->noiseControl.mode == protocol::NoiseControlMode::Ambient ? "ambient" : "off"},
            {"ambientLevel", s->noiseControl.ambientLevel}, {"focusOnVoice", s->noiseControl.focusOnVoice}}},
        {"equalizer", {{"preset", s->equalizer.preset}, {"presetName", protocol::equalizerPresetName(s->equalizer.preset)},
            {"clearBass", s->equalizer.clearBass}, {"bands", s->equalizer.bands},
            {"ultMode", std::string(protocol::to_string(s->equalizer.ultMode))}}},
        {"ultMode", std::string(protocol::to_string(s->equalizer.ultMode))},
        {"extraBass", s->extraBass}, {"extraBassLevel", s->extraBassLevel},
        {"dsee", s->dsee}, {"dseeActive", s->dseeActive}, {"dseeType", s->dseeType.empty() ? "DSEE" : s->dseeType},
        {"multipoint", s->multipoint},
        {"connectionPriority", std::string(protocol::connectionPriorityToString(s->connectionPriority))},
        {"speakToChat", s->speakToChat}, {"adaptiveVolume", s->adaptiveVolume},
        {"autoPowerOff", s->autoPowerOff}, {"wearingState", std::string(protocol::to_string(s->wearingState))},
        {"pauseWhenTakenOff", s->pauseWhenTakenOff}, {"codec", s->codec.empty() ? "Unknown" : s->codec},
        {"firmware", s->firmware.empty() ? "Unknown" : s->firmware},
        {"modelName", s->modelName},
        {"deviceColor", std::string(protocol::deviceColorToString(s->deviceColor))}
    };
}
Json JsonProtocol::execute(const Json& request, IDeviceService& service) {
    Json response = {{"version", Version}, {"id", nullptr}, {"ok", false}};
    try {
        if (!request.is_object()) throw std::invalid_argument("Request must be an object");
        if (request.contains("id") && (request["id"].is_string() || request["id"].is_number_integer())) response["id"] = request["id"];
        else throw std::invalid_argument("Request id must be a string or integer");
        if (!request.contains("version") || request["version"] != Version) {
            response["error"] = {{"code", "VersionMismatch"}, {"message", "Update sonyd and Sony Device Center to matching versions"}};
            return response;
        }
        const auto method = request.at("method").get<std::string>();
        const auto params = request.value("params", Json::object());
        if (!params.is_object()) throw std::invalid_argument("params must be an object");
        Json data;
        if (method == "snapshot") data = snapshot(service);
        else if (method == "devices") {
            data = Json::array();
            for (const auto& d : service.discoverDevices())
                data.push_back({{"name", d.name}, {"address", d.address}, {"paired", optional(d.paired)}, {"systemConnected", optional(d.connected)}});
        } else if (method == "connect") {
            auto address = params.at("address").get<std::string>();
            if (address.size() != 17) throw std::invalid_argument("Expected a Bluetooth address in AA:BB:CC:DD:EE:FF format");
            for (size_t i = 0; i < address.size(); ++i) {
                if (i % 3 == 2 ? address[i] != ':' : !std::isxdigit(static_cast<unsigned char>(address[i])))
                    throw std::invalid_argument("Invalid Bluetooth address");
                address[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(address[i])));
            }
            service.connect(transport::DeviceAddress(address), params.value("name", std::string{}));
            data = snapshot(service);
        } else if (method == "disconnect") { service.disconnect(); data = snapshot(service); }
        else {
            auto* dev = service.activeDevice();
            if (!dev || !service.isConnected()) throw SonyException(SonyErrorCode::Disconnected, "Headphones are disconnected; wait for reconnection");
            const auto& c = dev->capabilities();
            if (method == "anc") { supported(c.noiseCancelling); dev->setAnc(params.at("enabled").get<bool>()); }
            else if (method == "ambient") {
                supported(c.ambientSound); const bool voice = params.value("focusOnVoice", false);
                if (voice) supported(c.focusOnVoice);
                dev->setAmbient(integer(params, "level", 1, 20), voice);
            } else if (method == "eqPreset") {
                supported(c.equalizer); const int preset = integer(params, "preset", 0, 255);
                if (protocol::equalizerPresetId(preset).empty()) throw std::invalid_argument("Unknown equalizer preset");
                dev->setEqualizerPreset(preset);
            } else if (method == "eqCustom") {
                supported(c.equalizer); const auto& values = params.at("bands");
                if (c.tenBandEqualizer) {
                    // 10-band devices (e.g. WH-1000XM6) have no separate
                    // Clear Bass slot; "bands" carries all ten raw device
                    // values directly (0-12, see issue #10).
                    if (!values.is_array() || values.size() != 10) throw std::invalid_argument("Expected ten equalizer bands");
                    std::vector<int> bands(10);
                    for (size_t i=0; i<10; ++i) bands[i] = integer(Json{{"value",values[i]}}, "value", 0, 12);
                    dev->setEqualizerCustom(0, bands);
                } else {
                    if (!values.is_array() || values.size() != 5) throw std::invalid_argument("Expected five equalizer bands");
                    std::vector<int> bands(5);
                    for (size_t i=0; i<5; ++i) bands[i] = integer(Json{{"value",values[i]}}, "value", -10, 10);
                    dev->setEqualizerCustom(integer(params, "clearBass", -10, 10), bands);
                }
            } else if (method == "ultMode") {
                supported(c.ultMode);
                protocol::UltMode mode = protocol::UltMode::Off;
                const auto& m = params.at("mode");
                if (m.is_number_integer()) {
                    const int v = integer(params, "mode", 0, 2);
                    mode = protocol::ultModeFromByte(static_cast<uint8_t>(v));
                } else {
                    const auto s = m.get<std::string>();
                    if (s == "ult1") mode = protocol::UltMode::Ult1;
                    else if (s == "ult2") mode = protocol::UltMode::Ult2;
                    else if (s == "off") mode = protocol::UltMode::Off;
                    else throw std::invalid_argument("Invalid ultMode: " + s);
                }
                dev->setUltMode(mode);
            } else if (method == "extraBass") {
                supported(c.extraBass);
                if (params.contains("level")) {
                    dev->setExtraBassLevel(integer(params, "level", -10, 10));
                } else {
                    dev->setExtraBass(params.at("enabled").get<bool>());
                }
            } else if (method == "dsee") { supported(c.dsee); dev->setDsee(params.at("enabled").get<bool>()); }
            else if (method == "multipoint") {
                supported(c.multipoint && dev->protocolVersion() == protocol::SonyProtocolVersion::V2);
                dev->setMultipoint(params.at("enabled").get<bool>());
            }
            else if (method == "connectionPriority") {
                supported(c.connectionPriority && dev->protocolVersion() == protocol::SonyProtocolVersion::V2);
                const auto p = params.at("priority").get<std::string>();
                if (p == "sound_quality") dev->setConnectionPriority(protocol::ConnectionPriority::SoundQuality);
                else if (p == "stable_connection") dev->setConnectionPriority(protocol::ConnectionPriority::StableConnection);
                else throw std::invalid_argument("Invalid connectionPriority: " + p);
            }
            else if (method == "speakToChat") { supported(c.speakToChat); dev->setSpeakToChat(params.at("enabled").get<bool>()); }
            else if (method == "adaptiveVolume") { supported(c.adaptiveVolume); dev->setAdaptiveVolume(params.at("enabled").get<bool>()); }
            else if (method == "autoPowerOff") { supported(c.autoPowerOff); dev->setAutoPowerOff(integer(params, "index", 0, 5)); }
            else if (method == "pauseWhenTakenOff") { supported(c.wearSensor); dev->setPauseWhenTakenOff(params.at("enabled").get<bool>()); }
            else throw std::invalid_argument("Unknown method: " + method);
            data = snapshot(service);
        }
        response["ok"] = true; response["data"] = std::move(data);
    } catch (const SonyException& ex) {
        response["error"] = {{"code", std::string(to_string(ex.code()))}, {"message", ex.what()}};
    } catch (const Json::exception& ex) {
        response["error"] = {{"code", "InvalidRequest"}, {"message", "Missing or incorrectly typed request field"}};
    } catch (const std::invalid_argument& ex) {
        response["error"] = {{"code", "InvalidRequest"}, {"message", ex.what()}};
    } catch (const std::exception& ex) {
        response["error"] = {{"code", "ServiceError"}, {"message", ex.what()}};
    }
    return response;
}
std::string JsonProtocol::executeLine(std::string_view line, IDeviceService& service) {
    try {
        auto boundedDepth = [](int depth, Json::parse_event_t, Json&) {
            if (depth > 32) throw std::invalid_argument("JSON nesting exceeds limit");
            return true;
        };
        return execute(Json::parse(line, boundedDepth), service).dump(-1, ' ', false, Json::error_handler_t::replace) + "\n"; }
    catch (const std::exception&) {
        return Json{{"version",Version},{"id",nullptr},{"ok",false},
            {"error",{{"code","InvalidRequest"},{"message","Malformed JSON request"}}}}.dump() + "\n";
    }
}
}
