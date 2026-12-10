#include "app_paths.h"
#include "application/library/collection_service.h"
#include "application/library/library_service.h"
#include "application/library/playlist_service.h"
#include "application/lyrics/lyrics_service.h"
#include "application/navidrome/navidrome_scrobbler.h"
#include "application/navidrome/navidrome_service.h"
#include "application/playback/player_engine.h"
#include "application/playback/queue_service.h"
#include "controllers/navidrome_controller.h"
#include "domain/lyrics/krc_parser.h"
#include "domain/lyrics/lyrics_types.h"
#include "domain/playback/playback_backend.h"
#include "infrastructure/credentials/credential_store.h"
#include "infrastructure/extensions/host_gateway.h"
#include "infrastructure/library/import_executor.h"
#include "infrastructure/library/music_directory.h"
#include "infrastructure/lyrics/lyrics_storage.h"
#include "infrastructure/navidrome/navidrome_backend.h"
#include "infrastructure/navidrome/navidrome_lyrics_provider.h"
#include "infrastructure/navidrome/navidrome_settings.h"
#include "ipc_client.h"
#include "runtime/backend_session.h"
#include "storage/database_session.h"
#include "storage/playlist_repository.h"
#include "storage/queue_repository.h"
#include "storage/song_repository.h"
#include "storage/tag_repository.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QtTest>

using namespace nekotune;

namespace {

class MemoryCredentials final : public CredentialStore {
  public:
    QHash<QString, QByteArray> values;
    bool locked = false;
    Result<std::optional<QByteArray>> read(const QString &id) override {
        if (locked)
            return failure("locked");
        return values.contains(id) ? std::optional<QByteArray>{values.value(id)} : std::optional<QByteArray>{};
    }
    Result<void> write(const QString &id, const QByteArray &secret) override {
        if (locked)
            return failure("locked");
        values[id] = secret;
        return {};
    }
    Result<void> remove(const QString &id) override {
        if (locked)
            return failure("locked");
        values.remove(id);
        return {};
    }
};

class StubPlaybackBackend final : public IPlaybackBackend {
  public:
    QString backendName() const override { return QStringLiteral("stub"); }
    PlayerState state() const { return m_state; }
    qint64 position() const override { return m_position; }
    qint64 duration() const override { return m_duration; }
    double volume() const override { return m_volume; }
    QUrl source() const override { return m_source; }
    void setSource(const QUrl &source) override {
        m_source = source;
        if (source.isEmpty()) {
            m_state = PlayerState::Stopped;
            emit stateChanged(m_state);
        }
    }
    void play() override {
        m_state = PlayerState::Playing;
        emit stateChanged(m_state);
    }
    void pause() override {
        m_state = PlayerState::Paused;
        emit stateChanged(m_state);
    }
    void stop() override {
        m_state = PlayerState::Stopped;
        emit stateChanged(m_state);
    }
    void seek(qint64 position) override {
        m_position = position;
        emit seeked(position);
    }
    void setVolume(double volume) override { m_volume = volume; }
    void setPlaybackRate(double rate) override { m_rate = rate; }
    double playbackRate() const override { return m_rate; }
    bool supportsPlaybackRate() const override { return false; }
    AudioMetadata metadata() const override { return {}; }
    QList<AudioOutputDevice> audioOutputs() const override { return {}; }
    QString activeAudioOutputId() const override { return {}; }
    bool audioOutputAvailable() const override { return true; }
    void setAudioOutput(const QString &, const QString & = {}) override {}
    void suspendAudioOutput() override {}

    void setPosition(qint64 pos) {
        m_position = pos;
        emit positionChanged(pos);
    }
    void setDuration(qint64 dur) {
        m_duration = dur;
        emit durationChanged(dur);
    }

  private:
    QUrl m_source;
    PlayerState m_state = PlayerState::Stopped;
    qint64 m_position = 0;
    qint64 m_duration = 120000;
    double m_volume = 1.0;
    double m_rate = 1.0;
};

QByteArray minimalWavBytes() {
    QByteArray wav;
    const quint32 sampleRate = 44100;
    const quint16 channels = 2;
    const quint16 bits = 16;
    const quint32 dataBytes = 44100 * channels * (bits / 8) / 10; // 0.1s silence
    auto appendU32 = [&wav](quint32 v) {
        wav.append(char(v & 0xff));
        wav.append(char((v >> 8) & 0xff));
        wav.append(char((v >> 16) & 0xff));
        wav.append(char((v >> 24) & 0xff));
    };
    auto appendU16 = [&wav](quint16 v) {
        wav.append(char(v & 0xff));
        wav.append(char((v >> 8) & 0xff));
    };
    wav.append("RIFF");
    appendU32(36 + dataBytes);
    wav.append("WAVEfmt ");
    appendU32(16);
    appendU16(1);
    appendU16(channels);
    appendU32(sampleRate);
    appendU32(sampleRate * channels * (bits / 8));
    appendU16(channels * (bits / 8));
    appendU16(bits);
    wav.append("data");
    appendU32(dataBytes);
    wav.append(QByteArray(int(dataBytes), '\0'));
    return wav;
}

class MockSubsonicServer final : public QTcpServer {
  public:
    struct RecordedRequest {
        QByteArray method;
        QString path;
        QUrlQuery query;
        QByteArray range;
    };

    QString expectedUser = QStringLiteral("alice");
    QString expectedPassword = QStringLiteral("s3cr3t");
    QString subpath = QStringLiteral("/music");
    QByteArray audioBytes = minimalWavBytes();
    QByteArray coverBytes = QByteArray("\x89PNG\r\n\x1a\nMOCKPNG", 15);
    bool returnLyrics = true;
    bool returnClassicLyricsOnly = false;
    bool returnEnhancedLyrics = false;
    bool scanActive = false;
    int scanPollsRemaining = 0;
    int startScanCalls = 0;
    int scanCount = 1;
    QStringList createdPlaylistNames;
    QStringList createdPlaylistSongIds;
    QStringList updatedPlaylistAddIds;
    QVector<NavidromeSong> extraSearchSongs;
    bool exposePreexistingMixPlaylist = false;
    bool extraSongsVisibleBeforeScan = true;
    bool scanCompletedOnce = false;
    QList<RecordedRequest> requests;

    int coverHitCount() const {
        int count = 0;
        for (const auto &r : requests)
            if (r.path.endsWith(QLatin1String("/rest/getCoverArt.view")))
                ++count;
        return count;
    }

    QList<RecordedRequest> scrobbleRequests() const {
        QList<RecordedRequest> out;
        for (const auto &r : requests)
            if (r.path.endsWith(QLatin1String("/rest/scrobble.view")))
                out.append(r);
        return out;
    }

    QUrl baseUrl() const {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(subpath));
    }

