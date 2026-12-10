#include "infrastructure/navidrome/navidrome_uploader.h"
#include "infrastructure/navidrome/subsonic_client.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <atomic>
#include <utility>

extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
}

namespace nekotune {
namespace {

constexpr int kTestTimeoutMs = 15'000;
constexpr int kRequestTimeoutMs = 120'000;

struct EmbeddedAudioTags {
    QString title;
    QString artist;
    QString album;
    QString albumArtist;
};

QString dictValue(const AVDictionary *dict, const char *key) {
    if (!dict)
        return {};
    const AVDictionaryEntry *entry = av_dict_get(dict, key, nullptr, 0);
    return entry && entry->value ? QString::fromUtf8(entry->value).trimmed() : QString();
}

EmbeddedAudioTags readEmbeddedTags(const QString &audioPath) {
    EmbeddedAudioTags out;
    AVFormatContext *fmt = nullptr;
    const QByteArray pathUtf8 = QFile::encodeName(audioPath);
    if (avformat_open_input(&fmt, pathUtf8.constData(), nullptr, nullptr) < 0 || !fmt)
        return out;

    const AVDictionary *streamMeta = nullptr;
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        if (fmt->streams[i] && fmt->streams[i]->codecpar &&
            fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            streamMeta = fmt->streams[i]->metadata;
            break;
        }
    }

    auto pick = [&](const char *key) {
        QString v = dictValue(fmt->metadata, key);
        if (v.isEmpty())
            v = dictValue(streamMeta, key);
        return v;
    };

    out.title = pick("title");
    out.artist = pick("artist");
    out.album = pick("album");
    out.albumArtist = pick("album_artist");
    if (out.albumArtist.isEmpty())
        out.albumArtist = pick("albumartist");

    avformat_close_input(&fmt);
    return out;
}

bool prepareTaggedAudioFile(const NavidromeUploadFile &file, const QString &destPath,
                            const std::atomic_bool *cancel = nullptr) {
    static const QStringList kSupportedExts{QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("flac"),
                                            QStringLiteral("ogg"), QStringLiteral("opus")};
    static const QStringList kAttachedPicExts{QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("flac")};

    const QString ffmpegBin = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (ffmpegBin.isEmpty())
        return false;

    const QString ext = QFileInfo(file.localAudioPath).suffix().trimmed().toLower();
    if (!kSupportedExts.contains(ext) || !QFileInfo(file.localAudioPath).isFile())
        return false;

    const EmbeddedAudioTags embedded = readEmbeddedTags(file.localAudioPath);
    const QString tagTitle = !file.title.trimmed().isEmpty() ? file.title.trimmed() : embedded.title;
    const QString tagArtist = !file.artist.trimmed().isEmpty() ? file.artist.trimmed() : embedded.artist;
    const QString tagAlbum = !file.album.trimmed().isEmpty()
                                 ? file.album.trimmed()
                                 : (!embedded.album.isEmpty() ? embedded.album : tagTitle);
    const QString tagAlbumArtist = !file.albumArtist.trimmed().isEmpty()
                                       ? file.albumArtist.trimmed()
                                       : (!embedded.albumArtist.isEmpty() ? embedded.albumArtist : tagArtist);

    const QString destDir = QFileInfo(destPath).absolutePath();
    if (!QDir().mkpath(destDir))
        return false;

    const QString tempOut =
        destPath + QStringLiteral(".tmp-") + QUuid::createUuid().toString(QUuid::WithoutBraces) + QLatin1Char('.') + ext;

    QStringList args{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-i"),
                     file.localAudioPath};

    const QString coverExt = QFileInfo(file.localCoverPath).suffix().trimmed().toLower();
    const bool embedCover = kAttachedPicExts.contains(ext) && !file.localCoverPath.isEmpty() &&
                            QFileInfo(file.localCoverPath).isFile();
    if (embedCover) {
        const bool copyVideo = (coverExt == QLatin1String("jpg") || coverExt == QLatin1String("jpeg") ||
                                coverExt == QLatin1String("png"));
        args << QStringLiteral("-i") << file.localCoverPath
             << QStringLiteral("-map") << QStringLiteral("0:a:0")
             << QStringLiteral("-map") << QStringLiteral("1:v:0")
             << QStringLiteral("-c:a") << QStringLiteral("copy")
             << QStringLiteral("-c:v") << (copyVideo ? QStringLiteral("copy") : QStringLiteral("mjpeg"))
             << QStringLiteral("-disposition:v:0") << QStringLiteral("attached_pic");
    } else {
        args << QStringLiteral("-map") << QStringLiteral("0:a:0")
             << QStringLiteral("-map") << QStringLiteral("0:v?")
             << QStringLiteral("-c") << QStringLiteral("copy");
    }

    if (ext == QLatin1String("mp3"))
        args << QStringLiteral("-id3v2_version") << QStringLiteral("3");

    args << QStringLiteral("-map_metadata") << QStringLiteral("0");

    auto addTag = [&](const QString &key, const QString &val) {
        if (val.isEmpty())
            return;
        const QString kv = key + QLatin1Char('=') + val;
        args << QStringLiteral("-metadata") << kv << QStringLiteral("-metadata:s:a:0") << kv;
    };

    addTag(QStringLiteral("title"), tagTitle);
    addTag(QStringLiteral("artist"), tagArtist);
    addTag(QStringLiteral("album"), tagAlbum);
    addTag(QStringLiteral("album_artist"), tagAlbumArtist);
    addTag(QStringLiteral("genre"), file.genre.trimmed());
    if (file.year > 0)
        addTag(QStringLiteral("date"), QString::number(file.year));
    if (file.trackNumber > 0)
        addTag(QStringLiteral("track"), QString::number(file.trackNumber));
    if (file.discNumber > 0)
        addTag(QStringLiteral("disc"), QString::number(file.discNumber));

    QString embeddedLyrics = file.lrcContent;
    embeddedLyrics.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    embeddedLyrics.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    embeddedLyrics.remove(QChar(0));
    if (!embeddedLyrics.trimmed().isEmpty() && embeddedLyrics.toUtf8().size() <= 100'000) {
        if (ext == QLatin1String("mp3")) {
            args << QStringLiteral("-metadata") << (QStringLiteral("unsyncedlyrics=") + embeddedLyrics);
        } else if (ext == QLatin1String("m4a")) {
            args << QStringLiteral("-metadata") << (QStringLiteral("lyrics=") + embeddedLyrics);
        } else {
            args << QStringLiteral("-metadata") << (QStringLiteral("LYRICS=") + embeddedLyrics)
                 << QStringLiteral("-metadata:s:a:0") << (QStringLiteral("LYRICS=") + embeddedLyrics);
        }
    }

    args << QStringLiteral("-fflags") << QStringLiteral("+bitexact") << tempOut;

    QProcess proc;
    proc.start(ffmpegBin, args);
    if (!proc.waitForStarted(5000)) {
        QFile::remove(tempOut);
        return false;
    }

    int elapsed = 0;
    while (proc.state() != QProcess::NotRunning) {
        if (cancel && cancel->load()) {
            proc.kill();
            proc.waitForFinished(1000);
            QFile::remove(tempOut);
            return false;
        }
        if (proc.waitForFinished(50))
            break;
        elapsed += 50;
        if (elapsed >= 60'000) {
            proc.kill();
            proc.waitForFinished(1000);
            QFile::remove(tempOut);
            return false;
        }
    }

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0 ||
        !QFileInfo::exists(tempOut) || QFileInfo(tempOut).size() <= 0) {
        QFile::remove(tempOut);
        return false;
    }

