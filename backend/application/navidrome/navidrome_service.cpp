#include "application/navidrome/navidrome_service.h"
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>
#include <algorithm>

namespace nekotune {
namespace {

constexpr int kScanInitialDelayMs = 1000;
constexpr int kScanPollIntervalMs = 1500;
constexpr int kMaxScanPolls = 120;

QVector<SongMetadata> toSongMetadataList(const QVector<NavidromeSong> &songs) {
    QVector<SongMetadata> out;
    out.reserve(songs.size());
    for (const auto &song : songs)
        out.append(song.toSongMetadata());
    return out;
}

QString safePathSegment(QString value, const QString &fallback) {
    value = value.normalized(QString::NormalizationForm_C);
    static const QRegularExpression badChars(QStringLiteral("[\\x00-\\x1f<>:\"/\\\\|?*]"));
    value.replace(badChars, QStringLiteral("_"));
    value = value.trimmed();
    while (value.size() > 100 || value.toUtf8().size() > 140)
        value.chop(value.back().isLowSurrogate() ? 2 : 1);
    while (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))
        value.chop(1);
    while (value.startsWith(QLatin1Char('.')))
        value.remove(0, 1);
    value = value.trimmed();
    static const QRegularExpression reserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)"),
        QRegularExpression::CaseInsensitiveOption);
    if (reserved.match(value).hasMatch())
        value.prepend(QLatin1Char('_'));
    if (value.isEmpty() || value == QLatin1String(".") || value == QLatin1String(".."))
        return fallback;
    return value;
}

QString normalizeMatchText(QString value) {
    static const QRegularExpression multiSpace(QStringLiteral("\\s+"));
    return value.trimmed().replace(multiSpace, QStringLiteral(" ")).toCaseFolded();
}

QString songDisplayTitle(const SongMetadata &meta, const QString &path) {
    const QString custom = meta.customTitle.trimmed();
    if (!custom.isEmpty())
        return custom;
    const QString src = meta.sourceName.trimmed();
    if (!src.isEmpty())
        return src;
    return QFileInfo(path).completeBaseName();
}

std::optional<NavidromeSong> matchRemoteSong(const SongMetadata &local, const QString &localPath,
                                             const QVector<NavidromeSong> &candidates) {
    const QString localTitle = normalizeMatchText(songDisplayTitle(local, localPath));
    if (localTitle.isEmpty())
        return std::nullopt;
    const QString localArtist = normalizeMatchText(local.artist);

    int bestScore = 0;
    std::optional<NavidromeSong> best;
    for (const auto &cand : candidates) {
        const QString candTitle = normalizeMatchText(cand.title);
        if (candTitle.isEmpty())
            continue;
        const QString candArtist = normalizeMatchText(cand.artist);
        const bool titleExact = (candTitle == localTitle);
        const bool artistExact = (!localArtist.isEmpty() && candArtist == localArtist);
        const bool artistRelated =
            artistExact || (!localArtist.isEmpty() && !candArtist.isEmpty() &&
                            (candArtist.contains(localArtist) || localArtist.contains(candArtist)));
        const bool durationClose =
            (local.durationMs > 0 && cand.durationMs > 0 && qAbs(local.durationMs - cand.durationMs) <= 5000);

        int score = 0;
        if (titleExact && artistExact)
            score = durationClose ? 105 : 100;
        else if (titleExact && durationClose && (artistRelated || localArtist.isEmpty()))
            score = 85;
        else if (titleExact && localArtist.isEmpty())
            score = 75;
        else if ((titleExact || candTitle.contains(localTitle) || localTitle.contains(candTitle)) && artistRelated &&
                 durationClose)
            score = 70;

        if (score > bestScore) {
            bestScore = score;
            best = cand;
        }
    }
    return bestScore >= 70 ? best : std::nullopt;
}

