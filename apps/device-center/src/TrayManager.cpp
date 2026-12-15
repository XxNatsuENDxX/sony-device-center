#include "TrayManager.h"
#include "DeviceCenterController.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QFont>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QRect>
#include <QScreen>
#include <QSettings>
#include <QSystemTrayIcon>
#include <algorithm>
#include <array>

namespace sony::devicecenter {

namespace {
constexpr const char* kSettingsOrg = "SonyBridge";
constexpr const char* kSettingsApp = "SonyDeviceCenter";
constexpr const char* kKeyTrayEnabled = "tray/enabled";
constexpr const char* kKeyTrayShowBattery = "tray/showBatteryPercent";
constexpr const char* kKeyCloseToTray = "tray/closeToTray";
} // namespace

TrayManager::TrayManager(DeviceCenterController* controller,
                         QString settingsFile,
                         QObject* parent)
    : QObject(parent), _controller(controller), _settingsFile(std::move(settingsFile)) {
    _activationClock.start();
    _loadSettings();

    const bool hasWidgetsApp = qobject_cast<QApplication*>(QCoreApplication::instance()) != nullptr;
    _trayAvailable = hasWidgetsApp && QSystemTrayIcon::isSystemTrayAvailable();

    if (_trayAvailable) {
        _setupTray();
    }

    if (_controller) {
        connect(_controller, &DeviceCenterController::stateChanged, this, &TrayManager::_refreshAll);
        connect(_controller, &DeviceCenterController::languageChanged, this, &TrayManager::_refreshAll);
    }

    _syncQuitOnLastWindowClosed();
    _refreshAll();
}

TrayManager::~TrayManager() {
    if (_trayIcon) {
        _trayIcon->hide();
    }
}

bool TrayManager::trayAvailable() const {
    return _trayAvailable;
}

bool TrayManager::trayEnabled() const {
    return _trayEnabled;
}

bool TrayManager::trayShowBatteryPercent() const {
    return _trayShowBatteryPercent;
}

bool TrayManager::closeToTray() const {
    return _closeToTray;
}

bool TrayManager::shouldMinimizeOnClose() const {
    return _trayAvailable && _trayEnabled && _closeToTray;
}

int TrayManager::effectiveBattery() const {
    if (!_controller || !_controller->isConnected()) {
        return -1;
    }
    return computeEffectiveBattery(
        _controller->batteryLevel(),
        _controller->batteryLeft(),
        _controller->batteryRight());
}

QString TrayManager::batteryBadgeText() const {
    const bool connected = _controller && _controller->isConnected();
    return formatBadgeText(connected, effectiveBattery());
}

QString TrayManager::tooltipText() const {
    if (!_controller) {
        return QStringLiteral("Sony Device Center");
    }
    const QString effectiveCodec = _activeCodecOverride.trimmed().isEmpty()
        ? _controller->codec()
        : _activeCodecOverride.trimmed();
    return formatTooltip(
        _controller->isConnected(),
        _controller->deviceName(),
        _controller->batteryLevel(),
        _controller->batteryLeft(),
        _controller->batteryRight(),
        _controller->effectiveBatteryCase(),
        _controller->isCharging(),
        _controller->t(QStringLiteral("disconnected")),
        _controller->t(QStringLiteral("charging")),
        effectiveCodec,
        _controller->dseeActive(),
        _controller->dseeType());
}

void TrayManager::setTrayEnabled(bool enabled) {
    if (_trayEnabled == enabled) {
        return;
    }
    _trayEnabled = enabled;
    _saveSettings();
    _syncQuitOnLastWindowClosed();
    if (_trayIcon) {
        _trayIcon->setVisible(_trayEnabled);
    }
    _refreshIconAndTooltip();
    emit settingsChanged();
}

void TrayManager::setTrayShowBatteryPercent(bool show) {
    if (_trayShowBatteryPercent == show) {
        return;
    }
    _trayShowBatteryPercent = show;
    _saveSettings();
    _refreshIconAndTooltip();
    emit settingsChanged();
}

void TrayManager::setCloseToTray(bool closeToTray) {
    if (_closeToTray == closeToTray) {
        return;
    }
    _closeToTray = closeToTray;
    _saveSettings();
    _syncQuitOnLastWindowClosed();
    emit settingsChanged();
}

void TrayManager::setActiveCodecOverride(const QString& codecSummary) {
    const QString trimmed = codecSummary.trimmed();
    if (_activeCodecOverride == trimmed) {
        return;
    }
    _activeCodecOverride = trimmed;
    _refreshAll();
}

void TrayManager::setCustomAppIcon(const QIcon& icon) {
    _customAppIcon = icon;
    _refreshIconAndTooltip();
}

QPoint TrayManager::popupPosition(int popupWidth, int popupHeight) const {
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) == nullptr) {
        return QPoint(0, 0);
    }

    QPoint anchor = QCursor::pos();
    if (_trayIcon) {
        const QRect trayRect = _trayIcon->geometry();
        if (trayRect.isValid() && !trayRect.isEmpty() &&
            !trayRect.adjusted(-24, -24, 24, 24).contains(anchor)) {
            anchor = trayRect.center();
        }
    }

    QScreen* screen = QGuiApplication::screenAt(anchor);
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    const QRect avail = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = anchor.x() - popupWidth / 2;
    int y = (anchor.y() > avail.center().y())
        ? (avail.bottom() - popupHeight - 10)
        : (avail.top() + 10);

    const int minX = avail.left() + 8;
    const int maxX = std::max(minX, avail.right() - popupWidth - 8);
    const int minY = avail.top() + 8;
    const int maxY = std::max(minY, avail.bottom() - popupHeight - 8);

    x = std::clamp(x, minX, maxX);
    y = std::clamp(y, minY, maxY);
    return QPoint(x, y);
}

