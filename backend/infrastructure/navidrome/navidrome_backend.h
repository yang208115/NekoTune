#pragma once

#include "domain/navidrome/navidrome_backend.h"
#include "infrastructure/navidrome/navidrome_proxy.h"
#include "infrastructure/navidrome/navidrome_settings.h"
#include "infrastructure/navidrome/navidrome_uploader.h"
#include "infrastructure/navidrome/subsonic_client.h"
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <memory>

namespace nekotune {

class NavidromeBackend final : public QObject, public INavidromeBackend {
    Q_OBJECT
  public:
    explicit NavidromeBackend(std::shared_ptr<CredentialStore> store = systemCredentialStore(),
                              QString coverCacheDir = {}, QObject *parent = nullptr);
    ~NavidromeBackend() override;

    QVector<NavidromeServer> servers() const override;
    QString activeServerId() const override;
    Result<NavidromeServer> saveServer(const NavidromeServerUpdate &update) override;
    Result<void> removeServer(const QString &serverId) override;
    Result<void> activateServer(const QString &serverId) override;
    void testServer(const NavidromeServerUpdate &candidate,
                    std::function<void(Result<NavidromePingInfo>)> done) override;

    void albums(const QString &serverId, const QString &listType, int offset, int size,
                std::function<void(Result<QVector<NavidromeAlbum>>)> done) override;
    void album(const QString &serverId, const QString &albumId,
               std::function<void(Result<NavidromeAlbum>)> done) override;
    void artists(const QString &serverId,
                 std::function<void(Result<QVector<NavidromeArtist>>)> done) override;
    void artist(const QString &serverId, const QString &artistId,
                std::function<void(Result<NavidromeArtist>)> done) override;
    void playlists(const QString &serverId,
                   std::function<void(Result<QVector<NavidromePlaylist>>)> done) override;
    void playlist(const QString &serverId, const QString &playlistId,
                  std::function<void(Result<NavidromePlaylist>)> done) override;
    void starred(const QString &serverId,
                 std::function<void(Result<NavidromeStarred>)> done) override;
    void randomSongs(const QString &serverId, int size,
                     std::function<void(Result<QVector<NavidromeSong>>)> done) override;
    void search(const QString &serverId, const QString &query, int songCount, int albumCount, int artistCount,
                std::function<void(Result<NavidromeSearchResult>)> done) override;

    void setStarred(const QString &serverId, const QString &kind, const QString &itemId, bool starred,
                    std::function<void(Result<void>)> done) override;
    void createPlaylist(const QString &serverId, const QString &name, const QStringList &songIds,
                        std::function<void(Result<NavidromePlaylist>)> done) override;
    void updatePlaylist(const QString &serverId, const NavidromePlaylistUpdate &update,
                        std::function<void(Result<void>)> done) override;
    void deletePlaylist(const QString &serverId, const QString &playlistId,
                        std::function<void(Result<void>)> done) override;
    void scrobble(const QString &serverId, const QString &songId, bool submission, qint64 timeMs,
                  std::function<void(Result<void>)> done) override;

    void resolveStream(const QString &serverId, const QString &songId,
                       std::function<void(Result<QUrl>)> done) override;
    void releaseStream(const QUrl &url) override;
    QString resolveCoverUrl(const QString &logicalUri) override;
    void fetchLyrics(const QString &serverId, const QString &songId, const QString &title,
                     const QString &artist, std::function<void(Result<NavidromeLyrics>)> done) override;
    void downloadSong(const QString &serverId, const QString &songId, const QString &basePath,
                      const QString &taskId, std::function<void(qint64, qint64)> progress,
                      std::function<void(Result<QString>)> done) override;
    void cancelDownload(const QString &taskId) override;
    void startScan(const QString &serverId,
                   std::function<void(Result<NavidromeScanStatus>)> done) override;
    void scanStatus(const QString &serverId,
                    std::function<void(Result<NavidromeScanStatus>)> done) override;
    void testUpload(const NavidromeServerUpdate &candidate,
                    std::function<void(Result<NavidromeUploadTestInfo>)> done) override;
    void uploadFiles(const QString &serverId, const QString &taskId,
                     const QVector<NavidromeUploadFile> &files, bool incremental,
                     std::function<void(int completed, int total, const QString &currentItem)> progress,
                     std::function<void(Result<NavidromeUploadResult>)> done) override;
    void cancelUpload(const QString &taskId) override;
    void shutdown() override;

  private:
    struct DownloadJob;

    Result<QPair<NavidromeServer, QString>> resolveCredentials(const QString &serverId) const;
    void startDownloadRequest(const std::shared_ptr<DownloadJob> &job, const QUrl &url, bool allowFallbackStream,
                              int redirects = 0);
    void finishDownload(const std::shared_ptr<DownloadJob> &job, Result<QString> result);

    NavidromeSettings m_settings;
    SubsonicClient m_client;
    NavidromeProxy m_proxy;
    NavidromeUploader m_uploader;
    QNetworkAccessManager m_downloadNetwork;
    QHash<QString, std::shared_ptr<DownloadJob>> m_downloads;
};

} // namespace nekotune
