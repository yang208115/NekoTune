#include "controllers/navidrome_controller.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>

namespace {
constexpr int kAlbumPageSize = 30;

QVariantList toVariantList(const QJsonArray &array) {
    QVariantList out;
    out.reserve(array.size());
    for (const auto &v : array)
        out.append(v.toObject().toVariantMap());
    return out;
}

QJsonArray toJsonArray(const QVariantList &list) {
    QJsonArray out;
    for (const auto &item : list)
        out.append(QJsonObject::fromVariantMap(item.toMap()));
    return out;
}

QVariantList setStarInTrackList(QVariantList list, const QString &itemId, bool starred) {
    for (int i = 0; i < list.size(); ++i) {
        auto map = list[i].toMap();
        if (map.value(QStringLiteral("id")).toString() == itemId) {
            map.insert(QStringLiteral("starred"), starred);
            list[i] = map;
        }
    }
    return list;
}
} // namespace

NavidromeController::NavidromeController(IpcClient &client) : FeatureController(client) {
    connect(&client, &IpcClient::eventReceived, this, [this](const QJsonObject &event) {
        const QString name = event.value(QStringLiteral("event")).toString();
        if (name == QLatin1String("server.connected")) {
            const auto data = event.value(QStringLiteral("data")).toObject();
            if (data.contains(QStringLiteral("navidrome"))) {
                const auto nav = data.value(QStringLiteral("navidrome")).toObject();
                applyServerSummary(nav);
                if (nav.contains(QStringLiteral("sync")))
                    applySyncStatus(nav.value(QStringLiteral("sync")).toObject(), false);
            } else {
                refreshServers();
            }
            if (configured())
                refreshHome();
            return;
        }
        if (name == QLatin1String("navidrome.sync_changed")) {
            applySyncStatus(event, true);
            return;
        }
        if (name == QLatin1String("navidrome.servers_changed")) {
            const QString previous = m_activeServerId;
            applyServerSummary(event);
            if (!configured()) {
                m_albums.clear();
                m_artists.clear();
                m_playlists.clear();
                m_starredSongs.clear();
                m_starredAlbums.clear();
                m_starredArtists.clear();
                m_randomSongs.clear();
                m_searchSongs.clear();
                m_searchAlbums.clear();
                m_searchArtists.clear();
                m_homeAlbums.clear();
                closeDetail();
                emit albumsChanged();
                emit artistsChanged();
                emit playlistsChanged();
                emit starredChanged();
                emit randomSongsChanged();
                emit searchResultsChanged();
                emit homeAlbumsChanged();
            } else if (previous != m_activeServerId) {
                closeDetail();
                refreshHome();
                refreshCurrentView();
            }
            return;
        }
        if (name == QLatin1String("music.download") &&
            event.value(QStringLiteral("source")).toString() == QLatin1String("navidrome")) {
            const QString trackKey = event.value(QStringLiteral("track_id")).toString();
            if (trackKey.isEmpty())
                return;
            QVariantMap entry = event.toVariantMap();
            m_downloads.insert(trackKey, entry);
            emit downloadsChanged();
        }
    });
}

void NavidromeController::applyServerSummary(const QJsonObject &summary) {
    m_servers = toVariantList(summary.value(QStringLiteral("servers")).toArray());
    m_activeServerId = summary.value(QStringLiteral("active_server_id")).toString();
    emit serversChanged();
}

void NavidromeController::applySyncStatus(const QJsonObject &sync, bool fromEvent) {
    const QString prevState = m_syncStatus.value(QStringLiteral("state")).toString();
    QVariantMap next = sync.toVariantMap();
    next.remove(QStringLiteral("event"));
    m_syncStatus = next;

    const QString state = m_syncStatus.value(QStringLiteral("state")).toString();
    const QString task = m_syncStatus.value(QStringLiteral("task")).toString();
    if (state == QLatin1String("running") && task != m_lastRunningTask) {
        m_lastRunningTask = task;
        if (m_syncDismissed) {
            m_syncDismissed = false;
            emit syncDismissedChanged();
        }
    }
    emit syncStatusChanged();

    if (fromEvent && state == QLatin1String("finished") && prevState != QLatin1String("finished") && configured()) {
        refreshHome();
        loadAlbums(true);
        if (m_syncStatus.value(QStringLiteral("playlists_synced")).toInt() > 0 || !m_playlists.isEmpty())
            loadPlaylists();
    }
}

