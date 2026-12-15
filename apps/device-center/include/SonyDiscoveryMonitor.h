#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

class QTimer;

namespace sony::devicecenter {

class DeviceCenterController;
class NativeLdacController;

struct NearbySonyCandidate {
    QString name;
    QString address;
    bool paired{false};
    bool connected{false};
    bool fromInquiry{false};
};

struct PairOperationResult {
    bool success{false};
    QString error;
};

/// Periodically scans for nearby Sony Bluetooth devices, raises system notifications
/// when a candidate is found, and lets the user pair/connect from the prompt.
class SonyDiscoveryMonitor : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool autoScanEnabled READ autoScanEnabled WRITE setAutoScanEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool mainWindowVisible READ mainWindowVisible WRITE setMainWindowVisible NOTIFY stateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY stateChanged)
    Q_PROPERTY(bool hasPendingDevice READ hasPendingDevice NOTIFY stateChanged)
    Q_PROPERTY(QString pendingDeviceName READ pendingDeviceName NOTIFY stateChanged)
    Q_PROPERTY(QString pendingDeviceAddress READ pendingDeviceAddress NOTIFY stateChanged)
    Q_PROPERTY(bool pendingDevicePaired READ pendingDevicePaired NOTIFY stateChanged)
    Q_PROPERTY(bool pairingBusy READ pairingBusy NOTIFY stateChanged)
    Q_PROPERTY(QString pairingStatus READ pairingStatus NOTIFY stateChanged)
    Q_PROPERTY(QString pairingError READ pairingError NOTIFY stateChanged)
    Q_PROPERTY(QVariantList nearbyDevices READ nearbyDevices NOTIFY stateChanged)

public:
    using ScanBackend = std::function<std::vector<NearbySonyCandidate>()>;
    using PairBackend = std::function<PairOperationResult(const QString& address, const QString& name)>;
    using UnpairBackend = std::function<PairOperationResult(const QString& address, const QString& name)>;

    explicit SonyDiscoveryMonitor(
        DeviceCenterController* controller,
        NativeLdacController* nativeLdac = nullptr,
        QString settingsFile = {},
        ScanBackend scanBackend = {},
        PairBackend pairBackend = {},
        QObject* parent = nullptr,
        UnpairBackend unpairBackend = {});
    ~SonyDiscoveryMonitor() override;

    [[nodiscard]] bool autoScanEnabled() const;
    [[nodiscard]] bool mainWindowVisible() const;
    [[nodiscard]] bool scanning() const;
    [[nodiscard]] bool hasPendingDevice() const;
    [[nodiscard]] QString pendingDeviceName() const;
    [[nodiscard]] QString pendingDeviceAddress() const;
    [[nodiscard]] bool pendingDevicePaired() const;
    [[nodiscard]] bool pairingBusy() const;
    [[nodiscard]] QString pairingStatus() const;
    [[nodiscard]] QString pairingError() const;
    [[nodiscard]] QVariantList nearbyDevices() const;

    Q_INVOKABLE void setAutoScanEnabled(bool enabled);
    Q_INVOKABLE void setMainWindowVisible(bool visible);
    Q_INVOKABLE void scanNow();
    Q_INVOKABLE void pairPendingDevice();
    Q_INVOKABLE void pairDevice(const QString& address, const QString& name);
    Q_INVOKABLE void unpairDevice(const QString& address, const QString& name = {});
    Q_INVOKABLE void dismissPendingDevice();

    /// Filters raw Bluetooth inquiry candidates to Sony devices and handles notification cooldowns.
    void evaluateDiscoveredDevices(const std::vector<NearbySonyCandidate>& candidates, qint64 nowMs = -1);

    /// Connects the RFCOMM device service automatically when native A2DP streaming starts or
    /// reconnects directly (e.g. from the Audio Engine view), avoiding duplicate triggers when a
    /// codec switch keeps RFCOMM alive or when pairing already schedules connection.
    void syncControllerWithNativeStream(
        bool streaming,
        const QString& targetAddress,
        const QString& preferredName = {},
        int delayMs = 250);

    [[nodiscard]] static QString normalizeAddress(const QString& address);

signals:
    void stateChanged();
    void sonyDeviceDiscovered(const QString& name, const QString& address, bool paired);
    void notificationRequested(const QString& title, const QString& message);

private:
    void _loadSettings();
    void _saveSettings() const;
    void _syncTimer();
    void _autoScanTick();
    void _joinWorker(std::thread& t);
    void _finishPairResult(const QString& address, const QString& name, const PairOperationResult& result);
    void _finishUnpairResult(const QString& address, const QString& name, const PairOperationResult& result);

    DeviceCenterController* _controller{nullptr};
    NativeLdacController* _nativeLdac{nullptr};
    QString _settingsFile;
    ScanBackend _scanBackend;
    PairBackend _pairBackend;
    UnpairBackend _unpairBackend;
    bool _hasCustomScanBackend{false};
    bool _hasCustomPairBackend{false};
    bool _hasCustomUnpairBackend{false};
    bool _lastNativeHciReady{false};
    bool _lastNativeStreaming{false};
    bool _autoRfcommSyncScheduled{false};
    QString _lastNativeStreamingAddress;
    qsizetype _lastNativeDiscoveredCount{0};
    QString _lastNativeDiscoveredSignature;

    QTimer* _scanTimer{nullptr};
    QTimer* _nativePairTimeoutTimer{nullptr};
    std::atomic<bool> _destroying{false};
    std::atomic<bool> _scanInFlight{false};
    std::atomic<bool> _pairInFlight{false};
    std::thread _scanThread;
    std::thread _pairThread;

    bool _autoScanEnabled{true};
    bool _mainWindowVisible{false};
    bool _lastControllerConnected{false};
    QString _lastConnectedAddress;
    bool _scanning{false};
    bool _pairingBusy{false};
    QString _pendingDeviceName;
    QString _pendingDeviceAddress;
    bool _pendingDevicePaired{false};
    QString _pairingStatus;
    QString _pairingError;
    QVariantList _nearbyDevices;

    QHash<QString, qint64> _notifiedAtMs;
    QSet<QString> _dismissedAddresses;
    QString _pendingNativePairAddress;
    QString _pendingNativePairName;
};

} // namespace sony::devicecenter
