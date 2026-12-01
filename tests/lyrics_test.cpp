#include "application/lyrics/lyrics_service.h"
#include "domain/lyrics/krc_parser.h"
#include "domain/lyrics/lrc_parser.h"
#include "infrastructure/lyrics/lyrics_storage.h"
#include "ipc/serialization/lyrics_serialization.h"
#include "infrastructure/lyrics/lrclib_provider.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QtTest/QtTest>
#include <cstring>

using namespace nekotune;

class MockProvider final : public LyricsProvider {
  public:
    int requests = 0;
    quint64 token = 0;
    bool search = false;
    LyricsSource sourceDescriptor{QStringLiteral("lrclib"), QStringLiteral("LRCLIB"), true, false};
    int chooseCalls = 0;
    LyricsCandidate lastChosen;
    bool resolveOnChoose = true;

    LyricsSource descriptor() const override { return sourceDescriptor; }
    void request(const LyricsQuery &, quint64 value, bool searching) override {
        ++requests;
        token = value;
        search = searching;
    }
    void cancel() override {}
    void choose(const LyricsCandidate &candidate, quint64 value) override {
        ++chooseCalls;
        lastChosen = candidate;
        token = value;
        if (resolveOnChoose)
            emit resolved(value, candidate.document);
    }
};

class MockReply final : public QNetworkReply {
  public:
    MockReply(const QNetworkRequest &request, const QByteArray &body, int status, NetworkError error,
              bool hang, QObject *parent)
        : QNetworkReply(parent), m_body(body) {
        setRequest(request);
        setUrl(request.url());
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        open(QIODevice::ReadOnly);
        if (!hang)
            QTimer::singleShot(0, this, [this, error]() {
                if (isFinished())
                    return;
                if (error != NoError)
                    setError(error, QStringLiteral("Mock network failure"));
                emit readyRead();
                setFinished(true);
                emit finished();
            });
    }
    void abort() override {
        if (isFinished())
            return;
        setError(OperationCanceledError, QStringLiteral("Canceled"));
        setFinished(true);
        emit finished();
    }
    qint64 bytesAvailable() const override {
        return m_body.size() - m_offset + QNetworkReply::bytesAvailable();
    }

  protected:
    qint64 readData(char *data, qint64 maxSize) override {
        const auto size = qMin(maxSize, static_cast<qint64>(m_body.size() - m_offset));
        if (size <= 0)
            return -1;
        std::memcpy(data, m_body.constData() + m_offset, size);
        m_offset += size;
        return size;
    }

  private:
    QByteArray m_body;
    qint64 m_offset = 0;
};

class MockManager final : public QNetworkAccessManager {
  public:
    QByteArray body;
    QHash<QString, QByteArray> bodies;
    int status = 200;
    QNetworkReply::NetworkError error = QNetworkReply::NoError;
    bool hang = false;
    QNetworkRequest lastRequest;

  protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override {
        lastRequest = request;
        return new MockReply(request, bodies.value(request.url().path(), body), status, error, hang, this);
    }
};

static LyricsQuery query() {
    return {QStringLiteral("Song"), QStringLiteral("Artist"), QStringLiteral("Album"), 180000,
            QStringLiteral("audio-hash")};
}

static LyricsCandidate candidate() {
    LyricsDocument document;
    document.source = QStringLiteral("lrclib");
    document.matched = query();
    document.providerId = 42;
    document.syncedLyrics = QStringLiteral("[00:01.00]First\n[00:02.345]Second");
    return {document};
}

static QByteArray response() {
    return R"({"id":42,"trackName":"Song","artistName":"Artist","albumName":"Album","duration":180,"instrumental":false,"syncedLyrics":"[00:01.00]Hello","plainLyrics":"Hello"})";
}

static void writeFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

class LyricsTest final : public QObject {
    Q_OBJECT
  private slots:
    void ignoresLegacyAsrLyrics();
    void timestampsAndMultipleTags();
    void invalidAndEmptyLines();
    void stableSortAndOffset();
    void plainFallbackAndInstrumental();
    void matchingAndDuration();
    void cacheIdentity();
    void cacheRoundTripAndAtomicWrite();
    void localAndCachePriority();
    void staleRepliesAndSelection();
    void autoMatchAndManualSearch();
    void cacheFailureStillDisplays();
    void offlineCancelsRequests();
    void networkFailures_data();
    void networkFailures();
    void providerPayloadsAndRequest();
    void providerCancellationAndDestruction();
    void krcDecodeAndPriority();
    void sourceMatchingAndPriority();
    void sourceFallbackToDefaultOnFailure();
    void stagedProviderAutoResolution();
    void stagedProviderKeepsAmbiguousLyrics();
    void stagedProviderRejectsMismatchedSingleton_data();
    void stagedProviderRejectsMismatchedSingleton();
    void stagedProviderFallsBackWithoutLyrics();
};

static QByteArray sampleKrc() {
    return QByteArray::fromBase64("a3JjMTjb6lmXhn4OfBi4yEQcISJrCUzGbAZERyO2laxA9/"
                                  "4AI+cCEzSSFye2p6u+XX0OCkJTVkFeO6zTtiHUiRajK3JZRphRTodSJ3jhjTng0hPUV+Y=");
}

