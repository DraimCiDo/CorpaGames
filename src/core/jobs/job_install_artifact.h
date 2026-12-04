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

inline bool recoverInterruptedInstall(JobEntry& job, const QString& completedAt,
                                      const QString& installedReceipt = {})
{
    if (job.pluginDownload)
        return false;
    const auto interrupted = QStringLiteral("Install failed: interrupted");
    const bool installing = job.status == QStringLiteral("installing");
    const bool interruptedEarlier = job.status == QStringLiteral("failed") && job.detail == interrupted;
    if ((installing || interruptedEarlier) && job.parentEntryId.isEmpty() && !installedReceipt.isEmpty()
        && job.portableReplacementReceipt == installedReceipt) {
        job.status = QStringLiteral("completed");
        job.progress = 100;
        job.detail = QStringLiteral("Installed");
        job.completedAt = completedAt;
        return true;
    }
    if (!installing
        || (job.artifactPath.isEmpty() && job.transferCompletedAt.isEmpty() && job.portableReplacementReceipt.isEmpty()))
        return false;
    job.status = QStringLiteral("failed");
    job.detail = interrupted;
    job.completedAt = completedAt;
    return true;
}

}
