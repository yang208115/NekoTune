#pragma once

#include "application/navidrome/navidrome_service.h"
#include "application/playback/player_engine.h"
#include "domain/playback/playback_backend.h"
#include <QElapsedTimer>
#include <QObject>
#include <functional>

namespace nekotune {

class NavidromeScrobbler final : public QObject {
    Q_OBJECT
  public:
    using Clock = std::function<qint64()>;

    NavidromeScrobbler(PlayerEngine &player, IPlaybackBackend &audio, NavidromeService &navidrome,
                       Clock utcClock = {}, Clock monotonicClock = {}, QObject *parent = nullptr);

  private:
    void onStarted(const QueueItem &item);
    void onFinished(const QString &reason);
    void onStateChanged(PlayerState state);
    void onPositionChanged(qint64 position);
    void onDurationChanged(qint64 duration);
    void accumulate();
    void maybeSubmit(bool ended);

    IPlaybackBackend &m_audio;
    NavidromeService &m_navidrome;
    Clock m_utc;
    Clock m_monotonic;
    QElapsedTimer m_clock;

    bool m_active = false;
    bool m_playing = false;
    bool m_submitted = false;
    QString m_serverId;
    QString m_songId;
    qint64 m_startedAtMs = 0;
    qint64 m_durationMs = 0;
    qint64 m_listenedMs = 0;
    qint64 m_lastTickMs = 0;
};

} // namespace nekotune