// Exercise the complete binary-to-word-timing path before source priority.
// The fixture includes a global offset and per-word relative timing.
// Truncated/corrupted compression must be rejected as unusable input.
// Local KRC wins over LRC/custom/cache even with offline enabled.
// A broken KRC must allow a valid LRC rather than hiding local lyrics.
// Removing sidecars then exposes custom lyrics before the cached document.
// Decoded-text KRC sidecars are accepted alongside native binary files.
void LyricsTest::krcDecodeAndPriority() {
    const auto decoded = KrcParser::decode(sampleKrc());
    QVERIFY(decoded.has_value());
    const auto lines = KrcParser::parse(*decoded);
    QCOMPARE(lines.size(), 2);
    QCOMPARE(lines.at(0).timestampMs, 1100);
    QCOMPARE(lines.at(0).words.size(), 2);
    QCOMPARE(lines.at(0).words.at(0).text, QStringLiteral("Hello "));
    QCOMPARE(lines.at(0).words.at(1).timestampMs, 1500);
    QCOMPARE(lines.at(0).words.at(1).durationMs, 300);
    QCOMPARE(lines.at(0).words.at(1).text, QStringLiteral("<world>"));
    QVERIFY(!KrcParser::decode(sampleKrc().left(12)));
    auto damaged = sampleKrc();
    damaged[4] = char(0);
    QVERIFY(!KrcParser::decode(damaged));

    QTemporaryDir temp;
    const auto audio = temp.filePath(QStringLiteral("song.flac"));
    const auto krc = temp.filePath(QStringLiteral("song.krc"));
    const auto lrc = temp.filePath(QStringLiteral("song.lrc"));
    writeFile(krc, sampleKrc());
    writeFile(lrc, "[00:01]LRC");
    MockProvider provider;
    LyricsService service({&provider},
                          std::make_unique<LyricsStorage>(temp.filePath(QStringLiteral("cache"))));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    service.setOffline(true);
    service.load(query(), audio, QStringLiteral("Custom"), 1, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("format")).toString(),
             QStringLiteral("krc"));
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("krc_text")).toString(),
             *decoded);
    QVERIFY(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("lrc_text")).toString().isEmpty());
    QCOMPARE(state.value(QStringLiteral("document"))
                 .toObject()
                 .value(QStringLiteral("lines"))
                 .toArray()
                 .first()
                 .toObject()
                 .value(QStringLiteral("words"))
                 .toArray()
                 .size(),
             2);
    QCOMPARE(provider.requests, 0);
    QVERIFY(QFile::remove(krc));
    writeFile(krc, "invalid krc");
    service.load(query(), audio, QStringLiteral("Custom"), 2, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("format")).toString(),
             QStringLiteral("lrc"));
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("lrc_text")).toString(),
             QStringLiteral("[00:01]LRC"));
    QVERIFY(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("krc_text")).toString().isEmpty());
    QVERIFY(QFile::remove(lrc));
    QVERIFY(QFile::remove(krc));
    LyricsDocument cached;
    cached.source = QStringLiteral("kugou");
    cached.krcLyrics = *decoded;
    QVERIFY(LyricsCache(temp.filePath(QStringLiteral("cache"))).write(query(), cached));
    service.load(query(), audio, QStringLiteral("Custom"), 3, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("source")).toString(),
             QStringLiteral("custom"));
    service.load(query(), audio, {}, 4, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("format")).toString(),
             QStringLiteral("krc"));
    writeFile(krc, decoded->toUtf8());
    service.load(query(), audio, {}, 5, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("format")).toString(),
             QStringLiteral("krc"));
}


// Feature retirement must not re-enable ASR through old local artifacts.
// The test supplies legacy data without deleting or migrating user content.
// Offline loading should report no active document from those artifacts.
// A normal LRC subsequently remains an authoritative current local source.
// Provider request counts verify the fallback does not secretly go online.
void LyricsTest::ignoresLegacyAsrLyrics() {
    QTemporaryDir temp;
    const auto audio = temp.filePath(QStringLiteral("song.wav"));
    writeFile(temp.filePath(QStringLiteral("song.asr.json")), R"({"transcripts":[]})");
    const auto cachePath = temp.filePath(QStringLiteral("cache"));
    LyricsDocument legacy;
    legacy.source = QStringLiteral("aliyun_asr");
    legacy.syncedLyrics = QStringLiteral("[00:01.00]Old ASR text");
    QVERIFY(LyricsCache(cachePath).write(query(), legacy));
    QVERIFY(!LyricsCache(cachePath).read(query()));
    MockProvider provider;
    LyricsService service({&provider}, std::make_unique<LyricsStorage>(cachePath));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    service.setOffline(true);
    service.load(query(), audio, {}, 1, true);
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("offline"));
    QVERIFY(!state.contains(QStringLiteral("document")));
    QCOMPARE(provider.requests, 0);
    writeFile(temp.filePath(QStringLiteral("song.lrc")), "[00:02.00]Current LRC");
    service.load(query(), audio, {}, 2, true);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("source")).toString(),
             QStringLiteral("local"));
}

// Repeated timestamp tags represent repeated choruses sharing one text row.
// CRLF and variable decimal precision must still map to millisecond times.
// The output order is chronological rather than the source row order.
// Metadata tags are not selectable timed lyric rows.
void LyricsTest::timestampsAndMultipleTags() {
    const auto lines =
        LrcParser::parse(QStringLiteral("[ar:Artist]\r\n[01:02.34][02:03.456]Words\r\n[00:03.1]Start"));
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines.at(0).timestampMs, 3100);
    QCOMPARE(lines.at(1).timestampMs, 62340);
    QCOMPARE(lines.at(2).timestampMs, 123456);
    QCOMPARE(lines.at(1).text, QStringLiteral("Words"));
    QCOMPARE(lines.at(2).text, QStringLiteral("Words"));
}

