#include "wallpaper/wallpaper_blur_provider.h"
#include "app_paths.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImageReader>
#include <QMetaObject>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRunnable>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr qint64 kMaxRemoteCoverBytes = 20 * 1024 * 1024;

QString resolveLocalPath(const QString &coverUrl) {
    const QString trimmed = coverUrl.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (trimmed.startsWith(QStringLiteral("qrc:/"), Qt::CaseInsensitive))
        return QStringLiteral(":/") + trimmed.mid(5);
    if (trimmed.startsWith(QStringLiteral(":/")))
        return trimmed;
    const QUrl url(trimmed);
    if (url.isLocalFile())
        return url.toLocalFile();
    if (!url.scheme().isEmpty() && url.scheme().size() > 1)
        return {};
    return trimmed;
}

bool isRemoteHttpUrl(const QString &coverUrl) {
    const QUrl url(coverUrl.trimmed());
    const QString scheme = url.scheme().toLower();
    return url.isValid() && (scheme == QStringLiteral("http") || scheme == QStringLiteral("https"));
}

QColor extractDominantColor(const QImage &argb32) {
    if (argb32.isNull() || argb32.width() <= 0 || argb32.height() <= 0)
        return {};
    const int width = argb32.width();
    const int height = argb32.height();
    const int step = std::max(1, std::min(width, height) / 64);

    double weightedR = 0.0;
    double weightedG = 0.0;
    double weightedB = 0.0;
    double weightSum = 0.0;

    double fallbackR = 0.0;
    double fallbackG = 0.0;
    double fallbackB = 0.0;
    double fallbackSum = 0.0;

    for (int y = 0; y < height; y += step) {
        const auto *row = reinterpret_cast<const QRgb *>(argb32.constScanLine(y));
        for (int x = 0; x < width; x += step) {
            const QRgb pixel = row[x];
            const int alpha = qAlpha(pixel);
            if (alpha < 32)
                continue;
            const double r = qRed(pixel) / 255.0;
            const double g = qGreen(pixel) / 255.0;
            const double b = qBlue(pixel) / 255.0;
            const double maxC = std::max({r, g, b});
            const double minC = std::min({r, g, b});
            const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            const double sat = maxC > 1e-6 ? (maxC - minC) / maxC : 0.0;

            const double alphaWeight = alpha / 255.0;
            fallbackR += r * alphaWeight;
            fallbackG += g * alphaWeight;
            fallbackB += b * alphaWeight;
            fallbackSum += alphaWeight;

            if (luma < 0.07 || luma > 0.94)
                continue;
            const double w = alphaWeight * (0.15 + sat * sat * 0.85);
            weightedR += r * w;
            weightedG += g * w;
            weightedB += b * w;
            weightSum += w;
        }
    }

    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    if (weightSum > 1e-6) {
        r = weightedR / weightSum;
        g = weightedG / weightSum;
        b = weightedB / weightSum;
    } else if (fallbackSum > 1e-6) {
        r = fallbackR / fallbackSum;
        g = fallbackG / fallbackSum;
        b = fallbackB / fallbackSum;
    } else {
        return {};
    }

    return QColor::fromRgbF(std::clamp(r, 0.0, 1.0),
                            std::clamp(g, 0.0, 1.0),
                            std::clamp(b, 0.0, 1.0), 1.0);
}

void boxBlurHorizontal(const std::vector<uint32_t> &src, std::vector<uint32_t> &dst,
                       int width, int height, int radius) {
    const int kernel = radius * 2 + 1;
    const int half = kernel / 2;
    for (int y = 0; y < height; ++y) {
        const uint32_t *rowIn = src.data() + static_cast<size_t>(y) * width;
        uint32_t *rowOut = dst.data() + static_cast<size_t>(y) * width;
        int64_t sumA = 0, sumR = 0, sumG = 0, sumB = 0;
        for (int i = -radius; i <= radius; ++i) {
            const uint32_t p = rowIn[std::clamp(i, 0, width - 1)];
            sumA += (p >> 24) & 0xFF;
            sumR += (p >> 16) & 0xFF;
            sumG += (p >> 8) & 0xFF;
            sumB += p & 0xFF;
        }
        for (int x = 0; x < width; ++x) {
            const uint32_t a = static_cast<uint32_t>((sumA + half) / kernel);
            const uint32_t r = static_cast<uint32_t>((sumR + half) / kernel);
            const uint32_t g = static_cast<uint32_t>((sumG + half) / kernel);
            const uint32_t b = static_cast<uint32_t>((sumB + half) / kernel);
            rowOut[x] = (a << 24) | (r << 16) | (g << 8) | b;

            const uint32_t pOut = rowIn[std::clamp(x - radius, 0, width - 1)];
            const uint32_t pIn = rowIn[std::clamp(x + radius + 1, 0, width - 1)];
            sumA += static_cast<int64_t>((pIn >> 24) & 0xFF) - static_cast<int64_t>((pOut >> 24) & 0xFF);
            sumR += static_cast<int64_t>((pIn >> 16) & 0xFF) - static_cast<int64_t>((pOut >> 16) & 0xFF);
            sumG += static_cast<int64_t>((pIn >> 8) & 0xFF) - static_cast<int64_t>((pOut >> 8) & 0xFF);
            sumB += static_cast<int64_t>(pIn & 0xFF) - static_cast<int64_t>(pOut & 0xFF);
        }
    }
}

