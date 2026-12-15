#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace sony::devicecenter {

/// Resolves, caches, downloads, and color-matches transparent Sony headphone artwork
/// for both bundled models (color variants) and models missing from bundled resources.
class DeviceArtworkManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString artworkUrl READ artworkUrl NOTIFY artworkChanged)
    Q_PROPERTY(QString effectiveColorKey READ effectiveColorKey NOTIFY artworkChanged)
    Q_PROPERTY(QString detectedColorKey READ detectedColorKey NOTIFY artworkChanged)
    Q_PROPERTY(QColor hardwareAccentColor READ hardwareAccentColor NOTIFY artworkChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY artworkChanged)
    Q_PROPERTY(QString artworkSource READ artworkSource NOTIFY artworkChanged)

public:
    explicit DeviceArtworkManager(
        QString cacheDir = {},
        bool enableNetwork = true,
        QObject* parent = nullptr);
    ~DeviceArtworkManager() override;

    [[nodiscard]] QString artworkUrl() const { return _artworkUrl; }
    [[nodiscard]] QString effectiveColorKey() const { return _effectiveColorKey; }
    [[nodiscard]] QString detectedColorKey() const { return _detectedColorKey; }
    [[nodiscard]] QColor hardwareAccentColor() const { return _hardwareAccentColor; }
    [[nodiscard]] bool downloading() const { return _downloading; }
    [[nodiscard]] QString artworkSource() const { return _artworkSource; }

    Q_INVOKABLE void resolveForDevice(
        const QString& address,
        const QString& modelName,
        const QString& detectedColor,
        const QString& fallbackBundledPath);
    Q_INVOKABLE void refreshCurrentArtwork();
    Q_INVOKABLE void clearArtworkCache();

    // Pure helpers (unit-testable offline)
    [[nodiscard]] static QString normalizeModelSlug(const QString& modelName);
    [[nodiscard]] static QString normalizeColorKey(const QString& colorKey);
    [[nodiscard]] static QString matchBundledAsset(const QString& modelName);
    [[nodiscard]] static QString colorSearchTerm(const QString& modelName, const QString& colorKey);
    [[nodiscard]] static QColor colorKeyToRgb(const QString& colorKey);
    [[nodiscard]] static bool hasUniformStudioBackground(const QImage& image);
    [[nodiscard]] static QImage stripSolidStudioBackground(const QImage& source);
    [[nodiscard]] static QImage synthesizeColorVariant(const QImage& bundledImage, const QString& colorKey);

signals:
    void artworkChanged();

private:
    QString _cacheFilePath(const QString& modelSlug, const QString& colorKey) const;
    void _resolveInternal(bool forceRedownload);
    void _startCandidateQueue(
        quint64 generation,
        const QStringList& urls,
        const QString& cachePath,
        const QString& bundledAsset,
        const QString& colorKey);
    void _fetchNextCandidate(
        quint64 generation,
        int index,
        const QStringList& urls,
        const QString& cachePath,
        const QString& bundledAsset,
        const QString& colorKey);
    void _cancelActiveDownload();
    void _fallbackToSynthesizedOrBundled(
        const QString& cachePath,
        const QString& bundledAsset,
        const QString& colorKey);

    QString _cacheDir;
    bool _enableNetwork{true};

    QNetworkAccessManager* _nam{nullptr};
    QPointer<QNetworkReply> _activeReply;
    QTimer* _timeoutTimer{nullptr};
    quint64 _requestGeneration{0};

    QString _currentAddress;
    QString _currentModelName;
    QString _detectedColorKey{QStringLiteral("default")};
    QString _effectiveColorKey{QStringLiteral("default")};
    QString _fallbackBundledPath{QStringLiteral("resources/devices/wh-1000xm5.png")};
    QString _artworkUrl{QStringLiteral("qrc:/resources/devices/wh-1000xm5.png")};
    QColor _hardwareAccentColor{QColor(0x2B, 0x2E, 0x36)};
    bool _downloading{false};
    QString _artworkSource{QStringLiteral("bundled")};
};

} // namespace sony::devicecenter
