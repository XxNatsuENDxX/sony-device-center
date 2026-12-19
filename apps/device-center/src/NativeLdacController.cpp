#include "NativeLdacController.h"

#include "sony/transport/IDeviceDiscovery.h"
#include "sony/transport/SonyDeviceFilter.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QVariantMap>

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
#include "sony/ldac/NativeLdacEngine.h"
#include "sony/ldac/WasapiLoopbackCapture.h"
#include "sony/ldac/WinUsbAdapterProbe.h"
#include "sony/ldac/WinUsbDriverInstaller.h"
#include "sony/transport/NativeRfcommBridge.h"
#endif

// Bring complete definition of WinUsbDriverPackageInfo before class method signature if needed.

namespace sony::devicecenter {

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
namespace {
QString normalizePreferredCodecString(const QString& codec) {
    const QString c = codec.trimmed().toLower();
    if (c == QLatin1String("ldac") || c == QLatin1String("aac") || c == QLatin1String("sbc")) {
        return c;
    }
    return QStringLiteral("auto");
}

sony::ldac::PreferredA2dpCodec parsePreferredCodec(const QString& codec) {
    const QString c = normalizePreferredCodecString(codec);
    if (c == QLatin1String("ldac")) {
        return sony::ldac::PreferredA2dpCodec::Ldac;
    }
    if (c == QLatin1String("aac")) {
        return sony::ldac::PreferredA2dpCodec::Aac;
    }
    if (c == QLatin1String("sbc")) {
        return sony::ldac::PreferredA2dpCodec::Sbc;
    }
    return sony::ldac::PreferredA2dpCodec::Auto;
}

QString preferredCodecToString(sony::ldac::PreferredA2dpCodec codec) {
    switch (codec) {
        case sony::ldac::PreferredA2dpCodec::Ldac: return QStringLiteral("ldac");
        case sony::ldac::PreferredA2dpCodec::Aac:  return QStringLiteral("aac");
        case sony::ldac::PreferredA2dpCodec::Sbc:  return QStringLiteral("sbc");
        case sony::ldac::PreferredA2dpCodec::Auto:
        default:
            return QStringLiteral("auto");
    }
}

QString activeCodecToString(sony::ldac::ActiveA2dpCodec codec) {
    switch (codec) {
        case sony::ldac::ActiveA2dpCodec::Ldac: return QStringLiteral("LDAC");
        case sony::ldac::ActiveA2dpCodec::Aac:  return QStringLiteral("AAC");
        case sony::ldac::ActiveA2dpCodec::Sbc:  return QStringLiteral("SBC");
        case sony::ldac::ActiveA2dpCodec::None:
        default:
            return {};
    }
}

sony::ldac::LdacQualityMode parseQualityMode(const QString& mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("hq")) {
        return sony::ldac::LdacQualityMode::HighQuality;
    }
    if (m == QLatin1String("mq")) {
        return sony::ldac::LdacQualityMode::Mobile;
    }
    if (m == QLatin1String("abr")) {
        return sony::ldac::LdacQualityMode::Abr;
    }
    return sony::ldac::LdacQualityMode::Standard;
}

QString qualityModeToString(sony::ldac::LdacQualityMode mode) {
    switch (mode) {
        case sony::ldac::LdacQualityMode::HighQuality: return QStringLiteral("hq");
        case sony::ldac::LdacQualityMode::Standard:    return QStringLiteral("sq");
        case sony::ldac::LdacQualityMode::Mobile:      return QStringLiteral("mq");
        case sony::ldac::LdacQualityMode::Abr:         return QStringLiteral("abr");
    }
    return QStringLiteral("sq");
}

std::unique_ptr<QSettings> createLdacSettings(const QString& settingsFile) {
    if (!settingsFile.isEmpty()) {
        return std::make_unique<QSettings>(settingsFile, QSettings::IniFormat);
    }
    return std::make_unique<QSettings>(QStringLiteral("SonyBridge"), QStringLiteral("SonyDeviceCenter"));
}

QVariantList convertAdapters(const std::vector<sony::ldac::WinUsbAdapterInfo>& list) {
    QVariantList out;
    out.reserve(static_cast<qsizetype>(list.size()));
    for (const auto& info : list) {
        QVariantMap row;
        row.insert(QStringLiteral("vid"), QStringLiteral("%1").arg(info.vendorId, 4, 16, QLatin1Char('0')).toUpper());
        row.insert(QStringLiteral("pid"), QStringLiteral("%1").arg(info.productId, 4, 16, QLatin1Char('0')).toUpper());
        row.insert(QStringLiteral("friendlyName"), QString::fromStdString(info.friendlyName));
        row.insert(QStringLiteral("chipsetHint"), QString::fromStdString(info.chipsetHint));
        row.insert(QStringLiteral("knownBluetooth"), info.knownBluetoothVendor);
        out.append(row);
    }
    return out;
}

QVariantList convertBluetoothUsbAdapters(const std::vector<sony::ldac::BluetoothUsbAdapterInfo>& list) {
    QVariantList out;
    out.reserve(static_cast<qsizetype>(list.size()));
    for (const auto& info : list) {
        QVariantMap row;
        row.insert(QStringLiteral("instanceId"), QString::fromStdString(info.instanceId));
        row.insert(QStringLiteral("vid"), QStringLiteral("%1").arg(info.vendorId, 4, 16, QLatin1Char('0')).toUpper());
        row.insert(QStringLiteral("pid"), QStringLiteral("%1").arg(info.productId, 4, 16, QLatin1Char('0')).toUpper());
        row.insert(QStringLiteral("friendlyName"), QString::fromStdString(info.friendlyName));
        row.insert(QStringLiteral("chipsetHint"), QString::fromStdString(info.chipsetHint));
        row.insert(QStringLiteral("service"), QString::fromStdString(info.currentService));
        row.insert(QStringLiteral("usingWinUsb"), info.usingWinUsb);
        row.insert(QStringLiteral("knownBluetooth"), info.knownBluetoothVendor);
        out.append(row);
    }
    return out;
}

QVariantList convertAudioDevices(const std::vector<sony::ldac::AudioOutputDeviceInfo>& list) {
    QVariantList out;
    out.reserve(static_cast<qsizetype>(list.size() + 1u));
    QString defaultDeviceName;
    for (const auto& dev : list) {
        if (dev.isDefault) {
            defaultDeviceName = QString::fromStdString(dev.name);
            break;
        }
    }

    QVariantMap autoRow;
    autoRow.insert(QStringLiteral("id"), QString());
    autoRow.insert(QStringLiteral("name"), QStringLiteral("Windows Default (Auto)"));
    autoRow.insert(QStringLiteral("defaultDeviceName"), defaultDeviceName);
    autoRow.insert(QStringLiteral("isDefault"), false);
    autoRow.insert(QStringLiteral("isDefaultAuto"), true);
    out.append(autoRow);

    for (const auto& dev : list) {
        QVariantMap row;
        row.insert(QStringLiteral("id"), QString::fromStdString(dev.id));
        row.insert(QStringLiteral("name"), QString::fromStdString(dev.name));
        row.insert(QStringLiteral("defaultDeviceName"), QString());
        row.insert(QStringLiteral("isDefault"), dev.isDefault);
        row.insert(QStringLiteral("isDefaultAuto"), false);
        out.append(row);
    }
    return out;
}
} // namespace
#endif

