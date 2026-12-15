#include "SonyDiscoveryMonitor.h"
#include "DeviceCenterController.h"
#include "NativeLdacController.h"

#include "sony/transport/IDeviceDiscovery.h"
#include "sony/transport/SonyDeviceFilter.h"

#include <QDateTime>
#include <QMetaObject>
#include <QPointer>
#include <QSettings>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <memory>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2bth.h>
#include <windows.h>
#include <bluetoothapis.h>
#endif

namespace sony::devicecenter {

namespace {
constexpr int kAutoScanIntervalMs = 18000;
constexpr int kInitialScanDelayMs = 3000;
constexpr qint64 kNotificationCooldownMs = 300000; // 5 minutes per device

std::unique_ptr<QSettings> createDiscoverySettings(const QString& settingsFile) {
    if (!settingsFile.isEmpty()) {
        return std::make_unique<QSettings>(settingsFile, QSettings::IniFormat);
    }
    return std::make_unique<QSettings>(QStringLiteral("SonyBridge"), QStringLiteral("SonyDeviceCenter"));
}

#if defined(Q_OS_WIN)
QString formatBthAddress(const BLUETOOTH_ADDRESS& addr) {
    return QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(addr.rgBytes[5], 2, 16, QLatin1Char('0'))
        .arg(addr.rgBytes[4], 2, 16, QLatin1Char('0'))
        .arg(addr.rgBytes[3], 2, 16, QLatin1Char('0'))
        .arg(addr.rgBytes[2], 2, 16, QLatin1Char('0'))
        .arg(addr.rgBytes[1], 2, 16, QLatin1Char('0'))
        .arg(addr.rgBytes[0], 2, 16, QLatin1Char('0'))
        .toUpper();
}

bool parseMacToBthAddress(const QString& mac, BTH_ADDR& outAddr) {
    const QString norm = SonyDiscoveryMonitor::normalizeAddress(mac);
    const QStringList parts = norm.split(QLatin1Char(':'));
    if (parts.size() != 6) {
        return false;
    }
    BLUETOOTH_ADDRESS addr{};
    for (int i = 0; i < 6; ++i) {
        bool ok = false;
        const unsigned int byteVal = parts[5 - i].toUInt(&ok, 16);
        if (!ok || byteVal > 0xFFu) {
            return false;
        }
        addr.rgBytes[i] = static_cast<BYTE>(byteVal);
    }
    outAddr = addr.ullLong;
    return true;
}

std::vector<NearbySonyCandidate> scanWindowsBluetoothInquiry() {
    std::vector<NearbySonyCandidate> found;

    FILETIME inquiryStartFt{};
    GetSystemTimeAsFileTime(&inquiryStartFt);
    const ULONGLONG startTicks =
        (static_cast<ULONGLONG>(inquiryStartFt.dwHighDateTime) << 32) | inquiryStartFt.dwLowDateTime;
    // Allow 5s clock tolerance; Windows updates stLastSeen on actively inquired paired devices.
    const ULONGLONG inquiryThresholdTicks = (startTicks > 50000000ULL) ? (startTicks - 50000000ULL) : 0ULL;

    HANDLE radio = nullptr;
    BLUETOOTH_FIND_RADIO_PARAMS radioParams{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
    HBLUETOOTH_RADIO_FIND radioFind = BluetoothFindFirstRadio(&radioParams, &radio);
    if (!radioFind) {
        return found;
    }

    do {
        BLUETOOTH_DEVICE_SEARCH_PARAMS search{};
        search.dwSize = sizeof(search);
        search.hRadio = radio;
        search.fReturnAuthenticated = TRUE;
        search.fReturnRemembered = TRUE;
        search.fReturnUnknown = TRUE;
        search.fReturnConnected = FALSE;
        search.fIssueInquiry = TRUE;
        search.cTimeoutMultiplier = 4; // ~5.12 seconds active inquiry

        BLUETOOTH_DEVICE_INFO devInfo{};
        devInfo.dwSize = sizeof(devInfo);
        HBLUETOOTH_DEVICE_FIND devFind = BluetoothFindFirstDevice(&search, &devInfo);
        if (devFind) {
            do {
                const bool isPaired = (devInfo.fAuthenticated != FALSE) || (devInfo.fRemembered != FALSE);
                if (isPaired) {
                    FILETIME seenFt{};
                    if (!SystemTimeToFileTime(&devInfo.stLastSeen, &seenFt)) {
                        continue;
                    }
                    const ULONGLONG seenTicks =
                        (static_cast<ULONGLONG>(seenFt.dwHighDateTime) << 32) | seenFt.dwLowDateTime;
                    if (seenTicks < inquiryThresholdTicks) {
                        continue;
                    }
                }

                NearbySonyCandidate item;
                item.name = QString::fromWCharArray(devInfo.szName).trimmed();
                item.address = formatBthAddress(devInfo.Address);
                item.paired = isPaired;
                item.connected = (devInfo.fConnected != FALSE);
                item.fromInquiry = true;
                found.push_back(std::move(item));
            } while (BluetoothFindNextDevice(devFind, &devInfo));
            BluetoothFindDeviceClose(devFind);
        }

        CloseHandle(radio);
        radio = nullptr;
    } while (BluetoothFindNextRadio(radioFind, &radio));

    BluetoothFindRadioClose(radioFind);
    return found;
}

PairOperationResult pairWindowsBluetoothDevice(const QString& address, const QString& name) {
    PairOperationResult res;
    BTH_ADDR btAddr = 0;
    if (!parseMacToBthAddress(address, btAddr)) {
        res.error = QStringLiteral("Invalid Bluetooth MAC address: %1").arg(address);
        return res;
    }

    HANDLE radio = nullptr;
    BLUETOOTH_FIND_RADIO_PARAMS radioParams{sizeof(BLUETOOTH_FIND_RADIO_PARAMS)};
    HBLUETOOTH_RADIO_FIND radioFind = BluetoothFindFirstRadio(&radioParams, &radio);
    if (!radioFind || !radio) {
        if (radioFind) {
            BluetoothFindRadioClose(radioFind);
        }
        res.error = QStringLiteral("No Windows Bluetooth radio available for pairing.");
        return res;
    }

    BLUETOOTH_DEVICE_INFO devInfo{};
    devInfo.dwSize = sizeof(devInfo);
    devInfo.Address.ullLong = btAddr;
    if (!name.isEmpty()) {
        const QString clipped = name.left(BLUETOOTH_MAX_NAME_SIZE - 1);
        clipped.toWCharArray(devInfo.szName);
        devInfo.szName[clipped.size()] = L'\0';
    }

    // Read current info in case Windows already has metadata or authentication state.
    BluetoothGetDeviceInfo(radio, &devInfo);
    DWORD authRc = ERROR_SUCCESS;
    if (!devInfo.fAuthenticated) {
        authRc = BluetoothAuthenticateDeviceEx(
            nullptr,
            radio,
            &devInfo,
            nullptr,
            MITMProtectionNotRequired);
    }

    CloseHandle(radio);
    BluetoothFindRadioClose(radioFind);

    if (authRc == ERROR_SUCCESS || authRc == ERROR_NO_MORE_ITEMS) {
        res.success = true;
        return res;
    }
    if (authRc == ERROR_CANCELLED) {
        res.error = QStringLiteral("Pairing cancelled by user.");
    } else {
        res.error = QStringLiteral("Windows Bluetooth pairing failed (error %1).").arg(authRc);
    }
    return res;
}

PairOperationResult unpairWindowsBluetoothDevice(const QString& address) {
    PairOperationResult res;
    BTH_ADDR btAddr = 0;
    if (!parseMacToBthAddress(address, btAddr)) {
        res.error = QStringLiteral("Invalid Bluetooth MAC address: %1").arg(address);
        return res;
    }

    BLUETOOTH_ADDRESS bthAddr{};
    bthAddr.ullLong = btAddr;
    const DWORD rc = BluetoothRemoveDevice(&bthAddr);
    if (rc == ERROR_SUCCESS || rc == ERROR_NOT_FOUND) {
        res.success = true;
        return res;
    }
    res.error = QStringLiteral("Windows Bluetooth unpair failed (error %1).").arg(rc);
    return res;
}
#endif
} // namespace

SonyDiscoveryMonitor::SonyDiscoveryMonitor(
    DeviceCenterController* controller,
    NativeLdacController* nativeLdac,
    QString settingsFile,
    ScanBackend scanBackend,
    PairBackend pairBackend,
    QObject* parent,
    UnpairBackend unpairBackend)
    : QObject(parent),
      _controller(controller),
      _nativeLdac(nativeLdac),
      _settingsFile(std::move(settingsFile)),
      _hasCustomScanBackend(static_cast<bool>(scanBackend)),
      _hasCustomPairBackend(static_cast<bool>(pairBackend)),
      _hasCustomUnpairBackend(static_cast<bool>(unpairBackend)) {
    _loadSettings();

    if (scanBackend) {
        _scanBackend = std::move(scanBackend);
    } else {
        _scanBackend = []() -> std::vector<NearbySonyCandidate> {
#if defined(Q_OS_WIN)
            return scanWindowsBluetoothInquiry();
#else
            return {};
#endif
        };
    }

    if (pairBackend) {
        _pairBackend = std::move(pairBackend);
    } else {
        _pairBackend = [](const QString& address, const QString& name) -> PairOperationResult {
#if defined(Q_OS_WIN)
            return pairWindowsBluetoothDevice(address, name);
#else
            Q_UNUSED(address);
            Q_UNUSED(name);
            return PairOperationResult{false, QStringLiteral("Active OS pairing is only implemented on Windows.")};
#endif
        };
    }

    if (unpairBackend) {
        _unpairBackend = std::move(unpairBackend);
    } else {
        _unpairBackend = [](const QString& address, const QString&) -> PairOperationResult {
#if defined(Q_OS_WIN)
            return unpairWindowsBluetoothDevice(address);
#else
            Q_UNUSED(address);
            return PairOperationResult{false, QStringLiteral("Active OS unpairing is only implemented on Windows.")};
#endif
        };
    }

    if (_nativeLdac) {
        _lastNativeHciReady = _nativeLdac->hciReady();
        _lastNativeStreaming = _nativeLdac->streaming();
        _lastNativeStreamingAddress = normalizeAddress(_nativeLdac->targetDeviceAddress());
        connect(_nativeLdac, &NativeLdacController::stateChanged, this, [this]() {
            const bool hciReady = _nativeLdac->hciReady();
            const bool becameReady = !_lastNativeHciReady && hciReady;
            _lastNativeHciReady = hciReady;

            if (_nativeLdac->useIntegratedEngine() && hciReady) {
                if (becameReady && _autoScanEnabled && !_hasCustomScanBackend) {
                    if (_controller) {
                        _controller->refreshDiscoveredDevices();
                    }
                    _autoScanTick();
                }

                std::vector<NearbySonyCandidate> btstackFound;
                QString discoverySig;
                const QVariantList discovered = _nativeLdac->discoveredDevices();
                for (const QVariant& entry : discovered) {
                    const QVariantMap map = entry.toMap();
                    NearbySonyCandidate item;
                    item.name = map.value(QStringLiteral("name")).toString();
                    item.address = map.value(QStringLiteral("address")).toString();
                    item.paired = map.value(QStringLiteral("paired")).toBool();
                    item.connected = false;
                    item.fromInquiry = map.value(QStringLiteral("fromInquiry"), false).toBool();
                    if (!item.address.isEmpty()) {
                        discoverySig += item.address + QLatin1Char('|') + item.name + QLatin1Char('|') +
                                        (item.paired ? QLatin1Char('1') : QLatin1Char('0')) + QLatin1Char(';');
                        btstackFound.push_back(std::move(item));
                    }
                }
                if (!btstackFound.empty()) {
                    evaluateDiscoveredDevices(btstackFound);
                }
                const qsizetype count = discovered.size();
                if (count != _lastNativeDiscoveredCount || discoverySig != _lastNativeDiscoveredSignature) {
                    _lastNativeDiscoveredCount = count;
                    _lastNativeDiscoveredSignature = discoverySig;
                    if (_controller) {
                        _controller->refreshDiscoveredDevices();
                    }
                }

                bool handledPendingPairStream = false;
                if (!_pendingNativePairAddress.isEmpty()) {
                    const QString targetAddr = normalizeAddress(_nativeLdac->targetDeviceAddress());
                    const QString errText = _nativeLdac->lastError().trimmed();
                    if (!errText.isEmpty() && targetAddr == _pendingNativePairAddress) {
                        if (_nativePairTimeoutTimer) {
                            _nativePairTimeoutTimer->stop();
                        }
                        const QString addr = _pendingNativePairAddress;
                        const QString name = _pendingNativePairName;
                        _pendingNativePairAddress.clear();
                        _pendingNativePairName.clear();
                        _finishPairResult(addr, name, PairOperationResult{false, errText});
                    } else if (_nativeLdac->streaming() && targetAddr == _pendingNativePairAddress) {
                        if (_nativePairTimeoutTimer) {
                            _nativePairTimeoutTimer->stop();
                        }
                        const QString addr = _pendingNativePairAddress;
                        const QString name = _pendingNativePairName;
                        _pendingNativePairAddress.clear();
                        _pendingNativePairName.clear();
                        _lastNativeStreaming = true;
                        _lastNativeStreamingAddress = targetAddr;
                        handledPendingPairStream = true;
                        _finishPairResult(addr, name, PairOperationResult{true, {}});
                    } else if (targetAddr == _pendingNativePairAddress &&
                               !_nativeLdac->stateText().trimmed().isEmpty()) {
                        const QString nextStatus = _nativeLdac->stateText().trimmed();
                        if (_pairingStatus != nextStatus) {
                            _pairingStatus = nextStatus;
                            emit stateChanged();
                        }
                    }
                }

                if (_pendingNativePairAddress.isEmpty() && !handledPendingPairStream) {
                    syncControllerWithNativeStream(
                        _nativeLdac->streaming(),
                        _nativeLdac->targetDeviceAddress());
                }
            } else {
                _lastNativeStreaming = false;
                _lastNativeStreamingAddress.clear();
            }
        });
    }

    _nativePairTimeoutTimer = new QTimer(this);
    _nativePairTimeoutTimer->setSingleShot(true);
    connect(_nativePairTimeoutTimer, &QTimer::timeout, this, [this]() {
        if (_pendingNativePairAddress.isEmpty() || _destroying.load(std::memory_order_acquire)) {
            return;
        }
        const QString addr = _pendingNativePairAddress;
        const QString name = _pendingNativePairName;
        _pendingNativePairAddress.clear();
        _pendingNativePairName.clear();
        QString errMsg = (_nativeLdac && !_nativeLdac->lastError().trimmed().isEmpty())
            ? _nativeLdac->lastError().trimmed()
            : QStringLiteral("Timed out connecting A2DP audio to %1. Ensure the headset is powered on and in pairing mode.").arg(name);
        _finishPairResult(addr, name, PairOperationResult{false, errMsg});
    });

    if (_controller) {
        _lastControllerConnected = _controller->isConnected();
        _lastConnectedAddress = normalizeAddress(_controller->deviceAddress());
        connect(_controller, &DeviceCenterController::stateChanged, this, [this]() {
            const bool nowConnected = _controller->isConnected();
            const QString nowAddr = normalizeAddress(_controller->deviceAddress());
            if (_lastControllerConnected && !nowConnected && !_lastConnectedAddress.isEmpty()) {
                _dismissedAddresses.remove(_lastConnectedAddress);
                _notifiedAtMs.remove(_lastConnectedAddress);
            }
            if (nowConnected && !nowAddr.isEmpty()) {
                _lastConnectedAddress = nowAddr;
            }
            _lastControllerConnected = nowConnected;
        });
    }

    _scanTimer = new QTimer(this);
    _scanTimer->setInterval(kAutoScanIntervalMs);
    connect(_scanTimer, &QTimer::timeout, this, &SonyDiscoveryMonitor::_autoScanTick);
    _syncTimer();

    if (_autoScanEnabled && !_hasCustomScanBackend) {
        QTimer::singleShot(kInitialScanDelayMs, this, &SonyDiscoveryMonitor::_autoScanTick);
    }
}

SonyDiscoveryMonitor::~SonyDiscoveryMonitor() {
    _destroying.store(true, std::memory_order_release);
    if (_scanTimer) {
        _scanTimer->stop();
    }
    if (_nativePairTimeoutTimer) {
        _nativePairTimeoutTimer->stop();
    }
    _pendingNativePairAddress.clear();
    _pendingNativePairName.clear();
    _joinWorker(_scanThread);
    _joinWorker(_pairThread);
}

bool SonyDiscoveryMonitor::autoScanEnabled() const { return _autoScanEnabled; }
bool SonyDiscoveryMonitor::mainWindowVisible() const { return _mainWindowVisible; }
bool SonyDiscoveryMonitor::scanning() const { return _scanning; }
bool SonyDiscoveryMonitor::hasPendingDevice() const { return !_pendingDeviceAddress.isEmpty(); }
QString SonyDiscoveryMonitor::pendingDeviceName() const { return _pendingDeviceName; }
QString SonyDiscoveryMonitor::pendingDeviceAddress() const { return _pendingDeviceAddress; }
bool SonyDiscoveryMonitor::pendingDevicePaired() const { return _pendingDevicePaired; }
bool SonyDiscoveryMonitor::pairingBusy() const { return _pairingBusy; }
QString SonyDiscoveryMonitor::pairingStatus() const { return _pairingStatus; }
QString SonyDiscoveryMonitor::pairingError() const { return _pairingError; }
QVariantList SonyDiscoveryMonitor::nearbyDevices() const { return _nearbyDevices; }

void SonyDiscoveryMonitor::setAutoScanEnabled(bool enabled) {
    if (_autoScanEnabled == enabled) {
        return;
    }
    _autoScanEnabled = enabled;
    _saveSettings();
    _syncTimer();
    emit stateChanged();
}

void SonyDiscoveryMonitor::setMainWindowVisible(bool visible) {
    if (_mainWindowVisible == visible) {
        return;
    }
    _mainWindowVisible = visible;
    emit stateChanged();
}

void SonyDiscoveryMonitor::scanNow() {
    _dismissedAddresses.clear();
    _notifiedAtMs.clear();
    _autoScanTick();
}

void SonyDiscoveryMonitor::_autoScanTick() {
    if (_destroying.load(std::memory_order_acquire) || _scanning || _scanInFlight.load(std::memory_order_acquire)) {
        return;
    }

    // If the user explicitly enabled and started the built-in WinUSB BTstack engine, trigger BTstack inquiry instead.
    if (!_hasCustomScanBackend && _nativeLdac &&
        _nativeLdac->useIntegratedEngine() && _nativeLdac->hciReady()) {
        if (!_pairingBusy &&
            _pendingNativePairAddress.isEmpty() &&
            !_nativeLdac->connecting() &&
            !_nativeLdac->streaming() &&
            !_nativeLdac->scanning()) {
            _nativeLdac->startScan();
        }
        return;
    }

    if (_hasCustomScanBackend) {
        _scanning = true;
        emit stateChanged();
        const auto candidates = _scanBackend();
        _scanning = false;
        evaluateDiscoveredDevices(candidates);
        return;
    }

    _joinWorker(_scanThread);
    _scanInFlight.store(true, std::memory_order_release);
    _scanning = true;
    emit stateChanged();

    QPointer<SonyDiscoveryMonitor> self(this);
    auto backend = _scanBackend;
    _scanThread = std::thread([self, backend = std::move(backend)]() {
        std::vector<NearbySonyCandidate> found;
        try {
            if (backend) {
                found = backend();
            }
        } catch (...) {
        }
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_scanInFlight.store(false, std::memory_order_release);
            }
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, found = std::move(found)]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_scanInFlight.store(false, std::memory_order_release);
                self->_scanning = false;
                self->evaluateDiscoveredDevices(found);
            },
            Qt::QueuedConnection);
    });
}

