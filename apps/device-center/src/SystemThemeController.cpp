#include "SystemThemeController.h"

#include <QAbstractNativeEventFilter>
#include <QByteArray>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QSettings>
#include <QStyleHints>
#include <QTimer>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace sony::devicecenter {
namespace {

constexpr qreal kDefaultSeedHue = 215.0 / 360.0;
constexpr qreal kDefaultSeedSat = 0.65;

QColor hslColor(qreal hue, qreal saturation, qreal lightness, qreal alpha = 1.0) {
    const qreal wrappedHue = std::fmod(std::fmod(hue, 1.0) + 1.0, 1.0);
    QColor c = QColor::fromHslF(
        static_cast<float>(wrappedHue),
        static_cast<float>(std::clamp(saturation, 0.0, 1.0)),
        static_cast<float>(std::clamp(lightness, 0.0, 1.0)));
    c.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
    return c;
}

QColor blendColors(const QColor& a, const QColor& b, qreal tB) {
    const qreal t = std::clamp(tB, 0.0, 1.0);
    const qreal s = 1.0 - t;
    return QColor::fromRgbF(
        static_cast<float>(a.redF() * s + b.redF() * t),
        static_cast<float>(a.greenF() * s + b.greenF() * t),
        static_cast<float>(a.blueF() * s + b.blueF() * t),
        static_cast<float>(a.alphaF() * s + b.alphaF() * t));
}

std::unique_ptr<QSettings> createThemeSettings(const QString& settingsFile) {
    if (!settingsFile.isEmpty()) {
        return std::make_unique<QSettings>(settingsFile, QSettings::IniFormat);
    }
    return std::make_unique<QSettings>(QStringLiteral("SonyBridge"), QStringLiteral("SonyDeviceCenter"));
}

QString normalizeThemeMode(const QString& mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("dark") || m == QLatin1String("light")) {
        return m;
    }
    return QStringLiteral("system");
}

QString normalizeBackdropMode(const QString& mode, bool micaSupported) {
    if (!micaSupported) {
        return QStringLiteral("off");
    }
    const QString b = mode.trimmed().toLower();
    if (b == QLatin1String("mica_alt") || b == QLatin1String("alt") || b == QLatin1String("tabbed")) {
        return QStringLiteral("mica_alt");
    }
    if (b == QLatin1String("off") || b == QLatin1String("none")) {
        return QStringLiteral("off");
    }
    return QStringLiteral("mica");
}

QString normalizeAccentSource(const QString& source) {
    const QString s = source.trimmed().toLower();
    if (s == QLatin1String("headphones") || s == QLatin1String("device") || s == QLatin1String("artwork")) {
        return QStringLiteral("headphones");
    }
    return QStringLiteral("windows");
}

#ifdef Q_OS_WIN
DWORD windowsBuildNumber() {
    if (qEnvironmentVariable("QT_QPA_PLATFORM") == QLatin1String("offscreen")) {
        return 0u;
    }
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) {
        return 0u;
    }
    auto* rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
    if (!rtlGetVersion) {
        return 0u;
    }
    RTL_OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (rtlGetVersion(&osvi) != 0) {
        return 0u;
    }
    return (osvi.dwMajorVersion >= 10) ? osvi.dwBuildNumber : 0u;
}

QColor readWindowsAccentColor() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD abgr = 0;
        DWORD size = sizeof(abgr);
        DWORD type = 0;
        const LONG rc = RegQueryValueExW(key, L"AccentColor", nullptr, &type, reinterpret_cast<LPBYTE>(&abgr), &size);
        RegCloseKey(key);
        if (rc == ERROR_SUCCESS && type == REG_DWORD) {
            const int r = static_cast<int>(abgr & 0xFFu);
            const int g = static_cast<int>((abgr >> 8) & 0xFFu);
            const int b = static_cast<int>((abgr >> 16) & 0xFFu);
            return QColor(r, g, b);
        }
    }

    DWORD argb = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) {
        const int r = static_cast<int>((argb >> 16) & 0xFFu);
        const int g = static_cast<int>((argb >> 8) & 0xFFu);
        const int b = static_cast<int>(argb & 0xFFu);
        return QColor(r, g, b);
    }

    return QColor(0x00, 0x78, 0xD4);
}

bool readWindowsDarkMode() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_READ,
            &key) == ERROR_SUCCESS) {
        DWORD appsUseLight = 0;
        DWORD size = sizeof(appsUseLight);
        DWORD type = 0;
        const LONG rc = RegQueryValueExW(
            key,
            L"AppsUseLightTheme",
            nullptr,
            &type,
            reinterpret_cast<LPBYTE>(&appsUseLight),
            &size);
        RegCloseKey(key);
        if (rc == ERROR_SUCCESS && type == REG_DWORD) {
            return appsUseLight == 0;
        }
    }
    return true;
}

