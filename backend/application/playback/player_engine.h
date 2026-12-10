#pragma once
#include "application/playback/playback_order_service.h"
#include "application/playback/queue_service.h"
#include "domain/playback/playback_types.h"
#include "domain/playback/source_resolver.h"
#include <QSet>
#include <QTimer>
#include <optional>
namespace nekotune {
/// Coordinates persisted queue selection and playback; storage and decoding stay in adapters.
class PlayerEngine final : public QObject {
    Q_OBJECT
  public:
    PlayerEngine(IPlaybackBackend &backend, QueueService &queue,
                 std::unique_ptr<IShuffleStrategy> strategy = std::make_unique<ShuffleBagStrategy>(),
                 PlaybackMode mode = PlaybackMode::Sequential,
                 PlaybackOrderService::ModeSaver saveMode = {}, double playbackRate = 1.0,
                 std::function<bool(double)> saveRate = {},
                 std::optional<double> initialVolume = std::nullopt,
                 std::function<bool(double)> saveVolume = {},
                 int volumeSaveDelayMs = 250);
    ~PlayerEngine() override;
    /// Persist a mode before making it authoritative for navigation or UI state.
    /// The injected mode saver may reject the change without consuming shuffle history.
    /// No change notification is emitted when the requested mode is already active.
    Result<void> setPlaybackMode(PlaybackMode mode);
    void setShuffleStrategy(std::unique_ptr<IShuffleStrategy> strategy);
    PlaybackSnapshot snapshot() const;
    QUrl loadedSource() const { return m_backend.source(); }
    /// Resume a loaded source or load the selected persisted occurrence.
    /// A nonempty unselected queue first persists selection of its first item.
    /// An empty queue fails instead of reviving the last cleared decoder source.
    Result<void> play();
    Result<void> toggle();
    Result<void> pause();
    /// Stop decoding while retaining the selected queue item and loaded source.
    /// Later play() may restart that source; clear() also removes queue/source state.
    /// Stopping does not rewrite the durable collection membership.
    Result<void> stop();
    /// Explicit navigation is distinguished from natural end-of-track completion.
    /// Repeat-one therefore does not prevent moving to another occurrence here.
    /// The proposed selection consumes history only after queue persistence succeeds.
    Result<void> next(bool preserveState = false);
    Result<void> previous(bool preserveState = false);
    /// @param position Nonnegative media position in milliseconds.
    /// Negative input is rejected; upper-range handling belongs to the playback adapter.
    /// Successful dispatch does not imply that the decoder has reached the requested position.
    /// Position notifications provide the authoritative result to the frontend.
    Result<void> seek(qint64 position);
    /// Stale occurrences and out-of-range absolute targets are successful no-ops.
    Result<void> seekTrack(qint64 value, bool relative, std::optional<int> queueId = {});
    /// @param volume Finite normalized value in [0, 1], including zero for mute.
    /// NaN and infinities are rejected before reaching the decoder.
    /// The notification contains the adapter's resulting value rather than an assumed input echo.
    Result<void> setVolume(double volume);
    Result<void> setPlaybackRate(double rate);
    /// The argument is a queue occurrence ID, not a library song ID.
    /// Selecting it reloads the source and resets navigation history.
    /// Use collection playback when starting from a library/playlist row.
    /// That path first validates and replaces the whole visible sequence.
    Result<void> playItem(int id);
    Result<void> removeItem(int id);
    Result<void> clear();
    /// @param queue Complete candidate sequence and selected index.
    /// @param play Start the selected source after the queue commits; otherwise only load it.
    /// The candidate is persisted before stopping the old source or resetting navigation.
    /// Use applyCommittedQueue when another application transaction already saved the candidate.
    Result<void> replaceQueue(PlayerQueue queue, bool play = true);
    /// Adopts a queue already saved by a collection transaction; never persists it again.
    /// currentChanged controls source reload, and resume preserves the previous play state.
    void applyCommittedQueue(PlayerQueue queue, bool currentChanged, bool resume, bool resetOrder = false);
    void metadataUpdated(const SongMetadata &metadata);
    void metadataBatchUpdated(const QVector<SongMetadata> &metadata);
    /// Loading counts as intended playback for toggle and deletion-continuation decisions.
    /// This predicate describes user intent while decoding prepares the source.
    /// It must not be substituted for the adapter's actual decoded-audio state.
    bool playing() const { return m_state == PlayerState::Playing || m_state == PlayerState::Loading; }
    void shutdown();
    void setSourceResolver(ISourceResolver *resolver) { m_sourceResolver = resolver; }
    void sourceUnavailable(const QString &provider);
    void sourcesReloading(const QStringList &extensionIds, bool active);
    void setCrossfadeSeconds(double seconds);
    void cancelPendingMetadataRefresh() { m_metadataTimer.stop(); }
  signals:
    void stateChanged(nekotune::PlayerState state);
    void positionChanged(qint64 position, qint64 duration);
    void seeked(qint64 position, int queueId);
    void capabilitiesChanged();
    void durationChanged(qint64 duration);
    void volumeChanged(double volume);
    void playbackRateChanged(double rate);
    void trackChanged();
    void songStarted(int songId);
    void listeningStarted(const nekotune::QueueItem &item);
    void listeningFinished(const QString &reason);
    void seekRequested();
    void playbackModeChanged(nekotune::PlaybackMode mode);
    void lyricsNeeded(bool metadataReady);
    void errorOccurred(const QString &message);

  private:
    Result<void> advance(PlaybackAdvance reason, bool preserveState = false);
    void refreshCapabilities();
    void refreshPreload();
    void invalidatePreload();
    void startPreloaded(quint64 token);
    void releaseResolved(const QUrl &source);
    void loadCurrent(bool play, bool resetPlayCount = true, PlayerState idleState = PlayerState::Paused);
    void clearSource();
    void setState(PlayerState state);
    void flushVolumeSave();
    IPlaybackBackend &m_backend;
    QueueService &m_queue;
    PlaybackOrderService m_order;
    bool m_navigating = false;
    bool m_decoderReady = false;
    bool m_shuttingDown = false;
    double m_crossfadeSeconds = 0;
    quint64 m_preloadToken = 0;
    QString m_preloadKey;
    QString m_failedPreloadKey;
    QUrl m_preloadSource;
    std::optional<PlaybackOrderService::Selection> m_preloadSelection;
    QSet<QUrl> m_leasedSources;
    QTimer m_metadataTimer;
    AudioMetadata m_metadata;
    PlayerState m_state = PlayerState::Stopped;
    bool m_metadataReady = false;
    ISourceResolver *m_sourceResolver = nullptr;
    QUrl m_resolvedSource;
    quint64 m_sourceGeneration = 0;
    bool m_resolving = false;
    bool m_playIntent = false;
    bool m_playCounted = false;
    bool m_waitingForReload = false;
    PlayerState m_idleState = PlayerState::Paused;
    QSet<QString> m_reloadingExtensions;
    PlaybackCapabilities m_capabilities;
    std::function<bool(double)> m_saveRate;
    std::function<bool(double)> m_saveVolume;
    QTimer m_volumeSaveTimer;
    std::optional<double> m_pendingVolumeSave;
};
} // namespace nekotune
