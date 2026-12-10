#include "infrastructure/extensions/host_gateway.h"
#include <QSet>

namespace nekotune {
Result<void> checkDspRegistration(bool trusted, bool native, bool safeMode) {
    if (!trusted || !native || safeMode)
        return failure("DSP registration requires a trusted native extension outside safe mode", ErrorCode::PermissionDenied);
    return {};
}

Result<void> checkHostCall(const QString &method) {
    static const QSet<QString> extensionMethods{"extensions.call", "extensions.list"};
    static const QSet<QString> refused{"library.delete",           "library.migrate",          "library.restore",
                                       "library.restore_preview",  "library.remove_rollback",  "history.clear",
                                       "ai.config.get",            "ai.config.set",            "ai.config.clear_key",
                                       "player.set_extension_dsp", "navidrome.servers.save",   "navidrome.servers.remove",
                                       "navidrome.servers.activate", "navidrome.servers.test_upload",
                                       "navidrome.sync.start",     "navidrome.sync.cancel",    "navidrome.scan.start"};
    if ((method.startsWith("extensions.") && !extensionMethods.contains(method)) ||
        method.startsWith("appearance.") || refused.contains(method))
        return failure("Host method is not available to extensions: " + method, ErrorCode::PermissionDenied);
    return {};
}
} // namespace nekotune