class WinThemeEventFilter final : public QAbstractNativeEventFilter {
public:
    explicit WinThemeEventFilter(SystemThemeController* owner, QTimer* debounceTimer)
        : _owner(owner), _debounceTimer(debounceTimer) {}

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override {
        if (!_owner || eventType != "windows_generic_MSG") {
            return false;
        }
        const auto* msg = static_cast<const MSG*>(message);
        if (!msg) {
            return false;
        }

        if (_owner->extendedTitleBar() && _owner->isAttachedHwnd(msg->hwnd)) {
            if (msg->message == WM_NCCALCSIZE && msg->wParam == TRUE) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
                if (params) {
                    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
                    using GetSystemMetricsForDpiFn = int(WINAPI*)(int, UINT);
                    HMODULE user32 = GetModuleHandleW(L"user32.dll");
                    auto* getDpi = user32
                        ? reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"))
                        : nullptr;
                    auto* getMetricsDpi = user32
                        ? reinterpret_cast<GetSystemMetricsForDpiFn>(GetProcAddress(user32, "GetSystemMetricsForDpi"))
                        : nullptr;
                    const UINT dpi = getDpi ? getDpi(msg->hwnd) : 96u;
                    const int frameX = getMetricsDpi
                        ? (getMetricsDpi(SM_CXFRAME, dpi) + getMetricsDpi(SM_CXPADDEDBORDER, dpi))
                        : (GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));
                    const int frameY = getMetricsDpi
                        ? (getMetricsDpi(SM_CYFRAME, dpi) + getMetricsDpi(SM_CXPADDEDBORDER, dpi))
                        : (GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));
                    RECT& r = params->rgrc[0];
                    if (IsZoomed(msg->hwnd)) {
                        r.left += frameX;
                        r.right -= frameX;
                        r.top += frameY;
                        r.bottom -= frameY;
                    } else {
                        r.left += frameX;
                        r.right -= frameX;
                        r.bottom -= frameY;
                    }
                    if (result) {
                        *result = 0;
                    }
                    return true;
                }
            }

            if (msg->message == WM_NCHITTEST) {
                const LONG screenX = static_cast<int>(static_cast<short>(LOWORD(msg->lParam)));
                const LONG screenY = static_cast<int>(static_cast<short>(HIWORD(msg->lParam)));
                POINT pt{screenX, screenY};
                ScreenToClient(msg->hwnd, &pt);
                RECT rc{};
                GetClientRect(msg->hwnd, &rc);

                const qreal dpr = std::max<qreal>(1.0, _owner->windowDevicePixelRatio());
                const int barH = static_cast<int>(std::lround(_owner->titleBarHeight() * dpr));
                const int buttonsW = static_cast<int>(std::lround(148.0 * dpr));
                const int topResizeH = static_cast<int>(std::lround(6.0 * dpr));
                const int cornerW = static_cast<int>(std::lround(14.0 * dpr));

                if (!IsZoomed(msg->hwnd) && pt.y >= 0 && pt.y < topResizeH) {
                    if (pt.x < cornerW) {
                        if (result) *result = HTTOPLEFT;
                        return true;
                    }
                    if (pt.x >= rc.right - cornerW) {
                        if (result) *result = HTTOPRIGHT;
                        return true;
                    }
                    if (result) *result = HTTOP;
                    return true;
                }

                if (pt.y >= 0 && pt.y < barH && pt.x >= 0 && pt.x < rc.right - buttonsW) {
                    if (result) {
                        *result = HTCAPTION;
                    }
                    return true;
                }
                return false;
            }

            if (msg->message == WM_NCACTIVATE) {
                if (result) {
                    *result = 1;
                }
                return true;
            }
        }

        if (msg->message == WM_ERASEBKGND &&
            (_owner->micaActive() || _owner->extendedTitleBar()) &&
            _owner->isAttachedHwnd(msg->hwnd)) {
            HDC hdc = reinterpret_cast<HDC>(msg->wParam);
            if (hdc) {
                RECT rc{};
                GetClientRect(msg->hwnd, &rc);
                if (_owner->micaActive()) {
                    FillRect(hdc, &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                } else {
                    const QColor bg = _owner->bg();
                    HBRUSH solidBrush = CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue()));
                    if (solidBrush) {
                        FillRect(hdc, &rc, solidBrush);
                        DeleteObject(solidBrush);
                    }
                }
            }
            if (result) {
                *result = 1;
            }
            return true;
        }
        if ((msg->message == WM_SIZE || msg->message == WM_SHOWWINDOW) &&
            (_owner->micaActive() || _owner->extendedTitleBar()) &&
            _owner->isAttachedHwnd(msg->hwnd)) {
            _owner->clearWin32BackdropSurface();
        }
        if (_debounceTimer &&
            (msg->message == WM_DWMCOLORIZATIONCOLORCHANGED ||
             msg->message == WM_SETTINGCHANGE ||
             msg->message == WM_THEMECHANGED)) {
            _debounceTimer->start();
        }
        return false;
    }