NativeLdacController::NativeLdacController(QString settingsFile, QObject* parent)
    : QObject(parent), _settingsFile(std::move(settingsFile)) {
    _loadSettings();
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    _engine = std::make_unique<sony::ldac::NativeLdacEngine>();
    _engine->setPreferredCodec(parsePreferredCodec(_preferredCodec));
    _engine->setAudioDeviceId(_selectedAudioDeviceId.toStdString());
    if (_useIntegratedEngine) {
        sony::transport::registerNativeRfcommProvider(_engine.get());
    }

    QPointer<NativeLdacController> self(this);
    _engine->setStatusCallback([self](const sony::ldac::NativeLdacStatus& snapshot) {
        if (!self) {
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, snapshot]() {
                if (self) {
                    self->_applySnapshot(snapshot);
                }
            },
            Qt::QueuedConnection);
    });

    _telemetryTimer = new QTimer(this);
    _telemetryTimer->setInterval(500);
    connect(_telemetryTimer, &QTimer::timeout, this, [this]() {
        if (_engine && _engineRunning) {
            _applySnapshot(_engine->statusSnapshot());
        }
    });

    _audioRefreshDebounce = new QTimer(this);
    _audioRefreshDebounce->setSingleShot(true);
    _audioRefreshDebounce->setInterval(150);
    connect(_audioRefreshDebounce, &QTimer::timeout, this, [this]() {
        _refreshAudioOutputDevicesAsync();
    });

    _audioEndpointMonitor = std::make_unique<sony::ldac::WasapiOutputDeviceMonitor>();
    _audioEndpointMonitor->start([self]() {
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self]() {
                if (self && !self->_destroying.load(std::memory_order_acquire) && self->_audioRefreshDebounce) {
                    self->_audioRefreshDebounce->start();
                }
            },
            Qt::QueuedConnection);
    });

    _applyWinUsbPackageInfo(
        sony::ldac::inspectWinUsbDriverPackage(QCoreApplication::applicationDirPath().toStdString()));
    _applySnapshot(_engine->statusSnapshot());