void TrayManager::requestShowPopup() {
    emit trayPopupRequested();
}

void TrayManager::showNotification(const QString& title, const QString& message) {
    if (!_trayIcon || !_trayAvailable) {
        return;
    }
    if (!_trayIcon->isVisible()) {
        _trayIcon->show();
    }
    _trayIcon->showMessage(title, message, QSystemTrayIcon::Information, 10000);
}

void TrayManager::quitApp() {
    if (_trayIcon) {
        _trayIcon->hide();
    }
    QCoreApplication::quit();
}

TrayManager::TrayActivationAction TrayManager::classifyTrayActivation(int activationReason, qint64 nowMs) {
    if (activationReason == static_cast<int>(QSystemTrayIcon::Trigger)) {
        _lastTriggerMs = nowMs;
        return TrayActivationAction::TogglePopup;
    }
    if (activationReason == static_cast<int>(QSystemTrayIcon::DoubleClick)) {
        const qint64 elapsed = (_lastTriggerMs >= 0) ? (nowMs - _lastTriggerMs) : -1;
        _lastTriggerMs = -1;
        if (elapsed >= 0 && elapsed <= kFastDoubleClickMs) {
            return TrayActivationAction::OpenWindow;
        }
        return TrayActivationAction::TogglePopup;
    }
    return TrayActivationAction::None;
}

int TrayManager::computeEffectiveBattery(int mainLevel, int leftLevel, int rightLevel) {
    if (leftLevel >= 0 || rightLevel >= 0) {
        int chosen = -1;
        if (leftLevel >= 0 && rightLevel >= 0) {
            chosen = std::min(leftLevel, rightLevel);
        } else {
            chosen = (leftLevel >= 0) ? leftLevel : rightLevel;
        }
        return std::clamp(chosen, 0, 100);
    }
    if (mainLevel >= 0) {
        return std::clamp(mainLevel, 0, 100);
    }
    return -1;
}

QString TrayManager::formatBadgeText(bool connected, int effectiveBattery) {
    if (!connected || effectiveBattery < 0) {
        return QStringLiteral("--");
    }
    return QString::number(std::clamp(effectiveBattery, 0, 100));
}