private:
    QPointer<SystemThemeController> _owner;
    QPointer<QTimer> _debounceTimer;
};
#endif

} // namespace

MaterialYouPalette buildMaterialYouPalette(const QColor& seedColor, bool darkMode) {
    QColor validSeed = seedColor.isValid() ? seedColor : hslColor(kDefaultSeedHue, kDefaultSeedSat, 0.52);
    qreal h = validSeed.hueF();
    qreal s = validSeed.hslSaturationF();
    if (h < 0.0 || s < 0.08) {
        h = kDefaultSeedHue;
        s = kDefaultSeedSat;
    }

    const qreal primarySat = std::clamp(s, 0.45, 0.90);
    const qreal secondarySat = std::clamp(primarySat * 0.46, 0.18, 0.46);
    const qreal tertiaryHue = std::fmod(h + (60.0 / 360.0), 1.0);
    const qreal tertiarySat = std::clamp(primarySat * 0.72, 0.34, 0.78);
    const qreal neutralHue = h;
    const qreal neutralVariantSat = darkMode ? 0.13 : 0.16;

    MaterialYouPalette p;
    p.seed = validSeed;

    if (darkMode) {
        p.bg                   = hslColor(neutralHue, 0.09, 0.075);
        p.surfaceSunk          = hslColor(neutralHue, 0.09, 0.095);
        p.surfaceLow           = hslColor(neutralHue, 0.10, 0.115);
        p.surface              = hslColor(neutralHue, 0.11, 0.145);
        p.surfaceHi            = hslColor(neutralHue, 0.13, 0.195);
        p.surfaceHighest       = hslColor(neutralHue, 0.15, 0.250);

        p.primary              = hslColor(h, std::clamp(primarySat * 0.94, 0.50, 0.90), 0.80);
        p.onPrimary            = hslColor(h, std::clamp(primarySat * 0.65, 0.30, 0.75), 0.14);
        p.primaryContainer     = hslColor(h, std::clamp(primarySat * 0.72, 0.34, 0.76), 0.29);
        p.onPrimaryContainer   = hslColor(h, std::clamp(primarySat * 0.90, 0.45, 0.92), 0.96);

        p.secondary            = hslColor(h, std::clamp(secondarySat * 0.95, 0.22, 0.48), 0.78);
        p.secondaryContainer   = hslColor(h, std::clamp(secondarySat * 1.15, 0.22, 0.52), 0.28);
        p.onSecondaryContainer = hslColor(h, std::clamp(secondarySat * 1.15, 0.24, 0.54), 0.96);

        p.tertiary             = hslColor(tertiaryHue, tertiarySat, 0.80);
        p.tertiaryContainer    = hslColor(tertiaryHue, std::clamp(tertiarySat * 0.70, 0.28, 0.64), 0.28);
        p.onTertiaryContainer  = hslColor(tertiaryHue, std::clamp(tertiarySat * 0.92, 0.40, 0.86), 0.96);

        p.outline              = hslColor(neutralHue, neutralVariantSat, 0.50);
        p.outlineVariant       = hslColor(neutralHue, neutralVariantSat, 0.30);
        p.onSurface            = hslColor(neutralHue, 0.10, 0.97);
        p.onSurfaceVariant     = hslColor(neutralHue, neutralVariantSat, 0.84);
        p.txtFaint             = hslColor(neutralHue, neutralVariantSat, 0.72);

        p.ambientWarm          = QColor(QStringLiteral("#FFC266"));
        p.success              = QColor(QStringLiteral("#64E3B0"));
        p.danger               = QColor(QStringLiteral("#FF8A80"));
    } else {
        p.bg                   = hslColor(neutralHue, 0.14, 0.970);
        p.surfaceSunk          = hslColor(neutralHue, 0.14, 0.900);
        p.surfaceLow           = hslColor(neutralHue, 0.14, 0.945);
        p.surface              = hslColor(neutralHue, 0.15, 0.920);
        p.surfaceHi            = hslColor(neutralHue, 0.17, 0.870);
        p.surfaceHighest       = hslColor(neutralHue, 0.19, 0.820);

        p.primary              = hslColor(h, primarySat, 0.38);
        p.onPrimary            = QColor(QStringLiteral("#FFFFFF"));
        p.primaryContainer     = hslColor(h, std::clamp(primarySat * 0.84, 0.42, 0.84), 0.86);
        p.onPrimaryContainer   = hslColor(h, std::clamp(primarySat * 0.85, 0.35, 0.80), 0.12);

        p.secondary            = hslColor(h, secondarySat, 0.40);
        p.secondaryContainer   = hslColor(h, secondarySat, 0.86);
        p.onSecondaryContainer = hslColor(h, std::clamp(secondarySat * 1.15, 0.24, 0.55), 0.14);

        p.tertiary             = hslColor(tertiaryHue, tertiarySat, 0.40);
        p.tertiaryContainer    = hslColor(tertiaryHue, std::clamp(tertiarySat * 0.82, 0.32, 0.78), 0.86);
        p.onTertiaryContainer  = hslColor(tertiaryHue, std::clamp(tertiarySat * 0.85, 0.32, 0.78), 0.14);

        p.outline              = hslColor(neutralHue, neutralVariantSat, 0.44);
        p.outlineVariant       = hslColor(neutralHue, neutralVariantSat, 0.74);
        p.onSurface            = hslColor(neutralHue, 0.16, 0.10);
        p.onSurfaceVariant     = hslColor(neutralHue, neutralVariantSat, 0.28);
        p.txtFaint             = hslColor(neutralHue, neutralVariantSat, 0.42);

        p.ambientWarm          = QColor(QStringLiteral("#B86B00"));
        p.success              = QColor(QStringLiteral("#0B7A53"));
        p.danger               = QColor(QStringLiteral("#BA1A1A"));
    }

    return p;
}

