#pragma once

#include "domain/library/library_types.h"
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace nekotune {

inline QString navidromeTrackKey(const QString &serverId, const QString &songId) {
    return serverId + QLatin1Char(':') + songId;
}

inline std::optional<QPair<QString, QString>> parseNavidromeTrackKey(const QString &providerTrackId) {
    const int sep = providerTrackId.indexOf(QLatin1Char(':'));
    if (sep <= 0 || sep + 1 >= providerTrackId.size())
        return std::nullopt;
    return QPair<QString, QString>{providerTrackId.left(sep), providerTrackId.mid(sep + 1)};
}

struct NavidromeUploadConfig {
    QString mode; // "", "ssh", "local_dir", "webdav"
    QString host;
    int port = 0;
    QString username;
    QString remotePath;
    QString identityFile;
    QString webdavUrl;
    bool passwordSaved = false;
    QString credentialError;

    bool configured() const {
        if (mode == QLatin1String("ssh"))
            return !host.trimmed().isEmpty() && !remotePath.trimmed().isEmpty();
        if (mode == QLatin1String("local_dir"))
            return !remotePath.trimmed().isEmpty();
        if (mode == QLatin1String("webdav"))
            return !webdavUrl.trimmed().isEmpty();
        return false;
    }
};

struct NavidromeServer {
    QString id;
    QString name;
    QString baseUrl;
    QString username;
    bool scrobbleEnabled = true;
    bool passwordSaved = false;
    bool active = false;
    QString credentialError;
    NavidromeUploadConfig upload;
};

struct NavidromeServerUpdate {
    QString id;
    QString name;
    QString baseUrl;
    QString username;
    std::optional<QString> password;
    bool scrobbleEnabled = true;
    bool activate = true;
    std::optional<NavidromeUploadConfig> upload;
    std::optional<QString> uploadPassword;
    bool clearUploadPassword = false;
};

struct NavidromeScanStatus {
    bool scanning = false;
    int count = 0;
    int folderCount = 0;
    QString lastScan;
};

struct NavidromeUploadTestInfo {
    QString mode;
    QString detail;
};

struct NavidromeUploadFile {
    int songId = 0;
    QString title;
    QString artist;
    QString album;
    QString albumArtist;
    QString genre;
    int year = 0;
    int trackNumber = 0;
    int discNumber = 0;
    QString audioHash;
    QString localAudioPath;
    QString relativeAudioPath;
    QString lrcContent;
    QString lyricsSuffix = QStringLiteral("lrc");
    QString localCoverPath;
    QString relativeCoverPath;
};

struct NavidromeUploadResult {
    int uploaded = 0;
    int skipped = 0;
    int failed = 0;
    QStringList errors;
    QStringList succeededPaths;
};

struct NavidromeSyncRequest {
    QString serverId;
    QVector<int> songIds;
    QVector<int> playlistIds;
    bool allLocalSongs = false;
    bool allPlaylists = false;
    bool uploadMissing = true;
    bool triggerScan = true;
    bool incremental = true;
};

struct NavidromeSyncStatus {
    QString task;
    QString serverId;
    QString state = QStringLiteral("idle");
    QString phase;
    int completed = 0;
    int total = 0;
    int uploaded = 0;
    int skipped = 0;
    int matched = 0;
    int failed = 0;
    int playlistsSynced = 0;
    int scanCount = 0;
    QString currentItem;
    QString message;
    QStringList warnings;
    QStringList unmatched;
};

struct NavidromePingInfo {
    QString serverId;
    QString status;
    QString version;
    QString type;
    QString serverVersion;
    bool openSubsonic = false;
};

struct NavidromeSong {
    QString serverId;
    QString id;
    QString title;
    QString artist;
    QString album;
    QString albumId;
    QString artistId;
    QString coverArtId;
    qint64 durationMs = 0;
    int track = 0;
    int discNumber = 0;
    int year = 0;
    QString genre;
    QString suffix;
    QString contentType;
    qint64 bitRate = 0;
    qint64 size = 0;
    bool starred = false;
    int playCount = 0;

    QString coverUri() const {
        return coverArtId.isEmpty()
                   ? QString()
                   : QStringLiteral("navidrome-cover://") + serverId + QLatin1Char('/') + coverArtId;
    }

    SongMetadata toSongMetadata() const {
        SongMetadata song;
        song.customTitle = title;
        song.artist = artist;
        song.sourceName = title;
        song.durationMs = qMax<qint64>(0, durationMs);
        song.providerId = QStringLiteral("navidrome");
        song.providerTrackId = navidromeTrackKey(serverId, id);
        song.album = album;
        song.coverUrl = coverUri();
        song.importSource = QStringLiteral("navidrome");
        song.genre = genre;
        song.year = year;
        song.trackNumber = track;
        song.discNumber = discNumber;
        return song;
    }
};

struct NavidromeAlbum {
    QString serverId;
    QString id;
    QString name;
    QString artist;
    QString artistId;
    QString coverArtId;
    int songCount = 0;
    qint64 durationMs = 0;
    int year = 0;
    QString genre;
    bool starred = false;
    QVector<NavidromeSong> songs;

    QString coverUri() const {
        return coverArtId.isEmpty()
                   ? QString()
                   : QStringLiteral("navidrome-cover://") + serverId + QLatin1Char('/') + coverArtId;
    }
};

struct NavidromeArtist {
    QString serverId;
    QString id;
    QString name;
    QString coverArtId;
    int albumCount = 0;
    bool starred = false;
    QVector<NavidromeAlbum> albums;

    QString coverUri() const {
        return coverArtId.isEmpty()
                   ? QString()
                   : QStringLiteral("navidrome-cover://") + serverId + QLatin1Char('/') + coverArtId;
    }
};

struct NavidromePlaylist {
    QString serverId;
    QString id;
    QString name;
    QString comment;
    QString owner;
    QString coverArtId;
    int songCount = 0;
    qint64 durationMs = 0;
    bool isPublic = false;
    QVector<NavidromeSong> entries;

    QString coverUri() const {
        return coverArtId.isEmpty()
                   ? QString()
                   : QStringLiteral("navidrome-cover://") + serverId + QLatin1Char('/') + coverArtId;
    }
};

struct NavidromeSearchResult {
    QVector<NavidromeSong> songs;
    QVector<NavidromeAlbum> albums;
    QVector<NavidromeArtist> artists;
};

struct NavidromeStarred {
    QVector<NavidromeSong> songs;
    QVector<NavidromeAlbum> albums;
    QVector<NavidromeArtist> artists;
};

struct NavidromeLyrics {
    QString krcLyrics;
    QString syncedLyrics;
    QString plainLyrics;
    QString source;
    bool isEmpty() const {
        return krcLyrics.trimmed().isEmpty() && syncedLyrics.trimmed().isEmpty() && plainLyrics.trimmed().isEmpty();
    }
};

struct NavidromePlaylistUpdate {
    QString playlistId;
    std::optional<QString> name;
    std::optional<QString> comment;
    std::optional<bool> isPublic;
    QStringList songIdsToAdd;
    QVector<int> songIndexesToRemove;
};

} // namespace nekotune
