#include "application/playback/player_engine.h"
#include <QFileInfo>
#include "domain/playback/transition_policy.h"
#include <QPointer>
#include <algorithm>
#include <cmath>
#include <limits>
namespace nekotune {
PlayerEngine::PlayerEngine(IPlaybackBackend &backend, QueueService &queue,
                           std::unique_ptr<IShuffleStrategy> strategy, PlaybackMode mode,
                           PlaybackOrderService::ModeSaver saveMode, double playbackRate,
                           std::function<bool(double)> saveRate,
                           std::optional<double> initialVolume,
                           std::function<bool(double)> saveVolume,
                           int volumeSaveDelayMs)
    : m_backend(backend), m_queue(queue), m_order(std::move(strategy), mode, std::move(saveMode)),
      m_saveRate(std::move(saveRate)), m_saveVolume(std::move(saveVolume)) {
    m_backend.setPlaybackRate(std::isfinite(playbackRate) && playbackRate >= .5 && playbackRate <= 2.0
                                 && m_backend.supportsPlaybackRate() ? playbackRate : 1.0);
    if (initialVolume) {
        const double volume =
            std::isfinite(*initialVolume) && *initialVolume >= 0.0 && *initialVolume <= 1.0
                ? *initialVolume
                : 0.8;
        m_backend.setVolume(volume);
    }
    m_volumeSaveTimer.setSingleShot(true);
    m_volumeSaveTimer.setInterval(std::max(0, volumeSaveDelayMs));
    connect(&m_volumeSaveTimer, &QTimer::timeout, this, &PlayerEngine::flushVolumeSave);
    m_order.reset(queue.queue());
    connect(&queue, &QueueService::changed, this, [this] {
        if (!m_navigating) {
            m_order.syncQueue(m_queue.queue());
            invalidatePreload();
            m_failedPreloadKey.clear();
            refreshPreload();
        }
        refreshCapabilities();
    });
    connect(this, &PlayerEngine::trackChanged, this, &PlayerEngine::refreshCapabilities);
    connect(&backend, &IPlaybackBackend::seekableChanged, this, &PlayerEngine::refreshCapabilities);
    connect(&backend, &IPlaybackBackend::seeked, this, [this](qint64 position) {
        const auto &queue = m_queue.queue();
        if (queue.currentIndex() >= 0)
            emit seeked(position, queue.at(queue.currentIndex()).id);
        refreshPreload();
    });
    connect(&backend, &IPlaybackBackend::stateChanged, this, &PlayerEngine::setState);
    connect(&backend, &IPlaybackBackend::audioOutputAvailabilityChanged, this, [this](bool available) {
        if (!available) {
            invalidatePreload();
            m_failedPreloadKey.clear();
            const bool intended = playing() || m_playIntent;
            m_playIntent = false;
            if (intended)
                pause();
        }
        refreshCapabilities();
    });
    connect(&backend, &IPlaybackBackend::positionChanged, this,
            [this](qint64 position) { emit positionChanged(position, snapshot().duration); });
    connect(&backend, &IPlaybackBackend::durationChanged, this, [this](qint64) {
        emit durationChanged(snapshot().duration);
        refreshCapabilities();
        m_metadataTimer.start();
    });
    connect(&backend, &IPlaybackBackend::metadataChanged, this, [this] {
        m_decoderReady = true;
        m_metadataTimer.start();
        refreshPreload();
    });
    connect(&backend, &IPlaybackBackend::nextReady, this, [this](quint64 token) {
        if (m_preloadSelection && token == m_preloadToken) m_backend.authorizeTransition(token);
    });
    connect(&backend, &IPlaybackBackend::nextFailed, this, [this](quint64 token, const QString &) {
        if (!m_preloadSelection || token != m_preloadToken) return;
        m_failedPreloadKey = m_preloadKey;
        invalidatePreload();
    });
    connect(&backend, &IPlaybackBackend::nextTrackStarted, this, &PlayerEngine::startPreloaded);
    connect(&backend, &IPlaybackBackend::sourceReleased, this, &PlayerEngine::releaseResolved);
    connect(&backend, &IPlaybackBackend::backendChanged, this, [this] {
        if (!m_backend.backendCapabilities().gapless) invalidatePreload();
        emit playbackRateChanged(m_backend.playbackRate());
        refreshCapabilities();
    });
    connect(&backend, &IPlaybackBackend::ended, this, [this] {
        emit listeningFinished("ended");
        auto result = advance(PlaybackAdvance::Ended);
        if (!result)
            emit errorOccurred(result.error().message);
    });
    connect(&backend, &IPlaybackBackend::failed, this, [this](const QString &message) {
        emit listeningFinished("error");
        invalidatePreload(); m_decoderReady = false; m_metadataTimer.stop();
        const auto &current = m_queue.queue();
        if (current.currentIndex() >= 0 && current.at(current.currentIndex()).metadata.isRemote()) {
            ++m_sourceGeneration;
            m_resolving = false;
            m_playIntent = false;
            m_backend.setSource({});
            releaseResolved(m_resolvedSource);
            m_resolvedSource = QUrl{};
            setState(PlayerState::Error);
            emit errorOccurred(message);
            return;
        }
        setState(PlayerState::Error);
        m_backend.setSource({});
        auto next = m_queue.queue();
        if (next.currentIndex() >= 0)
            next.removeAt(next.currentIndex());
        auto result = m_queue.commit(next);
        clearSource();
        setState(PlayerState::Error);
        emit errorOccurred(result ? message : message + QStringLiteral("; ") + result.error().message);
    });
    m_metadataTimer.setSingleShot(true);
    // Qt reports duration and tags separately; coalesce them before the online lyric lookup.
    m_metadataTimer.setInterval(100);
    connect(&m_metadataTimer, &QTimer::timeout, this, [this] {
        if (m_backend.source().isEmpty() || m_metadataReady)
            return;
        m_metadata = m_backend.metadata();
        m_metadataReady = true;
        emit trackChanged();
        emit lyricsNeeded(true);
    });
    refreshCapabilities();
}
void PlayerEngine::releaseResolved(const QUrl &source) {
    if (m_leasedSources.remove(source) && m_sourceResolver) m_sourceResolver->release(source);
}
void PlayerEngine::invalidatePreload() {
    ++m_preloadToken;
    const bool pending = m_preloadSelection.has_value();
    m_preloadSelection.reset();
    m_preloadKey.clear(); m_preloadSource = QUrl{};
    if (pending) m_backend.cancelPreload();
}
void PlayerEngine::setCrossfadeSeconds(double seconds) {
    if (m_crossfadeSeconds == seconds) return;
    m_crossfadeSeconds = seconds;
    m_failedPreloadKey.clear();
    refreshPreload();
}
void PlayerEngine::refreshPreload() {
    if (m_navigating || m_shuttingDown) return;
    const auto &queue = m_queue.queue();
    if (!m_backend.backendCapabilities().gapless || !m_decoderReady ||
        m_resolving || queue.currentIndex() < 0 || m_backend.source().isEmpty()) return;
    auto selection = m_order.propose(queue, PlaybackAdvance::Ended);
    const int index = queue.indexById(selection.queueId);
    if (index < 0) { invalidatePreload(); m_backend.finishAfterCurrent(); return; }
    const auto item = queue.at(index);
    const auto &current = queue.at(queue.currentIndex());
    auto strategy = transitionStrategyFor(current.metadata, item.metadata, m_order.mode(), item.playNext, m_crossfadeSeconds);
    if (!m_backend.backendCapabilities().crossfade) strategy = TransitionStrategy::Gapless;
    QString topology;
    for (int i = 0; i < queue.size(); ++i) topology += QString::number(queue.at(i).id) + ':' + QString::number(queue.at(i).playNext) + ';';
    const QString key = topology + '/' + QString::number(current.id) + '/' + QString::number(item.id) + '/' + item.path + '/' +
        item.metadata.providerId + '/' + item.metadata.providerTrackId + '/' + QString::number(int(m_order.mode())) +
        '/' + QString::number(int(strategy)) + '/' + QString::number(m_crossfadeSeconds);
    if (key == m_preloadKey || key == m_failedPreloadKey) return;
    invalidatePreload();
    if (!m_playIntent) return;
    const auto token = m_preloadToken;
    m_preloadKey = key; m_preloadSelection = std::move(selection);
    auto prepared = [this, token, strategy](const QUrl &url) {
        m_preloadSource = url;
        m_backend.preloadNext({url, token, strategy, m_crossfadeSeconds});
    };
    if (item.metadata.providerId.isEmpty() || QFileInfo(item.path).isFile()) {
        prepared(QUrl::fromLocalFile(item.path));
        return;
    }
    if (!m_sourceResolver || m_reloadingExtensions.contains(item.metadata.providerId.section('/', 0, 0))) {
        m_failedPreloadKey = key; invalidatePreload(); return;
    }
    QPointer<PlayerEngine> guard(this);
    auto *resolver = m_sourceResolver;
    resolver->resolve(item.metadata, [guard, resolver, token, strategy](Result<QUrl> result) {
        if (!guard || guard->m_shuttingDown || token != guard->m_preloadToken || !guard->m_preloadSelection) {
            if (result) resolver->release(result.value());
            return;
        }
        if (!result) {
            guard->m_failedPreloadKey = guard->m_preloadKey; guard->invalidatePreload(); return;
        }
        guard->m_preloadSource = result.value(); guard->m_leasedSources.insert(result.value());
        guard->m_backend.preloadNext({result.value(), token, strategy, guard->m_crossfadeSeconds});
    });
}
void PlayerEngine::startPreloaded(quint64 token) {
    if (m_shuttingDown) return;
    emit listeningFinished("ended");
    if (!m_preloadSelection || token != m_preloadToken) {
        m_backend.stop();
        loadCurrent(m_playIntent, false);
        return;
    }
    auto candidate = m_queue.queue();
    const int index = candidate.indexById(m_preloadSelection->queueId);
    if (index < 0) { invalidatePreload(); m_backend.stop(); return; }
    candidate.setCurrentIndex(index);
    m_navigating = true;
    auto saved = m_queue.commit(std::move(candidate));
    m_navigating = false;
    if (!saved) {
        invalidatePreload(); m_backend.stop(); m_backend.setSource({});
        m_playIntent = false; setState(PlayerState::Error);
        emit errorOccurred(saved.error().message); return;
    }
    m_order.confirm(std::move(*m_preloadSelection));
    m_resolvedSource = m_preloadSource;
    m_preloadSelection.reset(); m_preloadSource = QUrl{}; m_preloadKey.clear(); m_failedPreloadKey.clear();
    ++m_sourceGeneration;
    m_metadataTimer.stop(); m_metadata = m_backend.metadata(); m_metadataReady = true;
    m_playCounted = false; m_decoderReady = true;
    emit trackChanged(); emit lyricsNeeded(true);
    setState(PlayerState::Playing);
    refreshCapabilities(); refreshPreload();
}
void PlayerEngine::refreshCapabilities() {
    const auto &queue = m_queue.queue();
    const bool selected = queue.currentIndex() >= 0;
    const int current = selected ? queue.at(queue.currentIndex()).id : 0;
    PlaybackCapabilities next;
    next.canPlay = !queue.isEmpty() && m_backend.audioOutputAvailable();
    next.canPause = selected && m_state != PlayerState::Error;
    next.canSeek = selected && !m_resolving && !m_backend.source().isEmpty() && m_backend.seekable() &&
                   queue.at(queue.currentIndex()).metadata.durationMs > 0;
    // Capability observation must not consume shuffle proposals or playback history.
    const int forward = m_order.propose(queue, PlaybackAdvance::Next).queueId;
    const int backward = m_order.propose(queue, PlaybackAdvance::Previous).queueId;
    next.canGoNext = forward != 0 && (forward != current || m_order.allowsRepeatedAdvance());
    next.canGoPrevious = backward != 0 &&
        (backward != current || (m_order.allowsRepeatedAdvance() && m_order.hasPreviousHistory()));
    if (next == m_capabilities)
        return;
    m_capabilities = next;
    emit capabilitiesChanged();
}
// Merge decoder tags with user-controlled library fields for display.
// The queue occurrence supplies audio identity and the chosen path.
// Custom title and artist take precedence when they are available.
// The original source name is preferable to a numbered managed path.
// This merge does not write decoder tags back into the library.
PlaybackSnapshot PlayerEngine::snapshot() const {
    PlaybackSnapshot result{
        m_state, m_backend.position(), 0, m_backend.volume(), {}, m_metadata};
    result.playbackMode = m_order.mode();
    result.capabilities = m_capabilities;
    result.playbackRate = m_backend.playbackRate();
    result.playbackRateSupported = m_backend.supportsPlaybackRate();
    const auto &queue = m_queue.queue();
    if (queue.currentIndex() < 0)
        return result;
    result.song = queue.at(queue.currentIndex());
    const auto &song = *result.song;
    result.duration = song.metadata.durationMs;
    if (!song.metadata.customTitle.isEmpty())
        result.metadata.title = song.metadata.customTitle;
    if (result.metadata.title.isEmpty())
        result.metadata.title = song.metadata.sourceName.isEmpty() ? QFileInfo(song.path).completeBaseName() : song.metadata.sourceName;
    if (!song.metadata.artist.isEmpty())
        result.metadata.artist = song.metadata.artist;
    if (!song.metadata.album.isEmpty())
        result.metadata.album = song.metadata.album;
    return result;
}
void PlayerEngine::setState(PlayerState state) {
    if (state == PlayerState::Loading && !m_playIntent)
        state = m_idleState;
    if (state == PlayerState::Playing && !m_playCounted && !m_backend.source().isEmpty() &&
        m_backend.audioOutputAvailable()) {
        const auto &queue = m_queue.queue();
        if (queue.currentIndex() >= 0) {
            m_playCounted = true;
            emit listeningStarted(queue.at(queue.currentIndex()));
            emit songStarted(queue.at(queue.currentIndex()).metadata.id);
            emit trackChanged();
        }
    }
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged(state);
    refreshCapabilities();
}
void PlayerEngine::loadCurrent(bool play, bool resetPlayCount, PlayerState idleState) {
    if (resetPlayCount) emit listeningFinished("replaced");
    m_idleState = idleState;
    if (resetPlayCount)
        m_playCounted = false;
    play = play && m_backend.audioOutputAvailable();
    invalidatePreload();
    m_failedPreloadKey.clear();
    m_decoderReady = false;
    const auto generation = ++m_sourceGeneration;
    m_resolving = false;
    m_waitingForReload = false;
    m_playIntent = play;
    if (!m_backend.backendCapabilities().gapless)
        releaseResolved(m_resolvedSource);
    m_resolvedSource = QUrl{};
    const auto &queue = m_queue.queue();
    if (queue.currentIndex() < 0) {
        clearSource();
        return;
    }
    m_metadataTimer.stop();
    m_metadata = {};
    m_metadataReady = false;
    // Local lyrics can load before decoder tags arrive; online matching waits for the timer.
    emit lyricsNeeded(false);
    const auto &item = queue.at(queue.currentIndex());
    if (!item.metadata.providerId.isEmpty() && !QFileInfo(item.path).isFile()) {
        m_backend.setSource({});
        m_resolving = true;
        setState(play ? PlayerState::Loading : m_idleState);
        emit trackChanged();
        if (m_reloadingExtensions.contains(item.metadata.providerId.section('/', 0, 0))) {
            m_resolving = false;
            m_waitingForReload = true;
            return;
        }
        if (!m_sourceResolver) {
            m_resolving = false;
            setState(PlayerState::Error);
            emit errorOccurred("Music source resolver unavailable");
            return;
        }
        QPointer<PlayerEngine> guard(this);
        auto *resolver = m_sourceResolver;
        resolver->resolve(item.metadata, [guard, generation, resolver](Result<QUrl> result) {
            if (!guard || generation != guard->m_sourceGeneration) {
                if (result)
                    resolver->release(result.value());
                return;
            }
            guard->m_resolving = false;
            if (!result) {
                guard->m_playIntent = false;
                guard->setState(PlayerState::Error);
                emit guard->errorOccurred(result.error().message);
                return;
            }
            guard->m_resolvedSource = result.value();
            guard->m_leasedSources.insert(result.value());
            guard->m_backend.setSource(result.value());
            if (guard->m_playIntent && guard->m_backend.audioOutputAvailable())
                guard->m_backend.play();
            else
                guard->setState(guard->m_idleState);
        });
        return;
    }
    m_backend.setSource(QUrl::fromLocalFile(queue.at(queue.currentIndex()).path));
    emit trackChanged();
    if (play)
        m_backend.play();
    else
        setState(m_idleState);
}
void PlayerEngine::clearSource() {
    emit listeningFinished("stopped");
    invalidatePreload();
    m_decoderReady = false;
    m_playCounted = false;
    ++m_sourceGeneration;
    m_resolving = false;
    m_waitingForReload = false;
    m_playIntent = false;
    if (!m_backend.backendCapabilities().gapless)
        releaseResolved(m_resolvedSource);
    m_resolvedSource = QUrl{};
    m_metadataTimer.stop();
    m_backend.stop();
    // stop() alone leaves the old source loaded, allowing play() to revive a removed track.
    m_backend.setSource({});
    m_metadata = {};
    m_metadataReady = false;
    setState(PlayerState::Stopped);
    emit trackChanged();
    emit lyricsNeeded(false);
}
// Restart/resume depends on both queue selection and decoder source.
// A restored queue can have selection without a loaded media source.
// An unselected nonempty queue chooses its first item durably first.
// An already loaded source resumes through the playback adapter.
// An empty queue fails instead of reviving the last cleared source.
Result<void> PlayerEngine::play() {
    if (!m_backend.audioOutputAvailable())
        return failure("audio_output_device_unavailable", ErrorCode::Unavailable);
    if (m_resolving || m_waitingForReload) {
        m_playIntent = true;
        setState(PlayerState::Loading);
        return {};
    }
    auto queue = m_queue.queue();
    if (queue.isEmpty())
        return failure(QStringLiteral("No song loaded"));
    m_playIntent = true;
    if (queue.currentIndex() < 0) {
        queue.setCurrentIndex(0);
        return replaceQueue(queue);
    }
    if (m_backend.source().isEmpty())
        loadCurrent(true);
    else
        m_backend.play();
    refreshPreload();
    return {};
}
Result<void> PlayerEngine::toggle() { return playing() ? pause() : play(); }
Result<void> PlayerEngine::pause() {
    m_playIntent = false;
    m_idleState = PlayerState::Paused;
    if (m_resolving || m_waitingForReload) {
        setState(PlayerState::Paused);
        return {};
    }
    m_backend.pause();
    return {};
}
Result<void> PlayerEngine::stop() {
    emit listeningFinished("stopped");
    invalidatePreload();
    m_playIntent = false;
    m_idleState = PlayerState::Stopped;
    m_playCounted = false;
    const auto &current = m_queue.queue();
    if (m_resolving ||
        current.currentIndex() >= 0 && current.at(current.currentIndex()).metadata.isRemote()) {
        clearSource();
        return {};
    }
    m_backend.stop();
    return {};
}
Result<void> PlayerEngine::setPlaybackMode(PlaybackMode mode) {
    const auto previous = m_order.mode();
    auto result = m_order.setMode(mode, m_queue.queue());
    if (result && previous != mode) {
        invalidatePreload();
        m_failedPreloadKey.clear();
        refreshCapabilities();
        emit playbackModeChanged(mode);
        refreshPreload();
    }
    return result;
}
void PlayerEngine::setShuffleStrategy(std::unique_ptr<IShuffleStrategy> strategy) {
    if (m_shuttingDown) return;
    invalidatePreload();
    m_failedPreloadKey.clear();
    m_order.setShuffleStrategy(std::move(strategy), m_queue.queue());
    refreshCapabilities();
    refreshPreload();
}
void PlayerEngine::sourceUnavailable(const QString &provider) {
    if (m_preloadSelection) {
        const int index = m_queue.queue().indexById(m_preloadSelection->queueId);
        if (index >= 0 && m_queue.queue().at(index).metadata.providerId == provider) invalidatePreload();
    }
    const auto &current = m_queue.queue();
    if (current.currentIndex() < 0 || current.at(current.currentIndex()).metadata.providerId != provider)
        return;
    if (m_waitingForReload || (!m_resolving && m_backend.source().isEmpty()))
        return;
    emit listeningFinished("error");
    clearSource();
    setState(PlayerState::Error);
    emit errorOccurred("Music source unavailable: " + provider);
}
void PlayerEngine::sourcesReloading(const QStringList &extensionIds, bool active) {
    if (active) invalidatePreload();
    for (const auto &id : extensionIds) {
        if (active)
            m_reloadingExtensions.insert(id);
        else
            m_reloadingExtensions.remove(id);
    }
    const auto &queue = m_queue.queue();
    if (queue.currentIndex() < 0)
        return;
    const auto &song = queue.at(queue.currentIndex()).metadata;
    if (!song.isRemote() || !extensionIds.contains(song.providerId.section('/', 0, 0)))
        return;
    if (active && (m_resolving || !m_backend.source().isEmpty())) {
        loadCurrent(playing(), false);
    } else if (!active && m_waitingForReload &&
             !m_reloadingExtensions.contains(song.providerId.section('/', 0, 0))) {
        loadCurrent(m_playIntent, false);
    }
}
Result<void> PlayerEngine::next(bool preserveState) { return advance(PlaybackAdvance::Next, preserveState); }
Result<void> PlayerEngine::previous(bool preserveState) { return advance(PlaybackAdvance::Previous, preserveState); }
Result<void> PlayerEngine::advance(PlaybackAdvance reason, bool preserveState) {
    const auto previousState = m_state;
    const bool resume = !preserveState || playing();
    auto queue = m_queue.queue();
    if (queue.isEmpty())
        return reason == PlaybackAdvance::Ended ? Result<void>{} : failure(QStringLiteral("Queue is empty"));
    auto selection = reason != PlaybackAdvance::Previous && m_order.mode() == PlaybackMode::Shuffle && m_preloadSelection
                         ? m_preloadSelection->clone() : m_order.propose(queue, reason);
    if (!selection.queueId)
        return stop();
    const int index = queue.indexById(selection.queueId);
    if (index < 0)
        return failure(QStringLiteral("Playback order selected an unavailable queue item"));
    queue.setCurrentIndex(index);
    // Queue notifications must not interpret this pending navigation as an external selection.
    m_navigating = true;
    auto saved = m_queue.commit(std::move(queue));
    m_navigating = false;
    if (!saved)
        return saved;
    // Only a durable selection may consume the shuffle proposal and its playback history.
    m_order.confirm(std::move(selection));
    invalidatePreload();
    emit listeningFinished(reason == PlaybackAdvance::Ended ? "ended" : "skipped");
    m_backend.stop();
    loadCurrent(resume, true, preserveState && previousState == PlayerState::Stopped
                                  ? PlayerState::Stopped : PlayerState::Paused);
    if (preserveState && previousState == PlayerState::Stopped) {
        m_playIntent = false;
        setState(PlayerState::Stopped);
    }
    refreshCapabilities();
    return {};
}
Result<void> PlayerEngine::seek(qint64 position) {
    if (position < 0)
        return failure(QStringLiteral("Position must be greater than or equal to 0"));
    invalidatePreload();
    m_failedPreloadKey.clear();
    emit seekRequested();
    m_backend.seek(position);
    return {};
}
Result<void> PlayerEngine::seekTrack(qint64 value, bool relative, std::optional<int> queueId) {
    const auto state = snapshot();
    if (!state.song || (queueId && *queueId != state.song->id) || !state.capabilities.canSeek)
        return {};
    if (!relative) {
        if (value < 0 || value > state.duration)
            return {};
        return seek(value);
    }
    // Saturate signed addition, including INT64_MIN, before checking track boundaries.
    const auto position = qMax<qint64>(0, state.position);
    const auto target = value > std::numeric_limits<qint64>::max() - position
                            ? std::numeric_limits<qint64>::max() : position + value;
    if (target > state.duration)
        return next(true);
    return seek(qMax<qint64>(0, target));
}
PlayerEngine::~PlayerEngine() {
    m_shuttingDown = true;
    flushVolumeSave();
}
void PlayerEngine::flushVolumeSave() {
    m_volumeSaveTimer.stop();
    if (!m_pendingVolumeSave)
        return;
    const double volume = *m_pendingVolumeSave;
    m_pendingVolumeSave.reset();
    if (m_saveVolume && !m_saveVolume(volume) && !m_shuttingDown)
        emit errorOccurred(QStringLiteral("Unable to save volume"));
}
Result<void> PlayerEngine::setVolume(double volume) {
    if (!std::isfinite(volume) || volume < 0 || volume > 1)
        return failure(QStringLiteral("Volume must be between 0 and 1"));
    m_backend.setVolume(volume);
    const double applied = m_backend.volume();
    if (m_saveVolume) {
        m_pendingVolumeSave = applied;
        m_volumeSaveTimer.start();
    }
    emit volumeChanged(applied);
    return {};
}
Result<void> PlayerEngine::setPlaybackRate(double rate) {
    if (!std::isfinite(rate) || rate < .5 || rate > 2.0)
        return failure(QStringLiteral("Playback rate must be between 0.5 and 2.0"));
    if (rate != 1.0 && !m_backend.supportsPlaybackRate())
        return failure(QStringLiteral("Pitch-preserving playback rate is unavailable"), ErrorCode::Unavailable);
    // Persist even an unchanged rate so reset can clear an unsupported saved preference.
    if (m_saveRate && !m_saveRate(rate))
        return failure(QStringLiteral("Unable to save playback rate"), ErrorCode::Storage);
    if (rate == m_backend.playbackRate())
        return {};
    m_backend.setPlaybackRate(rate);
    emit playbackRateChanged(m_backend.playbackRate());
    return {};
}
Result<void> PlayerEngine::playItem(int id) {
    auto queue = m_queue.queue();
    int index = queue.indexById(id);
    if (index < 0)
        return failure(QStringLiteral("Queue item not found: %1").arg(id));
    queue.setCurrentIndex(index);
    return replaceQueue(queue);
}
Result<void> PlayerEngine::replaceQueue(PlayerQueue queue, bool play) {
    // Keep the audible track and navigation state intact if persistence fails.
    auto saved = m_queue.commit(std::move(queue));
    if (!saved)
        return saved;
    m_order.reset(m_queue.queue());
    emit listeningFinished("replaced");
    m_backend.stop();
    loadCurrent(play);
    return {};
}
Result<void> PlayerEngine::clear() {
    auto queue = m_queue.queue();
    queue.clear();
    auto result = m_queue.commit(queue);
    if (result) {
        m_order.reset(m_queue.queue());
        clearSource();
    }
    return result;
}
// Removing a noncurrent occurrence must not interrupt playback.
// Removing the current occurrence reloads a surviving successor only
// after the candidate queue has been persisted successfully.
// The captured play state decides whether that successor resumes.
// At the list tail, no successor means clearing the media source.
Result<void> PlayerEngine::removeItem(int id) {
    auto queue = m_queue.queue();
    int index = queue.indexById(id);
    if (index < 0)
        return failure(QStringLiteral("Queue item not found: %1").arg(id));
    const bool current = index == queue.currentIndex(), resume = playing();
    queue.removeAt(index);
    if (current && index < queue.size())
        queue.setCurrentIndex(index);
    auto result = m_queue.commit(queue);
    if (!result)
        return result;
    if (current) {
        emit listeningFinished("removed");
        m_backend.stop();
        loadCurrent(resume);
    }
    return {};
}
void PlayerEngine::applyCommittedQueue(PlayerQueue queue, bool currentChanged, bool resume, bool resetOrder) {
    m_queue.adoptCommitted(std::move(queue));
    if (resetOrder)
        m_order.reset(m_queue.queue());
    if (currentChanged) {
        emit listeningFinished("replaced");
        m_backend.stop();
        loadCurrent(resume);
    }
}
// A library edit applies to every queued occurrence of that song.
// Only editing the current song needs a playback display refresh.
// Lyrics are reloaded using the decoder's current readiness flag.
// The edit does not seek, switch occurrence or reset shuffle history.
void PlayerEngine::metadataUpdated(const SongMetadata &metadata) {
    m_queue.updateMetadata(metadata);
    auto state = snapshot();
    if (state.song && state.song->metadata.id == metadata.id) {
        emit trackChanged();
        emit lyricsNeeded(m_metadataReady);
    }
}
void PlayerEngine::metadataBatchUpdated(const QVector<SongMetadata> &metadata) {
    m_queue.updateMetadataBatch(metadata);
    const auto state = snapshot();
    if (state.song && std::any_of(metadata.cbegin(), metadata.cend(), [&](const auto &song) {
            return song.id == state.song->metadata.id;
        })) {
        emit trackChanged();
        emit lyricsNeeded(m_metadataReady);
    }
}
void PlayerEngine::shutdown() {
    emit listeningFinished("shutdown");
    m_shuttingDown = true;
    flushVolumeSave();
    invalidatePreload();
    ++m_sourceGeneration;
    m_resolving = false;
    m_waitingForReload = false;
    m_reloadingExtensions.clear();
    m_playIntent = false;
    if (!m_backend.backendCapabilities().gapless)
        releaseResolved(m_resolvedSource);
    m_resolvedSource = QUrl{};
    m_metadataTimer.stop();
    m_backend.shutdown();
    // Shutdown owns the remaining leases; stale resolver callbacks release their
    // own URL without entering the playback state machine.
    const auto leases = m_leasedSources;
    for (const auto &url : leases) releaseResolved(url);
}
} // namespace nekotune