#else
    _stateText = QStringLiteral("Unavailable on this build");
#endif
}

NativeLdacController::~NativeLdacController() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    _destroying.store(true, std::memory_order_release);
    if (_audioEndpointMonitor) {
        _audioEndpointMonitor->stop();
    }
    if (_audioRefreshDebounce) {
        _audioRefreshDebounce->stop();
    }
    if (_audioRefreshThread.joinable()) {
        _audioRefreshThread.join();
    }
    if (_probeThread.joinable()) {
        _probeThread.join();
    }
    if (_driverThread.joinable()) {
        _driverThread.join();
    }
    if (_telemetryTimer) {
        _telemetryTimer->stop();
    }
    if (sony::transport::getNativeRfcommProvider() == _engine.get()) {
        sony::transport::registerNativeRfcommProvider(nullptr);
    }
    if (_engine) {
        _engine->setStatusCallback({});
        _engine->stop();
    }
#endif
}

bool NativeLdacController::available() const {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    return true;
#else
    return false;
#endif
}

bool NativeLdacController::useIntegratedEngine() const { return _useIntegratedEngine; }

bool NativeLdacController::engineRunning() const { return _engineRunning; }
bool NativeLdacController::hciReady() const { return _hciReady; }
bool NativeLdacController::scanning() const { return _scanning; }
bool NativeLdacController::connecting() const { return _connecting; }
bool NativeLdacController::streaming() const { return _streaming; }
QString NativeLdacController::stateText() const { return _stateText; }
QString NativeLdacController::lastError() const { return _lastError; }
QString NativeLdacController::localAdapterAddress() const { return _localAdapterAddress; }
QVariantList NativeLdacController::winUsbAdapters() const { return _winUsbAdapters; }
QVariantList NativeLdacController::bluetoothUsbAdapters() const { return _bluetoothUsbAdapters; }

bool NativeLdacController::winUsbInstalled() const {
    if (!_winUsbAdapters.isEmpty()) {
        return true;
    }
    for (const QVariant& entry : _bluetoothUsbAdapters) {
        if (entry.toMap().value(QStringLiteral("usingWinUsb")).toBool()) {
            return true;
        }
    }
    return false;
}

bool NativeLdacController::hasBluetoothUsbAdapter() const {
    return !_bluetoothUsbAdapters.isEmpty() || !_winUsbAdapters.isEmpty();
}

QString NativeLdacController::primaryUsbAdapterInstanceId() const {
    QString fallback;
    for (const QVariant& entry : _bluetoothUsbAdapters) {
        const QVariantMap m = entry.toMap();
        const QString id = m.value(QStringLiteral("instanceId")).toString().trimmed();
        if (id.isEmpty()) {
            continue;
        }
        if (m.value(QStringLiteral("usingWinUsb")).toBool()) {
            return id;
        }
        if (m.value(QStringLiteral("knownBluetooth")).toBool() && fallback.isEmpty()) {
            fallback = id;
        } else if (fallback.isEmpty()) {
            fallback = id;
        }
    }
    return fallback;
}