    MockSubsonicServer() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
                    *buffer += socket->readAll();
                    const int end = buffer->indexOf("\r\n\r\n");
                    if (end < 0 || socket->property("handled").toBool())
                        return;
                    socket->setProperty("handled", true);
                    const auto lines = buffer->left(end).split('\n');
                    const auto reqLine = lines.value(0).trimmed().split(' ');
                    const QByteArray method = reqLine.value(0);
                    const QUrl target(QString::fromUtf8(reqLine.value(1)));
                    QByteArray range;
                    for (qsizetype i = 1; i < lines.size(); ++i) {
                        const auto line = lines[i].trimmed();
                        const int colon = line.indexOf(':');
                        if (colon > 0 && line.left(colon).trimmed().toLower() == "range")
                            range = line.mid(colon + 1).trimmed();
                    }
                    const QUrlQuery query(target);
                    requests.append({method, target.path(), query, range});
                    respond(socket, method, target.path(), query, range);
                });
            }
        });
    }

  private:
    bool authorized(const QUrlQuery &query) const {
        const QString user = query.queryItemValue(QStringLiteral("u"));
        const QString salt = query.queryItemValue(QStringLiteral("s"));
        const QString token = query.queryItemValue(QStringLiteral("t"));
        if (user != expectedUser || salt.isEmpty())
            return false;
        const QByteArray expected =
            QCryptographicHash::hash((expectedPassword + salt).toUtf8(), QCryptographicHash::Md5).toHex();
        return token == QString::fromLatin1(expected);
    }

    static void sendJson(QTcpSocket *socket, const QJsonObject &body, int status = 200) {
        const QByteArray raw = QJsonDocument(QJsonObject{{QStringLiteral("subsonic-response"), body}})
                                   .toJson(QJsonDocument::Compact);
        socket->write("HTTP/1.1 " + QByteArray::number(status) +
                      " OK\r\nContent-Type: application/json\r\nContent-Length: " +
                      QByteArray::number(raw.size()) + "\r\nConnection: close\r\n\r\n" + raw);
        socket->disconnectFromHost();
    }

    QJsonObject sampleSong(const QString &id, const QString &title, bool starred = false) const {
        QJsonObject obj{
            {QStringLiteral("id"), id},
            {QStringLiteral("title"), title},
            {QStringLiteral("artist"), QStringLiteral("Neko Artist")},
            {QStringLiteral("album"), QStringLiteral("Starlight Album")},
            {QStringLiteral("albumId"), QStringLiteral("alb-1")},
            {QStringLiteral("artistId"), QStringLiteral("art-1")},
            {QStringLiteral("coverArt"), QStringLiteral("cov-1")},
            {QStringLiteral("duration"), 120},
            {QStringLiteral("track"), 1},
            {QStringLiteral("year"), 2025},
            {QStringLiteral("genre"), QStringLiteral("Electronic")},
            {QStringLiteral("suffix"), QStringLiteral("wav")},
        };
        if (starred)
            obj.insert(QStringLiteral("starred"), QStringLiteral("2026-01-01T00:00:00Z"));
        return obj;
    }

    void respond(QTcpSocket *socket, const QByteArray &method, const QString &path, const QUrlQuery &query,
                 const QByteArray &range) {
        const QString prefix = subpath + QStringLiteral("/rest/");
        if (!path.startsWith(prefix)) {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
            return;
        }
        const QString ep = path.mid(prefix.size());
        if (!authorized(query)) {
            sendJson(socket,
                     {{QStringLiteral("status"), QStringLiteral("failed")},
                      {QStringLiteral("version"), QStringLiteral("1.16.1")},
                      {QStringLiteral("error"),
                       QJsonObject{{QStringLiteral("code"), 40}, {QStringLiteral("message"), QStringLiteral("Wrong username or password")}}}});
            return;
        }

        if (ep == QLatin1String("ping.view")) {
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("version"), QStringLiteral("1.16.1")},
                              {QStringLiteral("type"), QStringLiteral("navidrome")},
                              {QStringLiteral("serverVersion"), QStringLiteral("0.53.0")},
                              {QStringLiteral("openSubsonic"), true}});
        } else if (ep == QLatin1String("getAlbumList2.view")) {
            QJsonObject alb{
                {QStringLiteral("id"), QStringLiteral("alb-1")},
                {QStringLiteral("name"), QStringLiteral("Starlight Album")},
                {QStringLiteral("artist"), QStringLiteral("Neko Artist")},
                {QStringLiteral("artistId"), QStringLiteral("art-1")},
                {QStringLiteral("coverArt"), QStringLiteral("cov-1")},
                {QStringLiteral("songCount"), 1},
                {QStringLiteral("duration"), 120},
                {QStringLiteral("year"), 2025},
            };
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("albumList2"), QJsonObject{{QStringLiteral("album"), QJsonArray{alb}}}}});
        } else if (ep == QLatin1String("getAlbum.view")) {
            QJsonObject alb{
                {QStringLiteral("id"), query.queryItemValue(QStringLiteral("id"))},
                {QStringLiteral("name"), QStringLiteral("Starlight Album")},
                {QStringLiteral("artist"), QStringLiteral("Neko Artist")},
                {QStringLiteral("artistId"), QStringLiteral("art-1")},
                {QStringLiteral("coverArt"), QStringLiteral("cov-1")},
                {QStringLiteral("songCount"), 1},
                {QStringLiteral("song"), QJsonArray{sampleSong(QStringLiteral("song-1"), QStringLiteral("Moonlight"))}}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}, {QStringLiteral("album"), alb}});
        } else if (ep == QLatin1String("getArtists.view")) {
            QJsonObject art{{QStringLiteral("id"), QStringLiteral("art-1")},
                            {QStringLiteral("name"), QStringLiteral("Neko Artist")},
                            {QStringLiteral("albumCount"), 1}};
            QJsonObject bucket{{QStringLiteral("name"), QStringLiteral("N")},
                               {QStringLiteral("artist"), QJsonArray{art}}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("artists"), QJsonObject{{QStringLiteral("index"), QJsonArray{bucket}}}}});
        } else if (ep == QLatin1String("getArtist.view")) {
            QJsonObject alb{{QStringLiteral("id"), QStringLiteral("alb-1")},
                            {QStringLiteral("name"), QStringLiteral("Starlight Album")},
                            {QStringLiteral("artist"), QStringLiteral("Neko Artist")}};
            QJsonObject art{{QStringLiteral("id"), QStringLiteral("art-1")},
                            {QStringLiteral("name"), QStringLiteral("Neko Artist")},
                            {QStringLiteral("albumCount"), 1},
                            {QStringLiteral("album"), QJsonArray{alb}}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}, {QStringLiteral("artist"), art}});
        } else if (ep == QLatin1String("getPlaylists.view")) {
            QJsonObject pl{{QStringLiteral("id"), QStringLiteral("pl-1")},
                           {QStringLiteral("name"), QStringLiteral("Favorites")},
                           {QStringLiteral("owner"), QStringLiteral("alice")},
                           {QStringLiteral("songCount"), 1}};
            QJsonArray arr{pl};
            if (exposePreexistingMixPlaylist) {
                arr.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("pl-mix")},
                                       {QStringLiteral("name"), QStringLiteral("Road Mix")},
                                       {QStringLiteral("owner"), QStringLiteral("alice")},
                                       {QStringLiteral("songCount"), 2}});
            }
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("playlists"), QJsonObject{{QStringLiteral("playlist"), arr}}}});
        } else if (ep == QLatin1String("getPlaylist.view")) {
            const QString pid = query.queryItemValue(QStringLiteral("id"));
            QJsonArray entries{sampleSong(QStringLiteral("song-1"), QStringLiteral("Moonlight"))};
            if (pid == QLatin1String("pl-mix")) {
                for (const auto &s : extraSearchSongs)
                    entries.append(sampleSong(s.id, s.title));
            }
            QJsonObject pl{{QStringLiteral("id"), pid},
                           {QStringLiteral("name"), pid == QLatin1String("pl-mix") ? QStringLiteral("Road Mix") : QStringLiteral("Favorites")},
                           {QStringLiteral("owner"), QStringLiteral("alice")},
                           {QStringLiteral("songCount"), entries.size()},
                           {QStringLiteral("entry"), entries}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}, {QStringLiteral("playlist"), pl}});
        } else if (ep == QLatin1String("getStarred2.view")) {
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("starred2"),
                               QJsonObject{{QStringLiteral("song"), QJsonArray{sampleSong(QStringLiteral("song-1"), QStringLiteral("Moonlight"), true)}}}}});
        } else if (ep == QLatin1String("getRandomSongs.view")) {
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("randomSongs"),
                               QJsonObject{{QStringLiteral("song"), QJsonArray{sampleSong(QStringLiteral("song-2"), QStringLiteral("Starburst"))}}}}});
        } else if (ep == QLatin1String("search3.view")) {
            const QString q = query.queryItemValue(QStringLiteral("query")).toCaseFolded();
            QJsonArray songs;
            if (q.isEmpty() || QStringLiteral("moonlight").contains(q) || q.contains(QStringLiteral("moonlight")))
                songs.append(sampleSong(QStringLiteral("song-1"), QStringLiteral("Moonlight")));
            if (!scanActive && (extraSongsVisibleBeforeScan || scanCompletedOnce)) {
                for (const auto &s : extraSearchSongs) {
                    const QString t = s.title.toCaseFolded();
                    if (t.contains(q) || q.contains(t)) {
                        auto obj = sampleSong(s.id, s.title);
                        obj.insert(QStringLiteral("artist"), s.artist);
                        obj.insert(QStringLiteral("album"), s.album);
                        obj.insert(QStringLiteral("duration"), int(s.durationMs / 1000));
                        songs.append(obj);
                    }
                }
            }
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("searchResult3"), QJsonObject{{QStringLiteral("song"), songs}}}});
        } else if (ep == QLatin1String("startScan.view")) {
            ++startScanCalls;
            scanActive = true;
            scanPollsRemaining = 1;
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("scanStatus"),
                               QJsonObject{{QStringLiteral("scanning"), true},
                                           {QStringLiteral("count"), scanCount},
                                           {QStringLiteral("folderCount"), 1}}}});
        } else if (ep == QLatin1String("getScanStatus.view")) {
            if (scanPollsRemaining > 0) {
                --scanPollsRemaining;
                if (scanPollsRemaining == 0) {
                    scanActive = false;
                    scanCompletedOnce = true;
                    scanCount += extraSearchSongs.size();
                }
            } else {
                scanActive = false;
            }
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("scanStatus"),
                               QJsonObject{{QStringLiteral("scanning"), scanActive},
                                           {QStringLiteral("count"), scanCount},
                                           {QStringLiteral("folderCount"), 1}}}});
        } else if (ep == QLatin1String("createPlaylist.view")) {
            const QString name = query.queryItemValue(QStringLiteral("name"));
            createdPlaylistNames.append(name);
            createdPlaylistSongIds = query.allQueryItemValues(QStringLiteral("songId"));
            QJsonObject pl{{QStringLiteral("id"), QStringLiteral("pl-new")}, {QStringLiteral("name"), name}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}, {QStringLiteral("playlist"), pl}});
        } else if (ep == QLatin1String("updatePlaylist.view")) {
            updatedPlaylistAddIds = query.allQueryItemValues(QStringLiteral("songIdToAdd"));
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}});
        } else if (ep == QLatin1String("star.view") || ep == QLatin1String("unstar.view") ||
                   ep == QLatin1String("deletePlaylist.view") || ep == QLatin1String("scrobble.view")) {
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}});
        } else if (ep == QLatin1String("getLyricsBySongId.view")) {
            if (!returnLyrics || returnClassicLyricsOnly) {
                sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                                  {QStringLiteral("lyricsList"), QJsonObject{{QStringLiteral("structuredLyrics"), QJsonArray{}}}}});
                return;
            }
            if (returnEnhancedLyrics) {
                QJsonObject l1{{QStringLiteral("index"), 0},
                               {QStringLiteral("start"), 11330},
                               {QStringLiteral("end"), 13850},
                               {QStringLiteral("value"), QStringLiteral("ずっと世界")}};
                QJsonObject l2{{QStringLiteral("index"), 1},
                               {QStringLiteral("start"), 14270},
                               {QStringLiteral("end"), 15500},
                               {QStringLiteral("value"), QStringLiteral("Hello 星")}};
                QJsonObject cl1{
                    {QStringLiteral("index"), 0},
                    {QStringLiteral("start"), 11330},
                    {QStringLiteral("end"), 13850},
                    {QStringLiteral("value"), QStringLiteral("ずっと世界")},
                    {QStringLiteral("cue"),
                     QJsonArray{
                         QJsonObject{{QStringLiteral("start"), 11330}, {QStringLiteral("end"), 11900}, {QStringLiteral("byteStart"), 0}, {QStringLiteral("byteEnd"), 5}, {QStringLiteral("value"), QStringLiteral("ずっ")}},
                         QJsonObject{{QStringLiteral("start"), 11900}, {QStringLiteral("end"), 12600}, {QStringLiteral("byteStart"), 6}, {QStringLiteral("byteEnd"), 8}, {QStringLiteral("value"), QStringLiteral("と")}},
                         QJsonObject{{QStringLiteral("start"), 12600}, {QStringLiteral("end"), 13850}, {QStringLiteral("byteStart"), 9}, {QStringLiteral("byteEnd"), 14}, {QStringLiteral("value"), QStringLiteral("世界")}},
                     }}};
                // Also verify inclusive UTF-8 byteStart/byteEnd fallback when cue.value is omitted
                QJsonObject cl2{
                    {QStringLiteral("index"), 1},
                    {QStringLiteral("start"), 14270},
                    {QStringLiteral("end"), 15500},
                    {QStringLiteral("value"), QStringLiteral("Hello 星")},
                    {QStringLiteral("cue"),
                     QJsonArray{
                         QJsonObject{{QStringLiteral("start"), 14270}, {QStringLiteral("end"), 14800}, {QStringLiteral("byteStart"), 0}, {QStringLiteral("byteEnd"), 5}},
                         QJsonObject{{QStringLiteral("start"), 14800}, {QStringLiteral("end"), 15500}, {QStringLiteral("byteStart"), 6}, {QStringLiteral("byteEnd"), 8}},
                     }}};
                QJsonObject entry{{QStringLiteral("kind"), QStringLiteral("main")},
                                  {QStringLiteral("synced"), true},
                                  {QStringLiteral("line"), QJsonArray{l1, l2}},
                                  {QStringLiteral("cueLine"), QJsonArray{cl1, cl2}}};
                QJsonObject trans{{QStringLiteral("kind"), QStringLiteral("translation")},
                                  {QStringLiteral("synced"), true},
                                  {QStringLiteral("line"), QJsonArray{QJsonObject{{QStringLiteral("start"), 11330}, {QStringLiteral("value"), QStringLiteral("Translated")}}}}};
                sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                                  {QStringLiteral("lyricsList"), QJsonObject{{QStringLiteral("structuredLyrics"), QJsonArray{trans, entry}}}}});
                return;
            }
            QJsonObject line1{{QStringLiteral("start"), 1250}, {QStringLiteral("value"), QStringLiteral("Moonlight shines")}};
            QJsonObject line2{{QStringLiteral("start"), 5000}, {QStringLiteral("value"), QStringLiteral("Through the night")}};
            QJsonObject entry{{QStringLiteral("synced"), true}, {QStringLiteral("line"), QJsonArray{line1, line2}}};
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("lyricsList"), QJsonObject{{QStringLiteral("structuredLyrics"), QJsonArray{entry}}}}});
        } else if (ep == QLatin1String("getLyrics.view")) {
            if (!returnLyrics) {
                sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")}, {QStringLiteral("lyrics"), QJsonObject{}}});
                return;
            }
            sendJson(socket, {{QStringLiteral("status"), QStringLiteral("ok")},
                              {QStringLiteral("lyrics"), QJsonObject{{QStringLiteral("value"), QStringLiteral("Classic plain lyric")}}}});
        } else if (ep == QLatin1String("getCoverArt.view")) {
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
                          QByteArray::number(coverBytes.size()) + "\r\nConnection: close\r\n\r\n");
            if (method == "GET")
                socket->write(coverBytes);
            socket->disconnectFromHost();
        } else if (ep == QLatin1String("stream.view") || ep == QLatin1String("download.view")) {
            QByteArray slice = audioBytes;
            QByteArray status = "200 OK";
            QByteArray rangeHdr;
            if (!range.isEmpty() && range.startsWith("bytes=")) {
                const auto parts = range.mid(6).split('-');
                const qsizetype start = parts.value(0).toLongLong();
                const qsizetype end = parts.value(1).isEmpty() ? audioBytes.size() - 1 : qMin(parts.value(1).toLongLong(), audioBytes.size() - 1);
                if (start >= 0 && start <= end) {
                    slice = audioBytes.mid(start, end - start + 1);
                    status = "206 Partial Content";
                    rangeHdr = "Content-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(end) +
                               "/" + QByteArray::number(audioBytes.size()) + "\r\n";
                }
            }
            socket->write("HTTP/1.1 " + status + "\r\nContent-Type: audio/wav\r\nAccept-Ranges: bytes\r\n" +
                          rangeHdr + "Content-Length: " + QByteArray::number(slice.size()) +
                          "\r\nConnection: close\r\n\r\n");
            if (method == "GET")
                socket->write(slice);
            socket->disconnectFromHost();
        } else {
            socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
        }
    }
};