bool NavidromeController::activeServerUploadConfigured() const {
    for (const auto &item : m_servers) {
        const auto s = item.toMap();
        if (s.value(QStringLiteral("id")).toString() == m_activeServerId ||
            (m_activeServerId.isEmpty() && s.value(QStringLiteral("active")).toBool())) {
            return s.value(QStringLiteral("upload")).toMap().value(QStringLiteral("configured")).toBool();
        }
    }
    return false;
}

void NavidromeController::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void NavidromeController::setError(const QString &message) {
    if (m_error == message)
        return;
    m_error = message;
    emit errorChanged();
}

void NavidromeController::setStatusMessage(const QString &message) {
    if (m_statusMessage == message)
        return;
    m_statusMessage = message;
    emit statusMessageChanged();
}

QString NavidromeController::effectiveServerId(const QString &serverId) const {
    return serverId.isEmpty() ? m_activeServerId : serverId;
}

void NavidromeController::setActiveTab(const QString &tab) {
    if (m_activeTab == tab || tab.isEmpty())
        return;
    m_activeTab = tab;
    emit activeTabChanged();
    if (!configured())
        return;
    if (tab == QLatin1String("albums") && m_albums.isEmpty())
        loadAlbums(true);
    else if (tab == QLatin1String("artists") && m_artists.isEmpty())
        loadArtists();
    else if (tab == QLatin1String("playlists") && m_playlists.isEmpty())
        loadPlaylists();
    else if (tab == QLatin1String("starred") && m_starredSongs.isEmpty() && m_starredAlbums.isEmpty() &&
             m_starredArtists.isEmpty())
        loadStarred();
    else if (tab == QLatin1String("random") && m_randomSongs.isEmpty())
        loadRandomSongs();
}

void NavidromeController::setAlbumListType(const QString &type) {
    if (m_albumListType == type || type.isEmpty())
        return;
    m_albumListType = type;
    emit albumListTypeChanged();
    if (configured())
        loadAlbums(true);
}

void NavidromeController::setSearchText(const QString &text) {
    if (m_searchText == text)
        return;
    m_searchText = text;
    emit searchTextChanged();
}

void NavidromeController::clearFeedback() {
    setError({});
    setStatusMessage({});
    if (m_testConnected) {
        m_testConnected = false;
        emit testStateChanged();
    }
    if (m_uploadTestConnected || !m_uploadTestMessage.isEmpty()) {
        m_uploadTestConnected = false;
        m_uploadTestMessage.clear();
        emit uploadTestStateChanged();
    }
}

void NavidromeController::refreshServers() {
    send(
        QStringLiteral("navidrome.servers.list"), {},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            applyServerSummary(data);
        },
        false);
}

void NavidromeController::saveServer(const QVariantMap &server) {
    if (m_saving)
        return;
    m_saving = true;
    emit savingChanged();
    clearFeedback();
    send(
        QStringLiteral("navidrome.servers.save"), QJsonObject::fromVariantMap(server),
        [this](const QJsonObject &data, const QString &err) {
            m_saving = false;
            emit savingChanged();
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            applyServerSummary(data);
            setStatusMessage(QStringLiteral("navidrome_server_saved"));
            refreshHome();
            refreshCurrentView();
        },
        false);
}

void NavidromeController::removeServer(const QString &id) {
    if (m_saving || id.isEmpty())
        return;
    m_saving = true;
    emit savingChanged();
    clearFeedback();
    send(
        QStringLiteral("navidrome.servers.remove"), {{QStringLiteral("id"), id}},
        [this](const QJsonObject &data, const QString &err) {
            m_saving = false;
            emit savingChanged();
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            applyServerSummary(data);
        },
        false);
}

void NavidromeController::activateServer(const QString &id) {
    if (id.isEmpty() || id == m_activeServerId)
        return;
    clearFeedback();
    send(
        QStringLiteral("navidrome.servers.activate"), {{QStringLiteral("id"), id}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            applyServerSummary(data);
            closeDetail();
            refreshHome();
            refreshCurrentView();
        },
        false);
}

