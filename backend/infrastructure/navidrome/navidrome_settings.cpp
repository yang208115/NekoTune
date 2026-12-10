#include "infrastructure/navidrome/navidrome_settings.h"
#include "app_paths.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>
#include <algorithm>

namespace nekotune {
namespace {

bool validControlFree(const QString &value, int maxLen) {
    if (value.size() > maxLen)
        return false;
    return !std::any_of(value.cbegin(), value.cend(),
                        [](QChar c) { return c.unicode() < 32 || c.unicode() == 127; });
}

bool validServerId(const QString &id) {
    if (id.isEmpty() || id.size() > 64)
        return false;
    return std::all_of(id.cbegin(), id.cend(), [](QChar c) {
        return c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_');
    });
}

bool hasParentTraversal(const QString &path) {
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    return parts.contains(QStringLiteral(".."));
}

QString stripTrailingSlashes(QString path) {
    while (path.size() > 1 && path.endsWith(QLatin1Char('/')) && path != QStringLiteral("~/"))
        path.chop(1);
    return path;
}

QJsonObject toUploadObject(const NavidromeUploadConfig &u) {
    return {{"mode", u.mode},
            {"host", u.host},
            {"port", u.port},
            {"username", u.username},
            {"remote_path", u.remotePath},
            {"identity_file", u.identityFile},
            {"webdav_url", u.webdavUrl},
            {"password_saved", u.passwordSaved}};
}

NavidromeUploadConfig fromUploadObject(const QJsonObject &obj) {
    NavidromeUploadConfig u;
    u.mode = obj.value(QStringLiteral("mode")).toString().trimmed();
    if (u.mode == QLatin1String("none"))
        u.mode.clear();
    u.host = obj.value(QStringLiteral("host")).toString();
    u.port = obj.value(QStringLiteral("port")).toInt(0);
    u.username = obj.value(QStringLiteral("username")).toString();
    u.remotePath = obj.value(QStringLiteral("remote_path")).toString();
    u.identityFile = obj.value(QStringLiteral("identity_file")).toString();
    u.webdavUrl = obj.value(QStringLiteral("webdav_url")).toString();
    u.passwordSaved = obj.value(QStringLiteral("password_saved")).toBool(false);
    return u;
}

QJsonObject toSettingsObject(const NavidromeServer &server) {
    return {{"id", server.id},
            {"name", server.name},
            {"base_url", server.baseUrl},
            {"username", server.username},
            {"scrobble_enabled", server.scrobbleEnabled},
            {"password_saved", server.passwordSaved},
            {"upload", toUploadObject(server.upload)}};
}

} // namespace

NavidromeSettings::NavidromeSettings(std::shared_ptr<CredentialStore> store) : m_store(std::move(store)) {}

Result<QString> NavidromeSettings::normalizeBaseUrl(const QString &value) {
    QUrl url(value.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty() ||
        !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment() || value.size() > 2048) {
        return failure("navidrome_error_url");
    }
    url = url.adjusted(QUrl::NormalizePathSegments | QUrl::StripTrailingSlash);
    return url.toString(QUrl::FullyEncoded);
}

Result<NavidromeUploadConfig> NavidromeSettings::normalizeUploadConfig(const NavidromeUploadConfig &config) {
    const QString mode = config.mode.trimmed();
    if (mode.isEmpty() || mode == QLatin1String("none"))
        return NavidromeUploadConfig{};

    if (mode == QLatin1String("ssh")) {
        static const QRegularExpression hostRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,252}$"));
        static const QRegularExpression userRe(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9._-]{0,63}$"));
        const QString host = config.host.trimmed();
        if (!hostRe.match(host).hasMatch())
            return failure(QStringLiteral("navidrome_error_upload_ssh_host"));
        const QString username = config.username.trimmed();
        if (!username.isEmpty() && !userRe.match(username).hasMatch())
            return failure(QStringLiteral("navidrome_error_upload_ssh_username"));
        if (config.port < 0 || config.port > 65535)
            return failure(QStringLiteral("navidrome_error_upload_ssh_port"));
        QString remotePath = config.remotePath.trimmed();
        if (remotePath.isEmpty() || !validControlFree(remotePath, 1024) ||
            !(remotePath.startsWith(QLatin1Char('/')) || remotePath.startsWith(QStringLiteral("~/"))) ||
            hasParentTraversal(remotePath)) {
            return failure(QStringLiteral("navidrome_error_upload_remote_path"));
        }
        remotePath = stripTrailingSlashes(remotePath);
        const QString identityFile = config.identityFile.trimmed();
        if (!identityFile.isEmpty() && (!validControlFree(identityFile, 1024) || identityFile.startsWith(QLatin1Char('-'))))
            return failure(QStringLiteral("navidrome_error_upload_identity_file"));

        NavidromeUploadConfig out;
        out.mode = mode;
        out.host = host;
        out.port = config.port;
        out.username = username;
        out.remotePath = remotePath;
        out.identityFile = identityFile;
        return out;
    }