HeroVisualAdaptation analyzeHeroContrast(
    const QImage& image,
    const MaterialYouPalette& palette,
    bool darkMode) {
    HeroVisualAdaptation out;
    out.dominantColor = palette.primary;

    if (!image.isNull()) {
        const QImage sampled = image.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                    .convertToFormat(QImage::Format_ARGB32);
        double lumSum = 0.0;
        double lumWeight = 0.0;
        double rSum = 0.0;
        double gSum = 0.0;
        double bSum = 0.0;
        double chromaWeight = 0.0;

        for (int y = 0; y < sampled.height(); ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(sampled.constScanLine(y));
            for (int x = 0; x < sampled.width(); ++x) {
                const QRgb px = row[x];
                const int alpha = qAlpha(px);
                if (alpha < 48) {
                    continue;
                }
                const double w = alpha / 255.0;
                const double r = qRed(px) / 255.0;
                const double g = qGreen(px) / 255.0;
                const double b = qBlue(px) / 255.0;
                const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                lumSum += lum * w;
                lumWeight += w;

                const double maxC = std::max({r, g, b});
                const double minC = std::min({r, g, b});
                const double sat = (maxC > 0.001) ? ((maxC - minC) / maxC) : 0.0;
                const double cw = w * (0.15 + sat * 2.5);
                rSum += r * cw;
                gSum += g * cw;
                bSum += b * cw;
                chromaWeight += cw;
            }
        }

        if (lumWeight > 0.0) {
            out.meanLuminance = std::clamp<qreal>(lumSum / lumWeight, 0.0, 1.0);
        }
        if (chromaWeight > 0.0) {
            QColor dom = QColor::fromRgbF(
                static_cast<float>(std::clamp(rSum / chromaWeight, 0.0, 1.0)),
                static_cast<float>(std::clamp(gSum / chromaWeight, 0.0, 1.0)),
                static_cast<float>(std::clamp(bSum / chromaWeight, 0.0, 1.0)));
            if (dom.hslSaturationF() >= 0.14f) {
                out.dominantColor = dom;
            }
        }
    }

    out.darkHeadset = out.meanLuminance < 0.35;
    out.lightHeadset = out.meanLuminance > 0.62;

    const bool useChroma = out.dominantColor.hslSaturationF() >= 0.14f;
    const QColor harmonizedAccent = useChroma
        ? blendColors(palette.primary, out.dominantColor, 0.45)
        : palette.primary;
    const qreal stageHue = (useChroma && out.dominantColor.hueF() >= 0.0f)
        ? out.dominantColor.hueF()
        : (palette.primary.hueF() >= 0.0f ? palette.primary.hueF() : kDefaultSeedHue);
    const qreal stageSat = useChroma ? 0.20 : 0.15;

    qreal fillL = 0.28;
    qreal innerL = 0.48;
    if (out.darkHeadset) {
        fillL = darkMode ? 0.32 : 0.96;
        innerL = darkMode ? 0.56 : 1.00;
    } else if (out.lightHeadset) {
        fillL = darkMode ? 0.11 : 0.22;
        innerL = darkMode ? 0.18 : 0.32;
    } else {
        // Mid-tone/colorful headsets (blue, pink, green, slate, burgundy): guarantee strong separation.
        if (darkMode) {
            const bool needBrighter = out.meanLuminance < 0.48;
            fillL = needBrighter ? 0.66 : 0.12;
            innerL = needBrighter ? 0.80 : 0.20;
        } else {
            const bool needDarker = out.meanLuminance >= 0.46;
            fillL = needDarker ? 0.20 : 0.95;
            innerL = needDarker ? 0.30 : 1.00;
        }
    }

    out.stageFill = hslColor(stageHue, stageSat, fillL, darkMode ? 0.92 : 0.96);
    out.stageInnerHighlight = hslColor(stageHue, stageSat * 0.9, innerL, darkMode ? 0.95 : 1.00);
    out.stageGlow = harmonizedAccent;
    out.stageBorder = blendColors(harmonizedAccent, palette.outline, 0.25);
    out.stageBorder.setAlphaF(darkMode ? 0.78f : 0.72f);

    return out;
}

