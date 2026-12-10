#pragma once

#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <memory>

class QNetworkReply;
class QTcpSocket;

namespace nekotune {

class NavidromeProxy final : public QObject {
    Q_OBJECT
  public:
    using UpstreamLookup = std::function<Result<QPair<NavidromeServer, QString>>(const QString &serverId)>;

    explicit NavidromeProxy(UpstreamLookup lookup, QString coverCacheDir, QObject *parent = nullptr);
    ~NavidromeProxy() override;

    bool start();
    void close();
    quint16 port() const { return m_server.serverPort(); }

    Result<QUrl> leaseStream(const QString &serverId, const QString &songId);
    void releaseStream(const QUrl &url);
    QString resolveCoverUrl(const QString &logicalUri);

  private:
    struct StreamLease;

    void accept();
    void route(QTcpSocket *socket, const QByteArray &method, const QString &path, const QByteArray &range);
    void serveStream(QTcpSocket *socket, const QByteArray &method, const QString &token, const QByteArray &range);
    void serveCover(QTcpSocket *socket, const QByteArray &method, const QString &serverId, const QString &coverArtId);
    void upstream(const QUrl &url, const QByteArray &method, const QByteArray &range, QObject *owner, int redirects,
                  std::function<void(QNetworkReply *, const QString &)> ready);

    UpstreamLookup m_lookup;
    QString m_coverCacheDir;
    QTcpServer m_server;
    QNetworkAccessManager m_network;
    QHash<QString, std::shared_ptr<StreamLease>> m_streams;
    QTimer m_cleanup;
};

} // namespace nekotune
