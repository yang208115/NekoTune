#pragma once
#include "application/command_scheduler.h"
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <functional>
namespace nekotune {
class IpcRouter final : public QObject {
    Q_OBJECT
  public:
    using Completion = std::function<void(QJsonObject)>;
    using Handler = std::function<void(const QJsonObject &, Completion)>;
    /// serialized routes occupy the mutation queue until completion; queries and playback controls
    /// can remain immediate so slow imports do not block pause, seek or status requests.
    struct Peer {
        QObject *lifetime = nullptr;
        Completion sendEvent;
    };
    using PeerHandler = std::function<void(const Peer &, const QJsonObject &, Completion)>;
    bool registerPeerMethod(const QString &method, PeerHandler handler);
    bool registerMethod(const QString &method, Handler handler, bool serialized = false);
    /// Validate method/params and correlate completion with the original JSON request ID.
    /// Handlers may finish immediately or later through their provided completion callback.
    /// Serialized handlers retain their command-queue slot until that completion occurs.
    /// Shutdown rejects new dispatch while admitted asynchronous handlers finish or cancel.
    void dispatch(const QJsonObject &request, Completion completion);
    void dispatch(const QJsonObject &request, Completion completion, const Peer &peer);
    void shutdown();
    void setMaintenance(bool enabled) { m_maintenance = enabled; }
    CommandScheduler &commands() { return m_commands; }

  private:
    struct Route {
        PeerHandler handler;
        bool serialized = false;
    };
    QHash<QString, Route> m_routes;
    CommandScheduler m_commands;
    bool m_stopping = false;
    bool m_maintenance = false;
};
} // namespace nekotune
