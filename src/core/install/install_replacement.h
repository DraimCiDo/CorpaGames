#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>

#include <optional>

namespace arachnel::core {

inline constexpr QLatin1StringView portableUpdateCapability("portable_update_receipt");

inline QString portableUpdateMode(const QString& receipt)
{
    return QStringLiteral("portable-update:") + receipt;
}

inline QString portableUpdateReceipt(const QString& mode)
{
    constexpr QLatin1StringView prefix("portable-update:");
    return mode.startsWith(prefix) ? mode.sliced(prefix.size()) : QString();
}

inline QString externalReplacementPath(const QString& targetPath, const QString& receipt)
{
    if (receipt.size() != 32 || QString::fromLatin1(QByteArray::fromHex(receipt.toLatin1()).toHex()) != receipt)
        return {};
    return QFileInfo(targetPath).absoluteDir().filePath(QStringLiteral("CorpaGames-") + receipt);
}

inline QString previousInstallationBackupPath(const QString& targetPath, const QString& receipt)
{
    const auto alternate = externalReplacementPath(targetPath, receipt);
    return alternate.isEmpty() ? QString() : QFileInfo(alternate).dir().filePath(QStringLiteral(".corpagames-previous-") + receipt);
}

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

inline bool recover(const QString& targetPath, const QString& recoveryPath, QString* error,
                    const std::optional<QByteArray>& libraryReceipt = std::nullopt,
                    const QByteArray& expectedReceipt = {})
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
    const QFileInfo preserve(directory.filePath(QStringLiteral("preserve")));
    if (preserve.isSymLink() || preserve.isJunction() || (preserve.exists() && !preserve.isFile())
        || state.isSymLink() || (state.exists() && !state.isFile())
        || previous.isSymLink() || previous.isJunction() || (previous.exists() && !previous.isDir())
        || target.isSymLink() || target.isJunction() || (target.exists() && !target.isDir()))
        return fail(error, recoveryError(recoveryPath));

    // A crash before publishing the journal can leave only an empty directory.
    if (!state.exists() && target.isDir() && directory.rmdir(recoveryPath))
        return true;
    QFile file(state.filePath());
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, recoveryError(recoveryPath));
    const auto phase = file.read(128);
    file.close();
    QByteArray backupReceipt;
    if (preserve.exists()) {
        QFile marker(preserve.filePath());
        if (!marker.open(QIODevice::ReadOnly))
            return fail(error, recoveryError(recoveryPath));
        const auto record = marker.read(33);
        backupReceipt = record.first(32);
        if (record.size() != 33 || record.last(1) != "\n"
            || previousInstallationBackupPath(targetPath, QString::fromLatin1(backupReceipt)).isEmpty())
            return fail(error, recoveryError(recoveryPath));
    }
    const QByteArray publishedPrefix("published:");
    if (!expectedReceipt.isEmpty() && phase != publishedPrefix + expectedReceipt)
        return true;
    bool committed = phase == "committed";
    if (phase.startsWith(publishedPrefix) && phase.size() == publishedPrefix.size() + 32) {
        if (!libraryReceipt)
            return fail(error, recoveryError(recoveryPath));
        if (!backupReceipt.isEmpty() && phase.sliced(publishedPrefix.size()) != backupReceipt)
            return fail(error, recoveryError(recoveryPath));
        committed = phase.sliced(publishedPrefix.size()) == *libraryReceipt;
        if (committed && target.isDir() && !writeState(directory, "committed"))
            return fail(error, recoveryError(recoveryPath));
    } else if (phase != "pending" && !committed) {
        return fail(error, recoveryError(recoveryPath));
    }

    if (!committed && previous.isDir()) {
        const QString discarded = directory.filePath(QStringLiteral("discarded"));
        if ((target.exists() && !QDir().rename(targetPath, discarded))
            || !QDir().rename(previous.filePath(), targetPath))
            return fail(error, recoveryError(recoveryPath));
    } else if (!target.isDir()) {
        // After commit, the previous directory may have been partly removed.
        return fail(error, recoveryError(recoveryPath));
    }

    if (committed && !backupReceipt.isEmpty()) {
        const auto backup = previousInstallationBackupPath(targetPath, QString::fromLatin1(backupReceipt));
        if (!previous.isDir() || QFileInfo::exists(backup) || QFileInfo(backup).isSymLink()
            || QFileInfo(backup).isJunction() || !QDir().rename(recoveryPath, backup))
            return fail(error, recoveryError(recoveryPath));
        return true;
    }

    // Keep the journal until all backup contents are gone. Cleanup can be interrupted too.
    if (!removeBackup(directory, QStringLiteral("previous"))
        || !removeBackup(directory, QStringLiteral("discarded"))
        || (preserve.exists() && !QFile::remove(preserve.filePath())) || !QFile::remove(state.filePath())
        || !QDir().rmdir(recoveryPath))
        return fail(error, recoveryError(recoveryPath));
    return true;
}

} // namespace install_replacement