QVector<NavidromeUploadFile> buildUploadFiles(const QVector<LibrarySong> &songs,
                                              const NavidromeService::AssetResolver &assetResolver) {
    QVector<NavidromeUploadFile> files;
    files.reserve(songs.size());
    QSet<QString> usedAudioPaths;
    QSet<QString> assignedCoverDirs;

    for (const auto &row : songs) {
        const auto &meta = row.metadata;
        const QFileInfo audioInfo(row.path);
        const QString ext = audioInfo.suffix().trimmed().toLower();
        if (row.path.isEmpty() || !audioInfo.isFile() || ext.isEmpty())
            continue;

        const QString rawArtist = meta.albumArtist.trimmed().isEmpty() ? meta.artist.trimmed() : meta.albumArtist.trimmed();
        const QString artistDir = safePathSegment(rawArtist, QStringLiteral("Unknown Artist"));
        const QString rawAlbum = meta.album.trimmed();
        const QString title = songDisplayTitle(meta, row.path);
        const QString albumDir = rawAlbum.isEmpty() ? safePathSegment(title, QStringLiteral("Singles"))
                                                    : safePathSegment(rawAlbum, QStringLiteral("Singles"));
        QString fileBase = safePathSegment(title, QStringLiteral("Track %1").arg(meta.id));

        if (meta.discNumber > 0 && meta.trackNumber > 0) {
            fileBase = QStringLiteral("%1-%2 %3")
                           .arg(meta.discNumber)
                           .arg(meta.trackNumber, 2, 10, QLatin1Char('0'))
                           .arg(fileBase);
        } else if (meta.trackNumber > 0) {
            fileBase = QStringLiteral("%1 %2").arg(meta.trackNumber, 2, 10, QLatin1Char('0')).arg(fileBase);
        }

        const QString dirRel = artistDir + QLatin1Char('/') + albumDir;
        QString candidateRel = dirRel + QLatin1Char('/') + fileBase + QLatin1Char('.') + ext;
        if (usedAudioPaths.contains(candidateRel.toCaseFolded())) {
            const QString tag = meta.hash.size() >= 8 ? meta.hash.left(8) : QString::number(meta.id);
            candidateRel = dirRel + QLatin1Char('/') + fileBase + QStringLiteral(" [") + tag + QStringLiteral("].") + ext;
        }
        int suffixDup = 1;
        while (usedAudioPaths.contains(candidateRel.toCaseFolded())) {
            candidateRel = dirRel + QLatin1Char('/') + fileBase + QStringLiteral(" [") + QString::number(meta.id) +
                           QStringLiteral("-") + QString::number(suffixDup++) + QStringLiteral("].") + ext;
        }
        usedAudioPaths.insert(candidateRel.toCaseFolded());

        NavidromeUploadFile item;
        item.songId = meta.id;
        item.title = title;
        item.artist = meta.artist;
        item.album = meta.album;
        item.albumArtist = meta.albumArtist;
        item.genre = meta.genre;
        item.year = meta.year;
        item.trackNumber = meta.trackNumber;
        item.discNumber = meta.discNumber;
        item.audioHash = meta.hash;
        item.localAudioPath = row.path;
        item.relativeAudioPath = candidateRel;

        if (assetResolver) {
            const auto assets = assetResolver(meta.id, meta);
            item.lrcContent = assets.lrcContent;
            item.lyricsSuffix =
                (assets.lyricsSuffix == QLatin1String("elrc")) ? QStringLiteral("elrc") : QStringLiteral("lrc");
            if (!assets.coverPath.isEmpty() && !assignedCoverDirs.contains(dirRel)) {
                const QFileInfo coverInfo(assets.coverPath);
                const QString coverExt = coverInfo.suffix().trimmed().toLower();
                if (coverInfo.isFile() && !coverExt.isEmpty()) {
                    item.localCoverPath = assets.coverPath;
                    item.relativeCoverPath = dirRel + QStringLiteral("/cover.") + coverExt;
                    assignedCoverDirs.insert(dirRel);
                }
            }
        } else if (!meta.lyrics.trimmed().isEmpty()) {
            item.lrcContent = meta.lyrics;
        }

        files.append(std::move(item));
    }

    return files;
}

} // namespace

struct NavidromeService::SyncJob {
    QString task;
    NavidromeServer server;
    NavidromeSyncRequest request;
    bool cancelled = false;

    QHash<int, LibrarySong> libraryById;
    QVector<Playlist> targetPlaylists;
    QVector<int> explicitSongIds;
    QVector<int> playlistUniqueSongIds;
    int matchCursor = 0;

    QHash<int, QString> matchedRemoteIds; // local songId -> remote songId
    QVector<int> missingPlaylistSongIds;  // unique playlist songIds missing remotely before upload
    QVector<int> songsToUploadIds;        // deduplicated missingPlaylistSongIds + explicitSongIds
    QVector<int> postScanMatchQueue;      // playlist songs that need re-matching after upload+scan
    int postScanCursor = 0;

    QVector<NavidromePlaylist> existingRemotePlaylists;
    int playlistSyncCursor = 0;
    bool uploadExecuted = false;
    int scanPolls = 0;
    int scanTotalSteps = 0;
};

NavidromeService::NavidromeService(INavidromeBackend &backend, LibraryService &library,
                                   CollectionService &collections, PlaylistService &playlists, IFileInspector &imports,
                                   CommandScheduler &commands, Reserve reserve, AssetResolver assetResolver,
                                   QObject *parent)
    : QObject(parent),
      m_backend(backend),
      m_library(library),
      m_collections(collections),
      m_playlists(playlists),
      m_imports(imports),
      m_commands(commands),
      m_reserve(std::move(reserve)),
      m_assetResolver(std::move(assetResolver)),
      m_scanTimer(new QTimer(this)) {
    m_scanTimer->setSingleShot(true);
    connect(m_scanTimer, &QTimer::timeout, this, [this] { pollScan(); });
}

NavidromeService::~NavidromeService() {
    if (m_scanTimer)
        m_scanTimer->stop();
    if (m_syncJob) {
        m_syncJob->cancelled = true;
        m_backend.cancelUpload(m_syncJob->task);
        m_syncJob.reset();
    }
}

void NavidromeService::resolve(const SongMetadata &song, ISourceResolver::Completion done) {
    const auto parsed = parseNavidromeTrackKey(song.providerTrackId);
    if (!parsed) {
        done(failure(QStringLiteral("Invalid Navidrome track ID")));
        return;
    }
    m_backend.resolveStream(parsed->first, parsed->second, std::move(done));
}

void NavidromeService::release(const QUrl &url) {
    if (!url.isEmpty())
        m_backend.releaseStream(url);
}

QVector<NavidromeServer> NavidromeService::servers() const { return m_backend.servers(); }

QString NavidromeService::activeServerId() const { return m_backend.activeServerId(); }

