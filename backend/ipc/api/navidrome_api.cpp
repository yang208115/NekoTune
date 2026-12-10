#include "ipc/api/navidrome_api.h"
#include "ipc/api/api_context.h"

namespace nekotune {
namespace {

QJsonObject uploadJson(const NavidromeUploadConfig &u) {
    return {{"mode", u.mode},
            {"host", u.host},
            {"port", u.port},
            {"username", u.username},
            {"remote_path", u.remotePath},
            {"identity_file", u.identityFile},
            {"webdav_url", u.webdavUrl},
            {"password_saved", u.passwordSaved},
            {"credential_error", u.credentialError},
            {"configured", u.configured()}};
}

QJsonObject scanStatusJson(const NavidromeScanStatus &s) {
    return {{"scanning", s.scanning},
            {"count", s.count},
            {"folder_count", s.folderCount},
            {"last_scan", s.lastScan}};
}

} // namespace

QJsonObject navidromeServerJson(const NavidromeServer &s) {
    return {{"id", s.id},
            {"name", s.name},
            {"base_url", s.baseUrl},
            {"username", s.username},
            {"scrobble_enabled", s.scrobbleEnabled},
            {"password_saved", s.passwordSaved},
            {"active", s.active},
            {"credential_error", s.credentialError},
            {"upload", uploadJson(s.upload)}};
}

QJsonObject navidromeServersPayload(const NavidromeService &service) {
    QJsonArray list;
    for (const auto &s : service.servers())
        list.append(navidromeServerJson(s));
    return {{"servers", list},
            {"active_server_id", service.activeServerId()},
            {"configured", service.configured()}};
}

QJsonObject navidromeSyncStatusJson(const NavidromeSyncStatus &status) {
    return {{"task", status.task},
            {"server_id", status.serverId},
            {"state", status.state},
            {"phase", status.phase},
            {"completed", status.completed},
            {"total", status.total},
            {"uploaded", status.uploaded},
            {"skipped", status.skipped},
            {"matched", status.matched},
            {"failed", status.failed},
            {"playlists_synced", status.playlistsSynced},
            {"scan_count", status.scanCount},
            {"current_item", status.currentItem},
            {"message", status.message},
            {"warnings", QJsonArray::fromStringList(status.warnings)},
            {"unmatched", QJsonArray::fromStringList(status.unmatched)}};
}

namespace {

QJsonObject songJson(const NavidromeSong &s, const NavidromeService &service) {
    const QString rawCover = s.coverUri();
    const QString coverUrl = rawCover.isEmpty() ? QString() : service.resolveCoverUrl(rawCover);
    return {{"server_id", s.serverId},
            {"id", s.id},
            {"track_id", navidromeTrackKey(s.serverId, s.id)},
            {"title", s.title},
            {"artist", s.artist},
            {"album", s.album},
            {"album_id", s.albumId},
            {"artist_id", s.artistId},
            {"cover_art_id", s.coverArtId},
            {"cover_url", coverUrl},
            {"duration_ms", s.durationMs},
            {"track", s.track},
            {"disc_number", s.discNumber},
            {"year", s.year},
            {"genre", s.genre},
            {"suffix", s.suffix},
            {"content_type", s.contentType},
            {"bit_rate", s.bitRate},
            {"size", s.size},
            {"starred", s.starred},
            {"play_count", s.playCount}};
}

QJsonObject albumJson(const NavidromeAlbum &a, const NavidromeService &service, bool includeSongs = false) {
    const QString rawCover = a.coverUri();
    const QString coverUrl = rawCover.isEmpty() ? QString() : service.resolveCoverUrl(rawCover);
    QJsonObject obj{{"server_id", a.serverId},
                    {"id", a.id},
                    {"name", a.name},
                    {"artist", a.artist},
                    {"artist_id", a.artistId},
                    {"cover_art_id", a.coverArtId},
                    {"cover_url", coverUrl},
                    {"song_count", a.songCount},
                    {"duration_ms", a.durationMs},
                    {"year", a.year},
                    {"genre", a.genre},
                    {"starred", a.starred}};
    if (includeSongs) {
        QJsonArray songs;
        for (const auto &s : a.songs)
            songs.append(songJson(s, service));
        obj.insert("songs", songs);
    }
    return obj;
}

QJsonObject artistJson(const NavidromeArtist &a, const NavidromeService &service, bool includeAlbums = false) {
    const QString rawCover = a.coverUri();
    const QString coverUrl = rawCover.isEmpty() ? QString() : service.resolveCoverUrl(rawCover);
    QJsonObject obj{{"server_id", a.serverId},
                    {"id", a.id},
                    {"name", a.name},
                    {"cover_art_id", a.coverArtId},
                    {"cover_url", coverUrl},
                    {"album_count", a.albumCount},
                    {"starred", a.starred}};
    if (includeAlbums) {
        QJsonArray albums;
        for (const auto &alb : a.albums)
            albums.append(albumJson(alb, service, false));
        obj.insert("albums", albums);
    }
    return obj;
}

QJsonObject playlistJson(const NavidromePlaylist &p, const NavidromeService &service, bool includeEntries = false) {
    const QString rawCover = p.coverUri();
    const QString coverUrl = rawCover.isEmpty() ? QString() : service.resolveCoverUrl(rawCover);
    QJsonObject obj{{"server_id", p.serverId},
                    {"id", p.id},
                    {"name", p.name},
                    {"comment", p.comment},
                    {"owner", p.owner},
                    {"cover_art_id", p.coverArtId},
                    {"cover_url", coverUrl},
                    {"song_count", p.songCount},
                    {"duration_ms", p.durationMs},
                    {"public", p.isPublic}};
    if (includeEntries) {
        QJsonArray entries;
        for (const auto &s : p.entries)
            entries.append(songJson(s, service));
        obj.insert("entries", entries);
    }
    return obj;
}

Result<NavidromeSong> parseInputSong(const QJsonObject &obj, const QString &fallbackServerId) {
    NavidromeSong s;
    s.serverId = obj.value("server_id").toString(fallbackServerId);
    s.id = obj.value("id").toString();
    if (s.id.isEmpty()) {
        if (const auto parsed = parseNavidromeTrackKey(obj.value("track_id").toString())) {
            s.serverId = parsed->first;
            s.id = parsed->second;
        }
    }
    s.title = obj.value("title").toString();
    s.artist = obj.value("artist").toString();
    s.album = obj.value("album").toString();
    s.albumId = obj.value("album_id").toString();
    s.artistId = obj.value("artist_id").toString();
    s.coverArtId = obj.value("cover_art_id").toString();
    s.durationMs = qMax<qint64>(0, obj.value("duration_ms").toInteger());
    s.track = obj.value("track").toInt();
    s.discNumber = obj.value("disc_number").toInt();
    s.year = obj.value("year").toInt();
    s.genre = obj.value("genre").toString();
    if (s.serverId.isEmpty() || s.id.isEmpty() || s.title.isEmpty())
        return failure(QStringLiteral("Each Navidrome song requires server_id, id, and title"));
    return s;
}

Result<QVector<NavidromeSong>> parseInputSongs(const QJsonObject &params, const QString &fallbackServerId) {
    const auto arr = params.value("songs").toArray();
    if (arr.isEmpty() || arr.size() > 2000)
        return failure(QStringLiteral("songs must be a non-empty array of at most 2000 tracks"));
    QVector<NavidromeSong> list;
    list.reserve(arr.size());
    for (const auto &item : arr) {
        const auto parsed = parseInputSong(item.toObject(), fallbackServerId);
        if (!parsed)
            return parsed.error();
        list.append(parsed.value());
    }
    return list;
}

Result<NavidromeServerUpdate> parseServerUpdate(const QJsonObject &params, bool allowIncompleteServer) {
    if (!allowIncompleteServer && (!params.value("base_url").isString() || !params.value("username").isString()))
        return failure(QStringLiteral("base_url and username must be strings"));
    if (params.contains("password") && !params.value("password").isString())
        return failure(QStringLiteral("password must be a string"));
    NavidromeServerUpdate update;
    update.id = params.value("id").toString();
    update.name = params.value("name").toString();
    update.baseUrl = params.value("base_url").toString();
    update.username = params.value("username").toString();
    if (params.contains("password") && !params.value("password").toString().isEmpty())
        update.password = params.value("password").toString();
    update.scrobbleEnabled = params.value("scrobble_enabled").toBool(true);
    update.activate = params.value("activate").toBool(true);
    if (params.contains("upload")) {
        if (!params.value("upload").isObject())
            return failure(QStringLiteral("upload must be an object"));
        const auto uObj = params.value("upload").toObject();
        NavidromeUploadConfig u;
        u.mode = uObj.value("mode").toString();
        u.host = uObj.value("host").toString();
        u.port = uObj.value("port").toInt(0);
        u.username = uObj.value("username").toString();
        u.remotePath = uObj.value("remote_path").toString();
        u.identityFile = uObj.value("identity_file").toString();
        u.webdavUrl = uObj.value("webdav_url").toString();
        update.upload = u;
        if (uObj.contains("password")) {
            if (!uObj.value("password").isString())
                return failure(QStringLiteral("upload.password must be a string"));
            const QString pw = uObj.value("password").toString();
            if (!pw.isEmpty())
                update.uploadPassword = pw;
        }
        update.clearUploadPassword = uObj.value("clear_password").toBool(false);
    }
    return update;
}

} // namespace

void registerNavidromeApi(IpcRouter &router, ApiContext &api) {
    router.registerMethod(
        "navidrome.servers.list",
        [&api](const QJsonObject &, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            done(success(navidromeServersPayload(*api.navidrome)));
        },
        false);

    router.registerMethod(
        "navidrome.servers.save",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto update = parseServerUpdate(params, false);
            if (!update)
                return done(error(update.error()));
            const auto saved = api.navidrome->saveServer(update.value());
            if (!saved)
                return done(error(saved.error()));
            auto payload = navidromeServersPayload(*api.navidrome);
            payload.insert("server", navidromeServerJson(saved.value()));
            done(success(payload));
        },
        false);

