#include "infrastructure/navidrome/subsonic_client.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QRegularExpression>

namespace nekotune {
namespace {

constexpr int kApiTimeoutMs = 15'000;
constexpr auto kSubsonicApiVersion = "1.16.1";
constexpr auto kSubsonicClientName = "NekoTune";

QString randomSalt() {
    static const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    QString salt;
    salt.reserve(12);
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < 12; ++i)
        salt.append(QLatin1Char(alphabet[rng->bounded(int(sizeof(alphabet) - 1))]));
    return salt;
}

QString formatTimestampMs(qint64 ms) {
    const qint64 clamped = qMax<qint64>(0, ms);
    const qint64 minutes = clamped / 60000;
    const qint64 seconds = (clamped % 60000) / 1000;
    const qint64 centis = (clamped % 1000) / 10;
    return QStringLiteral("[%1:%2.%3]")
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'))
        .arg(centis, 2, 10, QLatin1Char('0'));
}

NavidromeSong parseSong(const QString &serverId, const QJsonObject &obj) {
    NavidromeSong song;
    song.serverId = serverId;
    song.id = obj.value(QStringLiteral("id")).toString();
    song.title = obj.value(QStringLiteral("title")).toString();
    song.artist = obj.value(QStringLiteral("artist")).toString();
    song.album = obj.value(QStringLiteral("album")).toString();
    song.albumId = obj.value(QStringLiteral("albumId")).toString();
    song.artistId = obj.value(QStringLiteral("artistId")).toString();
    song.coverArtId = obj.value(QStringLiteral("coverArt")).toString();
    if (song.coverArtId.isEmpty())
        song.coverArtId = song.albumId;
    song.durationMs = qMax<qint64>(0, obj.value(QStringLiteral("duration")).toInteger() * 1000);
    song.track = obj.value(QStringLiteral("track")).toInt();
    song.discNumber = obj.value(QStringLiteral("discNumber")).toInt();
    song.year = obj.value(QStringLiteral("year")).toInt();
    song.genre = obj.value(QStringLiteral("genre")).toString();
    song.suffix = obj.value(QStringLiteral("suffix")).toString();
    song.contentType = obj.value(QStringLiteral("contentType")).toString();
    song.bitRate = obj.value(QStringLiteral("bitRate")).toInteger();
    song.size = obj.value(QStringLiteral("size")).toInteger();
    song.starred = !obj.value(QStringLiteral("starred")).toString().isEmpty();
    song.playCount = obj.value(QStringLiteral("playCount")).toInt();
    return song;
}

NavidromeAlbum parseAlbum(const QString &serverId, const QJsonObject &obj) {
    NavidromeAlbum album;
    album.serverId = serverId;
    album.id = obj.value(QStringLiteral("id")).toString();
    album.name = obj.value(QStringLiteral("name")).toString();
    if (album.name.isEmpty())
        album.name = obj.value(QStringLiteral("title")).toString();
    album.artist = obj.value(QStringLiteral("artist")).toString();
    album.artistId = obj.value(QStringLiteral("artistId")).toString();
    album.coverArtId = obj.value(QStringLiteral("coverArt")).toString();
    if (album.coverArtId.isEmpty())
        album.coverArtId = album.id;
    album.songCount = obj.value(QStringLiteral("songCount")).toInt();
    album.durationMs = qMax<qint64>(0, obj.value(QStringLiteral("duration")).toInteger() * 1000);
    album.year = obj.value(QStringLiteral("year")).toInt();
    album.genre = obj.value(QStringLiteral("genre")).toString();
    album.starred = !obj.value(QStringLiteral("starred")).toString().isEmpty();
    for (const auto &item : obj.value(QStringLiteral("song")).toArray())
        album.songs.append(parseSong(serverId, item.toObject()));
    return album;
}

NavidromeArtist parseArtist(const QString &serverId, const QJsonObject &obj) {
    NavidromeArtist artist;
    artist.serverId = serverId;
    artist.id = obj.value(QStringLiteral("id")).toString();
    artist.name = obj.value(QStringLiteral("name")).toString();
    artist.coverArtId = obj.value(QStringLiteral("coverArt")).toString();
    artist.albumCount = obj.value(QStringLiteral("albumCount")).toInt();
    artist.starred = !obj.value(QStringLiteral("starred")).toString().isEmpty();
    for (const auto &item : obj.value(QStringLiteral("album")).toArray())
        artist.albums.append(parseAlbum(serverId, item.toObject()));
    return artist;
}

NavidromePlaylist parsePlaylist(const QString &serverId, const QJsonObject &obj) {
    NavidromePlaylist playlist;
    playlist.serverId = serverId;
    playlist.id = obj.value(QStringLiteral("id")).toString();
    playlist.name = obj.value(QStringLiteral("name")).toString();
    playlist.comment = obj.value(QStringLiteral("comment")).toString();
    playlist.owner = obj.value(QStringLiteral("owner")).toString();
    playlist.coverArtId = obj.value(QStringLiteral("coverArt")).toString();
    playlist.songCount = obj.value(QStringLiteral("songCount")).toInt();
    playlist.durationMs = qMax<qint64>(0, obj.value(QStringLiteral("duration")).toInteger() * 1000);
    playlist.isPublic = obj.value(QStringLiteral("public")).toBool();
    for (const auto &item : obj.value(QStringLiteral("entry")).toArray())
        playlist.entries.append(parseSong(serverId, item.toObject()));
    return playlist;
}

Result<QJsonObject> unwrapSubsonic(const QByteArray &payload) {
    QJsonParseError err;
    const auto doc = QJsonDocument::fromJson(payload, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return failure(QStringLiteral("Invalid Subsonic JSON response"));
    const auto wrapper = doc.object().value(QStringLiteral("subsonic-response")).toObject();
    if (wrapper.isEmpty())
        return failure(QStringLiteral("Missing subsonic-response object"));
    const auto status = wrapper.value(QStringLiteral("status")).toString();
    if (status != QLatin1String("ok")) {
        const auto errorObj = wrapper.value(QStringLiteral("error")).toObject();
        const int code = errorObj.value(QStringLiteral("code")).toInt();
        const auto msg = errorObj.value(QStringLiteral("message")).toString();
        const auto text = msg.isEmpty() ? QStringLiteral("Subsonic request failed") : msg;
        if (code == 40)
            return failure(QStringLiteral("Authentication failed: ") + text, ErrorCode::PermissionDenied);
        if (code == 70)
            return failure(text, ErrorCode::NotFound);
        return failure(text);
    }
    return wrapper;
}

NavidromeScanStatus parseScanStatus(const QJsonObject &wrapper) {
    const auto obj = wrapper.value(QStringLiteral("scanStatus")).toObject();
    NavidromeScanStatus status;
    status.scanning = obj.value(QStringLiteral("scanning")).toBool(false);
    status.count = obj.value(QStringLiteral("count")).toInt(0);
    status.folderCount = obj.value(QStringLiteral("folderCount")).toInt(0);
    status.lastScan = obj.value(QStringLiteral("lastScan")).toString();
    return status;
}

NavidromeLyrics parseStructuredLyrics(const QJsonObject &wrapper) {
    NavidromeLyrics result;
    result.source = QStringLiteral("navidrome");
    const auto list = wrapper.value(QStringLiteral("lyricsList")).toObject().value(QStringLiteral("structuredLyrics")).toArray();

    auto isPreferredKind = [](const QJsonObject &entry) {
        const QString kind = entry.value(QStringLiteral("kind")).toString().trimmed().toLower();
        return kind.isEmpty() || kind == QLatin1String("main");
    };

    auto parseEntryCuesToKrc = [](const QJsonObject &entry) -> QString {
        const auto cueLines = entry.value(QStringLiteral("cueLine")).toArray();
        if (cueLines.isEmpty())
            return {};
        const auto lines = entry.value(QStringLiteral("line")).toArray();
        const qint64 entryOffset = entry.value(QStringLiteral("offset")).toInteger(0);

        QHash<int, qint64> lineStartByIndex;
        QHash<int, qint64> lineEndByIndex;
        for (int i = 0; i < lines.size(); ++i) {
            const auto lObj = lines.at(i).toObject();
            const int idx = lObj.value(QStringLiteral("index")).toInt(i);
            const qint64 st = lObj.value(QStringLiteral("start")).toInteger(-1);
            const qint64 en = lObj.value(QStringLiteral("end")).toInteger(-1);
            if (st >= 0)
                lineStartByIndex.insert(idx, st);
            if (en >= 0)
                lineEndByIndex.insert(idx, en);
        }

        QStringList krcRows;
        krcRows.reserve(cueLines.size());
        for (int i = 0; i < cueLines.size(); ++i) {
            const auto clObj = cueLines.at(i).toObject();
            const int clIdx = clObj.value(QStringLiteral("index")).toInt(i);
            const QString lineValue = clObj.value(QStringLiteral("value")).toString();
            const QByteArray lineUtf8 = lineValue.toUtf8();
            const auto cues = clObj.value(QStringLiteral("cue")).toArray();

            qint64 rawLineStart = clObj.value(QStringLiteral("start")).toInteger(-1);
            if (rawLineStart < 0 && !cues.isEmpty())
                rawLineStart = cues.first().toObject().value(QStringLiteral("start")).toInteger(-1);
            if (rawLineStart < 0)
                rawLineStart = lineStartByIndex.value(clIdx, -1);
            if (rawLineStart < 0)
                continue;
            const qint64 lineStart = qMax<qint64>(0, rawLineStart + entryOffset);

            qint64 rawLineEnd = clObj.value(QStringLiteral("end")).toInteger(-1);
            if (rawLineEnd < 0 && !cues.isEmpty())
                rawLineEnd = cues.last().toObject().value(QStringLiteral("end")).toInteger(-1);
            if (rawLineEnd < 0)
                rawLineEnd = lineEndByIndex.value(clIdx, -1);
            if (rawLineEnd < 0 && i + 1 < cueLines.size())
                rawLineEnd = cueLines.at(i + 1).toObject().value(QStringLiteral("start")).toInteger(-1);
            const qint64 lineEnd = (rawLineEnd >= 0) ? qMax<qint64>(lineStart, rawLineEnd + entryOffset) : lineStart;
            const qint64 lineDur = qMax<qint64>(0, lineEnd - lineStart);

            QString body;
            bool anyCueWords = false;
            for (int c = 0; c < cues.size(); ++c) {
                const auto cueObj = cues.at(c).toObject();
                const qint64 rawWordStart = cueObj.value(QStringLiteral("start")).toInteger(-1);
                if (rawWordStart < 0)
                    continue;
                const qint64 wordStart = qMax<qint64>(lineStart, rawWordStart + entryOffset);

                qint64 rawWordEnd = cueObj.value(QStringLiteral("end")).toInteger(-1);
                if (rawWordEnd < 0 && c + 1 < cues.size())
                    rawWordEnd = cues.at(c + 1).toObject().value(QStringLiteral("start")).toInteger(-1);
                if (rawWordEnd < 0)
                    rawWordEnd = (rawLineEnd >= 0) ? rawLineEnd : rawWordStart;
                const qint64 wordEnd = qMax<qint64>(wordStart, rawWordEnd + entryOffset);
                const qint64 wordOffset = qMax<qint64>(0, wordStart - lineStart);
                const qint64 wordDur = qMax<qint64>(0, wordEnd - wordStart);

                QString wordText;
                if (cueObj.contains(QStringLiteral("value")) && cueObj.value(QStringLiteral("value")).isString()) {
                    wordText = cueObj.value(QStringLiteral("value")).toString();
                } else if (cueObj.contains(QStringLiteral("byteStart")) && cueObj.contains(QStringLiteral("byteEnd")) &&
                           !lineUtf8.isEmpty()) {
                    const qint64 bStart = cueObj.value(QStringLiteral("byteStart")).toInteger(-1);
                    const qint64 bEnd = cueObj.value(QStringLiteral("byteEnd")).toInteger(-1);
                    if (bStart >= 0 && bEnd >= bStart && bStart < lineUtf8.size()) {
                        const qint64 len = qMin<qint64>(bEnd - bStart + 1, lineUtf8.size() - bStart);
                        wordText = QString::fromUtf8(lineUtf8.mid(int(bStart), int(len)));
                    }
                }
                wordText.remove(QLatin1Char('\r'));
                wordText.remove(QLatin1Char('\n'));
                if (wordText.isEmpty())
                    continue;
                anyCueWords = true;
                body += QStringLiteral("<%1,%2,0>%3").arg(wordOffset).arg(wordDur).arg(wordText);
            }

            if (!anyCueWords) {
                QString cleanVal = lineValue;
                cleanVal.remove(QLatin1Char('\r'));
                cleanVal.remove(QLatin1Char('\n'));
                if (cleanVal.isEmpty())
                    continue;
                body = cleanVal;
            }
            krcRows.append(QStringLiteral("[%1,%2]%3").arg(lineStart).arg(lineDur).arg(body));
        }
        return krcRows.join(QLatin1Char('\n'));
    };

    QString krcCandidate;
    QString syncedCandidate;
    QString plainCandidate;
    auto processEntry = [&](const QJsonObject &entry) {
        const bool synced = entry.value(QStringLiteral("synced")).toBool();
        const qint64 entryOffset = entry.value(QStringLiteral("offset")).toInteger(0);
        if (krcCandidate.isEmpty())
            krcCandidate = parseEntryCuesToKrc(entry);

        const auto lines = entry.value(QStringLiteral("line")).toArray();
        if (lines.isEmpty())
            return;
        if (synced && syncedCandidate.isEmpty()) {
            QStringList formatted;
            for (const auto &lineVal : lines) {
                const auto lineObj = lineVal.toObject();
                const qint64 start = lineObj.value(QStringLiteral("start")).toInteger(-1);
                const QString value = lineObj.value(QStringLiteral("value")).toString();
                if (start >= 0)
                    formatted.append(formatTimestampMs(qMax<qint64>(0, start + entryOffset)) + QLatin1Char(' ') + value);
            }
            if (!formatted.isEmpty())
                syncedCandidate = formatted.join(QLatin1Char('\n'));
        } else if (!synced && plainCandidate.isEmpty()) {
            QStringList plain;
            for (const auto &lineVal : lines)
                plain.append(lineVal.toObject().value(QStringLiteral("value")).toString());
            if (!plain.isEmpty())
                plainCandidate = plain.join(QLatin1Char('\n'));
        }
    };

    for (const auto &entryVal : list) {
        const auto entry = entryVal.toObject();
        if (isPreferredKind(entry))
            processEntry(entry);
    }
    if (krcCandidate.isEmpty() && syncedCandidate.isEmpty() && plainCandidate.isEmpty()) {
        for (const auto &entryVal : list)
            processEntry(entryVal.toObject());
    }

    result.krcLyrics = krcCandidate;
    result.syncedLyrics = syncedCandidate;
    result.plainLyrics = plainCandidate;
    return result;
}

} // namespace

SubsonicClient::SubsonicClient(QObject *parent) : QObject(parent) {}

SubsonicClient::~SubsonicClient() { close(); }

void SubsonicClient::close() {
    const auto active = m_active.values();
    for (auto *reply : active) {
        if (reply && m_active.contains(reply))
            reply->abort();
    }
    m_active.clear();
}

QString SubsonicClient::redactError(const QString &message) {
    QString clean = message;
    static const QRegularExpression secretParam(QStringLiteral("([?&](?:t|s|p|u)=)[^&\\s]+"));
    clean.replace(secretParam, QStringLiteral("\\1[REDACTED]"));
    return clean;
}

QUrl SubsonicClient::buildUrl(const QString &baseUrl, const QString &username, const QString &password,
                              const QString &endpoint, const QVector<QPair<QString, QString>> &extra) {
    QUrl url(baseUrl);
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    url.setPath(path + QStringLiteral("/rest/") + endpoint + QStringLiteral(".view"));

    const QString salt = randomSalt();
    const QByteArray token =
        QCryptographicHash::hash((password + salt).toUtf8(), QCryptographicHash::Md5).toHex();

    QUrlQuery query;
    for (const auto &[k, v] : extra)
        query.addQueryItem(k, v);
    query.addQueryItem(QStringLiteral("u"), username);
    query.addQueryItem(QStringLiteral("t"), QString::fromLatin1(token));
    query.addQueryItem(QStringLiteral("s"), salt);
    query.addQueryItem(QStringLiteral("v"), QString::fromLatin1(kSubsonicApiVersion));
    query.addQueryItem(QStringLiteral("c"), QString::fromLatin1(kSubsonicClientName));
    query.addQueryItem(QStringLiteral("f"), QStringLiteral("json"));
    url.setQuery(query);
    return url;
}

void SubsonicClient::getJson(const QUrl &url, std::function<void(Result<QJsonObject>)> done) {
    QNetworkRequest request(url);
    request.setTransferTimeout(kApiTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
    auto *reply = m_network.get(request);
    QPointer<SubsonicClient> guard(this);
    m_active.insert(reply);
    connect(reply, &QObject::destroyed, this, [guard, reply] {
        if (guard)
            guard->m_active.remove(reply);
    });

    connect(reply, &QNetworkReply::finished, this, [guard, reply, done = std::move(done)]() mutable {
        if (guard)
            guard->m_active.remove(reply);
        reply->deleteLater();
        if (reply->error() == QNetworkReply::OperationCanceledError) {
            done(failure(QStringLiteral("Request cancelled"), ErrorCode::Cancelled));
            return;
        }
        const auto payload = reply->readAll();
        if (!payload.isEmpty()) {
            const auto parsed = unwrapSubsonic(payload);
            if (parsed || reply->error() == QNetworkReply::NoError) {
                done(parsed);
                return;
            }
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(failure(redactError(reply->errorString())));
            return;
        }
        done(unwrapSubsonic(payload));
    });
}

void SubsonicClient::ping(const NavidromeServer &server, const QString &password,
                          std::function<void(Result<NavidromePingInfo>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("ping"));
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        const auto &w = res.value();
        NavidromePingInfo info;
        info.serverId = serverId;
        info.status = w.value(QStringLiteral("status")).toString();
        info.version = w.value(QStringLiteral("version")).toString();
        info.type = w.value(QStringLiteral("type")).toString();
        info.serverVersion = w.value(QStringLiteral("serverVersion")).toString();
        info.openSubsonic = w.value(QStringLiteral("openSubsonic")).toBool();
        done(info);
    });
}