bool NavidromeService::configured() const { return !m_backend.servers().isEmpty(); }

Result<NavidromeServer> NavidromeService::saveServer(const NavidromeServerUpdate &update) {
    const auto saved = m_backend.saveServer(update);
    if (saved)
        emit serversChanged();
    return saved;
}

Result<void> NavidromeService::removeServer(const QString &serverId) {
    const auto removed = m_backend.removeServer(serverId);
    if (removed)
        emit serversChanged();
    return removed;
}

Result<void> NavidromeService::activateServer(const QString &serverId) {
    const auto activated = m_backend.activateServer(serverId);
    if (activated)
        emit serversChanged();
    return activated;
}

void NavidromeService::testServer(const NavidromeServerUpdate &candidate,
                                  std::function<void(Result<NavidromePingInfo>)> done) {
    m_backend.testServer(candidate, std::move(done));
}

void NavidromeService::albums(const QString &serverId, const QString &listType, int offset, int size,
                              std::function<void(Result<QVector<NavidromeAlbum>>)> done) {
    m_backend.albums(serverId, listType, offset, size, std::move(done));
}

void NavidromeService::album(const QString &serverId, const QString &albumId,
                             std::function<void(Result<NavidromeAlbum>)> done) {
    m_backend.album(serverId, albumId, std::move(done));
}

void NavidromeService::artists(const QString &serverId,
                               std::function<void(Result<QVector<NavidromeArtist>>)> done) {
    m_backend.artists(serverId, std::move(done));
}

void NavidromeService::artist(const QString &serverId, const QString &artistId,
                              std::function<void(Result<NavidromeArtist>)> done) {
    m_backend.artist(serverId, artistId, std::move(done));
}

void NavidromeService::playlists(const QString &serverId,
                                 std::function<void(Result<QVector<NavidromePlaylist>>)> done) {
    m_backend.playlists(serverId, std::move(done));
}

void NavidromeService::playlist(const QString &serverId, const QString &playlistId,
                                std::function<void(Result<NavidromePlaylist>)> done) {
    m_backend.playlist(serverId, playlistId, std::move(done));
}

void NavidromeService::starred(const QString &serverId, std::function<void(Result<NavidromeStarred>)> done) {
    m_backend.starred(serverId, std::move(done));
}

void NavidromeService::randomSongs(const QString &serverId, int size,
                                   std::function<void(Result<QVector<NavidromeSong>>)> done) {
    m_backend.randomSongs(serverId, size, std::move(done));
}

void NavidromeService::search(const QString &serverId, const QString &query, int songCount, int albumCount,
                              int artistCount, std::function<void(Result<NavidromeSearchResult>)> done) {
    m_backend.search(serverId, query, songCount, albumCount, artistCount, std::move(done));
}

void NavidromeService::setStarred(const QString &serverId, const QString &kind, const QString &itemId, bool starred,
                                  std::function<void(Result<void>)> done) {
    m_backend.setStarred(serverId, kind, itemId, starred, std::move(done));
}

void NavidromeService::createPlaylist(const QString &serverId, const QString &name, const QStringList &songIds,
                                      std::function<void(Result<NavidromePlaylist>)> done) {
    m_backend.createPlaylist(serverId, name, songIds, std::move(done));
}

void NavidromeService::updatePlaylist(const QString &serverId, const NavidromePlaylistUpdate &update,
                                      std::function<void(Result<void>)> done) {
    m_backend.updatePlaylist(serverId, update, std::move(done));
}

void NavidromeService::deletePlaylist(const QString &serverId, const QString &playlistId,
                                      std::function<void(Result<void>)> done) {
    m_backend.deletePlaylist(serverId, playlistId, std::move(done));
}

void NavidromeService::scrobble(const QString &serverId, const QString &songId, bool submission, qint64 timeMs,
                                std::function<void(Result<void>)> done) {
    m_backend.scrobble(serverId, songId, submission, timeMs, std::move(done));
}

QString NavidromeService::resolveCoverUrl(const QString &logicalUri) const {
    return m_backend.resolveCoverUrl(logicalUri);
}

Result<void> NavidromeService::playSongs(const QVector<NavidromeSong> &songs, int startIndex) {
    return m_collections.playRemoteSongs(toSongMetadataList(songs), startIndex);
}

Result<void> NavidromeService::enqueueSongs(const QVector<NavidromeSong> &songs, bool playNext) {
    return m_collections.enqueueRemoteSongs(toSongMetadataList(songs), playNext);
}

Result<void> NavidromeService::addSongsToPlaylist(int playlistId, const QVector<NavidromeSong> &songs) {
    return m_collections.addRemoteSongsToPlaylist(playlistId, toSongMetadataList(songs));
}

