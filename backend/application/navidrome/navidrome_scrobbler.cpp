#include "application/navidrome/navidrome_scrobbler.h"
#include <QDateTime>

namespace nekotune {
namespace {

constexpr qint64 kFourMinutesMs = 4LL * 60 * 1000;
constexpr qint64 kMinScrobbleMs = 30'000;
constexpr qint64 kUnknownDurationThresholdMs = 30'000;

} // namespace

NavidromeScrobbler::NavidromeScrobbler(PlayerEngine &player, IPlaybackBackend &audio, NavidromeService &navidrome,
                                       Clock utcClock, Clock monotonicClock, QObject *parent)
    : QObject(parent),
      m_audio(audio),
      m_navidrome(navidrome),
      m_utc(std::move(utcClock)),
      m_monotonic(std::move(monotonicClock)) {
    m_clock.start();
    if (!m_utc)
        m_utc = [] { return QDateTime::currentMSecsSinceEpoch(); };
    if (!m_monotonic)
        m_monotonic = [this] { return m_clock.elapsed(); };

    connect(&player, &PlayerEngine::listeningStarted, this, &NavidromeScrobbler::onStarted);
    connect(&player, &PlayerEngine::listeningFinished, this, &NavidromeScrobbler::onFinished);
    connect(&audio, &IPlaybackBackend::stateChanged, this, &NavidromeScrobbler::onStateChanged);
    connect(&audio, &IPlaybackBackend::positionChanged, this, &NavidromeScrobbler::onPositionChanged);
    connect(&audio, &IPlaybackBackend::durationChanged, this, &NavidromeScrobbler::onDurationChanged);
}

void NavidromeScrobbler::onStarted(const QueueItem &item) {
    m_active = false;
    m_submitted = false;
    m_listenedMs = 0;
    m_serverId.clear();
    m_songId.clear();

    if (item.metadata.providerId != QLatin1String("navidrome"))
        return;
    const auto parsed = parseNavidromeTrackKey(item.metadata.providerTrackId);
    if (!parsed)
        return;

    m_active = true;
    m_playing = true;
    m_serverId = parsed->first;
    m_songId = parsed->second;
    m_startedAtMs = m_utc();
    m_durationMs = item.metadata.durationMs > 0 ? item.metadata.durationMs : m_audio.duration();
    m_lastTickMs = m_monotonic();

    m_navidrome.scrobble(m_serverId, m_songId, false, m_startedAtMs, [](Result<void>) {});
}

void NavidromeScrobbler::onFinished(const QString &reason) {
    if (!m_active)
        return;
    accumulate();
    maybeSubmit(reason == QLatin1String("ended"));
    m_active = false;
    m_playing = false;
}

void NavidromeScrobbler::onStateChanged(PlayerState state) {
    if (!m_active)
        return;
    accumulate();
    m_playing = (state == PlayerState::Playing);
    m_lastTickMs = m_monotonic();
    if (m_playing)
        maybeSubmit(false);
}

void NavidromeScrobbler::onPositionChanged(qint64) {
    if (!m_active || !m_playing)
        return;
    accumulate();
    maybeSubmit(false);
}

void NavidromeScrobbler::onDurationChanged(qint64 duration) {
    if (m_active && duration > 0)
        m_durationMs = duration;
}

void NavidromeScrobbler::accumulate() {
    const qint64 now = m_monotonic();
    if (m_playing && now > m_lastTickMs)
        m_listenedMs += (now - m_lastTickMs);
    m_lastTickMs = now;
}

void NavidromeScrobbler::maybeSubmit(bool ended) {
    if (!m_active || m_submitted)
        return;
    bool thresholdMet = false;
    if (m_durationMs > 0) {
        const qint64 target = qMin(m_durationMs / 2, kFourMinutesMs);
        thresholdMet = (m_listenedMs >= target) ||
                       (ended && (m_listenedMs >= kMinScrobbleMs || m_listenedMs >= m_durationMs / 2));
    } else {
        thresholdMet = m_listenedMs >= kUnknownDurationThresholdMs;
    }
    if (!thresholdMet)
        return;

    m_submitted = true;
    m_navidrome.scrobble(m_serverId, m_songId, true, m_startedAtMs, [](Result<void>) {});
}

} // namespace nekotune