QString NativeLdacController::primaryUsbAdapterName() const {
    for (const QVariant& entry : _bluetoothUsbAdapters) {
        const QVariantMap m = entry.toMap();
        if (m.value(QStringLiteral("usingWinUsb")).toBool()) {
            return m.value(QStringLiteral("friendlyName")).toString();
        }
    }
    if (!_winUsbAdapters.isEmpty()) {
        return _winUsbAdapters.first().toMap().value(QStringLiteral("friendlyName")).toString();
    }
    if (!_bluetoothUsbAdapters.isEmpty()) {
        return _bluetoothUsbAdapters.first().toMap().value(QStringLiteral("friendlyName")).toString();
    }
    return {};
}

bool NativeLdacController::winUsbDriverReadyOffline() const { return _winUsbDriverReadyOffline; }
bool NativeLdacController::winUsbLocalBundlePresent() const { return _winUsbLocalBundlePresent; }
QString NativeLdacController::winUsbDriverDir() const { return _winUsbDriverDir; }
QString NativeLdacController::winUsbDriverPackageSummary() const { return _winUsbDriverPackageSummary; }
bool NativeLdacController::driverBusy() const { return _driverBusy; }
QString NativeLdacController::driverStatus() const { return _driverStatus; }
QVariantList NativeLdacController::audioOutputDevices() const { return _audioOutputDevices; }
QString NativeLdacController::selectedAudioDeviceId() const { return _selectedAudioDeviceId; }
QVariantList NativeLdacController::discoveredDevices() const { return _discoveredDevices; }
QString NativeLdacController::targetDeviceAddress() const { return _targetDeviceAddress; }
QString NativeLdacController::preferredCodec() const { return _preferredCodec; }
QString NativeLdacController::qualityMode() const { return _qualityMode; }
int NativeLdacController::preferredSampleRate() const { return _preferredSampleRate; }
QString NativeLdacController::activeCodecName() const { return _activeCodecName; }
QString NativeLdacController::activeCodecSummary() const { return _activeCodecSummary; }
int NativeLdacController::activeBitrateKbps() const { return _activeBitrateKbps; }
int NativeLdacController::activeSampleRate() const { return _activeSampleRate; }
qulonglong NativeLdacController::packetsSent() const { return _packetsSent; }

void NativeLdacController::refreshAdaptersAndAudio() {
    refreshAdaptersAndAudioAsync(false);
}

void NativeLdacController::refreshAdaptersAndAudioAsync(bool autoStartAfter) {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_destroying.load(std::memory_order_acquire)) {
        return;
    }
    if (autoStartAfter) {
        _pendingAutoStartAfterProbe.store(true, std::memory_order_release);
    }
    if (_probeInFlight.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    if (_probeThread.joinable()) {
        _probeThread.join();
    }

    QPointer<NativeLdacController> self(this);
    const std::string appDir = QCoreApplication::applicationDirPath().toStdString();
    _probeThread = std::thread([self, appDir]() {
        auto winUsb = sony::ldac::enumerateWinUsbBluetoothAdapters();
        auto btUsb = sony::ldac::enumerateBluetoothUsbAdapters();
        auto pkg = sony::ldac::inspectWinUsbDriverPackage(appDir);
        if (!pkg.hasLocalBundle && pkg.hasInboxWinUsb) {
            (void)sony::ldac::stageLocalWinUsbDriverFiles(appDir);
            pkg = sony::ldac::inspectWinUsbDriverPackage(appDir);
        }
        auto audio = sony::ldac::WasapiLoopbackCapture::enumerateOutputDevices();

        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_probeInFlight.store(false, std::memory_order_release);
            }
            return;
        }

        QMetaObject::invokeMethod(
            self,
            [self,
             winUsb = std::move(winUsb),
             btUsb = std::move(btUsb),
             pkg = std::move(pkg),
             audio = std::move(audio)]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_probeInFlight.store(false, std::memory_order_release);
                self->_applyWinUsbPackageInfo(pkg);
                self->_audioOutputDevices = convertAudioDevices(audio);

                const bool shouldAutoStart = self->_pendingAutoStartAfterProbe.exchange(false, std::memory_order_acq_rel);
                self->syncWinUsbAdaptersState(
                    convertAdapters(winUsb),
                    convertBluetoothUsbAdapters(btUsb),
                    shouldAutoStart || self->_autoStartOnEnable);
            },
            Qt::QueuedConnection);
    });
#else
    Q_UNUSED(autoStartAfter);