QString NavidromeService::downloadSong(const NavidromeSong &song) {
    const auto task = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto metadata = song.toSongMetadata();
    QPointer<NavidromeService> guard(this);
    m_downloads.insert(task);
    auto completed = std::make_shared<bool>(false);
    auto report = [guard, task, songIdKey = metadata.providerTrackId, completed](
                      QString state, const QString &message = {}, int songId = 0, QVariantMap details = {}) {
        if (!guard || *completed)
            return;
        if (state != QLatin1String("running")) {
            *completed = true;
            guard->m_downloads.remove(task);
            if (guard->m_cancelled.remove(task))
                state = QStringLiteral("cancelled");
        }
        details.insert(QStringLiteral("event"), QStringLiteral("music.download"));
        details.insert(QStringLiteral("source"), QStringLiteral("navidrome"));
        details.insert(QStringLiteral("track_id"), songIdKey);
        details.insert(QStringLiteral("task"), task);
        details.insert(QStringLiteral("state"), state);
        details.insert(QStringLiteral("message"), message);
        details.insert(QStringLiteral("song_id"), songId);
        emit guard->downloadTaskChanged(details);
    };
    report(QStringLiteral("running"));

    m_commands.submit(
        [this, song, metadata, guard, report, task](CommandScheduler::Done next) {
            if (m_cancelled.contains(task)) {
                next();
                report(QStringLiteral("cancelled"));
                return;
            }
            auto base = m_reserve ? m_reserve(QStringLiteral("navidrome/") + metadata.resourceKey(), metadata.customTitle)
                                  : Result<QString>(failure(QStringLiteral("Download reservation unavailable")));
            next();
            if (!base) {
                report(QStringLiteral("failed"), base.error().message);
                return;
            }
            m_backend.downloadSong(
                song.serverId, song.id, base.value(), task,
                [guard, task, trackKey = metadata.providerTrackId](qint64 received, qint64 total) {
                    if (guard) {
                        emit guard->downloadTaskChanged({{QStringLiteral("event"), QStringLiteral("music.download")},
                                                         {QStringLiteral("source"), QStringLiteral("navidrome")},
                                                         {QStringLiteral("track_id"), trackKey},
                                                         {QStringLiteral("task"), task},
                                                         {QStringLiteral("state"), QStringLiteral("running")},
                                                         {QStringLiteral("received"), received},
                                                         {QStringLiteral("total"), total}});
                    }
                },
                [guard, metadata, report, task](Result<QString> result) {
                    if (!guard)
                        return;
                    if (guard->m_cancelled.contains(task)) {
                        report(QStringLiteral("cancelled"));
                        return;
                    }
                    if (!result) {
                        report(QStringLiteral("failed"), result.error().message);
                        return;
                    }
                    const QString path = result.value();
                    guard->m_commands.submit(
                        [guard, metadata, path, report, task](CommandScheduler::Done done) {
                            if (!guard) {
                                done();
                                return;
                            }
                            if (guard->m_cancelled.contains(task)) {
                                done();
                                report(QStringLiteral("cancelled"));
                                return;
                            }
                            guard->m_imports.inspect(path, [guard, metadata, path, report, done,
                                                            task](Result<ImportedFile> file) {
                                if (!guard) {
                                    done();
                                    return;
                                }
                                if (guard->m_cancelled.contains(task)) {
                                    done();
                                    report(QStringLiteral("cancelled"));
                                    return;
                                }
                                if (!file) {
                                    done();
                                    report(QStringLiteral("failed"), file.error().message);
                                    return;
                                }
                                file.value().importSource = QStringLiteral("navidrome");
                                if (file.value().metadata.album.isEmpty())
                                    file.value().metadata.album = metadata.album;
                                if (file.value().metadata.artist.isEmpty())
                                    file.value().metadata.artist = metadata.artist;
                                if (file.value().metadata.title.isEmpty())
                                    file.value().metadata.title = metadata.customTitle;
                                auto saved = guard->m_library.importDownloaded(file.value(), metadata);
                                done();
                                if (!saved) {
                                    report(QStringLiteral("failed"), saved.error().message);
                                    return;
                                }
                                report(QStringLiteral("finished"), {}, saved.value().id,
                                       {{QStringLiteral("path"), file.value().path}});
                            });
                        },
                        [report] { report(QStringLiteral("cancelled")); });
                });
        },
        [report] { report(QStringLiteral("cancelled")); });

    return task;
}

Result<void> NavidromeService::cancelDownload(const QString &taskId) {
    if (!m_downloads.contains(taskId))
        return failure(QStringLiteral("Download task not found"), ErrorCode::NotFound);
    m_cancelled.insert(taskId);
    m_backend.cancelDownload(taskId);
    return {};
}

void NavidromeService::startScan(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done) {
    m_backend.startScan(serverId, std::move(done));
}

void NavidromeService::scanStatus(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done) {
    m_backend.scanStatus(serverId, std::move(done));
}

void NavidromeService::testUpload(const NavidromeServerUpdate &candidate,
                                  std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    m_backend.testUpload(candidate, std::move(done));
}

void NavidromeService::emitSyncStatus() { emit syncChanged(m_syncStatus); }

void NavidromeService::failSync(const QString &message, const QString &state) {
    if (m_scanTimer)
        m_scanTimer->stop();
    m_syncStatus.state = state;
    m_syncStatus.phase = state;
    m_syncStatus.message = message;
    m_syncStatus.currentItem.clear();
    m_syncJob.reset();
    emitSyncStatus();
}

void NavidromeService::finishSync() {
    if (m_scanTimer)
        m_scanTimer->stop();
    m_syncStatus.state = QStringLiteral("finished");
    m_syncStatus.phase = QStringLiteral("finished");
    m_syncStatus.currentItem.clear();
    m_syncJob.reset();
    emitSyncStatus();
}

