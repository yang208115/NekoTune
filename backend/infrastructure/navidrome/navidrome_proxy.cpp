#include "infrastructure/navidrome/navidrome_proxy.h"
#include "infrastructure/navidrome/subsonic_client.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QUuid>

namespace nekotune {
namespace {

constexpr qint64 kIdleLeaseMs = 30LL * 60 * 1000;
constexpr qint64 kPumpLimit = 2 * 1024 * 1024;
constexpr qint64 kMaxCoverBytes = 8 * 1024 * 1024;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

QString randomToken() {
    QByteArray bytes(24, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(bytes.data()), bytes.size() / 4);
    return QString::fromLatin1(bytes.toHex());
}

QByteArray detectImageContentType(const QByteArray &bytes, const QByteArray &upstreamType) {
    if (bytes.startsWith("\xFF\xD8\xFF"))
        return "image/jpeg";
    if (bytes.startsWith("\x89PNG\r\n\x1a\n"))
        return "image/png";
    if (bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP")
        return "image/webp";
    if (bytes.startsWith("GIF87a") || bytes.startsWith("GIF89a"))
        return "image/gif";
    const auto lower = upstreamType.trimmed().toLower();
    if (lower.startsWith("image/"))
        return lower;
    return "image/jpeg";
}

void writeHttpError(QTcpSocket *socket, const QByteArray &statusLine, const QByteArray &body) {
    if (!socket)
        return;
    const QByteArray header = statusLine + "\r\nContent-Type: text/plain\r\nContent-Length: " +
                              QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n";
    socket->write(header);
    if (!body.isEmpty())
        socket->write(body);
    socket->disconnectFromHost();
}

} // namespace

struct NavidromeProxy::StreamLease {
    QString serverId;
    QString songId;
    qint64 lastAccess = 0;
    QList<QPointer<QTcpSocket>> sockets;
};

NavidromeProxy::NavidromeProxy(UpstreamLookup lookup, QString coverCacheDir, QObject *parent)
    : QObject(parent), m_lookup(std::move(lookup)), m_coverCacheDir(std::move(coverCacheDir)) {
    connect(&m_server, &QTcpServer::newConnection, this, &NavidromeProxy::accept);
    m_cleanup.setInterval(60'000);
    connect(&m_cleanup, &QTimer::timeout, this, [this] {
        for (const auto &key : m_streams.keys()) {
            const auto lease = m_streams.value(key);
            lease->sockets.removeIf([](const auto &socket) { return !socket; });
            if (lease->sockets.isEmpty() && nowMs() - lease->lastAccess > kIdleLeaseMs)
                m_streams.remove(key);
        }
    });
}

NavidromeProxy::~NavidromeProxy() { close(); }

bool NavidromeProxy::start() {
    if (m_server.isListening())
        return true;
    m_cleanup.start();
    return m_server.listen(QHostAddress::LocalHost, 0);
}

void NavidromeProxy::close() {
    m_cleanup.stop();
    for (const auto &key : m_streams.keys()) {
        const auto lease = m_streams.take(key);
        if (!lease)
            continue;
        for (const auto &socket : std::as_const(lease->sockets)) {
            if (socket)
                socket->abort();
        }
    }
    m_server.close();
}

Result<QUrl> NavidromeProxy::leaseStream(const QString &serverId, const QString &songId) {
    if (serverId.isEmpty() || songId.isEmpty())
        return failure(QStringLiteral("Missing Navidrome server or song ID"));
    if (!start())
        return failure(QStringLiteral("Navidrome proxy unavailable: ") + m_server.errorString());
    const QString token = randomToken();
    auto lease = std::make_shared<StreamLease>();
    lease->serverId = serverId;
    lease->songId = songId;
    lease->lastAccess = nowMs();
    m_streams.insert(token, lease);
    return QUrl(QStringLiteral("http://127.0.0.1:%1/stream/%2").arg(m_server.serverPort()).arg(token));
}

void NavidromeProxy::releaseStream(const QUrl &url) {
    const QString path = url.path();
    if (!path.startsWith(QLatin1String("/stream/")))
        return;
    const QString token = path.mid(8);
    const auto lease = m_streams.take(token);
    if (!lease)
        return;
    for (const auto &socket : std::as_const(lease->sockets)) {
        if (socket)
            socket->abort();
    }
}

QString NavidromeProxy::resolveCoverUrl(const QString &logicalUri) {
    if (!logicalUri.startsWith(QLatin1String("navidrome-cover://")))
        return logicalUri;
    const QString remainder = logicalUri.mid(18);
    const int slash = remainder.indexOf(QLatin1Char('/'));
    if (slash <= 0 || slash + 1 >= remainder.size())
        return {};
    const QString serverId = remainder.left(slash);
    const QString coverArtId = remainder.mid(slash + 1);
    if (!start())
        return {};
    return QStringLiteral("http://127.0.0.1:%1/cover/%2/%3")
        .arg(m_server.serverPort())
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(serverId)))
        .arg(QString::fromLatin1(QUrl::toPercentEncoding(coverArtId)));
}

void NavidromeProxy::accept() {
    while (auto *socket = m_server.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        auto *deadline = new QTimer(socket);
        deadline->setSingleShot(true);
        connect(deadline, &QTimer::timeout, socket, &QTcpSocket::abort);
        deadline->start(10'000);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer, deadline] {
            if (!deadline->isActive())
                return;
            *buffer += socket->readAll();
            const int end = buffer->indexOf("\r\n\r\n");
            if (end < 0) {
                if (buffer->size() > 16 * 1024)
                    socket->abort();
                return;
            }
            deadline->stop();
            const auto lines = buffer->left(end).split('\n');
            const auto requestLine = lines.value(0).trimmed().split(' ');
            QByteArray range;
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const auto line = lines[i].trimmed();
                const int colon = line.indexOf(':');
                if (colon > 0 && line.left(colon).trimmed().toLower() == "range")
                    range = line.mid(colon + 1).trimmed();
            }
            route(socket, requestLine.value(0), QString::fromLatin1(requestLine.value(1)).section('?', 0, 0), range);
        });
    }
}