void boxBlurVertical(const std::vector<uint32_t> &src, std::vector<uint32_t> &dst,
                     int width, int height, int radius) {
    const int kernel = radius * 2 + 1;
    const int half = kernel / 2;
    for (int x = 0; x < width; ++x) {
        int64_t sumA = 0, sumR = 0, sumG = 0, sumB = 0;
        for (int i = -radius; i <= radius; ++i) {
            const uint32_t p = src[static_cast<size_t>(std::clamp(i, 0, height - 1)) * width + x];
            sumA += (p >> 24) & 0xFF;
            sumR += (p >> 16) & 0xFF;
            sumG += (p >> 8) & 0xFF;
            sumB += p & 0xFF;
        }
        for (int y = 0; y < height; ++y) {
            const uint32_t a = static_cast<uint32_t>((sumA + half) / kernel);
            const uint32_t r = static_cast<uint32_t>((sumR + half) / kernel);
            const uint32_t g = static_cast<uint32_t>((sumG + half) / kernel);
            const uint32_t b = static_cast<uint32_t>((sumB + half) / kernel);
            dst[static_cast<size_t>(y) * width + x] = (a << 24) | (r << 16) | (g << 8) | b;

            const uint32_t pOut = src[static_cast<size_t>(std::clamp(y - radius, 0, height - 1)) * width + x];
            const uint32_t pIn = src[static_cast<size_t>(std::clamp(y + radius + 1, 0, height - 1)) * width + x];
            sumA += static_cast<int64_t>((pIn >> 24) & 0xFF) - static_cast<int64_t>((pOut >> 24) & 0xFF);
            sumR += static_cast<int64_t>((pIn >> 16) & 0xFF) - static_cast<int64_t>((pOut >> 16) & 0xFF);
            sumG += static_cast<int64_t>((pIn >> 8) & 0xFF) - static_cast<int64_t>((pOut >> 8) & 0xFF);
            sumB += static_cast<int64_t>(pIn & 0xFF) - static_cast<int64_t>(pOut & 0xFF);
        }
    }
}

QImage decodeBoundedImage(QImageReader &reader, int maxDimension) {
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (original.isValid() && (original.width() > maxDimension || original.height() > maxDimension)) {
        const QSize target = original.scaled(maxDimension, maxDimension, Qt::KeepAspectRatio);
        if (target.width() > 0 && target.height() > 0)
            reader.setScaledSize(target);
    }
    return reader.read();
}

} // namespace

void WallpaperBlurCache::insertCover(const QString &imageId, const QString &sourceKey,
                                     const QImage &image, const QColor &dominantColor) {
    QMutexLocker locker(&m_mutex);
    if (imageId.isEmpty() || image.isNull())
        return;

    if (!sourceKey.isEmpty()) {
        const auto existingIdIt = m_sourceToId.constFind(sourceKey);
        if (existingIdIt != m_sourceToId.constEnd() && existingIdIt.value() != imageId) {
            const QString oldId = existingIdIt.value();
            m_byId.remove(oldId);
            m_coverLru.removeAll(oldId);
        }
        m_sourceToId.insert(sourceKey, imageId);
    }

    m_byId.insert(imageId, CoverEntry{imageId, sourceKey, image, dominantColor});
    m_coverLru.removeAll(imageId);
    m_coverLru.append(imageId);

    while (m_coverLru.size() > kMaxCoverEntries) {
        const QString evictedId = m_coverLru.takeFirst();
        const auto entryIt = m_byId.find(evictedId);
        if (entryIt != m_byId.end()) {
            if (!entryIt->sourceKey.isEmpty() && m_sourceToId.value(entryIt->sourceKey) == evictedId)
                m_sourceToId.remove(entryIt->sourceKey);
            m_byId.erase(entryIt);
        }
    }
}