void SubsonicClient::albums(const NavidromeServer &server, const QString &password, const QString &listType,
                            int offset, int size, std::function<void(Result<QVector<NavidromeAlbum>>)> done) {
    const auto type = listType.isEmpty() ? QStringLiteral("newest") : listType;
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getAlbumList2"),
                              {{QStringLiteral("type"), type},
                               {QStringLiteral("offset"), QString::number(qMax(0, offset))},
                               {QStringLiteral("size"), QString::number(qBound(1, size, 500))}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        QVector<NavidromeAlbum> list;
        const auto arr = res.value().value(QStringLiteral("albumList2")).toObject().value(QStringLiteral("album")).toArray();
        list.reserve(arr.size());
        for (const auto &item : arr)
            list.append(parseAlbum(serverId, item.toObject()));
        done(list);
    });
}

void SubsonicClient::album(const NavidromeServer &server, const QString &password, const QString &albumId,
                           std::function<void(Result<NavidromeAlbum>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getAlbum"),
                              {{QStringLiteral("id"), albumId}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        done(parseAlbum(serverId, res.value().value(QStringLiteral("album")).toObject()));
    });
}

void SubsonicClient::artists(const NavidromeServer &server, const QString &password,
                             std::function<void(Result<QVector<NavidromeArtist>>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getArtists"));
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        QVector<NavidromeArtist> list;
        const auto indexes = res.value().value(QStringLiteral("artists")).toObject().value(QStringLiteral("index")).toArray();
        for (const auto &bucket : indexes) {
            const auto artistsArr = bucket.toObject().value(QStringLiteral("artist")).toArray();
            for (const auto &item : artistsArr)
                list.append(parseArtist(serverId, item.toObject()));
        }
        done(list);
    });
}

