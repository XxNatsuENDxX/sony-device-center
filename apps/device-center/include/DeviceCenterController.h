#pragma once

#include <QObject>
#include <QThread>
#include <QJsonObject>
#include <QString>
#include <QVariantList>
#include <memory>
#include <string>

#include "sony/core/IDeviceService.h"
#include "sony/core/IpcClient.h"

namespace sony::devicecenter {

class DeviceBackend;

class DeviceCenterController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(QString connectionState READ connectionState NOTIFY stateChanged)
    Q_PROPERTY(QString codec READ codec NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap featureStatus READ featureStatus NOTIFY stateChanged)
    Q_PROPERTY(QString deviceName READ deviceName NOTIFY stateChanged)
    Q_PROPERTY(QString hardwareModelName READ hardwareModelName NOTIFY stateChanged)
    Q_PROPERTY(QString deviceColor READ deviceColor NOTIFY stateChanged)
    Q_PROPERTY(QString deviceAddress READ deviceAddress NOTIFY stateChanged)
    Q_PROPERTY(bool connected READ isConnected NOTIFY stateChanged)
    Q_PROPERTY(int batteryLevel READ batteryLevel NOTIFY stateChanged)
    Q_PROPERTY(int batteryLeft READ batteryLeft NOTIFY stateChanged)
    Q_PROPERTY(int batteryRight READ batteryRight NOTIFY stateChanged)
    Q_PROPERTY(int batteryCase READ batteryCase NOTIFY stateChanged)
    Q_PROPERTY(int effectiveBatteryCase READ effectiveBatteryCase NOTIFY stateChanged)
    Q_PROPERTY(bool caseBatteryLive READ caseBatteryLive NOTIFY stateChanged)
    Q_PROPERTY(bool isTwsBattery READ isTwsBattery NOTIFY stateChanged)
    Q_PROPERTY(bool rememberCaseBattery READ rememberCaseBattery WRITE setRememberCaseBattery NOTIFY stateChanged)
    Q_PROPERTY(bool isCharging READ isCharging NOTIFY stateChanged)
    Q_PROPERTY(QString noiseControlMode READ noiseControlMode NOTIFY stateChanged)
    Q_PROPERTY(int ambientLevel READ ambientLevel NOTIFY stateChanged)
    Q_PROPERTY(int effectiveAmbientLevel READ effectiveAmbientLevel NOTIFY stateChanged)
    Q_PROPERTY(bool focusOnVoice READ focusOnVoice NOTIFY stateChanged)
    Q_PROPERTY(int equalizerPreset READ equalizerPreset NOTIFY stateChanged)
    Q_PROPERTY(QString equalizerPresetName READ equalizerPresetName NOTIFY stateChanged)
    Q_PROPERTY(int clearBass READ clearBass NOTIFY stateChanged)
    Q_PROPERTY(QVariantList equalizerBands READ equalizerBands NOTIFY stateChanged)
    Q_PROPERTY(QString ultMode READ ultMode NOTIFY stateChanged)
    Q_PROPERTY(bool extraBass READ extraBass NOTIFY stateChanged)
    Q_PROPERTY(int extraBassLevel READ extraBassLevel NOTIFY stateChanged)
    Q_PROPERTY(bool dsee READ dsee NOTIFY stateChanged)
    Q_PROPERTY(bool dseeActive READ dseeActive NOTIFY stateChanged)
    Q_PROPERTY(QString dseeType READ dseeType NOTIFY stateChanged)
    Q_PROPERTY(bool multipoint READ multipoint NOTIFY stateChanged)
    Q_PROPERTY(QString connectionPriority READ connectionPriority NOTIFY stateChanged)
    Q_PROPERTY(bool speakToChat READ speakToChat NOTIFY stateChanged)
    Q_PROPERTY(bool adaptiveVolume READ adaptiveVolume NOTIFY stateChanged)
    Q_PROPERTY(int autoPowerOff READ autoPowerOff NOTIFY stateChanged)
    Q_PROPERTY(QString wearingState READ wearingState NOTIFY stateChanged)
    Q_PROPERTY(bool pauseWhenTakenOff READ pauseWhenTakenOff NOTIFY stateChanged)
    Q_PROPERTY(QString heroImagePath READ heroImagePath NOTIFY stateChanged)

