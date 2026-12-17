#pragma once

#include "install_analysis.h"

#include <QString>
#include <QStringList>

namespace arachnel::core {

enum class ArchiveVolumeKind { Single, Numbered, LegacyRar };

struct ArchiveVolume {
    ArchiveVolumeKind kind = ArchiveVolumeKind::Single;
    QString prefix;
    QString suffix;
    int number = 0;
    qsizetype width = 0;

    QString family() const;
    QString nameFor(int index) const;
};

ArchiveVolume archiveVolume(const QString& fileName);
QString firstArchiveVolumeName(const QString& fileName);

bool isExcludedGameExecutable(const QString& fileName);
QString findGameExecutableInTree(const QString& rootDir, const QString& gameTitle = {});
QString findSetupExecutableInTree(const QString& rootDir);
bool isInnoSetupExecutable(const QString& setupPath);
QString findDownloadContentRoot(const QString& downloadPath);

InstallAnalysis analyzeDownloadPath(const QString& downloadPath);
InstallAnalysis analyzeTorrentFileNames(const QStringList& fileNames);

} // namespace arachnel::core