void SubsonicClient::artist(const NavidromeServer &server, const QString &password, const QString &artistId,
                            std::function<void(Result<NavidromeArtist>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getArtist"),
                              {{QStringLiteral("id"), artistId}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        done(parseArtist(serverId, res.value().value(QStringLiteral("artist")).toObject()));
    });
}

void SubsonicClient::playlists(const NavidromeServer &server, const QString &password,
                               std::function<void(Result<QVector<NavidromePlaylist>>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getPlaylists"));
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        QVector<NavidromePlaylist> list;
        const auto arr = res.value().value(QStringLiteral("playlists")).toObject().value(QStringLiteral("playlist")).toArray();
        list.reserve(arr.size());
        for (const auto &item : arr)
            list.append(parsePlaylist(serverId, item.toObject()));
        done(list);
    });
}

void SubsonicClient::playlist(const NavidromeServer &server, const QString &password, const QString &playlistId,
                              std::function<void(Result<NavidromePlaylist>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getPlaylist"),
                              {{QStringLiteral("id"), playlistId}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        done(parsePlaylist(serverId, res.value().value(QStringLiteral("playlist")).toObject()));
    });
}

void SubsonicClient::starred(const NavidromeServer &server, const QString &password,
                             std::function<void(Result<NavidromeStarred>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getStarred2"));
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        const auto obj = res.value().value(QStringLiteral("starred2")).toObject();
        NavidromeStarred starred;
        for (const auto &item : obj.value(QStringLiteral("song")).toArray())
            starred.songs.append(parseSong(serverId, item.toObject()));
        for (const auto &item : obj.value(QStringLiteral("album")).toArray())
            starred.albums.append(parseAlbum(serverId, item.toObject()));
        for (const auto &item : obj.value(QStringLiteral("artist")).toArray())
            starred.artists.append(parseArtist(serverId, item.toObject()));
        done(starred);
    });
}

