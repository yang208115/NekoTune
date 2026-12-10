#pragma once

#include "application/navidrome/navidrome_service.h"
#include <QJsonObject>

namespace nekotune {

class IpcRouter;
struct ApiContext;

QJsonObject navidromeServerJson(const NavidromeServer &server);
QJsonObject navidromeServersPayload(const NavidromeService &service);
QJsonObject navidromeSyncStatusJson(const NavidromeSyncStatus &status);
void registerNavidromeApi(IpcRouter &router, ApiContext &api);

} // namespace nekotune
