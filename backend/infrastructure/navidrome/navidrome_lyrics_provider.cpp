#include "infrastructure/navidrome/navidrome_lyrics_provider.h"
#include <QMetaObject>
#include <QPointer>
#include <memory>
#include <atomic>

namespace nekotune {

NavidromeLyricsProvider::NavidromeLyricsProvider(FetchFn fetchFn, SearchFn searchFn, QObject *parent)
    : LyricsProvider(parent), m_fetch(std::move(fetchFn)), m_search(std::move(searchFn)) {}

void NavidromeLyricsProvider::cancel() { ++m_activeToken; }

LyricsCandidate NavidromeLyricsProvider::buildCandidate(const LyricsQuery &matched, const NavidromeLyrics &lyrics) const {
    LyricsCandidate candidate;
    candidate.document.source = QStringLiteral("navidrome");
    candidate.document.krcLyrics = lyrics.krcLyrics;
    candidate.document.syncedLyrics = lyrics.syncedLyrics;
    candidate.document.plainLyrics = lyrics.plainLyrics;
    candidate.document.matched = matched;
    candidate.document.validate();
    candidate.score = !candidate.document.krcLyrics.isEmpty() ? 105.0
                                                             : (candidate.document.isSynced() ? 100.0 : 80.0);
    return candidate;
}

void NavidromeLyricsProvider::request(const LyricsQuery &query, quint64 token, bool search) {
    const quint64 localToken = ++m_activeToken;
    QPointer<NavidromeLyricsProvider> guard(this);

    auto finishCandidates = [guard, localToken, token](const QVector<LyricsCandidate> &candidates) {
        if (!guard)
            return;
        QMetaObject::invokeMethod(
            guard,
            [guard, localToken, token, candidates] {
                if (!guard || localToken != guard->m_activeToken)
                    return;
                emit guard->completed(token, candidates);
            },
            Qt::QueuedConnection);
    };

    if (query.providerId == QLatin1String("navidrome")) {
        const auto parsed = parseNavidromeTrackKey(query.providerTrackId);
        if (parsed && m_fetch) {
            m_fetch(parsed->first, parsed->second, query.title, query.artist,
                    [guard, query, finishCandidates](Result<NavidromeLyrics> res) {
                        if (!guard)
                            return;
                        if (!res || res.value().isEmpty()) {
                            finishCandidates({});
                            return;
                        }
                        finishCandidates({guard->buildCandidate(query, res.value())});
                    });
            return;
        }
    }

    if (!search || !m_search || !m_fetch) {
        finishCandidates({});
        return;
    }

    const QString text = (query.title + QLatin1Char(' ') + query.artist).trimmed();
    if (text.isEmpty()) {
        finishCandidates({});
        return;
    }

    m_search(text, [guard, localToken, finishCandidates](Result<QVector<NavidromeSong>> found) {
        if (!guard || !found || found.value().isEmpty()) {
            finishCandidates({});
            return;
        }
        const auto songs = found.value().mid(0, 5);
        struct Batch {
            QVector<LyricsCandidate> results;
            std::atomic<int> remaining{0};
        };
        auto batch = std::make_shared<Batch>();
        batch->remaining.store(songs.size());
        for (const auto &song : songs) {
            LyricsQuery matched;
            matched.title = song.title;
            matched.artist = song.artist;
            matched.album = song.album;
            matched.durationMs = song.durationMs;
            matched.trackId = song.id;
            guard->m_fetch(song.serverId, song.id, song.title, song.artist,
                           [guard, localToken, matched, batch, finishCandidates](Result<NavidromeLyrics> res) {
                               if (guard && localToken == guard->m_activeToken && res && !res.value().isEmpty())
                                   batch->results.append(guard->buildCandidate(matched, res.value()));
                               if (batch->remaining.fetch_sub(1) == 1)
                                   finishCandidates(batch->results);
                           });
        }
    });
}

} // namespace nekotune