void SonyDiscoveryMonitor::evaluateDiscoveredDevices(
    const std::vector<NearbySonyCandidate>& candidates,
    qint64 nowMs) {
    const qint64 tsMs = (nowMs >= 0) ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString connectedMac = (_controller && _controller->isConnected())
        ? normalizeAddress(_controller->deviceAddress())
        : QString{};

    QVariantList sonyNearby;
    NearbySonyCandidate bestNotifyCandidate;
    bool foundNotifyCandidate = false;
    bool pendingBecameActive = !_pendingDeviceAddress.isEmpty() && !connectedMac.isEmpty() &&
                               _pendingDeviceAddress == connectedMac;

    for (const auto& item : candidates) {
        const QString normAddr = normalizeAddress(item.address);
        if (normAddr.isEmpty()) {
            continue;
        }

        sony::transport::DiscoveredDevice transportDev;
        transportDev.name = item.name.toStdString();
        transportDev.address = sony::transport::DeviceAddress(normAddr.toStdString());
        transportDev.paired = item.paired;
        transportDev.connected = item.connected;
        if (!sony::transport::isSonyCandidate(transportDev)) {
            continue;
        }

        const QString displayName = item.name.trimmed().isEmpty() ? normAddr : item.name.trimmed();
        const bool isCurrentlyActive = (!connectedMac.isEmpty() && normAddr == connectedMac) || item.connected;
        if (isCurrentlyActive && !_pendingDeviceAddress.isEmpty() && normAddr == _pendingDeviceAddress) {
            pendingBecameActive = true;
        }

        QVariantMap row;
        row.insert(QStringLiteral("name"), displayName);
        row.insert(QStringLiteral("address"), normAddr);
        row.insert(QStringLiteral("paired"), item.paired);
        row.insert(QStringLiteral("connected"), isCurrentlyActive);
        sonyNearby.append(row);

        if (isCurrentlyActive || _dismissedAddresses.contains(normAddr)) {
            continue;
        }

        if (!item.paired || item.fromInquiry) {
            if (!foundNotifyCandidate || (!item.paired && bestNotifyCandidate.paired)) {
                bestNotifyCandidate = item;
                bestNotifyCandidate.name = displayName;
                bestNotifyCandidate.address = normAddr;
                foundNotifyCandidate = true;
            }
        }
    }

    _nearbyDevices = sonyNearby;

    if (foundNotifyCandidate) {
        const QString prevPendingAddr = _pendingDeviceAddress;
        const bool prevPendingPaired = _pendingDevicePaired;
        _pendingDeviceName = bestNotifyCandidate.name;
        _pendingDeviceAddress = bestNotifyCandidate.address;
        _pendingDevicePaired = bestNotifyCandidate.paired;

        const bool isNewPending =
            (prevPendingAddr != bestNotifyCandidate.address) || (prevPendingPaired != bestNotifyCandidate.paired);
        const bool inCooldown = _notifiedAtMs.contains(bestNotifyCandidate.address) &&
                                (tsMs - _notifiedAtMs.value(bestNotifyCandidate.address)) < kNotificationCooldownMs;

        emit stateChanged();
        if (isNewPending || !inCooldown) {
            emit sonyDeviceDiscovered(
                bestNotifyCandidate.name,
                bestNotifyCandidate.address,
                bestNotifyCandidate.paired);
        }

        // Only raise an OS tray popup notification when the main window is minimized / hidden to tray.
        // Never auto-pair or auto-connect; the user explicitly clicks the notification or in-app action.
        if (!_mainWindowVisible && !inCooldown) {
            _notifiedAtMs.insert(bestNotifyCandidate.address, tsMs);

            const QString titleKey = bestNotifyCandidate.paired
                ? QStringLiteral("scanner_notif_title_reconnect")
                : QStringLiteral("scanner_notif_title");
            const QString bodyKey = bestNotifyCandidate.paired
                ? QStringLiteral("scanner_notif_body_reconnect")
                : QStringLiteral("scanner_notif_body");
            const QString defaultTitle = bestNotifyCandidate.paired
                ? QStringLiteral("Sony Device in Pairing Mode")
                : QStringLiteral("Sony Device Found");
            const QString defaultBody = bestNotifyCandidate.paired
                ? QStringLiteral("%1 (%2) detected in pairing mode. Click to reconnect.")
                : QStringLiteral("%1 (%2) detected nearby. Click to pair and connect.");

            const QString title = _controller ? _controller->t(titleKey) : defaultTitle;
            const QString bodyTpl = _controller ? _controller->t(bodyKey) : defaultBody;
            const QString body = bodyTpl.arg(bestNotifyCandidate.name, bestNotifyCandidate.address);
            emit notificationRequested(title, body);
        }
        return;
    }

    if (pendingBecameActive) {
        _pendingDeviceName.clear();
        _pendingDeviceAddress.clear();
        _pendingDevicePaired = false;
    }

    emit stateChanged();
}