#endif
}

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
void NativeLdacController::_refreshAudioOutputDevicesAsync() {
    if (_destroying.load(std::memory_order_acquire)) {
        return;
    }
    if (_audioRefreshInFlight.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    if (_audioRefreshThread.joinable()) {
        _audioRefreshThread.join();
    }

    QPointer<NativeLdacController> self(this);
    _audioRefreshThread = std::thread([self]() {
        auto audio = sony::ldac::WasapiLoopbackCapture::enumerateOutputDevices();
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_audioRefreshInFlight.store(false, std::memory_order_release);
            }
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, audio = std::move(audio)]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_audioRefreshInFlight.store(false, std::memory_order_release);
                const QVariantList updated = convertAudioDevices(audio);
                if (self->_audioOutputDevices != updated) {
                    self->_audioOutputDevices = updated;
                    emit self->stateChanged();
                }
            },
            Qt::QueuedConnection);
    });
}
#endif

void NativeLdacController::installWinUsbDriver(const QString& instanceId) {
    _runDriverOperation(true, instanceId);
}

void NativeLdacController::uninstallWinUsbDriver(const QString& instanceId) {
    _runDriverOperation(false, instanceId);
}

void NativeLdacController::toggleWinUsbDriver(bool enable) {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_driverBusy || _driverInFlight.load(std::memory_order_acquire)) {
        emit stateChanged();
        return;
    }

    if (enable) {
        if (winUsbInstalled()) {
            syncWinUsbAdaptersState(_winUsbAdapters, _bluetoothUsbAdapters, true);
            return;
        }
        QString targetId;
        for (const QVariant& entry : _bluetoothUsbAdapters) {
            const QVariantMap m = entry.toMap();
            if (!m.value(QStringLiteral("usingWinUsb")).toBool() &&
                m.value(QStringLiteral("knownBluetooth")).toBool()) {
                targetId = m.value(QStringLiteral("instanceId")).toString().trimmed();
                if (!targetId.isEmpty()) {
                    break;
                }
            }
        }
        if (targetId.isEmpty()) {
            targetId = primaryUsbAdapterInstanceId();
        }
        if (targetId.isEmpty()) {
            _lastError = QStringLiteral("No USB Bluetooth adapter detected.");
            emit stateChanged();
            refreshAdaptersAndAudioAsync(false);
            return;
        }
        installWinUsbDriver(targetId);
        return;
    }

    if (!winUsbInstalled()) {
        syncWinUsbAdaptersState(_winUsbAdapters, _bluetoothUsbAdapters, false);
        return;
    }

    QString activeId;
    for (const QVariant& entry : _bluetoothUsbAdapters) {
        const QVariantMap m = entry.toMap();
        if (m.value(QStringLiteral("usingWinUsb")).toBool()) {
            activeId = m.value(QStringLiteral("instanceId")).toString().trimmed();
            if (!activeId.isEmpty()) {
                break;
            }
        }
    }
    if (activeId.isEmpty()) {
        _lastError = QStringLiteral("No WinUSB adapter instance ID found to uninstall.");
        emit stateChanged();
        refreshAdaptersAndAudioAsync(false);
        return;
    }
    uninstallWinUsbDriver(activeId);
#else
    Q_UNUSED(enable);
    emit stateChanged();
#endif
}

void NativeLdacController::syncWinUsbAdaptersState(
    const QVariantList& winUsbAdapters,
    const QVariantList& bluetoothUsbAdapters,
    bool allowAutoStart) {
    _winUsbAdapters = winUsbAdapters;
    _bluetoothUsbAdapters = bluetoothUsbAdapters;
    const bool hasWinUsb = winUsbInstalled();
    const bool changed = (_useIntegratedEngine != hasWinUsb);
    _useIntegratedEngine = hasWinUsb;
    if (changed) {
        _saveSettings();
    }

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (hasWinUsb) {
        if (_engine) {
            sony::transport::registerNativeRfcommProvider(_engine.get());
        }
        if (allowAutoStart && !_engineRunning && !_driverBusy) {
            startEngine();
            return;
        }
    } else {
        _pendingAutoStartAfterProbe.store(false, std::memory_order_release);
        if (_engineRunning) {
            stopEngine();
        }
        if (_engine && sony::transport::getNativeRfcommProvider() == _engine.get()) {
            sony::transport::registerNativeRfcommProvider(nullptr);
        }
    }
#else
    Q_UNUSED(allowAutoStart);
#endif
    emit stateChanged();
}