void NavidromeProxy::route(QTcpSocket *socket, const QByteArray &method, const QString &path, const QByteArray &range) {
    if (method != "GET" && method != "HEAD") {
        writeHttpError(socket, "HTTP/1.1 405 Method Not Allowed", "Method Not Allowed");
        return;
    }
    if (path.startsWith(QLatin1String("/stream/"))) {
        serveStream(socket, method, path.mid(8), range);
        return;
    }
    if (path.startsWith(QLatin1String("/cover/"))) {
        const QString tail = path.mid(7);
        const int slash = tail.indexOf(QLatin1Char('/'));
        if (slash <= 0 || slash + 1 >= tail.size()) {
            writeHttpError(socket, "HTTP/1.1 404 Not Found", "Not Found");
            return;
        }
        const QString serverId = QUrl::fromPercentEncoding(tail.left(slash).toUtf8());
        const QString coverArtId = QUrl::fromPercentEncoding(tail.mid(slash + 1).toUtf8());
        serveCover(socket, method, serverId, coverArtId);
        return;
    }
    writeHttpError(socket, "HTTP/1.1 404 Not Found", "Not Found");
}

void NavidromeProxy::upstream(const QUrl &url, const QByteArray &method, const QByteArray &range, QObject *owner,
                              int redirects, std::function<void(QNetworkReply *, const QString &)> ready) {
    if (redirects > 5) {
        ready(nullptr, QStringLiteral("Too many redirects"));
        return;
    }
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(30'000);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
    if (!range.isEmpty())
        request.setRawHeader("Range", range);
    auto *reply = m_network.sendCustomRequest(request, method);
    reply->setParent(owner);
    reply->setReadBufferSize(kPumpLimit);
    auto delivered = std::make_shared<bool>(false);
    auto deliver = [this, reply, url, method, range, owner, redirects, ready, delivered] {
        if (*delivered)
            return;
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        if (!status.isValid()) {
            if (reply->isFinished()) {
                *delivered = true;
                const auto err = SubsonicClient::redactError(reply->errorString());
                reply->deleteLater();
                ready(nullptr, err);
            }
            return;
        }
        *delivered = true;
        const int code = status.toInt();
        const auto location = reply->header(QNetworkRequest::LocationHeader).toUrl();
        if (QList<int>{301, 302, 303, 307, 308}.contains(code) && location.isValid()) {
            reply->abort();
            reply->deleteLater();
            const QUrl next = url.resolved(location);
            if (next.scheme() != "http" && next.scheme() != "https") {
                ready(nullptr, QStringLiteral("Invalid redirect"));
                return;
            }
            upstream(next, method, range, owner, redirects + 1, std::move(ready));
            return;
        }
        ready(reply, {});
    };
    connect(reply, &QNetworkReply::metaDataChanged, this, deliver);
    connect(reply, &QNetworkReply::finished, this, deliver);
}

void NavidromeProxy::serveStream(QTcpSocket *socket, const QByteArray &method, const QString &token,
                                 const QByteArray &range) {
    const auto lease = m_streams.value(token);
    if (!lease) {
        writeHttpError(socket, "HTTP/1.1 404 Not Found", "Stream lease not found");
        return;
    }
    lease->lastAccess = nowMs();
    lease->sockets.append(socket);

    const auto creds = m_lookup ? m_lookup(lease->serverId) : Result<QPair<NavidromeServer, QString>>(failure("No server lookup"));
    if (!creds) {
        writeHttpError(socket, "HTTP/1.1 502 Bad Gateway", "Server unavailable");
        return;
    }
    const auto streamUrl = SubsonicClient::buildUrl(
        creds.value().first.baseUrl, creds.value().first.username, creds.value().second,
        QStringLiteral("stream"), {{QStringLiteral("id"), lease->songId}, {QStringLiteral("format"), QStringLiteral("raw")}});

    QPointer<QTcpSocket> client(socket);
    upstream(streamUrl, method, range, socket, 0, [client](QNetworkReply *reply, const QString &) {
        if (!client) {
            if (reply)
                reply->deleteLater();
            return;
        }
        if (!reply) {
            writeHttpError(client, "HTTP/1.1 502 Bad Gateway", "Audio source unavailable");
            return;
        }
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QByteArray head = "HTTP/1.1 " + QByteArray::number(code) + " " +
                          reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toByteArray() + "\r\n";
        for (const auto *name : {"Content-Type", "Content-Length", "Content-Range", "Accept-Ranges", "ETag", "Last-Modified"}) {
            if (reply->hasRawHeader(name))
                head += QByteArray(name) + ": " + reply->rawHeader(name) + "\r\n";
        }
        head += "Connection: close\r\n\r\n";
        client->write(head);

        const auto pump = [client, reply] {
            if (!client || !reply)
                return;
            while (reply->bytesAvailable() > 0 && client->bytesToWrite() < kPumpLimit)
                client->write(reply->read(64 * 1024));
            if (reply->isFinished() && reply->bytesAvailable() == 0 && client->bytesToWrite() == 0)
                client->disconnectFromHost();
        };
        QObject::connect(reply, &QNetworkReply::readyRead, client, pump);
        QObject::connect(reply, &QNetworkReply::finished, client, [client, reply, pump] {
            if (reply->error() != QNetworkReply::NoError && reply->error() != QNetworkReply::OperationCanceledError && client) {
                client->abort();
                return;
            }
            pump();
        });
        QObject::connect(client, &QTcpSocket::bytesWritten, reply, pump);
        QObject::connect(client, &QTcpSocket::disconnected, reply, &QNetworkReply::abort);
        pump();
    });
}

void NavidromeProxy::serveCover(QTcpSocket *socket, const QByteArray &method, const QString &serverId,
                                const QString &coverArtId) {
    const QByteArray keyHash =
        QCryptographicHash::hash((serverId + QLatin1Char(':') + coverArtId).toUtf8(), QCryptographicHash::Sha256).toHex();
    const QString cacheFile = m_coverCacheDir + QLatin1Char('/') + QString::fromLatin1(keyHash) + QStringLiteral(".img");

    if (QFileInfo::exists(cacheFile)) {
        QFile file(cacheFile);
        if (file.open(QIODevice::ReadOnly)) {
            const QByteArray data = file.read(kMaxCoverBytes);
            if (!data.isEmpty()) {
                const QByteArray mime = detectImageContentType(data, {});
                const QByteArray head = "HTTP/1.1 200 OK\r\nContent-Type: " + mime +
                                        "\r\nContent-Length: " + QByteArray::number(data.size()) +
                                        "\r\nCache-Control: public, max-age=86400\r\nConnection: close\r\n\r\n";
                socket->write(head);
                if (method == "GET")
                    socket->write(data);
                socket->disconnectFromHost();
                return;
            }
        }
    }

    const auto creds = m_lookup ? m_lookup(serverId) : Result<QPair<NavidromeServer, QString>>(failure("No server lookup"));
    if (!creds) {
        writeHttpError(socket, "HTTP/1.1 404 Not Found", "Server not found");
        return;
    }
    const auto coverUrl = SubsonicClient::buildUrl(
        creds.value().first.baseUrl, creds.value().first.username, creds.value().second,
        QStringLiteral("getCoverArt"), {{QStringLiteral("id"), coverArtId}, {QStringLiteral("size"), QStringLiteral("512")}});

    QNetworkRequest req(coverUrl);
    req.setTransferTimeout(15'000);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("NekoTune"));
    auto *reply = m_network.get(req);
    reply->setParent(socket);
    QPointer<QTcpSocket> client(socket);
    const QString cacheDir = m_coverCacheDir;

    connect(reply, &QNetworkReply::finished, socket, [client, reply, method, cacheDir, cacheFile] {
        reply->deleteLater();
        if (!client)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            writeHttpError(client, "HTTP/1.1 404 Not Found", "Cover unavailable");
            return;
        }
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (code < 200 || code >= 300) {
            writeHttpError(client, "HTTP/1.1 404 Not Found", "Cover unavailable");
            return;
        }
        const QByteArray data = reply->read(kMaxCoverBytes + 1);
        if (data.isEmpty() || data.size() > kMaxCoverBytes) {
            writeHttpError(client, "HTTP/1.1 502 Bad Gateway", "Invalid cover payload");
            return;
        }
        const QByteArray mime = detectImageContentType(data, reply->rawHeader("Content-Type"));
        if (!cacheDir.isEmpty()) {
            QDir().mkpath(cacheDir);
            const QString tmp = cacheFile + QStringLiteral(".tmp-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
            QFile out(tmp);
            if (out.open(QIODevice::WriteOnly)) {
                if (out.write(data) == data.size()) {
                    out.close();
                    if (!QFileInfo::exists(cacheFile))
                        QFile::rename(tmp, cacheFile);
                    else
                        QFile::remove(tmp);
                } else {
                    out.close();
                    QFile::remove(tmp);
                }
            }
        }
        const QByteArray head = "HTTP/1.1 200 OK\r\nContent-Type: " + mime +
                                "\r\nContent-Length: " + QByteArray::number(data.size()) +
                                "\r\nCache-Control: public, max-age=86400\r\nConnection: close\r\n\r\n";
        client->write(head);
        if (method == "GET")
            client->write(data);
        client->disconnectFromHost();
    });
}

} // namespace nekotune