QString TrayManager::formatTooltip(
    bool connected,
    const QString& deviceName,
    int mainLevel,
    int leftLevel,
    int rightLevel,
    int caseLevel,
    bool charging,
    const QString& disconnectedLabel,
    const QString& chargingLabel,
    const QString& codec,
    bool dseeActive,
    const QString& dseeLabel) {
    if (!connected) {
        const QString disc = disconnectedLabel.isEmpty() ? QStringLiteral("Disconnected") : disconnectedLabel;
        return QStringLiteral("Sony Device Center — %1").arg(disc);
    }

    const QString name = deviceName.trimmed().isEmpty()
        ? QStringLiteral("Sony Device")
        : deviceName.trimmed();

    QString batterySummary;
    if (leftLevel >= 0 || rightLevel >= 0) {
        QStringList parts;
        if (leftLevel >= 0) {
            parts << QStringLiteral("L %1%").arg(std::clamp(leftLevel, 0, 100));
        }
        if (rightLevel >= 0) {
            parts << QStringLiteral("R %1%").arg(std::clamp(rightLevel, 0, 100));
        }
        if (caseLevel >= 0) {
            parts << QStringLiteral("Case %1%").arg(std::clamp(caseLevel, 0, 100));
        }
        batterySummary = parts.join(QStringLiteral(" · "));
    } else if (mainLevel >= 0) {
        batterySummary = QStringLiteral("%1%").arg(std::clamp(mainLevel, 0, 100));
    } else {
        batterySummary = QStringLiteral("--");
    }

    if (charging) {
        const QString chg = chargingLabel.isEmpty() ? QStringLiteral("Charging") : chargingLabel;
        batterySummary += QStringLiteral(" (%1)").arg(chg);
    }

    const QString trimmedCodec = codec.trimmed();
    const bool hasKnownCodec = !trimmedCodec.isEmpty() && trimmedCodec.compare(QStringLiteral("Unknown"), Qt::CaseInsensitive) != 0;
    const QString trimmedDsee = dseeLabel.trimmed().isEmpty() ? QStringLiteral("DSEE") : dseeLabel.trimmed();
    if (hasKnownCodec && dseeActive) {
        batterySummary += QStringLiteral(" · %1 + %2").arg(trimmedCodec, trimmedDsee);
    } else if (hasKnownCodec) {
        batterySummary += QStringLiteral(" · %1").arg(trimmedCodec);
    } else if (dseeActive) {
        batterySummary += QStringLiteral(" · %1").arg(trimmedDsee);
    }

    return QStringLiteral("%1 — %2").arg(name, batterySummary);
}

QIcon TrayManager::renderBatteryIcon(bool connected, int percent, bool charging, bool showPercent) {
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) == nullptr) {
        return QIcon();
    }
    if (!showPercent) {
        return QIcon(QStringLiteral(":/resources/brand/app-icon.png"));
    }

    const QString text = formatBadgeText(connected, percent);
    QColor barColor(QStringLiteral("#5C6473"));
    if (connected && percent >= 0) {
        if (charging || percent >= 50) {
            barColor = QColor(QStringLiteral("#2DD4A7"));
        } else if (percent > 20) {
            barColor = QColor(QStringLiteral("#F2A73B"));
        } else {
            barColor = QColor(QStringLiteral("#FF5A5F"));
        }
    }

    QIcon icon;
    constexpr std::array<int, 5> sizes = {16, 24, 32, 48, 64};
    for (int s : sizes) {
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const qreal borderW = std::max(1.0, s / 16.0);
        const qreal radius = std::max(3.0, s * 0.22);
        const QRectF tileRect(borderW * 0.5, borderW * 0.5, s - borderW, s - borderW);

        p.setPen(QPen(QColor(QStringLiteral("#2F3341")), borderW));
        p.setBrush(QColor(QStringLiteral("#14161E")));
        p.drawRoundedRect(tileRect, radius, radius);

        // Bottom battery level bar inside the tile.
        const qreal padX = std::max(2.0, s * 0.14);
        const qreal barH = std::max(2.0, s * 0.13);
        const qreal barY = s - std::max(2.0, s * 0.12) - barH;
        const qreal barW = s - 2.0 * padX;
        const QRectF trackRect(padX, barY, barW, barH);

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(QStringLiteral("#22252F")));
        p.drawRoundedRect(trackRect, barH * 0.5, barH * 0.5);

        if (connected && percent >= 0) {
            const qreal ratio = std::clamp(percent, 0, 100) / 100.0;
            const qreal fillW = std::max(barH, barW * ratio);
            p.setBrush(barColor);
            p.drawRoundedRect(QRectF(padX, barY, std::min(barW, fillW), barH), barH * 0.5, barH * 0.5);
        }

        // Exact numeric badge centered in the upper area above the bar.
        const QRectF textRect(1.0, 1.0, s - 2.0, barY - 1.0);
        QFont font;
        font.setStyleHint(QFont::SansSerif);
        font.setWeight(QFont::Bold);
        const qreal factor = (text.size() >= 3) ? 0.39 : 0.52;
        font.setPixelSize(std::max(7, static_cast<int>(s * factor)));
        p.setFont(font);
        p.setPen(connected && percent >= 0 ? QColor(QStringLiteral("#F4F6FA"))
                                           : QColor(QStringLiteral("#98A1B2")));
        p.drawText(textRect, Qt::AlignCenter, text);

        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

