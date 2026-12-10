#include "application/lyrics/lyrics_controller.h"
namespace nekotune {
LyricsController::LyricsController(PlayerEngine &player, LyricsService *service)
    : m_player(player), m_service(service), m_sources(service->sources()) {
    m_snapshot.offline = service->offline();
    qRegisterMetaType<LyricsSnapshot>();
    qRegisterMetaType<LyricsQuery>();
    qRegisterMetaType<LyricsDocument>();
    qRegisterMetaType<QVector<LyricsSource>>();
    connect(m_service, &LyricsService::sourcesChanged, this, [this](const QVector<LyricsSource> &sources) {
        m_sources = sources;
        emit sourcesChanged();
    });
    m_service->moveToThread(&m_thread);
    connect(m_service, &LyricsService::assetsReady, this,
            [this](const LyricsQuery &request, const LyricsDocument &document, quint64 revision) {
                if (revision == m_revision && request.trackId == query().trackId)
                    emit assetsReady(request.trackId, document, revision);
            });
    connect(&m_thread, &QThread::finished, m_service, &QObject::deleteLater);
    connect(m_service, &LyricsService::changed, this, [this](const LyricsSnapshot &state) {
        // A hash alone is insufficient: refresh/search can supersede a request for the same track.
        if (state.revision != m_revision || state.trackId != query().trackId)
            return;
        m_snapshot = state;
        emit changed(m_snapshot);
    });
    connect(&player, &PlayerEngine::lyricsNeeded, this, [this](bool ready) {
        m_ready = ready;
        load(ready);
    });
    m_thread.start();
    load(false);
}
LyricsController::~LyricsController() { shutdown(); }
void LyricsController::addProvider(LyricsProvider *provider) {
    provider->moveToThread(&m_thread);
    QMetaObject::invokeMethod(
        m_service, [service = m_service, provider] { service->addProvider(provider); }, Qt::QueuedConnection);
}
void LyricsController::removeProvider(const QString &id) {
    QMetaObject::invokeMethod(
        m_service, [service = m_service, id] { service->removeProvider(id); }, Qt::QueuedConnection);
}
void LyricsController::shutdown() {
    disconnect(&m_player, nullptr, this, nullptr);
    if (!m_thread.isRunning())
        return;
    QMetaObject::invokeMethod(m_service, [this] { m_service->shutdown(); }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}
LyricsQuery LyricsController::query() const {
    auto state = m_player.snapshot();
    if (!state.song)
        return {};
    return {state.metadata.title,
            state.metadata.artist,
            state.metadata.album,
            state.duration,
            state.song->metadata.resourceKey(),
            state.song->metadata.providerId,
            state.song->metadata.providerTrackId};
}
// Clear the presentation snapshot immediately for the new revision.
// The worker receives a copied queue item, not live player references.
// It can perform local reads or provider work after playback changes.
// Returned state is accepted only for the still-current hash/revision.
// An empty queue schedules worker clear so old requests are cancelled.
// Offline preference survives presentation resets across track changes.
void LyricsController::load(bool ready, bool force) {
    auto request = query();
    auto current = m_player.snapshot();
    // Stored metadata can match lyrics before the decoder loads, including after queue restoration.
    ready = ready || (request.durationMs > 0 && !request.title.trimmed().isEmpty() &&
                     !request.artist.trimmed().isEmpty());
    auto revision = ++m_revision;
    bool offline = m_snapshot.offline;
    m_snapshot = {};
    m_snapshot.trackId = request.trackId;
    m_snapshot.revision = revision;
    m_snapshot.offline = offline;
    m_snapshot.state = request.trackId.isEmpty() ? QStringLiteral("idle") : QStringLiteral("loading");
    emit changed(m_snapshot);
    if (!current.song) {
        QMetaObject::invokeMethod(m_service, [service = m_service, revision] { service->clear(revision); });
        return;
    }
    // Resolve SQL-owned resource paths before crossing to the lyrics worker.
    const auto managedBase = m_managedBase ? m_managedBase(request.trackId) : QString();
    const auto stored = m_storedLyrics ? m_storedLyrics(current.song->metadata.id) : StoredLyrics{};
    QMetaObject::invokeMethod(m_service, [service = m_service, request, item = *current.song, revision, ready,
                                          force, managedBase, stored] {
        service->setStoredLyrics(stored.local, stored.selected, stored.owned, bool(stored.owned));
        service->load(request, item.path, item.metadata.lyrics, revision, ready, force, managedBase,
                      item.metadata.providerId, item.metadata.importSource);
    });
}
Result<void> LyricsController::refresh(const QString &trackId) {
    if (trackId.isEmpty() || trackId != query().trackId)
        return failure(QStringLiteral("Track is no longer current"));
    load(m_ready, true);
    return {};
}
Result<void> LyricsController::search(const QString &trackId, const MetadataPatch &fields,
                                      const QString &album, const QString &source) {
    auto request = query();
    if (trackId.isEmpty() || trackId != request.trackId)
        return failure(QStringLiteral("Track is no longer current"));
    bool valid = false;
    for (const auto &item : m_sources)
        if (item.id == source && item.supportsSearch)
            valid = true;
    if (!valid)
        return failure(QStringLiteral("Invalid lyrics source"));
    request.title = fields.title.value_or(request.title).trimmed();
    request.artist = fields.artist.value_or(request.artist).trimmed();
    if (!album.isNull())
        request.album = album.trimmed();
    if (request.title.isEmpty())
        return failure(QStringLiteral("Search title is required"));
    // A delayed automatic load must not replace the user's search fields and candidates.
    m_player.cancelPendingMetadataRefresh();
    auto revision = ++m_revision;
    m_snapshot.revision = revision;
    m_snapshot.state = QStringLiteral("searching");
    emit changed(m_snapshot);
    QMetaObject::invokeMethod(m_service, [service = m_service, request, revision, source] {
        service->search(request, revision, source);
    });
    return {};
}
// Candidate indices are meaningful only within their published revision.
// Validate on the backend thread before forwarding to the worker.
// The worker checks revision again when its queued invocation executes.
// This protects a click that races a newer search or track switch.
Result<void> LyricsController::select(const QString &trackId, quint64 revision, int index) {
    if (trackId.isEmpty() || trackId != query().trackId || revision != m_revision)
        return failure(QStringLiteral("Lyrics results are no longer current"));
    if (index < 0 || index >= m_snapshot.candidates.size())
        return failure(QStringLiteral("Invalid lyrics candidate index"));
    QMetaObject::invokeMethod(m_service,
                              [service = m_service, index, revision] { service->select(index, revision); });
    return {};
}
void LyricsController::setOffline(bool offline) {
    m_snapshot.offline = offline;
    QMetaObject::invokeMethod(m_service, [service = m_service, offline] { service->setOffline(offline); });
    if (!offline)
        load(m_ready);
}
} // namespace nekotune
