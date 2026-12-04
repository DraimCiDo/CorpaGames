#pragma once

#include "job_model.h"

#include <QFileInfo>

namespace arachnel::core {

inline QString downloadInstallArtifact(const JobEntry& job)
{
    if (!job.httpUrls.isEmpty() && job.artifactPath.isEmpty())
        return {};
    const QString& path = job.artifactPath.isEmpty() ? job.savePath : job.artifactPath;
    if (path.isEmpty())
        return {};
    const QFileInfo info(path);
    if (!info.isReadable() || !(info.isDir() || (info.isFile() && info.size() > 0)))
        return {};
    return path;
}

inline bool recoverInterruptedInstall(JobEntry& job, const QString& completedAt)
{
    if (job.pluginDownload || job.status != QStringLiteral("installing")
        || (job.artifactPath.isEmpty() && job.transferCompletedAt.isEmpty()))
        return false;
    job.status = QStringLiteral("failed");
    job.detail = QStringLiteral("Install failed: interrupted");
    job.completedAt = completedAt;
    return true;
}

}
