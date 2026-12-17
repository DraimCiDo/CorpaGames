#include "cloud_save_restore.h"

#include "cloud_save_profile.h"
#include "cloud_save_snapshot.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QSet>
#include <QUuid>
#include <algorithm>

namespace arachnel::core {
namespace {

const QString markerName = QStringLiteral("state");
const QString candidateName = QStringLiteral("candidate");
const QString previousName = QStringLiteral("previous");
constexpr qint64 maxLocalBytes = 128 * 1024 * 1024;
constexpr int maxLocalEntries = 8192;

bool permitted(const QString& path, const QStringList& patterns)
{
    return std::any_of(patterns.cbegin(), patterns.cend(), [&path](const QString& pattern) {
        return QRegularExpression(QRegularExpression::wildcardToRegularExpression(pattern)).match(path).hasMatch();
    });
}

bool exists(const QString& path)
{
    const QFileInfo entry(path);
    return entry.exists() || entry.isSymLink() || entry.isJunction();
}

bool plainDirectory(const QString& path)
{
    return cloudSavePlainEntry(path) && QFileInfo(path).isDir();
}

bool prepareSaveParent(const QString& target, bool create, const std::atomic_bool* cancelled = nullptr)
{
    if (!QDir::isAbsolutePath(target) || QDir::cleanPath(target) != target
        || !portableSavePath(QFileInfo(target).fileName()))
        return false;
    QString parent = QFileInfo(target).absolutePath();
    QStringList missing;
    while (!exists(parent)) {
        const QFileInfo entry(parent);
        if (!portableSavePath(entry.fileName()) || entry.fileName().contains(u'/'))
            return false;
        missing.prepend(parent);
        const auto next = entry.absolutePath();
        if (next == parent)
            return false;
        parent = next;
    }
    if (!plainDirectory(parent) || QFileInfo(parent).canonicalFilePath() != parent)
        return false;
    if (!create)
        return true;
    for (const auto& path : missing) {
        if (cancelled && cancelled->load())
            return false;
        if (!exists(path) && (!QDir().mkdir(path)
            || !QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)))
            return false;
        if (!plainDirectory(path) || QFileInfo(path).canonicalFilePath() != path)
            return false;
    }
    return true;
}

class PathSet {
public:
    bool add(const QString& path, bool directory)
    {
        if (!portableSavePath(path))
            return false;
        for (auto split = path.indexOf(u'/'); split >= 0; split = path.indexOf(u'/', split + 1)) {
            if (!addEntry(path.left(split), true))
                return false;
        }
        return addEntry(path, directory);
    }

private:
    bool addEntry(const QString& path, bool directory)
    {
        const auto key = path.toUpper();
        const auto found = entries.constFind(key);
        if (found != entries.cend())
            return directory && found->second && found->first == path;
        entries.insert(key, {path, directory});
        return true;
    }