// Empty timestamp markers must not become active scrolling targets.
// Malformed minutes/seconds/fractions must not create fabricated timing.
// Plain garbage and metadata-only files are not synchronized lyrics.
// This protects looksLikeLrc as a usable-content test rather than syntax detection.
void LyricsTest::invalidAndEmptyLines() {
    const auto lines = LrcParser::parse(QStringLiteral("[00:01]hello\n[00:02.00]\n[00:99.99]bad\n[01:02.1234]"
                                                       "bad\n[00:03\n[ti:title]\nraw"));
    QCOMPARE(lines.size(), 1);
    QCOMPARE(lines.last().timestampMs, 1000);
    QCOMPARE(lines.last().text, QStringLiteral("hello"));
    QVERIFY(!LrcParser::looksLikeLrc(QStringLiteral("[00:01]\n[ti:title]")));
    QVERIFY(LrcParser::parse(QStringLiteral("garbage\n[xx:yy]\n[12:")).isEmpty());
}

// A global offset applies equally to every timestamp in the file.
// Sorting must retain source order for lines at the same adjusted time.
// That order matters to the frontend's last-eligible-line lookup.
// Negative offsets must not be interpreted as unsigned wraparound.
void LyricsTest::stableSortAndOffset() {
    const auto lines = LrcParser::parse(QStringLiteral("[00:02]later\n[00:01]a\n[00:01]b\n[offset:-500]"));
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines.at(0).timestampMs, 500);
    QCOMPARE(lines.at(0).text, QStringLiteral("a"));
    QCOMPARE(lines.at(1).text, QStringLiteral("b"));
    QCOMPARE(lines.at(2).timestampMs, 1500);
}

// Unusable synchronized text can fall back to an available plain document.
// An instrumental result is valid even after all lyric strings are cleared.
// Validation must not confuse absent lyric text with a missing instrumental result.
// Serialization reflects the validated representation consumed by QML.
void LyricsTest::plainFallbackAndInstrumental() {
    auto document = candidate().document;
    document.syncedLyrics = QStringLiteral("[invalid]");
    document.plainLyrics = QStringLiteral("Plain lyrics\nNext line");
    document.validate();
    QVERIFY(!document.isSynced());
    QVERIFY(!document.isEmpty());
    const auto plainJson = toJson(document);
    QCOMPARE(plainJson.value(QStringLiteral("plain_text")).toString(), document.plainLyrics);
    QVERIFY(plainJson.value(QStringLiteral("krc_text")).toString().isEmpty());
    QVERIFY(plainJson.value(QStringLiteral("lrc_text")).toString().isEmpty());
    document.instrumental = true;
    document.validate();
    QVERIFY(document.syncedLyrics.isEmpty());
    QVERIFY(document.plainLyrics.isEmpty());
    QVERIFY(!document.isEmpty());
    const auto instrumentalJson = toJson(document);
    QVERIFY(instrumentalJson.value(QStringLiteral("instrumental")).toBool());
    QVERIFY(instrumentalJson.value(QStringLiteral("krc_text")).toString().isEmpty());
    QVERIFY(instrumentalJson.value(QStringLiteral("lrc_text")).toString().isEmpty());
    QVERIFY(instrumentalJson.value(QStringLiteral("plain_text")).toString().isEmpty());
}

// Ranking prefers exact normalized title/artist and compatible duration.
// Alternative release names and artist mismatches must fail confidence.
// Two equally plausible results cannot be chosen automatically.
// The 2000 ms boundary is accepted, but the next millisecond is rejected.
// Unknown duration also prevents confident automatic selection.
// An explicitly supplied different album is meaningful disambiguating evidence.
void LyricsTest::matchingAndDuration() {
    auto q = query();
    q.title = QStringLiteral("  SONG  ");
    q.artist = QStringLiteral("ARTIST");
    auto exact = candidate();
    auto live = exact;
    live.document.matched.title = QStringLiteral("Song (Live)");
    auto wrongArtist = exact;
    wrongArtist.document.matched.artist = QStringLiteral("Other");
    auto longVersion = exact;
    longVersion.document.matched.durationMs += 12000;
    const auto ranked = LyricsService::rankCandidates(q, {live, wrongArtist, longVersion, exact});
    QCOMPARE(ranked.first().document.matched.title, QStringLiteral("Song"));
    QCOMPARE(ranked.first().document.matched.durationMs, 180000);
    QVERIFY(LyricsService::confident(q, ranked));
    QVERIFY(!LyricsService::confident(q, {wrongArtist}));
    QVERIFY(!LyricsService::confident(q, {live}));
    QVERIFY(!LyricsService::confident(q, {longVersion}));
    QVERIFY(!LyricsService::confident(q, LyricsService::rankCandidates(q, {exact, exact})));
    exact.document.matched.durationMs += 2000;
    QVERIFY(LyricsService::confident(q, {exact}));
    ++exact.document.matched.durationMs;
    QVERIFY(!LyricsService::confident(q, {exact}));
    q.durationMs = 0;
    QVERIFY(!LyricsService::confident(q, {exact}));
    q = query();
    q.album = QStringLiteral("Other release");
    QVERIFY(!LyricsService::confident(q, {candidate()}));
}