bool WallpaperBlurCache::lookupBySource(const QString &sourceKey, QString *imageId,
                                        QColor *dominantColor) const {
    QMutexLocker locker(&m_mutex);
    if (sourceKey.isEmpty())
        return false;
    const auto idIt = m_sourceToId.constFind(sourceKey);
    if (idIt == m_sourceToId.constEnd())
        return false;
    const auto entryIt = m_byId.constFind(idIt.value());
    if (entryIt == m_byId.constEnd() || entryIt->image.isNull())
        return false;
    if (imageId)
        *imageId = entryIt->imageId;
    if (dominantColor)
        *dominantColor = entryIt->dominantColor;
    return true;
}

QImage WallpaperBlurCache::coverImage(const QString &imageId) const {
    QMutexLocker locker(&m_mutex);
    const auto it = m_byId.constFind(imageId);
    return it != m_byId.constEnd() ? it->image : QImage{};
}

QImage WallpaperBlurCache::particleImage(const QColor &tint) const {
    const QColor resolved = tint.isValid() ? QColor(tint.red(), tint.green(), tint.blue(), 255) : QColor(Qt::white);
    const QRgb key = resolved.rgb();
    QMutexLocker locker(&m_mutex);
    const auto it = m_particles.constFind(key);
    if (it != m_particles.constEnd())
        return it.value();

    const QImage generated = WallpaperBlurController::generateParticleTexture(resolved, 64);
    m_particles.insert(key, generated);
    m_particleLru.removeAll(key);
    m_particleLru.append(key);
    while (m_particleLru.size() > kMaxParticleEntries) {
        const QRgb evicted = m_particleLru.takeFirst();
        m_particles.remove(evicted);
    }
    return generated;
}

void WallpaperBlurCache::clear() {
    QMutexLocker locker(&m_mutex);
    m_byId.clear();
    m_sourceToId.clear();
    m_coverLru.clear();
}

WallpaperBlurProvider::WallpaperBlurProvider(std::shared_ptr<WallpaperBlurCache> cache)
    : QQuickImageProvider(QQuickImageProvider::Image),
      m_cache(cache ? std::move(cache) : std::make_shared<WallpaperBlurCache>()) {}