void NativeLdacController::_applyWinUsbPackageInfo(const sony::ldac::WinUsbDriverPackageInfo& pkg) {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    _winUsbDriverDir = QString::fromStdString(pkg.driverDirectory);
    _winUsbLocalBundlePresent = pkg.hasLocalBundle;
    _winUsbDriverReadyOffline = pkg.readyOffline;

    if (pkg.hasLocalBundle) {
        _winUsbDriverPackageSummary =
            QStringLiteral("Offline WinUSB ready in drivers\\winusb");
    } else if (pkg.hasInboxWinUsb) {
        _winUsbDriverPackageSummary =
            QStringLiteral("Windows WinUSB driver ready offline");
    } else {
        _winUsbDriverPackageSummary =
            QStringLiteral("WinUSB driver files not found on this system");
    }
#else
    Q_UNUSED(pkg);
#endif
}

void NativeLdacController::_runDriverOperation(bool install, const QString& instanceId) {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    const QString trimmedId = instanceId.trimmed();
    if (_driverBusy || _driverInFlight.load(std::memory_order_acquire) ||
        !sony::ldac::isValidUsbBluetoothInstanceId(trimmedId.toStdString())) {
        return;
    }

    if (_engineRunning) {
        stopEngine();
    }

    if (_driverThread.joinable()) {
        _driverThread.join();
    }

    _driverBusy = true;
    _lastError.clear();
    _driverStatus = install
        ? QStringLiteral("Installing WinUSB driver...")
        : QStringLiteral("Restoring Windows Bluetooth driver...");
    emit stateChanged();

    _driverInFlight.store(true, std::memory_order_release);
    QPointer<NativeLdacController> self(this);
    const std::string helperExe = QCoreApplication::applicationFilePath().toStdString();
    const std::string targetId = trimmedId.toStdString();
    _driverThread = std::thread([self, helperExe, install, targetId]() {
        const sony::ldac::WinUsbDriverOpResult res =
            sony::ldac::runWinUsbDriverOperationViaUac(helperExe, install, targetId);
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_driverInFlight.store(false, std::memory_order_release);
            }
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, install, res]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_driverInFlight.store(false, std::memory_order_release);
                self->_driverBusy = false;
                if (res.success) {
                    self->_driverStatus = QString::fromStdString(res.message);
                    self->_lastError.clear();
                } else if (res.cancelled) {
                    self->_driverStatus = QString::fromStdString(res.message);
                } else {
                    self->_driverStatus.clear();
                    self->_lastError = QString::fromStdString(res.message);
                }
                self->refreshAdaptersAndAudioAsync(install && res.success);
            },
            Qt::QueuedConnection);
    });
#else
    Q_UNUSED(install);
    Q_UNUSED(instanceId);
#endif
}

void NativeLdacController::setAutoStartOnEnable(bool enabled) {
    _autoStartOnEnable = enabled;
}

void NativeLdacController::autoStartIfConfigured() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    refreshAdaptersAndAudioAsync(true);
#endif
}

void NativeLdacController::setUseIntegratedEngine(bool enabled) {
    if (_useIntegratedEngine == enabled) {
        return;
    }
    _useIntegratedEngine = enabled;
    _saveSettings();
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_useIntegratedEngine) {
        if (_engine) {
            sony::transport::registerNativeRfcommProvider(_engine.get());
        }
        refreshAdaptersAndAudioAsync(_autoStartOnEnable);
    } else {
        _pendingAutoStartAfterProbe.store(false, std::memory_order_release);
        stopEngine();
        if (_engine && sony::transport::getNativeRfcommProvider() == _engine.get()) {
            sony::transport::registerNativeRfcommProvider(nullptr);
        }
        emit stateChanged();
    }
#else
    emit stateChanged();
#endif
}

void NativeLdacController::startEngine() {
    if (!_useIntegratedEngine) {
        setUseIntegratedEngine(true);
    }
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (!_engine) {
        return;
    }
    std::string err;
    if (_engine->start(&err, /*waitForHci=*/false)) {
        if (_telemetryTimer) {
            _telemetryTimer->start();
        }
        _applySnapshot(_engine->statusSnapshot());
    } else {
        _lastError = QString::fromStdString(err);
        _applySnapshot(_engine->statusSnapshot());
    }
#endif
}

