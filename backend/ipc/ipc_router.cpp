#include "ipc/ipc_router.h"
#include "ipc/serialization/serialization.h"
#include <QPointer>
#include <QTimer>
#include <memory>
namespace nekotune {
bool IpcRouter::registerMethod(const QString &method, Handler handler, bool serialized) {
    if (method.isEmpty() || m_routes.contains(method))
        return false;
    m_routes.insert(method, {[handler = std::move(handler)](const Peer &, const QJsonObject &params, Completion done) {
        handler(params, std::move(done));
    }, serialized});
    return true;
}
bool IpcRouter::registerPeerMethod(const QString &method, PeerHandler handler) {
    if (method.isEmpty() || m_routes.contains(method))
        return false;
    m_routes.insert(method, {std::move(handler), false});
    return true;
}
// The completion wrapper owns response correlation for every route.
// Only supplied request IDs are echoed, including validation failures.
// Parameter shape is checked before handing control to a feature API.
// Serialized routes release their scheduler slot after the response.
// Immediate routes can finish while another mutation awaits inspection.
// Handlers still use the same owning event-loop thread for state access.
void IpcRouter::dispatch(const QJsonObject &request, Completion completion) {
    dispatch(request, std::move(completion), {});
}
void IpcRouter::dispatch(const QJsonObject &request, Completion completion, const Peer &peer) {
    auto id = request.value("id");
    // Timeout/cancellation and normal completion may race through queued callbacks; reply only once.
    auto once = std::make_shared<bool>(false);
    auto done = [completion = std::move(completion), id, once](QJsonObject result) {
        if (*once)
            return;
        *once = true;
        if (!id.isUndefined())
            result.insert("id", id);
        completion(result);
    };
    const auto method = request.value("method").toString();
    if (m_maintenance && method != "library.task" && method != "library.storage_status" &&
        method != "library.cancel" && method != "player.status" && method != "player.subscribe_audio_telemetry") {
        done(error(failure("Library restore is in progress", ErrorCode::Unavailable)));
        return;
    }
    if (m_stopping) {
        done(error(failure(QStringLiteral("Backend is shutting down"), ErrorCode::Cancelled)));
        return;
    }
    if (method.isEmpty()) {
        done(error(failure(QStringLiteral("Request method is required"))));
        return;
    }
    if (!m_routes.contains(method)) {
        done(error(failure(QStringLiteral("Unknown method: %1").arg(method))));
        return;
    }
    const auto params = request.value("params");
    if (!params.isUndefined() && !params.isObject()) {
        done(error(failure(QStringLiteral("params must be an object"))));
        return;
    }
    auto route = m_routes.value(method);
    if (!route.serialized) {
        route.handler(peer, params.toObject(), done);
        return;
    }
    m_commands.submit(
        [route, params = params.toObject(), done](CommandScheduler::Done next) {
            route.handler({}, params, [done, next](QJsonObject result) {
                done(result);
                next();
            });
        },
        [done] { done(error(failure(QStringLiteral("Backend is shutting down"), ErrorCode::Cancelled))); });
}
void IpcRouter::shutdown() {
    m_stopping = true;
    m_commands.shutdown();
}
} // namespace nekotune