QImage WallpaperBlurProvider::requestImage(const QString &id, QSize *size,
                                           const QSize &requestedSize) {
    QImage image;
    if (id == QStringLiteral("particle") || id.startsWith(QStringLiteral("particle/"))) {
        QColor tint(Qt::white);
        if (id.startsWith(QStringLiteral("particle/"))) {
            const QString hex = id.mid(9);
            const QColor parsed(hex.startsWith(QLatin1Char('#')) ? hex : QStringLiteral("#") + hex);
            if (parsed.isValid())
                tint = parsed;
        }
        image = m_cache->particleImage(tint);
    } else {
        image = m_cache->coverImage(id);
    }

    if (image.isNull()) {
        if (size)
            *size = QSize();
        return {};
    }

    if (size)
        *size = image.size();
    if (requestedSize.width() > 0 && requestedSize.height() > 0 && requestedSize != image.size())
        return image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

WallpaperBlurController::WallpaperBlurController(QObject *parent,
                                                 std::shared_ptr<WallpaperBlurCache> cache)
    : QObject(parent),
      m_cache(cache ? std::move(cache) : std::make_shared<WallpaperBlurCache>()),
      m_guard(std::make_shared<AliveGuard>()) {
    m_guard->target = this;
}

WallpaperBlurController::~WallpaperBlurController() {
    abortNetworkReply();
    QMutexLocker locker(&m_guard->mutex);
    m_guard->target = nullptr;
}

void WallpaperBlurController::abortNetworkReply() {
    if (!m_reply)
        return;
    auto *reply = m_reply.data();
    m_reply.clear();
    reply->disconnect(this);
    reply->abort();
    reply->deleteLater();
}

void WallpaperBlurController::ensureNetworkManager() {
    if (m_network)
        return;
    m_network = new QNetworkAccessManager(this);
    auto *diskCache = new QNetworkDiskCache(m_network);
    diskCache->setCacheDirectory(nekotune::AppPaths::configFile(QStringLiteral("covers")));
    diskCache->setMaximumCacheSize(32 * 1024 * 1024);
    m_network->setCache(diskCache);
}

void WallpaperBlurController::clear() {
    abortNetworkReply();
    const bool hadState = !m_songId.isEmpty() || !m_coverUrl.isEmpty() ||
                          !m_blurredImageUrl.isEmpty() || m_ready || m_busy ||
                          m_dominantColor.isValid();
    ++m_revision;
    m_songId.clear();
    m_coverUrl.clear();
    m_blurredImageUrl.clear();
    m_dominantColor = QColor();
    m_ready = false;
    m_busy = false;
    if (hadState)
        emit changed();
}

void WallpaperBlurController::requestBlur(const QString &songId, const QString &coverUrl) {
    const QString normalizedUrl = coverUrl.trimmed();
    if (songId == m_songId && normalizedUrl == m_coverUrl && (m_ready || m_busy))
        return;

    abortNetworkReply();
    ++m_revision;
    m_songId = songId;
    m_coverUrl = normalizedUrl;

    if (normalizedUrl.isEmpty()) {
        m_blurredImageUrl.clear();
        m_dominantColor = QColor();
        m_ready = false;
        m_busy = false;
        emit changed();
        return;
    }

    QString cachedId;
    QColor cachedColor;
    if (m_cache->lookupBySource(normalizedUrl, &cachedId, &cachedColor)) {
        m_blurredImageUrl = QStringLiteral("image://wallpaper-blur/") + cachedId;
        m_dominantColor = cachedColor;
        m_ready = true;
        m_busy = false;
        emit changed();
        return;
    }

    m_blurredImageUrl.clear();
    m_dominantColor = QColor();
    m_ready = false;
    m_busy = true;
    emit changed();

    const quint64 requestRevision = m_revision;
    const QString localPath = resolveLocalPath(normalizedUrl);
    if (!localPath.isEmpty()) {
        startLocalWorker(requestRevision, songId, normalizedUrl, localPath);
        return;
    }

    if (isRemoteHttpUrl(normalizedUrl)) {
        ensureNetworkManager();
        QNetworkRequest request{QUrl(normalizedUrl)};
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                             QNetworkRequest::PreferCache);
        QNetworkReply *reply = m_network->get(request);
        m_reply = reply;
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, requestRevision, songId, normalizedUrl] {
                    if (m_reply == reply)
                        m_reply.clear();
                    const bool ok = (reply->error() == QNetworkReply::NoError);
                    QByteArray data;
                    if (ok) {
                        data = reply->read(kMaxRemoteCoverBytes + 1);
                        if (data.size() > kMaxRemoteCoverBytes)
                            data.clear();
                    }
                    reply->deleteLater();
                    if (requestRevision != m_revision || songId != m_songId ||
                        normalizedUrl != m_coverUrl) {
                        return;
                    }
                    if (!ok || data.isEmpty()) {
                        deliverResult(requestRevision, songId, normalizedUrl, {});
                        return;
                    }
                    startEncodedBytesWorker(requestRevision, songId, normalizedUrl,
                                            std::move(data));
                });
        return;
    }

    // Unsupported scheme or malformed URL: fall back cleanly without leaving busy state.
    deliverResult(requestRevision, songId, normalizedUrl, {});
}

void WallpaperBlurController::startLocalWorker(quint64 revision, const QString &songId,
                                               const QString &coverUrl, const QString &localPath) {
    auto guard = m_guard;
    auto *task = QRunnable::create([guard, revision, songId, coverUrl, localPath] {
        WallpaperBlurResult result;
        QImageReader reader(localPath);
        const QImage decoded = decodeBoundedImage(reader, kMaxBlurDimension);
        if (!decoded.isNull())
            result = blurImageOffline(decoded, kMaxBlurDimension);

        QMutexLocker locker(&guard->mutex);
        if (!guard->target)
            return;
        QMetaObject::invokeMethod(
            guard->target,
            [target = guard->target, revision, songId, coverUrl, result] {
                target->deliverResult(revision, songId, coverUrl, result);
            },
            Qt::QueuedConnection);
    });
    task->setAutoDelete(true);
    QThreadPool::globalInstance()->start(task);
}

void WallpaperBlurController::startEncodedBytesWorker(quint64 revision, const QString &songId,
                                                      const QString &coverUrl, QByteArray data) {
    auto guard = m_guard;
    auto *task = QRunnable::create([guard, revision, songId, coverUrl, bytes = std::move(data)] {
        WallpaperBlurResult result;
        QBuffer buffer;
        buffer.setData(bytes);
        if (buffer.open(QIODevice::ReadOnly)) {
            QImageReader reader(&buffer);
            const QImage decoded = decodeBoundedImage(reader, kMaxBlurDimension);
            if (!decoded.isNull())
                result = blurImageOffline(decoded, kMaxBlurDimension);
        }

        QMutexLocker locker(&guard->mutex);
        if (!guard->target)
            return;
        QMetaObject::invokeMethod(
            guard->target,
            [target = guard->target, revision, songId, coverUrl, result] {
                target->deliverResult(revision, songId, coverUrl, result);
            },
            Qt::QueuedConnection);
    });
    task->setAutoDelete(true);
    QThreadPool::globalInstance()->start(task);
}

