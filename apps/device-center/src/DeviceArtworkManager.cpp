#include "DeviceArtworkManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QQueue>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace sony::devicecenter {

namespace {

constexpr int kDownloadTimeoutMs = 8000;

QString effectiveCacheDir(const QString& customDir) {
    if (!customDir.isEmpty()) {
        return customDir;
    }
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return base + QStringLiteral("/artwork");
}

QString normalizeMacKey(const QString& address) {
    QString clean;
    clean.reserve(12);
    for (const QChar ch : address) {
        if (ch.isDigit() || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')) ||
            (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'))) {
            clean.append(ch.toUpper());
        }
    }
    return clean;
}

QString toQrcUrl(const QString& assetPath) {
    QString trimmed = assetPath.trimmed();
    if (trimmed.isEmpty()) {
        trimmed = QStringLiteral("resources/devices/wh-1000xm5.png");
    }
    if (trimmed.startsWith(QLatin1String("qrc:/")) || trimmed.startsWith(QLatin1String("file:///"))) {
        return trimmed;
    }
    if (trimmed.startsWith(QLatin1Char('/'))) {
        return QStringLiteral("qrc:") + trimmed;
    }
    return QStringLiteral("qrc:/") + trimmed;
}

QImage autocropTransparent(const QImage& img, int paddingPx = 6) {
    if (img.isNull()) {
        return img;
    }
    const QImage rgba = (img.format() == QImage::Format_ARGB32) ? img : img.convertToFormat(QImage::Format_ARGB32);
    const int w = rgba.width();
    const int h = rgba.height();
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(rgba.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            if (qAlpha(row[x]) > 14) {
                minX = std::min(minX, x);
                minY = std::min(minY, y);
                maxX = std::max(maxX, x);
                maxY = std::max(maxY, y);
            }
        }
    }
    if (maxX < minX || maxY < minY) {
        return rgba;
    }
    const int cw = maxX - minX + 1;
    const int ch = maxY - minY + 1;
    const int side = std::max(cw, ch) + paddingPx * 2;
    QImage square(side, side, QImage::Format_ARGB32);
    square.fill(Qt::transparent);
    const int dstX = (side - cw) / 2;
    const int dstY = (side - ch) / 2;
    for (int y = 0; y < ch; ++y) {
        const QRgb* src = reinterpret_cast<const QRgb*>(rgba.constScanLine(minY + y)) + minX;
        QRgb* dst = reinterpret_cast<QRgb*>(square.scanLine(dstY + y)) + dstX;
        std::copy(src, src + cw, dst);
    }
    return square;
}

int colorDistManhattan(QRgb a, int br, int bg, int bb) {
    return std::abs(qRed(a) - br) + std::abs(qGreen(a) - bg) + std::abs(qBlue(a) - bb);
}

QColor estimateImageAccent(const QImage& img, const QString& colorKey) {
    if (colorKey != QLatin1String("default") && !colorKey.isEmpty()) {
        return DeviceArtworkManager::colorKeyToRgb(colorKey);
    }
    if (img.isNull()) {
        return DeviceArtworkManager::colorKeyToRgb(QStringLiteral("black"));
    }
    const QImage small = img.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_ARGB32);
    qreal weightedR = 0.0, weightedG = 0.0, weightedB = 0.0, weightSum = 0.0;
    for (int y = 0; y < small.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const QRgb px = row[x];
            if (qAlpha(px) < 180) continue;
            const QColor c(qRed(px), qGreen(px), qBlue(px));
            const qreal sat = c.hsvSaturationF();
            const qreal w = 0.25 + sat * sat * 2.5;
            weightedR += c.redF() * w;
            weightedG += c.greenF() * w;
            weightedB += c.blueF() * w;
            weightSum += w;
        }
    }
    if (weightSum <= 0.0) {
        return DeviceArtworkManager::colorKeyToRgb(QStringLiteral("black"));
    }
    return QColor::fromRgbF(
        std::clamp(weightedR / weightSum, 0.0, 1.0),
        std::clamp(weightedG / weightSum, 0.0, 1.0),
        std::clamp(weightedB / weightSum, 0.0, 1.0));
}

} // namespace

DeviceArtworkManager::DeviceArtworkManager(
    QString cacheDir,
    bool enableNetwork,
    QObject* parent)
    : QObject(parent),
      _cacheDir(effectiveCacheDir(cacheDir)),
      _enableNetwork(enableNetwork) {
    if (_enableNetwork) {
        _nam = new QNetworkAccessManager(this);
        _timeoutTimer = new QTimer(this);
        _timeoutTimer->setSingleShot(true);
        _timeoutTimer->setInterval(kDownloadTimeoutMs);
    }
}

DeviceArtworkManager::~DeviceArtworkManager() {
    ++_requestGeneration;
    _cancelActiveDownload();
}