void SonyDiscoveryMonitor::pairPendingDevice() {
    if (_pendingDeviceAddress.isEmpty()) {
        return;
    }
    pairDevice(_pendingDeviceAddress, _pendingDeviceName);
}

void SonyDiscoveryMonitor::pairDevice(const QString& address, const QString& name) {
    const QString normAddr = normalizeAddress(address);
    if (normAddr.isEmpty() || _pairingBusy || _pairInFlight.load(std::memory_order_acquire)) {
        return;
    }

    QString checkName = name.trimmed();
    if (checkName.isEmpty()) {
        for (const QVariant& entry : _nearbyDevices) {
            const QVariantMap row = entry.toMap();
            if (row.value(QStringLiteral("address")).toString().compare(normAddr, Qt::CaseInsensitive) == 0) {
                checkName = row.value(QStringLiteral("name")).toString().trimmed();
                break;
            }
        }
    }

    const QString displayName = checkName.isEmpty() ? normAddr : checkName;

    sony::transport::DiscoveredDevice candidate;
    candidate.name = checkName.toStdString();
    candidate.address = sony::transport::DeviceAddress(normAddr.toStdString());
    if (!sony::transport::isSonyCandidate(candidate)) {
        _pairingBusy = false;
        _pairingStatus.clear();
        _pairingError = QStringLiteral("Only Sony Bluetooth devices can be paired (%1).").arg(displayName);
        emit stateChanged();
        return;
    }

    _pairingBusy = true;
    _pairingError.clear();
    _pairingStatus = _controller
        ? _controller->t(QStringLiteral("scanner_pairing")).arg(displayName)
        : QStringLiteral("Pairing %1...").arg(displayName);
    emit stateChanged();

    // If built-in BTstack engine owns the adapter and no custom test backend was injected,
    // establish A2DP audio + pairing first and only open Sony RFCOMM control once A2DP is ready.
    if (!_hasCustomPairBackend && _nativeLdac &&
        _nativeLdac->useIntegratedEngine() && _nativeLdac->hciReady()) {
        _pendingNativePairAddress = normAddr;
        _pendingNativePairName = displayName;
        if (_nativePairTimeoutTimer) {
            _nativePairTimeoutTimer->start(40000);
        }
        _nativeLdac->connectAndStream(normAddr);
        return;
    }

    if (_hasCustomPairBackend) {
        const auto res = _pairBackend(normAddr, displayName);
        _finishPairResult(normAddr, displayName, res);
        return;
    }

    _joinWorker(_pairThread);
    _pairInFlight.store(true, std::memory_order_release);
    QPointer<SonyDiscoveryMonitor> self(this);
    auto backend = _pairBackend;
    _pairThread = std::thread([self, backend = std::move(backend), normAddr, displayName]() {
        PairOperationResult res;
        try {
            res = backend
                ? backend(normAddr, displayName)
                : PairOperationResult{false, QStringLiteral("No pairing backend configured.")};
        } catch (const std::exception& ex) {
            res = PairOperationResult{false, QString::fromUtf8(ex.what())};
        } catch (...) {
            res = PairOperationResult{false, QStringLiteral("Unexpected pairing error.")};
        }
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_pairInFlight.store(false, std::memory_order_release);
            }
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, normAddr, displayName, res]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_pairInFlight.store(false, std::memory_order_release);
                self->_finishPairResult(normAddr, displayName, res);
            },
            Qt::QueuedConnection);
    });
}

