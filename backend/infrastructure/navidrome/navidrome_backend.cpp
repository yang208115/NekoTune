#include "infrastructure/navidrome/navidrome_backend.h"
#include "infrastructure/navidrome/navidrome_sync_state.h"
#include "app_paths.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <QUuid>

namespace nekotune {
namespace {

constexpr qint64 kDownloadTimeoutMs = 10LL * 60 * 1000;

QString defaultCoverCacheDir() {
    return AppPaths::configDirectory() + QStringLiteral("/cache/navidrome/covers");
}

QString extensionFromContentType(const QByteArray &header) {
    const QString type = QString::fromLatin1(header).section(';', 0, 0).trimmed().toLower();
    static const QHash<QString, QString> map{
        {"audio/mpeg", "mp3"},  {"audio/mp3", "mp3"},    {"audio/flac", "flac"}, {"audio/x-flac", "flac"},
        {"audio/wav", "wav"},   {"audio/x-wav", "wav"},  {"audio/ogg", "ogg"},   {"application/ogg", "ogg"},
        {"audio/opus", "opus"}, {"audio/mp4", "m4a"},    {"audio/x-m4a", "m4a"}, {"audio/aac", "aac"},
        {"audio/webm", "webm"}};
    return map.value(type);
}

QString extensionFromDisposition(const QByteArray &header) {
    static const QRegularExpression pattern(QStringLiteral("filename\\*?=(?:UTF-8''|\"?)([^\";]+)"),
                                            QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(QString::fromUtf8(header));
    if (!match.hasMatch())
        return {};
    const QString suffix = QFileInfo(match.captured(1).trimmed().remove('"')).suffix().toLower();
    static const QStringList allowed{"mp3", "flac", "wav", "ogg", "opus", "m4a", "aac", "webm"};
    return allowed.contains(suffix) ? suffix : QString{};
}

QString extensionFromMagicBytes(const QByteArray &prefix) {
    const auto *p = reinterpret_cast<const uchar *>(prefix.constData());
    if (prefix.startsWith("ID3"))
        return QStringLiteral("mp3");
    if (prefix.startsWith("fLaC"))
        return QStringLiteral("flac");
    if (prefix.startsWith("OggS"))
        return QStringLiteral("ogg");
    if (prefix.startsWith("RIFF") && prefix.mid(8, 4) == "WAVE")
        return QStringLiteral("wav");
    if (prefix.size() >= 12 && prefix.mid(4, 4) == "ftyp")
        return QStringLiteral("m4a");
    if (prefix.size() >= 4 && p[0] == 0xff) {
        if ((p[1] & 0xf6) == 0xf0 && (p[2] & 0x3c) != 0x3c)
            return QStringLiteral("aac");
        if ((p[1] & 0xe0) == 0xe0 && (p[1] & 0x18) != 0x08 && (p[1] & 0x06) != 0 &&
            (p[2] & 0xf0) != 0 && (p[2] & 0xf0) != 0xf0 && (p[2] & 0x0c) != 0x0c)
            return QStringLiteral("mp3");
    }
    return {};
}

} // namespace

struct NavidromeBackend::DownloadJob {
    QString serverId;
    QString songId;
    QString taskId;
    QString basePath;
    QString temporary;
    QString extension;
    std::function<void(qint64, qint64)> progress;
    std::function<void(Result<QString>)> done;
    QPointer<QNetworkReply> reply;
    std::unique_ptr<QFile> file;
    QByteArray prefix;
    qint64 received = 0;
    qint64 total = 0;
    qint64 lastProgress = 0;
    bool finished = false;
    std::unique_ptr<QTimer> timeout;
};

NavidromeBackend::NavidromeBackend(std::shared_ptr<CredentialStore> store, QString coverCacheDir, QObject *parent)
    : QObject(parent),
      m_settings(std::move(store)),
      m_proxy([this](const QString &serverId) { return resolveCredentials(serverId); },
              coverCacheDir.isEmpty() ? defaultCoverCacheDir() : std::move(coverCacheDir)) {}

NavidromeBackend::~NavidromeBackend() { shutdown(); }

Result<QPair<NavidromeServer, QString>> NavidromeBackend::resolveCredentials(const QString &serverId) const {
    const auto srv = m_settings.server(serverId);
    if (!srv)
        return failure(QStringLiteral("navidrome_error_server_not_found"), ErrorCode::NotFound);
    const auto pw = m_settings.readPassword(srv->id);
    if (!pw)
        return pw.error();
    return QPair<NavidromeServer, QString>{*srv, pw.value()};
}

QVector<NavidromeServer> NavidromeBackend::servers() const { return m_settings.servers(); }

QString NavidromeBackend::activeServerId() const { return m_settings.activeServerId(); }

Result<NavidromeServer> NavidromeBackend::saveServer(const NavidromeServerUpdate &update) {
    return m_settings.save(update);
}

Result<void> NavidromeBackend::removeServer(const QString &serverId) {
    const auto res = m_settings.remove(serverId);
    if (res)
        NavidromeSyncState::remove(serverId);
    return res;
}

Result<void> NavidromeBackend::activateServer(const QString &serverId) { return m_settings.activate(serverId); }

void NavidromeBackend::testServer(const NavidromeServerUpdate &candidate,
                                  std::function<void(Result<NavidromePingInfo>)> done) {
    const auto url = NavidromeSettings::normalizeBaseUrl(candidate.baseUrl);
    if (!url)
        return done(url.error());
    const QString username = candidate.username.trimmed();
    if (username.isEmpty())
        return done(failure(QStringLiteral("navidrome_error_username")));

    QString password;
    if (candidate.password.has_value() && !candidate.password->isEmpty()) {
        password = *candidate.password;
    } else if (!candidate.id.trimmed().isEmpty()) {
        const auto stored = m_settings.readPassword(candidate.id.trimmed());
        if (!stored)
            return done(stored.error());
        password = stored.value();
    } else {
        return done(failure(QStringLiteral("navidrome_error_password")));
    }

    NavidromeServer probe;
    probe.id = candidate.id.trimmed();
    probe.name = candidate.name.trimmed();
    probe.baseUrl = url.value();
    probe.username = username;
    m_client.ping(probe, password, std::move(done));
}

void NavidromeBackend::albums(const QString &serverId, const QString &listType, int offset, int size,
                              std::function<void(Result<QVector<NavidromeAlbum>>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.albums(creds.value().first, creds.value().second, listType, offset, size, std::move(done));
}

void NavidromeBackend::album(const QString &serverId, const QString &albumId,
                             std::function<void(Result<NavidromeAlbum>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.album(creds.value().first, creds.value().second, albumId, std::move(done));
}

void NavidromeBackend::artists(const QString &serverId,
                               std::function<void(Result<QVector<NavidromeArtist>>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.artists(creds.value().first, creds.value().second, std::move(done));
}

void NavidromeBackend::artist(const QString &serverId, const QString &artistId,
                              std::function<void(Result<NavidromeArtist>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.artist(creds.value().first, creds.value().second, artistId, std::move(done));
}

void NavidromeBackend::playlists(const QString &serverId,
                                 std::function<void(Result<QVector<NavidromePlaylist>>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.playlists(creds.value().first, creds.value().second, std::move(done));
}

void NavidromeBackend::playlist(const QString &serverId, const QString &playlistId,
                                std::function<void(Result<NavidromePlaylist>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.playlist(creds.value().first, creds.value().second, playlistId, std::move(done));
}

void NavidromeBackend::starred(const QString &serverId, std::function<void(Result<NavidromeStarred>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.starred(creds.value().first, creds.value().second, std::move(done));
}

void NavidromeBackend::randomSongs(const QString &serverId, int size,
                                   std::function<void(Result<QVector<NavidromeSong>>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.randomSongs(creds.value().first, creds.value().second, size, std::move(done));
}

void NavidromeBackend::search(const QString &serverId, const QString &query, int songCount, int albumCount,
                              int artistCount, std::function<void(Result<NavidromeSearchResult>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.search(creds.value().first, creds.value().second, query, songCount, albumCount, artistCount,
                    std::move(done));
}

void NavidromeBackend::setStarred(const QString &serverId, const QString &kind, const QString &itemId, bool starred,
                                  std::function<void(Result<void>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.setStarred(creds.value().first, creds.value().second, kind, itemId, starred, std::move(done));
}

void NavidromeBackend::createPlaylist(const QString &serverId, const QString &name, const QStringList &songIds,
                                      std::function<void(Result<NavidromePlaylist>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.createPlaylist(creds.value().first, creds.value().second, name, songIds, std::move(done));
}

void NavidromeBackend::updatePlaylist(const QString &serverId, const NavidromePlaylistUpdate &update,
                                      std::function<void(Result<void>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.updatePlaylist(creds.value().first, creds.value().second, update, std::move(done));
}

void NavidromeBackend::deletePlaylist(const QString &serverId, const QString &playlistId,
                                      std::function<void(Result<void>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.deletePlaylist(creds.value().first, creds.value().second, playlistId, std::move(done));
}

void NavidromeBackend::scrobble(const QString &serverId, const QString &songId, bool submission, qint64 timeMs,
                                std::function<void(Result<void>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    if (!creds.value().first.scrobbleEnabled)
        return done({});
    m_client.scrobble(creds.value().first, creds.value().second, songId, submission, timeMs, std::move(done));
}

void NavidromeBackend::resolveStream(const QString &serverId, const QString &songId,
                                     std::function<void(Result<QUrl>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    done(m_proxy.leaseStream(creds.value().first.id, songId));
}

void NavidromeBackend::releaseStream(const QUrl &url) { m_proxy.releaseStream(url); }

QString NavidromeBackend::resolveCoverUrl(const QString &logicalUri) { return m_proxy.resolveCoverUrl(logicalUri); }

void NavidromeBackend::fetchLyrics(const QString &serverId, const QString &songId, const QString &title,
                                   const QString &artist, std::function<void(Result<NavidromeLyrics>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.fetchLyrics(creds.value().first, creds.value().second, songId, title, artist, std::move(done));
}

void NavidromeBackend::downloadSong(const QString &serverId, const QString &songId, const QString &basePath,
                                    const QString &taskId, std::function<void(qint64, qint64)> progress,
                                    std::function<void(Result<QString>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());

    auto job = std::make_shared<DownloadJob>();
    job->serverId = creds.value().first.id;
    job->songId = songId;
    job->taskId = taskId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : taskId;
    job->basePath = basePath;
    job->progress = std::move(progress);
    job->done = std::move(done);
    job->timeout = std::make_unique<QTimer>();
    job->timeout->setSingleShot(true);
    connect(job->timeout.get(), &QTimer::timeout, this,
            [this, job] { finishDownload(job, failure(QStringLiteral("Download timed out"))); });
    job->timeout->start(kDownloadTimeoutMs);
    m_downloads.insert(job->taskId, job);

    const QUrl downloadUrl = SubsonicClient::buildUrl(
        creds.value().first.baseUrl, creds.value().first.username, creds.value().second,
        QStringLiteral("download"), {{QStringLiteral("id"), songId}});
    startDownloadRequest(job, downloadUrl, true);
}

void NavidromeBackend::startDownloadRequest(const std::shared_ptr<DownloadJob> &job, const QUrl &url,
                                            bool allowFallbackStream, int redirects) {
    if (job->finished)
        return;
    if (redirects > 5) {
        finishDownload(job, failure(QStringLiteral("Too many download redirects")));
        return;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(60'000);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
    auto *reply = m_downloadNetwork.get(request);
    job->reply = reply;

    QPointer<NavidromeBackend> guard(this);
    auto metaHandled = std::make_shared<bool>(false);
    auto redirecting = std::make_shared<bool>(false);

    auto handleMeta = [guard, job, reply, url, allowFallbackStream, redirects, metaHandled, redirecting] {
        if (!guard || job->finished || *metaHandled || job->reply != reply)
            return;
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        if (!status.isValid())
            return;
        *metaHandled = true;
        const int code = status.toInt();
        const QUrl location = reply->header(QNetworkRequest::LocationHeader).toUrl();
        if (QList<int>{301, 302, 303, 307, 308}.contains(code) && location.isValid()) {
            *redirecting = true;
            reply->disconnect(guard);
            reply->abort();
            reply->deleteLater();
            const QUrl next = url.resolved(location);
            if (next.scheme() != "http" && next.scheme() != "https") {
                guard->finishDownload(job, failure(QStringLiteral("Invalid download redirect")));
                return;
            }
            guard->startDownloadRequest(job, next, allowFallbackStream, redirects + 1);
            return;
        }
        if (allowFallbackStream && (code == 403 || code == 404 || code == 501)) {
            const auto creds = guard->resolveCredentials(job->serverId);
            if (creds) {
                *redirecting = true;
                reply->disconnect(guard);
                reply->abort();
                reply->deleteLater();
                const QUrl streamUrl = SubsonicClient::buildUrl(
                    creds.value().first.baseUrl, creds.value().first.username, creds.value().second,
                    QStringLiteral("stream"), {{QStringLiteral("id"), job->songId}, {QStringLiteral("format"), QStringLiteral("raw")}});
                guard->startDownloadRequest(job, streamUrl, false, 0);
                return;
            }
        }
        if (code < 200 || code >= 300) {
            guard->finishDownload(job, failure(QStringLiteral("Download failed: HTTP %1").arg(code)));
            return;
        }
        job->extension = extensionFromDisposition(reply->rawHeader("Content-Disposition"));
        if (job->extension.isEmpty())
            job->extension = extensionFromContentType(reply->rawHeader("Content-Type"));
        job->total = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
        job->temporary = job->basePath + QStringLiteral(".partial-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
        job->file = std::make_unique<QFile>(job->temporary);
        if (!job->file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            guard->finishDownload(job, failure(job->file->errorString(), ErrorCode::Io));
        }
    };

    auto readChunk = [guard, job, reply, handleMeta, redirecting] {
        if (!guard || job->finished || *redirecting || job->reply != reply)
            return;
        handleMeta();
        if (job->finished || *redirecting || !job->file)
            return;
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty())
            return;
        if (job->prefix.size() < 64)
            job->prefix += chunk.left(64 - job->prefix.size());
        job->received += chunk.size();
        if (job->file->write(chunk) != chunk.size()) {
            guard->finishDownload(job, failure(job->file->errorString(), ErrorCode::Io));
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (job->progress && now - job->lastProgress > 100) {
            job->lastProgress = now;
            job->progress(job->received, job->total);
        }
    };

    connect(reply, &QNetworkReply::metaDataChanged, this, handleMeta);
    connect(reply, &QNetworkReply::readyRead, this, readChunk);
    connect(reply, &QNetworkReply::finished, this, [guard, job, reply, readChunk, redirecting] {
        if (!guard || job->finished || *redirecting || job->reply != reply) {
            reply->deleteLater();
            return;
        }
        readChunk();
        if (job->finished || *redirecting) {
            reply->deleteLater();
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            const auto err = SubsonicClient::redactError(reply->errorString());
            reply->deleteLater();
            guard->finishDownload(job, failure(QStringLiteral("Download failed: ") + err));
            return;
        }
        reply->deleteLater();
        if (job->received <= 0 || !job->file) {
            guard->finishDownload(job, failure(QStringLiteral("Downloaded audio is empty")));
            return;
        }
        if (job->extension.isEmpty())
            job->extension = extensionFromMagicBytes(job->prefix);
        if (job->extension.isEmpty())
            job->extension = QStringLiteral("mp3");
        job->file->close();
        const QString target = job->basePath + QLatin1Char('.') + job->extension;
        if (!QFileInfo::exists(target) && !QFile::rename(job->temporary, target)) {
            guard->finishDownload(job, failure(QStringLiteral("Cannot save downloaded audio"), ErrorCode::Io));
            return;
        }
        guard->finishDownload(job, target);
    });
}

void NavidromeBackend::cancelDownload(const QString &taskId) {
    if (const auto job = m_downloads.value(taskId))
        finishDownload(job, failure(QStringLiteral("Download cancelled"), ErrorCode::Cancelled));
}

void NavidromeBackend::finishDownload(const std::shared_ptr<DownloadJob> &job, Result<QString> result) {
    if (job->finished)
        return;
    job->finished = true;
    job->timeout.reset();
    m_downloads.remove(job->taskId);
    if (job->reply) {
        job->reply->disconnect(this);
        job->reply->abort();
        job->reply->deleteLater();
        job->reply = nullptr;
    }
    if (job->file) {
        job->file->close();
        job->file.reset();
    }
    if (!job->temporary.isEmpty())
        QFile::remove(job->temporary);
    if (const auto done = std::exchange(job->done, {}))
        done(std::move(result));
}

void NavidromeBackend::startScan(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.startScan(creds.value().first, creds.value().second, std::move(done));
}

void NavidromeBackend::scanStatus(const QString &serverId, std::function<void(Result<NavidromeScanStatus>)> done) {
    const auto creds = resolveCredentials(serverId);
    if (!creds)
        return done(creds.error());
    m_client.scanStatus(creds.value().first, creds.value().second, std::move(done));
}

void NavidromeBackend::testUpload(const NavidromeServerUpdate &candidate,
                                  std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    NavidromeUploadConfig cfg;
    if (candidate.upload.has_value()) {
        const auto normalized = NavidromeSettings::normalizeUploadConfig(*candidate.upload);
        if (!normalized)
            return done(normalized.error());
        cfg = normalized.value();
    } else if (!candidate.id.trimmed().isEmpty()) {
        if (const auto srv = m_settings.server(candidate.id.trimmed()))
            cfg = srv->upload;
    }

    if (!cfg.configured())
        return done(failure(QStringLiteral("navidrome_sync_upload_not_configured")));

    QString password;
    if (cfg.mode == QLatin1String("webdav")) {
        if (candidate.uploadPassword.has_value() && !candidate.uploadPassword->isEmpty()) {
            password = *candidate.uploadPassword;
        } else if (!candidate.clearUploadPassword && !candidate.id.trimmed().isEmpty()) {
            const auto stored = m_settings.readUploadPassword(candidate.id.trimmed());
            if (!stored)
                return done(stored.error());
            password = stored.value();
        }
    }
    m_uploader.testUpload(cfg, password, std::move(done));
}

void NavidromeBackend::uploadFiles(const QString &serverId, const QString &taskId,
                                   const QVector<NavidromeUploadFile> &files, bool incremental,
                                   std::function<void(int, int, const QString &)> progress,
                                   std::function<void(Result<NavidromeUploadResult>)> done) {
    const auto srv = m_settings.server(serverId);
    if (!srv)
        return done(failure(QStringLiteral("navidrome_error_server_not_found"), ErrorCode::NotFound));
    if (!srv->upload.configured())
        return done(failure(QStringLiteral("navidrome_sync_upload_not_configured")));

    QString uploadPassword;
    if (srv->upload.mode == QLatin1String("webdav")) {
        const auto pw = m_settings.readUploadPassword(srv->id);
        if (!pw)
            return done(pw.error());
        uploadPassword = pw.value();
    }

    const QString targetSig = NavidromeSyncState::targetSignature(srv->upload);
    QHash<QString, QString> manifest = NavidromeSyncState::load(srv->id, targetSig);
    QHash<QString, QString> currentFingerprints;
    currentFingerprints.reserve(files.size());

    QVector<NavidromeUploadFile> pendingFiles;
    pendingFiles.reserve(files.size());
    int preSkipped = 0;

    const bool verifyLocalFiles = (srv->upload.mode == QLatin1String("local_dir"));
    const QDir localDestRoot(srv->upload.remotePath);

    for (const auto &f : files) {
        const QString fp = NavidromeSyncState::trackFingerprint(f);
        currentFingerprints.insert(f.relativeAudioPath, fp);

        bool canSkip = incremental && (manifest.value(f.relativeAudioPath) == fp);
        if (canSkip && verifyLocalFiles) {
            if (!QFileInfo::exists(localDestRoot.filePath(f.relativeAudioPath)))
                canSkip = false;
            else if (!f.lrcContent.trimmed().isEmpty()) {
                const QString dstLyrics = localDestRoot.filePath(
                    NavidromeSyncState::siblingLyricsRelativePath(f.relativeAudioPath, f.lyricsSuffix));
                if (!QFileInfo::exists(dstLyrics))
                    canSkip = false;
            }
        }

        if (canSkip)
            ++preSkipped;
        else
            pendingFiles.append(f);
    }

    if (pendingFiles.isEmpty()) {
        const int totalCount = files.size();
        QPointer<NavidromeBackend> guard(this);
        QTimer::singleShot(0, this, [guard, totalCount, preSkipped, progress = std::move(progress),
                                     done = std::move(done)]() mutable {
            if (!guard)
                return;
            if (progress)
                progress(totalCount, totalCount, {});
            NavidromeUploadResult res;
            res.skipped = preSkipped;
            done(res);
        });
        return;
    }

    const int totalCount = files.size();
    auto wrappedProgress = [progress = std::move(progress), preSkipped, totalCount](int completed, int,
                                                                                   const QString &currentItem) {
        if (progress)
            progress(qMin(totalCount, preSkipped + completed), totalCount, currentItem);
    };

    m_uploader.uploadFiles(
        taskId, srv->upload, uploadPassword, pendingFiles, std::move(wrappedProgress),
        [resolvedId = srv->id, targetSig, manifest = std::move(manifest),
         currentFingerprints = std::move(currentFingerprints), preSkipped,
         done = std::move(done)](Result<NavidromeUploadResult> res) mutable {
            if (res) {
                for (const QString &path : res.value().succeededPaths) {
                    const QString fp = currentFingerprints.value(path);
                    if (!fp.isEmpty())
                        manifest.insert(path, fp);
                }
                if (!res.value().succeededPaths.isEmpty())
                    NavidromeSyncState::save(resolvedId, targetSig, manifest);
                res.value().skipped += preSkipped;
            }
            done(std::move(res));
        });
}

void NavidromeBackend::cancelUpload(const QString &taskId) { m_uploader.cancel(taskId); }

void NavidromeBackend::shutdown() {
    for (const auto &taskId : m_downloads.keys())
        cancelDownload(taskId);
    m_uploader.shutdown();
    m_client.close();
    m_proxy.close();
}

} // namespace nekotune