// Corrected display metadata must not orphan a chosen lyric for the same audio.
// Different audio identities must still produce different cache entries.
// Queries lacking audio identity use normalized metadata instead.
// Case/whitespace normalize together while artist/duration changes distinguish versions.
// The digest also keeps user-controlled query text out of cache filenames.
void LyricsTest::cacheIdentity() {
    QTemporaryDir temp;
    LyricsCache cache(temp.path());
    auto a = query();
    auto b = a;
    b.title = QStringLiteral("Another title");
    QCOMPARE(cache.keyFor(a),
             cache.keyFor(b)); // Audio content identifies copies and corrected metadata.
    b.trackId = QStringLiteral("different-recording");
    QVERIFY(cache.keyFor(a) != cache.keyFor(b));
    a.trackId.clear();
    b = a;
    b.artist = QStringLiteral("  ARTIST  ");
    QCOMPARE(cache.keyFor(a), cache.keyFor(b));
    b.artist = QStringLiteral("Other Artist");
    QVERIFY(cache.keyFor(a) != cache.keyFor(b));
    b = a;
    b.durationMs += 1000;
    QVERIFY(cache.keyFor(a) != cache.keyFor(b));
    QVERIFY(QRegularExpression(QStringLiteral("^[a-f0-9]{64}$")).match(cache.keyFor(a)).hasMatch());
}

// Readers must see the old complete cache while a replacement is unfinished.
// Saving a new representation replaces one entry rather than accumulating files.
// Matched metadata and provider identity must survive the round trip.
// Version-one caches remain readable even though they lack KRC support.
// Broken JSON behaves as a miss so normal acquisition can recover.
// Instrumental documents are persistable despite having no lyric lines.
void LyricsTest::cacheRoundTripAndAtomicWrite() {
    QTemporaryDir temp;
    LyricsCache cache(temp.path());
    auto document = candidate().document;
    QVERIFY(cache.write(query(), document));
    auto cached = cache.read(query());
    QVERIFY(cached.has_value());
    QCOMPARE(cached->syncedLyrics, document.syncedLyrics);
    QCOMPARE(cached->matched.album, document.matched.album);
    QCOMPARE(cached->providerId, document.providerId);
    const auto path = QDir(temp.path()).filePath(cache.keyFor(query()) + QStringLiteral(".json"));
    // A reader sees the complete prior file while an atomic replacement is
    // unfinished.
    {
        QSaveFile unfinished(path);
        QVERIFY(unfinished.open(QIODevice::WriteOnly));
        unfinished.write("partial");
        QCOMPARE(cache.read(query())->syncedLyrics, document.syncedLyrics);
        unfinished.cancelWriting();
    }
    document.syncedLyrics.clear();
    document.plainLyrics = QStringLiteral("Plain");
    QVERIFY(cache.write(query(), document));
    QCOMPARE(cache.read(query())->plainLyrics, document.plainLyrics);
    QCOMPARE(QDir(temp.path()).entryList(QDir::Files).size(), 1);
    const QJsonObject oldCache{{QStringLiteral("version"), 1},
                               {QStringLiteral("key"), cache.keyFor(query())},
                               {QStringLiteral("source"), QStringLiteral("lrclib")},
                               {QStringLiteral("synced_lyrics"), QStringLiteral("[00:01]Legacy")},
                               {QStringLiteral("plain_lyrics"), QString()},
                               {QStringLiteral("instrumental"), false}};
    writeFile(path, QJsonDocument(oldCache).toJson());
    QCOMPARE(cache.read(query())->syncedLyrics, QStringLiteral("[00:01]Legacy"));
    writeFile(path, "{broken");
    QVERIFY(!cache.read(query()));
    document.instrumental = true;
    document.validate();
    QVERIFY(cache.write(query(), document));
    QVERIFY(cache.read(query())->instrumental);
}

// Local sidecar ownership must win before decoder metadata is ready.
// Forced refresh still respects that local source instead of fetching remotely.
// Non-timed local text remains usable as a plain document.
// An offline cache hit can display without any provider request.
// With no local file, forced refresh bypasses custom/cache alternatives.
// Provider request counts expose accidental changes to this acquisition policy.
void LyricsTest::localAndCachePriority() {
    QTemporaryDir temp;
    MockProvider provider;
    LyricsService service({&provider},
                          std::make_unique<LyricsStorage>(temp.filePath(QStringLiteral("cache"))));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    const auto path = temp.filePath(QStringLiteral("song.flac"));
    const auto lrc = temp.filePath(QStringLiteral("song.lrc"));
    writeFile(lrc, "[00:01]Sidecar");
    service.load(query(), path, {}, 1, false);
    QCOMPARE(provider.requests, 0);
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("source")).toString(),
             QStringLiteral("local"));
    service.load(query(), path, {}, 2, true, true);
    QCOMPARE(provider.requests, 0); // Refresh still respects local files.
    writeFile(lrc, "[broken]");
    service.load(query(), path, {}, 3, true);
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QCOMPARE(
        state.value(QStringLiteral("document")).toObject().value(QStringLiteral("plain_text")).toString(),
        QStringLiteral("[broken]"));
    QCOMPARE(provider.requests, 0);
    QVERIFY(QFile::remove(lrc));
    LyricsCache cache(temp.filePath(QStringLiteral("cache")));
    QVERIFY(cache.write(query(), candidate().document));
    service.setOffline(true);
    service.load(query(), path, {}, 4, false);
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QVERIFY(state.value(QStringLiteral("cached")).toBool());
    QCOMPARE(provider.requests, 0);
    service.setOffline(false);
    service.load(query(), path, QStringLiteral("Custom text"), 5, true, true);
    QVERIFY(provider.requests > 0); // Forced refresh bypasses the persisted text.
    emit provider.completed(provider.token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("source")).toString(),
             QStringLiteral("lrclib"));
}