    Q_PROPERTY(bool hasAnc READ hasAnc NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAmbient READ hasAmbient NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasFocusOnVoice READ hasFocusOnVoice NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasEqualizer READ hasEqualizer NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasClearBass READ hasClearBass NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool tenBandEqualizer READ tenBandEqualizer NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasUltMode READ hasUltMode NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasExtraBass READ hasExtraBass NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasDsee READ hasDsee NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasBattery READ hasBattery NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasCodecInfo READ hasCodecInfo NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasLdac READ hasLdac NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasDualBattery READ hasDualBattery NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAutoPowerOff READ hasAutoPowerOff NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAnyAudioFeature READ hasAnyAudioFeature NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasMultipoint READ hasMultipoint NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasConnectionPriority READ hasConnectionPriority NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasSpeakToChat READ hasSpeakToChat NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasAdaptiveVolume READ hasAdaptiveVolume NOTIFY capabilitiesChanged)
    Q_PROPERTY(bool hasWearSensor READ hasWearSensor NOTIFY capabilitiesChanged)

    Q_PROPERTY(QVariantList pairedDevices READ pairedDevices NOTIFY pairedDevicesChanged)

    Q_PROPERTY(bool autostart READ autostart WRITE setAutostart NOTIFY autostartChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString currentLanguage READ currentLanguage WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(QVariantList availableLanguages READ availableLanguages CONSTANT)

public:
    explicit DeviceCenterController(QObject* parent = nullptr, std::shared_ptr<core::IDeviceService> service = {});
    ~DeviceCenterController() override;

    bool busy() const { return _busy; }
    QString lastError() const { return _lastError; }
    QString connectionState() const { return _connectionState; }
    QString codec() const { return _codec; }
    QVariantMap featureStatus() const { return _features; }
    Q_INVOKABLE void clearError() { _lastError.clear(); emit stateChanged(); }
    [[nodiscard]] QString deviceName() const;
    [[nodiscard]] QString hardwareModelName() const;
    [[nodiscard]] QString deviceColor() const;
    [[nodiscard]] QString deviceAddress() const;
    [[nodiscard]] bool isConnected() const;
    [[nodiscard]] int batteryLevel() const;
    int batteryLeft() const { return _batteryLeft; }
    int batteryRight() const { return _batteryRight; }
    int batteryCase() const { return _batteryCase; }
    [[nodiscard]] int effectiveBatteryCase() const;
    [[nodiscard]] bool caseBatteryLive() const;
    [[nodiscard]] bool isTwsBattery() const;
    bool rememberCaseBattery() const { return _rememberCaseBattery; }
    [[nodiscard]] bool isCharging() const;
    [[nodiscard]] QString noiseControlMode() const;
    [[nodiscard]] int ambientLevel() const;
    [[nodiscard]] int effectiveAmbientLevel() const;
    [[nodiscard]] bool focusOnVoice() const;
    [[nodiscard]] int equalizerPreset() const;
    [[nodiscard]] QString equalizerPresetName() const;
    [[nodiscard]] int clearBass() const;
    [[nodiscard]] QVariantList equalizerBands() const;
    [[nodiscard]] QString ultMode() const;
    [[nodiscard]] bool extraBass() const;
    [[nodiscard]] int extraBassLevel() const;
    [[nodiscard]] bool dsee() const;
    [[nodiscard]] bool dseeActive() const;
    [[nodiscard]] QString dseeType() const;
    [[nodiscard]] bool multipoint() const;
    [[nodiscard]] QString connectionPriority() const;
    [[nodiscard]] bool speakToChat() const;
    [[nodiscard]] bool adaptiveVolume() const;
    [[nodiscard]] int autoPowerOff() const;
    [[nodiscard]] QString wearingState() const;
    [[nodiscard]] bool pauseWhenTakenOff() const;
    [[nodiscard]] QString heroImagePath() const;

    [[nodiscard]] bool hasAnc() const;
    [[nodiscard]] bool hasAmbient() const;
    [[nodiscard]] bool hasFocusOnVoice() const;
    [[nodiscard]] bool hasEqualizer() const;
    [[nodiscard]] bool hasClearBass() const;
    [[nodiscard]] bool tenBandEqualizer() const;
    [[nodiscard]] bool hasUltMode() const;
    [[nodiscard]] bool hasExtraBass() const;
    [[nodiscard]] bool hasDsee() const;
    [[nodiscard]] bool hasBattery() const;
    [[nodiscard]] bool hasCodecInfo() const;
    [[nodiscard]] bool hasLdac() const;
    [[nodiscard]] bool hasDualBattery() const;
    [[nodiscard]] bool hasAutoPowerOff() const;
    [[nodiscard]] bool hasAnyAudioFeature() const;
    [[nodiscard]] bool hasMultipoint() const;
    [[nodiscard]] bool hasConnectionPriority() const;
    [[nodiscard]] bool hasSpeakToChat() const;
    [[nodiscard]] bool hasAdaptiveVolume() const;
    [[nodiscard]] bool hasWearSensor() const;

    [[nodiscard]] QVariantList pairedDevices() const;

    [[nodiscard]] bool autostart() const;
    [[nodiscard]] QString appVersion() const;
    [[nodiscard]] QString currentLanguage() const;
    [[nodiscard]] QVariantList availableLanguages() const;

    Q_INVOKABLE void setAnc(bool enabled);
    Q_INVOKABLE void setAmbient(int level, bool focusOnVoice = false);
    Q_INVOKABLE void setNoiseControlOff();
    Q_INVOKABLE void setEqualizerPreset(int preset);
    Q_INVOKABLE void setEqualizerCustom(int clearBass, const QVariantList& bands);
    Q_INVOKABLE void setUltMode(const QString& mode);
    Q_INVOKABLE void setExtraBass(bool enabled);
    Q_INVOKABLE void setExtraBassLevel(int level);
    Q_INVOKABLE void setDsee(bool enabled);
    Q_INVOKABLE void setMultipoint(bool enabled);
    Q_INVOKABLE void setConnectionPriority(const QString& priority);
    Q_INVOKABLE void setSpeakToChat(bool enabled);
    Q_INVOKABLE void setAdaptiveVolume(bool enabled);
    Q_INVOKABLE void setAutoPowerOff(int index);
    Q_INVOKABLE void setPauseWhenTakenOff(bool enabled);
    Q_INVOKABLE void setRememberCaseBattery(bool remember);

    Q_INVOKABLE void setAutostart(bool enable);
    Q_INVOKABLE void setLanguage(const QString& langCode);
    Q_INVOKABLE QString t(const QString& key) const;
    Q_INVOKABLE void openUrl(const QString& url);

    Q_INVOKABLE void connectDevice(const QString& address, const QString& name = "");
    Q_INVOKABLE void disconnectDevice();
    Q_INVOKABLE void refreshDiscoveredDevices();

signals:
    void stateChanged();
    void capabilitiesChanged();
    void pairedDevicesChanged();
    void autostartChanged();
    void languageChanged();

private:
    void _applySnapshot(const QByteArray& data);
    void _send(const QString& method, const QJsonObject& params = {});
    [[nodiscard]] QString _normalizedCaseBatteryKey() const;
    QThread _worker;
    DeviceBackend* _backend{nullptr};
    quint64 _generation{0};
    bool _busy{true};
    QString _lastError, _connectionState{"searching"}, _codec{"Unknown"};
    QVariantMap _features;
    QJsonObject _capabilities;

    // Cached UI state
    QString _deviceName{""};
    QString _hardwareModelName{""};
    QString _deviceColor{"default"};
    QString _deviceAddress{""};
    bool _connected{false};
    int _batteryLevel{-1};
    int _batteryLeft{-1}, _batteryRight{-1}, _batteryCase{-1};
    int _lastBatteryCase{-1};
    QString _lastCaseBatteryKey;
    bool _rememberCaseBattery{false};
    bool _isCharging{false};
    QString _noiseControlMode{"unknown"};
    int _ambientLevel{10};
    // Last valid level sent; used when readback leaves _ambientLevel at 0 (e.g. WH-1000XM6).
    int _lastAmbientLevel{10};
    bool _focusOnVoice{false};
    int _equalizerPreset{0x00};
    QString _equalizerPresetName{"Off"};
    int _clearBass{0};
    QVariantList _equalizerBands{0, 0, 0, 0, 0};
    QString _ultMode{"off"};
    bool _extraBass{false};
    int _extraBassLevel{0};
    bool _dsee{false};
    bool _dseeActive{false};
    QString _dseeType{"DSEE"};
    bool _multipoint{false};
    QString _connectionPriority{"unknown"};
    bool _speakToChat{false};
    bool _adaptiveVolume{false};
    int _autoPowerOff{0};
    QString _wearingState{"unknown"};
    bool _pauseWhenTakenOff{false};
    QVariantList _pairedDevices;
    QString _currentLanguage{"en"};

};

} // namespace sony::devicecenter