void DeviceArtworkManager::resolveForDevice(
    const QString& address,
    const QString& modelName,
    const QString& detectedColor,
    const QString& fallbackBundledPath) {
    const QString normDetected = normalizeColorKey(detectedColor);
    const QString trimmedModel = modelName.trimmed();
    const QString trimmedFallback = fallbackBundledPath.trimmed().isEmpty()
        ? QStringLiteral("resources/devices/wh-1000xm5.png")
        : fallbackBundledPath.trimmed();

    const QString cleanAddr = normalizeMacKey(address);

    if (_currentAddress == cleanAddr &&
        _currentModelName == trimmedModel &&
        _detectedColorKey == normDetected &&
        _fallbackBundledPath == trimmedFallback &&
        !_artworkUrl.isEmpty()) {
        return;
    }

    _currentAddress = cleanAddr;
    _currentModelName = trimmedModel;
    _detectedColorKey = normDetected;
    _fallbackBundledPath = trimmedFallback;
    _resolveInternal(false);
}

void DeviceArtworkManager::refreshCurrentArtwork() {
    if (_currentModelName.isEmpty()) {
        return;
    }
    _resolveInternal(true);
}

void DeviceArtworkManager::clearArtworkCache() {
    ++_requestGeneration;
    _cancelActiveDownload();
    QDir dir(_cacheDir);
    if (dir.exists()) {
        const QStringList files = dir.entryList({QStringLiteral("*.png")}, QDir::Files);
        for (const QString& f : files) {
            dir.remove(f);
        }
    }
    _resolveInternal(false);
}

QString DeviceArtworkManager::normalizeModelSlug(const QString& modelName) {
    QString clean = modelName.trimmed().toLower();
    const int parenIdx = clean.indexOf(QLatin1Char('('));
    if (parenIdx > 0) {
        clean = clean.left(parenIdx).trimmed();
    }
    if (clean.contains(QLatin1String("ult wear")) || clean.contains(QLatin1String("ult900"))) {
        return QStringLiteral("ult-wear");
    }
    if (clean.contains(QLatin1String("linkbuds s")) || clean.contains(QLatin1String("ls900"))) {
        return QStringLiteral("linkbuds-s");
    }
    clean.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    clean.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return clean;
}

QString DeviceArtworkManager::normalizeColorKey(const QString& colorKey) {
    const QString k = colorKey.trimmed().toLower();
    if (k == QLatin1String("black") || k == QLatin1String("white") || k == QLatin1String("silver") ||
        k == QLatin1String("red") || k == QLatin1String("blue") || k == QLatin1String("pink") ||
        k == QLatin1String("yellow") || k == QLatin1String("green") || k == QLatin1String("gray") ||
        k == QLatin1String("gold") || k == QLatin1String("cream") || k == QLatin1String("orange") ||
        k == QLatin1String("brown") || k == QLatin1String("violet")) {
        return k;
    }
    return QStringLiteral("default");
}