void SonyDiscoveryMonitor::unpairDevice(const QString& address, const QString& name) {
    const QString normAddr = normalizeAddress(address);
    if (normAddr.isEmpty() || _pairingBusy || _pairInFlight.load(std::memory_order_acquire)) {
        return;
    }

    QString displayName = name.trimmed();
    if (displayName.isEmpty()) {
        displayName = normAddr;
    }

    if (_controller && _controller->isConnected() &&
        _controller->deviceAddress().compare(normAddr, Qt::CaseInsensitive) == 0) {
        _controller->disconnectDevice();
    }

    if (_nativePairTimeoutTimer) {
        _nativePairTimeoutTimer->stop();
    }
    if (_pendingNativePairAddress == normAddr) {
        _pendingNativePairAddress.clear();
        _pendingNativePairName.clear();
    }

    _dismissedAddresses.remove(normAddr);
    _notifiedAtMs.remove(normAddr);
    if (normalizeAddress(_pendingDeviceAddress) == normAddr) {
        _pendingDeviceAddress.clear();
        _pendingDeviceName.clear();
        _pendingDevicePaired = false;
    }

    _pairingBusy = true;
    _pairingError.clear();
    _pairingStatus = _controller
        ? _controller->t(QStringLiteral("scanner_unpairing")).arg(displayName)
        : QStringLiteral("Unpairing %1...").arg(displayName);
    emit stateChanged();

    if (!_hasCustomUnpairBackend && _nativeLdac &&
        _nativeLdac->useIntegratedEngine() && _nativeLdac->hciReady()) {
        _nativeLdac->unpairDevice(normAddr);
        _finishUnpairResult(normAddr, displayName, PairOperationResult{true, {}});
        return;
    }

    if (_hasCustomUnpairBackend) {
        const auto res = _unpairBackend(normAddr, displayName);
        _finishUnpairResult(normAddr, displayName, res);
        return;
    }

    _joinWorker(_pairThread);
    _pairInFlight.store(true, std::memory_order_release);
    QPointer<SonyDiscoveryMonitor> self(this);
    auto backend = _unpairBackend;
    _pairThread = std::thread([self, backend = std::move(backend), normAddr, displayName]() {
        PairOperationResult res;
        try {
            res = backend
                ? backend(normAddr, displayName)
                : PairOperationResult{false, QStringLiteral("No unpairing backend configured.")};
        } catch (const std::exception& ex) {
            res = PairOperationResult{false, QString::fromUtf8(ex.what())};
        } catch (...) {
            res = PairOperationResult{false, QStringLiteral("Unexpected unpairing error.")};
        }
        if (!self || self->_destroying.load(std::memory_order_acquire)) {
            if (self) {
                self->_pairInFlight.store(false, std::memory_order_release);
            }
            return;
        }
        QMetaObject::invokeMethod(
            self,
            [self, normAddr, displayName, res]() {
                if (!self || self->_destroying.load(std::memory_order_acquire)) {
                    return;
                }
                self->_pairInFlight.store(false, std::memory_order_release);
                self->_finishUnpairResult(normAddr, displayName, res);
            },
            Qt::QueuedConnection);
    });
}

