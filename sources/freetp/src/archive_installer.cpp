#include "archive_installer.h"

#include "catalog_patch.h"
#include "file_utils.h"
#include "install_heuristics.h"
#include "install_replacement.h"
#include "installer_runner.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QSet>

#include <algorithm>
#include <limits>
#include <utility>

namespace freetp {

namespace {

bool runProcess(QProcess& process, int timeoutMs, QString* errorOut)
{
    process.start();
    if (!process.waitForStarted(15000)) {
        if (errorOut)
            *errorOut = QStringLiteral("Не удалось запустить: %1").arg(process.program());
        return false;
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        if (errorOut)
            *errorOut = QStringLiteral("Таймаут: %1").arg(process.program());
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (errorOut) {
            const QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
            *errorOut = stderrText.isEmpty()
                            ? QStringLiteral("%1 завершился с кодом %2")
                                  .arg(process.program())
                                  .arg(process.exitCode())
                            : stderrText;
        }
        return false;
    }
    return true;
}

QString find7zExecutable()
{
    for (const auto* name : {"7zz", "7z", "7za"}) {
        const QString path = QStandardPaths::findExecutable(QString::fromLatin1(name));
        if (!path.isEmpty())
            return path;
    }
#if defined(Q_OS_WIN)
    const QString bundled = QStringLiteral("C:/Program Files/7-Zip/7z.exe");
    if (QFileInfo(bundled).isExecutable())
        return bundled;
#endif
    return {};
}

struct ArchiveMember {
    QFileInfo file;
    arachnel::core::ArchiveVolume volume;
};

bool checkArchiveVolumes(QList<ArchiveMember>& members, QString* errorOut)
{
    std::sort(members.begin(), members.end(), [](const auto& a, const auto& b) {
        return a.volume.number < b.volume.number;
    });
    const auto& first = members.front().volume;
    for (qsizetype i = 0; i < members.size(); ++i) {
        const auto& member = members.at(i);
        const int expected = static_cast<int>(i + 1);
        const QString expectedName = first.nameFor(expected);
        if (member.volume.number > expected) {
            if (errorOut)
                *errorOut = expected == 1
                    ? QCoreApplication::translate("Core", "Missing first archive volume: %1").arg(expectedName)
                    : QCoreApplication::translate("Core", "Missing archive volume: %1").arg(expectedName);
            return false;
        }
        if (member.volume.number != expected || member.file.fileName().compare(expectedName, Qt::CaseInsensitive) != 0
            || member.file.isSymbolicLink() || !member.file.isFile() || member.file.size() <= 0) {
            if (errorOut)
                *errorOut = QCoreApplication::translate("Core", "Invalid archive volume: %1").arg(member.file.fileName());
            return false;
        }
    }
    return true;
}

QList<QList<ArchiveMember>> collectArchiveVolumes(const QFileInfo& download)
{
    QMap<QPair<QString, QString>, QList<ArchiveMember>> groups;
    const auto collect = [&groups](const QFileInfo& info, const QString& selectedFamily) {
        auto volume = arachnel::core::archiveVolume(info.fileName());
        if (volume.prefix.isEmpty())
            return;
        const QString family = volume.family();
        if (selectedFamily.isEmpty() || selectedFamily == family)
            groups[{info.absolutePath(), family}].append({info, std::move(volume)});
    };
    if (download.isFile()) {
        const auto selected = arachnel::core::archiveVolume(download.fileName());
        if (selected.prefix.isEmpty())
            return {};
        const QString family = selected.family();
        for (const auto& file : download.dir().entryInfoList(QDir::Files | QDir::Hidden))
            collect(file, family);
    } else {
        QDirIterator files(download.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            collect(files.fileInfo(), {});
        }
    }
    return groups.values();
}

bool testArchive(const QString& sevenZip, const QString& archive, QString* errorOut)
{
    if (sevenZip.isEmpty()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Install 7-Zip to verify archive: %1").arg(archive);
        return false;
    }
    QProcess process;
    process.setProgram(sevenZip);
    process.setArguments({QStringLiteral("t"), QStringLiteral("--"), archive});
    QString detail;
    if (runProcess(process, 3600000, &detail))
        return true;
    if (errorOut)
        *errorOut = QCoreApplication::translate("Core", "Archive verification failed: %1\n%2")
            .arg(QFileInfo(archive).fileName(), detail);
    return false;
}

bool extractWith7z(const QString& sevenZip, const QString& archive, const QString& destDir,
                   QString* errorOut)
{
    QDir().mkpath(destDir);
    QProcess process;
    process.setProgram(sevenZip);
    process.setArguments({QStringLiteral("x"), QStringLiteral("-y"),
                          QStringLiteral("-o") + destDir, QStringLiteral("--"), archive});
    return runProcess(process, 3600000, errorOut);
}

bool extractZipWithTar(const QString& archive, const QString& destDir, QString* errorOut)
{
    QDir().mkpath(destDir);
    QProcess process;
    process.setProgram(QStringLiteral("tar"));
    process.setArguments({QStringLiteral("-xf"), archive, QStringLiteral("-C"), destDir});
    return runProcess(process, 3600000, errorOut);
}

bool isExcludedExecutable(const QString& fileName)
{
    static const QSet<QString> excluded = {
        QStringLiteral("unins000.exe"), QStringLiteral("uninstall.exe"),
        QStringLiteral("unitycrashhandler64.exe"), QStringLiteral("easyanticheat"),
        QStringLiteral("redist"), QStringLiteral("directx"), QStringLiteral("vcredist"),
        QStringLiteral("installscript"), QStringLiteral("setup"),
    };
    const QString lower = fileName.toLower();
    for (const QString& token : excluded) {
        if (lower.contains(token))
            return true;
    }
    return false;
}

} // namespace

bool runInstallProcess(const QString& program, const QStringList& arguments, int timeoutMs,
                       QString* errorOut, const QString& workingDirectory,
                       const arachnel::core::WindowsRunEnv& env)
{
    return arachnel::core::runWindowsProgramAndWait(program, arguments, timeoutMs, errorOut,
                                                    workingDirectory, env);
}

QString findDownloadContentRoot(const QString& downloadPath)
{
    QDir dir(downloadPath);
    if (!dir.exists())
        return {};

    if (!findGameExecutable(downloadPath).isEmpty())
        return downloadPath;

    for (const QString& name : dir.entryList({QStringLiteral("*.exe")}, QDir::Files)) {
        if (name.contains(QStringLiteral("setup"), Qt::CaseInsensitive))
            return downloadPath;
    }

    QDirIterator archives(downloadPath, QDir::Files, QDirIterator::Subdirectories);
    while (archives.hasNext()) {
        if (!arachnel::core::firstArchiveVolumeName(QFileInfo(archives.next()).fileName()).isEmpty())
            return downloadPath;
    }

    const QStringList children = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (children.size() == 1)
        return dir.absoluteFilePath(children.constFirst());

    return downloadPath;
}

QString findGameExecutable(const QString& rootDir)
{
    QString bestPath;
    int bestDepth = 9999;
    qint64 bestSize = 0;

    QDirIterator it(rootDir, {QStringLiteral("*.exe")}, QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo info(path);
        if (isExcludedExecutable(info.fileName()))
            continue;

        const QString relative = QDir(rootDir).relativeFilePath(path);
        const int depth = relative.count(QLatin1Char('/')) + relative.count(QLatin1Char('\\'));
        const qint64 size = info.size();

        if (depth < bestDepth || (depth == bestDepth && size > bestSize)) {
            bestDepth = depth;
            bestSize = size;
            bestPath = path;
        }
    }

    return bestPath;
}

namespace {

bool extractDownloadArchives(const QFileInfo& download, const QString& destDir, QString* errorOut)
{
    auto groups = collectArchiveVolumes(download);
    if (groups.isEmpty() && download.isFile()) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Unsupported archive file");
        return false;
    }