void SubsonicClient::randomSongs(const NavidromeServer &server, const QString &password, int size,
                                 std::function<void(Result<QVector<NavidromeSong>>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getRandomSongs"),
                              {{QStringLiteral("size"), QString::number(qBound(1, size, 500))}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        QVector<NavidromeSong> list;
        const auto arr = res.value().value(QStringLiteral("randomSongs")).toObject().value(QStringLiteral("song")).toArray();
        list.reserve(arr.size());
        for (const auto &item : arr)
            list.append(parseSong(serverId, item.toObject()));
        done(list);
    });
}

void SubsonicClient::search(const NavidromeServer &server, const QString &password, const QString &query,
                            int songCount, int albumCount, int artistCount,
                            std::function<void(Result<NavidromeSearchResult>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("search3"),
                              {{QStringLiteral("query"), query},
                               {QStringLiteral("songCount"), QString::number(qBound(0, songCount, 200))},
                               {QStringLiteral("albumCount"), QString::number(qBound(0, albumCount, 200))},
                               {QStringLiteral("artistCount"), QString::number(qBound(0, artistCount, 200))}});
    getJson(url, [serverId = server.id, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        const auto obj = res.value().value(QStringLiteral("searchResult3")).toObject();
        NavidromeSearchResult out;
        for (const auto &item : obj.value(QStringLiteral("song")).toArray())
            out.songs.append(parseSong(serverId, item.toObject()));
        for (const auto &item : obj.value(QStringLiteral("album")).toArray())
            out.albums.append(parseAlbum(serverId, item.toObject()));
        for (const auto &item : obj.value(QStringLiteral("artist")).toArray())
            out.artists.append(parseArtist(serverId, item.toObject()));
        done(out);
    });
}