void SonyDiscoveryMonitor::dismissPendingDevice() {
    if (!_pendingDeviceAddress.isEmpty()) {
        _dismissedAddresses.insert(_pendingDeviceAddress);
    }
    _pendingDeviceAddress.clear();
    _pendingDeviceName.clear();
    _pendingDevicePaired = false;
    _pairingError.clear();
    _pairingStatus.clear();
    emit stateChanged();
}

void SonyDiscoveryMonitor::syncControllerWithNativeStream(
    bool streaming,
    const QString& targetAddress,
    const QString& preferredName,
    int delayMs) {
    const QString normTarget = normalizeAddress(targetAddress);
    if (!streaming || normTarget.isEmpty()) {
        _lastNativeStreaming = false;
        _lastNativeStreamingAddress.clear();
        return;
    }

    const bool transitioned = (!_lastNativeStreaming || _lastNativeStreamingAddress != normTarget);
    _lastNativeStreaming = true;
    _lastNativeStreamingAddress = normTarget;

    if (!transitioned || !_controller || _autoRfcommSyncScheduled) {
        return;
    }
    if (_controller->isConnected() && normalizeAddress(_controller->deviceAddress()) == normTarget) {
        return;
    }

    auto resolveNameFromList = [&normTarget](const QVariantList& entries) -> QString {
        for (const QVariant& entry : entries) {
            const QVariantMap map = entry.toMap();
            if (normalizeAddress(map.value(QStringLiteral("address")).toString()) == normTarget) {
                const QString candidate = map.value(QStringLiteral("name")).toString().trimmed();
                if (!candidate.isEmpty() && candidate != QStringLiteral("Unknown")) {
                    return candidate;
                }
            }
        }
        return {};
    };

    QString resolvedName = preferredName.trimmed();
    if (resolvedName.isEmpty() && _nativeLdac) {
        resolvedName = resolveNameFromList(_nativeLdac->discoveredDevices());
    }
    if (resolvedName.isEmpty()) {
        resolvedName = resolveNameFromList(_controller->pairedDevices());
    }
    if (resolvedName.isEmpty()) {
        resolvedName = resolveNameFromList(_nearbyDevices);
    }
    if (resolvedName.isEmpty()) {
        resolvedName = normTarget;
    }

    QPointer<SonyDiscoveryMonitor> self(this);
    auto triggerConnect = [self, normTarget, resolvedName]() {
        if (!self) {
            return;
        }
        self->_autoRfcommSyncScheduled = false;
        if (self->_destroying.load(std::memory_order_acquire) || !self->_controller) {
            return;
        }
        if (self->_nativeLdac && self->_nativeLdac->useIntegratedEngine() &&
            self->_nativeLdac->hciReady() && !self->_nativeLdac->streaming()) {
            return;
        }
        if (self->_controller->isConnected() &&
            normalizeAddress(self->_controller->deviceAddress()) == normTarget) {
            return;
        }
        self->_controller->refreshDiscoveredDevices();
        self->_controller->connectDevice(normTarget, resolvedName);
    };

    if (delayMs <= 0) {
        triggerConnect();
    } else {
        _autoRfcommSyncScheduled = true;
        QTimer::singleShot(delayMs, this, std::move(triggerConnect));
    }
}

