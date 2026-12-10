#pragma once

#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include <QUrl>
#include <functional>

namespace nekotune {

class INavidromeBackend {
  public:
    virtual ~INavidromeBackend() = default;

    virtual QVector<NavidromeServer> servers() const = 0;
    virtual QString activeServerId() const = 0;
    virtual Result<NavidromeServer> saveServer(const NavidromeServerUpdate &update) = 0;
    virtual Result<void> removeServer(const QString &serverId) = 0;
    virtual Result<void> activateServer(const QString &serverId) = 0;
    virtual void testServer(const NavidromeServerUpdate &candidate,
                            std::function<void(Result<NavidromePingInfo>)> done) = 0;

    virtual void albums(const QString &serverId, const QString &listType, int offset, int size,
                        std::function<void(Result<QVector<NavidromeAlbum>>)> done) = 0;
    virtual void album(const QString &serverId, const QString &albumId,
                       std::function<void(Result<NavidromeAlbum>)> done) = 0;
    virtual void artists(const QString &serverId,
                         std::function<void(Result<QVector<NavidromeArtist>>)> done) = 0;
    virtual void artist(const QString &serverId, const QString &artistId,
                        std::function<void(Result<NavidromeArtist>)> done) = 0;
    virtual void playlists(const QString &serverId,
                           std::function<void(Result<QVector<NavidromePlaylist>>)> done) = 0;
    virtual void playlist(const QString &serverId, const QString &playlistId,
                          std::function<void(Result<NavidromePlaylist>)> done) = 0;
    virtual void starred(const QString &serverId,
                         std::function<void(Result<NavidromeStarred>)> done) = 0;
    virtual void randomSongs(const QString &serverId, int size,
                             std::function<void(Result<QVector<NavidromeSong>>)> done) = 0;
    virtual void search(const QString &serverId, const QString &query, int songCount, int albumCount,
                        int artistCount, std::function<void(Result<NavidromeSearchResult>)> done) = 0;

    virtual void setStarred(const QString &serverId, const QString &kind, const QString &itemId, bool starred,
                            std::function<void(Result<void>)> done) = 0;
    virtual void createPlaylist(const QString &serverId, const QString &name, const QStringList &songIds,
                                std::function<void(Result<NavidromePlaylist>)> done) = 0;
    virtual void updatePlaylist(const QString &serverId, const NavidromePlaylistUpdate &update,
                                std::function<void(Result<void>)> done) = 0;
    virtual void deletePlaylist(const QString &serverId, const QString &playlistId,
                                std::function<void(Result<void>)> done) = 0;
    virtual void scrobble(const QString &serverId, const QString &songId, bool submission, qint64 timeMs,
                          std::function<void(Result<void>)> done) = 0;

    virtual void resolveStream(const QString &serverId, const QString &songId,
                               std::function<void(Result<QUrl>)> done) = 0;
    virtual void releaseStream(const QUrl &url) = 0;
    virtual QString resolveCoverUrl(const QString &logicalUri) = 0;
    virtual void fetchLyrics(const QString &serverId, const QString &songId, const QString &title,
                             const QString &artist,
                             std::function<void(Result<NavidromeLyrics>)> done) = 0;
    virtual void downloadSong(const QString &serverId, const QString &songId, const QString &basePath,
                              const QString &taskId, std::function<void(qint64, qint64)> progress,
                              std::function<void(Result<QString>)> done) = 0;
    virtual void cancelDownload(const QString &taskId) = 0;
    virtual void startScan(const QString &serverId,
                           std::function<void(Result<NavidromeScanStatus>)> done) = 0;
    virtual void scanStatus(const QString &serverId,
                            std::function<void(Result<NavidromeScanStatus>)> done) = 0;
    virtual void testUpload(const NavidromeServerUpdate &candidate,
                            std::function<void(Result<NavidromeUploadTestInfo>)> done) = 0;
    virtual void uploadFiles(const QString &serverId, const QString &taskId,
                             const QVector<NavidromeUploadFile> &files, bool incremental,
                             std::function<void(int completed, int total, const QString &currentItem)> progress,
                             std::function<void(Result<NavidromeUploadResult>)> done) = 0;
    virtual void cancelUpload(const QString &taskId) = 0;
    virtual void shutdown() = 0;
};

} // namespace nekotune
