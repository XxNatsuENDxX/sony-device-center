#include "DeviceCenterController.h"
#include "DeviceBackend.h"
#include <QJsonDocument>
#include <QJsonArray>
#include "I18nManager.h"
#include "sony/core/DeviceService.h"
#include "sony/core/IpcProtocol.h"
#include "sony/protocol/DeviceProfileRegistry.h"
#include "sony/protocol/EqualizerPresets.h"
#include "sony/transport/PlatformTransport.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSemaphore>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>
#include <QVariantMap>
#include <algorithm>
#include <sstream>

namespace sony::devicecenter {

DeviceCenterController::DeviceCenterController(QObject* parent, std::shared_ptr<core::IDeviceService> service)
    : QObject(parent) {
    QSettings settings("SonyBridge", "SonyDeviceCenter");
    _currentLanguage = settings.value("language", "en").toString();
    _rememberCaseBattery = settings.value("battery/rememberCaseBattery", false).toBool();
    _backend = new DeviceBackend(std::move(service));
    _backend->moveToThread(&_worker);
    connect(&_worker, &QThread::started, _backend, &DeviceBackend::start);
    connect(&_worker, &QThread::finished, _backend, &QObject::deleteLater);
    connect(_backend, &DeviceBackend::snapshotReady, this, [this](const QByteArray& data, quint64 generation) {
        if (generation == _generation) _applySnapshot(data);
    });
    connect(_backend, &DeviceBackend::devicesReady, this, [this](const QByteArray& data) {
        _pairedDevices = QJsonDocument::fromJson(data).array().toVariantList();
        emit pairedDevicesChanged();
    });
    connect(_backend, &DeviceBackend::error, this, [this](const QString& error, quint64 generation) {
        if (generation == _generation) { _lastError = error; emit stateChanged(); }
    });
    connect(_backend, &DeviceBackend::completed, this, [this](quint64 generation) {
        if (generation == _generation) { _busy = false; emit stateChanged(); }
    });
    _worker.start();
}
DeviceCenterController::~DeviceCenterController() {
    _backend->requestStop();
    QSemaphore stopped;
    QMetaObject::invokeMethod(_backend, [this, &stopped] { _backend->shutdown(); stopped.release(); }, Qt::QueuedConnection);
    // Repeat cancellation to cover a native operation that starts between the
    // stop request and the worker observing it. No GUI events are re-entered.
    while (!stopped.tryAcquire(1, 20)) _backend->cancelPending();
    _worker.quit(); _worker.wait();
}
void DeviceCenterController::_send(const QString& method, const QJsonObject& params) {
    if (_busy && method != "disconnect") return;
    if (method == "disconnect") _backend->cancelPending();
    _busy = true; _lastError.clear(); const auto generation = ++_generation;
    emit stateChanged();
    const auto bytes = QJsonDocument(QJsonObject{{"method",method},{"params",params}}).toJson(QJsonDocument::Compact);
    QMetaObject::invokeMethod(_backend, [backend = _backend, bytes, generation] { backend->command(bytes, generation); }, Qt::QueuedConnection);
}
void DeviceCenterController::_applySnapshot(const QByteArray& data) {
    const auto s = QJsonDocument::fromJson(data).object();
    _connected = s.value("connected").toBool();
    _connectionState = s.value("connectionState").toString("disconnected");
    if (s.contains("name")) _deviceName = s.value("name").toString();
    if (s.contains("address")) _deviceAddress = s.value("address").toString();
    if (!s.contains("features")) {
        _batteryLevel = -1; _noiseControlMode = "unknown";
        _batteryLeft = _batteryRight = _batteryCase = -1;
        _lastBatteryCase = -1;
        _lastCaseBatteryKey.clear();
        _wearingState = "unknown";
        _hardwareModelName.clear();
        _deviceColor = "default";
        _ultMode = "off"; _extraBass = false; _extraBassLevel = 0;
        _dsee = false; _dseeActive = false; _dseeType = "DSEE"; _multipoint = false; _connectionPriority = "unknown";
        emit stateChanged(); return;
    }
    _features = s.value("features").toObject().toVariantMap();
    _capabilities = s.value("capabilities").toObject();
    auto valid = [&s](const char* feature) {
        return s.value("features").toObject().value(feature).toObject().value("availability").toString() == "valid";
    };
    auto hasReading = [&s](const char* feature) {
        const auto av = s.value("features").toObject().value(feature).toObject().value("availability").toString();
        return av == "valid" || av == "stale";
    };
    const auto battery = s.value("battery").toObject();
    _batteryLevel = _connected && hasReading("battery") ? battery.value("main").toInt(-1) : -1;
    _batteryLeft = _connected && hasReading("battery") ? battery.value("left").toInt(-1) : -1;
    _batteryRight = _connected && hasReading("battery") ? battery.value("right").toInt(-1) : -1;
    const int rawCase = _connected && hasReading("battery") ? battery.value("case").toInt(-1) : -1;
    _batteryCase = (rawCase >= 0 && rawCase <= 100) ? rawCase : -1;
    if (_connected) {
        const QString devKey = _normalizedCaseBatteryKey();
        if (!devKey.isEmpty() && devKey != _lastCaseBatteryKey) {
            _lastCaseBatteryKey = devKey;
            QSettings settings("SonyBridge", "SonyDeviceCenter");
            const int stored = settings.value("battery/lastCase/" + devKey, -1).toInt();
            _lastBatteryCase = (stored >= 0 && stored <= 100) ? stored : -1;
        }
        if (_batteryCase >= 0) {
            _lastBatteryCase = _batteryCase;
            if (!devKey.isEmpty()) {
                QSettings("SonyBridge", "SonyDeviceCenter").setValue("battery/lastCase/" + devKey, _batteryCase);
            }
        }
    } else {
        _lastBatteryCase = -1;
        _lastCaseBatteryKey.clear();
    }
    _isCharging = _connected && battery.value("charging").toBool();
    const auto nc = s.value("noiseControl").toObject();
    _noiseControlMode = _connected && valid("noiseControl") ? nc.value("mode").toString() : "unknown";
    _ambientLevel = nc.value("ambientLevel").toInt();
    if (_ambientLevel >= 1 && _ambientLevel <= 20) {
        _lastAmbientLevel = _ambientLevel;
    }
    _focusOnVoice = nc.value("focusOnVoice").toBool();
    const auto eq = s.value("equalizer").toObject();
    _equalizerPreset = valid("equalizer") ? eq.value("preset").toInt() : -1;
    _equalizerPresetName = valid("equalizer") ? eq.value("presetName").toString() : "Unknown";
    _clearBass = eq.value("clearBass").toInt(); _equalizerBands = eq.value("bands").toArray().toVariantList();
    _ultMode = (_connected && (hasReading("ultMode") || hasReading("equalizer")))
        ? s.value("ultMode").toString("off") : "off";
    _extraBass = _connected && s.value("extraBass").toBool();
    _extraBassLevel = _connected ? s.value("extraBassLevel").toInt() : 0;
    _dsee = _connected && s.value("dsee").toBool();
    _dseeActive = _connected && s.value("dseeActive").toBool();
    _dseeType = _connected ? s.value("dseeType").toString("DSEE") : "DSEE";
    if (_dseeType.isEmpty()) _dseeType = "DSEE";
    _multipoint = _connected && s.value("multipoint").toBool();
    _connectionPriority = _connected ? s.value("connectionPriority").toString("unknown") : "unknown";
    _speakToChat = s.value("speakToChat").toBool();
    _adaptiveVolume = s.value("adaptiveVolume").toBool(); _autoPowerOff = s.value("autoPowerOff").toInt();
    _wearingState = _connected && valid("wearingStatus") ? s.value("wearingState").toString("unknown") : "unknown";
    _pauseWhenTakenOff = s.value("pauseWhenTakenOff").toBool();
    _codec = _connected && valid("codec") ? s.value("codec").toString("Unknown") : "Unknown";
    _hardwareModelName = _connected ? s.value("modelName").toString() : QString();
    _deviceColor = _connected ? s.value("deviceColor").toString("default") : QStringLiteral("default");
    if (_deviceColor.isEmpty()) _deviceColor = QStringLiteral("default");
    emit stateChanged(); emit capabilitiesChanged();
}

QString DeviceCenterController::deviceName() const { return _deviceName; }
QString DeviceCenterController::hardwareModelName() const { return _hardwareModelName; }
QString DeviceCenterController::deviceColor() const { return _deviceColor; }
QString DeviceCenterController::deviceAddress() const { return _deviceAddress; }
bool DeviceCenterController::isConnected() const { return _connected; }
int DeviceCenterController::batteryLevel() const { return _batteryLevel; }
int DeviceCenterController::effectiveBatteryCase() const {
    if (!_connected) return -1;
    if (_batteryCase >= 0 && _batteryCase <= 100) return _batteryCase;
    if (_rememberCaseBattery && _lastBatteryCase >= 0 && _lastBatteryCase <= 100) {
        return _lastBatteryCase;
    }
    return -1;
}
bool DeviceCenterController::caseBatteryLive() const {
    return _connected && _batteryCase >= 0 && _batteryCase <= 100;
}
bool DeviceCenterController::isTwsBattery() const {
    return _connected && (hasDualBattery() || _batteryLeft >= 0 || _batteryRight >= 0);
}
bool DeviceCenterController::isCharging() const { return _isCharging; }
QString DeviceCenterController::noiseControlMode() const { return _noiseControlMode; }
int DeviceCenterController::ambientLevel() const { return _ambientLevel; }
int DeviceCenterController::effectiveAmbientLevel() const {
    return (_ambientLevel >= 1 && _ambientLevel <= 20) ? _ambientLevel : _lastAmbientLevel;
}
bool DeviceCenterController::focusOnVoice() const { return _focusOnVoice; }
int DeviceCenterController::equalizerPreset() const { return _equalizerPreset; }
QString DeviceCenterController::equalizerPresetName() const { return _equalizerPresetName; }
int DeviceCenterController::clearBass() const { return _clearBass; }
QVariantList DeviceCenterController::equalizerBands() const { return _equalizerBands; }
QString DeviceCenterController::ultMode() const { return _ultMode; }
bool DeviceCenterController::extraBass() const { return _extraBass; }
int DeviceCenterController::extraBassLevel() const { return _extraBassLevel; }
bool DeviceCenterController::dsee() const { return _dsee; }
bool DeviceCenterController::dseeActive() const { return _dseeActive; }
QString DeviceCenterController::dseeType() const { return _dseeType; }
bool DeviceCenterController::multipoint() const { return _multipoint; }
QString DeviceCenterController::connectionPriority() const { return _connectionPriority; }
bool DeviceCenterController::speakToChat() const { return _speakToChat; }
bool DeviceCenterController::adaptiveVolume() const { return _adaptiveVolume; }
int DeviceCenterController::autoPowerOff() const { return _autoPowerOff; }
QString DeviceCenterController::wearingState() const { return _wearingState; }
bool DeviceCenterController::pauseWhenTakenOff() const { return _pauseWhenTakenOff; }

QString DeviceCenterController::heroImagePath() const {
    const QString source = !_hardwareModelName.isEmpty() ? _hardwareModelName : _deviceName;
    const QString lower = source.toLower();
    if (lower.contains("wf") && lower.contains("xm6")) {
        return "resources/devices/wf-1000xm6.png";
    } else if (lower.contains("wf") && lower.contains("xm5")) {
        return "resources/devices/wf-1000xm5.png";
    } else if (lower.contains("wf") && lower.contains("xm4")) {
        return "resources/devices/wf-1000xm4.png";
    } else if (lower.contains("wf") && lower.contains("xm3")) {
        return "resources/devices/wf-1000xm3.png";
    } else if (lower.contains("wf-1000x") || lower.contains("wf1000x")) {
        return "resources/devices/wf-1000x.png";
    } else if (lower.contains("c700")) {
        return "resources/devices/wf-c700n.png";
    } else if (lower.contains("wi") && lower.contains("xm2")) {
        return "resources/devices/wi-1000xm2.png";
    } else if (lower.contains("wi-1000x") || lower.contains("wi1000x")) {
        return "resources/devices/wi-1000x.png";
    } else if (lower.contains("xm6")) {
        return "resources/devices/wh-1000xm6.png";
    } else if (lower.contains("xm5")) {
        return "resources/devices/wh-1000xm5.png";
    } else if (lower.contains("xm4")) {
        return "resources/devices/wh-1000xm4.png";
    } else if (lower.contains("xm3")) {
        return "resources/devices/wh-1000xm3.png";
    } else if (lower.contains("xm2")) {
        return "resources/devices/wh-1000xm2.png";
    } else if (lower.contains("mdr-1000x") || lower.contains("mdr1000x")) {
        return "resources/devices/mdr-1000x.png";
    } else if (lower.contains("ch720")) {
        return "resources/devices/wh-ch720n.png";
    } else if (lower.contains("ch520")) {
        return "resources/devices/wh-ch520.png";
    } else if (lower.contains("linkbuds s") || lower.contains("ls900") || lower.contains("linkbuds")) {
        return "resources/devices/linkbuds-s.png";
    } else if (lower.contains("ult wear") || lower.contains("ult900")) {
        return "resources/devices/ult-wear.png";
    } else if (lower.contains("xb910")) {
        return "resources/devices/wh-xb910n.png";
    } else if (lower.contains("xb900") || lower.contains("xb700")) {
        return "resources/devices/wh-xb900n.png";
    } else if (lower.contains("xb950")) {
        return "resources/devices/mdr-xb950bt.png";
    }
    return "resources/devices/wh-1000xm5.png";
}

bool DeviceCenterController::hasAnc() const { return _capabilities.value("anc").toBool(); }

bool DeviceCenterController::hasAmbient() const { return _capabilities.value("ambient").toBool(); }

bool DeviceCenterController::hasFocusOnVoice() const { return _capabilities.value("focusOnVoice").toBool(); }

bool DeviceCenterController::hasEqualizer() const { return _capabilities.value("equalizer").toBool(); }

bool DeviceCenterController::hasClearBass() const { return _capabilities.value("clearBass").toBool(); }

bool DeviceCenterController::tenBandEqualizer() const { return _capabilities.value("tenBandEqualizer").toBool(); }

bool DeviceCenterController::hasUltMode() const { return _capabilities.value("ultMode").toBool(); }

bool DeviceCenterController::hasExtraBass() const { return _capabilities.value("extraBass").toBool(); }

bool DeviceCenterController::hasDsee() const { return _capabilities.value("dsee").toBool(); }

bool DeviceCenterController::hasBattery() const { return _capabilities.value("battery").toBool(); }

bool DeviceCenterController::hasCodecInfo() const { return _capabilities.value("codecInfo").toBool(); }

bool DeviceCenterController::hasLdac() const { return _capabilities.value("ldac").toBool(); }

bool DeviceCenterController::hasDualBattery() const { return _capabilities.value("dualBattery").toBool(); }

bool DeviceCenterController::hasAutoPowerOff() const { return _capabilities.value("autoPowerOff").toBool(); }

bool DeviceCenterController::hasAnyAudioFeature() const {
    return hasDsee() || hasSpeakToChat() || hasAdaptiveVolume() || hasAutoPowerOff()
        || hasMultipoint() || hasConnectionPriority() || hasWearSensor();
}

bool DeviceCenterController::hasMultipoint() const { return _capabilities.value("multipoint").toBool(); }

bool DeviceCenterController::hasConnectionPriority() const { return _capabilities.value("connectionPriority").toBool(); }

bool DeviceCenterController::hasSpeakToChat() const { return _capabilities.value("speakToChat").toBool(); }

bool DeviceCenterController::hasAdaptiveVolume() const { return _capabilities.value("adaptiveVolume").toBool(); }

bool DeviceCenterController::hasWearSensor() const { return _capabilities.value("wearSensor").toBool(); }

QVariantList DeviceCenterController::pairedDevices() const { return _pairedDevices; }

void DeviceCenterController::setAnc(bool enabled) { _send("anc", {{"enabled",enabled}}); }
void DeviceCenterController::setAmbient(int level, bool voice) {
    if (level < 1 || level > 20) level = _lastAmbientLevel;
    _lastAmbientLevel = level;
    _send("ambient", {{"level",level},{"focusOnVoice",voice}});
}
void DeviceCenterController::setNoiseControlOff() { setAnc(false); }
void DeviceCenterController::setEqualizerPreset(int preset) { _send("eqPreset", {{"preset",preset}}); }
void DeviceCenterController::setEqualizerCustom(int bass, const QVariantList& bands) {
    _send("eqCustom", {{"clearBass",bass},{"bands",QJsonArray::fromVariantList(bands)}});
}
void DeviceCenterController::setUltMode(const QString& mode) {
    const QString normalized = mode.trimmed().toLower();
    if (_connected && normalized == _ultMode &&
        _features.value("ultMode").toMap().value("availability").toString() == "valid") {
        return;
    }
    _send("ultMode", {{"mode", normalized}});
}
void DeviceCenterController::setExtraBass(bool enabled) {
    _send("extraBass", {{"enabled", enabled}});
}
void DeviceCenterController::setExtraBassLevel(int level) {
    _send("extraBass", {{"level", std::clamp(level, -10, 10)}});
}
void DeviceCenterController::setDsee(bool enabled) { _send("dsee", {{"enabled",enabled}}); }
void DeviceCenterController::setMultipoint(bool enabled) { _send("multipoint", {{"enabled", enabled}}); }
void DeviceCenterController::setConnectionPriority(const QString& priority) {
    _send("connectionPriority", {{"priority", priority.trimmed().toLower()}});
}
void DeviceCenterController::setSpeakToChat(bool enabled) { _send("speakToChat", {{"enabled",enabled}}); }
void DeviceCenterController::setAdaptiveVolume(bool enabled) { _send("adaptiveVolume", {{"enabled",enabled}}); }
void DeviceCenterController::setAutoPowerOff(int index) { _send("autoPowerOff", {{"index",index}}); }
void DeviceCenterController::setPauseWhenTakenOff(bool enabled) { _send("pauseWhenTakenOff", {{"enabled",enabled}}); }
void DeviceCenterController::setRememberCaseBattery(bool remember) {
    if (_rememberCaseBattery == remember) return;
    _rememberCaseBattery = remember;
    QSettings("SonyBridge", "SonyDeviceCenter").setValue("battery/rememberCaseBattery", remember);
    emit stateChanged();
}
QString DeviceCenterController::_normalizedCaseBatteryKey() const {
    QString key;
    const QString src = !_deviceAddress.trimmed().isEmpty() ? _deviceAddress : _deviceName;
    for (const QChar ch : src) {
        if (ch.isLetterOrNumber()) key.append(ch.toUpper());
    }
    return key;
}
void DeviceCenterController::connectDevice(const QString& address, const QString& name) { _send("connect", {{"address",address},{"name",name}}); }
void DeviceCenterController::disconnectDevice() { _send("disconnect"); }
void DeviceCenterController::refreshDiscoveredDevices() {
    QMetaObject::invokeMethod(_backend, &DeviceBackend::discover, Qt::QueuedConnection);
}

bool DeviceCenterController::autostart() const {
#if defined(Q_OS_LINUX)
    QString autostartDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + "/autostart";
    QString desktopFile = autostartDir + "/sony-device-center.desktop";
    return QFileInfo::exists(desktopFile);
#elif defined(Q_OS_WIN)
    QSettings bootSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
    return bootSettings.contains("SonyDeviceCenter");
#else
    return false;
#endif
}

void DeviceCenterController::setAutostart(bool enable) {
#if defined(Q_OS_LINUX)
    QString autostartDir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + "/autostart";
    QString desktopFile = autostartDir + "/sony-device-center.desktop";
    if (enable) {
        QDir().mkpath(autostartDir);
        QFile file(desktopFile);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream out(&file);
            out << "[Desktop Entry]\n";
            out << "Type=Application\n";
            out << "Name=Sony Device Center\n";
            out << "Comment=Unofficial open-source companion for Sony WH/WF/LinkBuds audio devices\n";
            out << "Exec=" << QCoreApplication::applicationFilePath() << "\n";
            out << "Icon=sony-device-center\n";
            out << "Terminal=false\n";
            out << "Categories=Audio;AudioVideo;Settings;\n";
            out << "X-GNOME-Autostart-enabled=true\n";
        }
    } else {
        QFile::remove(desktopFile);
    }
#elif defined(Q_OS_WIN)
    QSettings bootSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
    if (enable) {
        QString appPath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        bootSettings.setValue("SonyDeviceCenter", "\"" + appPath + "\"");
    } else {
        bootSettings.remove("SonyDeviceCenter");
    }
#endif
    emit autostartChanged();
}

QString DeviceCenterController::appVersion() const {
    return QCoreApplication::applicationVersion();
}

QString DeviceCenterController::currentLanguage() const {
    return _currentLanguage;
}

QVariantList DeviceCenterController::availableLanguages() const {
    return I18nManager::instance().availableLanguages();
}

void DeviceCenterController::setLanguage(const QString& langCode) {
    if (_currentLanguage != langCode) {
        _currentLanguage = langCode;
        QSettings settings("SonyBridge", "SonyDeviceCenter");
        settings.setValue("language", langCode);
        emit languageChanged();
    }
}

QString DeviceCenterController::t(const QString& key) const {
    return I18nManager::instance().translate(key, _currentLanguage);
}

void DeviceCenterController::openUrl(const QString& url) {
    QDesktopServices::openUrl(QUrl(url));
}

} // namespace sony::devicecenter
