#pragma once

#include "controllers/feature_controller.h"
#include <QVariantList>
#include <QVariantMap>

class NavidromeController final : public FeatureController {
    Q_OBJECT
    Q_PROPERTY(QVariantList servers READ servers NOTIFY serversChanged)
    Q_PROPERTY(QString activeServerId READ activeServerId NOTIFY serversChanged)
    Q_PROPERTY(bool configured READ configured NOTIFY serversChanged)
    Q_PROPERTY(QString activeTab READ activeTab WRITE setActiveTab NOTIFY activeTabChanged)
    Q_PROPERTY(QString albumListType READ albumListType WRITE setAlbumListType NOTIFY albumListTypeChanged)
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(QVariantList albums READ albums NOTIFY albumsChanged)
    Q_PROPERTY(bool albumsHasMore READ albumsHasMore NOTIFY albumsChanged)
    Q_PROPERTY(QVariantList artists READ artists NOTIFY artistsChanged)
    Q_PROPERTY(QVariantList playlists READ playlists NOTIFY playlistsChanged)
    Q_PROPERTY(QVariantList starredSongs READ starredSongs NOTIFY starredChanged)
    Q_PROPERTY(QVariantList starredAlbums READ starredAlbums NOTIFY starredChanged)
    Q_PROPERTY(QVariantList starredArtists READ starredArtists NOTIFY starredChanged)
    Q_PROPERTY(QVariantList randomSongs READ randomSongs NOTIFY randomSongsChanged)
    Q_PROPERTY(QVariantList searchSongs READ searchSongs NOTIFY searchResultsChanged)
    Q_PROPERTY(QVariantList searchAlbums READ searchAlbums NOTIFY searchResultsChanged)
    Q_PROPERTY(QVariantList searchArtists READ searchArtists NOTIFY searchResultsChanged)
    Q_PROPERTY(QVariantList homeAlbums READ homeAlbums NOTIFY homeAlbumsChanged)
    Q_PROPERTY(QString detailKind READ detailKind NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap detailData READ detailData NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap downloads READ downloads NOTIFY downloadsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY savingChanged)
    Q_PROPERTY(bool testing READ testing NOTIFY testingChanged)
    Q_PROPERTY(bool testingUpload READ testingUpload NOTIFY testingUploadChanged)
    Q_PROPERTY(bool uploadTestConnected READ uploadTestConnected NOTIFY uploadTestStateChanged)
    Q_PROPERTY(QString uploadTestMessage READ uploadTestMessage NOTIFY uploadTestStateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanStateChanged)
    Q_PROPERTY(int scanCount READ scanCount NOTIFY scanStateChanged)
    Q_PROPERTY(QVariantMap syncStatus READ syncStatus NOTIFY syncStatusChanged)
    Q_PROPERTY(bool syncRunning READ syncRunning NOTIFY syncStatusChanged)
    Q_PROPERTY(bool syncDismissed READ syncDismissed NOTIFY syncDismissedChanged)
    Q_PROPERTY(bool activeServerUploadConfigured READ activeServerUploadConfigured NOTIFY serversChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(bool testConnected READ testConnected NOTIFY testStateChanged)

  public:
    explicit NavidromeController(IpcClient &client);

    QVariantList servers() const { return m_servers; }
    QString activeServerId() const { return m_activeServerId; }
    bool configured() const { return !m_servers.isEmpty(); }
    QString activeTab() const { return m_activeTab; }
    QString albumListType() const { return m_albumListType; }
    QString searchText() const { return m_searchText; }
    QVariantList albums() const { return m_albums; }
    bool albumsHasMore() const { return m_albumsHasMore; }
    QVariantList artists() const { return m_artists; }
    QVariantList playlists() const { return m_playlists; }
    QVariantList starredSongs() const { return m_starredSongs; }
    QVariantList starredAlbums() const { return m_starredAlbums; }
    QVariantList starredArtists() const { return m_starredArtists; }
    QVariantList randomSongs() const { return m_randomSongs; }
    QVariantList searchSongs() const { return m_searchSongs; }
    QVariantList searchAlbums() const { return m_searchAlbums; }
    QVariantList searchArtists() const { return m_searchArtists; }
    QVariantList homeAlbums() const { return m_homeAlbums; }
    QString detailKind() const { return m_detailKind; }
    QVariantMap detailData() const { return m_detailData; }
    QVariantMap downloads() const { return m_downloads; }
    bool busy() const { return m_busy; }
    bool saving() const { return m_saving; }
    bool testing() const { return m_testing; }
    bool testingUpload() const { return m_testingUpload; }
    bool uploadTestConnected() const { return m_uploadTestConnected; }
    QString uploadTestMessage() const { return m_uploadTestMessage; }
    bool scanning() const { return m_scanning; }
    int scanCount() const { return m_scanCount; }
    QVariantMap syncStatus() const { return m_syncStatus; }
    bool syncRunning() const { return m_syncStatus.value(QStringLiteral("state")).toString() == QLatin1String("running"); }
    bool syncDismissed() const { return m_syncDismissed; }
    bool activeServerUploadConfigured() const;
    QString error() const { return m_error; }
    QString statusMessage() const { return m_statusMessage; }
    bool testConnected() const { return m_testConnected; }

    void setActiveTab(const QString &tab);
    void setAlbumListType(const QString &type);
    void setSearchText(const QString &text);

    Q_INVOKABLE void refreshServers();
    Q_INVOKABLE void saveServer(const QVariantMap &server);
    Q_INVOKABLE void removeServer(const QString &id);
    Q_INVOKABLE void activateServer(const QString &id);
    Q_INVOKABLE void testServer(const QVariantMap &server);
    Q_INVOKABLE void clearFeedback();

    Q_INVOKABLE void loadAlbums(bool reset = true);
    Q_INVOKABLE void openAlbum(const QString &albumId, const QString &serverId = {});
    Q_INVOKABLE void loadArtists();
    Q_INVOKABLE void openArtist(const QString &artistId, const QString &serverId = {});
    Q_INVOKABLE void loadPlaylists();
    Q_INVOKABLE void openPlaylist(const QString &playlistId, const QString &serverId = {});
    Q_INVOKABLE void loadStarred();
    Q_INVOKABLE void loadRandomSongs(int size = 30);
    Q_INVOKABLE void search(const QString &query = {});
    Q_INVOKABLE void refreshHome();
    Q_INVOKABLE void refreshCurrentView();
    Q_INVOKABLE void closeDetail();

    Q_INVOKABLE void toggleStar(const QString &kind, const QString &itemId, bool starred,
                                const QString &serverId = {});
    Q_INVOKABLE void createPlaylist(const QString &name, const QVariantList &songIds = {});
    Q_INVOKABLE void renamePlaylist(const QString &playlistId, const QString &name,
                                    const QString &serverId = {});
    Q_INVOKABLE void addSongsToServerPlaylist(const QString &playlistId, const QVariantList &songIds,
                                              const QString &serverId = {});
    Q_INVOKABLE void removeSongFromServerPlaylist(const QString &playlistId, int index,
                                                  const QString &serverId = {});
    Q_INVOKABLE void deleteServerPlaylist(const QString &playlistId, const QString &serverId = {});

    Q_INVOKABLE void playSongs(const QVariantList &songs, int startIndex = 0);
    Q_INVOKABLE void playAlbum(const QString &albumId, const QString &serverId = {});
    Q_INVOKABLE void playRandomNow(int size = 30);
    Q_INVOKABLE void enqueueSongs(const QVariantList &songs, bool playNext = false);
    Q_INVOKABLE void addSongsToLocalPlaylist(int playlistId, const QVariantList &songs);
    Q_INVOKABLE void downloadSong(const QVariantMap &song);
    Q_INVOKABLE void cancelDownload(const QString &taskId);

    Q_INVOKABLE void testUpload(const QVariantMap &server);
    Q_INVOKABLE void startScan(const QString &serverId = {});
    Q_INVOKABLE void syncSongs(const QVariantList &songIds, bool triggerScan = true, bool incremental = true);
    Q_INVOKABLE void syncAllLocalSongs(bool triggerScan = true, bool incremental = true);
    Q_INVOKABLE void syncPlaylists(const QVariantList &playlistIds, bool uploadMissing = true,
                                   bool triggerScan = true, bool incremental = true);
    Q_INVOKABLE void syncAllPlaylists(bool uploadMissing = true, bool triggerScan = true,
                                      bool incremental = true);
    Q_INVOKABLE void cancelSync();
    Q_INVOKABLE void dismissSyncBanner();

  signals:
    void serversChanged();
    void activeTabChanged();
    void albumListTypeChanged();
    void searchTextChanged();
    void albumsChanged();
    void artistsChanged();
    void playlistsChanged();
    void starredChanged();
    void randomSongsChanged();
    void searchResultsChanged();
    void homeAlbumsChanged();
    void detailChanged();
    void downloadsChanged();
    void busyChanged();
    void savingChanged();
    void testingChanged();
    void testingUploadChanged();
    void uploadTestStateChanged();
    void scanStateChanged();
    void syncStatusChanged();
    void syncDismissedChanged();
    void errorChanged();
    void statusMessageChanged();
    void testStateChanged();

  private:
    void applyServerSummary(const QJsonObject &summary);
    void applySyncStatus(const QJsonObject &sync, bool fromEvent);
    void setBusy(bool busy);
    void setError(const QString &message);
    void setStatusMessage(const QString &message);
    void updateStarredFlagInLists(const QString &kind, const QString &itemId, bool starred);
    QString effectiveServerId(const QString &serverId = {}) const;

    QVariantList m_servers;
    QString m_activeServerId;
    QString m_activeTab = QStringLiteral("albums");
    QString m_albumListType = QStringLiteral("newest");
    QString m_searchText;

    QVariantList m_albums;
    bool m_albumsHasMore = false;
    QVariantList m_artists;
    QVariantList m_playlists;
    QVariantList m_starredSongs;
    QVariantList m_starredAlbums;
    QVariantList m_starredArtists;
    QVariantList m_randomSongs;
    QVariantList m_searchSongs;
    QVariantList m_searchAlbums;
    QVariantList m_searchArtists;
    QVariantList m_homeAlbums;
    QString m_detailKind;
    QVariantMap m_detailData;
    QVariantMap m_downloads;

    bool m_busy = false;
    bool m_saving = false;
    bool m_testing = false;
    bool m_testConnected = false;
    bool m_testingUpload = false;
    bool m_uploadTestConnected = false;
    QString m_uploadTestMessage;
    bool m_scanning = false;
    int m_scanCount = 0;
    QVariantMap m_syncStatus;
    bool m_syncDismissed = false;
    QString m_lastRunningTask;
    QString m_error;
    QString m_statusMessage;

    quint64 m_albumsGen = 0;
    quint64 m_artistsGen = 0;
    quint64 m_playlistsGen = 0;
    quint64 m_starredGen = 0;
    quint64 m_randomGen = 0;
    quint64 m_searchGen = 0;
    quint64 m_homeGen = 0;
    quint64 m_detailGen = 0;
};