// Identical title/artist metadata does not make two audio identities interchangeable.
// Late success and late failure from the first token must both be ignored.
// Returning to the original track still requires a fresh search revision.
// A candidate index from an earlier revision cannot select new results.
// Clearing the service invalidates pending work as well as visible state.
// This covers A-to-B-to-A races that hash-only checks cannot resolve.
void LyricsTest::staleRepliesAndSelection() {
    QTemporaryDir temp;
    MockProvider provider;
    LyricsService service({&provider}, std::make_unique<LyricsStorage>(temp.path()));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    const auto a = query();
    auto b = a;
    b.trackId = QStringLiteral("other-recording-same-metadata");
    service.load(a, temp.filePath(QStringLiteral("a.mp3")), {}, 1, true);
    const auto firstToken = provider.token;
    service.load(b, temp.filePath(QStringLiteral("b.mp3")), {}, 2, true);
    const auto secondToken = provider.token;
    emit provider.completed(firstToken, {candidate()});
    emit provider.failed(firstToken, QStringLiteral("network"));
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("loading"));
    QCOMPARE(state.value(QStringLiteral("track_id")).toString(), b.trackId);
    emit provider.completed(secondToken, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    service.search(a, 3);
    const auto searchToken = provider.token;
    emit provider.completed(searchToken, {candidate()});
    service.search(a,
                   4); // A -> B -> A, and an old selection from the same track.
    emit provider.completed(searchToken, {candidate()});
    service.select(0, 3);
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("searching"));
    service.clear(5);
    emit provider.completed(provider.token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("idle"));
}

// An uncertain direct lookup broadens to candidate search once.
// Weak candidates remain visible for explicit selection rather than auto-application.
// Manual search also requires selection even when its result is confident.
// Selecting persists the chosen version instead of the original weak candidate.
// not_found from direct lookup triggers search, while an empty search settles terminally.
// The test protects both fallback progression and user ownership of ambiguous choices.
void LyricsTest::autoMatchAndManualSearch() {
    QTemporaryDir temp;
    MockProvider provider;
    LyricsService service({&provider}, std::make_unique<LyricsStorage>(temp.path()));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    service.load(query(), {}, {}, 1, true);
    auto weak = candidate();
    weak.document.matched.artist = QStringLiteral("Other Artist");
    emit provider.completed(provider.token, {weak});
    QVERIFY(provider.search);
    emit provider.completed(provider.token, {weak});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("candidates"));
    service.select(0, 1);
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    service.search(query(), 2);
    emit provider.completed(provider.token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("candidates"));
    service.select(0, 2);
    QCOMPARE(LyricsCache(temp.path()).read(query())->matched.artist, QStringLiteral("Artist"));
    service.load(query(), {}, {}, 3, true, true);
    QVERIFY(!provider.search);
    emit provider.failed(provider.token, QStringLiteral("not_found"));
    QVERIFY(provider.search);
    emit provider.completed(provider.token, {});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("not_found"));
}

// Make the cache destination unwritable by occupying it with a file.
// The fetched document is still usable and must remain in the ready snapshot.
// cache_warning reports the persistence problem separately from acquisition state.
// This prevents optional persistence from turning successful playback lyrics into an error.
void LyricsTest::cacheFailureStillDisplays() {
    QTemporaryDir temp;
    const auto path = temp.filePath(QStringLiteral("not-a-directory"));
    writeFile(path, "file");
    MockProvider provider;
    LyricsService service({&provider}, std::make_unique<LyricsStorage>(path));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    service.load(query(), {}, {}, 1, true);
    emit provider.completed(provider.token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QVERIFY(state.value(QStringLiteral("cache_warning")).toBool());
    QVERIFY(!state.value(QStringLiteral("document")).toObject().isEmpty());
}

// Switch mode while a provider reply is still pending.
// The old token's completion must not restore online-acquired state afterward.
// Subsequent manual search must not issue another request while offline.
// This checks policy at the service boundary rather than only hiding a UI control.
void LyricsTest::offlineCancelsRequests() {
    QTemporaryDir temp;
    MockProvider provider;
    LyricsService service({&provider}, std::make_unique<LyricsStorage>(temp.path()));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });
    service.load(query(), {}, {}, 1, true);
    const auto token = provider.token;
    service.setOffline(true);
    emit provider.completed(token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("offline"));
    service.search(query(), 2);
    QCOMPARE(provider.requests, 1);
}