    if (mode == QLatin1String("local_dir")) {
        QString remotePath = config.remotePath.trimmed();
        if (remotePath.isEmpty() || !validControlFree(remotePath, 1024) || hasParentTraversal(remotePath))
            return failure(QStringLiteral("navidrome_error_upload_remote_path"));
        remotePath = stripTrailingSlashes(remotePath);
        NavidromeUploadConfig out;
        out.mode = mode;
        out.remotePath = remotePath;
        return out;
    }

    if (mode == QLatin1String("webdav")) {
        const auto url = normalizeBaseUrl(config.webdavUrl);
        if (!url)
            return failure(QStringLiteral("navidrome_error_upload_webdav_url"));
        const QString username = config.username.trimmed();
        if (!validControlFree(username, 256))
            return failure(QStringLiteral("navidrome_error_username"));
        NavidromeUploadConfig out;
        out.mode = mode;
        out.webdavUrl = url.value();
        out.username = username;
        out.passwordSaved = config.passwordSaved;
        return out;
    }

    return failure(QStringLiteral("navidrome_error_upload_mode"));
}

QString NavidromeSettings::credentialId(const QString &serverId) {
    return AppPaths::configFile(QStringLiteral("navidrome-password-") + serverId);
}

QString NavidromeSettings::uploadCredentialId(const QString &serverId) {
    return AppPaths::configFile(QStringLiteral("navidrome-upload-password-") + serverId);
}

QVector<NavidromeServer> NavidromeSettings::servers() const {
    const auto root = AppPaths::setting(QStringLiteral("navidrome")).toObject();
    const auto activeId = root.value(QStringLiteral("active_server_id")).toString();
    const auto array = root.value(QStringLiteral("servers")).toArray();
    QVector<NavidromeServer> list;
    list.reserve(array.size());
    for (const auto &item : array) {
        const auto obj = item.toObject();
        NavidromeServer s;
        s.id = obj.value(QStringLiteral("id")).toString();
        if (!validServerId(s.id))
            continue;
        s.name = obj.value(QStringLiteral("name")).toString();
        s.baseUrl = obj.value(QStringLiteral("base_url")).toString();
        s.username = obj.value(QStringLiteral("username")).toString();
        s.scrobbleEnabled = obj.value(QStringLiteral("scrobble_enabled")).toBool(true);
        s.passwordSaved = obj.value(QStringLiteral("password_saved")).toBool(false);
        s.upload = fromUploadObject(obj.value(QStringLiteral("upload")).toObject());
        s.active = (s.id == activeId);
        if (s.passwordSaved && m_store) {
            const auto stored = m_store->read(credentialId(s.id));
            if (!stored)
                s.credentialError = QStringLiteral("navidrome_error_keyring");
            else if (!stored.value() || stored.value()->isEmpty())
                s.credentialError = QStringLiteral("navidrome_error_password_missing");
        }
        if (s.upload.passwordSaved && m_store) {
            const auto stored = m_store->read(uploadCredentialId(s.id));
            if (!stored)
                s.upload.credentialError = QStringLiteral("navidrome_error_keyring");
            else if (!stored.value() || stored.value()->isEmpty())
                s.upload.credentialError = QStringLiteral("navidrome_error_upload_password_missing");
        }
        list.append(std::move(s));
    }
    if (!list.isEmpty() && std::none_of(list.cbegin(), list.cend(), [](const auto &s) { return s.active; }))
        list.first().active = true;
    return list;
}

QString NavidromeSettings::activeServerId() const {
    for (const auto &s : servers()) {
        if (s.active)
            return s.id;
    }
    return {};
}

std::optional<NavidromeServer> NavidromeSettings::server(const QString &serverId) const {
    const auto list = servers();
    if (serverId.isEmpty()) {
        for (const auto &s : list)
            if (s.active)
                return s;
        return list.isEmpty() ? std::nullopt : std::optional<NavidromeServer>(list.first());
    }
    for (const auto &s : list) {
        if (s.id == serverId)
            return s;
    }
    return std::nullopt;
}