    const QString sevenZip = find7zExecutable();
    QStringList archives;
    for (auto& members : groups) {
        if (!checkArchiveVolumes(members, errorOut))
            return false;
        const auto& first = members.front();
        const QString archive = first.file.absoluteFilePath();
        if (first.volume.kind != arachnel::core::ArchiveVolumeKind::Single
            && !testArchive(sevenZip, archive, errorOut))
            return false;
        archives.append(archive);
    }

    archives.sort();
    for (const QString& archive : archives) {
        bool ok = false;
        if (!sevenZip.isEmpty())
            ok = extractWith7z(sevenZip, archive, destDir, errorOut);
        if (!ok && archive.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive))
            ok = extractZipWithTar(archive, destDir, errorOut);
        if (!ok) {
            if (errorOut && errorOut->isEmpty())
                *errorOut = QStringLiteral("Установите 7-Zip для распаковки %1").arg(archive);
            return false;
        }
    }

    return true;
}

bool patchTree(const QDir& root, const QDir* destination, qint64& bytes)
{
    QDirIterator entries(root.path(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                         QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        entries.next();
        const auto info = entries.fileInfo();
        const QString relative = root.relativeFilePath(info.filePath());
        if (info.isSymLink() || info.isJunction() || !arachnel::core::patchRelativePath(relative))
            return false;
        if (info.isDir()) {
            if (destination && !destination->mkpath(relative))
                return false;
        } else {
            if (!info.isFile() || info.size() > std::numeric_limits<qint64>::max() - bytes)
                return false;
            bytes += info.size();
            if (destination) {
                const QString path = destination->filePath(relative);
                if (!destination->mkpath(QFileInfo(path).absolutePath())
                    || (QFileInfo::exists(path) && !QFile::remove(path)) || !QFile::copy(info.filePath(), path))
                    return false;
            }
        }
    }
    return true;
}

bool listPatchArchive(const QString& sevenZip, const QString& archive, qint64& bytes)
{
    QProcess process;
    process.setProgram(sevenZip);
    process.setArguments({QStringLiteral("l"), QStringLiteral("-slt"), QStringLiteral("-ba"),
                          QStringLiteral("-sccUTF-8"), QStringLiteral("--"), archive});
    if (!runProcess(process, 60000, nullptr))
        return false;
    const auto lines = QString::fromUtf8(process.readAllStandardOutput()).split(u'\n');
    bool hasPath = false;
    static const QRegularExpression specialType(QStringLiteral("(?:^|\\s)[lbcpDs][rwxstST-]{9}(?:$|\\s)"));
    for (QString line : lines) {
        if (line.endsWith(u'\r'))
            line.chop(1);
        if (line.startsWith(QLatin1String("Path = "))) {
            QString path = line.sliced(7);
#ifdef Q_OS_WIN
            path = QDir::fromNativeSeparators(path);
#endif
            if (!arachnel::core::patchRelativePath(path))
                return false;
            hasPath = true;
        } else if (line.startsWith(QLatin1String("Size = "))) {
            bool ok = false;
            const qint64 size = line.sliced(7).toLongLong(&ok);
            if (!ok || size < 0 || size > std::numeric_limits<qint64>::max() - bytes)
                return false;
            bytes += size;
        } else if (line.startsWith(QLatin1String("Symbolic Link = ")) || line.startsWith(QLatin1String("Hard Link = "))
                   || (line.startsWith(QLatin1String("Attributes = ")) && specialType.match(line.sliced(13)).hasMatch())) {
            return false;
        }
    }
    return hasPath;
}

} // namespace