QString DeviceArtworkManager::matchBundledAsset(const QString& modelName) {
    const QString lower = modelName.toLower();
    if (lower.isEmpty()) {
        return {};
    }
    if (lower.contains(QLatin1String("wf")) && lower.contains(QLatin1String("xm6"))) {
        return QStringLiteral("resources/devices/wf-1000xm6.png");
    }
    if (lower.contains(QLatin1String("wf")) && lower.contains(QLatin1String("xm5"))) {
        return QStringLiteral("resources/devices/wf-1000xm5.png");
    }
    if (lower.contains(QLatin1String("wf")) && lower.contains(QLatin1String("xm4"))) {
        return QStringLiteral("resources/devices/wf-1000xm4.png");
    }
    if (lower.contains(QLatin1String("wf")) && lower.contains(QLatin1String("xm3"))) {
        return QStringLiteral("resources/devices/wf-1000xm3.png");
    }
    if (lower.contains(QLatin1String("wf-1000x")) || lower.contains(QLatin1String("wf1000x"))) {
        return QStringLiteral("resources/devices/wf-1000x.png");
    }
    if (lower.contains(QLatin1String("c700"))) {
        return QStringLiteral("resources/devices/wf-c700n.png");
    }
    if (lower.contains(QLatin1String("wi")) && lower.contains(QLatin1String("xm2"))) {
        return QStringLiteral("resources/devices/wi-1000xm2.png");
    }
    if (lower.contains(QLatin1String("wi-1000x")) || lower.contains(QLatin1String("wi1000x"))) {
        return QStringLiteral("resources/devices/wi-1000x.png");
    }
    if (lower.contains(QLatin1String("xm6"))) {
        return QStringLiteral("resources/devices/wh-1000xm6.png");
    }
    if (lower.contains(QLatin1String("xm5"))) {
        return QStringLiteral("resources/devices/wh-1000xm5.png");
    }
    if (lower.contains(QLatin1String("xm4"))) {
        return QStringLiteral("resources/devices/wh-1000xm4.png");
    }
    if (lower.contains(QLatin1String("xm3"))) {
        return QStringLiteral("resources/devices/wh-1000xm3.png");
    }
    if (lower.contains(QLatin1String("xm2"))) {
        return QStringLiteral("resources/devices/wh-1000xm2.png");
    }
    if (lower.contains(QLatin1String("mdr-1000x")) || lower.contains(QLatin1String("mdr1000x"))) {
        return QStringLiteral("resources/devices/mdr-1000x.png");
    }
    if (lower.contains(QLatin1String("ch720"))) {
        return QStringLiteral("resources/devices/wh-ch720n.png");
    }
    if (lower.contains(QLatin1String("ch520"))) {
        return QStringLiteral("resources/devices/wh-ch520.png");
    }
    if (lower.contains(QLatin1String("linkbuds s")) || lower.contains(QLatin1String("ls900"))) {
        return QStringLiteral("resources/devices/linkbuds-s.png");
    }
    if (lower.contains(QLatin1String("ult wear")) || lower.contains(QLatin1String("ult900"))) {
        return QStringLiteral("resources/devices/ult-wear.png");
    }
    if (lower.contains(QLatin1String("xb910"))) {
        return QStringLiteral("resources/devices/wh-xb910n.png");
    }
    if (!lower.contains(QLatin1String("wf")) &&
        (lower.contains(QLatin1String("xb900")) || lower.contains(QLatin1String("xb700")))) {
        return QStringLiteral("resources/devices/wh-xb900n.png");
    }
    if (lower.contains(QLatin1String("xb950"))) {
        return QStringLiteral("resources/devices/mdr-xb950bt.png");
    }
    return {};
}

QString DeviceArtworkManager::colorSearchTerm(const QString& modelName, const QString& colorKey) {
    const QString lowerModel = modelName.toLower();
    const QString c = normalizeColorKey(colorKey);
    if (c == QLatin1String("default")) {
        return {};
    }
    if (lowerModel.contains(QLatin1String("ult")) || lowerModel.contains(QLatin1String("ult900"))) {
        if (c == QLatin1String("green") || c == QLatin1String("gray")) return QStringLiteral("Forest Gray");
        if (c == QLatin1String("white") || c == QLatin1String("cream")) return QStringLiteral("Off White");
    } else if (lowerModel.contains(QLatin1String("1000xm5")) || lowerModel.contains(QLatin1String("1000xm6"))) {
        if (c == QLatin1String("blue")) return QStringLiteral("Midnight Blue");
        if (c == QLatin1String("pink")) return QStringLiteral("Smoky Pink");
        if (c == QLatin1String("silver") || c == QLatin1String("white") || c == QLatin1String("cream")) {
            return QStringLiteral("Platinum Silver");
        }
    } else if (lowerModel.contains(QLatin1String("1000xm4"))) {
        if (c == QLatin1String("blue")) return QStringLiteral("Midnight Blue");
        if (c == QLatin1String("silver") || c == QLatin1String("white") || c == QLatin1String("cream")) {
            return QStringLiteral("Platinum Silver");
        }
    } else if (lowerModel.contains(QLatin1String("ch520"))) {
        if (c == QLatin1String("cream")) return QStringLiteral("Beige");
    } else if (lowerModel.contains(QLatin1String("h910")) || lowerModel.contains(QLatin1String("h900")) ||
               lowerModel.contains(QLatin1String("h.ear"))) {
        if (c == QLatin1String("green")) return QStringLiteral("Ash Green");
        if (c == QLatin1String("blue"))  return QStringLiteral("Blue");
        if (c == QLatin1String("red"))   return QStringLiteral("Red");
    } else if (lowerModel.contains(QLatin1String("linkbuds")) || lowerModel.contains(QLatin1String("ls910")) ||
               lowerModel.contains(QLatin1String("l910")) || lowerModel.contains(QLatin1String("c710")) ||
               lowerModel.contains(QLatin1String("c700")) || lowerModel.contains(QLatin1String("c510")) ||
               lowerModel.contains(QLatin1String("c500"))) {
        if (c == QLatin1String("green"))  return QStringLiteral("Sage Green");
        if (c == QLatin1String("violet")) return QStringLiteral("Lavender");
        if (c == QLatin1String("cream"))  return QStringLiteral("Ecru");
    }

    if (c == QLatin1String("black")) return QStringLiteral("Black");
    if (c == QLatin1String("white")) return QStringLiteral("White");
    if (c == QLatin1String("silver")) return QStringLiteral("Silver");
    if (c == QLatin1String("red")) return QStringLiteral("Red");
    if (c == QLatin1String("blue")) return QStringLiteral("Blue");
    if (c == QLatin1String("pink")) return QStringLiteral("Pink");
    if (c == QLatin1String("yellow")) return QStringLiteral("Yellow");
    if (c == QLatin1String("green")) return QStringLiteral("Green");
    if (c == QLatin1String("gray")) return QStringLiteral("Gray");
    if (c == QLatin1String("gold")) return QStringLiteral("Gold");
    if (c == QLatin1String("cream")) return QStringLiteral("Beige");
    if (c == QLatin1String("orange")) return QStringLiteral("Orange");
    if (c == QLatin1String("brown")) return QStringLiteral("Brown");
    if (c == QLatin1String("violet")) return QStringLiteral("Violet");
    return {};
}