    router.registerMethod(
        "navidrome.servers.remove",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString id = params.value("id").toString();
            const auto res = api.navidrome->removeServer(id);
            done(res ? success(navidromeServersPayload(*api.navidrome)) : error(res.error()));
        },
        false);

    router.registerMethod(
        "navidrome.servers.activate",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString id = params.value("id").toString();
            const auto res = api.navidrome->activateServer(id);
            done(res ? success(navidromeServersPayload(*api.navidrome)) : error(res.error()));
        },
        false);

    router.registerMethod(
        "navidrome.servers.test",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto update = parseServerUpdate(params, false);
            if (!update)
                return done(error(update.error()));
            api.navidrome->testServer(update.value(), [done](Result<NavidromePingInfo> res) {
                if (!res)
                    return done(error(res.error()));
                const auto &info = res.value();
                done(success({{"connected", true},
                              {"server_id", info.serverId},
                              {"version", info.version},
                              {"type", info.type},
                              {"server_version", info.serverVersion},
                              {"open_subsonic", info.openSubsonic}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.servers.test_upload",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto update = parseServerUpdate(params, true);
            if (!update)
                return done(error(update.error()));
            api.navidrome->testUpload(update.value(), [done](Result<NavidromeUploadTestInfo> res) {
                if (!res)
                    return done(error(res.error()));
                done(success({{"connected", true}, {"mode", res.value().mode}, {"detail", res.value().detail}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.scan.start",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            api.navidrome->startScan(params.value("server_id").toString(), [done](Result<NavidromeScanStatus> res) {
                done(res ? success({{"scan", scanStatusJson(res.value())}}) : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.scan.status",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            api.navidrome->scanStatus(params.value("server_id").toString(), [done](Result<NavidromeScanStatus> res) {
                done(res ? success({{"scan", scanStatusJson(res.value())}}) : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.sync.status",
        [&api](const QJsonObject &, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            done(success({{"sync", navidromeSyncStatusJson(api.navidrome->syncStatus())}}));
        },
        false);

    router.registerMethod(
        "navidrome.sync.start",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            NavidromeSyncRequest req;
            req.serverId = params.value("server_id").toString();
            req.allLocalSongs = params.value("all_local_songs").toBool(false);
            req.allPlaylists = params.value("all_playlists").toBool(false);
            req.uploadMissing = params.value("upload_missing").toBool(true);
            req.triggerScan = params.value("trigger_scan").toBool(true);
            req.incremental = params.value("incremental").toBool(true);
            for (const auto &v : params.value("song_ids").toArray()) {
                if (!positiveId(v))
                    return done(error(failure(QStringLiteral("Invalid song_id in song_ids"))));
                req.songIds.append(v.toInt());
            }
            for (const auto &v : params.value("playlist_ids").toArray()) {
                if (!positiveId(v))
                    return done(error(failure(QStringLiteral("Invalid playlist_id in playlist_ids"))));
                req.playlistIds.append(v.toInt());
            }
            const auto started = api.navidrome->startSync(req);
            done(started ? success({{"sync", navidromeSyncStatusJson(started.value())}}) : error(started.error()));
        },
        false);

    router.registerMethod(
        "navidrome.sync.cancel",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            done(response(api.navidrome->cancelSync(params.value("task").toString())));
        },
        false);

    router.registerMethod(
        "navidrome.albums",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString type = params.value("type").toString(QStringLiteral("newest"));
            const int offset = qMax(0, params.value("offset").toInt(0));
            const int size = qBound(1, params.value("size").toInt(30), 200);
            api.navidrome->albums(serverId, type, offset, size, [&api, done](Result<QVector<NavidromeAlbum>> res) {
                if (!res)
                    return done(error(res.error()));
                QJsonArray items;
                for (const auto &alb : res.value())
                    items.append(albumJson(alb, *api.navidrome, false));
                done(success({{"albums", items}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.album",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString id = params.value("id").toString();
            if (id.isEmpty())
                return done(error(failure(QStringLiteral("Album id is required"))));
            api.navidrome->album(serverId, id, [&api, done](Result<NavidromeAlbum> res) {
                done(res ? success({{"album", albumJson(res.value(), *api.navidrome, true)}}) : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.artists",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            api.navidrome->artists(serverId, [&api, done](Result<QVector<NavidromeArtist>> res) {
                if (!res)
                    return done(error(res.error()));
                QJsonArray items;
                for (const auto &art : res.value())
                    items.append(artistJson(art, *api.navidrome, false));
                done(success({{"artists", items}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.artist",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString id = params.value("id").toString();
            if (id.isEmpty())
                return done(error(failure(QStringLiteral("Artist id is required"))));
            api.navidrome->artist(serverId, id, [&api, done](Result<NavidromeArtist> res) {
                done(res ? success({{"artist", artistJson(res.value(), *api.navidrome, true)}}) : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.playlists",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            api.navidrome->playlists(serverId, [&api, done](Result<QVector<NavidromePlaylist>> res) {
                if (!res)
                    return done(error(res.error()));
                QJsonArray items;
                for (const auto &pl : res.value())
                    items.append(playlistJson(pl, *api.navidrome, false));
                done(success({{"playlists", items}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.playlist",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString id = params.value("id").toString();
            if (id.isEmpty())
                return done(error(failure(QStringLiteral("Playlist id is required"))));
            api.navidrome->playlist(serverId, id, [&api, done](Result<NavidromePlaylist> res) {
                done(res ? success({{"playlist", playlistJson(res.value(), *api.navidrome, true)}})
                         : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.starred",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            api.navidrome->starred(serverId, [&api, done](Result<NavidromeStarred> res) {
                if (!res)
                    return done(error(res.error()));
                QJsonArray songs, albums, artists;
                for (const auto &s : res.value().songs)
                    songs.append(songJson(s, *api.navidrome));
                for (const auto &a : res.value().albums)
                    albums.append(albumJson(a, *api.navidrome, false));
                for (const auto &art : res.value().artists)
                    artists.append(artistJson(art, *api.navidrome, false));
                done(success({{"songs", songs}, {"albums", albums}, {"artists", artists}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.random",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const int size = qBound(1, params.value("size").toInt(30), 200);
            api.navidrome->randomSongs(serverId, size, [&api, done](Result<QVector<NavidromeSong>> res) {
                if (!res)
                    return done(error(res.error()));
                QJsonArray songs;
                for (const auto &s : res.value())
                    songs.append(songJson(s, *api.navidrome));
                done(success({{"songs", songs}}));
            });
        },
        false);

    router.registerMethod(
        "navidrome.search",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString query = params.value("query").toString();
            const int songCount = qBound(0, params.value("song_count").toInt(40), 200);
            const int albumCount = qBound(0, params.value("album_count").toInt(24), 200);
            const int artistCount = qBound(0, params.value("artist_count").toInt(24), 200);
            api.navidrome->search(serverId, query, songCount, albumCount, artistCount,
                                  [&api, done](Result<NavidromeSearchResult> res) {
                                      if (!res)
                                          return done(error(res.error()));
                                      QJsonArray songs, albums, artists;
                                      for (const auto &s : res.value().songs)
                                          songs.append(songJson(s, *api.navidrome));
                                      for (const auto &a : res.value().albums)
                                          albums.append(albumJson(a, *api.navidrome, false));
                                      for (const auto &art : res.value().artists)
                                          artists.append(artistJson(art, *api.navidrome, false));
                                      done(success({{"songs", songs}, {"albums", albums}, {"artists", artists}}));
                                  });
        },
        false);

    router.registerMethod(
        "navidrome.star",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString kind = params.value("kind").toString(QStringLiteral("song"));
            const QString itemId = params.value("id").toString();
            const bool starred = params.value("starred").toBool(true);
            if (itemId.isEmpty())
                return done(error(failure(QStringLiteral("Item id is required"))));
            api.navidrome->setStarred(serverId, kind, itemId, starred,
                                      [done](Result<void> res) { done(response(res)); });
        },
        false);

    router.registerMethod(
        "navidrome.playlist.create",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString name = params.value("name").toString().trimmed();
            if (name.isEmpty())
                return done(error(failure(QStringLiteral("Playlist name is required"))));
            QStringList songIds;
            for (const auto &item : params.value("song_ids").toArray()) {
                const QString sid = item.toString();
                if (!sid.isEmpty())
                    songIds.append(sid);
            }
            api.navidrome->createPlaylist(serverId, name, songIds, [&api, done](Result<NavidromePlaylist> res) {
                done(res ? success({{"playlist", playlistJson(res.value(), *api.navidrome, true)}})
                         : error(res.error()));
            });
        },
        false);

    router.registerMethod(
        "navidrome.playlist.update",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            NavidromePlaylistUpdate update;
            update.playlistId = params.value("id").toString();
            if (update.playlistId.isEmpty())
                return done(error(failure(QStringLiteral("Playlist id is required"))));
            if (params.contains("name")) {
                const QString name = params.value("name").toString().trimmed();
                if (name.isEmpty())
                    return done(error(failure(QStringLiteral("Playlist name cannot be empty"))));
                update.name = name;
            }
            if (params.contains("comment"))
                update.comment = params.value("comment").toString();
            if (params.contains("public"))
                update.isPublic = params.value("public").toBool();
            for (const auto &v : params.value("add_song_ids").toArray()) {
                const QString sid = v.toString();
                if (!sid.isEmpty())
                    update.songIdsToAdd.append(sid);
            }
            for (const auto &v : params.value("remove_indexes").toArray()) {
                if (v.isDouble())
                    update.songIndexesToRemove.append(v.toInt());
            }
            api.navidrome->updatePlaylist(serverId, update, [done](Result<void> res) { done(response(res)); });
        },
        false);

    router.registerMethod(
        "navidrome.playlist.delete",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const QString serverId = params.value("server_id").toString();
            const QString playlistId = params.value("id").toString();
            if (playlistId.isEmpty())
                return done(error(failure(QStringLiteral("Playlist id is required"))));
            api.navidrome->deletePlaylist(serverId, playlistId, [done](Result<void> res) { done(response(res)); });
        },
        false);

    router.registerMethod(
        "navidrome.play",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto songs = parseInputSongs(params, api.navidrome->activeServerId());
            if (!songs)
                return done(error(songs.error()));
            const int startIndex = params.value("start_index").toInt(0);
            done(response(api.navidrome->playSongs(songs.value(), startIndex)));
        },
        true);

    router.registerMethod(
        "navidrome.enqueue",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto songs = parseInputSongs(params, api.navidrome->activeServerId());
            if (!songs)
                return done(error(songs.error()));
            done(response(api.navidrome->enqueueSongs(songs.value(), params.value("play_next").toBool(false))));
        },
        true);

    router.registerMethod(
        "navidrome.add_to_playlist",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto playlistId = requiredId(params, QStringLiteral("playlist_id"));
            if (!playlistId)
                return done(error(playlistId.error()));
            const auto songs = parseInputSongs(params, api.navidrome->activeServerId());
            if (!songs)
                return done(error(songs.error()));
            done(response(api.navidrome->addSongsToPlaylist(playlistId.value(), songs.value())));
        },
        true);

    router.registerMethod(
        "navidrome.download",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            const auto song = parseInputSong(params.value("song").toObject(), api.navidrome->activeServerId());
            if (!song)
                return done(error(song.error()));
            done(success({{"task", api.navidrome->downloadSong(song.value())}}));
        },
        false);

    router.registerMethod(
        "navidrome.download.cancel",
        [&api](const QJsonObject &params, auto done) {
            if (!api.navidrome)
                return done(error(failure(QStringLiteral("Navidrome service unavailable"))));
            done(response(api.navidrome->cancelDownload(params.value("task").toString())));
        },
        false);
}

} // namespace nekotune