template <typename T>
Result<T> waitForResult(std::function<void(std::function<void(Result<T>)>)> starter) {
    bool done = false;
    Result<T> out = failure(QStringLiteral("Timeout"));
    starter([&](Result<T> res) {
        out = std::move(res);
        done = true;
    });
    QElapsedTimer timer;
    timer.start();
    while (!done && timer.elapsed() < 5000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return out;
}

} // namespace

class NavidromeTest final : public QObject {
    Q_OBJECT

  private slots:
    void settingsMultiServerCrudAndUrlNormalization() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeSettings settings(creds);

        // Invalid URLs rejected
        QVERIFY(!settings.save({QString(), QStringLiteral("Bad"), QStringLiteral("ftp://example.com"), QStringLiteral("a"), QStringLiteral("pw")}));
        QVERIFY(!settings.save({QString(), QStringLiteral("Bad"), QStringLiteral("https://user:pw@example.com"), QStringLiteral("a"), QStringLiteral("pw")}));

        // Subpath preserved and trailing slash stripped
        auto s1 = settings.save({QString(), QStringLiteral("Home NAS"), QStringLiteral("https://example.com/music/"), QStringLiteral("alice"), QStringLiteral("pw1"), true, true});
        QVERIFY(bool(s1));
        QCOMPARE(s1.value().baseUrl, QStringLiteral("https://example.com/music"));
        QVERIFY(s1.value().passwordSaved);
        QCOMPARE(settings.readPassword(s1.value().id).value(), QStringLiteral("pw1"));

        auto s2 = settings.save({QString(), QStringLiteral("Backup"), QStringLiteral("http://nas.local:4533"), QStringLiteral("bob"), QStringLiteral("pw2"), false, false});
        QVERIFY(bool(s2));
        QCOMPARE(settings.activeServerId(), s1.value().id);

        // Password never appears in settings.json
        {
            QFile settingsFile(AppPaths::configFile(QStringLiteral("settings.json")));
            QVERIFY(settingsFile.open(QIODevice::ReadOnly));
            const QByteArray rawJson = settingsFile.readAll();
            QVERIFY(!rawJson.contains("pw1"));
            QVERIFY(!rawJson.contains("pw2"));
        }