QString installCatalogPatch(const QString& downloadPath, const QString& targetPath,
                            const QString& offerUrl, const QString& receipt, QString* errorOut)
{
    using namespace arachnel::core;
    const auto fail = [&](const char* reason) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", reason);
        return QString();
    };
    const QUrl url(offerUrl);
    const auto patch = catalogPatch(url);
    const auto file = catalogDownloadFile(url);
    const QFileInfo target(targetPath);
    if (!patch || !file || !target.isDir() || target.isSymLink() || target.isJunction()
        || !patchBaseMatches(targetPath, *patch))
        return fail(QT_TRANSLATE_NOOP("Core", "This patch requires a different base version"));
    const QFileInfo download(downloadPath);
    const QFileInfo archive(download.isDir() ? QDir(downloadPath).filePath(file->name) : downloadPath);
    if (archive.fileName() != file->name || archive.size() != file->size
        || !patchFileMatches(archive.filePath(), file->sha256))
        return fail(QT_TRANSLATE_NOOP("Core", "The patch archive failed verification"));

    qint64 baseBytes = 0;
    qint64 overlayBytes = 0;
    const QDir base(targetPath);
    const QString sevenZip = find7zExecutable();
    if (sevenZip.isEmpty() || !listPatchArchive(sevenZip, archive.absoluteFilePath(), overlayBytes)
        || !patchTree(base, nullptr, baseBytes))
        return fail(QT_TRANSLATE_NOOP("Core", "Could not prepare the patch files"));
    const QStorageInfo storage(target.absolutePath());
    if (overlayBytes > (std::numeric_limits<qint64>::max() - baseBytes) / 2
        || (storage.isReady() && storage.bytesAvailable() >= 0 && storage.bytesAvailable() < baseBytes + 2 * overlayBytes))
        return fail(QT_TRANSLATE_NOOP("Core", "Not enough disk space to apply the patch"));

    QTemporaryDir stage(target.absolutePath() + QStringLiteral("/.corpagames-patch-XXXXXX"));
    if (!stage.isValid())
        return fail(QT_TRANSLATE_NOOP("Core", "Could not prepare installation directory"));
    const QDir patched(stage.filePath(QStringLiteral("game")));
    const QDir overlay(stage.filePath(QStringLiteral("overlay")));
    qint64 copiedBytes = 0;
    if (!QDir().mkpath(patched.path()) || !patchTree(base, &patched, copiedBytes)
        || !patchBaseMatches(patched.path(), *patch))
        return fail(QT_TRANSLATE_NOOP("Core", "Could not prepare the patch files"));
    if (!extractWith7z(sevenZip, archive.absoluteFilePath(), overlay.path(), errorOut))
        return {};
    copiedBytes = 0;
    if (!patchTree(overlay, &patched, copiedBytes) || copiedBytes == 0
        || findGameExecutable(patched.path()).isEmpty())
        return fail(QT_TRANSLATE_NOOP("Core", "Could not prepare the patch files"));
    if (!publishPortableReplacement(patched.path(), targetPath, errorOut, receipt))
        return {};
    return target.absoluteFilePath();
}