void NavidromeController::testServer(const QVariantMap &server) {
    if (m_testing)
        return;
    m_testing = true;
    m_testConnected = false;
    emit testingChanged();
    emit testStateChanged();
    setError({});
    setStatusMessage({});
    send(
        QStringLiteral("navidrome.servers.test"), QJsonObject::fromVariantMap(server),
        [this](const QJsonObject &, const QString &err) {
            m_testing = false;
            emit testingChanged();
            if (!err.isEmpty()) {
                m_testConnected = false;
                emit testStateChanged();
                setError(err);
                return;
            }
            m_testConnected = true;
            emit testStateChanged();
            setStatusMessage(QStringLiteral("navidrome_test_success"));
        },
        false);
}

void NavidromeController::loadAlbums(bool reset) {
    if (!configured())
        return;
    const quint64 gen = ++m_albumsGen;
    const int offset = reset ? 0 : m_albums.size();
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.albums"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("type"), m_albumListType},
         {QStringLiteral("offset"), offset},
         {QStringLiteral("size"), kAlbumPageSize}},
        [this, gen, reset](const QJsonObject &data, const QString &err) {
            if (gen != m_albumsGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            const auto page = toVariantList(data.value(QStringLiteral("albums")).toArray());
            if (reset)
                m_albums = page;
            else
                m_albums.append(page);
            m_albumsHasMore = (page.size() >= kAlbumPageSize);
            emit albumsChanged();
        },
        false);
}

void NavidromeController::openAlbum(const QString &albumId, const QString &serverId) {
    if (albumId.isEmpty())
        return;
    const quint64 gen = ++m_detailGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.album"),
        {{QStringLiteral("server_id"), effectiveServerId(serverId)}, {QStringLiteral("id"), albumId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_detailGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_detailKind = QStringLiteral("album");
            m_detailData = data.value(QStringLiteral("album")).toObject().toVariantMap();
            emit detailChanged();
        },
        false);
}

void NavidromeController::loadArtists() {
    if (!configured())
        return;
    const quint64 gen = ++m_artistsGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.artists"), {{QStringLiteral("server_id"), m_activeServerId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_artistsGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_artists = toVariantList(data.value(QStringLiteral("artists")).toArray());
            emit artistsChanged();
        },
        false);
}

void NavidromeController::openArtist(const QString &artistId, const QString &serverId) {
    if (artistId.isEmpty())
        return;
    const quint64 gen = ++m_detailGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.artist"),
        {{QStringLiteral("server_id"), effectiveServerId(serverId)}, {QStringLiteral("id"), artistId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_detailGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_detailKind = QStringLiteral("artist");
            m_detailData = data.value(QStringLiteral("artist")).toObject().toVariantMap();
            emit detailChanged();
        },
        false);
}

void NavidromeController::loadPlaylists() {
    if (!configured())
        return;
    const quint64 gen = ++m_playlistsGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.playlists"), {{QStringLiteral("server_id"), m_activeServerId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_playlistsGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_playlists = toVariantList(data.value(QStringLiteral("playlists")).toArray());
            emit playlistsChanged();
        },
        false);
}

void NavidromeController::openPlaylist(const QString &playlistId, const QString &serverId) {
    if (playlistId.isEmpty())
        return;
    const quint64 gen = ++m_detailGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.playlist"),
        {{QStringLiteral("server_id"), effectiveServerId(serverId)}, {QStringLiteral("id"), playlistId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_detailGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_detailKind = QStringLiteral("playlist");
            m_detailData = data.value(QStringLiteral("playlist")).toObject().toVariantMap();
            emit detailChanged();
        },
        false);
}

void NavidromeController::loadStarred() {
    if (!configured())
        return;
    const quint64 gen = ++m_starredGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.starred"), {{QStringLiteral("server_id"), m_activeServerId}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_starredGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_starredSongs = toVariantList(data.value(QStringLiteral("songs")).toArray());
            m_starredAlbums = toVariantList(data.value(QStringLiteral("albums")).toArray());
            m_starredArtists = toVariantList(data.value(QStringLiteral("artists")).toArray());
            emit starredChanged();
        },
        false);
}

void NavidromeController::loadRandomSongs(int size) {
    if (!configured())
        return;
    const quint64 gen = ++m_randomGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.random"),
        {{QStringLiteral("server_id"), m_activeServerId}, {QStringLiteral("size"), size}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_randomGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_randomSongs = toVariantList(data.value(QStringLiteral("songs")).toArray());
            emit randomSongsChanged();
        },
        false);
}