    QMap<QString, QPair<QString, bool>> entries;
};

QString workPath(const QString& target)
{
    const QFileInfo entry(target);
    const auto parent = entry.dir().canonicalPath();
    if (!QDir::isAbsolutePath(target) || parent.isEmpty() || !plainDirectory(parent)
        || target != QDir(parent).filePath(entry.fileName()) || !portableSavePath(entry.fileName()))
        return {};
    auto identity = entry.fileName();
#ifdef Q_OS_WIN
    identity = identity.toUpper();
#endif
    const auto suffix = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QDir(parent).filePath(QStringLiteral(".corpagames-save-restore-") + QString::fromLatin1(suffix));
}

bool discardWork(const QDir& work)
{
    const auto candidate = work.filePath(candidateName);
    const auto marker = work.filePath(markerName);
    // The original directory is never erased as part of staging cleanup.
    if (exists(work.filePath(previousName)) || (exists(candidate) && !plainDirectory(candidate))
        || (exists(marker) && !cloudSavePlainEntry(marker)))
        return false;
    return (!exists(candidate) || QDir(candidate).removeRecursively())
        && (!exists(marker) || QFile::remove(marker)) && QDir().rmdir(work.absolutePath());
}

bool finishBackup(const QDir& work)
{
    const auto name = QStringLiteral(".corpagames-save-backup-")
        + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-"))
        + QUuid::createUuid().toString(QUuid::WithoutBraces);
    return QDir().rename(work.absolutePath(), QFileInfo(work.absolutePath()).dir().filePath(name));
}

bool recover(const QString& target, const QDir& work)
{
    if (!exists(work.absolutePath()))
        return true;
    if (!plainDirectory(work.absolutePath()))
        return false;
    const auto original = work.filePath(previousName);
    const auto candidate = work.filePath(candidateName);
    const auto marker = work.filePath(markerName);
    if ((exists(original) && !plainDirectory(original)) || (exists(candidate) && !plainDirectory(candidate))
        || (exists(target) && !plainDirectory(target)))
        return false;
    if (!exists(marker))
        return QDir().rmdir(work.absolutePath());
    QFile state(marker);
    if (!cloudSavePlainEntry(marker) || !state.open(QIODevice::ReadOnly)
        || state.read(64) != QByteArrayLiteral("CorpaGames save restore 1\n"))
        return false;
    state.close();
    if (exists(original)) {
        if (exists(target))
            return !exists(candidate) && finishBackup(work);
        if (!QDir().rename(original, target))
            return false;
    }
    return discardWork(work);
}

using LocalTree = QMap<QString, QByteArray>;

std::optional<LocalTree> examineTree(const QString& source, const QString& destination,
                                      const QStringList& patterns, PathSet& preservedPaths)
{
    LocalTree manifest;
    if (!exists(source))
        return manifest;
    if (!plainDirectory(source))
        return std::nullopt;
    const QDir root(source);
    QDirIterator entries(source, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
    qint64 total = 0;
    while (entries.hasNext()) {
        const auto absolute = entries.next();
        const auto relative = root.relativeFilePath(absolute);
        const auto info = entries.fileInfo();
        if (manifest.size() >= maxLocalEntries || !cloudSavePlainEntry(absolute)
            || !portableSavePath(relative) || (!info.isDir() && !info.isFile()))
            return std::nullopt;
        const bool preserve = info.isDir() || !permitted(relative, patterns);
        const auto target = destination.isEmpty() || !preserve ? QString() : QDir(destination).filePath(relative);
        if (preserve && !preservedPaths.add(relative, info.isDir()))
            return std::nullopt;
        if (info.isDir()) {
            if (!target.isEmpty() && !QDir().mkpath(target))
                return std::nullopt;
            manifest.insert(relative, {});
            continue;
        }
        QFile input;
        if (!openCloudSaveFile(input, absolute))
            return std::nullopt;
        QSaveFile output(target);
        if (!target.isEmpty() && (!QDir().mkpath(QFileInfo(target).path()) || !output.open(QIODevice::WriteOnly)))
            return std::nullopt;
        const auto expected = input.size();
        if (expected < 0 || expected > maxLocalBytes - total)
            return std::nullopt;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 read = 0;
        while (!input.atEnd()) {
            const auto part = input.read(64 * 1024);
            read += part.size();
            if (part.isEmpty() || read > expected || (!target.isEmpty() && output.write(part) != part.size()))
                return std::nullopt;
            hash.addData(part);
        }
        if (input.error() != QFileDevice::NoError || read != expected
            || (!target.isEmpty() && (!output.setPermissions(info.permissions()) || !output.commit())))
            return std::nullopt;
        total += read;
        manifest.insert(relative, hash.result());
    }
    return manifest;
}

} // namespace

std::optional<CloudSaveFiles> verifyCloudSave(const QJsonArray& manifest, const QByteArray& bytes,
                                             const QStringList& patterns)
{
    if (manifest.isEmpty() || manifest.size() > 256 || bytes.size() > cloudSaveMaxBytes)
        return std::nullopt;
    CloudSaveFiles result;
    PathSet paths;
    qsizetype offset = 0;
    for (const auto& entry : manifest) {
        const auto file = entry.toObject();
        const auto path = file.value(QStringLiteral("path")).toString();
        const auto size = file.value(QStringLiteral("size")).toInteger(-1);
        if (size < 0 || size > bytes.size() - offset || !paths.add(path, false) || !permitted(path, patterns))
            return std::nullopt;
        const auto data = bytes.mid(offset, size);
        if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()
            != file.value(QStringLiteral("sha256")).toString().toLatin1())
            return std::nullopt;
        result.insert(path, data);
        offset += size;
    }
    if (offset != bytes.size())
        return std::nullopt;
    return result;
}

bool recoverCloudSaveDirectory(const QString& target)
{
    if (!prepareSaveParent(target, false))
        return false;
    if (!QFileInfo(QFileInfo(target).absolutePath()).exists())
        return true;
    const auto path = workPath(target);
    if (path.isEmpty())
        return false;
    if (!exists(path))
        return true;
    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    return lock.tryLock(0) && recover(target, QDir(path));
}

