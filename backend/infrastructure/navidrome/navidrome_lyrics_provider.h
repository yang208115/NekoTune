#pragma once

#include "domain/lyrics/lyrics_provider.h"
#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include <functional>

namespace nekotune {

class NavidromeLyricsProvider final : public LyricsProvider {
    Q_OBJECT
  public:
    using FetchFn = std::function<void(const QString &serverId, const QString &songId, const QString &title,
                                       const QString &artist, std::function<void(Result<NavidromeLyrics>)> done)>;
    using SearchFn = std::function<void(const QString &query, std::function<void(Result<QVector<NavidromeSong>>)> done)>;

    NavidromeLyricsProvider(FetchFn fetchFn, SearchFn searchFn, QObject *parent = nullptr);

    LyricsSource descriptor() const override {
        return {QStringLiteral("navidrome"), QStringLiteral("Navidrome"), true, false};
    }

    void request(const LyricsQuery &query, quint64 token, bool search) override;
    void cancel() override;

  private:
    LyricsCandidate buildCandidate(const LyricsQuery &matched, const NavidromeLyrics &lyrics) const;

    FetchFn m_fetch;
    SearchFn m_search;
    quint64 m_activeToken = 0;
};

} // namespace nekotune