QColor DeviceArtworkManager::colorKeyToRgb(const QString& colorKey) {
    const QString c = normalizeColorKey(colorKey);
    if (c == QLatin1String("black"))  return QColor(0x2B, 0x2E, 0x36);
    if (c == QLatin1String("white"))  return QColor(0xF0, 0xEF, 0xF2);
    if (c == QLatin1String("silver")) return QColor(0xD2, 0xD0, 0xCC);
    if (c == QLatin1String("red"))    return QColor(0xC9, 0x3B, 0x42);
    if (c == QLatin1String("blue"))   return QColor(0x29, 0x4A, 0x73);
    if (c == QLatin1String("pink"))   return QColor(0xD9, 0xA7, 0xA4);
    if (c == QLatin1String("yellow")) return QColor(0xDF, 0xC2, 0x48);
    if (c == QLatin1String("green"))  return QColor(0x68, 0x79, 0x70);
    if (c == QLatin1String("gray"))   return QColor(0x7A, 0x82, 0x88);
    if (c == QLatin1String("gold"))   return QColor(0xC5, 0xAA, 0x78);
    if (c == QLatin1String("cream"))  return QColor(0xDF, 0xD5, 0xC4);
    if (c == QLatin1String("orange")) return QColor(0xD9, 0x72, 0x36);
    if (c == QLatin1String("brown"))  return QColor(0x6E, 0x4B, 0x3A);
    if (c == QLatin1String("violet")) return QColor(0x8C, 0x7B, 0xA8);
    return QColor(0x2B, 0x2E, 0x36);
}

bool DeviceArtworkManager::hasUniformStudioBackground(const QImage& image) {
    if (image.isNull() || image.width() < 24 || image.height() < 24) {
        return false;
    }
    const QImage rgba = (image.format() == QImage::Format_ARGB32)
        ? image : image.convertToFormat(QImage::Format_ARGB32);
    const int w = rgba.width();
    const int h = rgba.height();

    // Check if corners/perimeter already carry transparency.
    int transparentCorners = 0;
    const std::array<QPoint, 4> corners = {
        QPoint(0, 0), QPoint(w - 1, 0), QPoint(0, h - 1), QPoint(w - 1, h - 1)
    };
    for (const QPoint& pt : corners) {
        if (qAlpha(rgba.pixel(pt)) < 32) {
            ++transparentCorners;
        }
    }
    if (transparentCorners >= 3) {
        return true;
    }

    std::vector<QRgb> borderSamples;
    borderSamples.reserve(80);
    const int stepX = std::max(1, w / 20);
    const int stepY = std::max(1, h / 20);
    for (int x = 0; x < w; x += stepX) {
        borderSamples.push_back(rgba.pixel(x, 0));
        borderSamples.push_back(rgba.pixel(x, h - 1));
    }
    for (int y = 0; y < h; y += stepY) {
        borderSamples.push_back(rgba.pixel(0, y));
        borderSamples.push_back(rgba.pixel(w - 1, y));
    }
    if (borderSamples.empty()) {
        return false;
    }

    int sumR = 0, sumG = 0, sumB = 0;
    for (const QRgb px : borderSamples) {
        sumR += qRed(px);
        sumG += qGreen(px);
        sumB += qBlue(px);
    }
    const int refR = sumR / static_cast<int>(borderSamples.size());
    const int refG = sumG / static_cast<int>(borderSamples.size());
    const int refB = sumB / static_cast<int>(borderSamples.size());

    // Studio product renders live on neutral bright white/light-gray backdrops.
    const int minChannel = std::min({refR, refG, refB});
    const int maxSpread = std::max({refR, refG, refB}) - minChannel;
    if (minChannel < 200 || maxSpread > 28) {
        return false;
    }

    int closeCount = 0;
    for (const QRgb px : borderSamples) {
        if (colorDistManhattan(px, refR, refG, refB) <= 45) {
            ++closeCount;
        }
    }
    const double ratio = static_cast<double>(closeCount) / static_cast<double>(borderSamples.size());
    return ratio >= 0.85;
}