void SubsonicClient::setStarred(const NavidromeServer &server, const QString &password, const QString &kind,
                                const QString &itemId, bool starred, std::function<void(Result<void>)> done) {
    const QString param = kind == QLatin1String("album")   ? QStringLiteral("albumId")
                          : kind == QLatin1String("artist") ? QStringLiteral("artistId")
                                                            : QStringLiteral("id");
    const auto url = buildUrl(server.baseUrl, server.username, password,
                              starred ? QStringLiteral("star") : QStringLiteral("unstar"), {{param, itemId}});
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        done(res ? Result<void>{} : Result<void>{res.error()});
    });
}

void SubsonicClient::createPlaylist(const NavidromeServer &server, const QString &password, const QString &name,
                                    const QStringList &songIds,
                                    std::function<void(Result<NavidromePlaylist>)> done) {
    QVector<QPair<QString, QString>> params{{QStringLiteral("name"), name}};
    for (const auto &id : songIds)
        params.append({QStringLiteral("songId"), id});
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("createPlaylist"), params);
    getJson(url, [serverId = server.id, name, done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        const auto obj = res.value().value(QStringLiteral("playlist")).toObject();
        if (!obj.isEmpty())
            return done(parsePlaylist(serverId, obj));
        NavidromePlaylist pl;
        pl.serverId = serverId;
        pl.name = name;
        done(pl);
    });
}