Result<NavidromeSyncStatus> NavidromeService::startSync(const NavidromeSyncRequest &request) {
    if (m_syncJob)
        return failure(QStringLiteral("navidrome_sync_already_running"), ErrorCode::Unavailable);

    const auto allServers = m_backend.servers();
    if (allServers.isEmpty())
        return failure(QStringLiteral("navidrome_error_server_not_found"), ErrorCode::NotFound);

    QString targetServerId = request.serverId.trimmed();
    if (targetServerId.isEmpty())
        targetServerId = m_backend.activeServerId();
    const auto srvIt = std::find_if(allServers.cbegin(), allServers.cend(), [&targetServerId](const NavidromeServer &s) {
        return targetServerId.isEmpty() ? s.active : s.id == targetServerId;
    });
    if (srvIt == allServers.cend())
        return failure(QStringLiteral("navidrome_error_server_not_found"), ErrorCode::NotFound);

    auto job = std::make_shared<SyncJob>();
    job->task = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job->server = *srvIt;
    job->request = request;
    job->request.serverId = srvIt->id;

    const auto snap = m_library.snapshot();
    for (const auto &row : snap.songs)
        job->libraryById.insert(row.metadata.id, row);

    if (request.allLocalSongs) {
        for (const auto &row : snap.songs) {
            if (!row.metadata.isRemote() && !row.path.isEmpty())
                job->explicitSongIds.append(row.metadata.id);
        }
    } else {
        QSet<int> seen;
        for (int id : request.songIds) {
            if (id > 0 && !seen.contains(id)) {
                seen.insert(id);
                job->explicitSongIds.append(id);
            }
        }
    }

    const auto allLocalPlaylists = m_playlists.list();
    if (request.allPlaylists) {
        job->targetPlaylists = allLocalPlaylists;
    } else if (!request.playlistIds.isEmpty()) {
        QHash<int, Playlist> byId;
        for (const auto &pl : allLocalPlaylists)
            byId.insert(pl.id, pl);
        QSet<int> seenPl;
        for (int pid : request.playlistIds) {
            if (seenPl.contains(pid))
                continue;
            if (!byId.contains(pid))
                return failure(QStringLiteral("Playlist not found"), ErrorCode::NotFound);
            seenPl.insert(pid);
            job->targetPlaylists.append(byId.value(pid));
        }
    }

    if (job->explicitSongIds.isEmpty() && job->targetPlaylists.isEmpty())
        return failure(QStringLiteral("navidrome_sync_nothing_selected"));

    if (job->targetPlaylists.isEmpty() && !job->server.upload.configured())
        return failure(QStringLiteral("navidrome_sync_upload_not_configured"));

    QSet<int> seenPlSongs;
    for (const auto &pl : job->targetPlaylists) {
        for (const auto &item : pl.items) {
            if (item.songId > 0 && !seenPlSongs.contains(item.songId)) {
                seenPlSongs.insert(item.songId);
                job->playlistUniqueSongIds.append(item.songId);
            }
        }
    }

    m_syncJob = job;
    m_syncStatus = NavidromeSyncStatus{};
    m_syncStatus.task = job->task;
    m_syncStatus.serverId = job->server.id;
    m_syncStatus.state = QStringLiteral("running");
    m_syncStatus.phase = job->playlistUniqueSongIds.isEmpty() ? QStringLiteral("uploading") : QStringLiteral("matching");
    m_syncStatus.total = job->playlistUniqueSongIds.isEmpty() ? job->explicitSongIds.size() : job->playlistUniqueSongIds.size();
    emitSyncStatus();

    QPointer<NavidromeService> guard(this);
    QTimer::singleShot(0, this, [guard, job] {
        if (!guard || guard->m_syncJob != job || job->cancelled)
            return;
        if (!job->playlistUniqueSongIds.isEmpty())
            guard->beginMatchStep();
        else
            guard->beginUploadStep();
    });

    return m_syncStatus;
}

Result<void> NavidromeService::cancelSync(const QString &taskId) {
    if (!m_syncJob)
        return failure(QStringLiteral("No Navidrome sync task running"), ErrorCode::NotFound);
    if (!taskId.isEmpty() && taskId != m_syncJob->task)
        return failure(QStringLiteral("Sync task not found"), ErrorCode::NotFound);
    m_syncJob->cancelled = true;
    const QString activeTask = m_syncJob->task;
    m_backend.cancelUpload(activeTask);
    failSync(QStringLiteral("navidrome_sync_cancelled"), QStringLiteral("cancelled"));
    return {};
}

void NavidromeService::beginMatchStep() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;
    job->matchCursor = 0;
    m_syncStatus.phase = QStringLiteral("matching");
    m_syncStatus.completed = 0;
    m_syncStatus.total = job->playlistUniqueSongIds.size();
    emitSyncStatus();
    matchNextPlaylistSong();
}