Result<QString> NavidromeSettings::readPassword(const QString &serverId) const {
    if (!validServerId(serverId))
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    const auto found = server(serverId);
    if (!found)
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    if (!found->passwordSaved || !m_store)
        return failure("navidrome_error_password_missing", ErrorCode::Storage);
    const auto stored = m_store->read(credentialId(serverId));
    if (!stored)
        return failure("navidrome_error_keyring", ErrorCode::Storage);
    if (!stored.value() || stored.value()->isEmpty())
        return failure("navidrome_error_password_missing", ErrorCode::Storage);
    return QString::fromUtf8(*stored.value());
}

Result<QString> NavidromeSettings::readUploadPassword(const QString &serverId) const {
    if (!validServerId(serverId))
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    const auto found = server(serverId);
    if (!found)
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    if (!found->upload.passwordSaved)
        return QString();
    if (!m_store)
        return failure("navidrome_error_keyring", ErrorCode::Storage);
    const auto stored = m_store->read(uploadCredentialId(serverId));
    if (!stored)
        return failure("navidrome_error_keyring", ErrorCode::Storage);
    if (!stored.value() || stored.value()->isEmpty())
        return failure("navidrome_error_upload_password_missing", ErrorCode::Storage);
    return QString::fromUtf8(*stored.value());
}

