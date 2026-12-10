#pragma once

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <cstdint>
#include <random>
#include <vector>

class WallpaperContext;

struct MergedLyricLine {
    qint64 timeMs = 0;
    qint64 durationMs = 0;
    QString primaryText;
    QString secondaryText;
    QVariantList words;
};

class FlyingLyricListModel final : public QAbstractListModel {
    Q_OBJECT
  public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        TextRole,
        SecondaryTextRole,
        WordsRole,
        HasWordsRole,
        TimeMsRole,
        DurationMsRole,
        XRole,
        YRole,
        OpacityRole,
        ScaleRole,
        RotationRole,
        IsActiveRole,
        StateRole,
    };

    enum class Phase {
        Entering,
        Active,
        Drifting,
    };

    struct Item {
        quint64 id = 0;
        int lineIndex = -1;
        qint64 timeMs = 0;
        qint64 durationMs = 0;
        QString text;
        QString secondaryText;
        QVariantList words;
        Phase phase = Phase::Entering;

        double startX = 0.0;
        double startY = 0.0;
        double targetX = 0.0;
        double targetY = 0.0;
        double x = 0.0;
        double y = 0.0;

        double startRotation = 0.0;
        double rotation = 0.0;
        double angularVelocity = 0.0;

        double vx = 0.0;
        double vy = 0.0;

        double opacity = 0.0;
        double driftStartOpacity = 1.0;
        double scale = 1.0;
        double driftStartScale = 1.0;

        double phaseAge = 0.0;
        double enterDuration = 0.65;
        double driftDuration = 4.2;

        double hoverFreqX = 0.9;
        double hoverFreqY = 0.7;
        double hoverPhaseX = 0.0;
        double hoverPhaseY = 0.0;
    };

    explicit FlyingLyricListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    const std::vector<Item> &items() const { return m_items; }
    std::vector<Item> &items() { return m_items; }

    void appendItem(Item item);
    void removeItemAt(int row);
    void clearAll();
    void notifyAllGeometryChanged();
    void notifyRowStateChanged(int row);

  private:
    std::vector<Item> m_items;
};

class AmbientParticleListModel final : public QAbstractListModel {
    Q_OBJECT
  public:
    enum Role {
        XRole = Qt::UserRole + 1,
        YRole,
        SizeRole,
        OpacityRole,
        TintMixRole,
    };

    struct Particle {
        double nx = 0.5;
        double ny = 0.5;
        double baseSize = 28.0;
        double speedY = -0.02;
        double swayAmp = 0.015;
        double swayFreq = 0.6;
        double phase = 0.0;
        double baseOpacity = 0.22;
        double tintMix = 0.5;

        double x = 0.0;
        double y = 0.0;
        double size = 28.0;
        double opacity = 0.0;
    };

    explicit AmbientParticleListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setParticles(std::vector<Particle> particles);
    std::vector<Particle> &particles() { return m_particles; }
    const std::vector<Particle> &particles() const { return m_particles; }
    void notifyAllUpdated();

  private:
    std::vector<Particle> m_particles;
};

