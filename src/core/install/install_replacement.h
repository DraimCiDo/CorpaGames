#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>

namespace arachnel::core {

inline QString portableReplacementPath(const QString& targetPath)
{
    const QFileInfo target(QDir::cleanPath(targetPath));
    auto name = target.fileName();
    const QString parent = target.dir().canonicalPath();
    if (parent.isEmpty() || name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        return {};
#ifdef Q_OS_WIN
    name = name.toCaseFolded();
#endif
    const auto key = QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(parent).filePath(QStringLiteral(".corpagames-replacement-") + QString::fromLatin1(key));
}

namespace install_replacement {

inline bool fail(QString* error, const QString& message)
{
    if (error)
        *error = message;
    return false;
}

inline QString recoveryError(const QString& directory)
{
    return QCoreApplication::translate("Core", "Could not recover the previous installation at %1").arg(directory);
}

inline bool writeState(const QDir& directory, const QByteArray& state)
{
    QSaveFile file(directory.filePath(QStringLiteral("state")));
    return file.open(QIODevice::WriteOnly) && file.write(state) == state.size() && file.commit();
}

inline bool removeBackup(const QDir& directory, const QString& name)
{
    const QFileInfo entry(directory.filePath(name));
    if (entry.isSymLink() || entry.isJunction())
        return false;
    return !entry.exists() || (entry.isDir() && QDir(entry.filePath()).removeRecursively());
}

inline bool recover(const QString& targetPath, const QString& recoveryPath, QString* error)
{
    const QFileInfo recovery(recoveryPath);
    if (!recovery.exists() && !recovery.isSymLink() && !recovery.isJunction())
        return true;
    if (!recovery.isDir() || recovery.isSymLink() || recovery.isJunction())
        return fail(error, recoveryError(recoveryPath));

    QDir directory(recoveryPath);
    const QFileInfo previous(directory.filePath(QStringLiteral("previous")));
    const QFileInfo state(directory.filePath(QStringLiteral("state")));
    const QFileInfo target(targetPath);
    if (state.isSymLink() || (state.exists() && !state.isFile())
        || previous.isSymLink() || previous.isJunction() || (previous.exists() && !previous.isDir())
        || target.isSymLink() || target.isJunction() || (target.exists() && !target.isDir()))
        return fail(error, recoveryError(recoveryPath));

    // A crash before publishing the journal can leave only an empty directory.
    if (!state.exists() && target.isDir() && directory.rmdir(recoveryPath))
        return true;
    QFile file(state.filePath());
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, recoveryError(recoveryPath));
    const auto phase = file.read(16);
    file.close();
    if (phase != "pending" && phase != "committed")
        return fail(error, recoveryError(recoveryPath));

    if (phase == "pending" && previous.isDir()) {
        const QString discarded = directory.filePath(QStringLiteral("discarded"));
        if ((target.exists() && !QDir().rename(targetPath, discarded))
            || !QDir().rename(previous.filePath(), targetPath))
            return fail(error, recoveryError(recoveryPath));
    } else if (!target.isDir()) {
        // After commit, the previous directory may have been partly removed.
        return fail(error, recoveryError(recoveryPath));
    }

    // Keep the journal until all backup contents are gone. Cleanup can be interrupted too.
    if (!removeBackup(directory, QStringLiteral("previous"))
        || !removeBackup(directory, QStringLiteral("discarded")) || !QFile::remove(state.filePath())
        || !QDir().rmdir(recoveryPath))
        return fail(error, recoveryError(recoveryPath));
    return true;
}

} // namespace install_replacement

inline bool recoverPortableReplacement(const QString& targetPath, QString* error = nullptr)
{
    const QString recovery = portableReplacementPath(targetPath);
    const QFileInfo info(recovery);
    if (recovery.isEmpty() || (!info.exists() && !info.isSymLink() && !info.isJunction()))
        return true;
    QLockFile lock(recovery + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
        return install_replacement::fail(error, install_replacement::recoveryError(recovery));
    return install_replacement::recover(targetPath, recovery, error);
}

inline bool publishPortableReplacement(const QString& preparedPath, const QString& targetPath, QString* error = nullptr)
{
    using namespace install_replacement;
    const QString recovery = portableReplacementPath(targetPath);
    const auto publishError = QCoreApplication::translate("Core", "Could not replace the game installation");
    if (recovery.isEmpty())
        return fail(error, publishError);
    QLockFile lock(recovery + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
        return fail(error, publishError);
    if (!recover(targetPath, recovery, error))
        return false;

    const QFileInfo target(targetPath);
    if (target.isSymLink() || target.isJunction() || (target.exists() && !target.isDir()))
        return fail(error, publishError);
    if (!target.exists())
        return QDir().rename(preparedPath, targetPath) || fail(error, publishError);

    if (!QDir().mkdir(recovery) || !writeState(QDir(recovery), "pending"))
        return fail(error, publishError);
    const QString previous = QDir(recovery).filePath(QStringLiteral("previous"));
    if (!QDir().rename(targetPath, previous)) {
        recover(targetPath, recovery, nullptr);
        return fail(error, QCoreApplication::translate("Core", "Close the game before updating it"));
    }
    if (!QDir().rename(preparedPath, targetPath) || !writeState(QDir(recovery), "committed")) {
        if (!recover(targetPath, recovery, error))
            return false;
        return fail(error, publishError);
    }

    // The committed marker allows startup to finish cleanup if it is interrupted.
    recover(targetPath, recovery, nullptr);
    return true;
}

} // namespace arachnel::core
