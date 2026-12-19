#include <QtTest>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QTemporaryDir>
#include <functional>
#include "DeviceArtworkManager.h"
#include "DeviceCenterController.h"
#include "DiagnosticLogManager.h"
#include "I18nManager.h"
#include "NativeLdacController.h"
#include "SonyDiscoveryMonitor.h"
#include "SystemThemeController.h"
#include "TrayManager.h"
#include "WearPlaybackController.h"
#include "DeviceBackend.h"
#include "sony/core/DeviceService.h"
#include "sony/transport/Logger.h"
#include "sony/transport/NativeRfcommBridge.h"
#include "../support/ReplyTransport.h"
#include <chrono>
#include <cmath>
#include <condition_variable>
using namespace sony;
using namespace sony::devicecenter;
class SlowService : public core::IDeviceService {
public:
    std::atomic<int> ticks{0};
    void tick() override { ++ticks; std::this_thread::sleep_for(std::chrono::milliseconds(200)); }
    std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
    void connect(const transport::DeviceAddress&, std::string_view) override {}
    void disconnect() noexcept override {}
    bool isConnected() const noexcept override { return false; }
    core::SonyDevice* activeDevice() noexcept override { return nullptr; }
    protocol::DeviceStateSnapshot snapshot() const override { return std::make_shared<const protocol::DeviceState>(); }
};
class CancellableService : public SlowService {
public:
    std::atomic<bool> entered{false};
    std::mutex mutex;
    std::condition_variable changed;
    bool cancelled{false};
    void tick() override {
        std::unique_lock lock(mutex);
        entered = true;
        changed.wait_for(lock, std::chrono::seconds(2), [this] { return cancelled; });
    }
    void cancelPending() noexcept override {
        std::lock_guard lock(mutex);
        cancelled = true;
        changed.notify_all();
    }
};
class DeviceControllerTests : public QObject {
    Q_OBJECT
private slots:
    void twsBatteryReadingsAreExposedAndCleared() {
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "WF-1000XM4");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.batteryLeft(), 81);
        QCOMPARE(controller.batteryRight(), 79);
        QCOMPARE(controller.batteryCase(), 85);
        controller.disconnectDevice();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.batteryLeft(), -1);
        QCOMPARE(controller.batteryRight(), -1);
        QCOMPARE(controller.batteryCase(), -1);
    }
    void destructionCancelsPendingBackendWork() {
        auto service = std::make_shared<CancellableService>();
        auto controller = std::make_unique<DeviceCenterController>(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(service->entered.load(), 1500);
        QElapsedTimer elapsed; elapsed.start();
        controller.reset();
        QVERIFY(elapsed.elapsed() < 500);
    }
    void startupCompletesBeforeBluetoothMaintenance() {
        auto service = std::make_shared<SlowService>();
        DeviceBackend backend(service);
        QSignalSpy completed(&backend, &DeviceBackend::completed);
        backend.start();
        QCOMPARE(completed.count(), 1);
        QCOMPARE(service->ticks.load(), 0);
        backend.shutdown();
    }
    void startupDoesNotBlockGui() {
        auto service = std::make_shared<SlowService>();
        QElapsedTimer elapsed; elapsed.start();
        DeviceCenterController controller(nullptr, service);
        QVERIFY(elapsed.elapsed() < 100);
        QVERIFY(controller.busy());
        bool guiTick = false;
        QTimer::singleShot(10, [&] { guiTick = true; });
        QTRY_VERIFY_WITH_TIMEOUT(guiTick, 100);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.batteryLevel(), -1);
        QCOMPARE(controller.noiseControlMode(), QString("unknown"));
        QCOMPARE(controller.codec(), QString("Unknown"));
    }
    void equalizerCapabilities_data() {
        QTest::addColumn<QString>("model");
        QTest::addColumn<bool>("tenBand");
        QTest::newRow("WH-1000XM6") << QString("WH-1000XM6") << true;
        QTest::newRow("WH-1000XM5") << QString("WH-1000XM5") << false;
    }
    void equalizerCapabilities() {
        QFETCH(QString, model);
        QFETCH(bool, tenBand);
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), model.toStdString());
        DeviceCenterController controller(nullptr, service);
        QSignalSpy capabilitiesChanged(&controller, &DeviceCenterController::capabilitiesChanged);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QVERIFY(!capabilitiesChanged.isEmpty());
        QVERIFY(controller.hasEqualizer());
        QCOMPARE(controller.tenBandEqualizer(), tenBand);
        QCOMPARE(controller.property("tenBandEqualizer"), QVariant(tenBand));
        QCOMPARE(controller.hasClearBass(), !tenBand);
    }
    void failedActionPreservesConfirmedValue() {
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"),"WH-1000XM5");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        QCOMPARE(controller.noiseControlMode(),QString("cancelling"));
        transport->simulateTimeoutOnSend();
        controller.setNoiseControlOff();
        QVERIFY(controller.busy());
        QCOMPARE(controller.noiseControlMode(),QString("cancelling"));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),3000);
        QVERIFY(!controller.lastError().isEmpty());
        QCOMPARE(controller.noiseControlMode(),QString("cancelling"));
    }
    void notificationsUpdateStateAndBands() {
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"),"WH-1000XM5");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        QCOMPARE(controller.equalizerBands().size(),5);
        QCOMPARE(controller.equalizerBands()[4].toInt(),5);
        transport->notify({0x69,0x17,1,1,1,0,12});
        QTRY_COMPARE_WITH_TIMEOUT(controller.noiseControlMode(),QString("ambient"),1000);
        QCOMPARE(controller.ambientLevel(),12);
    }
    void ambientWithUnknownLevelUsesFallback() {
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"),"WH-1000XM6");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        QCOMPARE(controller.ambientLevel(),0);
        auto lastAmbientLevel = [&transport]() -> int {
            int level = -1;
            for (const auto& bytes : transport->sentFrames()) {
                const auto p = protocol::FrameCodec::decode(bytes).payload;
                if (p.size() == 7 && p[0] == 0x68 && p[1] == 0x17) level = p[6];
            }
            return level;
        };
        controller.setAmbient(controller.ambientLevel(), false);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        QVERIFY2(controller.lastError().isEmpty(), qPrintable(controller.lastError()));
        QCOMPARE(lastAmbientLevel(),10);
        controller.setAmbient(15, false);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        controller.setAmbient(0, true);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),2000);
        QVERIFY2(controller.lastError().isEmpty(), qPrintable(controller.lastError()));
        QCOMPARE(lastAmbientLevel(),15);
    }
    void destructionDrainsWorkerAndCallbacks() {
        auto service = std::make_shared<SlowService>();
        auto controller = std::make_unique<DeviceCenterController>(nullptr,service);
        QTest::qWait(20);
        controller.reset();
        QCoreApplication::processEvents();
    }
    void heroImagePathMatchesModel_data() {
        QTest::addColumn<QString>("model");
        QTest::addColumn<QString>("expectedPath");
        QTest::newRow("ULT WEAR") << QString("ULT WEAR") << QString("resources/devices/ult-wear.png");
        QTest::newRow("WH-ULT900N") << QString("WH-ULT900N") << QString("resources/devices/ult-wear.png");
        QTest::newRow("WH-1000XM5") << QString("WH-1000XM5") << QString("resources/devices/wh-1000xm5.png");
        QTest::newRow("Unknown Headset") << QString("Unknown Headset") << QString("resources/devices/wh-1000xm5.png");
    }
    void heroImagePathMatchesModel() {
        QFETCH(QString, model);
        QFETCH(QString, expectedPath);
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), model.toStdString());
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(controller.heroImagePath(), expectedPath);
    }
    void trayBatteryComputationAndFormatting() {
        QCOMPARE(TrayManager::computeEffectiveBattery(85, -1, -1), 85);
        QCOMPARE(TrayManager::computeEffectiveBattery(85, 81, 79), 79);
        QCOMPARE(TrayManager::computeEffectiveBattery(-1, 64, -1), 64);
        QCOMPARE(TrayManager::computeEffectiveBattery(-1, -1, -1), -1);
        QCOMPARE(TrayManager::computeEffectiveBattery(120, -1, -1), 100);

        QCOMPARE(TrayManager::formatBadgeText(true, 100), QString("100"));
        QCOMPARE(TrayManager::formatBadgeText(true, 85), QString("85"));
        QCOMPARE(TrayManager::formatBadgeText(true, -1), QString("--"));
        QCOMPARE(TrayManager::formatBadgeText(false, 85), QString("--"));

        QCOMPARE(
            TrayManager::formatTooltip(false, "ULT WEAR", 85, -1, -1, -1, false, "Desconectado", "Cargando", "LDAC"),
            QString("Sony Device Center — Desconectado"));
        QCOMPARE(
            TrayManager::formatTooltip(true, "ULT WEAR", 85, -1, -1, -1, true, "Disconnected", "Charging"),
            QString("ULT WEAR — 85% (Charging)"));
        QCOMPARE(
            TrayManager::formatTooltip(true, "ULT WEAR", 85, -1, -1, -1, false, "Disconnected", "Charging", "LDAC"),
            QString("ULT WEAR — 85% · LDAC"));
        QCOMPARE(
            TrayManager::formatTooltip(true, "ULT WEAR", 85, -1, -1, -1, false, "Disconnected", "Charging", "Unknown"),
            QString("ULT WEAR — 85%"));
        QCOMPARE(
            TrayManager::formatTooltip(true, "WF-1000XM4", 81, 81, 79, 85, false, "Disconnected", "Charging", "AAC"),
            QString("WF-1000XM4 — L 81% · R 79% · Case 85% · AAC"));
    }
    void traySettingsPersistenceAndHeadlessSafety() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString iniPath = tempDir.filePath("tray-test.ini");

        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "ULT WEAR");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

        TrayManager tray(&controller, iniPath);
        QVERIFY(tray.metaObject()->indexOfMethod("setTrayEnabled(bool)") >= 0);
        QVERIFY(tray.metaObject()->indexOfMethod("setTrayShowBatteryPercent(bool)") >= 0);
        QVERIFY(tray.metaObject()->indexOfMethod("setCloseToTray(bool)") >= 0);
        QCOMPARE(tray.effectiveBattery(), 85);
        QCOMPARE(tray.batteryBadgeText(), QString("85"));
        QVERIFY(tray.tooltipText().contains("ULT WEAR"));
        QVERIFY(tray.tooltipText().contains("85%"));

        tray.setTrayShowBatteryPercent(false);
        tray.setCloseToTray(false);
        QVERIFY(QMetaObject::invokeMethod(&tray, "setTrayEnabled", Qt::DirectConnection, Q_ARG(bool, false)));
        QCOMPARE(tray.trayShowBatteryPercent(), false);
        QCOMPARE(tray.closeToTray(), false);
        QCOMPARE(tray.trayEnabled(), false);

        TrayManager reloaded(&controller, iniPath);
        QCOMPARE(reloaded.trayShowBatteryPercent(), false);
        QCOMPARE(reloaded.closeToTray(), false);
        QCOMPARE(reloaded.trayEnabled(), false);
    }
    void effectiveAmbientLevelPreservesLastValidValue() {
        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "ULT WEAR");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

        controller.setAmbient(16, true);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.effectiveAmbientLevel(), 16);
        QCOMPARE(controller.focusOnVoice(), true);

        controller.setAnc(true);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.noiseControlMode(), QString("cancelling"));
        QCOMPARE(controller.effectiveAmbientLevel(), 16);
    }
    void pairedDevicesDiscoveryExposesSavedAndConnectedDevices() {
        class DiscoveryMockService : public SlowService {
        public:
            std::vector<core::DiscoveredDevice> discoverDevices() override {
                return {
                    {.address = "AA:BB:CC:DD:EE:01", .name = "ULT WEAR", .version = protocol::SonyProtocolVersion::V2, .paired = true, .connected = true},
                    {.address = "AA:BB:CC:DD:EE:02", .name = "WH-1000XM5", .version = protocol::SonyProtocolVersion::V2, .paired = true, .connected = false}
                };
            }
        };
        auto service = std::make_shared<DiscoveryMockService>();
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

        controller.refreshDiscoveredDevices();
        QTRY_COMPARE_WITH_TIMEOUT(controller.pairedDevices().size(), 2, 2000);

        const auto devs = controller.pairedDevices();
        const auto first = devs[0].toMap();
        const auto second = devs[1].toMap();
        QCOMPARE(first.value("name").toString(), QString("ULT WEAR"));
        QCOMPARE(first.value("address").toString(), QString("AA:BB:CC:DD:EE:01"));
        QCOMPARE(first.value("paired").toBool(), true);
        QCOMPARE(first.value("systemConnected").toBool(), true);
        QCOMPARE(second.value("name").toString(), QString("WH-1000XM5"));
        QCOMPARE(second.value("address").toString(), QString("AA:BB:CC:DD:EE:02"));
        QCOMPARE(second.value("paired").toBool(), true);
        QCOMPARE(second.value("systemConnected").toBool(), false);
    }
    void wearPlaybackDecisionTable() {
        using Action = WearPlaybackController::MediaAction;

        const auto d1 = WearPlaybackController::decideTransition("worn", "off_head", true, false);
        QCOMPARE(d1.action, Action::Pause);

        const auto d2 = WearPlaybackController::decideTransition("worn", "left_off", true, false);
        QCOMPARE(d2.action, Action::Pause);

        const auto d3 = WearPlaybackController::decideTransition("off_head", "worn", true, true);
        QCOMPARE(d3.action, Action::Resume);
        QVERIFY(!d3.nextPausedByUs);

        // Must NOT resume if something else (not our wear sensor) paused playback.
        const auto d4 = WearPlaybackController::decideTransition("off_head", "worn", true, false);
        QCOMPARE(d4.action, Action::None);
        QVERIFY(!d4.nextPausedByUs);

        // Disabled -> never trigger actions.
        const auto d5 = WearPlaybackController::decideTransition("worn", "off_head", false, false);
        QCOMPARE(d5.action, Action::None);

        // Disconnect ("unknown") clears pausedByUs tracking.
        const auto d6 = WearPlaybackController::decideTransition("off_head", "unknown", true, true);
        QCOMPARE(d6.action, Action::None);
        QVERIFY(!d6.nextPausedByUs);
    }
    void wearPlaybackControllerTransitionsAndPersistence() {
        class WearMockService : public core::IDeviceService {
        public:
            mutable std::mutex mtx;
            std::atomic<bool> connected{true};
            protocol::WearingState wearing{protocol::WearingState::Worn};
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress&, std::string_view) override {}
            void disconnect() noexcept override { connected = false; }
            bool isConnected() const noexcept override { return connected.load(); }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                std::lock_guard lock(mtx);
                auto st = std::make_shared<protocol::DeviceState>();
                st->wearingState = wearing;
                st->features["wearingStatus"] = {"valid", protocol::stateTimestamp(), ""};
                return st;
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString iniPath = tempDir.filePath("wear_settings.ini");

        auto svc = std::make_shared<WearMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_COMPARE(controller.wearingState(), QString("worn"));

        int pauseCalls = 0;
        int resumeCalls = 0;
        bool mediaActuallyPlaying = true;
        WearPlaybackController::MediaBackend mockBackend{
            [&]() {
                ++pauseCalls;
                if (!mediaActuallyPlaying) return false;
                mediaActuallyPlaying = false;
                return true;
            },
            [&]() {
                ++resumeCalls;
                mediaActuallyPlaying = true;
                return true;
            }
        };

        {
            WearPlaybackController wear(&controller, nullptr, iniPath, mockBackend);
            QVERIFY(wear.autoPauseEnabled());
            QVERIFY(!wear.pausedByWearSensor());

            // 1. Taken off while playing -> pauses Windows media and marks pausedByWearSensor
            {
                std::lock_guard lock(svc->mtx);
                svc->wearing = protocol::WearingState::OffHead;
            }
            controller.connectDevice("AA:BB:CC:DD:EE:01", "WH-1000XM5");
            QTRY_COMPARE(controller.wearingState(), QString("off_head"));
            QCOMPARE(pauseCalls, 1);
            QVERIFY(wear.pausedByWearSensor());

            // 2. Put back on -> resumes playback and clears pausedByWearSensor
            {
                std::lock_guard lock(svc->mtx);
                svc->wearing = protocol::WearingState::Worn;
            }
            controller.connectDevice("AA:BB:CC:DD:EE:01", "WH-1000XM5");
            QTRY_COMPARE(controller.wearingState(), QString("worn"));
            QCOMPARE(resumeCalls, 1);
            QVERIFY(!wear.pausedByWearSensor());

            // 3. Taken off while nothing is playing -> does NOT mark pausedByWearSensor, never auto-resumes later
            mediaActuallyPlaying = false;
            {
                std::lock_guard lock(svc->mtx);
                svc->wearing = protocol::WearingState::OffHead;
            }
            controller.connectDevice("AA:BB:CC:DD:EE:01", "WH-1000XM5");
            QTRY_COMPARE(controller.wearingState(), QString("off_head"));
            QCOMPARE(pauseCalls, 2);
            QVERIFY(!wear.pausedByWearSensor());

            {
                std::lock_guard lock(svc->mtx);
                svc->wearing = protocol::WearingState::Worn;
            }
            controller.connectDevice("AA:BB:CC:DD:EE:01", "WH-1000XM5");
            QTRY_COMPARE(controller.wearingState(), QString("worn"));
            QCOMPARE(resumeCalls, 1);

            wear.setAutoPauseEnabled(false);
        }

        // Verify persistence across controller instances
        WearPlaybackController reloaded(&controller, nullptr, iniPath, mockBackend);
        QVERIFY(!reloaded.autoPauseEnabled());
    }

    void nativeLdacControllerAndTrayIntegration() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString ldacIni = tempDir.filePath("ldac_settings.ini");
        NativeLdacController nativeLdac(ldacIni);
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
        QVERIFY(nativeLdac.available());