QString restoreCloudSaveDirectory(const QString& target, const CloudSaveFiles& files, const QStringList& patterns,
                                  const std::atomic_bool* cancelled)
{
    if (files.isEmpty())
        return QStringLiteral("restore_failed");
    PathSet paths;
    for (auto file = files.cbegin(); file != files.cend(); ++file) {
        if (!paths.add(file.key(), false) || !permitted(file.key(), patterns))
            return QStringLiteral("invalid_cloud_save");
    }

    if (cancelled && cancelled->load())
        return QStringLiteral("cancelled");
    if (!prepareSaveParent(target, true, cancelled))
        return cancelled && cancelled->load() ? QStringLiteral("cancelled") : QStringLiteral("restore_failed");
    const auto path = workPath(target);
    if (path.isEmpty())
        return QStringLiteral("restore_failed");

    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    const QDir work(path);
    if (!lock.tryLock(0) || !recover(target, work) || (exists(target) && !plainDirectory(target))
        || !QDir().mkdir(path))
        return QStringLiteral("restore_failed");

    const auto fail = [&work](const QString& status = QStringLiteral("restore_failed")) {
        discardWork(work);
        return status;
    };
    if (!QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return fail();
    QSaveFile state(work.filePath(markerName));
    const auto journal = QByteArrayLiteral("CorpaGames save restore 1\n");
    if (!state.open(QIODevice::WriteOnly) || state.write(journal) != journal.size() || !state.commit())
        return fail();
    const auto candidate = work.filePath(candidateName);
    if (!QDir().mkdir(candidate)
        || !QFile::setPermissions(candidate, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner))
        return fail();
    PathSet localPaths;
    const auto before = examineTree(target, candidate, patterns, localPaths);
    if (!before)
        return fail();
    for (auto file = files.cbegin(); file != files.cend(); ++file) {
        if (!localPaths.add(file.key(), false))
            return fail();
        const auto destination = QDir(candidate).filePath(file.key());
        QSaveFile output(destination);
        if (!QDir().mkpath(QFileInfo(destination).path()) || !output.open(QIODevice::WriteOnly)
            || output.write(file.value()) != file.value().size() || !output.commit())
            return fail();
    }

    PathSet checkedPaths;
    if (workPath(target) != path || !plainDirectory(path) || examineTree(target, {}, patterns, checkedPaths) != before)
        return fail();
    if (cancelled && cancelled->load())
        return fail(QStringLiteral("cancelled"));
    const auto previous = work.filePath(previousName);
    const bool hadOriginal = exists(target);
    if (hadOriginal && !QDir().rename(target, previous))
        return fail();
    if (!QDir().rename(candidate, target)) {
        if (!recover(target, work))
            return QStringLiteral("recovery_pending");
        return QStringLiteral("restore_failed");
    }
    if (!recover(target, work))
        return QStringLiteral("recovery_pending");
    return hadOriginal ? QStringLiteral("restored_backup") : QStringLiteral("restored");
}

QString migrateInstallationSaveDirectory(const QString& source, const QString& target,
                                        const QStringList& sourcePatterns, const QStringList& targetPatterns,
                                        const QString& backupRoot, bool backupOnly)
{
    const QFileInfo original(source);
    if (!original.exists() && !original.isSymLink() && !original.isJunction())
        return QStringLiteral("empty");
    const auto snapshot = captureCloudSave(source, sourcePatterns);
    if (snapshot.status == QLatin1String("empty"))
        return snapshot.status;
    if (snapshot.status != QLatin1String("ready"))
        return QStringLiteral("unavailable");
    if (!backupOnly && exists(target) && !plainDirectory(target))
        return QStringLiteral("unavailable");
    if (!backupOnly && captureCloudSave(target, targetPatterns).files == snapshot.files)
        return QStringLiteral("unchanged");
    QByteArray bytes;
    QJsonArray manifest;
    for (const auto& value : snapshot.files) {
        auto file = value.toObject();
        bytes += QByteArray::fromBase64(file.take(QStringLiteral("data")).toString().toLatin1());
        manifest.append(file);
    }
    const auto files = verifyCloudSave(manifest, bytes, targetPatterns);
    const auto parent = backupRoot.isEmpty() ? QFileInfo(target).absolutePath() : backupRoot;
    if (!files || !QDir::isAbsolutePath(target) || !QDir::isAbsolutePath(parent) || !plainDirectory(parent))
        return QStringLiteral("unavailable");
    QTemporaryDir backup(parent + QStringLiteral("/.corpagames-update-saves-XXXXXX"));
    if (!backup.isValid())
        return QStringLiteral("unavailable");
    for (auto file = files->cbegin(); file != files->cend(); ++file) {
        const auto path = QDir(backup.path()).filePath(QStringLiteral("previous/") + file.key());
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return QStringLiteral("unavailable");
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(file.value()) != file.value().size() || !output.commit())
            return QStringLiteral("unavailable");
    }
    QSaveFile metadata(QDir(backup.path()).filePath(QStringLiteral("snapshot.json")));
    const auto record = QJsonDocument(QJsonObject{{QStringLiteral("target"), target},
        {QStringLiteral("createdAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}}).toJson();
    if (!metadata.open(QIODevice::WriteOnly) || metadata.write(record) != record.size() || !metadata.commit())
        return QStringLiteral("unavailable");
    if (backupOnly) {
        backup.setAutoRemove(false);
        return QStringLiteral("backed_up");
    }
    const auto result = restoreCloudSaveDirectory(target, *files, targetPatterns);
    if (result == QLatin1String("restored") || result == QLatin1String("restored_backup"))
        backup.setAutoRemove(false);
    return result;
}

} // namespace arachnel::core