void SonyDiscoveryMonitor::_finishPairResult(
    const QString& address,
    const QString& name,
    const PairOperationResult& result) {
    _pairingBusy = false;
    if (result.success) {
        _pairingError.clear();
        _pairingStatus = QStringLiteral("Paired & connecting %1...").arg(name);
        if (normalizeAddress(_pendingDeviceAddress) == address) {
            _pendingDeviceAddress.clear();
            _pendingDeviceName.clear();
            _pendingDevicePaired = false;
        }
        if (_controller) {
            _controller->refreshDiscoveredDevices();
            if (_nativeLdac && _nativeLdac->useIntegratedEngine() && _nativeLdac->hciReady()) {
                QPointer<SonyDiscoveryMonitor> self(this);
                QTimer::singleShot(250, this, [self, address, name]() {
                    if (self && !self->_destroying.load(std::memory_order_acquire) && self->_controller) {
                        self->_controller->connectDevice(address, name);
                    }
                });
            } else {
                _controller->connectDevice(address, name);
            }
        }
    } else {
        _pairingStatus.clear();
        _pairingError = result.error.isEmpty()
            ? QStringLiteral("Pairing failed for %1.").arg(name)
            : result.error;
    }
    emit stateChanged();
}

void SonyDiscoveryMonitor::_finishUnpairResult(
    const QString& address,
    const QString& name,
    const PairOperationResult& result) {
    _pairingBusy = false;
    if (result.success) {
        _pairingError.clear();
        _pairingStatus = _controller
            ? _controller->t(QStringLiteral("scanner_unpaired")).arg(name)
            : QStringLiteral("Unpaired %1").arg(name);
        QVariantList filtered;
        filtered.reserve(_nearbyDevices.size());
        for (const QVariant& entry : _nearbyDevices) {
            const QString entryAddr = entry.toMap().value(QStringLiteral("address")).toString();
            if (entryAddr.compare(address, Qt::CaseInsensitive) != 0) {
                filtered.append(entry);
            }
        }
        _nearbyDevices = filtered;
        if (_controller) {
            _controller->refreshDiscoveredDevices();
        }
    } else {
        _pairingStatus.clear();
        _pairingError = result.error.isEmpty()
            ? QStringLiteral("Unpairing failed for %1.").arg(name)
            : result.error;
    }
    emit stateChanged();
}

