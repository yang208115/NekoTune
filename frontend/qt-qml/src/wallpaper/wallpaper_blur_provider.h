#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QString>
#include <QStringList>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

struct WallpaperBlurResult {
    QImage image;
    QColor dominantColor;
    bool valid = false;
};

// Thread-safe image cache shared between WallpaperBlurController (GUI + worker
// threads) and WallpaperBlurProvider (owned by QQmlEngine).
class WallpaperBlurCache final {
  public:
    static constexpr int kMaxCoverEntries = 8;
    static constexpr int kMaxParticleEntries = 16;

    void insertCover(const QString &imageId, const QString &sourceKey, const QImage &image,
                     const QColor &dominantColor);
    bool lookupBySource(const QString &sourceKey, QString *imageId, QColor *dominantColor) const;
    QImage coverImage(const QString &imageId) const;
    QImage particleImage(const QColor &tint = Qt::white) const;
    void clear();

  private:
    struct CoverEntry {
        QString imageId;
        QString sourceKey;
        QImage image;
        QColor dominantColor;
    };

    mutable QMutex m_mutex;
    QHash<QString, CoverEntry> m_byId;
    QHash<QString, QString> m_sourceToId;
    QStringList m_coverLru;
    mutable QHash<QRgb, QImage> m_particles;
    mutable QList<QRgb> m_particleLru;
};

// QQuickImageProvider serving offline-blurred album covers and pre-generated
// radial-gradient particle textures under "image://wallpaper-blur/...".
class WallpaperBlurProvider final : public QQuickImageProvider {
  public:
    explicit WallpaperBlurProvider(std::shared_ptr<WallpaperBlurCache> cache);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

  private:
    std::shared_ptr<WallpaperBlurCache> m_cache;
};

// Coordinates background CPU downscaling + 3-pass BoxBlur + dominant color
// extraction with strict songId / revision isolation so late worker results
// never overwrite the current track and steady frames incur zero blur cost.
class WallpaperBlurController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString blurredImageUrl READ blurredImageUrl NOTIFY changed)
    Q_PROPERTY(QColor dominantColor READ dominantColor NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(quint64 revision READ revision NOTIFY changed)
    Q_PROPERTY(int computeCount READ computeCount NOTIFY changed)

  public:
    static constexpr int kMaxBlurDimension = 360;

    explicit WallpaperBlurController(QObject *parent = nullptr,
                                     std::shared_ptr<WallpaperBlurCache> cache = {});
    ~WallpaperBlurController() override;

    std::shared_ptr<WallpaperBlurCache> cache() const { return m_cache; }
    QString blurredImageUrl() const { return m_blurredImageUrl; }
    QColor dominantColor() const { return m_dominantColor; }
    bool ready() const { return m_ready; }
    bool busy() const { return m_busy; }
    quint64 revision() const { return m_revision; }
    int computeCount() const { return m_computeCount; }
    QString songId() const { return m_songId; }
    QString coverUrl() const { return m_coverUrl; }

    Q_INVOKABLE void requestBlur(const QString &songId, const QString &coverUrl);
    Q_INVOKABLE void clear();

    // Pure CPU offline blur helper exposed for direct deterministic testing.
    static WallpaperBlurResult blurImageOffline(const QImage &source,
                                                int maxDimension = kMaxBlurDimension,
                                                int radius = 0);
    static QImage generateParticleTexture(const QColor &tint = Qt::white, int diameter = 64);

    // Deterministic delivery entry point also used by unit tests to inject
    // out-of-order / late worker completions.
    bool deliverResult(quint64 revision, const QString &songId, const QString &coverUrl,
                       const WallpaperBlurResult &result);

  signals:
    void changed();

  private:
    struct AliveGuard {
        QMutex mutex;
        WallpaperBlurController *target = nullptr;
    };

    void abortNetworkReply();
    void startLocalWorker(quint64 revision, const QString &songId, const QString &coverUrl,
                          const QString &localPath);
    void startEncodedBytesWorker(quint64 revision, const QString &songId, const QString &coverUrl,
                                 QByteArray data);
    void ensureNetworkManager();

    std::shared_ptr<WallpaperBlurCache> m_cache;
    std::shared_ptr<AliveGuard> m_guard;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QString m_songId;
    QString m_coverUrl;
    QString m_blurredImageUrl;
    QColor m_dominantColor;
    quint64 m_revision = 0;
    int m_computeCount = 0;
    bool m_ready = false;
    bool m_busy = false;
};