// Lightweight C++ state controller driving the "flying" wallpaper style:
// - Consumes WallpaperContext (or standalone properties for unit tests)
// - Merges same-timestamp bilingual LRC/KRC lines
// - Runs flying/drifting lyric physics (capped at <= 12 concurrent items)
// - Drives 14 low-cost ambient particles
// - Uses a single C++ timer locked to updateHz (default 30 Hz) and stops the
//   timer completely (0 FPS sleep) once paused/stopped and all fadeouts settle.
class FlyingLyricsController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractListModel *lyricsModel READ lyricsModel CONSTANT)
    Q_PROPERTY(QAbstractListModel *particlesModel READ particlesModel CONSTANT)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY stateChanged)
    Q_PROPERTY(double viewportWidth READ viewportWidth WRITE setViewportWidth NOTIFY viewportChanged)
    Q_PROPERTY(double viewportHeight READ viewportHeight WRITE setViewportHeight NOTIFY viewportChanged)
    Q_PROPERTY(QString songIdentity READ songIdentity NOTIFY trackChanged)
    Q_PROPERTY(int activeIndex READ activeIndex NOTIFY activeIndexChanged)
    Q_PROPERTY(double shownPosition READ shownPosition NOTIFY shownPositionChanged)
    Q_PROPERTY(int mergedLineCount READ mergedLineCount NOTIFY lyricsDataChanged)
    Q_PROPERTY(int visibleLyricCount READ visibleLyricCount NOTIFY metricsChanged)
    Q_PROPERTY(int driftingCount READ driftingCount NOTIFY metricsChanged)
    Q_PROPERTY(int particleCount READ particleCount CONSTANT)
    Q_PROPERTY(bool timerRunning READ timerRunning NOTIFY runningStateChanged)
    Q_PROPERTY(bool sleeping READ sleeping NOTIFY runningStateChanged)
    Q_PROPERTY(int updateIntervalMs READ updateIntervalMs NOTIFY stateChanged)
    Q_PROPERTY(double trackTransition READ trackTransition NOTIFY transitionChanged)
    Q_PROPERTY(bool hasSyncedLyrics READ hasSyncedLyrics NOTIFY lyricsDataChanged)
    Q_PROPERTY(QString nextLineText READ nextLineText NOTIFY activeIndexChanged)
    Q_PROPERTY(QString unsyncedPreview READ unsyncedPreview NOTIFY lyricsDataChanged)
    Q_PROPERTY(QString lyricsState READ lyricsState NOTIFY lyricsDataChanged)

  public:
    static constexpr int kMaxVisibleLyrics = 12;
    static constexpr int kParticleCount = 14;
    static constexpr qint64 kBilingualMergeToleranceMs = 20;

    explicit FlyingLyricsController(QObject *parent = nullptr);
    ~FlyingLyricsController() override;

    void bindContext(WallpaperContext *context);

    QAbstractListModel *lyricsModel() { return &m_lyricsModel; }
    QAbstractListModel *particlesModel() { return &m_particlesModel; }

    bool active() const { return m_active; }
    void setActive(bool active);

    bool reducedMotion() const { return m_reducedMotion; }
    void setReducedMotion(bool reducedMotion);

    double viewportWidth() const { return m_viewportWidth; }
    void setViewportWidth(double width);

    double viewportHeight() const { return m_viewportHeight; }
    void setViewportHeight(double height);

    QString songIdentity() const { return m_songIdentity; }
    int activeIndex() const { return m_activeIndex; }
    double shownPosition() const { return m_shownPositionMs; }
    int mergedLineCount() const { return static_cast<int>(m_mergedLines.size()); }
    int visibleLyricCount() const { return m_lyricsModel.rowCount(); }
    int driftingCount() const;
    int particleCount() const { return kParticleCount; }
    bool timerRunning() const { return m_timer.isActive(); }
    bool sleeping() const { return !m_timer.isActive(); }
    int updateIntervalMs() const { return m_updateHz == 60 ? 16 : 33; }
    double trackTransition() const { return m_trackTransition; }
    bool hasSyncedLyrics() const { return !m_mergedLines.empty(); }
    QString nextLineText() const;
    QString unsyncedPreview() const { return m_unsyncedPreview; }
    QString lyricsState() const { return m_lyricsState; }

    // Direct inputs (used by WallpaperContext bindings and standalone tests).
    void setSong(const QVariantMap &song);
    void setLyrics(const QVariantMap &lyrics);
    void setPosition(double positionMs);
    void setPlaybackRate(double rate);
    void setPlaying(bool playing);
    void setUpdating(bool updating);
    void setPreferences(const QVariantMap &preferences);
    void seedRandom(uint32_t seed);

    Q_INVOKABLE QVariantMap mergedLineAt(int index) const;
    Q_INVOKABLE void stepForTesting(double dtSeconds);

    static std::vector<MergedLyricLine> mergeLyricLines(const QVariantList &rawLines);

  signals:
    void activeChanged();
    void stateChanged();
    void viewportChanged();
    void trackChanged();
    void lyricsDataChanged();
    void activeIndexChanged();
    void shownPositionChanged();
    void metricsChanged();
    void runningStateChanged();
    void transitionChanged();

  private:
    void syncFromContext();
    void onTick();
    void advanceSimulation(double dtSeconds, bool advancePlaybackClock);
    void updateActiveLine(double positionMs);
    void spawnActiveLyric(int lineIndex);
    void convertActiveToDrifting();
    void clearLyricsVisuals();
    void initParticles();
    void updateParticlePositions(double dtSeconds, bool animate);
    void updateTimerState();
    bool hasDriftingLyrics() const;
    bool hasEnteringLyric() const;
    int findLineIndex(double positionMs) const;
    double interpolatedPositionMs() const;
    void updateShownPosition(double positionMs);
    QVariantList buildDisplayWords(int lineIndex) const;

    QPointer<WallpaperContext> m_context;
    FlyingLyricListModel m_lyricsModel;
    AmbientParticleListModel m_particlesModel;

    std::vector<MergedLyricLine> m_mergedLines;
    QString m_songIdentity;
    QString m_lyricsTrackId;
    QString m_lyricsState;
    QString m_unsyncedPreview;
    QVariantList m_lastRawLines;

    double m_anchorPositionMs = 0.0;
    double m_virtualElapsedMs = 0.0;
    double m_shownPositionMs = 0.0;
    double m_playbackRate = 1.0;
    double m_viewportWidth = 1280.0;
    double m_viewportHeight = 720.0;
    double m_intensity = 0.35;
    double m_trackTransition = 1.0;
    double m_particleAge = 0.0;

    int m_updateHz = 30;
    int m_activeIndex = -1;
    quint64 m_nextItemId = 1;

    bool m_active = false;
    bool m_playing = false;
    bool m_updating = false;
    bool m_lyricsEnabled = true;
    bool m_reducedMotion = false;
    bool m_hasFrameAnchor = false;
    bool m_hasPositionClock = false;

    QTimer m_timer;
    QElapsedTimer m_frameClock;
    QElapsedTimer m_positionClock;
    std::mt19937 m_rng;
};