std::unique_ptr<QSettings> TrayManager::_createSettings() const {
    if (!_settingsFile.isEmpty()) {
        return std::make_unique<QSettings>(_settingsFile, QSettings::IniFormat);
    }
    return std::make_unique<QSettings>(
        QString::fromLatin1(kSettingsOrg),
        QString::fromLatin1(kSettingsApp));
}

void TrayManager::_loadSettings() {
    auto settings = _createSettings();
    _trayEnabled = settings->value(QString::fromLatin1(kKeyTrayEnabled), true).toBool();
    _trayShowBatteryPercent = settings->value(QString::fromLatin1(kKeyTrayShowBattery), true).toBool();
    _closeToTray = settings->value(QString::fromLatin1(kKeyCloseToTray), true).toBool();
}

void TrayManager::_saveSettings() const {
    auto settings = _createSettings();
    settings->setValue(QString::fromLatin1(kKeyTrayEnabled), _trayEnabled);
    settings->setValue(QString::fromLatin1(kKeyTrayShowBattery), _trayShowBatteryPercent);
    settings->setValue(QString::fromLatin1(kKeyCloseToTray), _closeToTray);
    settings->sync();
}

void TrayManager::_syncQuitOnLastWindowClosed() {
    if (qobject_cast<QApplication*>(QCoreApplication::instance()) != nullptr) {
        QApplication::setQuitOnLastWindowClosed(!shouldMinimizeOnClose());
    }
}

void TrayManager::_setupTray() {
    _trayIcon = new QSystemTrayIcon(this);
    _menu = std::make_unique<QMenu>();

    _headerAction = _menu->addAction(QStringLiteral("Sony Device Center"));
    _headerAction->setEnabled(false);
    _menu->addSeparator();

    _ncGroup = new QActionGroup(_menu.get());
    _ncGroup->setExclusive(true);

    _ancAction = _menu->addAction(QStringLiteral("ANC"));
    _ancAction->setCheckable(true);
    _ncGroup->addAction(_ancAction);

    _ambientAction = _menu->addAction(QStringLiteral("Ambient Sound"));
    _ambientAction->setCheckable(true);
    _ncGroup->addAction(_ambientAction);

    _offAction = _menu->addAction(QStringLiteral("Off"));
    _offAction->setCheckable(true);
    _ncGroup->addAction(_offAction);

    _ambientMenu = _menu->addMenu(QStringLiteral("Ambient Sound Options"));
    _focusOnVoiceAction = _ambientMenu->addAction(QStringLiteral("Focus on Voice"));
    _focusOnVoiceAction->setCheckable(true);
    _ambientMenu->addSeparator();
    _ambientLevelGroup = new QActionGroup(_ambientMenu);
    _ambientLevelGroup->setExclusive(true);
    constexpr std::array<int, 4> kAmbientLevels = {5, 10, 15, 20};
    for (size_t i = 0; i < kAmbientLevels.size(); ++i) {
        const int lvl = kAmbientLevels[i];
        QAction* act = _ambientMenu->addAction(QStringLiteral("%1 / 20").arg(lvl));
        act->setCheckable(true);
        _ambientLevelGroup->addAction(act);
        _ambientLevelActions[i] = act;
        connect(act, &QAction::triggered, this, [this, lvl]() {
            if (_controller) {
                _controller->setAmbient(lvl, _controller->focusOnVoice());
            }
        });
    }

    _menu->addSeparator();
    _openAction = _menu->addAction(QStringLiteral("Open Sony Device Center"));
    _quitAction = _menu->addAction(QStringLiteral("Quit"));

    connect(_ancAction, &QAction::triggered, this, [this]() {
        if (_controller) {
            _controller->setAnc(true);
        }
    });
    connect(_ambientAction, &QAction::triggered, this, [this]() {
        if (_controller) {
            _controller->setAmbient(_controller->effectiveAmbientLevel(), _controller->focusOnVoice());
        }
    });
    connect(_offAction, &QAction::triggered, this, [this]() {
        if (_controller) {
            _controller->setNoiseControlOff();
        }
    });
    connect(_focusOnVoiceAction, &QAction::triggered, this, [this](bool checked) {
        if (_controller) {
            _controller->setAmbient(_controller->effectiveAmbientLevel(), checked);
        }
    });
    connect(_openAction, &QAction::triggered, this, &TrayManager::openWindowRequested);
    connect(_quitAction, &QAction::triggered, this, &TrayManager::quitApp);

    _trayIcon->setContextMenu(_menu.get());

    connect(_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        const TrayActivationAction action =
            classifyTrayActivation(static_cast<int>(reason), _activationClock.elapsed());
        if (action == TrayActivationAction::TogglePopup) {
            emit trayPopupRequested();
        } else if (action == TrayActivationAction::OpenWindow) {
            emit openWindowRequested();
        }
    });
    connect(_trayIcon, &QSystemTrayIcon::messageClicked, this, &TrayManager::notificationClicked);

    _trayIcon->setVisible(_trayEnabled);
}