QImage DeviceArtworkManager::stripSolidStudioBackground(const QImage& source) {
    if (source.isNull()) {
        return source;
    }
    QImage img = (source.format() == QImage::Format_ARGB32)
        ? source.copy() : source.convertToFormat(QImage::Format_ARGB32);
    const int w = img.width();
    const int h = img.height();
    if (w < 8 || h < 8) {
        return img;
    }

    // If artwork already has real alpha corners, keep its studio cutout and autocrop cleanly.
    int transparentPerimeter = 0;
    int perimeterTotal = 0;
    for (int x = 0; x < w; x += std::max(1, w / 16)) {
        transparentPerimeter += (qAlpha(img.pixel(x, 0)) < 32) ? 1 : 0;
        transparentPerimeter += (qAlpha(img.pixel(x, h - 1)) < 32) ? 1 : 0;
        perimeterTotal += 2;
    }
    if (perimeterTotal > 0 && (transparentPerimeter * 100 / perimeterTotal) >= 35) {
        return autocropTransparent(img);
    }

    // Estimate bright neutral studio background reference from the 4 corners.
    const std::array<QPoint, 4> corners = {
        QPoint(1, 1), QPoint(w - 2, 1), QPoint(1, h - 2), QPoint(w - 2, h - 2)
    };
    int refR = 0, refG = 0, refB = 0;
    for (const QPoint& pt : corners) {
        const QRgb px = img.pixel(pt);
        refR += qRed(px);
        refG += qGreen(px);
        refB += qBlue(px);
    }
    refR /= 4;
    refG /= 4;
    refB /= 4;

    if (std::min({refR, refG, refB}) < 200) {
        return autocropTransparent(img);
    }

    std::vector<uint8_t> visited(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    std::vector<int> queue;
    queue.reserve(static_cast<size_t>(w) * 4);

    auto isBackgroundPixel = [refR, refG, refB](QRgb px) -> bool {
        if (qAlpha(px) < 16) return true;
        const int r = qRed(px), g = qGreen(px), b = qBlue(px);
        const int chroma = std::max({r, g, b}) - std::min({r, g, b});
        const int dist = colorDistManhattan(px, refR, refG, refB);
        // Protect desaturated near-white products slightly tighter while removing off-white shadows.
        return dist <= 52 && chroma <= 26 && std::min({r, g, b}) >= 190;
    };

    auto pushIfBg = [&](int x, int y) {
        const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
        if (visited[idx]) return;
        const QRgb px = img.pixel(x, y);
        if (isBackgroundPixel(px)) {
            visited[idx] = 1;
            queue.push_back(static_cast<int>(idx));
        }
    };

    for (int x = 0; x < w; ++x) {
        pushIfBg(x, 0);
        pushIfBg(x, h - 1);
    }
    for (int y = 1; y < h - 1; ++y) {
        pushIfBg(0, y);
        pushIfBg(w - 1, y);
    }

    size_t head = 0;
    while (head < queue.size()) {
        const int cur = queue[head++];
        const int cx = cur % w;
        const int cy = cur / w;

        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(cy));
        line[cx] = qRgba(refR, refG, refB, 0);

        if (cx > 0) pushIfBg(cx - 1, cy);
        if (cx + 1 < w) pushIfBg(cx + 1, cy);
        if (cy > 0) pushIfBg(cx, cy - 1);
        if (cy + 1 < h) pushIfBg(cx, cy + 1);
    }

    // Clear large enclosed pure-white studio holes (e.g. inside over-ear headband arches)
    // while leaving small specular highlights on white headphones untouched.
    const int minHolePixels = std::max(120, (w * h) / 90);
    if (std::min({refR, refG, refB}) >= 235) {
        std::vector<int> component;
        for (int y = 1; y < h - 1; ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 1; x < w - 1; ++x) {
                const size_t startIdx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
                if (visited[startIdx]) continue;
                const QRgb px = row[x];
                const int r = qRed(px), g = qGreen(px), b = qBlue(px);
                const int chroma = std::max({r, g, b}) - std::min({r, g, b});
                if (std::min({r, g, b}) < 242 || chroma > 12 || colorDistManhattan(px, refR, refG, refB) > 26) {
                    continue;
                }
                component.clear();
                visited[startIdx] = 1;
                component.push_back(static_cast<int>(startIdx));
                size_t compHead = 0;
                while (compHead < component.size()) {
                    const int cur = component[compHead++];
                    const int cx = cur % w;
                    const int cy = cur / w;
                    const int dx[4] = {-1, 1, 0, 0};
                    const int dy[4] = {0, 0, -1, 1};
                    for (int d = 0; d < 4; ++d) {
                        const int nx = cx + dx[d];
                        const int ny = cy + dy[d];
                        if (nx <= 0 || nx >= w - 1 || ny <= 0 || ny >= h - 1) continue;
                        const size_t nIdx = static_cast<size_t>(ny) * static_cast<size_t>(w) + static_cast<size_t>(nx);
                        if (visited[nIdx]) continue;
                        const QRgb npx = img.pixel(nx, ny);
                        const int nr = qRed(npx), ng = qGreen(npx), nb = qBlue(npx);
                        const int nChroma = std::max({nr, ng, nb}) - std::min({nr, ng, nb});
                        if (std::min({nr, ng, nb}) >= 232 && nChroma <= 18 &&
                            colorDistManhattan(npx, refR, refG, refB) <= 36) {
                            visited[nIdx] = 1;
                            component.push_back(static_cast<int>(nIdx));
                        }
                    }
                }
                if (static_cast<int>(component.size()) >= minHolePixels) {
                    for (const int idx : component) {
                        QRgb* line = reinterpret_cast<QRgb*>(img.scanLine(idx / w));
                        line[idx % w] = qRgba(refR, refG, refB, 0);
                    }
                }
            }
        }
    }

    // Soften 1px anti-aliased fringe along foreground edges against bright background.
    for (int y = 1; y < h - 1; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        const QRgb* up = reinterpret_cast<const QRgb*>(img.constScanLine(y - 1));
        const QRgb* down = reinterpret_cast<const QRgb*>(img.constScanLine(y + 1));
        for (int x = 1; x < w - 1; ++x) {
            if (qAlpha(row[x]) == 0) continue;
            const bool touchesBg =
                qAlpha(row[x - 1]) == 0 || qAlpha(row[x + 1]) == 0 ||
                qAlpha(up[x]) == 0 || qAlpha(down[x]) == 0;
            if (!touchesBg) continue;
            const int dist = colorDistManhattan(row[x], refR, refG, refB);
            if (dist < 110) {
                const int alpha = std::clamp(dist * 255 / 110, 48, 255);
                row[x] = qRgba(qRed(row[x]), qGreen(row[x]), qBlue(row[x]), alpha);
            }
        }
    }

    return autocropTransparent(img);
}

