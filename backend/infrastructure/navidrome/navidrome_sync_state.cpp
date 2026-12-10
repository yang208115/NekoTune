#include "infrastructure/navidrome/navidrome_sync_state.h"
#include "app_paths.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace nekotune {
namespace {

constexpr int kSyncStateVersion = 1;

void hashString(QCryptographicHash &hash, const QString &value) {
    const QByteArray utf8 = value.toUtf8();
    const quint32 len = quint32(utf8.size());
    hash.addData(QByteArrayView(reinterpret_cast<const char *>(&len), sizeof(len)));
    hash.addData(utf8);
}

void hashInt64(QCryptographicHash &hash, qint64 value) {
    hash.addData(QByteArrayView(reinterpret_cast<const char *>(&value), sizeof(value)));
}

} // namespace

QString NavidromeSyncState::stateFilePath(const QString &serverId) {
    return AppPaths::configFile(QStringLiteral("navidrome-sync-state-") + serverId + QStringLiteral(".json"));
}

QString NavidromeSyncState::targetSignature(const NavidromeUploadConfig &config) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hashString(hash, QStringLiteral("target-v1"));
    hashString(hash, config.mode);
    hashString(hash, config.host);
    hashInt64(hash, config.port);
    hashString(hash, config.username);
    hashString(hash, config.remotePath);
    hashString(hash, config.webdavUrl);
    return QString::fromLatin1(hash.result().toHex());
}

QString NavidromeSyncState::trackFingerprint(const NavidromeUploadFile &file) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hashString(hash, QStringLiteral("track-v2"));
    hashString(hash, file.relativeAudioPath);
    hashString(hash, file.audioHash);

    const QFileInfo audioInfo(file.localAudioPath);
    hashInt64(hash, audioInfo.exists() ? audioInfo.size() : -1);
    hashInt64(hash, audioInfo.exists() ? audioInfo.lastModified().toMSecsSinceEpoch() : -1);

    hashString(hash, file.title);
    hashString(hash, file.artist);
    hashString(hash, file.album);
    hashString(hash, file.albumArtist);
    hashString(hash, file.genre);
    hashInt64(hash, file.year);
    hashInt64(hash, file.trackNumber);
    hashInt64(hash, file.discNumber);

    hashString(hash, file.relativeCoverPath);
    hashString(hash, file.localCoverPath);
    if (!file.localCoverPath.isEmpty()) {
        const QFileInfo coverInfo(file.localCoverPath);
        hashInt64(hash, coverInfo.exists() ? coverInfo.size() : -1);
        hashInt64(hash, coverInfo.exists() ? coverInfo.lastModified().toMSecsSinceEpoch() : -1);
    }

    hashString(hash, (file.lyricsSuffix == QLatin1String("elrc")) ? QStringLiteral("elrc") : QStringLiteral("lrc"));
    const QByteArray lyricsHash =
        QCryptographicHash::hash(file.lrcContent.toUtf8(), QCryptographicHash::Sha256).toHex();
    hash.addData(lyricsHash);

    return QString::fromLatin1(hash.result().toHex());
}

QString NavidromeSyncState::siblingLyricsRelativePath(const QString &relativeAudioPath, const QString &lyricsSuffix) {
    const QFileInfo info(relativeAudioPath);
    const QString base = info.completeBaseName();
    const QString dir = info.path();
    const QString ext = (lyricsSuffix == QLatin1String("elrc")) ? QStringLiteral(".elrc") : QStringLiteral(".lrc");
    const QString name = base + ext;
    return (dir.isEmpty() || dir == QLatin1String(".")) ? name : (dir + QLatin1Char('/') + name);
}

QHash<QString, QString> NavidromeSyncState::load(const QString &serverId, const QString &expectedTargetSignature) {
    QHash<QString, QString> entries;
    if (serverId.trimmed().isEmpty())
        return entries;

    QFile file(stateFilePath(serverId));
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
        return entries;

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return entries;

    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt() != kSyncStateVersion)
        return entries;
    if (root.value(QStringLiteral("target_signature")).toString() != expectedTargetSignature)
        return entries;

    const QJsonObject filesObj = root.value(QStringLiteral("files")).toObject();
    for (auto it = filesObj.constBegin(); it != filesObj.constEnd(); ++it) {
        if (it.value().isString())
            entries.insert(it.key(), it.value().toString());
    }
    return entries;
}

bool NavidromeSyncState::save(const QString &serverId, const QString &targetSignature,
                              const QHash<QString, QString> &entries) {
    if (serverId.trimmed().isEmpty())
        return false;

    QJsonObject filesObj;
    for (auto it = entries.cbegin(); it != entries.cend(); ++it)
        filesObj.insert(it.key(), it.value());

    QJsonObject root;
    root.insert(QStringLiteral("version"), kSyncStateVersion);
    root.insert(QStringLiteral("target_signature"), targetSignature);
    root.insert(QStringLiteral("files"), filesObj);

    QSaveFile file(stateFilePath(serverId));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (file.write(json) != json.size())
        return false;
    return file.commit();
}

void NavidromeSyncState::remove(const QString &serverId) {
    if (!serverId.trimmed().isEmpty())
        QFile::remove(stateFilePath(serverId));
}

} // namespace nekotune