        // Activate & remove
        QVERIFY(bool(settings.activate(s2.value().id)));
        QCOMPARE(settings.activeServerId(), s2.value().id);
        QVERIFY(bool(settings.remove(s2.value().id)));
        QCOMPARE(settings.activeServerId(), s1.value().id);
        QCOMPARE(settings.servers().size(), 1);
    }

    void clientBrowseSyncAndAuthRedaction() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto saved = backend.saveServer({QString(), QStringLiteral("Mock"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        QVERIFY(bool(saved));
        const auto &srv = saved.value();

        auto pingOk = waitForResult<NavidromePingInfo>([&](auto cb) {
            backend.testServer({srv.id, srv.name, srv.baseUrl, srv.username, std::nullopt, true, true}, std::move(cb));
        });
        QVERIFY(bool(pingOk));
        QVERIFY(pingOk.value().openSubsonic);

        // Wrong password returns PermissionDenied
        auto pingFail = waitForResult<NavidromePingInfo>([&](auto cb) {
            backend.testServer({QString(), QStringLiteral("Bad"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("wrong"), true, true}, std::move(cb));
        });
        QVERIFY(!pingFail);
        QCOMPARE(pingFail.error().code, ErrorCode::PermissionDenied);

        // Redaction helper
        QCOMPARE(SubsonicClient::redactError(QStringLiteral("GET https://a/rest/ping.view?u=alice&t=deadbeef&s=saltsalt")),
                 QStringLiteral("GET https://a/rest/ping.view?u=[REDACTED]&t=[REDACTED]&s=[REDACTED]"));

        // Browse endpoints
        auto albs = waitForResult<QVector<NavidromeAlbum>>([&](auto cb) { backend.albums(srv.id, QStringLiteral("newest"), 0, 20, std::move(cb)); });
        QVERIFY(bool(albs));
        QCOMPARE(albs.value().size(), 1);
        QCOMPARE(albs.value().first().name, QStringLiteral("Starlight Album"));

        auto alb = waitForResult<NavidromeAlbum>([&](auto cb) { backend.album(srv.id, QStringLiteral("alb-1"), std::move(cb)); });
        QVERIFY(bool(alb));
        QCOMPARE(alb.value().songs.size(), 1);
        QCOMPARE(alb.value().songs.first().durationMs, 120000);

        auto arts = waitForResult<QVector<NavidromeArtist>>([&](auto cb) { backend.artists(srv.id, std::move(cb)); });
        QVERIFY(bool(arts));
        QCOMPARE(arts.value().size(), 1);
        QCOMPARE(arts.value().first().name, QStringLiteral("Neko Artist"));

        auto art = waitForResult<NavidromeArtist>([&](auto cb) { backend.artist(srv.id, QStringLiteral("art-1"), std::move(cb)); });
        QVERIFY(bool(art));
        QCOMPARE(art.value().albums.size(), 1);

        auto pls = waitForResult<QVector<NavidromePlaylist>>([&](auto cb) { backend.playlists(srv.id, std::move(cb)); });
        QVERIFY(bool(pls));
        QCOMPARE(pls.value().size(), 1);

        auto pl = waitForResult<NavidromePlaylist>([&](auto cb) { backend.playlist(srv.id, QStringLiteral("pl-1"), std::move(cb)); });
        QVERIFY(bool(pl));
        QCOMPARE(pl.value().entries.size(), 1);

        auto st = waitForResult<NavidromeStarred>([&](auto cb) { backend.starred(srv.id, std::move(cb)); });
        QVERIFY(bool(st));
        QCOMPARE(st.value().songs.size(), 1);
        QVERIFY(st.value().songs.first().starred);

        auto rnd = waitForResult<QVector<NavidromeSong>>([&](auto cb) { backend.randomSongs(srv.id, 10, std::move(cb)); });
        QVERIFY(bool(rnd));
        QCOMPARE(rnd.value().size(), 1);

        auto srch = waitForResult<NavidromeSearchResult>([&](auto cb) { backend.search(srv.id, QStringLiteral("Moon"), 10, 10, 10, std::move(cb)); });
        QVERIFY(bool(srch));
        QCOMPARE(srch.value().songs.size(), 1);

        // Two-way sync: star, create/update/delete playlist
        QVERIFY(bool(waitForResult<void>([&](auto cb) { backend.setStarred(srv.id, QStringLiteral("song"), QStringLiteral("song-1"), true, std::move(cb)); })));
        auto created = waitForResult<NavidromePlaylist>([&](auto cb) { backend.createPlaylist(srv.id, QStringLiteral("Roadtrip"), {QStringLiteral("song-1")}, std::move(cb)); });
        QVERIFY(bool(created));
        QCOMPARE(created.value().id, QStringLiteral("pl-new"));
        NavidromePlaylistUpdate upd;
        upd.playlistId = created.value().id;
        upd.name = QStringLiteral("Renamed");
        upd.songIndexesToRemove = {0};
        QVERIFY(bool(waitForResult<void>([&](auto cb) { backend.updatePlaylist(srv.id, upd, std::move(cb)); })));
        QVERIFY(bool(waitForResult<void>([&](auto cb) { backend.deletePlaylist(srv.id, created.value().id, std::move(cb)); })));

        backend.shutdown();
    }

    void proxyStreamRangeReleaseAndCoverCache() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto saved = backend.saveServer({QString(), QStringLiteral("Mock"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        QVERIFY(bool(saved));

        auto streamUrl = waitForResult<QUrl>([&](auto cb) { backend.resolveStream(saved.value().id, QStringLiteral("song-1"), std::move(cb)); });
        QVERIFY(bool(streamUrl));
        QVERIFY(!streamUrl.value().toString().contains(QStringLiteral("s3cr3t")));
        QVERIFY(!streamUrl.value().toString().contains(QStringLiteral("alice")));

        QNetworkAccessManager nam;
        // Range request
        QNetworkRequest rangeReq(streamUrl.value());
        rangeReq.setRawHeader("Range", "bytes=0-15");
        auto *rangeReply = nam.get(rangeReq);
        QTRY_VERIFY(rangeReply->isFinished());
        QCOMPARE(rangeReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 206);
        QCOMPARE(rangeReply->readAll(), server.audioBytes.left(16));
        rangeReply->deleteLater();

        // Release revokes lease
        backend.releaseStream(streamUrl.value());
        auto *afterRelease = nam.get(QNetworkRequest(streamUrl.value()));
        QTRY_VERIFY(afterRelease->isFinished());
        QCOMPARE(afterRelease->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 404);
        afterRelease->deleteLater();

        // Cover art proxy + disk cache
        const QString coverProxyUrl = backend.resolveCoverUrl(QStringLiteral("navidrome-cover://%1/cov-1").arg(saved.value().id));
        QVERIFY(coverProxyUrl.startsWith(QStringLiteral("http://127.0.0.1:")));
        QVERIFY(!coverProxyUrl.contains(QStringLiteral("alice")));

        auto *cov1 = nam.get(QNetworkRequest(QUrl(coverProxyUrl)));
        QTRY_VERIFY(cov1->isFinished());
        QCOMPARE(cov1->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QCOMPARE(cov1->readAll(), server.coverBytes);
        cov1->deleteLater();
        QCOMPARE(server.coverHitCount(), 1);

        // Second request served from disk cache without hitting mock upstream
        auto *cov2 = nam.get(QNetworkRequest(QUrl(coverProxyUrl)));
        QTRY_VERIFY(cov2->isFinished());
        QCOMPARE(cov2->readAll(), server.coverBytes);
        cov2->deleteLater();
        QCOMPARE(server.coverHitCount(), 1);

        backend.shutdown();
    }

    void scrobblerNowPlayingThresholdAndOptOut() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto sEnabled = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        auto sDisabled = backend.saveServer({QString(), QStringLiteral("S2"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), false, false});
        QVERIFY(bool(sEnabled) && bool(sDisabled));

        DatabaseSession db;
        QVERIFY(db.isReady());
        MusicDirectory musicDir(db);
        SongRepository songRepo(db);
        QueueRepository queueRepo(db);
        PlaylistRepository playlistRepo(db);
        TagRepository tagRepo(db);
        LibraryService library(songRepo, tagRepo, db);
        PlaylistService playlists(playlistRepo);
        QueueService queue(queueRepo, songRepo, db);
        StubPlaybackBackend audio;
        PlayerEngine player(audio, queue);
        CollectionService collections(songRepo, queueRepo, playlistRepo, db, library, queue, player, &musicDir);
        ImportExecutor imports;
        imports.setMapper([&](const ImportedFile &file) { return musicDir.manage(file); });
        imports.setRoot(musicDir.directory());
        CommandScheduler commands;
        NavidromeService service(backend, library, collections, playlists, imports, commands,
                                 [&](const QString &k, const QString &t) { return musicDir.reserveDownload(k, t); });

        qint64 fakeUtc = 1700000000000LL;
        qint64 fakeMono = 1000;
        NavidromeScrobbler scrobbler(player, audio, service, [&] { return fakeUtc; }, [&] { return fakeMono; });

        QueueItem item;
        item.id = 1;
        item.metadata.providerId = QStringLiteral("navidrome");
        item.metadata.providerTrackId = navidromeTrackKey(sEnabled.value().id, QStringLiteral("song-1"));
        item.metadata.durationMs = 100'000;

        emit player.listeningStarted(item);
        QTRY_COMPARE(server.scrobbleRequests().size(), 1);
        QCOMPARE(server.scrobbleRequests().first().query.queryItemValue(QStringLiteral("submission")), QStringLiteral("false"));

        // Advance >= 50% (55s)
        fakeMono += 55'000;
        audio.setPosition(55'000);
        QTRY_COMPARE(server.scrobbleRequests().size(), 2);
        QCOMPARE(server.scrobbleRequests().last().query.queryItemValue(QStringLiteral("submission")), QStringLiteral("true"));

        // Further progress does not duplicate submission
        fakeMono += 20'000;
        audio.setPosition(75'000);
        emit player.listeningFinished(QStringLiteral("ended"));
        QTest::qWait(50);
        QCOMPARE(server.scrobbleRequests().size(), 2);

        // Disabled server does not scrobble
        QueueItem disabledItem = item;
        disabledItem.metadata.providerTrackId = navidromeTrackKey(sDisabled.value().id, QStringLiteral("song-2"));
        emit player.listeningStarted(disabledItem);
        fakeMono += 60'000;
        audio.setPosition(60'000);
        QTest::qWait(50);
        QCOMPARE(server.scrobbleRequests().size(), 2);

        backend.shutdown();
    }

    void lyricsProviderOpenSubsonicAndFallback() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        QVERIFY(bool(saved));

        NavidromeLyricsProvider provider(
            [&](const QString &srv, const QString &sid, const QString &title, const QString &artist, auto cb) {
                backend.fetchLyrics(srv, sid, title, artist, std::move(cb));
            },
            [&](const QString &q, auto cb) {
                backend.search(QString(), q, 5, 0, 0, [cb = std::move(cb)](Result<NavidromeSearchResult> res) {
                    cb(res ? Result<QVector<NavidromeSong>>(res.value().songs) : Result<QVector<NavidromeSong>>(res.error()));
                });
            });

        QSignalSpy completedSpy(&provider, &LyricsProvider::completed);
        LyricsQuery q{QStringLiteral("Moonlight"), QStringLiteral("Neko Artist"), QStringLiteral("Starlight Album"), 120000,
                      QStringLiteral("rk-1"), QStringLiteral("navidrome"), navidromeTrackKey(saved.value().id, QStringLiteral("song-1"))};
        provider.request(q, 1, false);
        QTRY_COMPARE(completedSpy.count(), 1);
        auto cands = completedSpy.takeFirst().at(1).value<QVector<LyricsCandidate>>();
        QCOMPARE(cands.size(), 1);
        QCOMPARE(cands.first().document.source, QStringLiteral("navidrome"));
        QVERIFY(cands.first().document.syncedLyrics.contains(QStringLiteral("[00:01.25] Moonlight shines")));

        // Classic plain fallback
        server.returnClassicLyricsOnly = true;
        provider.request(q, 2, false);
        QTRY_COMPARE(completedSpy.count(), 1);
        cands = completedSpy.takeFirst().at(1).value<QVector<LyricsCandidate>>();
        QCOMPARE(cands.size(), 1);
        QCOMPARE(cands.first().document.plainLyrics, QStringLiteral("Classic plain lyric"));

        // Empty lyrics returns empty candidates (allows LRCLIB fallback)
        server.returnLyrics = false;
        provider.request(q, 3, false);
        QTRY_COMPARE(completedSpy.count(), 1);
        cands = completedSpy.takeFirst().at(1).value<QVector<LyricsCandidate>>();
        QVERIFY(cands.isEmpty());

        backend.shutdown();
    }

    void downloadImportsIntoLocalLibrary() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(), QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        QVERIFY(bool(saved));

        DatabaseSession db;
        QVERIFY(db.isReady());
        MusicDirectory musicDir(db);
        SongRepository songRepo(db);
        QueueRepository queueRepo(db);
        PlaylistRepository playlistRepo(db);
        TagRepository tagRepo(db);
        LibraryService library(songRepo, tagRepo, db);
        PlaylistService playlists(playlistRepo);
        QueueService queue(queueRepo, songRepo, db);
        StubPlaybackBackend audio;
        PlayerEngine player(audio, queue);
        CollectionService collections(songRepo, queueRepo, playlistRepo, db, library, queue, player, &musicDir);
        ImportExecutor imports;
        imports.setMapper([&](const ImportedFile &file) { return musicDir.manage(file); });
        imports.setRoot(musicDir.directory());
        CommandScheduler commands;
        NavidromeService service(backend, library, collections, playlists, imports, commands,
                                 [&](const QString &k, const QString &t) { return musicDir.reserveDownload(k, t); });

        QSignalSpy taskSpy(&service, &NavidromeService::downloadTaskChanged);
        NavidromeSong song;
        song.serverId = saved.value().id;
        song.id = QStringLiteral("song-1");
        song.title = QStringLiteral("Moonlight");
        song.artist = QStringLiteral("Neko Artist");
        song.album = QStringLiteral("Starlight Album");
        song.coverArtId = QStringLiteral("cov-1");
        song.durationMs = 120000;

        const QString task = service.downloadSong(song);
        QVERIFY(!task.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            for (const auto &call : taskSpy) {
                const auto map = call.at(0).toMap();
                if (map.value(QStringLiteral("state")) == QLatin1String("finished"))
                    return true;
            }
            return false;
        }(), 10000);

        const auto snap = library.snapshot();
        QCOMPARE(snap.songs.size(), 1);
        QCOMPARE(snap.songs.first().metadata.importSource, QStringLiteral("navidrome"));
        QCOMPARE(snap.songs.first().metadata.customTitle, QStringLiteral("Moonlight"));

        imports.shutdown();
        backend.shutdown();
    }

    void backendSessionIpcAndCollectionFlow() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());
        const QString socketName = QStringLiteral("nekotune-navidrome-test-%1").arg(QCoreApplication::applicationPid());
        qputenv("NEKOTUNE_SOCKET", socketName.toUtf8());

        // Use real backend session with null/fake playback
        BackendSession session(std::make_unique<StubPlaybackBackend>());
        QVERIFY(session.start());

        IpcClient client;
        client.connectBackend();
        QTRY_VERIFY(client.connected());

        QString err;
        QJsonObject res;
        bool replied = false;
        client.request(QStringLiteral("navidrome.servers.list"), {}, [&](const QJsonObject &data, const QString &e) {
            res = data;
            err = e;
            replied = true;
        });
        QTRY_VERIFY(replied);
        QVERIFY(err.isEmpty());
        QVERIFY(!res.value(QStringLiteral("configured")).toBool());

        // Create local playlist and enqueue/add Navidrome songs via IPC
        replied = false;
        int playlistId = 0;
        client.request(QStringLiteral("playlist.create"), {{QStringLiteral("name"), QStringLiteral("Local Mix")}},
                       [&](const QJsonObject &data, const QString &) {
                           playlistId = data.value(QStringLiteral("playlist_id")).toInt();
                           replied = true;
                       });
        QTRY_VERIFY(replied);
        QVERIFY(playlistId > 0);

        const QJsonObject songPayload{{QStringLiteral("server_id"), QStringLiteral("srv-1")},
                                      {QStringLiteral("id"), QStringLiteral("song-1")},
                                      {QStringLiteral("title"), QStringLiteral("Moonlight")},
                                      {QStringLiteral("artist"), QStringLiteral("Neko Artist")},
                                      {QStringLiteral("album"), QStringLiteral("Starlight Album")},
                                      {QStringLiteral("cover_art_id"), QStringLiteral("cov-1")},
                                      {QStringLiteral("duration_ms"), 120000}};

        replied = false;
        client.request(QStringLiteral("navidrome.add_to_playlist"),
                       {{QStringLiteral("playlist_id"), playlistId}, {QStringLiteral("songs"), QJsonArray{songPayload}}},
                       [&](const QJsonObject &, const QString &e) {
                           err = e;
                           replied = true;
                       });
        QTRY_VERIFY(replied);
        QVERIFY(err.isEmpty());

        replied = false;
        client.request(QStringLiteral("navidrome.play"), {{QStringLiteral("songs"), QJsonArray{songPayload}}},
                       [&](const QJsonObject &, const QString &e) {
                           err = e;
                           replied = true;
                       });
        QTRY_VERIFY(replied);
        QVERIFY(err.isEmpty());

        replied = false;
        QJsonObject statusData;
        client.request(QStringLiteral("player.status"), {}, [&](const QJsonObject &data, const QString &) {
            statusData = data;
            replied = true;
        });
        QTRY_VERIFY(replied);
        const auto curCover = statusData.value(QStringLiteral("song")).toObject().value(QStringLiteral("cover_url")).toString();
        QVERIFY(curCover.startsWith(QStringLiteral("http://127.0.0.1:")));
        QVERIFY(curCover.contains(QStringLiteral("/cover/srv-1/cov-1")));

        session.shutdown();
    }

    void uploadConfigValidationAndCredentials() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeSettings settings(creds);

        // Rejects unsafe SSH host / path traversal / bad mode
        NavidromeServerUpdate badHost{QString(), QStringLiteral("S1"), QStringLiteral("https://nd.example.com"),
                                      QStringLiteral("alice"), QStringLiteral("pw1")};
        NavidromeUploadConfig badSsh;
        badSsh.mode = QStringLiteral("ssh");
        badSsh.host = QStringLiteral("-oProxyCommand=bad");
        badSsh.remotePath = QStringLiteral("/data/music");
        badHost.upload = badSsh;
        QVERIFY(!settings.save(badHost));

        badSsh.host = QStringLiteral("main-vps");
        badSsh.remotePath = QStringLiteral("/data/../etc");
        badHost.upload = badSsh;
        QVERIFY(!settings.save(badHost));

        // WebDAV stores upload password only in CredentialStore, not settings.json
        NavidromeUploadConfig dav;
        dav.mode = QStringLiteral("webdav");
        dav.webdavUrl = QStringLiteral("https://dav.example.com/music/");
        dav.username = QStringLiteral("davuser");
        NavidromeServerUpdate okDav{QString(), QStringLiteral("S1"), QStringLiteral("https://nd.example.com"),
                                    QStringLiteral("alice"), QStringLiteral("pw1"), true, true, dav,
                                    QStringLiteral("dav-secret")};
        auto saved = settings.save(okDav);
        QVERIFY(bool(saved));
        QVERIFY(saved.value().upload.configured());
        QCOMPARE(saved.value().upload.webdavUrl, QStringLiteral("https://dav.example.com/music"));
        QVERIFY(saved.value().upload.passwordSaved);
        QCOMPARE(settings.readUploadPassword(saved.value().id).value(), QStringLiteral("dav-secret"));

        {
            QFile settingsFile(AppPaths::configFile(QStringLiteral("settings.json")));
            QVERIFY(settingsFile.open(QIODevice::ReadOnly));
            QVERIFY(!settingsFile.readAll().contains("dav-secret"));
        }

        // Preserves existing upload config when update omits upload
        NavidromeServerUpdate metadataOnly{saved.value().id, QStringLiteral("S1 Renamed"), QStringLiteral("https://nd.example.com"),
                                           QStringLiteral("alice"), std::nullopt, false, true};
        auto updated = settings.save(metadataOnly);
        QVERIFY(bool(updated));
        QCOMPARE(updated.value().upload.mode, QStringLiteral("webdav"));
        QVERIFY(updated.value().upload.passwordSaved);

        // Switching to ssh clears stored WebDAV credential
        NavidromeUploadConfig sshCfg;
        sshCfg.mode = QStringLiteral("ssh");
        sshCfg.host = QStringLiteral("main-vps");
        sshCfg.port = 4691;
        sshCfg.remotePath = QStringLiteral("/data/music/");
        NavidromeServerUpdate switchSsh = metadataOnly;
        switchSsh.upload = sshCfg;
        auto switched = settings.save(switchSsh);
        QVERIFY(bool(switched));
        QCOMPARE(switched.value().upload.remotePath, QStringLiteral("/data/music"));
        QVERIFY(!switched.value().upload.passwordSaved);
        QVERIFY(!creds->values.contains(NavidromeSettings::uploadCredentialId(saved.value().id)));

        // Host gateway blocks upload test / sync / scan RPCs from extensions
        QCOMPARE(checkHostCall(QStringLiteral("navidrome.servers.test_upload")).error().code, ErrorCode::PermissionDenied);
        QCOMPARE(checkHostCall(QStringLiteral("navidrome.sync.start")).error().code, ErrorCode::PermissionDenied);
        QCOMPARE(checkHostCall(QStringLiteral("navidrome.sync.cancel")).error().code, ErrorCode::PermissionDenied);
        QCOMPARE(checkHostCall(QStringLiteral("navidrome.scan.start")).error().code, ErrorCode::PermissionDenied);
    }

    void scanEndpointsAndLocalPlaylistOptionCSync() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        const QString uploadDest = dir.path() + QStringLiteral("/remote_music");
        QDir().mkpath(uploadDest);

        MockSubsonicServer server;
        server.extraSongsVisibleBeforeScan = false;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        // Add Newly Uploaded song so search3 finds it after scan finishes
        NavidromeSong remoteUploaded;
        remoteUploaded.id = QStringLiteral("song-uploaded");
        remoteUploaded.title = QStringLiteral("Sunset Drive");
        remoteUploaded.artist = QStringLiteral("Synth Cat");
        remoteUploaded.album = QStringLiteral("Neon Nights");
        remoteUploaded.durationMs = 120000;
        server.extraSearchSongs.append(remoteUploaded);

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        NavidromeUploadConfig localUpload;
        localUpload.mode = QStringLiteral("local_dir");
        localUpload.remotePath = uploadDest;

        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(),
                                         QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true, localUpload});
        QVERIFY(bool(saved));

        // Test upload channel and scan endpoints directly
        auto testUp = waitForResult<NavidromeUploadTestInfo>([&](auto cb) {
            backend.testUpload({saved.value().id, QString(), QString(), QString(), std::nullopt, true, true, localUpload},
                               std::move(cb));
        });
        QVERIFY(bool(testUp));
        QCOMPARE(testUp.value().mode, QStringLiteral("local_dir"));

        DatabaseSession db;
        QVERIFY(db.isReady());
        MusicDirectory musicDir(db);
        SongRepository songRepo(db);
        QueueRepository queueRepo(db);
        PlaylistRepository playlistRepo(db);
        TagRepository tagRepo(db);
        LibraryService library(songRepo, tagRepo, db);
        PlaylistService playlists(playlistRepo);
        QueueService queue(queueRepo, songRepo, db);
        StubPlaybackBackend audio;
        PlayerEngine player(audio, queue);
        CollectionService collections(songRepo, queueRepo, playlistRepo, db, library, queue, player, &musicDir);
        ImportExecutor imports;
        imports.setMapper([&](const ImportedFile &file) { return musicDir.manage(file); });
        imports.setRoot(musicDir.directory());
        CommandScheduler commands;

        // Create two local audio files + cover + lrc
        const QString srcDir = dir.path() + QStringLiteral("/src");
        QVERIFY(QDir().mkpath(srcDir));
        const QString song1Path = srcDir + QStringLiteral("/moonlight.wav");
        const QString song2Path = srcDir + QStringLiteral("/sunset.wav");
        const QString coverPath = srcDir + QStringLiteral("/neon.png");
        for (const auto &p : {song1Path, song2Path}) {
            QFile f(p);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(minimalWavBytes());
        }
        {
            QFile cf(coverPath);
            QVERIFY(cf.open(QIODevice::WriteOnly));
            cf.write("\x89PNG\r\n\x1a\nLOCALCOVER", 18);
        }

        ImportedFile imp1;
        imp1.path = song1Path;
        imp1.hash = QStringLiteral("hash-moonlight-0001");
        imp1.sourceName = QStringLiteral("moonlight");
        imp1.durationMs = 120000;
        imp1.metadata.title = QStringLiteral("Moonlight");
        imp1.metadata.artist = QStringLiteral("Neko Artist");
        imp1.metadata.album = QStringLiteral("Starlight Album");
        auto s1 = library.importFile(imp1);
        QVERIFY(bool(s1));

        ImportedFile imp2;
        imp2.path = song2Path;
        imp2.hash = QStringLiteral("hash-sunset-0002");
        imp2.sourceName = QStringLiteral("sunset");
        imp2.durationMs = 120000;
        imp2.metadata.title = QStringLiteral("Sunset Drive");
        imp2.metadata.artist = QStringLiteral("Synth Cat");
        imp2.metadata.album = QStringLiteral("Neon Nights");
        imp2.metadata.trackNumber = 2;
        imp2.metadata.lyrics = QStringLiteral("[00:01.00] Driving into neon lights");
        auto s2 = library.importFile(imp2);
        QVERIFY(bool(s2));

        auto localPlId = playlists.create(QStringLiteral("Road Mix"));
        QVERIFY(bool(localPlId));
        QVERIFY(bool(collections.addSongToPlaylist(localPlId.value(), s1.value().id)));
        QVERIFY(bool(collections.addSongToPlaylist(localPlId.value(), s2.value().id)));

        NavidromeService service(
            backend, library, collections, playlists, imports, commands,
            [&](const QString &k, const QString &t) { return musicDir.reserveDownload(k, t); },
            [&](int songId, const SongMetadata &song) -> NavidromeService::LocalSongAssets {
                NavidromeService::LocalSongAssets out;
                out.lrcContent = song.lyrics;
                if (songId == s2.value().id)
                    out.coverPath = coverPath;
                return out;
            });

        NavidromeSyncStatus latest;
        QObject::connect(&service, &NavidromeService::syncChanged, &service, [&](const NavidromeSyncStatus &st) {
            latest = st;
        });

        // First Option C sync: matches Moonlight remotely, uploads Sunset Drive + .lrc + cover.png, scans, creates "Road Mix"
        NavidromeSyncRequest req;
        req.playlistIds = {localPlId.value()};
        req.uploadMissing = true;
        req.triggerScan = true;
        auto started = service.startSync(req);
        QVERIFY(bool(started));

        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 1);
        QCOMPARE(latest.playlistsSynced, 1);
        QCOMPARE(server.startScanCalls, 1);
        QVERIFY(QFileInfo::exists(uploadDest + QStringLiteral("/Synth Cat/Neon Nights/02 Sunset Drive.wav")));
        QVERIFY(QFileInfo::exists(uploadDest + QStringLiteral("/Synth Cat/Neon Nights/02 Sunset Drive.lrc")));
        QVERIFY(QFileInfo::exists(uploadDest + QStringLiteral("/Synth Cat/Neon Nights/cover.png")));
        QCOMPARE(server.createdPlaylistNames, QStringList{QStringLiteral("Road Mix")});
        QCOMPARE(server.createdPlaylistSongIds, QStringList({QStringLiteral("song-1"), QStringLiteral("song-uploaded")}));

        // Second sync when remote playlist already contains both songs: adds 0 duplicate songs and skips audio upload
        server.exposePreexistingMixPlaylist = true;
        server.updatedPlaylistAddIds = {QStringLiteral("sentinel")};
        auto started2 = service.startSync(req);
        QVERIFY(bool(started2));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 0);
        QCOMPARE(latest.matched, 2);
        QCOMPARE(latest.playlistsSynced, 1);
        QCOMPARE(server.updatedPlaylistAddIds, QStringList{QStringLiteral("sentinel")}); // updatePlaylist not called

        imports.shutdown();
        backend.shutdown();
    }

    void syncUntaggedSingleEmbedsMetadataAndCoverInOwnFolder() {
        const QString ffmpegBin = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        const QString ffprobeBin = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
        if (ffmpegBin.isEmpty() || ffprobeBin.isEmpty())
            QSKIP("ffmpeg/ffprobe required for tag/cover embedding verification");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        const QString uploadDest = dir.path() + QStringLiteral("/remote_music");
        QDir().mkpath(uploadDest);

        MockSubsonicServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        NavidromeUploadConfig localUpload;
        localUpload.mode = QStringLiteral("local_dir");
        localUpload.remotePath = uploadDest;
        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(),
                                         QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true, localUpload});
        QVERIFY(bool(saved));

        DatabaseSession db;
        QVERIFY(db.isReady());
        MusicDirectory musicDir(db);
        SongRepository songRepo(db);
        QueueRepository queueRepo(db);
        PlaylistRepository playlistRepo(db);
        TagRepository tagRepo(db);
        LibraryService library(songRepo, tagRepo, db);
        PlaylistService playlists(playlistRepo);
        QueueService queue(queueRepo, songRepo, db);
        StubPlaybackBackend audio;
        PlayerEngine player(audio, queue);
        CollectionService collections(songRepo, queueRepo, playlistRepo, db, library, queue, player, &musicDir);
        ImportExecutor imports;
        imports.setMapper([&](const ImportedFile &file) { return musicDir.manage(file); });
        imports.setRoot(musicDir.directory());
        CommandScheduler commands;

        const QString srcDir = dir.path() + QStringLiteral("/src");
        QVERIFY(QDir().mkpath(srcDir));
        const QString mp3Path = srcDir + QStringLiteral("/untagged.mp3");
        const QString coverPath = srcDir + QStringLiteral("/cover.png");
        {
            QProcess gen;
            gen.start(ffmpegBin, {QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                                  QStringLiteral("-f"), QStringLiteral("lavfi"),
                                  QStringLiteral("-i"), QStringLiteral("anullsrc=r=44100:cl=mono"),
                                  QStringLiteral("-t"), QStringLiteral("0.2"),
                                  QStringLiteral("-c:a"), QStringLiteral("libmp3lame"),
                                  QStringLiteral("-b:a"), QStringLiteral("64k"),
                                  QStringLiteral("-map_metadata"), QStringLiteral("-1"),
                                  mp3Path});
            QVERIFY(gen.waitForFinished(10000));
            if (gen.exitCode() != 0)
                QSKIP("libmp3lame unavailable in test ffmpeg");
        }
        {
            QImage img(16, 16, QImage::Format_RGB32);
            img.fill(Qt::magenta);
            QVERIFY(img.save(coverPath, "PNG"));
        }

        ImportedFile imp;
        imp.path = mp3Path;
        imp.hash = QStringLiteral("hash-untagged-single");
        imp.sourceName = QStringLiteral("untagged");
        imp.durationMs = 200;
        imp.metadata.title = QStringLiteral("反乌托邦Pt.2");
        imp.metadata.artist = QStringLiteral("洛天依");
        imp.metadata.album = QString(); // Single without album
        auto imported = library.importFile(imp);
        QVERIFY(bool(imported));

        NavidromeService service(
            backend, library, collections, playlists, imports, commands,
            [&](const QString &k, const QString &t) { return musicDir.reserveDownload(k, t); },
            [&](int, const SongMetadata &) -> NavidromeService::LocalSongAssets {
                return {QStringLiteral("[00:00.00] Line 1\n[00:01.00] Line 2"), coverPath};
            });

        NavidromeSyncStatus latest;
        QObject::connect(&service, &NavidromeService::syncChanged, &service, [&](const NavidromeSyncStatus &st) {
            latest = st;
        });

        NavidromeSyncRequest req;
        req.songIds = {imported.value().id};
        req.triggerScan = false;
        QVERIFY(bool(service.startSync(req)));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 1);

        const QString expectedDir = uploadDest + QStringLiteral("/洛天依/反乌托邦Pt.2");
        const QString uploadedMp3 = expectedDir + QStringLiteral("/反乌托邦Pt.2.mp3");
        QVERIFY(QFileInfo::exists(uploadedMp3));
        QVERIFY(QFileInfo::exists(expectedDir + QStringLiteral("/反乌托邦Pt.2.lrc")));
        QVERIFY(QFileInfo::exists(expectedDir + QStringLiteral("/cover.png")));
        QVERIFY(!QFileInfo::exists(uploadDest + QStringLiteral("/洛天依/Singles")));

        QProcess probe;
        probe.start(ffprobeBin, {QStringLiteral("-v"), QStringLiteral("error"),
                                 QStringLiteral("-show_entries"),
                                 QStringLiteral("format_tags=title,artist,album,unsyncedlyrics,lyrics:stream=codec_type:stream_disposition=attached_pic"),
                                 QStringLiteral("-of"), QStringLiteral("json"),
                                 uploadedMp3});
        QVERIFY(probe.waitForFinished(10000));
        QCOMPARE(probe.exitCode(), 0);
        const auto obj = QJsonDocument::fromJson(probe.readAllStandardOutput()).object();
        const auto tags = obj.value(QStringLiteral("format")).toObject().value(QStringLiteral("tags")).toObject();
        QCOMPARE(tags.value(QStringLiteral("title")).toString(), QStringLiteral("反乌托邦Pt.2"));
        QCOMPARE(tags.value(QStringLiteral("artist")).toString(), QStringLiteral("洛天依"));
        QCOMPARE(tags.value(QStringLiteral("album")).toString(), QStringLiteral("反乌托邦Pt.2"));
        const QString embeddedLyricsTag = tags.contains(QStringLiteral("unsyncedlyrics"))
                                              ? tags.value(QStringLiteral("unsyncedlyrics")).toString()
                                              : tags.value(QStringLiteral("lyrics")).toString();
        QVERIFY(embeddedLyricsTag.contains(QStringLiteral("[00:00.00] Line 1")));
        QVERIFY(embeddedLyricsTag.contains(QStringLiteral("[00:01.00] Line 2")));
        bool hasAttachedPic = false;
        for (const auto &s : obj.value(QStringLiteral("streams")).toArray()) {
            if (s.toObject().value(QStringLiteral("disposition")).toObject().value(QStringLiteral("attached_pic")).toInt() == 1)
                hasAttachedPic = true;
        }
        QVERIFY(hasAttachedPic);

        // Verify KrcParser produces valid timed rows that convert cleanly to LRC and ELRC
        const auto krcRows = KrcParser::parse(QStringLiteral("[1230,1000]<0,500,0>Hello <500,500,0>World"));
        QCOMPARE(krcRows.size(), 1);
        QCOMPARE(krcRows.first().timestampMs, 1230);
        QCOMPARE(krcRows.first().text, QStringLiteral("Hello World"));

        imports.shutdown();
        backend.shutdown();
    }

    void krcEnhancedLrcConversionAndOpenSubsonicV2Playback() {
        const QString krcSample = QStringLiteral(
            "[offset:100]\n"
            "[11230,2520]<0,570,0>ずっ<570,700,0>と<1270,1250,0>世界\n"
            "[14170,1230]<0,530,0>Hello <530,700,0>星\n");
        const QString elrc = KrcParser::toEnhancedLrc(krcSample);
        QCOMPARE(elrc, QStringLiteral(
                           "[00:11.330]<00:11.330>ずっ<00:11.900>と<00:12.600>世界<00:13.850>\n"
                           "[00:14.270]<00:14.270>Hello <00:14.800>星<00:15.500>"));
        QCOMPARE(KrcParser::toLrc(krcSample),
                 QStringLiteral("[00:11.33]ずっと世界\n[00:14.27]Hello 星"));
        QVERIFY(KrcParser::toEnhancedLrc(QStringLiteral("[1000,500]Plain timed line without words")).isEmpty());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        MockSubsonicServer server;
        server.returnEnhancedLyrics = true;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(),
                                         QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true});
        QVERIFY(bool(saved));

        NavidromeLyricsProvider provider(
            [&](const QString &srv, const QString &sid, const QString &title, const QString &artist, auto cb) {
                backend.fetchLyrics(srv, sid, title, artist, std::move(cb));
            },
            [&](const QString &q, auto cb) {
                backend.search(QString(), q, 5, 0, 0, [cb = std::move(cb)](Result<NavidromeSearchResult> res) {
                    cb(res ? Result<QVector<NavidromeSong>>(res.value().songs)
                           : Result<QVector<NavidromeSong>>(res.error()));
                });
            });

        QSignalSpy completedSpy(&provider, &LyricsProvider::completed);
        LyricsQuery q{QStringLiteral("セカイ"), QStringLiteral("Neko Artist"), QStringLiteral("Starlight"), 120000,
                      QStringLiteral("rk-elrc"), QStringLiteral("navidrome"),
                      navidromeTrackKey(saved.value().id, QStringLiteral("song-elrc"))};
        provider.request(q, 1, false);
        QTRY_COMPARE(completedSpy.count(), 1);

        bool requestedEnhanced = false;
        for (const auto &req : server.requests) {
            if (req.path.endsWith(QLatin1String("/rest/getLyricsBySongId.view")) &&
                req.query.queryItemValue(QStringLiteral("enhanced")) == QLatin1String("true")) {
                requestedEnhanced = true;
                break;
            }
        }
        QVERIFY(requestedEnhanced);

        const auto cands = completedSpy.takeFirst().at(1).value<QVector<LyricsCandidate>>();
        QCOMPARE(cands.size(), 1);
        const auto &doc = cands.first().document;
        QVERIFY(!doc.krcLyrics.isEmpty());
        QVERIFY(doc.syncedLyrics.contains(QStringLiteral("[00:11.33] ずっと世界")));
        QVERIFY(!doc.syncedLyrics.contains(QStringLiteral("Translated")));

        const auto parsedWords = KrcParser::parse(doc.krcLyrics);
        QCOMPARE(parsedWords.size(), 2);
        QCOMPARE(parsedWords.at(0).timestampMs, 11330);
        QCOMPARE(parsedWords.at(0).words.size(), 3);
        QCOMPARE(parsedWords.at(0).words.at(0).text, QStringLiteral("ずっ"));
        QCOMPARE(parsedWords.at(0).words.at(2).timestampMs, 12600);
        QCOMPARE(parsedWords.at(0).words.at(2).durationMs, 1250);
        QCOMPARE(parsedWords.at(0).words.at(2).text, QStringLiteral("世界"));
        QCOMPARE(parsedWords.at(1).words.size(), 2);
        QCOMPARE(parsedWords.at(1).words.at(0).text, QStringLiteral("Hello "));
        QCOMPARE(parsedWords.at(1).words.at(1).text, QStringLiteral("星"));
        QCOMPARE(parsedWords.at(1).words.at(1).timestampMs, 14800);

        backend.shutdown();
    }

    void incrementalUploadSkipsUnchangedAndReuploadsModified() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("NEKOTUNE_HOME", dir.path().toUtf8());

        const QString uploadDest = dir.path() + QStringLiteral("/remote_music");
        QDir().mkpath(uploadDest);

        MockSubsonicServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        auto creds = std::make_shared<MemoryCredentials>();
        NavidromeBackend backend(creds, dir.path() + QStringLiteral("/covers"));
        NavidromeUploadConfig localUpload;
        localUpload.mode = QStringLiteral("local_dir");
        localUpload.remotePath = uploadDest;
        auto saved = backend.saveServer({QString(), QStringLiteral("S1"), server.baseUrl().toString(),
                                         QStringLiteral("alice"), QStringLiteral("s3cr3t"), true, true, localUpload});
        QVERIFY(bool(saved));

        DatabaseSession db;
        QVERIFY(db.isReady());
        MusicDirectory musicDir(db);
        SongRepository songRepo(db);
        QueueRepository queueRepo(db);
        PlaylistRepository playlistRepo(db);
        TagRepository tagRepo(db);
        LibraryService library(songRepo, tagRepo, db);
        PlaylistService playlists(playlistRepo);
        QueueService queue(queueRepo, songRepo, db);
        StubPlaybackBackend audio;
        PlayerEngine player(audio, queue);
        CollectionService collections(songRepo, queueRepo, playlistRepo, db, library, queue, player, &musicDir);
        ImportExecutor imports;
        imports.setMapper([&](const ImportedFile &file) { return musicDir.manage(file); });
        imports.setRoot(musicDir.directory());
        CommandScheduler commands;

        const QString srcDir = dir.path() + QStringLiteral("/src");
        QVERIFY(QDir().mkpath(srcDir));
        const QString s1Path = srcDir + QStringLiteral("/one.wav");
        const QString s2Path = srcDir + QStringLiteral("/two.wav");
        for (const auto &p : {s1Path, s2Path}) {
            QFile f(p);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(minimalWavBytes());
        }

        ImportedFile imp1;
        imp1.path = s1Path;
        imp1.hash = QStringLiteral("hash-inc-1");
        imp1.sourceName = QStringLiteral("one");
        imp1.durationMs = 120000;
        imp1.metadata.title = QStringLiteral("Song One");
        imp1.metadata.artist = QStringLiteral("Artist A");
        imp1.metadata.album = QStringLiteral("Album A");
        auto s1 = library.importFile(imp1);
        QVERIFY(bool(s1));

        ImportedFile imp2;
        imp2.path = s2Path;
        imp2.hash = QStringLiteral("hash-inc-2");
        imp2.sourceName = QStringLiteral("two");
        imp2.durationMs = 120000;
        imp2.metadata.title = QStringLiteral("Song Two");
        imp2.metadata.artist = QStringLiteral("Artist A");
        imp2.metadata.album = QStringLiteral("Album B");
        auto s2 = library.importFile(imp2);
        QVERIFY(bool(s2));

        QString krcForOne = QStringLiteral("[1000,1000]<0,500,0>First <500,500,0>word");
        QString lrcForTwo = QStringLiteral("[00:01.00] Second song");

        NavidromeService service(
            backend, library, collections, playlists, imports, commands,
            [&](const QString &k, const QString &t) { return musicDir.reserveDownload(k, t); },
            [&](int songId, const SongMetadata &) -> NavidromeService::LocalSongAssets {
                if (songId == s1.value().id)
                    return {KrcParser::toEnhancedLrc(krcForOne), {}, QStringLiteral("elrc")};
                return {lrcForTwo, {}, QStringLiteral("lrc")};
            });

        NavidromeSyncStatus latest;
        QObject::connect(&service, &NavidromeService::syncChanged, &service,
                         [&](const NavidromeSyncStatus &st) { latest = st; });

        // 1st sync: uploads both tracks (.elrc + .lrc) and scans once
        NavidromeSyncRequest req;
        req.allLocalSongs = true;
        req.triggerScan = true;
        req.incremental = true;
        QVERIFY(bool(service.startSync(req)));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 2);
        QCOMPARE(latest.skipped, 0);
        QCOMPARE(server.startScanCalls, 1);

        const QString oneElrcPath = uploadDest + QStringLiteral("/Artist A/Album A/Song One.elrc");
        const QString twoWavPath = uploadDest + QStringLiteral("/Artist A/Album B/Song Two.wav");
        QVERIFY(QFileInfo::exists(oneElrcPath));
        QVERIFY(QFileInfo::exists(uploadDest + QStringLiteral("/Artist A/Album B/Song Two.lrc")));

        // 2nd sync (unchanged, incremental): skips both instantly and does not re-scan
        QVERIFY(bool(service.startSync(req)));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 0);
        QCOMPARE(latest.skipped, 2);
        QCOMPARE(server.startScanCalls, 1);

        // Modify only Song One lyrics -> 3rd sync uploads only Song One and triggers scan
        krcForOne = QStringLiteral("[1000,1200]<0,600,0>Updated <600,600,0>word");
        QVERIFY(bool(service.startSync(req)));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 1);
        QCOMPARE(latest.skipped, 1);
        QCOMPARE(server.startScanCalls, 2);
        {
            QFile f(oneElrcPath);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QVERIFY(f.readAll().contains("Updated"));
        }

        // 4th sync with incremental=false forces full check & restores a deleted destination track
        QVERIFY(QFile::remove(twoWavPath));
        req.incremental = false;
        req.triggerScan = false;
        QVERIFY(bool(service.startSync(req)));
        QTRY_COMPARE_WITH_TIMEOUT(latest.state, QStringLiteral("finished"), 10000);
        QCOMPARE(latest.uploaded, 1);
        QCOMPARE(latest.skipped, 1);
        QVERIFY(QFileInfo::exists(twoWavPath));

        imports.shutdown();
        backend.shutdown();
    }
};

QTEST_MAIN(NavidromeTest)
#include "navidrome_test.moc"