bool WallpaperBlurController::deliverResult(quint64 revision, const QString &songId,
                                            const QString &coverUrl,
                                            const WallpaperBlurResult &result) {
    if (revision != m_revision || songId != m_songId || coverUrl != m_coverUrl)
        return false;

    m_busy = false;
    if (!result.valid || result.image.isNull()) {
        m_blurredImageUrl.clear();
        m_dominantColor = QColor();
        m_ready = false;
        emit changed();
        return false;
    }

    const QString imageId = QStringLiteral("cover-") + QString::number(revision);
    m_cache->insertCover(imageId, coverUrl, result.image, result.dominantColor);
    m_blurredImageUrl = QStringLiteral("image://wallpaper-blur/") + imageId;
    m_dominantColor = result.dominantColor;
    m_ready = true;
    ++m_computeCount;
    emit changed();
    return true;
}

WallpaperBlurResult WallpaperBlurController::blurImageOffline(const QImage &source,
                                                              int maxDimension, int radius) {
    WallpaperBlurResult result;
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return result;

    const int boundedMax = std::clamp(maxDimension, 16, kMaxBlurDimension);
    QImage scaled = source;
    if (scaled.width() > boundedMax || scaled.height() > boundedMax) {
        scaled = scaled.scaled(boundedMax, boundedMax, Qt::KeepAspectRatio,
                               Qt::SmoothTransformation);
    }
    if (scaled.isNull() || scaled.width() <= 0 || scaled.height() <= 0)
        return result;

    QImage argb = scaled.format() == QImage::Format_ARGB32
                      ? scaled.copy()
                      : scaled.convertToFormat(QImage::Format_ARGB32);

    result.dominantColor = extractDominantColor(argb);

    const int width = argb.width();
    const int height = argb.height();
    const int blurRadius = radius > 0
                               ? std::clamp(radius, 1, 64)
                               : std::clamp(std::max(width, height) / 18, 4, 20);

    std::vector<uint32_t> bufferA(static_cast<size_t>(width) * height);
    std::vector<uint32_t> bufferB(static_cast<size_t>(width) * height);

    for (int y = 0; y < height; ++y) {
        const auto *row = reinterpret_cast<const uint32_t *>(argb.constScanLine(y));
        std::copy_n(row, width, bufferA.data() + static_cast<size_t>(y) * width);
    }

    // 3-pass separable box blur closely approximates a Gaussian blur at O(W*H).
    for (int pass = 0; pass < 3; ++pass) {
        boxBlurHorizontal(bufferA, bufferB, width, height, blurRadius);
        boxBlurVertical(bufferB, bufferA, width, height, blurRadius);
    }

    QImage blurred(width, height, QImage::Format_ARGB32);
    for (int y = 0; y < height; ++y) {
        auto *row = reinterpret_cast<uint32_t *>(blurred.scanLine(y));
        std::copy_n(bufferA.data() + static_cast<size_t>(y) * width, width, row);
    }

    result.image = std::move(blurred);
    result.valid = true;
    return result;
}

QImage WallpaperBlurController::generateParticleTexture(const QColor &tint, int diameter) {
    const int size = std::clamp(diameter, 16, 128);
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    const double center = (size - 1) * 0.5;
    const double invRadius = 1.0 / std::max(1.0, center);
    const QColor color = tint.isValid() ? tint : QColor(Qt::white);
    const double cr = color.red();
    const double cg = color.green();
    const double cb = color.blue();

    for (int y = 0; y < size; ++y) {
        auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        const double dy = (y - center) * invRadius;
        for (int x = 0; x < size; ++x) {
            const double dx = (x - center) * invRadius;
            const double distSq = dx * dx + dy * dy;
            if (distSq >= 1.0) {
                row[x] = 0;
                continue;
            }
            const double falloff = 1.0 - distSq;
            // Smooth cubic falloff yields soft anti-aliased radial bokeh without shaders.
            const double alpha = falloff * falloff * falloff;
            const int a = std::clamp(static_cast<int>(std::lround(alpha * 255.0)), 0, 255);
            const int r = std::clamp(static_cast<int>(std::lround(cr * alpha)), 0, a);
            const int g = std::clamp(static_cast<int>(std::lround(cg * alpha)), 0, a);
            const int b = std::clamp(static_cast<int>(std::lround(cb * alpha)), 0, a);
            row[x] = qRgba(r, g, b, a);
        }
    }
    return image;
}