void TrayManager::_refreshAll() {
    _refreshIconAndTooltip();
    _refreshMenu();
    emit stateChanged();
}

void TrayManager::_refreshIconAndTooltip() {
    if (!_trayIcon) {
        return;
    }
    const bool connected = _controller && _controller->isConnected();
    const bool charging = _controller && _controller->isCharging();
    const int batt = effectiveBattery();

    if (!_trayShowBatteryPercent && !_customAppIcon.isNull()) {
        _trayIcon->setIcon(_customAppIcon);
    } else {
        _trayIcon->setIcon(renderBatteryIcon(connected, batt, charging, _trayShowBatteryPercent));
    }
    _trayIcon->setToolTip(tooltipText());
}

void TrayManager::_refreshMenu() {
    if (!_menu || !_controller) {
        return;
    }

    _headerAction->setText(tooltipText());

    _ancAction->setText(_controller->t(QStringLiteral("noise_cancelling")));
    _ambientAction->setText(_controller->t(QStringLiteral("ambient_sound")));
    _offAction->setText(_controller->t(QStringLiteral("noise_control_off")));
    if (_ambientMenu) {
        _ambientMenu->setTitle(_controller->t(QStringLiteral("tray_ambient_options")));
    }
    if (_focusOnVoiceAction) {
        _focusOnVoiceAction->setText(_controller->t(QStringLiteral("focus_on_voice")));
    }
    _openAction->setText(_controller->t(QStringLiteral("tray_open_app")));
    _quitAction->setText(_controller->t(QStringLiteral("tray_quit")));

    const bool canControl = _controller->isConnected() && !_controller->busy();
    _ancAction->setEnabled(canControl);
    _ambientAction->setEnabled(canControl);
    _offAction->setEnabled(canControl);
    if (_ambientMenu) {
        _ambientMenu->setEnabled(canControl);
    }
    if (_focusOnVoiceAction) {
        _focusOnVoiceAction->setEnabled(canControl);
        _focusOnVoiceAction->setChecked(_controller->focusOnVoice());
    }
    constexpr std::array<int, 4> kAmbientLevels = {5, 10, 15, 20};
    const int effLvl = _controller->effectiveAmbientLevel();
    const QString levelLabel = _controller->t(QStringLiteral("ambient_level"));
    for (size_t i = 0; i < kAmbientLevels.size(); ++i) {
        if (auto* act = _ambientLevelActions[i]) {
            const int lvl = kAmbientLevels[i];
            act->setText(QStringLiteral("%1: %2 / 20").arg(levelLabel).arg(lvl));
            act->setEnabled(canControl);
            act->setChecked(effLvl == lvl);
        }
    }

    const QString mode = _controller->noiseControlMode();
    _ancAction->setChecked(mode == QLatin1String("cancelling"));
    _ambientAction->setChecked(mode == QLatin1String("ambient"));
    _offAction->setChecked(mode == QLatin1String("off"));
}

} // namespace sony::devicecenter