SystemThemeController::SystemThemeController(QString settingsFile, QObject* parent)
    : QObject(parent), _settingsFile(std::move(settingsFile)) {
#ifdef Q_OS_WIN
    const DWORD build = windowsBuildNumber();
    // DWMWA_SYSTEMBACKDROP_TYPE (38) requires Windows 11 22H2 (build 22621+);
    // DWMWA_WINDOW_CORNER_PREFERENCE (33) requires Windows 11 21H2 (build 22000+).
    _micaSupported = (build >= 22621u);
    _roundedCornersSupported = (build >= 22000u);
    _extendedTitleBar = (qEnvironmentVariable("QT_QPA_PLATFORM") != QLatin1String("offscreen"));
#else
    _micaSupported = false;
    _roundedCornersSupported = false;
    _extendedTitleBar = false;
#endif
    _loadSettings();

    _debounceTimer = new QTimer(this);
    _debounceTimer->setSingleShot(true);
    _debounceTimer->setInterval(60);
    connect(_debounceTimer, &QTimer::timeout, this, &SystemThemeController::refreshFromSystem);

    if (auto* hints = QGuiApplication::styleHints()) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
            if (_debounceTimer) {
                _debounceTimer->start();
            }
        });
    }

#ifdef Q_OS_WIN
    if (auto* app = QCoreApplication::instance()) {
        _nativeFilter = new WinThemeEventFilter(this, _debounceTimer);
        app->installNativeEventFilter(_nativeFilter);
    }
#endif

    refreshFromSystem();
}

SystemThemeController::~SystemThemeController() {
#ifdef Q_OS_WIN
    if (_nativeFilter) {
        if (auto* app = QCoreApplication::instance()) {
            app->removeNativeEventFilter(_nativeFilter);
        }
        delete _nativeFilter;
        _nativeFilter = nullptr;
    }
#endif
}

void SystemThemeController::setThemeMode(const QString& mode) {
    const QString norm = normalizeThemeMode(mode);
    if (_themeMode == norm) {
        return;
    }
    _themeMode = norm;
    _saveSettings();
    _recomputePalette();
    _applyWindowBackdrop();
    emit themeChanged();
}

void SystemThemeController::setBackdropMode(const QString& mode) {
    const QString norm = normalizeBackdropMode(mode, _micaSupported);
    if (_backdropMode == norm) {
        return;
    }
    _backdropMode = norm;
    _saveSettings();
    _applyWindowBackdrop();
    emit themeChanged();
}

void SystemThemeController::setAccentSource(const QString& source) {
    const QString norm = normalizeAccentSource(source);
    if (_accentSource == norm) {
        return;
    }
    _accentSource = norm;
    _saveSettings();
    _recomputePalette();
    _applyWindowBackdrop();
    emit themeChanged();
}

void SystemThemeController::setHeadphoneAccentColor(const QColor& color) {
    if (!color.isValid()) {
        return;
    }
    if (_headphoneAccentColor == color) {
        return;
    }
    _headphoneAccentColor = color;
    if (_accentSource == QLatin1String("headphones")) {
        _recomputePalette();
        _applyWindowBackdrop();
        emit themeChanged();
    }
}

void SystemThemeController::setHeroImagePath(const QString& path) {
    QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        trimmed = QStringLiteral("resources/devices/wh-1000xm5.png");
    }
    if (_heroImagePath == trimmed) {
        return;
    }
    _heroImagePath = trimmed;
    _recomputeHeroAdaptation();
    if (_accentSource == QLatin1String("headphones")) {
        _recomputePalette();
    }
    emit themeChanged();
}