void NavidromeController::search(const QString &query) {
    if (!query.isNull())
        setSearchText(query);
    if (!configured())
        return;
    const QString trimmed = m_searchText.trimmed();
    if (trimmed.isEmpty()) {
        ++m_searchGen;
        m_searchSongs.clear();
        m_searchAlbums.clear();
        m_searchArtists.clear();
        emit searchResultsChanged();
        return;
    }
    const quint64 gen = ++m_searchGen;
    setBusy(true);
    setError({});
    send(
        QStringLiteral("navidrome.search"),
        {{QStringLiteral("server_id"), m_activeServerId}, {QStringLiteral("query"), trimmed}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_searchGen)
                return;
            setBusy(false);
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            m_searchSongs = toVariantList(data.value(QStringLiteral("songs")).toArray());
            m_searchAlbums = toVariantList(data.value(QStringLiteral("albums")).toArray());
            m_searchArtists = toVariantList(data.value(QStringLiteral("artists")).toArray());
            emit searchResultsChanged();
        },
        false);
}

void NavidromeController::refreshHome() {
    if (!configured())
        return;
    const quint64 gen = ++m_homeGen;
    send(
        QStringLiteral("navidrome.albums"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("type"), QStringLiteral("newest")},
         {QStringLiteral("offset"), 0},
         {QStringLiteral("size"), 6}},
        [this, gen](const QJsonObject &data, const QString &err) {
            if (gen != m_homeGen || !err.isEmpty())
                return;
            m_homeAlbums = toVariantList(data.value(QStringLiteral("albums")).toArray());
            emit homeAlbumsChanged();
        },
        false);
}

void NavidromeController::refreshCurrentView() {
    if (!configured())
        return;
    if (m_detailKind == QLatin1String("album"))
        openAlbum(m_detailData.value(QStringLiteral("id")).toString(),
                  m_detailData.value(QStringLiteral("server_id")).toString());
    else if (m_detailKind == QLatin1String("artist"))
        openArtist(m_detailData.value(QStringLiteral("id")).toString(),
                   m_detailData.value(QStringLiteral("server_id")).toString());
    else if (m_detailKind == QLatin1String("playlist"))
        openPlaylist(m_detailData.value(QStringLiteral("id")).toString(),
                     m_detailData.value(QStringLiteral("server_id")).toString());

    if (m_activeTab == QLatin1String("albums"))
        loadAlbums(true);
    else if (m_activeTab == QLatin1String("artists"))
        loadArtists();
    else if (m_activeTab == QLatin1String("playlists"))
        loadPlaylists();
    else if (m_activeTab == QLatin1String("starred"))
        loadStarred();
    else if (m_activeTab == QLatin1String("random"))
        loadRandomSongs();
    else if (m_activeTab == QLatin1String("search") && !m_searchText.trimmed().isEmpty())
        search(m_searchText);
}

void NavidromeController::closeDetail() {
    if (m_detailKind.isEmpty() && m_detailData.isEmpty())
        return;
    ++m_detailGen;
    m_detailKind.clear();
    m_detailData.clear();
    emit detailChanged();
}

void NavidromeController::updateStarredFlagInLists(const QString &kind, const QString &itemId, bool starred) {
    if (kind == QLatin1String("song")) {
        m_starredSongs = setStarInTrackList(m_starredSongs, itemId, starred);
        m_randomSongs = setStarInTrackList(m_randomSongs, itemId, starred);
        m_searchSongs = setStarInTrackList(m_searchSongs, itemId, starred);
        if (m_detailKind == QLatin1String("album")) {
            m_detailData.insert(QStringLiteral("songs"),
                                setStarInTrackList(m_detailData.value(QStringLiteral("songs")).toList(), itemId, starred));
            emit detailChanged();
        } else if (m_detailKind == QLatin1String("playlist")) {
            m_detailData.insert(
                QStringLiteral("entries"),
                setStarInTrackList(m_detailData.value(QStringLiteral("entries")).toList(), itemId, starred));
            emit detailChanged();
        }
        emit randomSongsChanged();
        emit searchResultsChanged();
        emit starredChanged();
    } else if (kind == QLatin1String("album")) {
        m_albums = setStarInTrackList(m_albums, itemId, starred);
        m_starredAlbums = setStarInTrackList(m_starredAlbums, itemId, starred);
        m_searchAlbums = setStarInTrackList(m_searchAlbums, itemId, starred);
        m_homeAlbums = setStarInTrackList(m_homeAlbums, itemId, starred);
        if (m_detailKind == QLatin1String("album") &&
            m_detailData.value(QStringLiteral("id")).toString() == itemId) {
            m_detailData.insert(QStringLiteral("starred"), starred);
            emit detailChanged();
        }
        emit albumsChanged();
        emit homeAlbumsChanged();
        emit searchResultsChanged();
        emit starredChanged();
    } else if (kind == QLatin1String("artist")) {
        m_artists = setStarInTrackList(m_artists, itemId, starred);
        m_starredArtists = setStarInTrackList(m_starredArtists, itemId, starred);
        m_searchArtists = setStarInTrackList(m_searchArtists, itemId, starred);
        if (m_detailKind == QLatin1String("artist") &&
            m_detailData.value(QStringLiteral("id")).toString() == itemId) {
            m_detailData.insert(QStringLiteral("starred"), starred);
            emit detailChanged();
        }
        emit artistsChanged();
        emit searchResultsChanged();
        emit starredChanged();
    }
}

