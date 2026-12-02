#pragma once

#include "ipc/ipc_router.h"
#include <QTimer>

namespace nekotune {
class IPlaybackBackend;

// Activity is scoped to each connected peer. Only the first/last subscriber
// starts/stops collection, regardless of how often a client repeats a request.
class AudioTelemetryPublisher final : public QObject {
  public:
    AudioTelemetryPublisher(IpcRouter &router, IPlaybackBackend &backend);
    ~AudioTelemetryPublisher() override;

  private:
    struct Subscriber {
        IpcRouter::Completion send;
        QMetaObject::Connection destroyed;
    };

    void unsubscribe(QObject *peer);
    void publish();

    IPlaybackBackend &m_backend;
    QTimer m_timer;
    QHash<QObject *, Subscriber> m_subscribers;
    bool m_hadSample = false;
};

} // namespace nekotune