void NavidromeService::matchNextPlaylistSong() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    if (job->matchCursor >= job->playlistUniqueSongIds.size()) {
        beginUploadStep();
        return;
    }

    const int songId = job->playlistUniqueSongIds.at(job->matchCursor++);
    const bool inLibrary = job->libraryById.contains(songId);
    const auto row = inLibrary ? job->libraryById.value(songId) : LibrarySong{};
    const auto meta = inLibrary ? row.metadata : SongMetadata{};
    const QString title = inLibrary ? songDisplayTitle(meta, row.path) : QStringLiteral("Track #%1").arg(songId);

    m_syncStatus.currentItem = title;
    m_syncStatus.completed = job->matchCursor - 1;
    emitSyncStatus();

    if (!inLibrary) {
        ++m_syncStatus.skipped;
        m_syncStatus.unmatched.append(title);
        m_syncStatus.completed = job->matchCursor;
        matchNextPlaylistSong();
        return;
    }

    if (meta.providerId == QLatin1String("navidrome")) {
        if (const auto parsed = parseNavidromeTrackKey(meta.providerTrackId)) {
            if (parsed->first == job->server.id) {
                job->matchedRemoteIds.insert(songId, parsed->second);
                ++m_syncStatus.matched;
                m_syncStatus.completed = job->matchCursor;
                emitSyncStatus();
                matchNextPlaylistSong();
                return;
            }
        }
    }

    QPointer<NavidromeService> guard(this);
    const QString artist = meta.artist.trimmed();
    const QString query = artist.isEmpty() ? title : (title + QLatin1Char(' ') + artist);

    auto handleSearchDone = [guard, job, songId, row, meta, title](Result<NavidromeSearchResult> res) {
        if (!guard || guard->m_syncJob != job || job->cancelled)
            return;
        std::optional<NavidromeSong> found;
        if (res)
            found = matchRemoteSong(meta, row.path, res.value().songs);

        if (found) {
            job->matchedRemoteIds.insert(songId, found->id);
            ++guard->m_syncStatus.matched;
        } else {
            job->missingPlaylistSongIds.append(songId);
        }
        guard->m_syncStatus.completed = job->matchCursor;
        guard->emitSyncStatus();
        guard->matchNextPlaylistSong();
    };

    m_backend.search(job->server.id, query, 10, 0, 0,
                     [guard, job, artist, title, meta, row, handleSearchDone](Result<NavidromeSearchResult> res) mutable {
                         if (!guard || guard->m_syncJob != job || job->cancelled)
                             return;
                         if (res) {
                             if (const auto direct = matchRemoteSong(meta, row.path, res.value().songs)) {
                                 handleSearchDone(res);
                                 return;
                             }
                         }
                         if (!artist.isEmpty() && title != artist) {
                             guard->m_backend.search(job->server.id, title, 10, 0, 0, std::move(handleSearchDone));
                             return;
                         }
                         handleSearchDone(res);
                     });
}

void NavidromeService::beginUploadStep() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    QVector<int> requestedIds;
    QSet<int> seenIds;
    if (job->request.uploadMissing) {
        for (int id : job->missingPlaylistSongIds) {
            if (!seenIds.contains(id)) {
                seenIds.insert(id);
                requestedIds.append(id);
            }
        }
    }
    for (int id : job->explicitSongIds) {
        if (!seenIds.contains(id)) {
            seenIds.insert(id);
            requestedIds.append(id);
        }
    }

    QVector<LibrarySong> candidateSongs;
    QSet<int> playlistMissingSet(job->missingPlaylistSongIds.cbegin(), job->missingPlaylistSongIds.cend());
    for (int id : requestedIds) {
        if (!job->libraryById.contains(id)) {
            ++m_syncStatus.skipped;
            continue;
        }
        const auto row = job->libraryById.value(id);
        if (row.metadata.isRemote() || row.path.isEmpty() || !QFileInfo(row.path).isFile()) {
            ++m_syncStatus.skipped;
            continue;
        }
        candidateSongs.append(row);
        if (playlistMissingSet.contains(id))
            job->postScanMatchQueue.append(id);
    }

    const QVector<NavidromeUploadFile> uploadFilesList = buildUploadFiles(candidateSongs, m_assetResolver);
    if (uploadFilesList.isEmpty()) {
        if (job->targetPlaylists.isEmpty()) {
            if (job->request.triggerScan && job->server.upload.configured() && m_syncStatus.skipped == 0) {
                beginScanStep();
                return;
            }
            finishSync();
            return;
        }
        beginPlaylistSyncStep();
        return;
    }

    if (!job->server.upload.configured()) {
        if (!job->explicitSongIds.isEmpty()) {
            failSync(QStringLiteral("navidrome_sync_upload_not_configured"));
            return;
        }
        m_syncStatus.warnings.append(QStringLiteral("navidrome_sync_upload_not_configured"));
        job->postScanMatchQueue.clear();
        beginPlaylistSyncStep();
        return;
    }

    job->uploadExecuted = true;
    m_syncStatus.phase = QStringLiteral("uploading");
    m_syncStatus.completed = 0;
    m_syncStatus.total = uploadFilesList.size();
    m_syncStatus.currentItem = uploadFilesList.first().title;
    emitSyncStatus();

    QPointer<NavidromeService> guard(this);
    m_backend.uploadFiles(
        job->server.id, job->task, uploadFilesList, job->request.incremental,
        [guard, job](int completed, int total, const QString &currentItem) {
            if (!guard || guard->m_syncJob != job || job->cancelled)
                return;
            guard->m_syncStatus.phase = QStringLiteral("uploading");
            guard->m_syncStatus.completed = completed;
            guard->m_syncStatus.total = total;
            guard->m_syncStatus.currentItem = currentItem;
            guard->emitSyncStatus();
        },
        [guard, job](Result<NavidromeUploadResult> res) {
            if (!guard || guard->m_syncJob != job || job->cancelled)
                return;
            if (!res) {
                if (res.error().code == ErrorCode::Cancelled)
                    guard->failSync(QStringLiteral("navidrome_sync_cancelled"), QStringLiteral("cancelled"));
                else
                    guard->failSync(res.error().message);
                return;
            }
            const auto &up = res.value();
            guard->m_syncStatus.uploaded += up.uploaded;
            guard->m_syncStatus.skipped += up.skipped;
            guard->m_syncStatus.failed += up.failed;
            for (const auto &err : up.errors)
                guard->m_syncStatus.warnings.append(err);
            guard->m_syncStatus.completed = guard->m_syncStatus.total;
            guard->emitSyncStatus();

            const bool shouldScan =
                job->request.triggerScan && (up.uploaded > 0 || !job->postScanMatchQueue.isEmpty());
            if (shouldScan)
                guard->beginScanStep();
            else if (!job->targetPlaylists.isEmpty())
                guard->beginPlaylistSyncStep();
            else
                guard->finishSync();
        });
}