void NativeLdacController::stopEngine() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_telemetryTimer) {
        _telemetryTimer->stop();
    }
    if (_engine) {
        _engine->stop();
        _applySnapshot(_engine->statusSnapshot());
    }
#endif
}

void NativeLdacController::startScan() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->startScan();
    }
#endif
}

void NativeLdacController::stopScan() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->stopScan();
    }
#endif
}

void NativeLdacController::connectAndStream(const QString& address) {
    const QString trimmed = address.trimmed();
    if (trimmed.isEmpty()) {
        _lastError = QStringLiteral("Select or enter a target headset Bluetooth MAC address.");
        emit stateChanged();
        return;
    }
    bool allowedSony = sony::transport::hasSonyOui(trimmed.toStdString());
    if (!allowedSony) {
        for (const QVariant& entry : _discoveredDevices) {
            const QString entryAddr = entry.toMap().value(QStringLiteral("address")).toString();
            if (entryAddr.compare(trimmed, Qt::CaseInsensitive) == 0) {
                allowedSony = true;
                break;
            }
        }
    }
    if (!allowedSony) {
        _lastError = QStringLiteral("Only Sony Bluetooth devices are supported (%1 is not a Sony device).").arg(trimmed);
        emit stateChanged();
        return;
    }
    _targetDeviceAddress = trimmed;
    _lastError.clear();
    _connecting = true;
    _streaming = false;
    emit stateChanged();
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->connectAndStream(
            trimmed.toStdString(),
            static_cast<uint32_t>(_preferredSampleRate),
            parseQualityMode(_qualityMode),
            _selectedAudioDeviceId.toStdString());
        _applySnapshot(_engine->statusSnapshot());
    }
#else
    emit stateChanged();
#endif
}

void NativeLdacController::stopStream() {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->stopStream();
    }
#endif
}

void NativeLdacController::unpairDevice(const QString& address) {
    const QString trimmed = address.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    if (_targetDeviceAddress.compare(trimmed, Qt::CaseInsensitive) == 0) {
        _targetDeviceAddress.clear();
    }
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->unpairDevice(trimmed.toStdString());
        _applySnapshot(_engine->statusSnapshot());
    }
#endif
    emit stateChanged();
}

void NativeLdacController::setPreferredCodec(const QString& codec) {
    QString canonical = QStringLiteral("auto");
    const QString c = codec.trimmed().toLower();
    if (c == QLatin1String("ldac") || c == QLatin1String("aac") || c == QLatin1String("sbc")) {
        canonical = c;
    }
    if (_preferredCodec == canonical) {
        return;
    }
    _preferredCodec = canonical;
    ++_lastPreferredCodecGeneration;
    _saveSettings();
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->setPreferredCodec(parsePreferredCodec(canonical));
    }
#endif
    emit stateChanged();
}

void NativeLdacController::setQualityMode(const QString& mode) {
    const QString norm = mode.trimmed().toLower();
    QString canonical = QStringLiteral("sq");
    if (norm == QLatin1String("hq") || norm == QLatin1String("sq") ||
        norm == QLatin1String("mq") || norm == QLatin1String("abr")) {
        canonical = norm;
    }
    if (_qualityMode == canonical) {
        return;
    }
    _qualityMode = canonical;
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->setQualityMode(parseQualityMode(canonical));
    }
#endif
    emit stateChanged();
}

void NativeLdacController::setPreferredSampleRate(int sampleRateHz) {
    int safeRate = 96000;
    if (sampleRateHz == 44100 || sampleRateHz == 48000 ||
        sampleRateHz == 88200 || sampleRateHz == 96000) {
        safeRate = sampleRateHz;
    }
    if (_preferredSampleRate == safeRate) {
        return;
    }
    _preferredSampleRate = safeRate;
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->setPreferredSampleRate(static_cast<uint32_t>(safeRate));
    }
#endif
    emit stateChanged();
}

