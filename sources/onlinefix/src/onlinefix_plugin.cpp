#include <QCoreApplication>
#include "catalog_process_cache.h"
#include "onlinefix_plugin.h"
#include "catalog_parser.h"
#include "catalog_update_policy.h"
#include "install_heuristics.h"
#include "linux_fix_launch.h"
#include <QXmlStreamReader>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace corpagames {
using namespace arachnel::core;
namespace {
QString cachePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/plugin-catalog-cache/online-fix/games-arachnel.json");
}
}
OnlineFixPlugin::OnlineFixPlugin(QString root) : m_root(std::move(root)), m_backend(m_root) {}
QStringList OnlineFixPlugin::capabilities() const
{
    return {QStringLiteral("search"), QStringLiteral("install"), QStringLiteral("update"), QStringLiteral("launch"), QStringLiteral("background_catalog"), QStringLiteral("resolve_download")};
}
QVector<CatalogEntry> OnlineFixPlugin::catalog() const
{
    const auto bytes = readSourceCatalog(m_root, id(), m_refreshRequested);
    m_refreshRequested = false;
    if (!bytes.isEmpty())
        m_catalog = parseCatalogFeed(bytes, id());
    return m_catalog;
}
QVector<CatalogEntry> OnlineFixPlugin::search(const QString& query) const
{
    QVector<CatalogEntry> result;
    for (const auto& entry : catalog())
        if (entry.title.contains(query.trimmed(), Qt::CaseInsensitive))
            result.append(entry);
    return result;
}
std::optional<CatalogEntry> OnlineFixPlugin::entryById(const QString& entryId) const
{
    for (const auto& entry : catalog())
        if (entry.id == entryId)
            return entry;
    return std::nullopt;
}
InstallResult OnlineFixPlugin::installFromDownload(const InstallContext& ctx) const
{
    InstallResult result;
    const QString python = findSourcePython();
    if (python.isEmpty()) {
        result.error = QCoreApplication::translate("Core", "Python 3 is required to install Online-Fix games");
        return result;
    }
    QProcess process;
    process.start(python, {m_root + QStringLiteral("/tools/install.py"), ctx.downloadPath, ctx.targetPath});
    if (!process.waitForStarted(15000)) {
        result.error = QCoreApplication::translate("Core", "Python 3 is required to install Online-Fix games");
        return result;
    }
    if (!process.waitForFinished(7200000)) {
        process.kill();
        process.waitForFinished(3000);
        result.error = QCoreApplication::translate("Core", "Online-Fix extraction timed out; inspect the installation directory before retrying");
        return result;
    }
    result.success = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (result.success)
        result.installPath = QDir(ctx.targetPath).absolutePath();
    else
        result.error = QString::fromUtf8(process.readAllStandardError()).trimmed();
    return result;
}
InstallAnalysis OnlineFixPlugin::analyzeDownload(const InstallContext& ctx) const
{
    return analyzeDownloadPath(ctx.downloadPath);
}
InstallAnalysis OnlineFixPlugin::analyzeFileNames(const QStringList& files) const
{
    return analyzeTorrentFileNames(files);
}
std::optional<QString> OnlineFixPlugin::detectUpdate(const LibraryGame& local, const CatalogEntry& remote) const
{
    if (sourceReleaseIsNewer(local, remote))
        return remote.version.isEmpty() ? remote.uploadDate : remote.version;
    return std::nullopt;
}
LaunchInfo OnlineFixPlugin::launchInfo(const LibraryGame& local) const
{
    QFile manifest(QDir(local.installPath).filePath(QStringLiteral("MicrosoftGame.config")));
    if (manifest.open(QIODevice::ReadOnly)) {
        QXmlStreamReader xml(&manifest);
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement() || xml.name() != QLatin1String("Executable"))
                continue;
            const QString name = xml.attributes().value(QStringLiteral("Name")).toString();
            const QString executable = QFileInfo(QDir(local.installPath).filePath(name)).canonicalFilePath();
            const QString root = QFileInfo(local.installPath).canonicalFilePath() + QLatin1Char('/');
            if (!executable.startsWith(root) || !executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
                continue;
            LaunchInfo info;
            info.executable = executable;
            info.workingDirectory = QFileInfo(executable).absolutePath();
            freetp::applyLinuxFixLaunchInfo(local.installPath, m_root, {}, &info);
            return info;
        }
    }
    return m_backend.launchInfo(local);
}
void OnlineFixPlugin::resetCatalogCache()
{
    m_loaded = {};
    m_catalog.clear();
    m_refreshRequested = true;
}
}

arachnel::core::CatalogEntry corpagames::OnlineFixPlugin::resolveDownload(const arachnel::core::CatalogEntry& entry) const
{
    return resolveSourceDownload(m_root, id(), entry);
}
