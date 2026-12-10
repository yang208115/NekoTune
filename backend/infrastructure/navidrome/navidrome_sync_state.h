#pragma once

#include "domain/navidrome/navidrome_types.h"
#include <QHash>
#include <QString>

namespace nekotune {

class NavidromeSyncState {
  public:
    static QString stateFilePath(const QString &serverId);
    static QString targetSignature(const NavidromeUploadConfig &config);
    static QString trackFingerprint(const NavidromeUploadFile &file);
    static QString siblingLyricsRelativePath(const QString &relativeAudioPath, const QString &lyricsSuffix);

    static QHash<QString, QString> load(const QString &serverId, const QString &expectedTargetSignature);
    static bool save(const QString &serverId, const QString &targetSignature, const QHash<QString, QString> &entries);
    static void remove(const QString &serverId);
};

} // namespace nekotune
