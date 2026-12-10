#pragma once

#include "application/command_scheduler.h"
#include "application/library/collection_service.h"
#include "application/library/library_service.h"
#include "application/library/playlist_service.h"
#include "domain/library/file_inspector.h"
#include "domain/navidrome/navidrome_backend.h"
#include "domain/playback/source_resolver.h"
#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantMap>
#include <functional>
#include <memory>

class QTimer;

namespace nekotune {

class NavidromeService final : public QObject, public ISourceResolver {
    Q_OBJECT
  public:
    struct LocalSongAssets {
        QString lrcContent;
        QString coverPath;
        QString lyricsSuffix = QStringLiteral("lrc");
    };

    using Reserve = std::function<Result<QString>(const QString &resourceKey, const QString &title)>;
    using AssetResolver = std::function<LocalSongAssets(int songId, const SongMetadata &song)>;

    NavidromeService(INavidromeBackend &backend, LibraryService &library, CollectionService &collections,
                     PlaylistService &playlists, IFileInspector &imports, CommandScheduler &commands,
                     Reserve reserve, AssetResolver assetResolver = {}, QObject *parent = nullptr);
    ~NavidromeService() override;

    void resolve(const SongMetadata &song, ISourceResolver::Completion done) override;
    void release(const QUrl &url) override;

    QVector<NavidromeServer> servers() const;
    QString activeServerId() const;
    bool configured() const;
    Result<NavidromeServer> saveServer(const NavidromeServerUpdate &update);
    Result<void> removeServer(const QString &serverId);
    Result<void> activateServer(const QString &serverId);
    void testServer(const NavidromeServerUpdate &candidate,
                    std::function<void(Result<NavidromePingInfo>)> done);

    void albums(const QString &serverId, const QString &listType, int offset, int size,
                std::function<void(Result<QVector<NavidromeAlbum>>)> done);
    void album(const QString &serverId, const QString &albumId,
               std::function<void(Result<NavidromeAlbum>)> done);
    void artists(const QString &serverId, std::function<void(Result<QVector<NavidromeArtist>>)> done);
    void artist(const QString &serverId, const QString &artistId,
                std::function<void(Result<NavidromeArtist>)> done);
    void playlists(const QString &serverId, std::function<void(Result<QVector<NavidromePlaylist>>)> done);
    void playlist(const QString &serverId, const QString &playlistId,
                  std::function<void(Result<NavidromePlaylist>)> done);
    void starred(const QString &serverId, std::function<void(Result<NavidromeStarred>)> done);
    void randomSongs(const QString &serverId, int size,
                     std::function<void(Result<QVector<NavidromeSong>>)> done);
    void search(const QString &serverId, const QString &query, int songCount, int albumCount, int artistCount,
                std::function<void(Result<NavidromeSearchResult>)> done);

    void setStarred(const QString &serverId, const QString &kind, const QString &itemId, bool starred,
                    std::function<void(Result<void>)> done);
    void createPlaylist(const QString &serverId, const QString &name, const QStringList &songIds,
                        std::function<void(Result<NavidromePlaylist>)> done);
    void updatePlaylist(const QString &serverId, const NavidromePlaylistUpdate &update,
                        std::function<void(Result<void>)> done);
    void deletePlaylist(const QString &serverId, const QString &playlistId,
                        std::function<void(Result<void>)> done);
    void scrobble(const QString &serverId, const QString &songId, bool submission, qint64 timeMs,
                  std::function<void(Result<void>)> done);

    QString resolveCoverUrl(const QString &logicalUri) const;

    Result<void> playSongs(const QVector<NavidromeSong> &songs, int startIndex = 0);
    Result<void> enqueueSongs(const QVector<NavidromeSong> &songs, bool playNext = false);
    Result<void> addSongsToPlaylist(int playlistId, const QVector<NavidromeSong> &songs);

    QString downloadSong(const NavidromeSong &song);
    Result<void> cancelDownload(const QString &taskId);

    void startScan(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done);
    void scanStatus(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done);
    void testUpload(const NavidromeServerUpdate &candidate,
                    std::function<void(Result<NavidromeUploadTestInfo>)> done);

    NavidromeSyncStatus syncStatus() const { return m_syncStatus; }
    Result<NavidromeSyncStatus> startSync(const NavidromeSyncRequest &request);
    Result<void> cancelSync(const QString &taskId = {});

  signals:
    void serversChanged();
    void downloadTaskChanged(const QVariantMap &event);
    void syncChanged(const nekotune::NavidromeSyncStatus &status);

  private:
    struct SyncJob;

    void emitSyncStatus();
    void failSync(const QString &message, const QString &state = QStringLiteral("failed"));
    void finishSync();
    void beginMatchStep();
    void matchNextPlaylistSong();
    void beginUploadStep();
    void beginScanStep();
    void pollScan();
    void beginPlaylistSyncStep();
    void syncNextPlaylist();

    INavidromeBackend &m_backend;
    LibraryService &m_library;
    CollectionService &m_collections;
    PlaylistService &m_playlists;
    IFileInspector &m_imports;
    CommandScheduler &m_commands;
    Reserve m_reserve;
    AssetResolver m_assetResolver;
    QSet<QString> m_downloads;
    QSet<QString> m_cancelled;
    NavidromeSyncStatus m_syncStatus;
    std::shared_ptr<SyncJob> m_syncJob;
    QTimer *m_scanTimer = nullptr;
};

} // namespace nekotune
