#include "ipc/audio_telemetry_publisher.h"
#include "domain/playback/playback_backend.h"
#include "ipc/serialization/audio_serialization.h"
#include "ipc/serialization/serialization.h"

namespace nekotune {

AudioTelemetryPublisher::AudioTelemetryPublisher(IpcRouter &router, IPlaybackBackend &backend) : m_backend(backend) {
    m_timer.setInterval(40);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &AudioTelemetryPublisher::publish);
    router.registerPeerMethod("player.subscribe_audio_telemetry",
        [this](const IpcRouter::Peer &peer, const QJsonObject &params, auto done) {
            const auto enabled = params.value("enabled");
            if (!enabled.isBool()) {
                done(error(failure("enabled must be a boolean")));
                return;
            }
            if (!peer.lifetime || !peer.sendEvent) {
                done(error(failure("Audio telemetry requires a connected peer", ErrorCode::Unavailable)));
                return;
            }
            if (!enabled.toBool()) {
                unsubscribe(peer.lifetime);
            } else if (!m_subscribers.contains(peer.lifetime)) {
                const bool first = m_subscribers.isEmpty();
                const auto destroyed = connect(peer.lifetime, &QObject::destroyed, this,
                    [this](QObject *client) { unsubscribe(client); });
                m_subscribers.insert(peer.lifetime, {peer.sendEvent, destroyed});
                if (first) {
                    m_backend.setSignalTelemetryEnabled(true);
                    m_timer.start();
                }
            }
            done(success());
        });
}

AudioTelemetryPublisher::~AudioTelemetryPublisher() {
    if (!m_subscribers.isEmpty())
        m_backend.setSignalTelemetryEnabled(false);
}

void AudioTelemetryPublisher::unsubscribe(QObject *peer) {
    const auto found = m_subscribers.find(peer);
    if (found == m_subscribers.end())
        return;
    disconnect(found->destroyed);
    m_subscribers.erase(found);
    if (m_subscribers.isEmpty()) {
        m_timer.stop();
        m_hadSample = false;
        m_backend.setSignalTelemetryEnabled(false);
    }
}

void AudioTelemetryPublisher::publish() {
    if (m_subscribers.isEmpty())
        return;
    const auto sample = m_backend.takeSignalTelemetry();
    if (!sample && !m_hadSample)
        return;
    m_hadSample = sample.has_value();
    const QJsonObject event{{"event", "player.audio_telemetry"},
                            {"audio_telemetry", audioTelemetryJson(sample, m_backend.signalPath())}};
    for (auto *peer : m_subscribers.keys()) {
        auto send = m_subscribers.value(peer).send;
        if (send)
            send(event);
    }
}

} // namespace nekotune