void SystemThemeController::refreshFromSystem() {
#ifdef Q_OS_WIN
    _systemAccentColor = readWindowsAccentColor();
    _systemDarkMode = readWindowsDarkMode();
#else
    _systemAccentColor = hslColor(kDefaultSeedHue, kDefaultSeedSat, 0.52);
    if (const auto* hints = QGuiApplication::styleHints()) {
        _systemDarkMode = (hints->colorScheme() != Qt::ColorScheme::Light);
    } else {
        _systemDarkMode = true;
    }
#endif
    _recomputePalette();
    _applyWindowBackdrop();
    emit themeChanged();
}

void SystemThemeController::attachWindow(QWindow* window) {
    if (!window) {
        return;
    }
    if (_window != window) {
        _window = window;
        auto onLayoutOrStateChange = [this]() {
            if (_micaActive || _extendedTitleBar) {
                clearWin32BackdropSurface();
                QTimer::singleShot(30, this, &SystemThemeController::clearWin32BackdropSurface);
            }
        };
        connect(_window, &QWindow::visibleChanged, this, [this](bool visible) {
            if (visible) {
                _applyWindowBackdrop();
                emit themeChanged();
            }
        });
        connect(_window, &QWindow::widthChanged, this, onLayoutOrStateChange);
        connect(_window, &QWindow::heightChanged, this, onLayoutOrStateChange);
        connect(_window, &QWindow::windowStateChanged, this, onLayoutOrStateChange);
    }
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        const QIcon icon = appIcon();
        if (!icon.isNull()) {
            _window->setIcon(icon);
        }
    }
    _applyWindowBackdrop();
    emit themeChanged();
}

QImage SystemThemeController::renderMaterialYouAppIconImage(
    const MaterialYouPalette& palette,
    bool darkMode,
    int size) {
    const int px = std::clamp(size, 16, 512);
    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal s = static_cast<qreal>(px);
    const qreal pad = std::max<qreal>(1.0, s * 0.04);
    const QRectF tileRect(pad, pad, s - 2.0 * pad, s - 2.0 * pad);
    const qreal cornerRadius = tileRect.width() * 0.30;

    QLinearGradient bgGrad(tileRect.topLeft(), tileRect.bottomRight());
    bgGrad.setColorAt(0.0, palette.primaryContainer);
    bgGrad.setColorAt(1.0, palette.secondaryContainer);
    p.setBrush(bgGrad);

    QColor borderCol = palette.primary;
    borderCol.setAlphaF(darkMode ? 0.55f : 0.45f);
    const qreal borderW = std::max<qreal>(1.0, s * 0.035);
    p.setPen(QPen(borderCol, borderW));
    p.drawRoundedRect(tileRect.adjusted(borderW * 0.5, borderW * 0.5, -borderW * 0.5, -borderW * 0.5),
                      cornerRadius, cornerRadius);

    // Subtle top Material You specular highlight inside the squircle.
    QPainterPath tileClip;
    tileClip.addRoundedRect(tileRect, cornerRadius, cornerRadius);
    p.save();
    p.setClipPath(tileClip);
    QLinearGradient sheen(tileRect.topLeft(), QPointF(tileRect.left(), tileRect.center().y()));
    sheen.setColorAt(0.0, QColor(255, 255, 255, darkMode ? 32 : 72));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.fillRect(tileRect, sheen);
    p.restore();

    // Map a normalized 24x24 glyph grid into the inner 74% of the squircle.
    const qreal markSize = tileRect.width() * 0.74;
    const qreal offsetX = (s - markSize) * 0.5;
    const qreal offsetY = (s - markSize) * 0.5;
    const qreal u = markSize / 24.0;
    auto pt = [&](qreal gx, qreal gy) {
        return QPointF(offsetX + gx * u, offsetY + gy * u);
    };

    // Symmetric over-ear headband arch in Material You primary tone.
    const QRectF archBounds(offsetX + 4.6 * u, offsetY + (13.5 - 7.4) * u, 14.8 * u, 14.8 * u);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(palette.primary, std::max<qreal>(1.5, 2.35 * u), Qt::SolidLine, Qt::RoundCap));
    p.drawArc(archBounds, 0 * 16, 180 * 16);

    // Symmetric left and right earcup capsules with contrasting acoustic cushion cores.
    const QRectF leftCup(offsetX + 2.6 * u, offsetY + 12.4 * u, 4.0 * u, 6.4 * u);
    const QRectF rightCup(offsetX + 17.4 * u, offsetY + 12.4 * u, 4.0 * u, 6.4 * u);
    p.setPen(Qt::NoPen);
    p.setBrush(palette.primary);
    p.drawRoundedRect(leftCup, leftCup.width() * 0.5, leftCup.width() * 0.5);
    p.drawRoundedRect(rightCup, rightCup.width() * 0.5, rightCup.width() * 0.5);

    const QRectF leftCushion(offsetX + 3.75 * u, offsetY + 13.7 * u, 1.7 * u, 3.8 * u);
    const QRectF rightCushion(offsetX + 18.55 * u, offsetY + 13.7 * u, 1.7 * u, 3.8 * u);
    p.setBrush(palette.onPrimaryContainer);
    p.drawRoundedRect(leftCushion, leftCushion.width() * 0.5, leftCushion.width() * 0.5);
    p.drawRoundedRect(rightCushion, rightCushion.width() * 0.5, rightCushion.width() * 0.5);

    // Expressive tertiary tonal acoustic wave bars centered between earcups.
    p.setBrush(palette.tertiary);
    const QRectF bar1(offsetX + 8.85 * u, offsetY + 13.8 * u, 1.5 * u, 3.2 * u);
    const QRectF bar2(offsetX + 11.25 * u, offsetY + 12.8 * u, 1.5 * u, 5.2 * u);
    const QRectF bar3(offsetX + 13.65 * u, offsetY + 13.8 * u, 1.5 * u, 3.2 * u);
    const qreal barR = 0.75 * u;
    p.drawRoundedRect(bar1, barR, barR);
    p.drawRoundedRect(bar2, barR, barR);
    p.drawRoundedRect(bar3, barR, barR);

    (void)pt;
    return img;
}

