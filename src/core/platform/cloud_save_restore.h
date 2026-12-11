#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <atomic>
#include <optional>

namespace arachnel::core {

using CloudSaveFiles = QMap<QString, QByteArray>;
inline constexpr qsizetype cloudSaveMaxBytes = 8 * 1024 * 1024;

std::optional<CloudSaveFiles> verifyCloudSave(const QJsonArray& manifest, const QByteArray& bytes,
                                             const QStringList& patterns);
QString restoreCloudSaveDirectory(const QString& target, const CloudSaveFiles& files, const QStringList& patterns,
                                  const std::atomic_bool* cancelled = nullptr);
bool recoverCloudSaveDirectory(const QString& target);
QString migrateInstallationSaveDirectory(const QString& source, const QString& target,
                                        const QStringList& sourcePatterns, const QStringList& targetPatterns,
                                        const QString& backupRoot = {}, bool backupOnly = false);

} // namespace arachnel::core