void SubsonicClient::updatePlaylist(const NavidromeServer &server, const QString &password,
                                    const NavidromePlaylistUpdate &update,
                                    std::function<void(Result<void>)> done) {
    QVector<QPair<QString, QString>> params{{QStringLiteral("playlistId"), update.playlistId}};
    if (update.name.has_value())
        params.append({QStringLiteral("name"), *update.name});
    if (update.comment.has_value())
        params.append({QStringLiteral("comment"), *update.comment});
    if (update.isPublic.has_value())
        params.append({QStringLiteral("public"), *update.isPublic ? QStringLiteral("true") : QStringLiteral("false")});
    for (const auto &songId : update.songIdsToAdd)
        params.append({QStringLiteral("songIdToAdd"), songId});
    for (int index : update.songIndexesToRemove)
        params.append({QStringLiteral("songIndexToRemove"), QString::number(index)});
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("updatePlaylist"), params);
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        done(res ? Result<void>{} : Result<void>{res.error()});
    });
}

void SubsonicClient::deletePlaylist(const NavidromeServer &server, const QString &password,
                                    const QString &playlistId, std::function<void(Result<void>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("deletePlaylist"),
                              {{QStringLiteral("id"), playlistId}});
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        done(res ? Result<void>{} : Result<void>{res.error()});
    });
}

