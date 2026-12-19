#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <atomic>
#include <memory>
#include <thread>

class QTimer;

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
namespace sony::ldac {
class NativeLdacEngine;
class WasapiOutputDeviceMonitor;
struct NativeLdacStatus;
struct WinUsbDriverPackageInfo;
} // namespace sony::ldac
#endif

namespace sony::devicecenter {

/// Qt / QML controller exposing the experimental pure-C/C++ LDAC engine (libldac + btstack WinUSB).
class NativeLdacController : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool useIntegratedEngine READ useIntegratedEngine WRITE setUseIntegratedEngine NOTIFY stateChanged)
    Q_PROPERTY(bool engineRunning READ engineRunning NOTIFY stateChanged)
    Q_PROPERTY(bool hciReady READ hciReady NOTIFY stateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY stateChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY stateChanged)
    Q_PROPERTY(bool streaming READ streaming NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(QString localAdapterAddress READ localAdapterAddress NOTIFY stateChanged)
    Q_PROPERTY(QVariantList winUsbAdapters READ winUsbAdapters NOTIFY stateChanged)
    Q_PROPERTY(QVariantList bluetoothUsbAdapters READ bluetoothUsbAdapters NOTIFY stateChanged)
    Q_PROPERTY(bool winUsbInstalled READ winUsbInstalled NOTIFY stateChanged)
    Q_PROPERTY(bool hasBluetoothUsbAdapter READ hasBluetoothUsbAdapter NOTIFY stateChanged)
    Q_PROPERTY(QString primaryUsbAdapterInstanceId READ primaryUsbAdapterInstanceId NOTIFY stateChanged)
    Q_PROPERTY(QString primaryUsbAdapterName READ primaryUsbAdapterName NOTIFY stateChanged)
    Q_PROPERTY(bool winUsbDriverReadyOffline READ winUsbDriverReadyOffline NOTIFY stateChanged)
    Q_PROPERTY(bool winUsbLocalBundlePresent READ winUsbLocalBundlePresent NOTIFY stateChanged)
    Q_PROPERTY(QString winUsbDriverDir READ winUsbDriverDir NOTIFY stateChanged)
    Q_PROPERTY(QString winUsbDriverPackageSummary READ winUsbDriverPackageSummary NOTIFY stateChanged)
    Q_PROPERTY(bool driverBusy READ driverBusy NOTIFY stateChanged)
    Q_PROPERTY(QString driverStatus READ driverStatus NOTIFY stateChanged)
    Q_PROPERTY(QVariantList audioOutputDevices READ audioOutputDevices NOTIFY stateChanged)
    Q_PROPERTY(QString selectedAudioDeviceId READ selectedAudioDeviceId WRITE setSelectedAudioDeviceId NOTIFY stateChanged)
    Q_PROPERTY(QVariantList discoveredDevices READ discoveredDevices NOTIFY stateChanged)
    Q_PROPERTY(QString targetDeviceAddress READ targetDeviceAddress NOTIFY stateChanged)
    Q_PROPERTY(QString preferredCodec READ preferredCodec WRITE setPreferredCodec NOTIFY stateChanged)
    Q_PROPERTY(QString qualityMode READ qualityMode WRITE setQualityMode NOTIFY stateChanged)
    Q_PROPERTY(int preferredSampleRate READ preferredSampleRate WRITE setPreferredSampleRate NOTIFY stateChanged)
    Q_PROPERTY(QString activeCodecName READ activeCodecName NOTIFY stateChanged)
    Q_PROPERTY(QString activeCodecSummary READ activeCodecSummary NOTIFY stateChanged)
    Q_PROPERTY(int activeBitrateKbps READ activeBitrateKbps NOTIFY stateChanged)
    Q_PROPERTY(int activeSampleRate READ activeSampleRate NOTIFY stateChanged)
    Q_PROPERTY(qulonglong packetsSent READ packetsSent NOTIFY stateChanged)

public:
    explicit NativeLdacController(QString settingsFile = {}, QObject* parent = nullptr);
    ~NativeLdacController() override;

    [[nodiscard]] bool available() const;
    [[nodiscard]] bool useIntegratedEngine() const;
    [[nodiscard]] bool engineRunning() const;
    [[nodiscard]] bool hciReady() const;
    [[nodiscard]] bool scanning() const;
    [[nodiscard]] bool connecting() const;
    [[nodiscard]] bool streaming() const;
    [[nodiscard]] QString stateText() const;
    [[nodiscard]] QString lastError() const;
    [[nodiscard]] QString localAdapterAddress() const;
    [[nodiscard]] QVariantList winUsbAdapters() const;
    [[nodiscard]] QVariantList bluetoothUsbAdapters() const;
    [[nodiscard]] bool winUsbInstalled() const;
    [[nodiscard]] bool hasBluetoothUsbAdapter() const;
    [[nodiscard]] QString primaryUsbAdapterInstanceId() const;
    [[nodiscard]] QString primaryUsbAdapterName() const;
    [[nodiscard]] bool winUsbDriverReadyOffline() const;
    [[nodiscard]] bool winUsbLocalBundlePresent() const;
    [[nodiscard]] QString winUsbDriverDir() const;
    [[nodiscard]] QString winUsbDriverPackageSummary() const;
    [[nodiscard]] bool driverBusy() const;
    [[nodiscard]] QString driverStatus() const;
    [[nodiscard]] QVariantList audioOutputDevices() const;
    [[nodiscard]] QString selectedAudioDeviceId() const;
    [[nodiscard]] QVariantList discoveredDevices() const;
    [[nodiscard]] QString targetDeviceAddress() const;
    [[nodiscard]] QString preferredCodec() const;
    [[nodiscard]] QString qualityMode() const;
    [[nodiscard]] int preferredSampleRate() const;
    [[nodiscard]] QString activeCodecName() const;
    [[nodiscard]] QString activeCodecSummary() const;
    [[nodiscard]] int activeBitrateKbps() const;
    [[nodiscard]] int activeSampleRate() const;
    [[nodiscard]] qulonglong packetsSent() const;

    Q_INVOKABLE void refreshAdaptersAndAudio();
    Q_INVOKABLE void refreshAdaptersAndAudioAsync(bool autoStartAfter = false);
    Q_INVOKABLE void installWinUsbDriver(const QString& instanceId);
    Q_INVOKABLE void uninstallWinUsbDriver(const QString& instanceId);
    Q_INVOKABLE void toggleWinUsbDriver(bool enable);
    void syncWinUsbAdaptersState(const QVariantList& winUsbAdapters,
                                 const QVariantList& bluetoothUsbAdapters,
                                 bool allowAutoStart = false);
    Q_INVOKABLE void setUseIntegratedEngine(bool enabled);
    void setAutoStartOnEnable(bool enabled);
    Q_INVOKABLE void autoStartIfConfigured();
    Q_INVOKABLE void startEngine();
    Q_INVOKABLE void stopEngine();
    Q_INVOKABLE void startScan();
    Q_INVOKABLE void stopScan();
    Q_INVOKABLE void connectAndStream(const QString& address);
    Q_INVOKABLE void stopStream();
    Q_INVOKABLE void unpairDevice(const QString& address);
    Q_INVOKABLE void setPreferredCodec(const QString& codec);
    Q_INVOKABLE void setQualityMode(const QString& mode);
    Q_INVOKABLE void setPreferredSampleRate(int sampleRateHz);
    Q_INVOKABLE void setSelectedAudioDeviceId(const QString& deviceId);

signals:
    void stateChanged();

private:
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    void _applySnapshot(const sony::ldac::NativeLdacStatus& snapshot);
    void _runDriverOperation(bool install, const QString& instanceId);
    void _applyWinUsbPackageInfo(const sony::ldac::WinUsbDriverPackageInfo& pkg);
    void _refreshAudioOutputDevicesAsync();
    std::unique_ptr<sony::ldac::NativeLdacEngine> _engine;
    std::unique_ptr<sony::ldac::WasapiOutputDeviceMonitor> _audioEndpointMonitor;
    QTimer* _telemetryTimer{nullptr};
    QTimer* _audioRefreshDebounce{nullptr};
    std::atomic<bool> _destroying{false};
    std::atomic<bool> _driverInFlight{false};
    std::thread _driverThread;
    std::atomic<bool> _probeInFlight{false};
    std::atomic<bool> _pendingAutoStartAfterProbe{false};
    std::thread _probeThread;
    std::atomic<bool> _audioRefreshInFlight{false};
    std::thread _audioRefreshThread;
#endif

    void _loadSettings();
    void _saveSettings() const;

    QString _settingsFile;
    bool _useIntegratedEngine{false};
    bool _autoStartOnEnable{false};
    bool _engineRunning{false};
    bool _hciReady{false};
    bool _scanning{false};
    bool _connecting{false};
    bool _streaming{false};
    bool _driverBusy{false};
    QString _driverStatus;
    QString _stateText{QStringLiteral("Stopped")};
    QString _lastError;
    QString _localAdapterAddress;
    QVariantList _winUsbAdapters;
    QVariantList _bluetoothUsbAdapters;
    bool _winUsbDriverReadyOffline{false};
    bool _winUsbLocalBundlePresent{false};
    QString _winUsbDriverDir;
    QString _winUsbDriverPackageSummary;
    QVariantList _audioOutputDevices;
    QString _selectedAudioDeviceId;
    QVariantList _discoveredDevices;
    QString _targetDeviceAddress;
    QString _preferredCodec{QStringLiteral("auto")};
    QString _qualityMode{QStringLiteral("hq")};
    int _preferredSampleRate{96000};
    QString _activeCodecName;
    QString _activeCodecSummary;
    int _activeBitrateKbps{0};
    int _activeSampleRate{0};
    qulonglong _packetsSent{0};
    uint64_t _lastConnectGeneration{0};
    uint64_t _lastPreferredCodecGeneration{0};
};

} // namespace sony::devicecenter