void NavidromeService::beginScanStep() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    m_syncStatus.phase = QStringLiteral("scanning");
    m_syncStatus.completed = 0;
    m_syncStatus.total = 0;
    m_syncStatus.currentItem.clear();
    emitSyncStatus();

    QPointer<NavidromeService> guard(this);
    m_backend.startScan(job->server.id, [guard, job](Result<NavidromeScanStatus> res) {
        if (!guard || guard->m_syncJob != job || job->cancelled)
            return;
        if (!res) {
            guard->m_syncStatus.warnings.append(QStringLiteral("navidrome_sync_scan_warning"));
            if (!job->targetPlaylists.isEmpty())
                guard->beginPlaylistSyncStep();
            else
                guard->finishSync();
            return;
        }
        guard->m_syncStatus.scanCount = res.value().count;
        guard->emitSyncStatus();
        job->scanPolls = 0;
        guard->m_scanTimer->start(kScanInitialDelayMs);
    });
}

void NavidromeService::pollScan() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    QPointer<NavidromeService> guard(this);
    m_backend.scanStatus(job->server.id, [guard, job](Result<NavidromeScanStatus> res) {
        if (!guard || guard->m_syncJob != job || job->cancelled)
            return;
        if (!res) {
            guard->m_syncStatus.warnings.append(QStringLiteral("navidrome_sync_scan_warning"));
            if (!job->targetPlaylists.isEmpty())
                guard->beginPlaylistSyncStep();
            else
                guard->finishSync();
            return;
        }
        const auto &st = res.value();
        guard->m_syncStatus.scanCount = st.count;
        guard->emitSyncStatus();

        ++job->scanPolls;
        if (st.scanning && job->scanPolls < kMaxScanPolls) {
            guard->m_scanTimer->start(kScanPollIntervalMs);
            return;
        }
        if (st.scanning && job->scanPolls >= kMaxScanPolls)
            guard->m_syncStatus.warnings.append(QStringLiteral("navidrome_sync_scan_timeout"));

        if (!job->targetPlaylists.isEmpty())
            guard->beginPlaylistSyncStep();
        else
            guard->finishSync();
    });
}

void NavidromeService::beginPlaylistSyncStep() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    if (job->postScanCursor < job->postScanMatchQueue.size()) {
        if (job->postScanCursor == 0) {
            m_syncStatus.phase = QStringLiteral("matching");
            m_syncStatus.completed = 0;
            m_syncStatus.total = job->postScanMatchQueue.size();
            emitSyncStatus();
        }
        const int songId = job->postScanMatchQueue.at(job->postScanCursor++);
        const auto row = job->libraryById.value(songId);
        const auto meta = row.metadata;
        const QString title = songDisplayTitle(meta, row.path);
        const QString artist = meta.artist.trimmed();
        const QString query = artist.isEmpty() ? title : (title + QLatin1Char(' ') + artist);
        m_syncStatus.currentItem = title;
        emitSyncStatus();

        QPointer<NavidromeService> guard(this);
        auto handleDone = [guard, job, songId, row, meta](Result<NavidromeSearchResult> res) {
            if (!guard || guard->m_syncJob != job || job->cancelled)
                return;
            if (res) {
                if (const auto found = matchRemoteSong(meta, row.path, res.value().songs)) {
                    job->matchedRemoteIds.insert(songId, found->id);
                    ++guard->m_syncStatus.matched;
                }
            }
            guard->m_syncStatus.completed = job->postScanCursor;
            guard->emitSyncStatus();
            guard->beginPlaylistSyncStep();
        };

        m_backend.search(job->server.id, query, 10, 0, 0,
                         [guard, job, artist, title, row, meta, handleDone](Result<NavidromeSearchResult> res) mutable {
                             if (!guard || guard->m_syncJob != job || job->cancelled)
                                 return;
                             if (res) {
                                 if (const auto direct = matchRemoteSong(meta, row.path, res.value().songs)) {
                                     handleDone(res);
                                     return;
                                 }
                             }
                             if (!artist.isEmpty() && title != artist) {
                                 guard->m_backend.search(job->server.id, title, 10, 0, 0, std::move(handleDone));
                                 return;
                             }
                             handleDone(res);
                         });
        return;
    }

    m_syncStatus.phase = QStringLiteral("syncing_playlists");
    m_syncStatus.completed = 0;
    m_syncStatus.total = job->targetPlaylists.size();
    m_syncStatus.currentItem.clear();
    emitSyncStatus();

    QPointer<NavidromeService> guard(this);
    m_backend.playlists(job->server.id, [guard, job](Result<QVector<NavidromePlaylist>> res) {
        if (!guard || guard->m_syncJob != job || job->cancelled)
            return;
        if (!res) {
            guard->failSync(res.error().message);
            return;
        }
        job->existingRemotePlaylists = res.value();
        job->playlistSyncCursor = 0;
        guard->syncNextPlaylist();
    });
}

