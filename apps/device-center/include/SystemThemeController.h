#pragma once

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QString>

class QAbstractNativeEventFilter;
class QTimer;
class QWindow;

namespace sony::devicecenter {

struct HeroVisualAdaptation {
    qreal meanLuminance{0.25};
    QColor dominantColor;
    QColor stageFill;
    QColor stageInnerHighlight;
    QColor stageBorder;
    QColor stageGlow;
    bool darkHeadset{true};
    bool lightHeadset{false};
};

struct MaterialYouPalette {
    QColor seed;
    QColor bg;                      // surfaceDim
    QColor surface;                 // surfaceContainer
    QColor surfaceLow;              // surfaceContainerLow
    QColor surfaceHi;               // surfaceContainerHigh
    QColor surfaceHighest;          // surfaceContainerHighest
    QColor surfaceSunk;             // surfaceContainerLowest
    QColor primary;                 // accent
    QColor onPrimary;
    QColor primaryContainer;
    QColor onPrimaryContainer;
    QColor secondary;
    QColor secondaryContainer;
    QColor onSecondaryContainer;
    QColor tertiary;                // +60 deg analogous Material 3 Tonal Spot hue
    QColor tertiaryContainer;
    QColor onTertiaryContainer;
    QColor outline;                 // lineHi
    QColor outlineVariant;          // line
    QColor onSurface;               // txt
    QColor onSurfaceVariant;        // txtDim
    QColor txtFaint;
    QColor ambientWarm;
    QColor success;
    QColor danger;
};

/// Generates a Material 3 / Material You tonal palette from an OS accent seed color.
[[nodiscard]] MaterialYouPalette buildMaterialYouPalette(const QColor& seedColor, bool darkMode);

/// Analyzes headphone artwork luminance/chroma to compute a high-contrast circular stage backdrop.
[[nodiscard]] HeroVisualAdaptation analyzeHeroContrast(
    const QImage& image,
    const MaterialYouPalette& palette,
    bool darkMode);

/// Bridges Windows Accent Color, Dark/Light preference, Material You tokens, ExtendTitleBar, and WinUI Mica to QML.
class SystemThemeController : public QObject {
    Q_OBJECT

    Q_PROPERTY(QColor seedColor READ seedColor NOTIFY themeChanged)
    Q_PROPERTY(QColor bg READ bg NOTIFY themeChanged)
    Q_PROPERTY(QColor surface READ surface NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceLow READ surfaceLow NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceHi READ surfaceHi NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceHighest READ surfaceHighest NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceSunk READ surfaceSunk NOTIFY themeChanged)
    Q_PROPERTY(QColor primary READ primary NOTIFY themeChanged)
    Q_PROPERTY(QColor primaryInk READ primaryInk NOTIFY themeChanged)
    Q_PROPERTY(QColor primaryContainer READ primaryContainer NOTIFY themeChanged)
    Q_PROPERTY(QColor primaryContainerInk READ primaryContainerInk NOTIFY themeChanged)
    Q_PROPERTY(QColor secondary READ secondary NOTIFY themeChanged)
    Q_PROPERTY(QColor secondaryContainer READ secondaryContainer NOTIFY themeChanged)
    Q_PROPERTY(QColor secondaryContainerInk READ secondaryContainerInk NOTIFY themeChanged)
    Q_PROPERTY(QColor tertiary READ tertiary NOTIFY themeChanged)
    Q_PROPERTY(QColor tertiaryContainer READ tertiaryContainer NOTIFY themeChanged)
    Q_PROPERTY(QColor tertiaryContainerInk READ tertiaryContainerInk NOTIFY themeChanged)
    Q_PROPERTY(QColor outline READ outline NOTIFY themeChanged)
    Q_PROPERTY(QColor outlineVariant READ outlineVariant NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceInk READ surfaceInk NOTIFY themeChanged)
    Q_PROPERTY(QColor surfaceVariantInk READ surfaceVariantInk NOTIFY themeChanged)
    Q_PROPERTY(QColor txtFaint READ txtFaint NOTIFY themeChanged)
    Q_PROPERTY(QColor ambientWarm READ ambientWarm NOTIFY themeChanged)
    Q_PROPERTY(QColor success READ success NOTIFY themeChanged)
    Q_PROPERTY(QColor danger READ danger NOTIFY themeChanged)