void NavidromeController::toggleStar(const QString &kind, const QString &itemId, bool starred,
                                     const QString &serverId) {
    if (itemId.isEmpty())
        return;
    const QString targetServer = effectiveServerId(serverId);
    send(
        QStringLiteral("navidrome.star"),
        {{QStringLiteral("server_id"), targetServer},
         {QStringLiteral("kind"), kind},
         {QStringLiteral("id"), itemId},
         {QStringLiteral("starred"), starred}},
        [this, kind, itemId, starred](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            updateStarredFlagInLists(kind, itemId, starred);
            if (m_activeTab == QLatin1String("starred"))
                loadStarred();
        },
        false);
}

void NavidromeController::createPlaylist(const QString &name, const QVariantList &songIds) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return;
    QJsonArray ids;
    for (const auto &v : songIds)
        ids.append(v.toString());
    send(
        QStringLiteral("navidrome.playlist.create"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("name"), trimmed},
         {QStringLiteral("song_ids"), ids}},
        [this](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            loadPlaylists();
        },
        false);
}

void NavidromeController::renamePlaylist(const QString &playlistId, const QString &name, const QString &serverId) {
    const QString trimmed = name.trimmed();
    if (playlistId.isEmpty() || trimmed.isEmpty())
        return;
    const QString srv = effectiveServerId(serverId);
    send(
        QStringLiteral("navidrome.playlist.update"),
        {{QStringLiteral("server_id"), srv}, {QStringLiteral("id"), playlistId}, {QStringLiteral("name"), trimmed}},
        [this, playlistId, srv](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            loadPlaylists();
            if (m_detailKind == QLatin1String("playlist") &&
                m_detailData.value(QStringLiteral("id")).toString() == playlistId)
                openPlaylist(playlistId, srv);
        },
        false);
}

void NavidromeController::addSongsToServerPlaylist(const QString &playlistId, const QVariantList &songIds,
                                                   const QString &serverId) {
    if (playlistId.isEmpty() || songIds.isEmpty())
        return;
    QJsonArray ids;
    for (const auto &v : songIds)
        ids.append(v.toString());
    const QString srv = effectiveServerId(serverId);
    send(
        QStringLiteral("navidrome.playlist.update"),
        {{QStringLiteral("server_id"), srv},
         {QStringLiteral("id"), playlistId},
         {QStringLiteral("add_song_ids"), ids}},
        [this, playlistId, srv](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            loadPlaylists();
            if (m_detailKind == QLatin1String("playlist") &&
                m_detailData.value(QStringLiteral("id")).toString() == playlistId)
                openPlaylist(playlistId, srv);
        },
        false);
}

void NavidromeController::removeSongFromServerPlaylist(const QString &playlistId, int index,
                                                       const QString &serverId) {
    if (playlistId.isEmpty() || index < 0)
        return;
    const QString srv = effectiveServerId(serverId);
    send(
        QStringLiteral("navidrome.playlist.update"),
        {{QStringLiteral("server_id"), srv},
         {QStringLiteral("id"), playlistId},
         {QStringLiteral("remove_indexes"), QJsonArray{index}}},
        [this, playlistId, srv](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            loadPlaylists();
            if (m_detailKind == QLatin1String("playlist") &&
                m_detailData.value(QStringLiteral("id")).toString() == playlistId)
                openPlaylist(playlistId, srv);
        },
        false);
}

