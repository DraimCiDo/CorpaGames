#include "catalog_process_cache.h"
#include "igruha_plugin.h"
#include "catalog_parser.h"
#include "install_heuristics.h"
#include "linux_fix_launch.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

namespace corpagames {
using namespace arachnel::core;
IgruhaPlugin::IgruhaPlugin(QString root) : m_root(std::move(root)), m_backend(m_root) {}
QStringList IgruhaPlugin::capabilities() const
{
    return {QStringLiteral("search"), QStringLiteral("install"), QStringLiteral("update"), QStringLiteral("launch"), QStringLiteral("background_catalog"), QStringLiteral("resolve_download")};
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
    return m_backend.installFromDownload(ctx);
}
InstallAnalysis IgruhaPlugin::analyzeDownload(const InstallContext& ctx) const
{
    return m_backend.analyzeDownload(ctx);
}
InstallAnalysis IgruhaPlugin::analyzeFileNames(const QStringList& files) const
{
    return m_backend.analyzeFileNames(files);
}
std::optional<QString> IgruhaPlugin::detectUpdate(const LibraryGame& local, const CatalogEntry& remote) const
{
    if (!local.version.isEmpty() && !remote.version.isEmpty() && local.version != remote.version)
        return remote.version;
    if (remote.uploadDate > local.uploadDate)
        return remote.uploadDate;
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