    Q_PROPERTY(bool darkMode READ darkMode NOTIFY themeChanged)
    Q_PROPERTY(QString themeMode READ themeMode NOTIFY themeChanged)
    Q_PROPERTY(QString backdropMode READ backdropMode NOTIFY themeChanged)
    Q_PROPERTY(QString accentSource READ accentSource NOTIFY themeChanged)
    Q_PROPERTY(bool micaSupported READ micaSupported NOTIFY themeChanged)
    Q_PROPERTY(bool micaActive READ micaActive NOTIFY themeChanged)
    Q_PROPERTY(bool roundedCornersSupported READ roundedCornersSupported CONSTANT)
    Q_PROPERTY(bool extendedTitleBar READ extendedTitleBar NOTIFY themeChanged)
    Q_PROPERTY(int titleBarHeight READ titleBarHeight CONSTANT)

    Q_PROPERTY(qreal heroLuminance READ heroLuminance NOTIFY themeChanged)
    Q_PROPERTY(QColor heroDominantColor READ heroDominantColor NOTIFY themeChanged)
    Q_PROPERTY(QColor heroStageFill READ heroStageFill NOTIFY themeChanged)
    Q_PROPERTY(QColor heroStageInnerHighlight READ heroStageInnerHighlight NOTIFY themeChanged)
    Q_PROPERTY(QColor heroStageBorder READ heroStageBorder NOTIFY themeChanged)
    Q_PROPERTY(QColor heroStageGlow READ heroStageGlow NOTIFY themeChanged)

public:
    explicit SystemThemeController(QString settingsFile = {}, QObject* parent = nullptr);
    ~SystemThemeController() override;

    [[nodiscard]] QColor seedColor() const { return _palette.seed; }
    [[nodiscard]] QColor bg() const { return _palette.bg; }
    [[nodiscard]] QColor surface() const { return _palette.surface; }
    [[nodiscard]] QColor surfaceLow() const { return _palette.surfaceLow; }
    [[nodiscard]] QColor surfaceHi() const { return _palette.surfaceHi; }
    [[nodiscard]] QColor surfaceHighest() const { return _palette.surfaceHighest; }
    [[nodiscard]] QColor surfaceSunk() const { return _palette.surfaceSunk; }
    [[nodiscard]] QColor primary() const { return _palette.primary; }
    [[nodiscard]] QColor primaryInk() const { return _palette.onPrimary; }
    [[nodiscard]] QColor primaryContainer() const { return _palette.primaryContainer; }
    [[nodiscard]] QColor primaryContainerInk() const { return _palette.onPrimaryContainer; }
    [[nodiscard]] QColor secondary() const { return _palette.secondary; }
    [[nodiscard]] QColor secondaryContainer() const { return _palette.secondaryContainer; }
    [[nodiscard]] QColor secondaryContainerInk() const { return _palette.onSecondaryContainer; }
    [[nodiscard]] QColor tertiary() const { return _palette.tertiary; }
    [[nodiscard]] QColor tertiaryContainer() const { return _palette.tertiaryContainer; }
    [[nodiscard]] QColor tertiaryContainerInk() const { return _palette.onTertiaryContainer; }
    [[nodiscard]] QColor outline() const { return _palette.outline; }
    [[nodiscard]] QColor outlineVariant() const { return _palette.outlineVariant; }
    [[nodiscard]] QColor surfaceInk() const { return _palette.onSurface; }
    [[nodiscard]] QColor surfaceVariantInk() const { return _palette.onSurfaceVariant; }
    [[nodiscard]] QColor txtFaint() const { return _palette.txtFaint; }
    [[nodiscard]] QColor ambientWarm() const { return _palette.ambientWarm; }
    [[nodiscard]] QColor success() const { return _palette.success; }
    [[nodiscard]] QColor danger() const { return _palette.danger; }

