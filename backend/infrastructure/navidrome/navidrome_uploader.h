#pragma once

#include "domain/navidrome/navidrome_types.h"
#include "domain/result.h"
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <functional>
#include <memory>

namespace nekotune {

class NavidromeUploader final : public QObject {
    Q_OBJECT
  public:
    explicit NavidromeUploader(QObject *parent = nullptr);
    ~NavidromeUploader() override;

    void testUpload(const NavidromeUploadConfig &config, const QString &password,
                    std::function<void(Result<NavidromeUploadTestInfo>)> done);

    void uploadFiles(const QString &taskId, const NavidromeUploadConfig &config, const QString &password,
                     const QVector<NavidromeUploadFile> &files,
                     std::function<void(int completed, int total, const QString &currentItem)> progress,
                     std::function<void(Result<NavidromeUploadResult>)> done);

    void cancel(const QString &taskId);
    void shutdown();

  private:
    struct UploadJob;

    void startLocalDirUpload(const std::shared_ptr<UploadJob> &job);
    void startSshUpload(const std::shared_ptr<UploadJob> &job);
    void startRsyncProcess(const std::shared_ptr<UploadJob> &job);
    void startWebDavUpload(const std::shared_ptr<UploadJob> &job);

    void testSshUpload(const NavidromeUploadConfig &config,
                       std::function<void(Result<NavidromeUploadTestInfo>)> done);
    void testLocalDirUpload(const NavidromeUploadConfig &config,
                            std::function<void(Result<NavidromeUploadTestInfo>)> done);
    void testWebDavUpload(const NavidromeUploadConfig &config, const QString &password,
                          std::function<void(Result<NavidromeUploadTestInfo>)> done);

    void finishJob(const std::shared_ptr<UploadJob> &job, Result<NavidromeUploadResult> result);

    QNetworkAccessManager m_network;
    QHash<QString, std::shared_ptr<UploadJob>> m_jobs;
    bool m_shuttingDown = false;
};

} // namespace nekotune