void NavidromeController::deleteServerPlaylist(const QString &playlistId, const QString &serverId) {
    if (playlistId.isEmpty())
        return;
    send(
        QStringLiteral("navidrome.playlist.delete"),
        {{QStringLiteral("server_id"), effectiveServerId(serverId)}, {QStringLiteral("id"), playlistId}},
        [this, playlistId](const QJsonObject &, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (m_detailKind == QLatin1String("playlist") &&
                m_detailData.value(QStringLiteral("id")).toString() == playlistId)
                closeDetail();
            loadPlaylists();
        },
        false);
}

void NavidromeController::playSongs(const QVariantList &songs, int startIndex) {
    if (songs.isEmpty())
        return;
    send(QStringLiteral("navidrome.play"),
         {{QStringLiteral("songs"), toJsonArray(songs)}, {QStringLiteral("start_index"), startIndex}});
}

void NavidromeController::playAlbum(const QString &albumId, const QString &serverId) {
    if (albumId.isEmpty())
        return;
    send(
        QStringLiteral("navidrome.album"),
        {{QStringLiteral("server_id"), effectiveServerId(serverId)}, {QStringLiteral("id"), albumId}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            const auto songs = toVariantList(data.value(QStringLiteral("album"))
                                                 .toObject()
                                                 .value(QStringLiteral("songs"))
                                                 .toArray());
            if (!songs.isEmpty())
                playSongs(songs, 0);
        });
}

void NavidromeController::playRandomNow(int size) {
    if (!configured())
        return;
    send(
        QStringLiteral("navidrome.random"),
        {{QStringLiteral("server_id"), m_activeServerId}, {QStringLiteral("size"), size}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            const auto songs = toVariantList(data.value(QStringLiteral("songs")).toArray());
            m_randomSongs = songs;
            emit randomSongsChanged();
            if (!songs.isEmpty())
                playSongs(songs, 0);
        });
}

void NavidromeController::enqueueSongs(const QVariantList &songs, bool playNext) {
    if (songs.isEmpty())
        return;
    send(QStringLiteral("navidrome.enqueue"),
         {{QStringLiteral("songs"), toJsonArray(songs)}, {QStringLiteral("play_next"), playNext}});
}

void NavidromeController::addSongsToLocalPlaylist(int playlistId, const QVariantList &songs) {
    if (playlistId <= 0 || songs.isEmpty())
        return;
    send(QStringLiteral("navidrome.add_to_playlist"),
         {{QStringLiteral("playlist_id"), playlistId}, {QStringLiteral("songs"), toJsonArray(songs)}});
}

void NavidromeController::downloadSong(const QVariantMap &song) {
    const QString trackKey = song.value(QStringLiteral("track_id")).toString();
    send(
        QStringLiteral("navidrome.download"), {{QStringLiteral("song"), QJsonObject::fromVariantMap(song)}},
        [this, trackKey](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (!trackKey.isEmpty()) {
                QVariantMap entry = m_downloads.value(trackKey).toMap();
                entry.insert(QStringLiteral("task"), data.value(QStringLiteral("task")).toString());
                if (!entry.contains(QStringLiteral("state")))
                    entry.insert(QStringLiteral("state"), QStringLiteral("running"));
                m_downloads.insert(trackKey, entry);
                emit downloadsChanged();
            }
        });
}

void NavidromeController::cancelDownload(const QString &taskId) {
    if (taskId.isEmpty())
        return;
    send(QStringLiteral("navidrome.download.cancel"), {{QStringLiteral("task"), taskId}}, {}, false);
}

void NavidromeController::testUpload(const QVariantMap &server) {
    if (m_testingUpload)
        return;
    m_testingUpload = true;
    m_uploadTestConnected = false;
    m_uploadTestMessage.clear();
    emit testingUploadChanged();
    emit uploadTestStateChanged();

    send(
        QStringLiteral("navidrome.servers.test_upload"), QJsonObject::fromVariantMap(server),
        [this](const QJsonObject &data, const QString &err) {
            m_testingUpload = false;
            emit testingUploadChanged();
            if (!err.isEmpty()) {
                m_uploadTestConnected = false;
                m_uploadTestMessage = err;
                emit uploadTestStateChanged();
                return;
            }
            m_uploadTestConnected = true;
            m_uploadTestMessage = data.value(QStringLiteral("detail")).toString();
            emit uploadTestStateChanged();
        },
        false);
}