    QFile::setPermissions(tempOut, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
                                       QFileDevice::ReadOther);
    if (QFileInfo::exists(destPath))
        QFile::remove(destPath);
    if (!QFile::rename(tempOut, destPath)) {
        QFile::remove(tempOut);
        return false;
    }
    return true;
}

QString posixSingleQuote(const QString &value) {
    QString out = value;
    out.replace(QLatin1Char('\''), QStringLiteral("'\"'\"'"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

QString posixRemotePathExpr(const QString &path) {
    if (path == QStringLiteral("~"))
        return QStringLiteral("$HOME");
    if (path.startsWith(QStringLiteral("~/")))
        return QStringLiteral("$HOME/") + posixSingleQuote(path.mid(2));
    return posixSingleQuote(path);
}

QString sanitizeSshConfigValue(QString value) {
    value.remove(QLatin1Char('"'));
    value.remove(QLatin1Char('\n'));
    value.remove(QLatin1Char('\r'));
    return value;
}

QString sshDestination(const NavidromeUploadConfig &config) {
    return config.username.isEmpty() ? config.host : (config.username + QLatin1Char('@') + config.host);
}

QString rsyncRemoteDest(const NavidromeUploadConfig &config) {
    QString dest = sshDestination(config) + QLatin1Char(':') + config.remotePath;
    if (!dest.endsWith(QLatin1Char('/')))
        dest += QLatin1Char('/');
    return dest;
}

QString siblingLyricsRelativePath(const QString &relativeAudioPath, const QString &lyricsSuffix) {
    const QFileInfo info(relativeAudioPath);
    const QString base = info.completeBaseName();
    const QString dir = info.path();
    const QString ext = (lyricsSuffix == QLatin1String("elrc")) ? QStringLiteral(".elrc") : QStringLiteral(".lrc");
    const QString name = base + ext;
    return (dir.isEmpty() || dir == QLatin1String(".")) ? name : (dir + QLatin1Char('/') + name);
}

bool writeTextAtomic(const QString &path, const QByteArray &bytes, bool worldReadable = true) {
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return false;
    if (worldReadable)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
                                        QFileDevice::ReadOther);
    return true;
}

Result<void> copyAtomicReadable(const QString &src, const QString &dst, const std::atomic_bool *cancel = nullptr) {
    const QString dir = QFileInfo(dst).absolutePath();
    if (!QDir().mkpath(dir))
        return failure(QStringLiteral("Cannot create destination directory"), ErrorCode::Io);

    QFile in(src);
    if (!in.open(QIODevice::ReadOnly))
        return failure(in.errorString(), ErrorCode::Io);

    const QString tempPath =
        dst + QStringLiteral(".partial-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QFile out(tempPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return failure(out.errorString(), ErrorCode::Io);

    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    while (!in.atEnd()) {
        if (cancel && cancel->load()) {
            out.close();
            QFile::remove(tempPath);
            return failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled);
        }
        const qint64 n = in.read(buffer.data(), buffer.size());
        if (n < 0) {
            out.close();
            QFile::remove(tempPath);
            return failure(in.errorString(), ErrorCode::Io);
        }
        if (n > 0 && out.write(buffer.constData(), n) != n) {
            out.close();
            QFile::remove(tempPath);
            return failure(out.errorString(), ErrorCode::Io);
        }
    }
    out.flush();
    out.close();
    QFile::setPermissions(tempPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup |
                                          QFileDevice::ReadOther);
    if (QFileInfo::exists(dst))
        QFile::remove(dst);
    if (!QFile::rename(tempPath, dst)) {
        QFile::remove(tempPath);
        return failure(QStringLiteral("Cannot finalize uploaded file"), ErrorCode::Io);
    }
    return {};
}

QByteArray basicAuthHeader(const QString &username, const QString &password) {
    if (username.isEmpty() && password.isEmpty())
        return {};
    const QByteArray raw = username.toUtf8() + ':' + password.toUtf8();
    return QByteArray("Basic ") + raw.toBase64();
}

QUrl appendRelativeUrlPath(const QString &baseUrl, const QString &relativePath, bool trailingSlash = false) {
    QUrl url(baseUrl);
    QString basePath = url.path();
    while (basePath.endsWith(QLatin1Char('/')))
        basePath.chop(1);
    const QString cleanRel = relativePath.startsWith(QLatin1Char('/')) ? relativePath.mid(1) : relativePath;
    QString joined = cleanRel.isEmpty() ? basePath : (basePath + QLatin1Char('/') + cleanRel);
    if (trailingSlash && !joined.endsWith(QLatin1Char('/')))
        joined += QLatin1Char('/');
    if (joined.isEmpty())
        joined = QStringLiteral("/");
    url.setPath(joined);
    return url;
}

QString redactUploadError(const QString &message) {
    QString clean = SubsonicClient::redactError(message);
    static const QRegularExpression authRe(QStringLiteral("https?://[^@\\s]+@"), QRegularExpression::CaseInsensitiveOption);
    clean.replace(authRe, QStringLiteral("https://[REDACTED]@"));
    return clean;
}

} // namespace

struct NavidromeUploader::UploadJob {
    QString taskId;
    NavidromeUploadConfig config;
    QString password;
    QVector<NavidromeUploadFile> files;
    std::function<void(int, int, const QString &)> progress;
    std::function<void(Result<NavidromeUploadResult>)> done;
    std::shared_ptr<std::atomic_bool> cancelled = std::make_shared<std::atomic_bool>(false);
    bool finished = false;

    QPointer<QProcess> process;
    std::unique_ptr<QTemporaryDir> stagingDir;
    QByteArray stdoutBuffer;
    QByteArray stderrBuffer;
    QHash<QString, int> audioPathToIndex;
    QMultiHash<QString, int> sidecarPathToIndex;
    QSet<int> uploadedAudioIndexes;
    QSet<QString> lrcRelativePaths;
    QSet<QString> coverRelativePaths;

    QPointer<QNetworkReply> reply;
    QSet<QString> createdWebDavDirs;
    NavidromeUploadResult result;
    int webdavFileIndex = 0;
};

NavidromeUploader::NavidromeUploader(QObject *parent) : QObject(parent) {}

NavidromeUploader::~NavidromeUploader() { shutdown(); }

void NavidromeUploader::shutdown() {
    m_shuttingDown = true;
    const auto ids = m_jobs.keys();
    for (const auto &id : ids)
        cancel(id);
}

void NavidromeUploader::cancel(const QString &taskId) {
    if (const auto job = m_jobs.value(taskId)) {
        job->cancelled->store(true);
        if (job->process) {
            job->process->disconnect(this);
            job->process->terminate();
            if (!job->process->waitForFinished(1500))
                job->process->kill();
            job->process->deleteLater();
            job->process = nullptr;
        }
        finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
    }
}

void NavidromeUploader::finishJob(const std::shared_ptr<UploadJob> &job, Result<NavidromeUploadResult> result) {
    if (job->finished)
        return;
    job->finished = true;
    m_jobs.remove(job->taskId);
    if (job->reply) {
        job->reply->disconnect(this);
        job->reply->abort();
        job->reply->deleteLater();
        job->reply = nullptr;
    }
    if (job->process) {
        job->process->disconnect(this);
        if (job->process->state() != QProcess::NotRunning) {
            job->process->terminate();
            if (!job->process->waitForFinished(1000))
                job->process->kill();
        }
        job->process->deleteLater();
        job->process = nullptr;
    }
    job->stagingDir.reset();
    if (const auto done = std::exchange(job->done, {}))
        done(std::move(result));
}

void NavidromeUploader::testUpload(const NavidromeUploadConfig &config, const QString &password,
                                   std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    if (config.mode == QLatin1String("ssh"))
        return testSshUpload(config, std::move(done));
    if (config.mode == QLatin1String("local_dir"))
        return testLocalDirUpload(config, std::move(done));
    if (config.mode == QLatin1String("webdav"))
        return testWebDavUpload(config, password, std::move(done));
    done(failure(QStringLiteral("navidrome_error_upload_mode")));
}

void NavidromeUploader::testLocalDirUpload(const NavidromeUploadConfig &config,
                                           std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    QFileInfo info(config.remotePath);
    if (!info.exists()) {
        if (!QDir().mkpath(config.remotePath))
            return done(failure(QStringLiteral("Cannot access or create upload directory"), ErrorCode::Io));
        info.refresh();
    }
    if (!info.isDir() || !info.isWritable())
        return done(failure(QStringLiteral("Upload directory is not writable"), ErrorCode::PermissionDenied));
    done(NavidromeUploadTestInfo{QStringLiteral("local_dir"), config.remotePath});
}

void NavidromeUploader::testSshUpload(const NavidromeUploadConfig &config,
                                      std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    const QString sshBin = QStandardPaths::findExecutable(QStringLiteral("ssh"));
    const QString rsyncBin = QStandardPaths::findExecutable(QStringLiteral("rsync"));
    if (sshBin.isEmpty() || rsyncBin.isEmpty())
        return done(failure(QStringLiteral("ssh and rsync executables are required on PATH"), ErrorCode::Unavailable));

    auto *proc = new QProcess(this);
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    auto settled = std::make_shared<bool>(false);
    QPointer<NavidromeUploader> guard(this);

    QStringList args{QStringLiteral("-o"), QStringLiteral("BatchMode=yes"),
                     QStringLiteral("-o"), QStringLiteral("ConnectTimeout=10")};
    if (config.port > 0)
        args << QStringLiteral("-p") << QString::number(config.port);
    if (!config.identityFile.isEmpty())
        args << QStringLiteral("-i") << config.identityFile;
    args << QStringLiteral("--") << sshDestination(config);

    const QString remoteExpr = posixRemotePathExpr(config.remotePath);
    const QString remoteCmd = QStringLiteral("test -d %1 && test -w %1 && command -v rsync >/dev/null").arg(remoteExpr);
    args << remoteCmd;

    connect(timer, &QTimer::timeout, proc, [proc, settled, done]() mutable {
        if (*settled)
            return;
        *settled = true;
        proc->kill();
        proc->deleteLater();
        done(failure(QStringLiteral("SSH connection test timed out")));
    });

    connect(proc, &QProcess::errorOccurred, this, [proc, timer, settled, done](QProcess::ProcessError) mutable {
        if (*settled)
            return;
        *settled = true;
        timer->stop();
        const QString msg = proc->errorString();
        proc->deleteLater();
        done(failure(msg));
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [guard, proc, timer, settled, config, done](int code, QProcess::ExitStatus status) mutable {
                if (*settled) {
                    proc->deleteLater();
                    return;
                }
                *settled = true;
                timer->stop();
                const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                proc->deleteLater();
                if (!guard || guard->m_shuttingDown)
                    return;
                if (status != QProcess::NormalExit || code != 0) {
                    done(failure(err.isEmpty()
                                     ? QStringLiteral("SSH check failed (ensure directory is writable and rsync is installed)")
                                     : err));
                    return;
                }
                done(NavidromeUploadTestInfo{QStringLiteral("ssh"),
                                             sshDestination(config) + QLatin1Char(':') + config.remotePath});
            });

    timer->start(kTestTimeoutMs);
    proc->start(sshBin, args);
}

void NavidromeUploader::testWebDavUpload(const NavidromeUploadConfig &config, const QString &password,
                                         std::function<void(Result<NavidromeUploadTestInfo>)> done) {
    QPointer<NavidromeUploader> guard(this);
    auto runMethod = [guard, config, password](const QByteArray &verb,
                                               std::function<void(int, QNetworkReply::NetworkError, QString)> cb) {
        QNetworkRequest req(appendRelativeUrlPath(config.webdavUrl, {}, true));
        req.setTransferTimeout(kTestTimeoutMs);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
        if (verb == "PROPFIND")
            req.setRawHeader("Depth", "0");
        const QByteArray auth = basicAuthHeader(config.username, password);
        if (!auth.isEmpty())
            req.setRawHeader("Authorization", auth);
        auto *reply = guard->m_network.sendCustomRequest(req, verb);
        connect(reply, &QNetworkReply::finished, guard, [guard, reply, cb = std::move(cb)]() mutable {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto err = reply->error();
            const QString msg = redactUploadError(reply->errorString());
            reply->deleteLater();
            if (!guard || guard->m_shuttingDown)
                return;
            cb(status, err, msg);
        });
    };

    runMethod("PROPFIND", [guard, config, runMethod, done](int status, QNetworkReply::NetworkError err,
                                                           const QString &msg) mutable {
        if (status == 405 || status == 501) {
            runMethod("OPTIONS", [config, done](int optStatus, QNetworkReply::NetworkError optErr,
                                                const QString &optMsg) mutable {
                if (optStatus >= 200 && optStatus < 300) {
                    done(NavidromeUploadTestInfo{QStringLiteral("webdav"), config.webdavUrl});
                    return;
                }
                if (optStatus == 401 || optStatus == 403)
                    done(failure(QStringLiteral("WebDAV authentication failed"), ErrorCode::PermissionDenied));
                else
                    done(failure(optErr != QNetworkReply::NoError ? optMsg
                                                                  : QStringLiteral("WebDAV HTTP %1").arg(optStatus)));
            });
            return;
        }
        if (status == 200 || status == 204 || status == 207) {
            done(NavidromeUploadTestInfo{QStringLiteral("webdav"), config.webdavUrl});
            return;
        }
        if (status == 401 || status == 403) {
            done(failure(QStringLiteral("WebDAV authentication failed"), ErrorCode::PermissionDenied));
            return;
        }
        done(failure(err != QNetworkReply::NoError ? msg
                                                 : QStringLiteral("WebDAV test failed: HTTP %1").arg(status)));
    });
}

void NavidromeUploader::uploadFiles(const QString &taskId, const NavidromeUploadConfig &config,
                                    const QString &password, const QVector<NavidromeUploadFile> &files,
                                    std::function<void(int, int, const QString &)> progress,
                                    std::function<void(Result<NavidromeUploadResult>)> done) {
    if (files.isEmpty()) {
        done(NavidromeUploadResult{});
        return;
    }

    auto job = std::make_shared<UploadJob>();
    job->taskId = taskId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : taskId;
    job->config = config;
    job->password = password;
    job->files = files;
    job->progress = std::move(progress);
    job->done = std::move(done);
    m_jobs.insert(job->taskId, job);

    if (config.mode == QLatin1String("local_dir"))
        startLocalDirUpload(job);
    else if (config.mode == QLatin1String("ssh"))
        startSshUpload(job);
    else if (config.mode == QLatin1String("webdav"))
        startWebDavUpload(job);
    else
        finishJob(job, failure(QStringLiteral("navidrome_error_upload_mode")));
}

void NavidromeUploader::startLocalDirUpload(const std::shared_ptr<UploadJob> &job) {
    QPointer<NavidromeUploader> guard(this);
    auto *thread = QThread::create([guard, job] {
        const QDir root(job->config.remotePath);
        if (!root.exists() && !QDir().mkpath(job->config.remotePath)) {
            if (guard) {
                QMetaObject::invokeMethod(
                    guard, [guard, job] {
                        if (guard)
                            guard->finishJob(job, failure(QStringLiteral("Cannot create upload directory"), ErrorCode::Io));
                    },
                    Qt::QueuedConnection);
            }
            return;
        }

        NavidromeUploadResult out;
        QSet<QString> copiedCovers;
        const int total = job->files.size();

        for (int i = 0; i < total; ++i) {
            if (job->cancelled->load()) {
                if (guard) {
                    QMetaObject::invokeMethod(
                        guard, [guard, job] {
                            if (guard)
                                guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                        },
                        Qt::QueuedConnection);
                }
                return;
            }

            const auto &f = job->files.at(i);
            const QString title = f.title.isEmpty() ? QFileInfo(f.localAudioPath).completeBaseName() : f.title;
            if (guard && job->progress) {
                QMetaObject::invokeMethod(
                    guard, [guard, job, i, total, title] {
                        if (guard && !job->finished && job->progress)
                            job->progress(i, total, title);
                    },
                    Qt::QueuedConnection);
            }

            const QFileInfo srcInfo(f.localAudioPath);
            if (!srcInfo.isFile()) {
                ++out.failed;
                out.errors.append(QStringLiteral("Missing local file: ") + f.localAudioPath);
                continue;
            }

            const QString dstAudio = root.filePath(f.relativeAudioPath);
            const QFileInfo dstInfo(dstAudio);
            const QString stagedAudio =
                job->stagingDir ? job->stagingDir->filePath(QString::number(i) + QLatin1Char('.') + srcInfo.suffix().toLower())
                                : (dstAudio + QStringLiteral(".stage-") +
                                   QUuid::createUuid().toString(QUuid::WithoutBraces) + QLatin1Char('.') +
                                   srcInfo.suffix().toLower());
            const bool tagged = prepareTaggedAudioFile(f, stagedAudio, job->cancelled.get());
            const QString effectiveSrc = tagged ? stagedAudio : f.localAudioPath;
            const QFileInfo effectiveInfo(effectiveSrc);

            bool anyChanged = false;
            bool fileFailed = false;
            if (dstInfo.exists() && dstInfo.size() == effectiveInfo.size()) {
                if (tagged)
                    QFile::remove(stagedAudio);
            } else {
                const auto copied = copyAtomicReadable(effectiveSrc, dstAudio, job->cancelled.get());
                if (tagged)
                    QFile::remove(stagedAudio);
                if (!copied) {
                    if (copied.error().code == ErrorCode::Cancelled) {
                        if (guard) {
                            QMetaObject::invokeMethod(
                                guard, [guard, job] {
                                    if (guard)
                                        guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                                },
                                Qt::QueuedConnection);
                        }
                        return;
                    }
                    ++out.failed;
                    out.errors.append(title + QStringLiteral(": ") + copied.error().message);
                    continue;
                }
                anyChanged = true;
            }

            if (!f.lrcContent.trimmed().isEmpty()) {
                const QString dstLyrics = root.filePath(siblingLyricsRelativePath(f.relativeAudioPath, f.lyricsSuffix));
                const QByteArray desired = f.lrcContent.toUtf8();
                bool needWrite = true;
                if (QFileInfo::exists(dstLyrics)) {
                    QFile existing(dstLyrics);
                    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == desired)
                        needWrite = false;
                }
                if (needWrite) {
                    if (writeTextAtomic(dstLyrics, desired)) {
                        anyChanged = true;
                    } else {
                        fileFailed = true;
                        out.errors.append(title + QStringLiteral(": failed to write lyrics"));
                    }
                }
                if (f.lyricsSuffix == QLatin1String("elrc")) {
                    const QString oldLrc = root.filePath(siblingLyricsRelativePath(f.relativeAudioPath, QStringLiteral("lrc")));
                    if (QFileInfo::exists(oldLrc))
                        QFile::remove(oldLrc);
                }
            }

            if (!f.localCoverPath.isEmpty() && !f.relativeCoverPath.isEmpty() &&
                !copiedCovers.contains(f.relativeCoverPath)) {
                copiedCovers.insert(f.relativeCoverPath);
                const QString dstCover = root.filePath(f.relativeCoverPath);
                if (!QFileInfo::exists(dstCover)) {
                    if (copyAtomicReadable(f.localCoverPath, dstCover, job->cancelled.get()))
                        anyChanged = true;
                }
            }

            if (fileFailed) {
                ++out.failed;
            } else {
                if (anyChanged)
                    ++out.uploaded;
                else
                    ++out.skipped;
                out.succeededPaths.append(f.relativeAudioPath);
            }
        }

        if (guard) {
            QMetaObject::invokeMethod(
                guard, [guard, job, out, total] {
                    if (!guard || job->finished)
                        return;
                    if (job->progress)
                        job->progress(total, total, {});
                    guard->finishJob(job, out);
                },
                Qt::QueuedConnection);
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void NavidromeUploader::startSshUpload(const std::shared_ptr<UploadJob> &job) {
    const QString sshBin = QStandardPaths::findExecutable(QStringLiteral("ssh"));
    const QString rsyncBin = QStandardPaths::findExecutable(QStringLiteral("rsync"));
    if (sshBin.isEmpty() || rsyncBin.isEmpty())
        return finishJob(job, failure(QStringLiteral("ssh and rsync executables are required on PATH"), ErrorCode::Unavailable));

    job->stagingDir = std::make_unique<QTemporaryDir>();
    if (!job->stagingDir->isValid())
        return finishJob(job, failure(QStringLiteral("Cannot create upload staging directory"), ErrorCode::Io));

    const QString stagingRoot = job->stagingDir->path();
    QPointer<NavidromeUploader> guard(this);
    if (job->progress)
        job->progress(0, job->files.size(), job->files.first().title);

    auto *thread = QThread::create([guard, job, stagingRoot] {
        const QDir stage(stagingRoot);
        QSet<QString> stagedCovers;
        QSet<QString> stagedLrcs;
        QHash<QString, int> pathMap;
        QMultiHash<QString, int> sidecarMap;

        for (int i = 0; i < job->files.size(); ++i) {
            if (job->cancelled->load()) {
                if (guard) {
                    QMetaObject::invokeMethod(
                        guard, [guard, job] {
                            if (guard)
                                guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                        },
                        Qt::QueuedConnection);
                }
                return;
            }

            const auto &f = job->files.at(i);
            const QFileInfo srcInfo(f.localAudioPath);
            if (!srcInfo.isFile()) {
                if (guard) {
                    const QString errMsg = QStringLiteral("Missing local file: ") + f.localAudioPath;
                    QMetaObject::invokeMethod(
                        guard, [guard, job, errMsg] {
                            if (guard)
                                guard->finishJob(job, failure(errMsg, ErrorCode::Io));
                        },
                        Qt::QueuedConnection);
                }
                return;
            }

            const QString stagedAudio = stage.filePath(f.relativeAudioPath);
            if (!QDir().mkpath(QFileInfo(stagedAudio).absolutePath())) {
                if (guard) {
                    QMetaObject::invokeMethod(
                        guard, [guard, job] {
                            if (guard)
                                guard->finishJob(job, failure(QStringLiteral("Cannot prepare upload staging path"), ErrorCode::Io));
                        },
                        Qt::QueuedConnection);
                }
                return;
            }

            if (!prepareTaggedAudioFile(f, stagedAudio, job->cancelled.get())) {
                if (job->cancelled->load()) {
                    if (guard) {
                        QMetaObject::invokeMethod(
                            guard, [guard, job] {
                                if (guard)
                                    guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                            },
                            Qt::QueuedConnection);
                    }
                    return;
                }
                if (!QFile::link(f.localAudioPath, stagedAudio)) {
                    const auto copied = copyAtomicReadable(f.localAudioPath, stagedAudio, job->cancelled.get());
                    if (!copied) {
                        if (guard) {
                            const auto err = copied.error();
                            QMetaObject::invokeMethod(
                                guard, [guard, job, err] {
                                    if (guard)
                                        guard->finishJob(job, err);
                                },
                                Qt::QueuedConnection);
                        }
                        return;
                    }
                }
            }
            pathMap.insert(f.relativeAudioPath, i);

            if (!f.lrcContent.trimmed().isEmpty()) {
                const QString relLyrics = siblingLyricsRelativePath(f.relativeAudioPath, f.lyricsSuffix);
                sidecarMap.insert(relLyrics, i);
                if (!stagedLrcs.contains(relLyrics)) {
                    stagedLrcs.insert(relLyrics);
                    writeTextAtomic(stage.filePath(relLyrics), f.lrcContent.toUtf8());
                }
            }
            if (!f.localCoverPath.isEmpty() && !f.relativeCoverPath.isEmpty() && QFileInfo(f.localCoverPath).isFile()) {
                sidecarMap.insert(f.relativeCoverPath, i);
                if (!stagedCovers.contains(f.relativeCoverPath)) {
                    stagedCovers.insert(f.relativeCoverPath);
                    const QString stagedCover = stage.filePath(f.relativeCoverPath);
                    if (QDir().mkpath(QFileInfo(stagedCover).absolutePath())) {
                        if (!QFile::link(f.localCoverPath, stagedCover))
                            Q_UNUSED(copyAtomicReadable(f.localCoverPath, stagedCover, job->cancelled.get()))
                    }
                }
            }
        }

        if (guard) {
            QMetaObject::invokeMethod(
                guard, [guard, job, pathMap = std::move(pathMap), sidecarMap = std::move(sidecarMap)]() mutable {
                    if (!guard || job->finished)
                        return;
                    if (job->cancelled->load()) {
                        guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                        return;
                    }
                    job->audioPathToIndex = std::move(pathMap);
                    job->sidecarPathToIndex = std::move(sidecarMap);
                    guard->startRsyncProcess(job);
                },
                Qt::QueuedConnection);
        }
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void NavidromeUploader::startRsyncProcess(const std::shared_ptr<UploadJob> &job) {
    const QString rsyncBin = QStandardPaths::findExecutable(QStringLiteral("rsync"));
    if (rsyncBin.isEmpty() || !job->stagingDir)
        return finishJob(job, failure(QStringLiteral("rsync executable is required on PATH"), ErrorCode::Unavailable));

    QStringList sshParts{QStringLiteral("ssh"), QStringLiteral("-o"), QStringLiteral("BatchMode=yes"),
                         QStringLiteral("-o"), QStringLiteral("ConnectTimeout=15")};
    if (job->config.port > 0)
        sshParts << QStringLiteral("-p") << QString::number(job->config.port);
    if (!job->config.identityFile.isEmpty()) {
        if (job->config.identityFile.contains(QRegularExpression(QStringLiteral("\\s")))) {
            const QString sshCfgPath = job->stagingDir->filePath(QStringLiteral(".nekotune_ssh_config"));
            QByteArray cfg = "Include ~/.ssh/config\nIdentityFile \"" +
                             sanitizeSshConfigValue(job->config.identityFile).toUtf8() + "\"\n";
            if (!writeTextAtomic(sshCfgPath, cfg, false)) {
                finishJob(job, failure(QStringLiteral("Cannot write temporary SSH config"), ErrorCode::Io));
                return;
            }
            QFile::setPermissions(sshCfgPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            sshParts << QStringLiteral("-F") << sshCfgPath;
        } else {
            sshParts << QStringLiteral("-i") << job->config.identityFile;
        }
    }

    const QStringList args{QStringLiteral("-r"),
                           QStringLiteral("-L"),
                           QStringLiteral("--size-only"),
                           QStringLiteral("--chmod=Du=rwx,Dg=rx,Do=rx,Fu=rw,Fg=r,Fo=r"),
                           QStringLiteral("-s"),
                           QStringLiteral("--8-bit-output"),
                           QStringLiteral("--itemize-changes"),
                           QStringLiteral("--out-format=%i|%n"),
                           QStringLiteral("-e"),
                           sshParts.join(QLatin1Char(' ')),
                           job->stagingDir->path() + QLatin1Char('/'),
                           rsyncRemoteDest(job->config)};

    auto *proc = new QProcess(this);
    job->process = proc;
    QPointer<NavidromeUploader> guard(this);

    auto processStdoutLines = [job](bool flushRemainder) {
        auto handleLine = [job](const QString &line) {
            const int bar = line.indexOf(QLatin1Char('|'));
            if (bar <= 0)
                return;
            const QString itemize = line.left(bar);
            const QString rel = line.mid(bar + 1);
            if (!itemize.startsWith(QLatin1String(">f")) && !itemize.startsWith(QLatin1String("cf")))
                return;
            const int idx = job->audioPathToIndex.value(rel, -1);
            if (idx >= 0) {
                if (!job->uploadedAudioIndexes.contains(idx)) {
                    job->uploadedAudioIndexes.insert(idx);
                    if (job->progress)
                        job->progress(job->uploadedAudioIndexes.size(), job->files.size(), job->files.at(idx).title);
                }
                return;
            }
            const auto sidecarIndices = job->sidecarPathToIndex.values(rel);
            for (int sIdx : sidecarIndices) {
                if (!job->uploadedAudioIndexes.contains(sIdx)) {
                    job->uploadedAudioIndexes.insert(sIdx);
                    if (job->progress)
                        job->progress(job->uploadedAudioIndexes.size(), job->files.size(), job->files.at(sIdx).title);
                }
            }
        };
        while (true) {
            const int nl = job->stdoutBuffer.indexOf('\n');
            if (nl < 0)
                break;
            const QString line = QString::fromUtf8(job->stdoutBuffer.left(nl)).trimmed();
            job->stdoutBuffer.remove(0, nl + 1);
            if (!line.isEmpty())
                handleLine(line);
        }
        if (flushRemainder && !job->stdoutBuffer.trimmed().isEmpty()) {
            handleLine(QString::fromUtf8(job->stdoutBuffer).trimmed());
            job->stdoutBuffer.clear();
        }
    };

    connect(proc, &QProcess::readyReadStandardOutput, this, [guard, job, proc, processStdoutLines] {
        if (!guard || job->finished)
            return;
        job->stdoutBuffer += proc->readAllStandardOutput();
        processStdoutLines(false);
    });

    connect(proc, &QProcess::readyReadStandardError, this, [guard, job, proc] {
        if (guard && !job->finished)
            job->stderrBuffer += proc->readAllStandardError();
    });

    connect(proc, &QProcess::errorOccurred, this, [guard, job, proc](QProcess::ProcessError) {
        if (!guard || job->finished)
            return;
        guard->finishJob(job, failure(proc->errorString()));
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [guard, job, proc, processStdoutLines](int code, QProcess::ExitStatus status) {
                if (!guard || job->finished)
                    return;
                job->stdoutBuffer += proc->readAllStandardOutput();
                processStdoutLines(true);
                if (job->cancelled->load()) {
                    guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
                    return;
                }
                if (status != QProcess::NormalExit || code != 0) {
                    const QString err = QString::fromUtf8(job->stderrBuffer).trimmed();
                    guard->finishJob(job, failure(err.isEmpty() ? QStringLiteral("rsync exited with code %1").arg(code)
                                                                : err));
                    return;
                }
                NavidromeUploadResult res;
                res.uploaded = job->uploadedAudioIndexes.size();
                res.skipped = qMax(0, job->files.size() - res.uploaded);
                res.succeededPaths.reserve(job->files.size());
                for (const auto &f : job->files)
                    res.succeededPaths.append(f.relativeAudioPath);
                if (job->progress)
                    job->progress(job->files.size(), job->files.size(), {});
                guard->finishJob(job, res);
            });

    proc->start(rsyncBin, args);
}

void NavidromeUploader::startWebDavUpload(const std::shared_ptr<UploadJob> &job) {
    QPointer<NavidromeUploader> guard(this);

    auto makeReq = [job](const QString &relPath, bool trailingSlash = false) {
        QNetworkRequest req(appendRelativeUrlPath(job->config.webdavUrl, relPath, trailingSlash));
        req.setTransferTimeout(kRequestTimeoutMs);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
        const QByteArray auth = basicAuthHeader(job->config.username, job->password);
        if (!auth.isEmpty())
            req.setRawHeader("Authorization", auth);
        return req;
    };

    auto sendPut = std::make_shared<std::function<void(const QString &, const QByteArray &, const QString &,
                                                       std::function<void(Result<void>)>)>>();
    auto sendHead = std::make_shared<std::function<void(const QString &, std::function<void(int)>)>>();
    auto ensureDirChain = std::make_shared<std::function<void(const QString &, std::function<void(Result<void>)>)>>();
    auto processNextFile = std::make_shared<std::function<void()>>();

    *sendHead = [guard, job, makeReq](const QString &relPath, std::function<void(int)> cb) {
        if (!guard || job->finished || job->cancelled->load())
            return;
        auto *reply = guard->m_network.head(makeReq(relPath));
        job->reply = reply;
        connect(reply, &QNetworkReply::finished, guard, [guard, job, reply, cb = std::move(cb)]() mutable {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            reply->deleteLater();
            if (!guard || job->finished || job->cancelled->load())
                return;
            if (job->reply == reply)
                job->reply = nullptr;
            cb(status);
        });
    };

    *sendPut = [guard, job, makeReq](const QString &relPath, const QByteArray &data, const QString &localFilePath,
                                     std::function<void(Result<void>)> cb) {
        if (!guard || job->finished || job->cancelled->load())
            return;
        auto req = makeReq(relPath);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
        QNetworkReply *reply = nullptr;
        if (!localFilePath.isEmpty()) {
            auto *file = new QFile(localFilePath);
            if (!file->open(QIODevice::ReadOnly)) {
                const QString err = file->errorString();
                delete file;
                cb(failure(err, ErrorCode::Io));
                return;
            }
            req.setHeader(QNetworkRequest::ContentLengthHeader, file->size());
            reply = guard->m_network.put(req, file);
            file->setParent(reply);
        } else {
            req.setHeader(QNetworkRequest::ContentLengthHeader, data.size());
            reply = guard->m_network.put(req, data);
        }
        job->reply = reply;
        connect(reply, &QNetworkReply::finished, guard, [guard, job, reply, cb = std::move(cb)]() mutable {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto err = reply->error();
            const QString errStr = redactUploadError(reply->errorString());
            reply->deleteLater();
            if (!guard || job->finished || job->cancelled->load())
                return;
            if (job->reply == reply)
                job->reply = nullptr;
            if (status >= 200 && status < 300) {
                cb({});
                return;
            }
            if (status == 401 || status == 403)
                cb(failure(QStringLiteral("WebDAV authentication failed"), ErrorCode::PermissionDenied));
            else
                cb(failure(err != QNetworkReply::NoError ? errStr : QStringLiteral("WebDAV PUT HTTP %1").arg(status)));
        });
    };

    *ensureDirChain = [guard, job, makeReq](const QString &dirRelPath, std::function<void(Result<void>)> cb) {
        if (dirRelPath.isEmpty() || dirRelPath == QLatin1String(".")) {
            cb({});
            return;
        }
        const QStringList parts = dirRelPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QStringList prefixes;
        QString acc;
        for (const auto &part : parts) {
            acc = acc.isEmpty() ? part : (acc + QLatin1Char('/') + part);
            if (!job->createdWebDavDirs.contains(acc))
                prefixes.append(acc);
        }
        auto step = std::make_shared<std::function<void(int)>>();
        *step = [guard, job, makeReq, prefixes, cb, step](int idx) mutable {
            if (!guard || job->finished || job->cancelled->load())
                return;
            if (idx >= prefixes.size()) {
                cb({});
                return;
            }
            const QString prefix = prefixes.at(idx);
            auto *reply = guard->m_network.sendCustomRequest(makeReq(prefix, true), "MKCOL");
            job->reply = reply;
            connect(reply, &QNetworkReply::finished, guard, [guard, job, reply, prefix, idx, cb, step]() mutable {
                const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const auto err = reply->error();
                const QString errStr = redactUploadError(reply->errorString());
                reply->deleteLater();
                if (!guard || job->finished || job->cancelled->load())
                    return;
                if (job->reply == reply)
                    job->reply = nullptr;
                if (status == 200 || status == 201 || status == 204 || status == 301 || status == 302 ||
                    status == 405) {
                    job->createdWebDavDirs.insert(prefix);
                    (*step)(idx + 1);
                    return;
                }
                if (status == 401 || status == 403)
                    cb(failure(QStringLiteral("WebDAV authentication failed"), ErrorCode::PermissionDenied));
                else
                    cb(failure(err != QNetworkReply::NoError ? errStr
                                                             : QStringLiteral("WebDAV MKCOL HTTP %1").arg(status)));
            });
        };
        (*step)(0);
    };

    *processNextFile = [guard, job, makeReq, sendHead, sendPut, ensureDirChain, processNextFile]() mutable {
        if (!guard || job->finished)
            return;
        if (job->cancelled->load()) {
            guard->finishJob(job, failure(QStringLiteral("Upload cancelled"), ErrorCode::Cancelled));
            return;
        }
        if (job->webdavFileIndex >= job->files.size()) {
            if (job->progress)
                job->progress(job->files.size(), job->files.size(), {});
            guard->finishJob(job, job->result);
            return;
        }

        const int idx = job->webdavFileIndex++;
        const auto f = job->files.at(idx);
        const QString title = f.title.isEmpty() ? QFileInfo(f.localAudioPath).completeBaseName() : f.title;
        if (job->progress)
            job->progress(idx, job->files.size(), title);

        const QFileInfo srcInfo(f.localAudioPath);
        if (!srcInfo.isFile()) {
            ++job->result.failed;
            job->result.errors.append(QStringLiteral("Missing local file: ") + f.localAudioPath);
            (*processNextFile)();
            return;
        }
        if (!job->stagingDir) {
            job->stagingDir = std::make_unique<QTemporaryDir>();
        }
        QString effectiveAudioPath = f.localAudioPath;
        if (job->stagingDir && job->stagingDir->isValid()) {
            const QString stagedPath = job->stagingDir->filePath(
                QString::number(idx) + QLatin1Char('.') + srcInfo.suffix().trimmed().toLower());
            if (prepareTaggedAudioFile(f, stagedPath, job->cancelled.get()))
                effectiveAudioPath = stagedPath;
        }
        const QFileInfo effectiveInfo(effectiveAudioPath);

        struct FileOutcome {
            bool anyChanged = false;
            bool failed = false;
        };
        auto outcome = std::make_shared<FileOutcome>();

        auto finalizeFile = [job, f, outcome, processNextFile]() mutable {
            if (outcome->failed) {
                ++job->result.failed;
            } else {
                if (outcome->anyChanged)
                    ++job->result.uploaded;
                else
                    ++job->result.skipped;
                job->result.succeededPaths.append(f.relativeAudioPath);
            }
            (*processNextFile)();
        };

        auto uploadSidecars = [guard, job, f, title, outcome, sendHead, sendPut, finalizeFile]() mutable {
            auto uploadCover = [guard, job, f, outcome, sendHead, sendPut, finalizeFile]() mutable {
                if (f.localCoverPath.isEmpty() || f.relativeCoverPath.isEmpty() ||
                    job->coverRelativePaths.contains(f.relativeCoverPath) || !QFileInfo(f.localCoverPath).isFile()) {
                    finalizeFile();
                    return;
                }
                job->coverRelativePaths.insert(f.relativeCoverPath);
                (*sendHead)(f.relativeCoverPath, [guard, f, outcome, sendPut, finalizeFile](int headStatus) mutable {
                    if (headStatus == 200) {
                        finalizeFile();
                        return;
                    }
                    (*sendPut)(f.relativeCoverPath, {}, f.localCoverPath, [outcome, finalizeFile](Result<void> res) mutable {
                        if (res)
                            outcome->anyChanged = true;
                        finalizeFile();
                    });
                });
            };

            if (f.lrcContent.trimmed().isEmpty()) {
                uploadCover();
                return;
            }
            const QString relLyrics = siblingLyricsRelativePath(f.relativeAudioPath, f.lyricsSuffix);
            (*sendPut)(relLyrics, f.lrcContent.toUtf8(), {}, [job, title, outcome, uploadCover](Result<void> res) mutable {
                if (!res) {
                    outcome->failed = true;
                    job->result.errors.append(title + QStringLiteral(": ") + res.error().message);
                } else {
                    outcome->anyChanged = true;
                }
                uploadCover();
            });
        };

        const QString dirPath = QFileInfo(f.relativeAudioPath).path();
        (*ensureDirChain)(dirPath, [guard, job, f, title, outcome, effectiveAudioPath, effectiveInfo, makeReq, sendPut,
                                    uploadSidecars, finalizeFile](Result<void> dirRes) mutable {
            if (!guard || job->finished)
                return;
            if (!dirRes) {
                outcome->failed = true;
                job->result.errors.append(title + QStringLiteral(": ") + dirRes.error().message);
                finalizeFile();
                return;
            }
            auto *headReply = guard->m_network.head(makeReq(f.relativeAudioPath));
            job->reply = headReply;
            connect(headReply, &QNetworkReply::finished, guard,
                    [guard, job, headReply, f, title, outcome, effectiveAudioPath, effectiveInfo, sendPut,
                     uploadSidecars, finalizeFile]() mutable {
                        const int status = headReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                        const qint64 remoteLen = headReply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
                        headReply->deleteLater();
                        if (!guard || job->finished || job->cancelled->load())
                            return;
                        if (job->reply == headReply)
                            job->reply = nullptr;
                        if (status == 200 && remoteLen == effectiveInfo.size()) {
                            uploadSidecars();
                            return;
                        }
                        (*sendPut)(f.relativeAudioPath, {}, effectiveAudioPath,
                                   [job, title, outcome, uploadSidecars, finalizeFile](Result<void> putRes) mutable {
                                       if (!putRes) {
                                           outcome->failed = true;
                                           job->result.errors.append(title + QStringLiteral(": ") + putRes.error().message);
                                           finalizeFile();
                                           return;
                                       }
                                       outcome->anyChanged = true;
                                       uploadSidecars();
                                   });
                    });
        });
    };

    (*processNextFile)();
}

} // namespace nekotune
