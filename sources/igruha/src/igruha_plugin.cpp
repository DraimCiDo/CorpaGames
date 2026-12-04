#include "catalog_process_cache.h"
#include "igruha_plugin.h"
#include "catalog_parser.h"
#include "catalog_patch.h"
#include "catalog_update_policy.h"
#include "install_heuristics.h"
#include "install_replacement.h"
#include "linux_fix_launch.h"
#include "archive_installer.h"
#include "installer_runner.h"
#include "file_utils.h"
#include <QCoreApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

#include <algorithm>

namespace corpagames {
using namespace arachnel::core;
namespace {

bool isIsoPath(const QString& path)
{
    return path.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive);
}

QStringList downloadIsoImages(const QFileInfo& download)
{
    if (download.isFile())
        return isIsoPath(download.fileName()) ? QStringList{download.absoluteFilePath()} : QStringList{};
    if (!download.isDir())
        return {};
    QStringList images;
    QDirIterator files(download.absoluteFilePath(), QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QString path = files.next();
        if (isIsoPath(path))
            images.append(path);
    }
    return images;
}

InstallAnalysis isoAnalysis(qsizetype count)
{
    return makeInstallAnalysis(InstallKind::Installer, QStringLiteral("igruha-iso"), 95,
                               count == 1 ? QCoreApplication::translate("Core", "ISO installer")
                                          : QCoreApplication::translate("Core", "Select one ISO image for installation"),
                               count == 1);
}

}