void SubsonicClient::scrobble(const NavidromeServer &server, const QString &password, const QString &songId,
                              bool submission, qint64 timeMs, std::function<void(Result<void>)> done) {
    QVector<QPair<QString, QString>> params{
        {QStringLiteral("id"), songId},
        {QStringLiteral("submission"), submission ? QStringLiteral("true") : QStringLiteral("false")}};
    if (timeMs > 0)
        params.append({QStringLiteral("time"), QString::number(timeMs)});
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("scrobble"), params);
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        done(res ? Result<void>{} : Result<void>{res.error()});
    });
}

void SubsonicClient::fetchLyrics(const NavidromeServer &server, const QString &password, const QString &songId,
                                 const QString &title, const QString &artist,
                                 std::function<void(Result<NavidromeLyrics>)> done) {
    QPointer<SubsonicClient> guard(this);
    auto fallbackClassic = [guard, server, password, title, artist, done]() mutable {
        if (!guard || title.trimmed().isEmpty()) {
            done(NavidromeLyrics{});
            return;
        }
        QVector<QPair<QString, QString>> params{{QStringLiteral("title"), title}};
        if (!artist.trimmed().isEmpty())
            params.append({QStringLiteral("artist"), artist});
        const auto classicUrl = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getLyrics"), params);
        guard->getJson(classicUrl, [done = std::move(done)](Result<QJsonObject> res) {
            if (!res) {
                done(NavidromeLyrics{});
                return;
            }
            const QString content = res.value().value(QStringLiteral("lyrics")).toObject().value(QStringLiteral("value")).toString();
            NavidromeLyrics lyrics;
            lyrics.source = QStringLiteral("navidrome");
            lyrics.plainLyrics = content;
            done(lyrics);
        });
    };

    if (songId.trimmed().isEmpty()) {
        fallbackClassic();
        return;
    }

    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getLyricsBySongId"),
                              {{QStringLiteral("id"), songId}, {QStringLiteral("enhanced"), QStringLiteral("true")}});
    getJson(url, [done, fallback = std::move(fallbackClassic)](Result<QJsonObject> res) mutable {
        if (res) {
            const auto structured = parseStructuredLyrics(res.value());
            if (!structured.isEmpty()) {
                done(structured);
                return;
            }
        }
        fallback();
    });
}

void SubsonicClient::startScan(const NavidromeServer &server, const QString &password,
                               std::function<void(Result<NavidromeScanStatus>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("startScan"));
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        done(parseScanStatus(res.value()));
    });
}

void SubsonicClient::scanStatus(const NavidromeServer &server, const QString &password,
                                std::function<void(Result<NavidromeScanStatus>)> done) {
    const auto url = buildUrl(server.baseUrl, server.username, password, QStringLiteral("getScanStatus"));
    getJson(url, [done = std::move(done)](Result<QJsonObject> res) {
        if (!res)
            return done(res.error());
        done(parseScanStatus(res.value()));
    });
}

} // namespace nekotune