bool relocateInstalledContent(const QString& sourceRoot, const QString& targetPath,
                              QString* errorOut)
{
    QDir source(sourceRoot);
    QDir target(targetPath);
    if (!source.exists()) {
        if (errorOut)
            *errorOut = QStringLiteral("Исходная папка не найдена: %1").arg(sourceRoot);
        return false;
    }

    const QString canonicalSource = source.canonicalPath();
    const QString canonicalTarget = target.canonicalPath();
    if (canonicalSource == canonicalTarget)
        return true;

    if (canonicalTarget.startsWith(canonicalSource + QLatin1Char('/'), Qt::CaseInsensitive)) {
        if (errorOut)
            *errorOut = QStringLiteral("Некорректный путь установки");
        return false;
    }

    if (!target.exists() && !QDir().mkpath(targetPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("Не удалось создать папку установки");
        return false;
    }

    const QStringList entries = source.entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    if (entries.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Нет файлов для установки");
        return false;
    }

    for (const QString& entry : entries) {
        const QString srcPath = source.absoluteFilePath(entry);
        const QString dstPath = target.absoluteFilePath(entry);
        if (!arachnel::core::movePathRecursive(srcPath, dstPath, errorOut))
            return false;
    }

    return true;
}

QString installFromArchiveOrPortable(const QString& downloadPath, const QString& targetPath,
                                     QString* errorOut, const arachnel::core::WindowsRunEnv& env,
                                     const QString& replacementReceipt, const QString& innoTarget)
{
    const QFileInfo download(downloadPath);
    const QFileInfo target(QDir::cleanPath(targetPath));
    if (!download.exists() || targetPath.isEmpty() || target.fileName().isEmpty()
        || target.fileName() == QLatin1String(".") || target.fileName() == QLatin1String("..")
        || target.isSymLink() || (target.exists() && !target.isDir())
        || !QDir().mkpath(target.absolutePath())) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Could not prepare installation directory");
        return {};
    }
    const QString sourceRoot = download.isDir() ? download.canonicalFilePath() : download.dir().canonicalPath();
    const QString targetLocation = QDir(QDir(target.absolutePath()).canonicalPath()).filePath(target.fileName());
    if (targetLocation.compare(sourceRoot, Qt::CaseInsensitive) == 0
        || targetLocation.startsWith(sourceRoot + QLatin1Char('/'), Qt::CaseInsensitive)
        || sourceRoot.startsWith(targetLocation + QLatin1Char('/'), Qt::CaseInsensitive)) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Choose separate download and installation directories");
        return {};
    }

    QTemporaryDir stage(target.absolutePath() + QStringLiteral("/.corpagames-portable-XXXXXX"));
    if (!stage.isValid() || !QDir(stage.path()).mkdir(QStringLiteral("game"))) {
        if (errorOut)
            *errorOut = QCoreApplication::translate("Core", "Could not prepare installation directory");
        return {};
    }
    const QString stagedGame = stage.filePath(QStringLiteral("game"));
    if (!extractDownloadArchives(download, stagedGame, errorOut))
        return {};

    if (findGameExecutable(stagedGame).isEmpty()) {
        const QString setup = findSetupExecutable(stagedGame);
        if (!setup.isEmpty()) {
            if (!isInnoSetupExecutable(setup)) {
                if (errorOut)
                    *errorOut = QCoreApplication::translate("Core", "This installer requires manual installation");
                return {};
            }
            const QString installerTarget = innoTarget.isEmpty() ? targetPath : innoTarget;
            const QString installed = installInnoSetup(setup, installerTarget, errorOut, env, replacementReceipt);
            if (installed.isEmpty())
                return {};
            const QString isolated = arachnel::core::externalReplacementPath(installerTarget, replacementReceipt);
            return installed == isolated ? installed : QDir(installerTarget).absolutePath();
        }
        const QString exe = download.isDir() ? findGameExecutable(downloadPath) : QString();
        if (exe.isEmpty()) {
            if (errorOut)
                *errorOut = QCoreApplication::translate("Core", "Game executable not found after installation");
            return {};
        }
        const QDir gameRoot(downloadPath);
        QDirIterator files(gameRoot.absolutePath(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System,
                           QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            const auto file = files.fileInfo();
            if (file.isSymbolicLink() || file.isJunction() || (!file.isDir() && !file.isFile())) {
                if (errorOut)
                    *errorOut = QCoreApplication::translate("Core", "Unsupported file in portable package: %1").arg(file.fileName());
                return {};
            }
        }
        for (const QFileInfo& file : gameRoot.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (!arachnel::core::copyPathRecursive(file.absoluteFilePath(), QDir(stagedGame).filePath(file.fileName()), errorOut))
                return {};
        }
    }

    if (!arachnel::core::publishPortableReplacement(stagedGame, targetPath, errorOut, replacementReceipt))
        return {};
    return QDir(targetPath).absolutePath();
}

bool installAddonOverlay(const QString& downloadPath, const QString& gameInstallPath,
                         QString* errorOut)
{
    const QFileInfo artifact(downloadPath);
    if (!artifact.exists()) {
        if (errorOut)
            *errorOut = QStringLiteral("Файлы дополнения не найдены");
        return false;
    }

    if (!QDir().mkpath(gameInstallPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("Не удалось открыть папку игры");
        return false;
    }

    return extractDownloadArchives(artifact, gameInstallPath, errorOut);
}

} // namespace freetp
