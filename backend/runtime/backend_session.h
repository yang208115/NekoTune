#pragma once
#include "application/extensions/extension_service.h"
#include "application/audio/pcm_service.h"
#include "application/extensions/music_service.h"
#include "application/library/download_service.h"
#include "application/navidrome/navidrome_scrobbler.h"
#include "application/navidrome/navidrome_service.h"
#include "application/playback/composite_source_resolver.h"
#include "application/playback/listening_history_service.h"
#include "domain/playback/playback_backend.h"
#include "infrastructure/ai/ai_backend.h"
#include "infrastructure/extensions/plugin_manager.h"
#include "infrastructure/appearance/appearance_service.h"
#include "app_paths.h"
#include "infrastructure/library/import_executor.h"
#include "infrastructure/library/loudness_analysis.h"
#include "infrastructure/library/music_directory.h"
#include "infrastructure/lyrics/sidecar_store.h"
#include "infrastructure/navidrome/navidrome_backend.h"
#include "ipc/api/api_context.h"
#include "ipc/ipc_server.h"
#include "ipc/audio_telemetry_publisher.h"
#include "runtime/library_maintenance.h"
#include "runtime/library_scanner.h"
#include "storage/database_session.h"
#include "storage/listening_history_repository.h"
#include "storage/playlist_repository.h"
#include "storage/queue_repository.h"
#include "storage/song_repository.h"
#include "storage/tag_repository.h"
#include <memory>
namespace nekotune {
/// Composition and lifetime owner for one embedded or standalone backend instance.
/// Construction, service access and shutdown all occur on its backend thread.
/// Worker services own separate threads but return value snapshots to this session.
/// Member declaration order preserves dependency lifetimes during reverse destruction.
class BackendSession final : public QObject {
    Q_OBJECT
  public:
    explicit BackendSession(std::unique_ptr<IPlaybackBackend> audio = {});
    ~BackendSession() override;
    bool start();
    QString errorString() const;
    QString serverName() const { return m_server.serverName(); }
    void shutdown();
    void restored(const QString &task, bool success, const QString &message = {}) {
        m_maintenance.restored(task, success, message);
    }
  signals:
    void restoreRequested(const QJsonObject &journal, const QString &task);

  private:
    // Declaration order is dependency order; reverse destruction keeps repositories' database alive.
    DatabaseSession m_database;
    MusicDirectory m_music;
    SongRepository m_songs;
    QueueRepository m_queueRepository;
    PlaylistRepository m_playlistRepository;
    TagRepository m_tagRepository;
    ListeningHistoryRepository m_historyRepository;
    LibraryService m_library;
    AiBackend m_aiBackend;
    AiService m_ai{m_aiBackend, m_library, m_tagRepository};
    PlaylistService m_playlists;
    TagService m_tags;
    QueueService m_queue;
    std::unique_ptr<IPlaybackBackend> m_audio;
    PcmService m_pcm;
    ShuffleStrategyService m_shuffleStrategies;
    PlayerEngine m_player;
    ListeningHistoryService m_history;
    AudioOutputService m_audioOutputs;
    AudioSettingsService m_audioSettings;
    LoudnessAnalysis m_loudness;
    LyricsController m_lyrics;
    CoverService m_covers;
    SidecarStore m_sidecars;
    ImportExecutor m_imports;
    CollectionService m_collections;
    ApiContext m_api;
    IpcRouter m_router;
    LibraryScanner m_scanner;
    AudioTelemetryPublisher m_telemetry;
    IpcServer m_server;
    PluginManager m_extensionBackend;
    AppearanceService m_appearance{m_extensionBackend.contributions(), AppPaths::extensionsDirectory() + "/appearance.json"};
    ExtensionService m_extensions{m_extensionBackend};
    MusicService m_musicSources;
    NavidromeBackend m_navidromeBackend;
    NavidromeService m_navidrome;
    NavidromeScrobbler m_navidromeScrobbler;
    CompositeSourceResolver m_sourceResolver;
    LibraryMaintenance m_maintenance;
    QSet<QString> m_extensionLyrics;
    QHash<QString, int> m_resourceIds;
    bool m_navidromeLyricsRegistered = false;
    bool m_stopped = false;
};
} // namespace nekotune