QIcon SystemThemeController::renderMaterialYouAppIcon(
    const MaterialYouPalette& palette,
    bool darkMode) {
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()) == nullptr) {
        return {};
    }
    QIcon icon;
    constexpr std::array<int, 7> kSizes = {16, 24, 32, 48, 64, 128, 256};
    for (int sz : kSizes) {
        const QImage img = renderMaterialYouAppIconImage(palette, darkMode, sz);
        icon.addPixmap(QPixmap::fromImage(img));
    }
    return icon;
}

QIcon SystemThemeController::appIcon() const {
    return renderMaterialYouAppIcon(_palette, _effectiveDarkMode);
}

bool SystemThemeController::isAttachedHwnd(void* hwnd) const {
    if (!_window || !hwnd) {
        return false;
    }
    return reinterpret_cast<void*>(_window->winId()) == hwnd;
}

qreal SystemThemeController::windowDevicePixelRatio() const {
    return _window ? _window->devicePixelRatio() : 1.0;
}

void SystemThemeController::clearWin32BackdropSurface() {
#ifdef Q_OS_WIN
    if (!_window || (!_micaActive && !_extendedTitleBar)) {
        return;
    }
    const HWND hwnd = reinterpret_cast<HWND>(_window->winId());
    if (!hwnd) {
        return;
    }
    if (_micaActive) {
        auto* blackBrush = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        SetClassLongPtrW(hwnd, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(blackBrush));
        if (HDC hdc = GetDC(hwnd)) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, blackBrush);
            ReleaseDC(hwnd, hdc);
        }
    } else if (_extendedTitleBar) {
        const QColor bg = _palette.bg;
        if (HDC hdc = GetDC(hwnd)) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            HBRUSH solidBrush = CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue()));
            if (solidBrush) {
                FillRect(hdc, &rc, solidBrush);
                DeleteObject(solidBrush);
            }
            ReleaseDC(hwnd, hdc);
        }
    }
#endif
}

void SystemThemeController::_loadSettings() {
    auto s = createThemeSettings(_settingsFile);
    _themeMode = normalizeThemeMode(s->value(QStringLiteral("theme/mode"), QStringLiteral("system")).toString());
    const QString defaultBackdrop = _micaSupported ? QStringLiteral("mica") : QStringLiteral("off");
    _backdropMode = normalizeBackdropMode(
        s->value(QStringLiteral("theme/backdrop"), defaultBackdrop).toString(),
        _micaSupported);
    _accentSource = normalizeAccentSource(
        s->value(QStringLiteral("theme/accentSource"), QStringLiteral("windows")).toString());
}

void SystemThemeController::_saveSettings() const {
    auto s = createThemeSettings(_settingsFile);
    s->setValue(QStringLiteral("theme/mode"), _themeMode);
    s->setValue(QStringLiteral("theme/backdrop"), _backdropMode);
    s->setValue(QStringLiteral("theme/accentSource"), _accentSource);
    s->sync();
}

void SystemThemeController::_recomputePalette() {
    if (_themeMode == QLatin1String("light")) {
        _effectiveDarkMode = false;
    } else if (_themeMode == QLatin1String("dark")) {
        _effectiveDarkMode = true;
    } else {
        _effectiveDarkMode = _systemDarkMode;
    }
    QColor seed = _systemAccentColor;
    if (_accentSource == QLatin1String("headphones")) {
        if (_headphoneAccentColor.isValid()) {
            seed = _headphoneAccentColor;
        } else if (_heroAdaptation.dominantColor.isValid()) {
            seed = _heroAdaptation.dominantColor;
        }
    }
    _palette = buildMaterialYouPalette(seed, _effectiveDarkMode);
    _recomputeHeroAdaptation();
    if (_window && qobject_cast<QGuiApplication*>(QCoreApplication::instance()) != nullptr) {
        const QIcon icon = appIcon();
        if (!icon.isNull()) {
            _window->setIcon(icon);
        }
    }
}