#else
        QVERIFY(!nativeLdac.available());
#endif
        QCOMPARE(nativeLdac.qualityMode(), QString("hq"));
        QCOMPARE(nativeLdac.preferredSampleRate(), 96000);
        QVERIFY(!nativeLdac.engineRunning());
        QVERIFY(!nativeLdac.streaming());

        QSignalSpy spy(&nativeLdac, &NativeLdacController::stateChanged);
        nativeLdac.setQualityMode("mq");
        QCOMPARE(nativeLdac.qualityMode(), QString("mq"));
        nativeLdac.setQualityMode("invalid_mode");
        QCOMPARE(nativeLdac.qualityMode(), QString("sq"));
        nativeLdac.setPreferredSampleRate(48000);
        QCOMPARE(nativeLdac.preferredSampleRate(), 48000);
        nativeLdac.setSelectedAudioDeviceId("test-endpoint-id");
        QCOMPARE(nativeLdac.selectedAudioDeviceId(), QString("test-endpoint-id"));
        QVERIFY(spy.count() >= 4);

        // TrayManager reflects active codec override when streaming LDAC natively.
        class ConnectedMockService : public core::IDeviceService {
        public:
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress&, std::string_view) override {}
            void disconnect() noexcept override {}
            bool isConnected() const noexcept override { return true; }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                auto st = std::make_shared<protocol::DeviceState>();
                st->battery.main = 80;
                return st;
            }
        };
        auto svc = std::make_shared<ConnectedMockService>();
        DeviceCenterController controller(nullptr, svc);
        controller.connectDevice("AA:BB:CC:DD:EE:02", "WH-1000XM5");
        QTRY_VERIFY(controller.isConnected());

        QTemporaryDir trayTempDir;
        QVERIFY(trayTempDir.isValid());
        TrayManager tray(&controller, trayTempDir.filePath("tray_native_ldac.ini"));
        tray.setActiveCodecOverride(QStringLiteral("LDAC HQ (990 kbps)"));
        QVERIFY(tray.tooltipText().contains(QStringLiteral("LDAC HQ (990 kbps)")));
        tray.setActiveCodecOverride({});
        QVERIFY(!tray.tooltipText().contains(QStringLiteral("LDAC HQ (990 kbps)")));
    }

    void nativeLdacOptInSelectorPersistence() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString iniPath = tempDir.filePath("native_ldac_optin.ini");

        {
            NativeLdacController ctrl(iniPath);
            QVERIFY(!ctrl.useIntegratedEngine());
            QVERIFY(sony::transport::getNativeRfcommProvider() == nullptr);

            ctrl.setUseIntegratedEngine(true);
            QVERIFY(ctrl.useIntegratedEngine());
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
            QVERIFY(sony::transport::getNativeRfcommProvider() != nullptr);
#endif
        }
        QVERIFY(sony::transport::getNativeRfcommProvider() == nullptr);

        {
            NativeLdacController reloaded(iniPath);
            QVERIFY(reloaded.useIntegratedEngine());
            reloaded.setUseIntegratedEngine(false);
            QVERIFY(!reloaded.useIntegratedEngine());
            QVERIFY(sony::transport::getNativeRfcommProvider() == nullptr);
        }

        NativeLdacController third(iniPath);
        QVERIFY(!third.useIntegratedEngine());
    }

    void sonyDiscoveryMonitorScansNotifiesAndPairs() {
        class DiscoveryMockService : public core::IDeviceService {
        public:
            mutable std::mutex mtx;
            std::atomic<bool> connected{false};
            std::string selectedAddr;
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress& addr, std::string_view) override {
                std::lock_guard lock(mtx);
                selectedAddr = addr.str();
                connected = true;
            }
            void disconnect() noexcept override { connected = false; }
            bool isConnected() const noexcept override { return connected.load(); }
            std::string selectedAddress() const override {
                std::lock_guard lock(mtx);
                return selectedAddr;
            }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                return std::make_shared<protocol::DeviceState>();
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString iniPath = tempDir.filePath("discovery_settings.ini");

        auto svc = std::make_shared<DiscoveryMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY(!controller.busy());

        std::vector<NearbySonyCandidate> mockScanResults;
        QString lastPairedMac;
        int pairCallCount = 0;
        bool nextPairSuccess = true;

        SonyDiscoveryMonitor monitor(
            &controller,
            nullptr,
            iniPath,
            [&]() { return mockScanResults; },
            [&](const QString& addr, const QString&) {
                ++pairCallCount;
                lastPairedMac = addr;
                if (nextPairSuccess) {
                    return PairOperationResult{true, {}};
                }
                return PairOperationResult{false, QStringLiteral("Simulated auth failure")};
            });

        QVERIFY(monitor.autoScanEnabled());
        QVERIFY(!monitor.hasPendingDevice());

        QSignalSpy notifSpy(&monitor, &SonyDiscoveryMonitor::notificationRequested);
        QSignalSpy foundSpy(&monitor, &SonyDiscoveryMonitor::sonyDeviceDiscovered);

        // 1. Non-Sony Bluetooth peripheral does NOT trigger notification
        mockScanResults = {
            {QStringLiteral("Logitech MX Master"), QStringLiteral("11:22:33:44:55:66"), false, false, true}
        };
        monitor.evaluateDiscoveredDevices(mockScanResults, 10000);
        QVERIFY(!monitor.hasPendingDevice());
        QCOMPARE(notifSpy.count(), 0);
        QCOMPARE(monitor.nearbyDevices().size(), 0);

        // 2. Unpaired Sony headset found -> shows notification with device name and offer to pair
        mockScanResults = {
            {QStringLiteral("WH-1000XM5"), QStringLiteral("ac:80:0a:11:22:33"), false, false, true}
        };
        monitor.evaluateDiscoveredDevices(mockScanResults, 20000);
        QVERIFY(monitor.hasPendingDevice());
        QCOMPARE(monitor.pendingDeviceName(), QString("WH-1000XM5"));
        QCOMPARE(monitor.pendingDeviceAddress(), QString("AC:80:0A:11:22:33"));
        QCOMPARE(foundSpy.count(), 1);
        QCOMPARE(notifSpy.count(), 1);
        QVERIFY(notifSpy.at(0).at(1).toString().contains(QString("WH-1000XM5")));

        // 3. Repeat scan within cooldown does not duplicate notification
        monitor.evaluateDiscoveredDevices(mockScanResults, 25000);
        QCOMPARE(notifSpy.count(), 1);

        // 4. Pair pending device invokes PairBackend and clears prompt on success
        monitor.pairPendingDevice();
        QCOMPARE(pairCallCount, 1);
        QCOMPARE(lastPairedMac, QString("AC:80:0A:11:22:33"));
        QVERIFY(!monitor.hasPendingDevice());
        QVERIFY(monitor.pairingError().isEmpty());
        QTRY_VERIFY(!controller.busy());

        // 5. Renamed Sony OUI device after failure keeps error visible; dismiss hides it
        nextPairSuccess = false;
        mockScanResults = {
            {QStringLiteral("My Desk Headset"), QStringLiteral("00:18:13:AA:BB:CC"), false, false, true}
        };
        monitor.evaluateDiscoveredDevices(mockScanResults, 400000);
        QVERIFY(monitor.hasPendingDevice());
        QCOMPARE(notifSpy.count(), 2);

        monitor.pairPendingDevice();
        QCOMPARE(pairCallCount, 2);
        QVERIFY(!monitor.pairingError().isEmpty());
        QVERIFY(monitor.hasPendingDevice());

        monitor.dismissPendingDevice();
        QVERIFY(!monitor.hasPendingDevice());
        monitor.evaluateDiscoveredDevices(mockScanResults, 800000);
        QCOMPARE(notifSpy.count(), 2);

        // 6. Currently connected device is suppressed
        controller.connectDevice("F4:4E:FD:11:22:33", "ULT WEAR");
        QTRY_VERIFY(controller.isConnected());
        QTRY_COMPARE(controller.deviceAddress(), QString("F4:4E:FD:11:22:33"));
        mockScanResults = {
            {QStringLiteral("ULT WEAR"), QStringLiteral("F4:4E:FD:11:22:33"), false, false, true}
        };
        monitor.evaluateDiscoveredDevices(mockScanResults, 900000);
        QVERIFY(!monitor.hasPendingDevice());

        // 7. Auto-scan preference persists across instances
        monitor.setAutoScanEnabled(false);
        SonyDiscoveryMonitor reloaded(&controller, nullptr, iniPath);
        QVERIFY(!reloaded.autoScanEnabled());
    }

    void sonyOnlyGuardRejectsNonSonyDevices() {
        class GuardMockService : public core::IDeviceService {
        public:
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress&, std::string_view) override {}
            void disconnect() noexcept override {}
            bool isConnected() const noexcept override { return false; }
            std::string selectedAddress() const override { return {}; }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                return std::make_shared<protocol::DeviceState>();
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        auto svc = std::make_shared<GuardMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY(!controller.busy());

        int pairCalls = 0;
        QString lastPaired;
        SonyDiscoveryMonitor monitor(
            &controller,
            nullptr,
            tempDir.filePath("sony_only.ini"),
            []() -> std::vector<NearbySonyCandidate> { return {}; },
            [&](const QString& addr, const QString&) {
                ++pairCalls;
                lastPaired = addr;
                return PairOperationResult{true, {}};
            });

        // Non-Sony amplifier ("WZ-BT5.0") is rejected cleanly without touching pairing backend
        monitor.pairDevice(QStringLiteral("4B:EE:93:AC:21:C1"), QStringLiteral("WZ-BT5.0"));
        QCOMPARE(pairCalls, 0);
        QVERIFY(monitor.pairingError().contains(QStringLiteral("Only Sony Bluetooth devices")));

        // Sony ULT WEAR by model name and a renamed Sony OUI headset are allowed
        monitor.pairDevice(QStringLiteral("A8:E6:E8:67:70:A3"), QStringLiteral("ULT WEAR"));
        QCOMPARE(pairCalls, 1);
        QCOMPARE(lastPaired, QStringLiteral("A8:E6:E8:67:70:A3"));
        QTRY_VERIFY(!controller.busy());

        monitor.pairDevice(QStringLiteral("00:18:13:AA:BB:CC"), QStringLiteral("My Renamed Headphones"));
        QCOMPARE(pairCalls, 2);
        QCOMPARE(lastPaired, QStringLiteral("00:18:13:AA:BB:CC"));
        QTRY_VERIFY(!controller.busy());

        // NativeLdacController refuses direct connect/stream on non-Sony MACs
        NativeLdacController nativeLdac(tempDir.filePath("ldac_only.ini"));
        nativeLdac.connectAndStream(QStringLiteral("4B:EE:93:AC:21:C1"));
        QVERIFY(nativeLdac.lastError().contains(QStringLiteral("Only Sony Bluetooth devices")));
        QVERIFY(nativeLdac.targetDeviceAddress().isEmpty());
    }

    void sonyDiscoveryMonitorUnpairsDevice() {
        class UnpairMockService : public core::IDeviceService {
        public:
            mutable std::mutex mtx;
            std::atomic<bool> connected{false};
            std::string selectedAddr;
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress& addr, std::string_view) override {
                std::lock_guard lock(mtx);
                selectedAddr = addr.str();
                connected = true;
            }
            void disconnect() noexcept override {
                connected = false;
            }
            bool isConnected() const noexcept override { return connected.load(); }
            std::string selectedAddress() const override {
                std::lock_guard lock(mtx);
                return selectedAddr;
            }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                return std::make_shared<protocol::DeviceState>();
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        auto svc = std::make_shared<UnpairMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY(!controller.busy());

        controller.connectDevice(QStringLiteral("A8:E6:E8:67:70:A3"), QStringLiteral("ULT WEAR"));
        QTRY_VERIFY(controller.isConnected());

        int unpairCalls = 0;
        QString lastUnpaired;
        SonyDiscoveryMonitor monitor(
            &controller,
            nullptr,
            tempDir.filePath("unpair.ini"),
            []() -> std::vector<NearbySonyCandidate> { return {}; },
            [](const QString&, const QString&) { return PairOperationResult{true, {}}; },
            nullptr,
            [&](const QString& addr, const QString&) {
                ++unpairCalls;
                lastUnpaired = addr;
                return PairOperationResult{true, {}};
            });

        QSignalSpy notifSpy(&monitor, &SonyDiscoveryMonitor::notificationRequested);
        std::vector<NearbySonyCandidate> scanList = {
            {QStringLiteral("ULT WEAR"), QStringLiteral("A8:E6:E8:67:70:A3"), false, false, true}
        };

        // Trigger initial notification, then unpair while connected -> disconnects controller,
        // removes device, clears cooldown so subsequent scan notifies again.
        monitor.evaluateDiscoveredDevices(scanList, 50000);
        monitor.unpairDevice(QStringLiteral("A8:E6:E8:67:70:A3"), QStringLiteral("ULT WEAR"));
        QCOMPARE(unpairCalls, 1);
        QCOMPARE(lastUnpaired, QStringLiteral("A8:E6:E8:67:70:A3"));
        QTRY_VERIFY(!controller.isConnected());
        QVERIFY(monitor.pairingError().isEmpty());
        QVERIFY(monitor.nearbyDevices().isEmpty());

        monitor.evaluateDiscoveredDevices(scanList, 51000);
        QCOMPARE(notifSpy.count(), 1);
    }

    void sonyDiscoveryMonitorRespectsWindowVisibilityAndNeverAutoPairs() {
        class PassiveMockService : public core::IDeviceService {
        public:
            std::atomic<bool> connected{false};
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress&, std::string_view) override { connected = true; }
            void disconnect() noexcept override { connected = false; }
            bool isConnected() const noexcept override { return connected.load(); }
            std::string selectedAddress() const override { return {}; }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                return std::make_shared<protocol::DeviceState>();
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        auto svc = std::make_shared<PassiveMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY(!controller.busy());

        int pairCalls = 0;
        SonyDiscoveryMonitor monitor(
            &controller,
            nullptr,
            tempDir.filePath("visibility.ini"),
            []() -> std::vector<NearbySonyCandidate> { return {}; },
            [&](const QString&, const QString&) {
                ++pairCalls;
                return PairOperationResult{true, {}};
            });

        QSignalSpy notifSpy(&monitor, &SonyDiscoveryMonitor::notificationRequested);

        // 1. Main window visible + previously paired Sony device in pairing mode ->
        //    in-app prompt appears, NO OS tray notification, NEVER auto-pairs/connects.
        monitor.setMainWindowVisible(true);
        std::vector<NearbySonyCandidate> pairedInPairingMode = {
            {QStringLiteral("ULT WEAR"), QStringLiteral("A8:E6:E8:67:70:A3"), true, false, true}
        };
        monitor.evaluateDiscoveredDevices(pairedInPairingMode, 10000);
        QVERIFY(monitor.hasPendingDevice());
        QVERIFY(monitor.pendingDevicePaired());
        QCOMPARE(monitor.pendingDeviceName(), QStringLiteral("ULT WEAR"));
        QCOMPARE(notifSpy.count(), 0);
        QCOMPARE(pairCalls, 0);
        QVERIFY(!controller.isConnected());

        // 2. Minimized/hidden to tray -> next scan raises OS reconnect notification,
        //    still NEVER auto-pairs or auto-connects until explicit user click.
        monitor.setMainWindowVisible(false);
        monitor.evaluateDiscoveredDevices(pairedInPairingMode, 15000);
        QCOMPARE(notifSpy.count(), 1);
        QCOMPARE(notifSpy.at(0).at(0).toString(), controller.t(QStringLiteral("scanner_notif_title_reconnect")));
        QCOMPARE(
            notifSpy.at(0).at(1).toString(),
            controller.t(QStringLiteral("scanner_notif_body_reconnect"))
                .arg(QStringLiteral("ULT WEAR"), QStringLiteral("A8:E6:E8:67:70:A3")));
        QVERIFY(notifSpy.at(0).at(0).toString() != controller.t(QStringLiteral("scanner_notif_title")));
        QCOMPARE(pairCalls, 0);
        QVERIFY(!controller.isConnected());

        // 3. Explicit user action triggers pair/reconnect.
        monitor.pairPendingDevice();
        QCOMPARE(pairCalls, 1);
        QTRY_VERIFY(controller.isConnected());
    }

    void nativeLdacControllerPersistsPreferredCodec() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString iniPath = tempDir.filePath("codec_pref.ini");

        {
            NativeLdacController ldac(iniPath);
            QCOMPARE(ldac.preferredCodec(), QStringLiteral("auto"));

            QSignalSpy spy(&ldac, &NativeLdacController::stateChanged);
            ldac.setPreferredCodec(QStringLiteral("aac"));
            QCOMPARE(ldac.preferredCodec(), QStringLiteral("aac"));
            QCOMPARE(spy.count(), 1);
        }

        {
            NativeLdacController reloaded(iniPath);
            QCOMPARE(reloaded.preferredCodec(), QStringLiteral("aac"));

            reloaded.setPreferredCodec(QStringLiteral("SBC"));
            QCOMPARE(reloaded.preferredCodec(), QStringLiteral("sbc"));

            reloaded.setPreferredCodec(QStringLiteral("ldac"));
            QCOMPARE(reloaded.preferredCodec(), QStringLiteral("ldac"));

            reloaded.setPreferredCodec(QStringLiteral("bogus-codec"));
            QCOMPARE(reloaded.preferredCodec(), QStringLiteral("auto"));
        }
    }

    void nativeLdacControllerExposesWinUsbDriverFolder() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        NativeLdacController ldac(tempDir.filePath("winusb_folder.ini"));

        const QString normalizedDir = ldac.winUsbDriverDir().replace('\\', '/');
        QVERIFY(normalizedDir.endsWith(QStringLiteral("/drivers/winusb")));
        QVERIFY(!ldac.winUsbDriverPackageSummary().isEmpty());
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
        QVERIFY(ldac.winUsbDriverReadyOffline());
        QVERIFY(ldac.winUsbLocalBundlePresent());