QString SonyDiscoveryMonitor::normalizeAddress(const QString& address) {
    QString hex;
    hex.reserve(12);
    for (const QChar ch : address) {
        if (ch.isDigit() || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')) ||
            (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'))) {
            hex.append(ch.toUpper());
        }
    }
    if (hex.size() != 12) {
        return {};
    }
    return QStringLiteral("%1:%2:%3:%4:%5:%6")
        .arg(hex.mid(0, 2), hex.mid(2, 2), hex.mid(4, 2), hex.mid(6, 2), hex.mid(8, 2), hex.mid(10, 2));
}

void SonyDiscoveryMonitor::_loadSettings() {
    auto s = createDiscoverySettings(_settingsFile);
    _autoScanEnabled = s->value(QStringLiteral("discovery/autoScanEnabled"), true).toBool();
}

void SonyDiscoveryMonitor::_saveSettings() const {
    auto s = createDiscoverySettings(_settingsFile);
    s->setValue(QStringLiteral("discovery/autoScanEnabled"), _autoScanEnabled);
    s->sync();
}

void SonyDiscoveryMonitor::_syncTimer() {
    if (!_scanTimer) {
        return;
    }
    if (_autoScanEnabled && !_hasCustomScanBackend) {
        if (!_scanTimer->isActive()) {
            _scanTimer->start();
        }
    } else {
        _scanTimer->stop();
    }
}

void SonyDiscoveryMonitor::_joinWorker(std::thread& t) {
    if (t.joinable()) {
        t.join();
    }
}

} // namespace sony::devicecenter
