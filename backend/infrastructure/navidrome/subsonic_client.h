#pragma once

#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>
#include <functional>

class QNetworkReply;
class QJsonObject;

namespace nekotune {

class SubsonicClient final : public QObject {
    Q_OBJECT
  public:
    explicit SubsonicClient(QObject *parent = nullptr);
    ~SubsonicClient() override;

    static QUrl buildUrl(const QString &baseUrl, const QString &username, const QString &password,
                         const QString &endpoint, const QVector<QPair<QString, QString>> &extra = {});
    static QString redactError(const QString &message);

    void close();

    void ping(const NavidromeServer &server, const QString &password,
              std::function<void(Result<NavidromePingInfo>)> done);

    void albums(const NavidromeServer &server, const QString &password, const QString &listType, int offset,
                int size, std::function<void(Result<QVector<NavidromeAlbum>>)> done);
    void album(const NavidromeServer &server, const QString &password, const QString &albumId,
               std::function<void(Result<NavidromeAlbum>)> done);
    void artists(const NavidromeServer &server, const QString &password,
                 std::function<void(Result<QVector<NavidromeArtist>>)> done);
    void artist(const NavidromeServer &server, const QString &password, const QString &artistId,
                std::function<void(Result<NavidromeArtist>)> done);
    void playlists(const NavidromeServer &server, const QString &password,
                   std::function<void(Result<QVector<NavidromePlaylist>>)> done);
    void playlist(const NavidromeServer &server, const QString &password, const QString &playlistId,
                  std::function<void(Result<NavidromePlaylist>)> done);
    void starred(const NavidromeServer &server, const QString &password,
                 std::function<void(Result<NavidromeStarred>)> done);
    void randomSongs(const NavidromeServer &server, const QString &password, int size,
                     std::function<void(Result<QVector<NavidromeSong>>)> done);
    void search(const NavidromeServer &server, const QString &password, const QString &query, int songCount,
                int albumCount, int artistCount, std::function<void(Result<NavidromeSearchResult>)> done);

    void setStarred(const NavidromeServer &server, const QString &password, const QString &kind,
                    const QString &itemId, bool starred, std::function<void(Result<void>)> done);
    void createPlaylist(const NavidromeServer &server, const QString &password, const QString &name,
                        const QStringList &songIds, std::function<void(Result<NavidromePlaylist>)> done);
    void updatePlaylist(const NavidromeServer &server, const QString &password,
                        const NavidromePlaylistUpdate &update, std::function<void(Result<void>)> done);
    void deletePlaylist(const NavidromeServer &server, const QString &password, const QString &playlistId,
                        std::function<void(Result<void>)> done);
    void scrobble(const NavidromeServer &server, const QString &password, const QString &songId,
                  bool submission, qint64 timeMs, std::function<void(Result<void>)> done);

    void fetchLyrics(const NavidromeServer &server, const QString &password, const QString &songId,
                     const QString &title, const QString &artist,
                     std::function<void(Result<NavidromeLyrics>)> done);

    void startScan(const NavidromeServer &server, const QString &password,
                   std::function<void(Result<NavidromeScanStatus>)> done);
    void scanStatus(const NavidromeServer &server, const QString &password,
                    std::function<void(Result<NavidromeScanStatus>)> done);

  private:
    void getJson(const QUrl &url, std::function<void(Result<QJsonObject>)> done);

    QNetworkAccessManager m_network;
    QSet<QNetworkReply *> m_active;
};

} // namespace nekotune
