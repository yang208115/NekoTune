#pragma once

#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include "infrastructure/credentials/credential_store.h"
#include <QVector>
#include <memory>

namespace nekotune {

class NavidromeSettings final {
  public:
    explicit NavidromeSettings(std::shared_ptr<CredentialStore> store = systemCredentialStore());

    static Result<QString> normalizeBaseUrl(const QString &value);
    static Result<NavidromeUploadConfig> normalizeUploadConfig(const NavidromeUploadConfig &config);
    static QString credentialId(const QString &serverId);
    static QString uploadCredentialId(const QString &serverId);

    QVector<NavidromeServer> servers() const;
    QString activeServerId() const;
    std::optional<NavidromeServer> server(const QString &serverId) const;
    Result<QString> readPassword(const QString &serverId) const;
    Result<QString> readUploadPassword(const QString &serverId) const;

    Result<NavidromeServer> save(const NavidromeServerUpdate &update);
    Result<void> remove(const QString &serverId);
    Result<void> activate(const QString &serverId);

  private:
    std::shared_ptr<CredentialStore> m_store;
};

} // namespace nekotune