void NativeLdacController::setSelectedAudioDeviceId(const QString& deviceId) {
    const QString trimmed = deviceId.trimmed();
    if (_selectedAudioDeviceId == trimmed) {
        return;
    }
    _selectedAudioDeviceId = trimmed;
    _saveSettings();
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    if (_engine) {
        _engine->setAudioDeviceId(_selectedAudioDeviceId.toStdString());
    }
#endif
    emit stateChanged();
}

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
void NativeLdacController::_applySnapshot(const sony::ldac::NativeLdacStatus& snapshot) {
    if (snapshot.connectGeneration < _lastConnectGeneration) {
        return;
    }
    _lastConnectGeneration = snapshot.connectGeneration;
    _engineRunning = snapshot.engineRunning;
    _hciReady = snapshot.hciReady;
    _scanning = snapshot.scanning;
    _connecting = snapshot.connecting;
    _streaming = snapshot.streaming;
    _stateText = QString::fromStdString(snapshot.stateText);
    _lastError = QString::fromStdString(snapshot.lastError);
    _localAdapterAddress = QString::fromStdString(snapshot.localAdapterAddress);
    if (!snapshot.targetAddress.empty()) {
        _targetDeviceAddress = QString::fromStdString(snapshot.targetAddress);
    }
    if (snapshot.preferredCodecGeneration >= _lastPreferredCodecGeneration) {
        _lastPreferredCodecGeneration = snapshot.preferredCodecGeneration;
        _preferredCodec = preferredCodecToString(snapshot.preferredCodec);
    }
    _qualityMode = qualityModeToString(snapshot.qualityMode);
    if (snapshot.preferredSampleRateHz != 0u) {
        _preferredSampleRate = static_cast<int>(snapshot.preferredSampleRateHz);
    }
    _activeCodecName = activeCodecToString(snapshot.activeCodec);
    _activeCodecSummary = QString::fromStdString(snapshot.activeCodecSummary);
    _activeBitrateKbps = static_cast<int>(snapshot.activeBitrateKbps);
    _activeSampleRate = static_cast<int>(snapshot.activeSampleRateHz);
    _packetsSent = static_cast<qulonglong>(snapshot.packetsSent);
    if (!snapshot.winUsbAdapters.empty()) {
        _winUsbAdapters = convertAdapters(snapshot.winUsbAdapters);
    }
    if (!snapshot.audioOutputDevices.empty()) {
        _audioOutputDevices = convertAudioDevices(snapshot.audioOutputDevices);
    }

    _discoveredDevices.clear();
    _discoveredDevices.reserve(static_cast<qsizetype>(snapshot.discoveredDevices.size()));
    for (const auto& d : snapshot.discoveredDevices) {
        if (!d.isSonyCandidate) {
            continue;
        }
        QVariantMap row;
        row.insert(QStringLiteral("address"), QString::fromStdString(d.address));
        row.insert(QStringLiteral("name"), d.name.empty() ? QString::fromStdString(d.address)
                                                          : QString::fromStdString(d.name));
        row.insert(QStringLiteral("rssi"), d.rssi);
        row.insert(QStringLiteral("supportsAudioSink"), d.supportsAudioSink);
        row.insert(QStringLiteral("paired"), d.paired);
        row.insert(QStringLiteral("fromInquiry"), d.seenInInquiry);
        _discoveredDevices.append(row);
    }

    emit stateChanged();
}
#endif

void NativeLdacController::_loadSettings() {
    auto s = createLdacSettings(_settingsFile);
    _useIntegratedEngine = s->value(QStringLiteral("ldac/useIntegratedEngine"), false).toBool();
    const QString rawCodec = s->value(QStringLiteral("ldac/preferredCodec"), QStringLiteral("auto")).toString().trimmed().toLower();
    if (rawCodec == QLatin1String("ldac") || rawCodec == QLatin1String("aac") || rawCodec == QLatin1String("sbc")) {
        _preferredCodec = rawCodec;
    } else {
        _preferredCodec = QStringLiteral("auto");
    }
    _selectedAudioDeviceId = s->value(QStringLiteral("ldac/audioDeviceId"), QString()).toString().trimmed();
}

void NativeLdacController::_saveSettings() const {
    auto s = createLdacSettings(_settingsFile);
    s->setValue(QStringLiteral("ldac/useIntegratedEngine"), _useIntegratedEngine);
    s->setValue(QStringLiteral("ldac/preferredCodec"), _preferredCodec);
    s->setValue(QStringLiteral("ldac/audioDeviceId"), _selectedAudioDeviceId);
    s->sync();
}

} // namespace sony::devicecenter