void NavidromeService::syncNextPlaylist() {
    auto job = m_syncJob;
    if (!job || job->cancelled)
        return;

    if (job->playlistSyncCursor >= job->targetPlaylists.size()) {
        finishSync();
        return;
    }

    const auto localPl = job->targetPlaylists.at(job->playlistSyncCursor++);
    m_syncStatus.currentItem = localPl.name;
    emitSyncStatus();

    QStringList matchedIds;
    QSet<QString> seenMatched;
    for (const auto &item : localPl.items) {
        if (job->matchedRemoteIds.contains(item.songId)) {
            const QString rid = job->matchedRemoteIds.value(item.songId);
            if (!seenMatched.contains(rid)) {
                seenMatched.insert(rid);
                matchedIds.append(rid);
            }
        } else {
            const auto row = job->libraryById.value(item.songId);
            const QString label = job->libraryById.contains(item.songId)
                                      ? songDisplayTitle(row.metadata, row.path)
                                      : QStringLiteral("Track #%1").arg(item.songId);
            if (!m_syncStatus.unmatched.contains(label))
                m_syncStatus.unmatched.append(label);
        }
    }

    const QString targetNameKey = localPl.name.trimmed().toCaseFolded();
    const auto existingIt = std::find_if(job->existingRemotePlaylists.cbegin(), job->existingRemotePlaylists.cend(),
                                         [&targetNameKey](const NavidromePlaylist &remote) {
                                             return remote.name.trimmed().toCaseFolded() == targetNameKey;
                                         });

    QPointer<NavidromeService> guard(this);
    if (existingIt != job->existingRemotePlaylists.cend()) {
        const QString remotePlaylistId = existingIt->id;
        m_backend.playlist(job->server.id, remotePlaylistId,
                           [guard, job, remotePlaylistId, matchedIds](Result<NavidromePlaylist> detailRes) {
                               if (!guard || guard->m_syncJob != job || job->cancelled)
                                   return;
                               if (!detailRes) {
                                   ++guard->m_syncStatus.failed;
                                   guard->m_syncStatus.warnings.append(detailRes.error().message);
                                   guard->m_syncStatus.completed = job->playlistSyncCursor;
                                   guard->emitSyncStatus();
                                   guard->syncNextPlaylist();
                                   return;
                               }
                               QSet<QString> existingEntryIds;
                               for (const auto &entry : detailRes.value().entries)
                                   existingEntryIds.insert(entry.id);
                               QStringList toAdd;
                               for (const QString &rid : matchedIds) {
                                   if (!existingEntryIds.contains(rid))
                                       toAdd.append(rid);
                               }
                               if (toAdd.isEmpty()) {
                                   ++guard->m_syncStatus.playlistsSynced;
                                   guard->m_syncStatus.completed = job->playlistSyncCursor;
                                   guard->emitSyncStatus();
                                   guard->syncNextPlaylist();
                                   return;
                               }
                               NavidromePlaylistUpdate upd;
                               upd.playlistId = remotePlaylistId;
                               upd.songIdsToAdd = toAdd;
                               guard->m_backend.updatePlaylist(
                                   job->server.id, upd, [guard, job](Result<void> updRes) {
                                       if (!guard || guard->m_syncJob != job || job->cancelled)
                                           return;
                                       if (!updRes) {
                                           ++guard->m_syncStatus.failed;
                                           guard->m_syncStatus.warnings.append(updRes.error().message);
                                       } else {
                                           ++guard->m_syncStatus.playlistsSynced;
                                       }
                                       guard->m_syncStatus.completed = job->playlistSyncCursor;
                                       guard->emitSyncStatus();
                                       guard->syncNextPlaylist();
                                   });
                           });
        return;
    }

    if (matchedIds.isEmpty() && !localPl.items.isEmpty()) {
        m_syncStatus.warnings.append(localPl.name + QStringLiteral(": no matching remote tracks"));
        m_syncStatus.completed = job->playlistSyncCursor;
        emitSyncStatus();
        syncNextPlaylist();
        return;
    }

    m_backend.createPlaylist(job->server.id, localPl.name, matchedIds,
                             [guard, job](Result<NavidromePlaylist> createRes) {
                                 if (!guard || guard->m_syncJob != job || job->cancelled)
                                     return;
                                 if (!createRes) {
                                     ++guard->m_syncStatus.failed;
                                     guard->m_syncStatus.warnings.append(createRes.error().message);
                                 } else {
                                     ++guard->m_syncStatus.playlistsSynced;
                                 }
                                 guard->m_syncStatus.completed = job->playlistSyncCursor;
                                 guard->emitSyncStatus();
                                 guard->syncNextPlaylist();
                             });
}

} // namespace nekotune