void SystemThemeController::_recomputeHeroAdaptation() {
    QImage img;
    if (_heroImagePath.startsWith(QLatin1String("file:"), Qt::CaseInsensitive)) {
        const QString localFile = QUrl(_heroImagePath).toLocalFile();
        if (!localFile.isEmpty()) {
            img.load(localFile);
        }
    } else {
        QString resPath = _heroImagePath;
        if (resPath.startsWith(QLatin1String("qrc:/"))) {
            resPath = QStringLiteral(":/") + resPath.mid(5);
        } else if (!resPath.startsWith(QLatin1String(":/")) && !resPath.startsWith(QLatin1Char('/'))) {
            resPath = QStringLiteral(":/") + resPath;
        }
        img.load(resPath);
        if (img.isNull() && !_heroImagePath.isEmpty()) {
            img.load(_heroImagePath);
        }
    }
    _heroAdaptation = analyzeHeroContrast(img, _palette, _effectiveDarkMode);
}

void SystemThemeController::_applyWindowBackdrop() {
    if (!_window) {
        _micaActive = false;
        return;
    }

#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(_window->winId());
    if (!hwnd) {
        _micaActive = false;
        return;
    }

    constexpr DWORD kDwmwaUseImmersiveDarkModePre20H1 = 19u;
    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20u;
    constexpr DWORD kDwmwaWindowCornerPreference = 33u;
    constexpr DWORD kDwmwaSystemBackdropType = 38u;
    constexpr DWORD kDwmwcpRound = 2u;
    constexpr DWORD kDwmsbtNone = 1u;
    constexpr DWORD kDwmsbtMainWindow = 2u;     // Mica
    constexpr DWORD kDwmsbtTabbedWindow = 4u;   // Mica Alt

    const BOOL darkFlag = _effectiveDarkMode ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &darkFlag, sizeof(darkFlag)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkModePre20H1, &darkFlag, sizeof(darkFlag));
    }
    if (_extendedTitleBar) {
        // Strip WS_SYSMENU so Windows 11 DWM never paints duplicate native caption glyphs
        // under transparent Mica while keeping caption frame, resize, snap, and taskbar controls.
        const LONG_PTR currentStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
        const LONG_PTR desiredStyle =
            (currentStyle | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX) &
            ~static_cast<LONG_PTR>(WS_SYSMENU);
        if (desiredStyle != currentStyle) {
            SetWindowLongPtrW(hwnd, GWL_STYLE, desiredStyle);
        }
    }
    if (_roundedCornersSupported) {
        const DWORD cornerPref = kDwmwcpRound;
        DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));
    }

    if (_micaSupported && _backdropMode != QLatin1String("off")) {
        const MARGINS margins{-1, -1, -1, -1};
        const HRESULT extHr = DwmExtendFrameIntoClientArea(hwnd, &margins);
        const DWORD backdropType =
            (_backdropMode == QLatin1String("mica_alt")) ? kDwmsbtTabbedWindow : kDwmsbtMainWindow;
        const HRESULT attrHr = DwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdropType, sizeof(backdropType));
        if (SUCCEEDED(extHr) && SUCCEEDED(attrHr)) {
            _micaActive = true;
            clearWin32BackdropSurface();
            SetWindowPos(
                hwnd,
                nullptr,
                0,
                0,
                0,
                0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
            QTimer::singleShot(50, this, &SystemThemeController::clearWin32BackdropSurface);
            return;
        }
    }

    _micaActive = false;
    if (_micaSupported) {
        const DWORD backdropType = kDwmsbtNone;
        DwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdropType, sizeof(backdropType));
    }
    if (_extendedTitleBar) {
        // 1px top DWM margin preserves native drop-shadow on Windows 10 and non-Mica Windows 11.
        const MARGINS shadowMargins{0, 0, 1, 0};
        DwmExtendFrameIntoClientArea(hwnd, &shadowMargins);
        clearWin32BackdropSurface();
        SetWindowPos(
            hwnd,
            nullptr,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
        return;
    }
    if (_micaSupported) {
        const MARGINS zeroMargins{0, 0, 0, 0};
        DwmExtendFrameIntoClientArea(hwnd, &zeroMargins);
    }
#endif

    _micaActive = false;
}

} // namespace sony::devicecenter