// Separate transport failures from absent records and invalid payloads.
// Include a hanging reply to exercise the explicit total deadline.
// Use fake HTTP/network statuses so no remote availability affects results.
// Expected categories are the application-facing recovery/error contract.
void LyricsTest::networkFailures_data() {
    QTest::addColumn<QByteArray>("body");
    QTest::addColumn<int>("status");
    QTest::addColumn<int>("networkError");
    QTest::addColumn<bool>("hang");
    QTest::addColumn<QString>("expected");
    QTest::newRow("timeout") << QByteArray() << 200 << 0 << true << QStringLiteral("timeout");
    QTest::newRow("empty-body") << QByteArray() << 200 << 0 << false << QStringLiteral("invalid_response");
    QTest::newRow("invalid-json") << QByteArray("{bad") << 200 << 0 << false
                                  << QStringLiteral("invalid_response");
    QTest::newRow("missing-fields") << QByteArray("[{}]") << 200 << 0 << false
                                    << QStringLiteral("invalid_response");
    QTest::newRow("wrong-shape") << response() << 200 << 0 << false << QStringLiteral("invalid_response");
    QTest::newRow("dns") << QByteArray() << 0 << int(QNetworkReply::HostNotFoundError) << false
                         << QStringLiteral("network");
    QTest::newRow("connection") << QByteArray() << 0 << int(QNetworkReply::ConnectionRefusedError) << false
                                << QStringLiteral("network");
    QTest::newRow("http500") << QByteArray() << 500 << 0 << false << QStringLiteral("network");
    QTest::newRow("http429") << QByteArray() << 429 << 0 << false << QStringLiteral("rate_limited");
    QTest::newRow("http404") << QByteArray() << 404 << 0 << false << QStringLiteral("not_found");
}

// Run every failure shape through the actual provider request lifecycle.
// Wait for the asynchronous result instead of assuming synchronous fake delivery.
// The supplied token must survive all failure classifications unchanged.
// Exactly one failure signal protects consumers from duplicate terminal updates.
void LyricsTest::networkFailures() {
    QFETCH(QByteArray, body);
    QFETCH(int, status);
    QFETCH(int, networkError);
    QFETCH(bool, hang);
    QFETCH(QString, expected);
    MockManager manager;
    manager.body = body;
    manager.status = status;
    manager.error = static_cast<QNetworkReply::NetworkError>(networkError);
    manager.hang = hang;
    LrclibProvider provider(nullptr, &manager, 20);
    QSignalSpy failed(&provider, &LyricsProvider::failed);
    provider.request(query(), 123, true);
    QTRY_COMPARE(failed.size(), 1);
    QCOMPARE(failed.first().at(0).toULongLong(), quint64(123));
    QCOMPARE(failed.first().at(1).toString(), expected);
}

// Direct lookup must send album and seconds-based duration evidence.
// Search and lookup have different JSON envelope shapes to validate.
// Empty search results are a valid completion rather than malformed data.
// Bad synchronized text can preserve a valid plain fallback.
// Instrumental responses remain usable without synchronized or plain strings.
// The fixture also checks the application's identifying request header.
void LyricsTest::providerPayloadsAndRequest() {
    MockManager manager;
    manager.body = response();
    LrclibProvider provider(nullptr, &manager);
    QVector<LyricsCandidate> result;
    int completed = 0;
    connect(&provider, &LyricsProvider::completed, this, [&](quint64, const auto &items) {
        result = items;
        ++completed;
    });
    provider.request(query(), 1, false);
    QTRY_COMPARE(completed, 1);
    QCOMPARE(result.size(), 1);
    QVERIFY(result.first().document.isSynced());
    QVERIFY(manager.lastRequest.rawHeader("User-Agent").startsWith("NekoTune/"));
    const QUrlQuery params(manager.lastRequest.url());
    QCOMPARE(params.queryItemValue(QStringLiteral("duration")), QStringLiteral("180.000"));
    QCOMPARE(params.queryItemValue(QStringLiteral("album_name")), QStringLiteral("Album"));
    manager.body = "[]";
    provider.request(query(), 2, true);
    QTRY_COMPARE(completed, 2);
    QVERIFY(result.isEmpty());
    auto object = QJsonDocument::fromJson(response()).object();
    object.insert(QStringLiteral("syncedLyrics"), QStringLiteral("[bad]"));
    manager.body = QJsonDocument(object).toJson();
    provider.request(query(), 3, false);
    QTRY_COMPARE(completed, 3);
    QVERIFY(!result.first().document.isSynced());
    QCOMPARE(result.first().document.plainLyrics, QStringLiteral("Hello"));
    object.insert(QStringLiteral("instrumental"), true);
    object.insert(QStringLiteral("plainLyrics"), QJsonValue::Null);
    manager.body = QJsonDocument(object).toJson();
    provider.request(query(), 4, false);
    QTRY_COMPARE(completed, 4);
    QVERIFY(result.first().document.instrumental);
    object.insert(QStringLiteral("syncedLyrics"), 123);
    manager.body = QJsonDocument(object).toJson();
    QSignalSpy failed(&provider, &LyricsProvider::failed);
    provider.request(query(), 5, false);
    QTRY_COMPARE(failed.size(), 1);
    QCOMPARE(failed.first().at(1).toString(), QStringLiteral("invalid_response"));
}

// Cancelled or destroyed provider objects must not publish stale callbacks.
// A hanging fake reply makes cancellation deterministic without a real network.
// This protects ownership/deferred deletion when shutdown interrupts a request.
// No replacement lyrics should be emitted after the consumer has gone away.
void LyricsTest::providerCancellationAndDestruction() {
    MockManager manager;
    manager.hang = true;
    auto *provider = new LrclibProvider(nullptr, &manager, 20);
    int callbacks = 0;
    connect(provider, &LyricsProvider::completed, this, [&]() { ++callbacks; });
    connect(provider, &LyricsProvider::failed, this, [&]() { ++callbacks; });
    provider->request(query(), 1, false);
    provider->cancel();
    QTest::qWait(40);
    QCOMPARE(callbacks, 0);
    provider->request(query(), 2, false);
    delete provider;
    QTest::qWait(40);
    QCOMPARE(callbacks, 0);
}