IgruhaPlugin::IgruhaPlugin(QString root) : m_root(std::move(root)), m_backend(m_root) {}
QStringList IgruhaPlugin::capabilities() const
{
    return {QStringLiteral("search"), QStringLiteral("install"), QStringLiteral("update"),
            QStringLiteral("launch"), QStringLiteral("background_catalog"),
            QStringLiteral("resolve_download"), QString(portableUpdateCapability),
            QString(catalogPatchCapability)};
}
QVector<CatalogEntry> IgruhaPlugin::catalog() const
{
    const auto bytes = readSourceCatalog(m_root, id(), m_refreshRequested);
    m_refreshRequested = false;
    if (!bytes.isEmpty())
        m_catalog = parseCatalogFeed(bytes, id());
    return m_catalog;
}
QVector<CatalogEntry> IgruhaPlugin::search(const QString& query) const
{
    QVector<CatalogEntry> result;
    for (const auto& entry : catalog())
        if (entry.title.contains(query.trimmed(), Qt::CaseInsensitive))
            result.append(entry);
    return result;
}
std::optional<CatalogEntry> IgruhaPlugin::entryById(const QString& entryId) const
{
    for (const auto& entry : catalog())
        if (entry.id == entryId)
            return entry;
    return std::nullopt;
}
InstallResult IgruhaPlugin::installFromDownload(const InstallContext& ctx) const
{
    if (catalogPatch(QUrl(ctx.magnetUri)))
        return m_backend.installFromDownload(ctx);

    InstallResult result;
    const QFileInfo target(ctx.targetPath);
    if (ctx.targetPath.isEmpty() || target.fileName().isEmpty()
        || !QDir().mkpath(target.absolutePath())) {
        result.error = QCoreApplication::translate("Core", "Could not prepare installation directory");
        return result;
    }
    QTemporaryDir stage(target.absolutePath() + QStringLiteral("/.igruha-install-XXXXXX"));
    if (!stage.isValid()) {
        result.error = QCoreApplication::translate("Core", "Could not prepare installation directory");
        return result;
    }
    InstallContext prepared = ctx;
    prepared.targetPath = stage.filePath(QStringLiteral("game"));
    const QStringList images = downloadIsoImages(QFileInfo(ctx.downloadPath));
    QString imageRoot;
    if (!images.isEmpty()) {
        if (images.size() != 1) {
            result.error = QCoreApplication::translate("Core", "Select one ISO image for installation");
            return result;
        }
        QString sevenZip;
        for (const auto* name : {"7z", "7zz", "7za"}) {
            sevenZip = QStandardPaths::findExecutable(QString::fromLatin1(name));
            if (!sevenZip.isEmpty())
                break;
        }
#if defined(Q_OS_WIN)
        if (sevenZip.isEmpty() && QFileInfo::exists(QStringLiteral("C:/Program Files/7-Zip/7z.exe")))
            sevenZip = QStringLiteral("C:/Program Files/7-Zip/7z.exe");
#endif
        if (sevenZip.isEmpty()) {
            result.error = QCoreApplication::translate("Core", "7-Zip is required to extract ISO images");
            return result;
        }
        imageRoot = stage.filePath(QStringLiteral("image"));
        QProcess extract;
        extract.start(sevenZip, {QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-bso0"),
            QStringLiteral("-bsp0"), QStringLiteral("-o") + imageRoot, images.first()});
        if (!extract.waitForStarted(15000) || !extract.waitForFinished(7200000)
            || extract.exitStatus() != QProcess::NormalExit || extract.exitCode() != 0) {
            extract.kill();
            extract.waitForFinished(3000);
            result.error = QCoreApplication::translate("Core", "Could not extract ISO image");
            return result;
        }
        const auto setup = freetp::findSetupExecutable(imageRoot);
        if (!setup.isEmpty() && !freetp::isInnoSetupExecutable(setup)) {
            result.error = QCoreApplication::translate("Core", "This ISO installer requires manual installation");
            return result;
        }
        prepared.downloadPath = imageRoot;
        prepared.installKind = setup.isEmpty() ? InstallKind::PortableArchive : InstallKind::Installer;
    }
    const QString receipt = portableUpdateReceipt(ctx.installMode);
    const bool replacing = !receipt.isEmpty() && target.isDir();
    result = m_backend.installFromDownloadAt(prepared, replacing ? ctx.targetPath : QString());
    if (!result.success)
        return result;
    if (!imageRoot.isEmpty()) {
        const QDir payload(QDir(imageRoot).filePath(QStringLiteral("RUNE")));
        if (payload.exists()) {
            for (const auto& file : payload.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
                if (!copyPathRecursive(file.absoluteFilePath(), QDir(result.installPath).filePath(file.fileName()), &result.error)) {
                    result.success = false;
                    return result;
                }
            }
            freetp::prepareLinuxFixInstall(result.installPath, m_root);
        }
    }
    if (freetp::findBestGameExecutable(result.installPath).isEmpty()) {
        result.success = false;
        result.error = QCoreApplication::translate("Core", "Game executable not found after installation");
        return result;
    }
    if (replacing && result.installPath == externalReplacementPath(ctx.targetPath, receipt))
        return result;
    if (!publishPortableReplacement(result.installPath, ctx.targetPath, &result.error, receipt)) {
        result.success = false;
        return result;
    }
    result.installPath = QDir(ctx.targetPath).absolutePath();
    freetp::prepareLinuxFixInstall(result.installPath, m_root);
    return result;
}
InstallAnalysis IgruhaPlugin::analyzeDownload(const InstallContext& ctx) const
{
    const auto images = downloadIsoImages(QFileInfo(ctx.downloadPath));
    if (!images.isEmpty())
        return isoAnalysis(images.size());
    return m_backend.analyzeDownload(ctx);
}
InstallAnalysis IgruhaPlugin::analyzeFileNames(const QStringList& files) const
{
    const auto count = std::count_if(files.cbegin(), files.cend(), isIsoPath);
    if (count > 0)
        return isoAnalysis(count);
    return m_backend.analyzeFileNames(files);
}
std::optional<QString> IgruhaPlugin::detectUpdate(const LibraryGame& local, const CatalogEntry& remote) const
{
    if (sourceReleaseIsNewer(local, remote))
        return remote.version.isEmpty() ? remote.uploadDate : remote.version;
    return std::nullopt;
}
LaunchInfo IgruhaPlugin::launchInfo(const LibraryGame& local) const
{
    LaunchInfo info;
#if defined(Q_OS_LINUX)
    if (QFileInfo::exists(QDir(local.installPath).filePath(QStringLiteral("MicrosoftGame.config")))) {
        QDirIterator candidates(local.installPath, {QStringLiteral("*-WinGDK-Shipping.exe")},
                                QDir::Files, QDirIterator::Subdirectories);
        QStringList shipping;
        while (candidates.hasNext()) {
            const QString path = candidates.next();
            if (QFileInfo(path).dir().dirName() == QLatin1String("WinGDK"))
                shipping.append(path);
        }
        // A unique game binary avoids the Windows Gaming Services bootstrapper under Proton.
        if (shipping.size() == 1)
            info.executable = shipping.first();
    }
#endif
    if (info.executable.isEmpty())
        info.executable = freetp::findBestGameExecutable(local.installPath);
    if (info.executable.isEmpty())
        return info;
    info.workingDirectory = QFileInfo(info.executable).absolutePath();
    freetp::LinuxFixLaunchOptions options;
    options.preferSteamOverlay = false;
    options.autoFakeSteamWhenSteamDown = false;
    freetp::applyLinuxFixLaunchInfo(local.installPath, m_root, options, &info);
    return info;
}
void IgruhaPlugin::resetCatalogCache()
{
    m_loaded = {};
    m_catalog.clear();
    m_refreshRequested = true;
}
}

arachnel::core::CatalogEntry corpagames::IgruhaPlugin::resolveDownload(const arachnel::core::CatalogEntry& entry) const
{
    return resolveSourceDownload(m_root, id(), entry);
}
