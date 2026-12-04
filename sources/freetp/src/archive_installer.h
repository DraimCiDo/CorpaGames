#pragma once

#include "windows_runner.h"

#include <QString>

namespace freetp {

QString installCatalogPatch(const QString& downloadPath, const QString& targetPath,
                            const QString& offerUrl, const QString& receipt, QString* errorOut);

QString findGameExecutable(const QString& rootDir);

QString findDownloadContentRoot(const QString& downloadPath);

QString installFromArchiveOrPortable(const QString& downloadPath, const QString& targetPath,
                                     QString* errorOut, const arachnel::core::WindowsRunEnv& env = {},
                                     const QString& replacementReceipt = {}, const QString& innoTarget = {});

/** Move game files from a misplaced Inno destination (e.g. Steam\\common) into targetPath. */
bool relocateInstalledContent(const QString& sourceRoot, const QString& targetPath,
                              QString* errorOut);

bool installAddonOverlay(const QString& downloadPath, const QString& gameInstallPath,
                         QString* errorOut);

bool runInstallProcess(const QString& program, const QStringList& arguments, int timeoutMs,
                       QString* errorOut, const QString& workingDirectory = {},
                       const arachnel::core::WindowsRunEnv& env = {});

} // namespace freetp