void LyricsTest::sourceMatchingAndPriority() {
    QTemporaryDir temp;
    MockProvider defaultProvider;
    defaultProvider.sourceDescriptor = {QStringLiteral("lrclib"), QStringLiteral("LRCLIB"), true, false};

    MockProvider kugouProvider;
    kugouProvider.sourceDescriptor = {QStringLiteral("kugou/lyrics"), QStringLiteral("Kugou"), true, true};

    MockProvider customProvider;
    customProvider.sourceDescriptor = {QStringLiteral("custom_source"), QStringLiteral("Custom"), true, false};

    LyricsService service({&defaultProvider, &kugouProvider, &customProvider},
                          std::make_unique<LyricsStorage>(temp.path()));

    // 1. Exact match on sourceProvider
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("custom_source"));
    QCOMPARE(customProvider.requests, 1);
    QCOMPARE(kugouProvider.requests, 0);
    QCOMPARE(defaultProvider.requests, 0);

    // 2. Prefix match from sourceProvider (e.g. kugou/music -> kugou/lyrics)
    service.load(query(), {}, {}, 2, true, false, {}, QStringLiteral("kugou/music"), QStringLiteral("kugou"));
    QCOMPARE(kugouProvider.requests, 1);
    QCOMPARE(defaultProvider.requests, 0);

    // 3. Fallback to importSource (kugou -> kugou/lyrics)
    service.load(query(), {}, {}, 3, true, false, {}, {}, QStringLiteral("kugou"));
    QCOMPARE(kugouProvider.requests, 2);
    QCOMPARE(defaultProvider.requests, 0);

    // 4. Local or unknown source falls back to default provider (lrclib)
    service.load(query(), {}, {}, 4, true, false, {}, {}, QStringLiteral("local"));
    QCOMPARE(defaultProvider.requests, 1);
    service.load(query(), {}, {}, 5, true, false, {}, QStringLiteral("unknown"), QStringLiteral("unknown"));
    QCOMPARE(defaultProvider.requests, 2);
}

void LyricsTest::sourceFallbackToDefaultOnFailure() {
    QTemporaryDir temp;
    MockProvider defaultProvider;
    defaultProvider.sourceDescriptor = {QStringLiteral("lrclib"), QStringLiteral("LRCLIB"), true, false};

    MockProvider extProvider;
    extProvider.sourceDescriptor = {QStringLiteral("ext/lyrics"), QStringLiteral("Extension"), true, false};

    LyricsService service({&defaultProvider, &extProvider},
                          std::make_unique<LyricsStorage>(temp.path()));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });

    // Request with source "ext/lyrics"; provider fails with network error, should fallback to default provider
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("ext/lyrics"));
    QCOMPARE(extProvider.requests, 1);
    QCOMPARE(defaultProvider.requests, 0);

    emit extProvider.failed(extProvider.token, QStringLiteral("network"));
    // Fallback automatically requests default provider
    QCOMPARE(defaultProvider.requests, 1);
    emit defaultProvider.completed(defaultProvider.token, {candidate()});
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
}

void LyricsTest::stagedProviderAutoResolution() {
    QTemporaryDir temp;
    MockProvider defaultProvider;
    defaultProvider.sourceDescriptor = {QStringLiteral("lrclib"), QStringLiteral("LRCLIB"), true, false};

    MockProvider stagedProvider;
    stagedProvider.sourceDescriptor = {QStringLiteral("staged/lyrics"), QStringLiteral("Staged"), true, true};

    LyricsService service({&defaultProvider, &stagedProvider},
                          std::make_unique<LyricsStorage>(temp.path()));
    QJsonObject state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = toJson(value); });

    // Automatic load (m_manual == false) with staged provider returning confident candidate with lyrics document
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("staged/lyrics"));
    QCOMPARE(stagedProvider.requests, 1);

    auto item = candidate();
    item.document.source = QStringLiteral("staged/lyrics");
    emit stagedProvider.completed(stagedProvider.token, {item});

    // Should auto-apply without requiring manual user selection
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QCOMPARE(state.value(QStringLiteral("document")).toObject().value(QStringLiteral("source")).toString(),
             QStringLiteral("staged/lyrics"));

    // Next: staged provider returning candidate requiring resolution (songResult == false but empty doc)
    service.load(query(), {}, {}, 2, true, true, {}, QStringLiteral("staged/lyrics"));
    LyricsCandidate needsResolve;
    needsResolve.document.matched = query();
    needsResolve.resolverHandle = QStringLiteral("handle-42");
    needsResolve.songResult = false;
    emit stagedProvider.completed(stagedProvider.token, {needsResolve});

    // Should have automatically called choose on provider
    QCOMPARE(stagedProvider.chooseCalls, 1);
    // Since MockProvider::choose emits resolved, service automatically applies
    QCOMPARE(state.value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
}