Result<NavidromeServer> NavidromeSettings::save(const NavidromeServerUpdate &update) {
    if (!m_store)
        return failure("navidrome_error_keyring", ErrorCode::Storage);
    const auto url = normalizeBaseUrl(update.baseUrl);
    if (!url)
        return url.error();

    const auto username = update.username.trimmed();
    if (username.isEmpty() || !validControlFree(username, 256))
        return failure("navidrome_error_username");

    QString name = update.name.trimmed();
    if (name.isEmpty())
        name = QUrl(url.value()).host();
    if (!validControlFree(name, 128))
        return failure("navidrome_error_name");

    QString id = update.id.trimmed();
    if (id.isEmpty())
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!validServerId(id))
        return failure("navidrome_error_server_id");

    const auto currentServers = servers();
    const auto existingIt = std::find_if(currentServers.cbegin(), currentServers.cend(),
                                         [&id](const NavidromeServer &s) { return s.id == id; });
    const bool existing = existingIt != currentServers.cend();
    bool passwordSaved = existing ? existingIt->passwordSaved : false;

    NavidromeUploadConfig nextUpload = existing ? existingIt->upload : NavidromeUploadConfig{};
    if (update.upload.has_value()) {
        const auto normalizedUpload = normalizeUploadConfig(*update.upload);
        if (!normalizedUpload)
            return normalizedUpload.error();
        const bool wasWebdav = existing && existingIt->upload.mode == QLatin1String("webdav");
        const bool hadSavedUploadPw = existing && existingIt->upload.passwordSaved;
        nextUpload = normalizedUpload.value();
        nextUpload.passwordSaved = (nextUpload.mode == QLatin1String("webdav") && wasWebdav) ? hadSavedUploadPw : false;
    }

    if (update.password.has_value()) {
        if (update.password->isEmpty() || !validControlFree(*update.password, 4096))
            return failure("navidrome_error_password");
    } else if (!passwordSaved) {
        return failure("navidrome_error_password");
    }

    const bool writeNewUploadPw =
        nextUpload.mode == QLatin1String("webdav") && update.uploadPassword.has_value() && !update.uploadPassword->isEmpty();
    if (writeNewUploadPw && !validControlFree(*update.uploadPassword, 4096))
        return failure("navidrome_error_password");
    const bool removeUploadPw =
        (nextUpload.mode != QLatin1String("webdav")) || update.clearUploadPassword;

    const QString credId = credentialId(id);
    std::optional<QByteArray> previousSecret;
    if (update.password.has_value()) {
        const auto old = m_store->read(credId);
        if (!old)
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        previousSecret = old.value();
        const QByteArray raw = update.password->toUtf8();
        if (!m_store->write(credId, raw))
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        const auto verified = m_store->read(credId);
        if (!verified || !verified.value() || *verified.value() != raw) {
            if (previousSecret)
                m_store->write(credId, *previousSecret);
            else
                m_store->remove(credId);
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        passwordSaved = true;
    }

    const QString uploadCredId = uploadCredentialId(id);
    bool touchedUploadCred = false;
    std::optional<QByteArray> previousUploadSecret;
    auto rollbackSecrets = [&] {
        if (update.password.has_value()) {
            const auto restored = previousSecret ? m_store->write(credId, *previousSecret) : m_store->remove(credId);
            Q_UNUSED(restored)
        }
        if (touchedUploadCred) {
            const auto restored =
                previousUploadSecret ? m_store->write(uploadCredId, *previousUploadSecret) : m_store->remove(uploadCredId);
            Q_UNUSED(restored)
        }
    };

    if (writeNewUploadPw) {
        const auto old = m_store->read(uploadCredId);
        if (!old) {
            rollbackSecrets();
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        previousUploadSecret = old.value();
        const QByteArray raw = update.uploadPassword->toUtf8();
        if (!m_store->write(uploadCredId, raw)) {
            rollbackSecrets();
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        touchedUploadCred = true;
        const auto verified = m_store->read(uploadCredId);
        if (!verified || !verified.value() || *verified.value() != raw) {
            rollbackSecrets();
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        nextUpload.passwordSaved = true;
    } else if (removeUploadPw && (existing && existingIt->upload.passwordSaved)) {
        const auto old = m_store->read(uploadCredId);
        if (!old) {
            rollbackSecrets();
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        previousUploadSecret = old.value();
        if (!m_store->remove(uploadCredId)) {
            rollbackSecrets();
            return failure("navidrome_error_keyring", ErrorCode::Storage);
        }
        touchedUploadCred = true;
        nextUpload.passwordSaved = false;
    }

    NavidromeServer saved;
    saved.id = id;
    saved.name = name;
    saved.baseUrl = url.value();
    saved.username = username;
    saved.scrobbleEnabled = update.scrobbleEnabled;
    saved.passwordSaved = passwordSaved;
    saved.upload = nextUpload;

    QJsonArray nextArray;
    bool replaced = false;
    for (const auto &entry : currentServers) {
        if (entry.id == id) {
            nextArray.append(toSettingsObject(saved));
            replaced = true;
        } else {
            nextArray.append(toSettingsObject(entry));
        }
    }
    if (!replaced)
        nextArray.append(toSettingsObject(saved));

    auto root = AppPaths::setting(QStringLiteral("navidrome")).toObject();
    QString nextActive = root.value(QStringLiteral("active_server_id")).toString();
    if (update.activate || nextActive.isEmpty() || currentServers.isEmpty())
        nextActive = id;

    root.insert(QStringLiteral("servers"), nextArray);
    root.insert(QStringLiteral("active_server_id"), nextActive);

    if (!AppPaths::saveSetting(QStringLiteral("navidrome"), root)) {
        rollbackSecrets();
        return failure("navidrome_error_settings", ErrorCode::Storage);
    }

    if (const auto refreshed = server(id))
        return *refreshed;
    return saved;
}

Result<void> NavidromeSettings::remove(const QString &serverId) {
    if (!validServerId(serverId))
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    const auto currentServers = servers();
    const bool exists = std::any_of(currentServers.cbegin(), currentServers.cend(),
                                    [&serverId](const NavidromeServer &s) { return s.id == serverId; });
    if (!exists)
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);

    if (m_store) {
        if (!m_store->remove(credentialId(serverId)) || !m_store->remove(uploadCredentialId(serverId)))
            return failure("navidrome_error_keyring", ErrorCode::Storage);
    }

    QJsonArray nextArray;
    QString fallbackActive;
    for (const auto &entry : currentServers) {
        if (entry.id == serverId)
            continue;
        if (fallbackActive.isEmpty())
            fallbackActive = entry.id;
        nextArray.append(toSettingsObject(entry));
    }

    auto root = AppPaths::setting(QStringLiteral("navidrome")).toObject();
    QString nextActive = root.value(QStringLiteral("active_server_id")).toString();
    if (nextActive == serverId)
        nextActive = fallbackActive;
    root.insert(QStringLiteral("servers"), nextArray);
    root.insert(QStringLiteral("active_server_id"), nextActive);
    if (!AppPaths::saveSetting(QStringLiteral("navidrome"), root))
        return failure("navidrome_error_settings", ErrorCode::Storage);
    return {};
}

Result<void> NavidromeSettings::activate(const QString &serverId) {
    if (!validServerId(serverId))
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);
    const auto currentServers = servers();
    const bool exists = std::any_of(currentServers.cbegin(), currentServers.cend(),
                                    [&serverId](const NavidromeServer &s) { return s.id == serverId; });
    if (!exists)
        return failure("navidrome_error_server_not_found", ErrorCode::NotFound);

    auto root = AppPaths::setting(QStringLiteral("navidrome")).toObject();
    root.insert(QStringLiteral("active_server_id"), serverId);
    if (!AppPaths::saveSetting(QStringLiteral("navidrome"), root))
        return failure("navidrome_error_settings", ErrorCode::Storage);
    return {};
}

} // namespace nekotune