#endif
    }

    void ultWearModesAndLogoAssetWorkEndToEnd() {
        QDir dir(QCoreApplication::applicationDirPath());
        QString ultSvgPath;
        QString qrcPath;
        for (int i = 0; i < 6; ++i) {
            if (QFile::exists(dir.filePath(QStringLiteral("assets/ult-logo.svg")))) {
                ultSvgPath = dir.filePath(QStringLiteral("assets/ult-logo.svg"));
                qrcPath = dir.filePath(QStringLiteral("apps/device-center/qml.qrc"));
                break;
            }
            if (!dir.cdUp()) break;
        }
        QVERIFY(!ultSvgPath.isEmpty());
        QFile svgFile(ultSvgPath);
        QVERIFY(svgFile.open(QIODevice::ReadOnly | QIODevice::Text));
        QVERIFY(svgFile.readAll().contains("<circle"));
        QFile qrcFile(qrcPath);
        QVERIFY(qrcFile.open(QIODevice::ReadOnly | QIODevice::Text));
        QVERIFY(qrcFile.readAll().contains("resources/brand/ult-logo.svg"));

        class FlakyUltTransport : public ReplyTransport {
        public:
            std::atomic<bool> dropUltQuery{false};
            size_t send(std::span<const std::byte> data) override {
                if (dropUltQuery.load()) {
                    std::vector<uint8_t> bytes;
                    for (auto b : data) bytes.push_back(static_cast<uint8_t>(b));
                    auto frame = sony::protocol::FrameCodec::decode(bytes);
                    if (frame.type == sony::protocol::DataType::DataMdr &&
                        frame.payload.size() >= 2 && frame.payload[0] == 0x56 && frame.payload[1] == 0x03) {
                        const auto count = sony::transport::FakeTransport::send(data);
                        queueIncoming(sony::protocol::FrameCodec::encode(
                            {sony::protocol::DataType::Ack, static_cast<uint8_t>(1 - (frame.sequence & 1)), {}}));
                        return count;
                    }
                }
                return ReplyTransport::send(data);
            }
        };

        auto transport = std::make_shared<FlakyUltTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "ULT WEAR");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

        QVERIFY(controller.hasUltMode());
        QVERIFY(!controller.hasExtraBass());
        QCOMPARE(controller.ultMode(), QStringLiteral("ult1"));
        QVERIFY(controller.heroImagePath().contains(QStringLiteral("ult-wear.png")));

        controller.setUltMode(QStringLiteral("ult2"));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.ultMode(), QStringLiteral("ult2"));

        bool foundSetUlt2 = false;
        for (const auto& bytes : transport->sentFrames()) {
            const auto p = protocol::FrameCodec::decode(bytes).payload;
            if (p.size() >= 4 && p[0] == 0x58 && p[1] == 0x03 && p[3] == 0x02) {
                foundSetUlt2 = true;
            }
        }
        QVERIFY(foundSetUlt2);

        // Headset physical ULT button press switches to ULT1
        transport->notify({0x59, 0x03, 0x00, 0x01, 0x06, 10, 10, 10, 10, 10, 10});
        QTRY_COMPARE_WITH_TIMEOUT(controller.ultMode(), QStringLiteral("ult1"), 1000);

        // Malformed notification must be ignored without corrupting ULT mode
        transport->notify({0x59, 0x03, 0x00, 0x07, 0x06, 10, 10, 10, 10, 10, 10});
        QTest::qWait(80);
        QCOMPARE(controller.ultMode(), QStringLiteral("ult1"));

        // Transient RFCOMM poll timeout marks ultMode stale, but keeps "ult1" without jumping to "off"
        transport->dropUltQuery = true;
        service->activeDevice()->refreshEqualizer();
        QTRY_COMPARE_WITH_TIMEOUT(
            controller.featureStatus().value(QStringLiteral("ultMode")).toMap().value(QStringLiteral("availability")).toString(),
            QStringLiteral("stale"),
            2500);
        QCOMPARE(controller.ultMode(), QStringLiteral("ult1"));

        // Headset physical ULT button press switches back to Off
        transport->notify({0x59, 0x03, 0x00, 0x00, 0x06, 10, 10, 10, 10, 10, 10});
        QTRY_COMPARE_WITH_TIMEOUT(controller.ultMode(), QStringLiteral("off"), 1000);
    }

    void extraBassModelsAndNonUltDevicesExposeAccurateCapabilities() {
        auto xbTransport = std::make_shared<ReplyTransport>();
        auto xbService = std::make_shared<core::DeviceService>(xbTransport);
        xbService->connect(transport::DeviceAddress("11:22:33:44:55:66"), "WH-XB910N");
        DeviceCenterController xbController(nullptr, xbService);
        QTRY_VERIFY_WITH_TIMEOUT(!xbController.busy(), 2000);

        QVERIFY(!xbController.hasUltMode());
        QVERIFY(xbController.hasExtraBass());
        QVERIFY(xbController.heroImagePath().contains(QStringLiteral("wh-xb910n.png")));

        xbController.setExtraBass(true);
        QTRY_VERIFY_WITH_TIMEOUT(!xbController.busy(), 2000);
        QVERIFY(xbController.extraBass());

        xbController.setExtraBassLevel(6);
        QTRY_VERIFY_WITH_TIMEOUT(!xbController.busy(), 2000);
        QVERIFY(xbController.extraBass());
        QCOMPARE(xbController.extraBassLevel(), 6);

        xbController.setExtraBass(false);
        QTRY_VERIFY_WITH_TIMEOUT(!xbController.busy(), 2000);
        QVERIFY(!xbController.extraBass());
        QCOMPARE(xbController.extraBassLevel(), 0);

        auto xm5Transport = std::make_shared<ReplyTransport>();
        auto xm5Service = std::make_shared<core::DeviceService>(xm5Transport);
        xm5Service->connect(transport::DeviceAddress("22:33:44:55:66:77"), "WH-1000XM5");
        DeviceCenterController xm5Controller(nullptr, xm5Service);
        QTRY_VERIFY_WITH_TIMEOUT(!xm5Controller.busy(), 2000);
        QVERIFY(!xm5Controller.hasUltMode());
        QVERIFY(!xm5Controller.hasExtraBass());
    }

    void materialYouPaletteAdaptsToWindowsAccentAndDarkLight() {
        const QColor blueSeed(0x00, 0x78, 0xD4);
        const QColor redSeed(0xE7, 0x48, 0x56);
        const QColor greenSeed(0x10, 0x7C, 0x10);

        const MaterialYouPalette blueDark = buildMaterialYouPalette(blueSeed, true);
        const MaterialYouPalette redDark = buildMaterialYouPalette(redSeed, true);
        const MaterialYouPalette greenDark = buildMaterialYouPalette(greenSeed, true);
        const MaterialYouPalette blueLight = buildMaterialYouPalette(blueSeed, false);

        QVERIFY(blueDark.primary.isValid());
        QVERIFY(blueDark.tertiary.isValid());
        QVERIFY(blueLight.primary.isValid());
        QVERIFY(blueLight.bg.lightnessF() > 0.85);
        QVERIFY(blueDark.bg.lightnessF() < 0.20);

        // Distinct Windows accent seeds produce distinct Material You primary & tinted neutral surfaces.
        QVERIFY(blueDark.primary != redDark.primary);
        QVERIFY(redDark.primary != greenDark.primary);
        QVERIFY(blueDark.surface != redDark.surface);

        // +60 degree analogous tertiary hue shift from primary hue.
        QVERIFY(std::abs(blueDark.tertiary.hueF() - blueDark.primary.hueF()) > 0.08);

        // High text contrast in both dark and light modes.
        QVERIFY(blueDark.onSurface.lightnessF() - blueDark.surface.lightnessF() > 0.55);
        QVERIFY(blueLight.surface.lightnessF() - blueLight.onSurface.lightnessF() > 0.55);
    }

    void systemThemeControllerPersistsPreferences() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("theme-test.ini"));

        {
            SystemThemeController theme(settingsPath);
            QSignalSpy changedSpy(&theme, &SystemThemeController::themeChanged);
            QVERIFY(theme.primary().isValid());
            QVERIFY(theme.surface().isValid());

            theme.setThemeMode(QStringLiteral("light"));
            QCOMPARE(theme.themeMode(), QStringLiteral("light"));
            QVERIFY(!theme.darkMode());
            QVERIFY(!changedSpy.isEmpty());

            theme.setBackdropMode(QStringLiteral("off"));
            QCOMPARE(theme.backdropMode(), QStringLiteral("off"));
        }

        {
            SystemThemeController reopened(settingsPath);
            QCOMPARE(reopened.themeMode(), QStringLiteral("light"));
            QVERIFY(!reopened.darkMode());
            QCOMPARE(reopened.backdropMode(), QStringLiteral("off"));
            QCOMPARE(reopened.accentSource(), QStringLiteral("windows"));
        }
    }

    void systemThemeControllerSupportsHeadphoneAccentSource() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("theme-headphone-accent.ini"));
        const QString pngPath = tempDir.filePath(QStringLiteral("hero-sample.png"));

        QImage hero(48, 48, QImage::Format_ARGB32);
        hero.fill(Qt::transparent);
        for (int y = 8; y < 40; ++y) {
            for (int x = 8; x < 40; ++x) {
                hero.setPixelColor(x, y, QColor(0x2D, 0x9C, 0x7A));
            }
        }
        QVERIFY(hero.save(pngPath, "PNG"));

        {
            SystemThemeController theme(settingsPath);
            QSignalSpy spy(&theme, &SystemThemeController::themeChanged);
            theme.setHeroImagePath(QUrl::fromLocalFile(pngPath).toString());
            theme.setHeadphoneAccentColor(QColor(0x2D, 0x9C, 0x7A));
            theme.setAccentSource(QStringLiteral("headphones"));
            QCOMPARE(theme.accentSource(), QStringLiteral("headphones"));
            QCOMPARE(theme.seedColor(), QColor(0x2D, 0x9C, 0x7A));
            QVERIFY(std::abs(theme.primary().hueF() - QColor(0x2D, 0x9C, 0x7A).hueF()) < 0.08);
            QVERIFY(!spy.isEmpty());
        }

        {
            SystemThemeController reopened(settingsPath);
            QCOMPARE(reopened.accentSource(), QStringLiteral("headphones"));
        }
    }

    void deviceArtworkManagerColorAndBackgroundProcessing() {
        QCOMPARE(DeviceArtworkManager::normalizeModelSlug(QStringLiteral("ULT WEAR (Custom)")), QStringLiteral("ult-wear"));
        QCOMPARE(DeviceArtworkManager::normalizeModelSlug(QStringLiteral("WF-C510")), QStringLiteral("wf-c510"));
        QCOMPARE(DeviceArtworkManager::matchBundledAsset(QStringLiteral("WH-CH520")), QStringLiteral("resources/devices/wh-ch520.png"));
        QVERIFY(DeviceArtworkManager::matchBundledAsset(QStringLiteral("WF-C510")).isEmpty());
        QCOMPARE(DeviceArtworkManager::colorSearchTerm(QStringLiteral("ULT WEAR"), QStringLiteral("green")), QStringLiteral("Forest Gray"));
        QCOMPARE(DeviceArtworkManager::colorSearchTerm(QStringLiteral("WH-1000XM5"), QStringLiteral("blue")), QStringLiteral("Midnight Blue"));

        // White studio backdrop should pass detection and be cleanly stripped around a colored headset core.
        QImage studioImg(64, 64, QImage::Format_ARGB32);
        studioImg.fill(QColor(252, 252, 252));
        for (int y = 16; y < 48; ++y) {
            for (int x = 16; x < 48; ++x) {
                studioImg.setPixelColor(x, y, QColor(41, 74, 115));
            }
        }
        QVERIFY(DeviceArtworkManager::hasUniformStudioBackground(studioImg));

        const QImage cutout = DeviceArtworkManager::stripSolidStudioBackground(studioImg);
        QVERIFY(!cutout.isNull());
        QCOMPARE(qAlpha(cutout.pixel(0, 0)), 0);
        const QColor centerPx = cutout.pixelColor(cutout.width() / 2, cutout.height() / 2);
        QCOMPARE(centerPx.alpha(), 255);
        QVERIFY(centerPx.blue() > centerPx.red());

        // Noisy / busy lifestyle backdrop must be rejected.
        QImage busyImg(64, 64, QImage::Format_ARGB32);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                busyImg.setPixelColor(x, y, ((x + y) % 2 == 0) ? QColor(200, 90, 40) : QColor(30, 80, 140));
            }
        }
        QVERIFY(!DeviceArtworkManager::hasUniformStudioBackground(busyImg));

        // Offline artwork resolution, automatic color matching, and disk cache reload.
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString cacheDir = tempDir.filePath(QStringLiteral("artwork_cache"));

        // Pre-populate cached unbundled model artwork.
        QDir().mkpath(cacheDir);
        QVERIFY(cutout.save(cacheDir + QStringLiteral("/wf-c510-blue.png"), "PNG"));

        {
            DeviceArtworkManager mgr(cacheDir, /*enableNetwork=*/false);
            mgr.resolveForDevice(
                QStringLiteral("A8:E6:E8:67:70:A3"),
                QStringLiteral("WF-C510"),
                QStringLiteral("blue"),
                QStringLiteral("resources/devices/wf-c700n.png"));
            QCOMPARE(mgr.artworkSource(), QStringLiteral("cached"));
            QCOMPARE(mgr.effectiveColorKey(), QStringLiteral("blue"));
            QCOMPARE(mgr.detectedColorKey(), QStringLiteral("blue"));
            QVERIFY(mgr.artworkUrl().startsWith(QStringLiteral("file:")));

            // Strict hardware automatic color follows newly reported color immediately.
            mgr.resolveForDevice(
                QStringLiteral("A8:E6:E8:67:70:A3"),
                QStringLiteral("WH-CH520"),
                QStringLiteral("cream"),
                QStringLiteral("resources/devices/wh-ch520.png"));
            QCOMPARE(mgr.effectiveColorKey(), QStringLiteral("cream"));
            QCOMPARE(mgr.detectedColorKey(), QStringLiteral("cream"));

            // Test color synthesis when a bundled image is recolored offline.
            const QImage recolored = DeviceArtworkManager::synthesizeColorVariant(cutout, QStringLiteral("red"));
            QVERIFY(!recolored.isNull());
            const QColor recoloredCenter = recolored.pixelColor(recolored.width() / 2, recolored.height() / 2);
            QVERIFY(recoloredCenter.red() > recoloredCenter.blue());
        }
    }

    void heroContrastAdaptsToDarkLightAndColorfulHeadsets() {
        auto makeSynthHeadset = [](const QColor& fill) {
            QImage img(64, 64, QImage::Format_ARGB32);
            img.fill(Qt::transparent);
            for (int y = 12; y < 52; ++y) {
                for (int x = 12; x < 52; ++x) {
                    img.setPixelColor(x, y, fill);
                }
            }
            return img;
        };

        const MaterialYouPalette darkPal = buildMaterialYouPalette(QColor(0x00, 0x78, 0xD4), true);
        const MaterialYouPalette lightPal = buildMaterialYouPalette(QColor(0x00, 0x78, 0xD4), false);

        const HeroVisualAdaptation blackOnDark = analyzeHeroContrast(makeSynthHeadset(QColor(0x1A, 0x1C, 0x22)), darkPal, true);
        const HeroVisualAdaptation blackOnLight = analyzeHeroContrast(makeSynthHeadset(QColor(0x1A, 0x1C, 0x22)), lightPal, false);
        QVERIFY(blackOnDark.darkHeadset);
        QVERIFY(!blackOnDark.lightHeadset);
        QVERIFY(blackOnDark.stageFill.lightnessF() - blackOnDark.meanLuminance >= 0.20);
        QVERIFY(blackOnLight.stageFill.lightnessF() - blackOnLight.meanLuminance >= 0.20);

        const HeroVisualAdaptation whiteOnDark = analyzeHeroContrast(makeSynthHeadset(QColor(0xEE, 0xF1, 0xF5)), darkPal, true);
        const HeroVisualAdaptation whiteOnLight = analyzeHeroContrast(makeSynthHeadset(QColor(0xEE, 0xF1, 0xF5)), lightPal, false);
        QVERIFY(whiteOnDark.lightHeadset);
        QVERIFY(!whiteOnDark.darkHeadset);
        QVERIFY(whiteOnDark.meanLuminance - whiteOnDark.stageFill.lightnessF() >= 0.20);
        QVERIFY(whiteOnLight.meanLuminance - whiteOnLight.stageFill.lightnessF() >= 0.20);

        const HeroVisualAdaptation blueOnDark = analyzeHeroContrast(makeSynthHeadset(QColor(0x2B, 0x6C, 0xE6)), darkPal, true);
        const HeroVisualAdaptation pinkOnDark = analyzeHeroContrast(makeSynthHeadset(QColor(0xD8, 0x98, 0xA8)), darkPal, true);
        QVERIFY(!blueOnDark.darkHeadset);
        QVERIFY(!blueOnDark.lightHeadset);
        QVERIFY(std::abs(blueOnDark.stageFill.lightnessF() - blueOnDark.meanLuminance) >= 0.20);
        QVERIFY(std::abs(pinkOnDark.stageFill.lightnessF() - pinkOnDark.meanLuminance) >= 0.20);
        // Chromatic dominant extraction keeps blue vs pink distinct.
        QVERIFY(blueOnDark.dominantColor.blue() > blueOnDark.dominantColor.red());
        QVERIFY(pinkOnDark.dominantColor.red() > pinkOnDark.dominantColor.green());
    }

    void fastStartupAndNonMicaFallback() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        QElapsedTimer ctorTimer;
        ctorTimer.start();
        NativeLdacController nativeLdac(tempDir.filePath(QStringLiteral("ldac-fast.ini")));
        const qint64 elapsedMs = ctorTimer.elapsed();
        QVERIFY2(elapsedMs < 250, qPrintable(QStringLiteral("NativeLdacController ctor blocked for %1 ms").arg(elapsedMs)));

        SystemThemeController theme(tempDir.filePath(QStringLiteral("theme-win10.ini")));
        theme.setBackdropMode(QStringLiteral("mica"));
        // Offscreen / non-Mica environments always normalize backdrop to opaque solid Material You surfaces.
        QVERIFY(!theme.micaSupported());
        QVERIFY(!theme.micaActive());
        QCOMPARE(theme.backdropMode(), QStringLiteral("off"));
        QCOMPARE(theme.bg().alpha(), 255);
        QCOMPARE(theme.surface().alpha(), 255);
        QVERIFY(theme.heroStageFill().isValid());
    }

    void materialYouAppIconAdaptsToPalette() {
        const MaterialYouPalette blueDark = buildMaterialYouPalette(QColor(0x00, 0x78, 0xD4), true);
        const MaterialYouPalette redDark = buildMaterialYouPalette(QColor(0xD8, 0x3B, 0x01), true);
        const MaterialYouPalette blueLight = buildMaterialYouPalette(QColor(0x00, 0x78, 0xD4), false);

        const QImage imgBlueDark = SystemThemeController::renderMaterialYouAppIconImage(blueDark, true, 64);
        const QImage imgRedDark = SystemThemeController::renderMaterialYouAppIconImage(redDark, true, 64);
        const QImage imgBlueLight = SystemThemeController::renderMaterialYouAppIconImage(blueLight, false, 64);

        QCOMPARE(imgBlueDark.size(), QSize(64, 64));
        QCOMPARE(imgRedDark.size(), QSize(64, 64));
        QCOMPARE(imgBlueLight.size(), QSize(64, 64));

        // Tile corner inside the squircle differs clearly between seed palettes and dark/light modes.
        QCOMPARE(imgBlueDark.pixelColor(16, 16) != imgRedDark.pixelColor(16, 16), true);
        QCOMPARE(imgBlueDark.pixelColor(16, 16) != imgBlueLight.pixelColor(16, 16), true);
        // Transparent outer margin outside the rounded squircle corners.
        QCOMPARE(imgBlueDark.pixelColor(0, 0).alpha(), 0);
    }

    void trayTooltipAndControllerExposeDseeMultipointAndPriority() {
        QCOMPARE(
            TrayManager::formatTooltip(true, "ULT WEAR", 75, -1, -1, -1, false, "Disconnected", "Charging", "AAC", true, "DSEE"),
            QString("ULT WEAR — 75% · AAC + DSEE"));
        QCOMPARE(
            TrayManager::formatTooltip(true, "WH-1000XM5", 80, -1, -1, -1, false, "Disconnected", "Charging", "LDAC", true, "DSEE Extreme"),
            QString("WH-1000XM5 — 80% · LDAC + DSEE Extreme"));

        auto transport = std::make_shared<ReplyTransport>();
        auto service = std::make_shared<core::DeviceService>(transport);
        service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "ULT WEAR");
        DeviceCenterController controller(nullptr, service);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 3000);

        QVERIFY(controller.hasMultipoint());
        QVERIFY(controller.hasConnectionPriority());
        QCOMPARE(controller.codec(), QString("AAC"));
        QCOMPARE(controller.multipoint(), true);
        QCOMPARE(controller.connectionPriority(), QString("sound_quality"));
        QCOMPARE(controller.dseeType(), QString("DSEE Extreme"));
        QCOMPARE(controller.dsee(), false);
        QCOMPARE(controller.dseeActive(), false);

        controller.setMultipoint(false);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.multipoint(), false);
        bool sawGsMultipointOff = false;
        for (const auto& raw : transport->sentFrames()) {
            const auto p = protocol::FrameCodec::decode(raw).payload;
            if (p == std::vector<uint8_t>{0xd8, 0xd1, 0x00, 0x01}) {
                sawGsMultipointOff = true;
            }
        }
        QVERIFY(sawGsMultipointOff);

        controller.setConnectionPriority("stable_connection");
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.connectionPriority(), QString("stable_connection"));

        // Verify tray tooltip appends "+ DSEE" right next to codec only when dseeActive is true,
        // and hides it when UPSCALING_EFFECT reports INVALID (e.g. LDAC active).
        controller.setDsee(true);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QCOMPARE(controller.dsee(), true);
        QCOMPARE(controller.dseeActive(), true);
        TrayManager tray(&controller);
        tray.setActiveCodecOverride("AAC");
        QVERIFY(tray.tooltipText().contains("AAC + DSEE"));

        transport->notify({0x15, 0x03, 0x02, 0x02}); // INVALID on LDAC
        QTRY_VERIFY_WITH_TIMEOUT(!controller.dseeActive(), 2000);
        tray.setActiveCodecOverride("LDAC");
        QVERIFY(!tray.tooltipText().contains("DSEE"));
    }

    void nativeLdacControllerAutoSyncsWithWinUsbPresence() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        NativeLdacController ldac(tempDir.filePath(QStringLiteral("winusb_autosync.ini")));

        ldac.setPreferredCodec(QStringLiteral("aac"));
        QCOMPARE(ldac.preferredCodec(), QStringLiteral("aac"));

        QVariantMap winUsbDev;
        winUsbDev.insert(QStringLiteral("vid"), QStringLiteral("8087"));
        winUsbDev.insert(QStringLiteral("pid"), QStringLiteral("07DC"));
        winUsbDev.insert(QStringLiteral("friendlyName"), QStringLiteral("Intel Wireless Bluetooth"));

        QVariantMap usbAdapterWinUsb;
        usbAdapterWinUsb.insert(QStringLiteral("instanceId"), QStringLiteral("USB\\VID_8087&PID_07DC\\0001"));
        usbAdapterWinUsb.insert(QStringLiteral("friendlyName"), QStringLiteral("Intel Wireless Bluetooth"));
        usbAdapterWinUsb.insert(QStringLiteral("vid"), QStringLiteral("8087"));
        usbAdapterWinUsb.insert(QStringLiteral("pid"), QStringLiteral("07DC"));
        usbAdapterWinUsb.insert(QStringLiteral("usingWinUsb"), true);
        usbAdapterWinUsb.insert(QStringLiteral("knownBluetooth"), true);

        ldac.syncWinUsbAdaptersState(QVariantList{winUsbDev}, QVariantList{usbAdapterWinUsb}, /*allowAutoStart=*/false);
        QVERIFY(ldac.winUsbInstalled());
        QVERIFY(ldac.hasBluetoothUsbAdapter());
        QVERIFY(ldac.useIntegratedEngine());
        QCOMPARE(ldac.primaryUsbAdapterInstanceId(), QStringLiteral("USB\\VID_8087&PID_07DC\\0001"));

        QVariantMap usbAdapterStock = usbAdapterWinUsb;
        usbAdapterStock.insert(QStringLiteral("usingWinUsb"), false);
        usbAdapterStock.insert(QStringLiteral("service"), QStringLiteral("BTHUSB"));
        ldac.syncWinUsbAdaptersState(QVariantList{}, QVariantList{usbAdapterStock}, /*allowAutoStart=*/false);
        QVERIFY(!ldac.winUsbInstalled());
        QVERIFY(ldac.hasBluetoothUsbAdapter());
        QVERIFY(!ldac.useIntegratedEngine());
        QCOMPARE(ldac.preferredCodec(), QStringLiteral("aac"));
    }

    void i18nExposesAncAndLdacInfoTranslationsAcrossLocales() {
        auto& i18n = I18nManager::instance();
        for (const char* locale : {"en", "es", "pt_BR", "de", "fr", "ja"}) {
            const QString lang = QString::fromLatin1(locale);
            QCOMPARE(i18n.translate(QStringLiteral("noise_cancelling"), lang), QStringLiteral("ANC"));
            QVERIFY(i18n.translate(QStringLiteral("nc_mode_label"), lang) != QStringLiteral("nc_mode_label"));
            QVERIFY(i18n.translate(QStringLiteral("ldac_toggle_title"), lang) != QStringLiteral("ldac_toggle_title"));
            QVERIFY(i18n.translate(QStringLiteral("ldac_toggle_more_info"), lang) != QStringLiteral("ldac_toggle_more_info"));
            QVERIFY(i18n.translate(QStringLiteral("ldac_info_title"), lang) != QStringLiteral("ldac_info_title"));
            QVERIFY(i18n.translate(QStringLiteral("nav_audio_engine"), lang) != QStringLiteral("nav_audio_engine"));
            QVERIFY(i18n.translate(QStringLiteral("af_title"), lang) != QStringLiteral("af_title"));
            QVERIFY(i18n.translate(QStringLiteral("eq_preset_custom"), lang) != QStringLiteral("eq_preset_custom"));
        }
        QCOMPARE(i18n.translate(QStringLiteral("ldac_toggle_title"), QStringLiteral("es")), QStringLiteral("Activar LDAC"));
        QCOMPARE(i18n.translate(QStringLiteral("nc_mode_label"), QStringLiteral("es")), QStringLiteral("Modo de cancelación"));
        QCOMPARE(i18n.translate(QStringLiteral("ldac_toggle_more_info"), QStringLiteral("es")), QStringLiteral("Clic para más información"));
        QCOMPARE(i18n.translate(QStringLiteral("ldac_toggle_title"), QStringLiteral("en")), QStringLiteral("Enable LDAC"));
        QCOMPARE(i18n.translate(QStringLiteral("nc_mode_label"), QStringLiteral("en")), QStringLiteral("Noise Mode"));
    }

    void trayManagerFastDoubleClickClassification() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        TrayManager tray(nullptr, tempDir.filePath(QStringLiteral("tray_double_click.ini")));

        // 1. Single click opens/toggles tray popup.
        QCOMPARE(
            tray.classifyTrayActivation(static_cast<int>(QSystemTrayIcon::Trigger), 1000),
            TrayManager::TrayActivationAction::TogglePopup);

        // 2. Rapid double-click within kFastDoubleClickMs opens the main window.
        QCOMPARE(
            tray.classifyTrayActivation(
                static_cast<int>(QSystemTrayIcon::DoubleClick),
                1000 + TrayManager::kFastDoubleClickMs - 40),
            TrayManager::TrayActivationAction::OpenWindow);

        // 3. Slow second click (> kFastDoubleClickMs, e.g. accidental open then close) only toggles/closes the popup.
        QCOMPARE(
            tray.classifyTrayActivation(static_cast<int>(QSystemTrayIcon::Trigger), 2000),
            TrayManager::TrayActivationAction::TogglePopup);
        QCOMPARE(
            tray.classifyTrayActivation(
                static_cast<int>(QSystemTrayIcon::DoubleClick),
                2000 + TrayManager::kFastDoubleClickMs + 120),
            TrayManager::TrayActivationAction::TogglePopup);

        // 4. Orphan DoubleClick without an immediately preceding Trigger only toggles popup.
        QCOMPARE(
            tray.classifyTrayActivation(static_cast<int>(QSystemTrayIcon::DoubleClick), 2400),
            TrayManager::TrayActivationAction::TogglePopup);
    }

    void sonyDiscoveryMonitorSyncsControllerWhenNativeStreamReconnects() {
        class StreamSyncMockService : public core::IDeviceService {
        public:
            mutable std::mutex mtx;
            std::atomic<bool> connected{false};
            std::atomic<int> connectCalls{0};
            std::string selectedAddr;
            std::string selectedName;
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress& addr, std::string_view name) override {
                std::lock_guard lock(mtx);
                selectedAddr = addr.str();
                selectedName = std::string(name);
                connected = true;
                ++connectCalls;
            }
            void disconnect() noexcept override { connected = false; }
            bool isConnected() const noexcept override { return connected.load(); }
            std::string selectedAddress() const override {
                std::lock_guard lock(mtx);
                return selectedAddr;
            }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                return std::make_shared<protocol::DeviceState>();
            }
        };

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        auto svc = std::make_shared<StreamSyncMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

        SonyDiscoveryMonitor monitor(
            &controller,
            nullptr,
            tempDir.filePath(QStringLiteral("stream_sync.ini")),
            []() { return std::vector<NearbySonyCandidate>{}; },
            [](const QString&, const QString&) { return PairOperationResult{true, {}}; });

        // 1. Direct A2DP connect/stream from Audio Engine connects RFCOMM controller automatically.
        monitor.syncControllerWithNativeStream(
            true,
            QStringLiteral("A8:E6:E8:67:70:A3"),
            QStringLiteral("ULT WEAR"),
            0);
        QTRY_COMPARE_WITH_TIMEOUT(svc->connectCalls.load(), 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 2000);
        QCOMPARE(controller.deviceAddress(), QStringLiteral("A8:E6:E8:67:70:A3"));

        // 2. Repeated state updates for the same active stream do not spuriously reconnect.
        monitor.syncControllerWithNativeStream(
            true,
            QStringLiteral("A8:E6:E8:67:70:A3"),
            QStringLiteral("ULT WEAR"),
            0);
        QTest::qWait(50);
        QCOMPARE(svc->connectCalls.load(), 1);

        // 3. After disconnect/stop and direct reconnect from Audio Engine, RFCOMM reconnects cleanly.
        controller.disconnectDevice();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 2000);
        monitor.syncControllerWithNativeStream(false, {});
        monitor.syncControllerWithNativeStream(
            true,
            QStringLiteral("A8:E6:E8:67:70:A3"),
            QStringLiteral("ULT WEAR"),
            0);
        QTRY_COMPARE_WITH_TIMEOUT(svc->connectCalls.load(), 2, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 2000);
    }

    void modelCapabilitiesPropagateToController() {
        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("11:22:33:44:55:66"), "WF-1000XM5");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QVERIFY(controller.hasDualBattery());
            QVERIFY(controller.isTwsBattery());
            QVERIFY(controller.hasAnc());
            QVERIFY(controller.hasAmbient());
            QVERIFY(controller.hasAutoPowerOff());
            QVERIFY(controller.hasLdac());
            QVERIFY(controller.hasAnyAudioFeature());
            QVERIFY(controller.hasBattery());
            QVERIFY(controller.hasCodecInfo());
            QCOMPARE(controller.batteryLeft(), 81);
            QCOMPARE(controller.batteryRight(), 79);
            QCOMPARE(controller.batteryCase(), 85);
        }
        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("11:22:33:44:55:77"), "WH-CH520");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QVERIFY(!controller.hasAnc());
            QVERIFY(!controller.hasAmbient());
            QVERIFY(!controller.hasLdac());
            QVERIFY(controller.hasEqualizer());
            QVERIFY(controller.hasAnyAudioFeature());
            QVERIFY(!controller.hasDualBattery());
            QVERIFY(!controller.hasExtraBass());
            QVERIFY(!controller.isTwsBattery());
        }
        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("11:22:33:44:55:78"), "WH-CH510");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QVERIFY(!controller.hasAnc());
            QVERIFY(!controller.hasAmbient());
            QVERIFY(!controller.hasLdac());
            QVERIFY(!controller.hasEqualizer());
            QVERIFY(!controller.hasAnyAudioFeature());
            QVERIFY(controller.hasBattery());
            QVERIFY(controller.hasCodecInfo());
        }
        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("11:22:33:44:55:88"), "WH-XB910N");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QVERIFY(controller.hasExtraBass());
            QVERIFY(!controller.hasUltMode());
            QVERIFY(controller.hasAnc());
            QVERIFY(controller.hasLdac());
            QVERIFY(!controller.hasDualBattery());
        }
        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("11:22:33:44:55:99"), "MDR-XB950N1");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QVERIFY(controller.hasAnc());
            QVERIFY(!controller.hasAmbient());
            QVERIFY(!controller.hasEqualizer());
            QVERIFY(!controller.hasLdac());
            QVERIFY(controller.hasExtraBass());
            QVERIFY(!controller.hasAnyAudioFeature());
        }
    }

    void twsCaseBatteryLiveOnlyAndRememberLast() {
        QSettings settings("SonyBridge", "SonyDeviceCenter");
        const QVariant prevRemember = settings.value("battery/rememberCaseBattery");
        const QString devKey = QStringLiteral("AABBCC112233");
        const QVariant prevLast = settings.value("battery/lastCase/" + devKey);
        const auto cleanup = [&]() {
            if (prevRemember.isValid()) settings.setValue("battery/rememberCaseBattery", prevRemember);
            else settings.remove("battery/rememberCaseBattery");
            if (prevLast.isValid()) settings.setValue("battery/lastCase/" + devKey, prevLast);
            else settings.remove("battery/lastCase/" + devKey);
        };
        struct ScopeExit {
            std::function<void()> fn;
            ~ScopeExit() { fn(); }
        } guard{cleanup};

        settings.remove("battery/rememberCaseBattery");
        settings.remove("battery/lastCase/" + devKey);

        QTemporaryDir trayDir;
        QVERIFY(trayDir.isValid());
        const QString trayIni = trayDir.filePath(QStringLiteral("tray_test.ini"));

        {
            auto transport = std::make_shared<ReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("AA:BB:CC:11:22:33"), "WF-1000XM5");
            DeviceCenterController controller(nullptr, service);
            TrayManager tray(&controller, trayIni);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);

            QCOMPARE(controller.rememberCaseBattery(), false);
            QCOMPARE(controller.batteryCase(), 85);
            QCOMPARE(controller.effectiveBatteryCase(), 85);
            QCOMPARE(controller.caseBatteryLive(), true);
            QVERIFY(tray.tooltipText().contains(QStringLiteral("Case 85%")));

            // Case closes / stops reporting -> raw unavailable byte 0xFF
            transport->notify({0x25, 0x0a, 0xff, 0x00});
            QTRY_COMPARE_WITH_TIMEOUT(controller.batteryCase(), -1, 1000);
            QCOMPARE(controller.batteryLeft(), 81);
            QCOMPARE(controller.batteryRight(), 79);
            QCOMPARE(controller.caseBatteryLive(), false);
            QCOMPARE(controller.effectiveBatteryCase(), -1);
            QVERIFY(!tray.tooltipText().contains(QStringLiteral("Case")));

            // User chooses to remember last reported case charge
            controller.setRememberCaseBattery(true);
            QCOMPARE(controller.rememberCaseBattery(), true);
            QCOMPARE(controller.caseBatteryLive(), false);
            QCOMPARE(controller.effectiveBatteryCase(), 85);
            QVERIFY(tray.tooltipText().contains(QStringLiteral("Case 85%")));

            // Case opens again with updated reading 62%
            transport->notify({0x25, 0x0a, 62, 0x00});
            QTRY_COMPARE_WITH_TIMEOUT(controller.effectiveBatteryCase(), 62, 1000);
            QCOMPARE(controller.caseBatteryLive(), true);
        }

        // Reconnect while case is already closed: initial 0x22 0x0a returns 0xFF (unavailable),
        // so persisted "remember last" restores 62% without being overwritten.
        {
            struct ClosedCaseReplyTransport : public ReplyTransport {
                size_t send(std::span<const std::byte> data) override {
                    std::vector<uint8_t> bytes;
                    for (auto b : data) bytes.push_back(static_cast<uint8_t>(b));
                    auto frame = sony::protocol::FrameCodec::decode(bytes);
                    if (frame.type == sony::protocol::DataType::DataMdr &&
                        frame.payload.size() >= 2 &&
                        frame.payload[0] == 0x22 && frame.payload[1] == 0x0a) {
                        const auto count = sony::transport::FakeTransport::send(data);
                        queueIncoming(sony::protocol::FrameCodec::encode(
                            {sony::protocol::DataType::Ack, static_cast<uint8_t>(1 - (frame.sequence & 1)), {}}));
                        notify({0x23, 0x0a, 0xff, 0x00});
                        return count;
                    }
                    return ReplyTransport::send(data);
                }
            };

            auto transport = std::make_shared<ClosedCaseReplyTransport>();
            auto service = std::make_shared<core::DeviceService>(transport);
            service->connect(transport::DeviceAddress("AA:BB:CC:11:22:33"), "WF-1000XM5");
            DeviceCenterController controller(nullptr, service);
            QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
            QCOMPARE(controller.rememberCaseBattery(), true);
            QCOMPARE(controller.batteryCase(), -1);
            QCOMPARE(controller.caseBatteryLive(), false);
            QCOMPARE(controller.effectiveBatteryCase(), 62);
        }
    }

    void nativeLdacDefaultsToWindowsDefaultAudioAndPersists() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString ldacIni = tempDir.filePath("ldac_audio_default.ini");

        {
            NativeLdacController nativeLdac(ldacIni);
            QCOMPARE(nativeLdac.selectedAudioDeviceId(), QString());
            nativeLdac.refreshAdaptersAndAudioAsync();
            QTRY_VERIFY_WITH_TIMEOUT(!nativeLdac.audioOutputDevices().isEmpty(), 3000);

            const QVariantMap firstRow = nativeLdac.audioOutputDevices().first().toMap();
            QCOMPARE(firstRow.value(QStringLiteral("id")).toString(), QString());
            QCOMPARE(firstRow.value(QStringLiteral("isDefaultAuto")).toBool(), true);
            // Must remain on Windows Default (Auto) after probe completes.
            QCOMPARE(nativeLdac.selectedAudioDeviceId(), QString());

            nativeLdac.setSelectedAudioDeviceId(QStringLiteral("custom-endpoint-id"));
            QCOMPARE(nativeLdac.selectedAudioDeviceId(), QStringLiteral("custom-endpoint-id"));
        }

        {
            NativeLdacController reloaded(ldacIni);
            QCOMPARE(reloaded.selectedAudioDeviceId(), QStringLiteral("custom-endpoint-id"));
            reloaded.setSelectedAudioDeviceId(QString());
            QCOMPARE(reloaded.selectedAudioDeviceId(), QString());
        }

        {
            NativeLdacController reloadedAuto(ldacIni);
            QCOMPARE(reloadedAuto.selectedAudioDeviceId(), QString());
        }
    }

    void staleBatteryReadingPersistsUntilDisconnect() {
        class StaleBatteryMockService : public core::IDeviceService {
        public:
            std::atomic<bool> connected{true};
            void tick() override {}
            std::vector<core::DiscoveredDevice> discoverDevices() override { return {}; }
            void connect(const transport::DeviceAddress&, std::string_view) override { connected.store(true); }
            void disconnect() noexcept override { connected.store(false); }
            bool isConnected() const noexcept override { return connected.load(); }
            core::SonyDevice* activeDevice() noexcept override { return nullptr; }
            protocol::DeviceStateSnapshot snapshot() const override {
                auto st = std::make_shared<protocol::DeviceState>();
                st->battery.main = 64;
                st->features["battery"] = {"stale", 1234, "Timeout"};
                return st;
            }
        };

        auto svc = std::make_shared<StaleBatteryMockService>();
        DeviceCenterController controller(nullptr, svc);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QVERIFY(controller.isConnected());
        QCOMPARE(controller.batteryLevel(), 64);

        controller.disconnectDevice();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 2000);
        QVERIFY(!controller.isConnected());
        QCOMPARE(controller.batteryLevel(), -1);
    }

    void diagnosticLogManagerCapturesAndExportsTxt() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString btLogPath = tempDir.filePath(QStringLiteral("native-btstack.log"));
        {
            QFile btFile(btLogPath);
            QVERIFY(btFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text));
            btFile.write("[2026-12-19 03:30:00.001] a2dp_stream_started codec=LDAC\n");
            btFile.close();
        }

        DiagnosticLogManager logMgr;
        logMgr.setBtstackLogPath(btLogPath);
        logMgr.install();

        sony::Logger::info(sony::LogCategory::Device, "Test XM4 connected");
        const uint8_t txBytes[] = {0x10, 0x00};
        const uint8_t rxBytes[] = {0x11, 0x00, 76, 0x00};
        sony::Logger::logTx(txBytes, sony::Logger::describePayload(txBytes));
        sony::Logger::logRx(rxBytes, sony::Logger::describePayload(rxBytes));

        const QString outPath = tempDir.filePath(QStringLiteral("exported-logs.txt"));
        QVERIFY(logMgr.exportLogsToFile(outPath));
        QVERIFY(!logMgr.lastExportError());
        QCOMPARE(logMgr.lastExportPath(), outPath);
        logMgr.uninstall();

        QFile exported(outPath);
        QVERIFY(exported.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString content = QString::fromUtf8(exported.readAll());
        QVERIFY(content.contains(QStringLiteral("Sony Device Center - Diagnostic Report")));
        QVERIFY(content.contains(QStringLiteral("--- Device Snapshot ---")));
        QVERIFY(content.contains(QStringLiteral("--- Native LDAC Engine Snapshot ---")));
        QVERIFY(content.contains(QStringLiteral("Test XM4 connected")));
        QVERIFY(content.contains(QStringLiteral("V1_BATTERY_GET")));
        QVERIFY(content.contains(QStringLiteral("V1_BATTERY_RET level=76 chg=0")));
        QVERIFY(content.contains(QStringLiteral("a2dp_stream_started codec=LDAC")));
    }
};
QTEST_GUILESS_MAIN(DeviceControllerTests)
#include "DeviceControllerTests.moc"