void LyricsTest::stagedProviderKeepsAmbiguousLyrics() {
    QTemporaryDir temp;
    MockProvider defaultProvider;
    MockProvider stagedProvider;
    stagedProvider.sourceDescriptor = {QStringLiteral("staged/lyrics"), QStringLiteral("Staged"), true, true};
    stagedProvider.resolveOnChoose = false;
    LyricsService service({&defaultProvider, &stagedProvider},
                          std::make_unique<LyricsStorage>(temp.path()));
    LyricsSnapshot state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = value; });
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("staged/lyrics"));

    LyricsCandidate song;
    song.document.matched = query();
    song.songResult = true;
    song.resolverHandle = QStringLiteral("matched-song");
    emit stagedProvider.completed(stagedProvider.token, {song});
    QCOMPARE(stagedProvider.chooseCalls, 1);
    QCOMPARE(state.searchStage, QStringLiteral("lyrics"));

    LyricsCandidate first;
    first.document.matched = query();
    first.resolverHandle = QStringLiteral("lyrics-first");
    auto second = first;
    second.resolverHandle = QStringLiteral("lyrics-second");
    emit stagedProvider.completed(stagedProvider.token, {first, second});
    QCOMPARE(defaultProvider.requests, 0);
    QCOMPARE(stagedProvider.chooseCalls, 1);
    QCOMPARE(state.state, QStringLiteral("candidates"));
    QCOMPARE(state.searchStage, QStringLiteral("lyrics"));
    QCOMPARE(state.candidates.size(), 2);
    QVERIFY(!state.document);

    service.select(1, 1);
    QCOMPARE(stagedProvider.chooseCalls, 2);
    QCOMPARE(stagedProvider.lastChosen.resolverHandle, second.resolverHandle);
    QCOMPARE(state.searchStage, QStringLiteral("download"));
    auto document = candidate().document;
    document.source = stagedProvider.sourceDescriptor.id;
    emit stagedProvider.resolved(stagedProvider.token, document);
    QCOMPARE(state.state, QStringLiteral("ready"));
    QCOMPARE(state.document->source, stagedProvider.sourceDescriptor.id);
    QCOMPARE(defaultProvider.requests, 0);
}

void LyricsTest::stagedProviderRejectsMismatchedSingleton_data() {
    QTest::addColumn<bool>("songResult");
    QTest::addColumn<QString>("mismatch");
    for (const bool songs : {true, false}) {
        for (const auto &field : {"title", "artist", "album", "duration", "unknown_duration"}) {
            const auto name = QByteArray(songs ? "song-" : "lyrics-") + field;
            QTest::newRow(name.constData()) << songs << QString::fromLatin1(field);
        }
    }
}

void LyricsTest::stagedProviderRejectsMismatchedSingleton() {
    QFETCH(bool, songResult);
    QFETCH(QString, mismatch);
    QTemporaryDir temp;
    MockProvider defaultProvider;
    MockProvider stagedProvider;
    stagedProvider.sourceDescriptor = {QStringLiteral("staged/lyrics"), QStringLiteral("Staged"), true, true};
    LyricsService service({&defaultProvider, &stagedProvider},
                          std::make_unique<LyricsStorage>(temp.path()));
    LyricsSnapshot state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = value; });
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("staged/lyrics"));
    auto item = candidate();
    item.songResult = songResult;
    auto &matched = item.document.matched;
    if (mismatch == QStringLiteral("title"))
        matched.title = QStringLiteral("Other song");
    else if (mismatch == QStringLiteral("artist"))
        matched.artist = QStringLiteral("Other artist");
    else if (mismatch == QStringLiteral("album"))
        matched.album = QStringLiteral("Other album");
    else if (mismatch == QStringLiteral("duration"))
        matched.durationMs += 30000;
    else
        matched.durationMs = 0;
    emit stagedProvider.completed(stagedProvider.token, {item});
    QCOMPARE(stagedProvider.chooseCalls, 0);
    QVERIFY(!state.document);
    QCOMPARE(defaultProvider.requests, songResult ? 1 : 0);
    if (!songResult) {
        QCOMPARE(state.state, QStringLiteral("candidates"));
        QCOMPARE(state.candidates.size(), 1);
    }
}

void LyricsTest::stagedProviderFallsBackWithoutLyrics() {
    QTemporaryDir temp;
    MockProvider defaultProvider;
    MockProvider stagedProvider;
    stagedProvider.sourceDescriptor = {QStringLiteral("staged/lyrics"), QStringLiteral("Staged"), true, true};
    stagedProvider.resolveOnChoose = false;
    LyricsService service({&defaultProvider, &stagedProvider},
                          std::make_unique<LyricsStorage>(temp.path()));
    LyricsSnapshot state;
    connect(&service, &LyricsService::changed, this, [&](const auto &value) { state = value; });
    service.load(query(), {}, {}, 1, true, false, {}, QStringLiteral("staged/lyrics"));
    LyricsCandidate song;
    song.document.matched = query();
    song.songResult = true;
    emit stagedProvider.completed(stagedProvider.token, {song});
    QCOMPARE(stagedProvider.chooseCalls, 1);
    emit stagedProvider.completed(stagedProvider.token, {});
    QCOMPARE(defaultProvider.requests, 1);
    emit defaultProvider.completed(defaultProvider.token, {candidate()});
    QCOMPARE(state.state, QStringLiteral("ready"));
    QCOMPARE(state.document->source, QStringLiteral("lrclib"));
}

QTEST_GUILESS_MAIN(LyricsTest)
#include "lyrics_test.moc"
