#pragma once

#include "domain/playback/source_resolver.h"

namespace nekotune {

class CompositeSourceResolver final : public ISourceResolver {
  public:
    CompositeSourceResolver(ISourceResolver *navidrome, ISourceResolver *extensions)
        : m_navidrome(navidrome), m_extensions(extensions) {}

    void resolve(const SongMetadata &song, Completion done) override {
        if (song.providerId == QLatin1String("navidrome") && m_navidrome) {
            m_navidrome->resolve(song, std::move(done));
            return;
        }
        if (m_extensions) {
            m_extensions->resolve(song, std::move(done));
            return;
        }
        done(failure(QStringLiteral("Source resolver is unavailable")));
    }

    void release(const QUrl &url) override {
        if (url.isEmpty())
            return;
        if (m_navidrome)
            m_navidrome->release(url);
        if (m_extensions)
            m_extensions->release(url);
    }

  private:
    ISourceResolver *m_navidrome = nullptr;
    ISourceResolver *m_extensions = nullptr;
};

} // namespace nekotune