QImage DeviceArtworkManager::synthesizeColorVariant(const QImage& bundledImage, const QString& colorKey) {
    if (bundledImage.isNull()) {
        return bundledImage;
    }
    const QString normColor = normalizeColorKey(colorKey);
    if (normColor == QLatin1String("default") || normColor == QLatin1String("black")) {
        return bundledImage;
    }

    QImage img = (bundledImage.format() == QImage::Format_ARGB32)
        ? bundledImage.copy() : bundledImage.convertToFormat(QImage::Format_ARGB32);

    const QColor target = colorKeyToRgb(normColor);
    const qreal targetHue = target.hslHueF();
    const qreal targetSat = target.hslSaturationF();
    const qreal targetLum = target.lightnessF();
    const bool lightTarget = targetLum > 0.56;

    for (int y = 0; y < img.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = row[x];
            const int a = qAlpha(px);
            if (a < 8) continue;

            const QColor src(qRed(px), qGreen(px), qBlue(px));
            const qreal lum = src.lightnessF();
            // Remap shell shading into the target physical finish while retaining shading contours.
            const qreal mappedLum = lightTarget
                ? std::clamp(0.18 + lum * 0.72 + (targetLum - 0.5) * 0.42, 0.14, 0.94)
                : std::clamp(lum * (0.65 + targetLum * 0.55) + targetLum * 0.16, 0.05, 0.88);
            const qreal mappedSat = std::clamp(targetSat * (1.0 - std::abs(lum - 0.5) * 0.35), 0.0, 0.85);
            const qreal outHue = (targetHue >= 0.0) ? targetHue : src.hslHueF();
            const QColor recolored = QColor::fromHslF(std::max<qreal>(0.0, outHue), mappedSat, mappedLum);
            row[x] = qRgba(recolored.red(), recolored.green(), recolored.blue(), a);
        }
    }
    return img;
}

QString DeviceArtworkManager::_cacheFilePath(const QString& modelSlug, const QString& colorKey) const {
    return _cacheDir + QLatin1Char('/') + modelSlug + QLatin1Char('-') + colorKey + QStringLiteral(".png");
}

