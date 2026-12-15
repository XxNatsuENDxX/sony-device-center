#pragma once

#include <QElapsedTimer>
#include <QIcon>
#include <QObject>
#include <QPoint>
#include <QString>
#include <array>
#include <memory>

class QAction;
class QActionGroup;
class QMenu;
class QSettings;
class QSystemTrayIcon;

namespace sony::devicecenter {

class DeviceCenterController;

class TrayManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool trayAvailable READ trayAvailable CONSTANT)
    Q_PROPERTY(bool trayEnabled READ trayEnabled WRITE setTrayEnabled NOTIFY settingsChanged)
    Q_PROPERTY(bool trayShowBatteryPercent READ trayShowBatteryPercent WRITE setTrayShowBatteryPercent NOTIFY settingsChanged)
    Q_PROPERTY(bool closeToTray READ closeToTray WRITE setCloseToTray NOTIFY settingsChanged)
    Q_PROPERTY(bool shouldMinimizeOnClose READ shouldMinimizeOnClose NOTIFY settingsChanged)
    Q_PROPERTY(int effectiveBattery READ effectiveBattery NOTIFY stateChanged)
    Q_PROPERTY(QString batteryBadgeText READ batteryBadgeText NOTIFY stateChanged)
    Q_PROPERTY(QString tooltipText READ tooltipText NOTIFY stateChanged)

public:
    explicit TrayManager(DeviceCenterController* controller,
                         QString settingsFile = {},
                         QObject* parent = nullptr);
    ~TrayManager() override;

    [[nodiscard]] bool trayAvailable() const;
    [[nodiscard]] bool trayEnabled() const;
    [[nodiscard]] bool trayShowBatteryPercent() const;
    [[nodiscard]] bool closeToTray() const;
    [[nodiscard]] bool shouldMinimizeOnClose() const;

    [[nodiscard]] int effectiveBattery() const;
    [[nodiscard]] QString batteryBadgeText() const;
    [[nodiscard]] QString tooltipText() const;

    Q_INVOKABLE void setTrayEnabled(bool enabled);
    Q_INVOKABLE void setTrayShowBatteryPercent(bool show);
    Q_INVOKABLE void setCloseToTray(bool closeToTray);
    Q_INVOKABLE void setActiveCodecOverride(const QString& codecSummary);
    void setCustomAppIcon(const QIcon& icon);

    Q_INVOKABLE QPoint popupPosition(int popupWidth, int popupHeight) const;
    Q_INVOKABLE void requestShowPopup();
    Q_INVOKABLE void showNotification(const QString& title, const QString& message);
    Q_INVOKABLE void quitApp();

    enum class TrayActivationAction {
        None,
        TogglePopup,
        OpenWindow
    };
    static constexpr qint64 kFastDoubleClickMs = 180;

    /// Classifies tray icon clicks so only a rapid double-click opens the main window,
    /// while a second click shortly after accidentally opening the tray closes it instead.
    [[nodiscard]] TrayActivationAction classifyTrayActivation(int activationReason, qint64 nowMs);

    // Pure helpers (unit-testable without a GUI event loop or tray backend).
    [[nodiscard]] static int computeEffectiveBattery(int mainLevel, int leftLevel, int rightLevel);
    [[nodiscard]] static QString formatBadgeText(bool connected, int effectiveBattery);
    [[nodiscard]] static QString formatTooltip(
        bool connected,
        const QString& deviceName,
        int mainLevel,
        int leftLevel,
        int rightLevel,
        int caseLevel,
        bool charging,
        const QString& disconnectedLabel,
        const QString& chargingLabel,
        const QString& codec = {},
        bool dseeActive = false,
        const QString& dseeLabel = QStringLiteral("DSEE"));
    [[nodiscard]] static QIcon renderBatteryIcon(
        bool connected,
        int percent,
        bool charging,
        bool showPercent);

signals:
    void settingsChanged();
    void stateChanged();
    void trayPopupRequested();
    void openWindowRequested();
    void notificationClicked();

private:
    std::unique_ptr<QSettings> _createSettings() const;
    void _loadSettings();
    void _saveSettings() const;
    void _syncQuitOnLastWindowClosed();
    void _setupTray();
    void _refreshAll();
    void _refreshMenu();
    void _refreshIconAndTooltip();

    DeviceCenterController* _controller{nullptr};
    QString _settingsFile;
    bool _trayAvailable{false};
    bool _trayEnabled{true};
    bool _trayShowBatteryPercent{true};
    bool _closeToTray{true};

    QSystemTrayIcon* _trayIcon{nullptr};
    std::unique_ptr<QMenu> _menu;
    QAction* _headerAction{nullptr};
    QAction* _ancAction{nullptr};
    QAction* _ambientAction{nullptr};
    QAction* _offAction{nullptr};
    QActionGroup* _ncGroup{nullptr};
    QMenu* _ambientMenu{nullptr};
    QAction* _focusOnVoiceAction{nullptr};
    QActionGroup* _ambientLevelGroup{nullptr};
    std::array<QAction*, 4> _ambientLevelActions{};
    QAction* _openAction{nullptr};
    QAction* _quitAction{nullptr};
    QString _activeCodecOverride;
    QIcon _customAppIcon;
    QElapsedTimer _activationClock;
    qint64 _lastTriggerMs{-1};
};

} // namespace sony::devicecenter