inline bool recoverPortableReplacement(const QString& targetPath, QString* error = nullptr,
                                       const QString& libraryReceipt = {}, const QString& expectedReceipt = {})
{
    const QString recovery = portableReplacementPath(targetPath);
    const QFileInfo info(recovery);
    if (recovery.isEmpty() || (!info.exists() && !info.isSymLink() && !info.isJunction()))
        return true;
    QLockFile lock(recovery + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
        return install_replacement::fail(error, install_replacement::recoveryError(recovery));
    return install_replacement::recover(targetPath, recovery, error, libraryReceipt.toLatin1(),
                                        expectedReceipt.toLatin1());
}

inline std::optional<bool> publishedPortableReplacement(const QString& targetPath, const QString& receipt)
{
    if (receipt.isEmpty())
        return false;
    const QFileInfo recovery(portableReplacementPath(targetPath));
    if (!recovery.exists() && !recovery.isSymLink() && !recovery.isJunction())
        return false;
    if (!recovery.isDir() || recovery.isSymLink() || recovery.isJunction())
        return std::nullopt;
    const QFileInfo state(QDir(recovery.filePath()).filePath(QStringLiteral("state")));
    QFile file(state.filePath());
    if (!state.isFile() || state.isSymLink() || !file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray phase = file.read(128);
    if (phase == "published:" + receipt.toLatin1())
        return true;
    if (phase == "committed")
        return false;
    return std::nullopt;
}

inline bool preservePortableReplacementBackup(const QString& targetPath, const QString& receipt,
                                               QString* error = nullptr)
{
    const auto recovery = portableReplacementPath(targetPath);
    if (recovery.isEmpty() || previousInstallationBackupPath(targetPath, receipt).isEmpty())
        return install_replacement::fail(error, install_replacement::recoveryError(recovery));
    QLockFile lock(recovery + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0) || !publishedPortableReplacement(targetPath, receipt).value_or(false))
        return install_replacement::fail(error, install_replacement::recoveryError(recovery));
    const QFileInfo previous(QDir(recovery).filePath(QStringLiteral("previous")));
    const QFileInfo marker(QDir(recovery).filePath(QStringLiteral("preserve")));
    if (!previous.isDir() || previous.isSymLink() || previous.isJunction()
        || marker.isSymLink() || marker.isJunction() || (marker.exists() && !marker.isFile()))
        return install_replacement::fail(error, install_replacement::recoveryError(recovery));
    QSaveFile file(marker.filePath());
    const auto data = receipt.toLatin1() + '\n' + QFileInfo(targetPath).absoluteFilePath().toUtf8();
    return (file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit())
        || install_replacement::fail(error, install_replacement::recoveryError(recovery));
}

inline bool publishPortableReplacement(const QString& preparedPath, const QString& targetPath,
                                       QString* error = nullptr, const QString& receipt = {})
{
    using namespace install_replacement;
    const QString recovery = portableReplacementPath(targetPath);
    const auto publishError = QCoreApplication::translate("Core", "Could not replace the game installation");
    if (recovery.isEmpty() || (!receipt.isEmpty() && receipt.size() != 32))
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
    const QByteArray phase = receipt.isEmpty() ? QByteArray("committed") : "published:" + receipt.toLatin1();
    if (!QDir().rename(preparedPath, targetPath) || !writeState(QDir(recovery), phase)) {
        if (!recover(targetPath, recovery, error))
            return false;
        return fail(error, publishError);
    }

    // Managed updates keep the previous version until the library has been saved.
    if (receipt.isEmpty())
        recover(targetPath, recovery, nullptr);
    return true;
}

} // namespace arachnel::core