void DeviceArtworkManager::_cancelActiveDownload() {
    if (_timeoutTimer) {
        _timeoutTimer->stop();
    }
    if (_activeReply) {
        QNetworkReply* reply = _activeReply.data();
        _activeReply.clear();
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void DeviceArtworkManager::_resolveInternal(bool forceRedownload) {
    ++_requestGeneration;
    _cancelActiveDownload();
    _downloading = false;

    _effectiveColorKey = normalizeColorKey(_detectedColorKey);
    _hardwareAccentColor = colorKeyToRgb(_effectiveColorKey);

    const QString modelSlug = normalizeModelSlug(_currentModelName);
    const QString bundledAsset = matchBundledAsset(_currentModelName);
    const QString fallback = bundledAsset.isEmpty() ? _fallbackBundledPath : bundledAsset;
    const bool defaultOrBlack = (_effectiveColorKey == QLatin1String("default") ||
                                 _effectiveColorKey == QLatin1String("black"));

    // 1. Check disk cache first unless explicitly refreshing.
    const QString cachePath = modelSlug.isEmpty()
        ? QString()
        : _cacheFilePath(modelSlug, _effectiveColorKey);
    if (!forceRedownload && !cachePath.isEmpty() && QFileInfo::exists(cachePath)) {
        _artworkUrl = QUrl::fromLocalFile(cachePath).toString();
        _artworkSource = QStringLiteral("cached");
        emit artworkChanged();
        return;
    }

    // 2. Bundled black/default finish matches our local studio renders directly.
    if (!bundledAsset.isEmpty() && defaultOrBlack && !forceRedownload) {
        _artworkUrl = toQrcUrl(bundledAsset);
        _artworkSource = QStringLiteral("bundled");
        emit artworkChanged();
        return;
    }

    // 3. Unbundled model OR non-black finish variant: set immediate preview, then fetch online.
    if (!bundledAsset.isEmpty() && !defaultOrBlack) {
        QImage baseImg(QStringLiteral(":/") + bundledAsset);
        if (!baseImg.isNull() && (!_enableNetwork || !_nam)) {
            const QImage recolored = synthesizeColorVariant(baseImg, _effectiveColorKey);
            if (!cachePath.isEmpty()) {
                QDir().mkpath(_cacheDir);
                QSaveFile f(cachePath);
                if (f.open(QIODevice::WriteOnly) && recolored.save(&f, "PNG") && f.commit()) {
                    _artworkUrl = QUrl::fromLocalFile(cachePath).toString();
                    _artworkSource = QStringLiteral("synthesized");
                    emit artworkChanged();
                    return;
                }
            }
        }
    }

    _artworkUrl = toQrcUrl(fallback);
    _artworkSource = bundledAsset.isEmpty() ? QStringLiteral("fallback") : QStringLiteral("bundled");

    if (!_enableNetwork || !_nam || modelSlug.isEmpty() || _currentModelName.isEmpty()) {
        emit artworkChanged();
        return;
    }

    // Build ordered candidate URLs to find an authentic official product render matching model + color.
    QStringList urls;
    if (bundledAsset.isEmpty() && defaultOrBlack) {
        urls << QStringLiteral("https://raw.githubusercontent.com/marconvcm/sony-device-center/main/Client/resources/devices/%1.png")
                    .arg(modelSlug);
    }

    const QString colorTerm = colorSearchTerm(_currentModelName, _effectiveColorKey);
    QString cleanModel = _currentModelName.trimmed();
    const int parenIdx = cleanModel.indexOf(QLatin1Char('('));
    if (parenIdx > 0) {
        cleanModel = cleanModel.left(parenIdx).trimmed();
    }
    const QString baseQuery = colorTerm.isEmpty()
        ? QStringLiteral("Sony %1").arg(cleanModel)
        : QStringLiteral("Sony %1 %2").arg(cleanModel, colorTerm);

    urls << QStringLiteral("https://tse2.mm.bing.net/th?q=%1&w=640&h=640&c=0&rs=1&p=0")
                .arg(QString::fromUtf8(QUrl::toPercentEncoding(baseQuery + QStringLiteral(" headphones png"))));
    urls << QStringLiteral("https://tse2.mm.bing.net/th?q=%1&w=640&h=640&c=0&rs=1&p=0")
                .arg(QString::fromUtf8(QUrl::toPercentEncoding(baseQuery + QStringLiteral(" headphones white background"))));
    urls << QStringLiteral("https://tse2.mm.bing.net/th?q=%1&w=640&h=640&c=0&rs=1&p=0")
                .arg(QString::fromUtf8(QUrl::toPercentEncoding(baseQuery + QStringLiteral(" png"))));

    _startCandidateQueue(_requestGeneration, urls, cachePath, bundledAsset, _effectiveColorKey);
    emit artworkChanged();
}

void DeviceArtworkManager::_startCandidateQueue(
    quint64 generation,
    const QStringList& urls,
    const QString& cachePath,
    const QString& bundledAsset,
    const QString& colorKey) {
    if (urls.isEmpty() || cachePath.isEmpty()) {
        _fallbackToSynthesizedOrBundled(cachePath, bundledAsset, colorKey);
        return;
    }
    _downloading = true;
    _fetchNextCandidate(generation, 0, urls, cachePath, bundledAsset, colorKey);
}

void DeviceArtworkManager::_fetchNextCandidate(
    quint64 generation,
    int index,
    const QStringList& urls,
    const QString& cachePath,
    const QString& bundledAsset,
    const QString& colorKey) {
    if (generation != _requestGeneration || !_nam) {
        return;
    }
    if (index >= urls.size()) {
        _downloading = false;
        _fallbackToSynthesizedOrBundled(cachePath, bundledAsset, colorKey);
        emit artworkChanged();
        return;
    }

    QNetworkRequest req{QUrl(urls[index])};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("SonyDeviceCenter/1.0"));

    QNetworkReply* reply = _nam->get(req);
    _activeReply = reply;

    if (_timeoutTimer) {
        _timeoutTimer->disconnect();
        connect(_timeoutTimer, &QTimer::timeout, this, [this, generation, reply]() {
            if (generation == _requestGeneration && _activeReply == reply && reply) {
                reply->abort();
            }
        });
        _timeoutTimer->start();
    }

    connect(reply, &QNetworkReply::finished, this,
            [this, generation, index, urls, cachePath, bundledAsset, colorKey, reply]() {
        if (_timeoutTimer) {
            _timeoutTimer->stop();
        }
        const bool stale = (generation != _requestGeneration);
        if (_activeReply == reply) {
            _activeReply.clear();
        }
        const auto err = reply->error();
        const QByteArray payload = (err == QNetworkReply::NoError && !stale) ? reply->readAll() : QByteArray();
        reply->deleteLater();

        if (stale) {
            return;
        }

        if (err == QNetworkReply::NoError && !payload.isEmpty()) {
            QImage downloaded;
            if (downloaded.loadFromData(payload) &&
                downloaded.width() >= 160 &&
                downloaded.height() >= 160 &&
                hasUniformStudioBackground(downloaded)) {
                const QImage cutout = stripSolidStudioBackground(downloaded);
                if (!cutout.isNull()) {
                    // Reject boxed packaging / solid rectangular images where very little backdrop was
                    // stripped or top/bottom rows form a solid horizontal box edge.
                    int transparentCount = 0;
                    int wideBarRows = 0;
                    const int cw = cutout.width();
                    const int ch = cutout.height();
                    const int total = cw * ch;
                    for (int y = 0; y < ch; ++y) {
                        const QRgb* row = reinterpret_cast<const QRgb*>(cutout.constScanLine(y));
                        int rowOpaque = 0;
                        for (int x = 0; x < cw; ++x) {
                            if (qAlpha(row[x]) < 32) {
                                ++transparentCount;
                            } else {
                                ++rowOpaque;
                            }
                        }
                        if (rowOpaque * 100 >= cw * 88) {
                            ++wideBarRows;
                        }
                    }
                    const bool looksLikeBox = (total > 0 && transparentCount * 100 < total * 16) ||
                                              (ch > 0 && wideBarRows * 100 > ch * 30);
                    if (!looksLikeBox) {
                        QDir().mkpath(_cacheDir);
                        QSaveFile out(cachePath);
                        if (out.open(QIODevice::WriteOnly) && cutout.save(&out, "PNG") && out.commit()) {
                            _downloading = false;
                            _artworkUrl = QUrl::fromLocalFile(cachePath).toString();
                            _artworkSource = QStringLiteral("downloaded");
                            if (_effectiveColorKey == QLatin1String("default")) {
                                _hardwareAccentColor = estimateImageAccent(cutout, _effectiveColorKey);
                            }
                            emit artworkChanged();
                            return;
                        }
                    }
                }
            }
        }

        _fetchNextCandidate(generation, index + 1, urls, cachePath, bundledAsset, colorKey);
    });
}

void DeviceArtworkManager::_fallbackToSynthesizedOrBundled(
    const QString& cachePath,
    const QString& bundledAsset,
    const QString& colorKey) {
    if (bundledAsset.isEmpty() || cachePath.isEmpty() ||
        colorKey == QLatin1String("default") || colorKey == QLatin1String("black")) {
        return;
    }
    QImage baseImg(QStringLiteral(":/") + bundledAsset);
    if (baseImg.isNull()) {
        return;
    }
    const QImage recolored = synthesizeColorVariant(baseImg, colorKey);
    QDir().mkpath(_cacheDir);
    QSaveFile out(cachePath);
    if (out.open(QIODevice::WriteOnly) && recolored.save(&out, "PNG") && out.commit()) {
        _artworkUrl = QUrl::fromLocalFile(cachePath).toString();
        _artworkSource = QStringLiteral("synthesized");
    }
}

} // namespace sony::devicecenter