void NavidromeController::startScan(const QString &serverId) {
    if (!configured())
        return;
    setError({});
    send(
        QStringLiteral("navidrome.scan.start"), {{QStringLiteral("server_id"), effectiveServerId(serverId)}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            const auto scan = data.value(QStringLiteral("scan")).toObject();
            m_scanning = scan.value(QStringLiteral("scanning")).toBool(false);
            m_scanCount = scan.value(QStringLiteral("count")).toInt(0);
            emit scanStateChanged();
            setStatusMessage(QStringLiteral("navidrome_scan_started"));
        },
        false);
}

void NavidromeController::syncSongs(const QVariantList &songIds, bool triggerScan, bool incremental) {
    if (!configured() || songIds.isEmpty())
        return;
    QJsonArray ids;
    for (const auto &v : songIds) {
        const int id = v.toInt();
        if (id > 0)
            ids.append(id);
    }
    if (ids.isEmpty())
        return;
    setError({});
    m_syncDismissed = false;
    emit syncDismissedChanged();
    send(
        QStringLiteral("navidrome.sync.start"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("song_ids"), ids},
         {QStringLiteral("upload_missing"), true},
         {QStringLiteral("trigger_scan"), triggerScan},
         {QStringLiteral("incremental"), incremental}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (data.contains(QStringLiteral("sync")))
                applySyncStatus(data.value(QStringLiteral("sync")).toObject(), false);
        },
        false);
}

void NavidromeController::syncAllLocalSongs(bool triggerScan, bool incremental) {
    if (!configured())
        return;
    setError({});
    m_syncDismissed = false;
    emit syncDismissedChanged();
    send(
        QStringLiteral("navidrome.sync.start"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("all_local_songs"), true},
         {QStringLiteral("upload_missing"), true},
         {QStringLiteral("trigger_scan"), triggerScan},
         {QStringLiteral("incremental"), incremental}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (data.contains(QStringLiteral("sync")))
                applySyncStatus(data.value(QStringLiteral("sync")).toObject(), false);
        },
        false);
}

void NavidromeController::syncPlaylists(const QVariantList &playlistIds, bool uploadMissing, bool triggerScan,
                                        bool incremental) {
    if (!configured() || playlistIds.isEmpty())
        return;
    QJsonArray ids;
    for (const auto &v : playlistIds) {
        const int id = v.toInt();
        if (id > 0)
            ids.append(id);
    }
    if (ids.isEmpty())
        return;
    setError({});
    m_syncDismissed = false;
    emit syncDismissedChanged();
    send(
        QStringLiteral("navidrome.sync.start"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("playlist_ids"), ids},
         {QStringLiteral("upload_missing"), uploadMissing},
         {QStringLiteral("trigger_scan"), triggerScan},
         {QStringLiteral("incremental"), incremental}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (data.contains(QStringLiteral("sync")))
                applySyncStatus(data.value(QStringLiteral("sync")).toObject(), false);
        },
        false);
}

void NavidromeController::syncAllPlaylists(bool uploadMissing, bool triggerScan, bool incremental) {
    if (!configured())
        return;
    setError({});
    m_syncDismissed = false;
    emit syncDismissedChanged();
    send(
        QStringLiteral("navidrome.sync.start"),
        {{QStringLiteral("server_id"), m_activeServerId},
         {QStringLiteral("all_playlists"), true},
         {QStringLiteral("upload_missing"), uploadMissing},
         {QStringLiteral("trigger_scan"), triggerScan},
         {QStringLiteral("incremental"), incremental}},
        [this](const QJsonObject &data, const QString &err) {
            if (!err.isEmpty()) {
                setError(err);
                return;
            }
            if (data.contains(QStringLiteral("sync")))
                applySyncStatus(data.value(QStringLiteral("sync")).toObject(), false);
        },
        false);
}

void NavidromeController::cancelSync() {
    const QString task = m_syncStatus.value(QStringLiteral("task")).toString();
    send(QStringLiteral("navidrome.sync.cancel"), {{QStringLiteral("task"), task}}, {}, false);
}

void NavidromeController::dismissSyncBanner() {
    if (m_syncDismissed)
        return;
    m_syncDismissed = true;
    emit syncDismissedChanged();
}
