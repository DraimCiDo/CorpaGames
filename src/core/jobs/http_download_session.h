#pragma once

#include <QObject>
#include <QStringList>

namespace arachnel::core {

class HttpDownloadSession : public QObject
{
    Q_OBJECT

public:
    explicit HttpDownloadSession(QObject* parent = nullptr);
    ~HttpDownloadSession() override;

    bool addJob(const QString& jobId, const QString& url, const QString& referer,
                const QString& saveDirectory);
    bool addBundle(const QString& jobId, const QStringList& urls, const QString& referer,
                   const QString& saveDirectory);
    static QStringList bundleUrls(const QString& selected, const QStringList& candidates);
    bool pause(const QString& jobId);
    void cancel(const QString& jobId, const QString& saveDirectory = {}, const QStringList& urls = {});
    bool hasPartial(const QString& jobId, const QString& url, const QString& saveDirectory,
                    const QStringList& urls = {}) const;
    void shutdown();

signals:
    void httpProgress(const QString& jobId, int progress, qint64 downloaded, qint64 total);
    void httpFinished(const QString& jobId, const QString& filePath);
    void httpFailed(const QString& jobId, const QString& error);

private:
    bool start(const QString& jobId, const QString& url, const QString& referer,
               const QString& saveDirectory, bool allowResume, const QString& fileName = {});
    void advanceBundle(const QString& jobId, qint64 verifiedBytes = 0);
    bool stop(const QString& jobId, bool discard);
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace arachnel::core
