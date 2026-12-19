#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QWindow>
#include <QIcon>
#include <QTimer>

#include <algorithm>
#include <fstream>
#include <string>

#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
#include "sony/ldac/WinUsbDriverInstaller.h"
#endif

#include "DeviceArtworkManager.h"
#include "DeviceCenterController.h"
#include "DiagnosticLogManager.h"
#include "NativeLdacController.h"
#include "SonyDiscoveryMonitor.h"
#include "SystemThemeController.h"
#include "TrayManager.h"
#include "WearPlaybackController.h"

int main(int argc, char *argv[]) {
#ifdef SONY_HAS_NATIVE_LDAC_ENGINE
    bool driverOpRequested = false;
    bool installWinUsb = false;
    std::string driverInstanceId;
    std::string driverResultFile;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--install-winusb" && i + 1 < argc) {
            driverOpRequested = true;
            installWinUsb = true;
            driverInstanceId = argv[++i];
        } else if (arg == "--uninstall-winusb" && i + 1 < argc) {
            driverOpRequested = true;
            installWinUsb = false;
            driverInstanceId = argv[++i];
        } else if (arg == "--result-file" && i + 1 < argc) {
            driverResultFile = argv[++i];
        }
    }
    if (driverOpRequested) {
        const sony::ldac::WinUsbDriverOpResult res = installWinUsb
            ? sony::ldac::installWinUsbDriverElevated(driverInstanceId)
            : sony::ldac::uninstallWinUsbDriverElevated(driverInstanceId);
        if (!driverResultFile.empty()) {
            std::string cleanMsg = res.message;
            std::replace(cleanMsg.begin(), cleanMsg.end(), '\r', ' ');
            std::replace(cleanMsg.begin(), cleanMsg.end(), '\n', ' ');
            std::ofstream out(driverResultFile, std::ios::binary | std::ios::trunc);
            if (out.is_open()) {
                out << "ok=" << (res.success ? "1" : "0") << "\n"
                    << "reboot=" << (res.rebootRequired ? "1" : "0") << "\n"
                    << "cancelled=" << (res.cancelled ? "1" : "0") << "\n"
                    << "message=" << cleanMsg << "\n";
            }
        }
        return res.success ? 0 : 1;
    }
#endif

    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen")) {
#if defined(Q_OS_WIN)
        // Use the hardware D3D11 threaded scene-graph renderer on Windows so
        // animations pace with the monitor's native VBlank (including 200+ Hz
        // displays) instead of a fixed timer interval.
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
#endif
        QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
        fmt.setAlphaBufferSize(8);
        fmt.setSwapInterval(1);
        QSurfaceFormat::setDefaultFormat(fmt);
        QQuickWindow::setDefaultAlphaBuffer(true);
    }

    QApplication app(argc, argv);

    // Main.qml customises background/handle/indicator on its controls. The
    // native "Windows" and "macOS" styles Qt picks by default there refuse
    // that (one warning per control, and native-looking widgets), so pin the
    // one style that honours customisation on every platform.
    QQuickStyle::setStyle("Basic");
    app.setApplicationName("Sony Device Center");
    app.setOrganizationName("SonyBridge");
    app.setApplicationVersion(SONY_DEVICE_CENTER_VERSION);

    // Wayland and the GNOME/KDE shells match a window to its .desktop entry by
    // this name; without it the taskbar falls back to a generic placeholder
    // even though the window icon below is set.
    QGuiApplication::setDesktopFileName("sony-device-center");

    // The raster form is used deliberately: QIcon can only read the SVG brand
    // asset when Qt's qsvg image plugin is deployed alongside the binary.
    app.setWindowIcon(QIcon(":/resources/brand/app-icon.png"));

    sony::devicecenter::DiagnosticLogManager diagnosticLogs;
    diagnosticLogs.install();

    sony::devicecenter::DeviceCenterController controller;
    sony::devicecenter::TrayManager trayManager(&controller);
    sony::devicecenter::WearPlaybackController wearPlayback(&controller);
    sony::devicecenter::NativeLdacController nativeLdac;
    diagnosticLogs.attachControllers(&controller, &nativeLdac);
    sony::devicecenter::SonyDiscoveryMonitor sonyScanner(&controller, &nativeLdac);
    sony::devicecenter::SystemThemeController systemTheme;
    sony::devicecenter::DeviceArtworkManager artworkManager;

    QObject::connect(&artworkManager, &sony::devicecenter::DeviceArtworkManager::artworkChanged,
                     &systemTheme, [&artworkManager, &systemTheme]() {
        systemTheme.setHeroImagePath(artworkManager.artworkUrl());
        systemTheme.setHeadphoneAccentColor(artworkManager.hardwareAccentColor());
    });

    auto syncBrandIcon = [&app, &trayManager, &systemTheme]() {
        const QIcon icon = systemTheme.appIcon();
        if (!icon.isNull()) {
            app.setWindowIcon(icon);
            trayManager.setCustomAppIcon(icon);
        }
    };
    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen")) {
        syncBrandIcon();
        QObject::connect(&systemTheme, &sony::devicecenter::SystemThemeController::themeChanged,
                         &app, syncBrandIcon);
    }

    bool lastWinUsbInstalled = nativeLdac.winUsbInstalled();
    QObject::connect(&nativeLdac, &sony::devicecenter::NativeLdacController::stateChanged, &trayManager, [&]() {
        trayManager.setActiveCodecOverride(nativeLdac.streaming() ? nativeLdac.activeCodecSummary() : QString{});
        const bool nowWinUsbInstalled = nativeLdac.winUsbInstalled();
        if (nowWinUsbInstalled != lastWinUsbInstalled) {
            lastWinUsbInstalled = nowWinUsbInstalled;
            controller.refreshDiscoveredDevices();
        }
    });
    QObject::connect(&sonyScanner, &sony::devicecenter::SonyDiscoveryMonitor::notificationRequested,
                     &trayManager, &sony::devicecenter::TrayManager::showNotification);

    if (qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen")) {
        nativeLdac.setAutoStartOnEnable(true);
        QTimer::singleShot(50, &nativeLdac, &sony::devicecenter::NativeLdacController::autoStartIfConfigured);
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.rootContext()->setContextProperty("trayManager", &trayManager);
    engine.rootContext()->setContextProperty("wearPlayback", &wearPlayback);
    engine.rootContext()->setContextProperty("nativeLdac", &nativeLdac);
    engine.rootContext()->setContextProperty("sonyScanner", &sonyScanner);
    engine.rootContext()->setContextProperty("systemTheme", &systemTheme);
    engine.rootContext()->setContextProperty("artworkManager", &artworkManager);
    engine.rootContext()->setContextProperty("diagnosticLogs", &diagnosticLogs);

    const QUrl url(QStringLiteral("qrc:/qml/Main.qml"));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated,
                     &app, [url, &systemTheme](QObject *obj, const QUrl &objUrl) {
        if (!obj && url == objUrl) {
            QCoreApplication::exit(-1);
            return;
        }
        if (auto* win = qobject_cast<QWindow*>(obj)) {
            systemTheme.attachWindow(win);
        }
    }, Qt::QueuedConnection);

    engine.load(url);

    return app.exec();
}