    [[nodiscard]] bool darkMode() const { return _effectiveDarkMode; }
    [[nodiscard]] QString themeMode() const { return _themeMode; }
    [[nodiscard]] QString backdropMode() const { return _backdropMode; }
    [[nodiscard]] QString accentSource() const { return _accentSource; }
    [[nodiscard]] bool micaSupported() const { return _micaSupported; }
    [[nodiscard]] bool micaActive() const { return _micaActive; }
    [[nodiscard]] bool roundedCornersSupported() const { return _roundedCornersSupported; }
    [[nodiscard]] bool extendedTitleBar() const { return _extendedTitleBar; }
    [[nodiscard]] int titleBarHeight() const { return 38; }

    [[nodiscard]] qreal heroLuminance() const { return _heroAdaptation.meanLuminance; }
    [[nodiscard]] QColor heroDominantColor() const { return _heroAdaptation.dominantColor; }
    [[nodiscard]] QColor heroStageFill() const { return _heroAdaptation.stageFill; }
    [[nodiscard]] QColor heroStageInnerHighlight() const { return _heroAdaptation.stageInnerHighlight; }
    [[nodiscard]] QColor heroStageBorder() const { return _heroAdaptation.stageBorder; }
    [[nodiscard]] QColor heroStageGlow() const { return _heroAdaptation.stageGlow; }

    Q_INVOKABLE void setThemeMode(const QString& mode);
    Q_INVOKABLE void setBackdropMode(const QString& mode);
    Q_INVOKABLE void setAccentSource(const QString& source);
    Q_INVOKABLE void setHeadphoneAccentColor(const QColor& color);
    Q_INVOKABLE void setHeroImagePath(const QString& path);
    Q_INVOKABLE void refreshFromSystem();
    Q_INVOKABLE void attachWindow(QWindow* window);

    [[nodiscard]] bool isAttachedHwnd(void* hwnd) const;
    [[nodiscard]] qreal windowDevicePixelRatio() const;
    void clearWin32BackdropSurface();

    /// Renders a Material You adaptive squircle + over-ear headphone icon for taskbar, window, and tray.
    [[nodiscard]] static QImage renderMaterialYouAppIconImage(
        const MaterialYouPalette& palette,
        bool darkMode,
        int size);
    [[nodiscard]] static QIcon renderMaterialYouAppIcon(
        const MaterialYouPalette& palette,
        bool darkMode);
    [[nodiscard]] QIcon appIcon() const;

signals:
    void themeChanged();

private:
    void _loadSettings();
    void _saveSettings() const;
    void _recomputePalette();
    void _recomputeHeroAdaptation();
    void _applyWindowBackdrop();

    QString _settingsFile;
    QString _themeMode{QStringLiteral("system")};
    QString _backdropMode{QStringLiteral("off")};
    QString _accentSource{QStringLiteral("windows")};
    QString _heroImagePath{QStringLiteral("resources/devices/wh-1000xm5.png")};
    bool _micaSupported{false};
    bool _micaActive{false};
    bool _roundedCornersSupported{false};
    bool _extendedTitleBar{false};
    bool _systemDarkMode{true};
    bool _effectiveDarkMode{true};
    QColor _systemAccentColor;
    QColor _headphoneAccentColor;
    MaterialYouPalette _palette;
    HeroVisualAdaptation _heroAdaptation;

    QPointer<QWindow> _window;
    QTimer* _debounceTimer{nullptr};
    QAbstractNativeEventFilter* _nativeFilter{nullptr};
};

} // namespace sony::devicecenter
