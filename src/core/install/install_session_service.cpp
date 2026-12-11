#include "install_session_service.h"

#include "install_analyzer.h"
#include "catalog_patch.h"
#include "install_replacement.h"
#include "job_model.h"
#include "job_orchestrator.h"
#include "job_status.h"
#include "job_store.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "settings_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QUuid>

namespace arachnel::core {

InstallSessionService::InstallSessionService(
    SettingsStore* settings, LibraryStore* libraryStore, JobStore* jobStore, JobModel* jobs,
    JobOrchestrator* jobOrchestrator, PluginHost* pluginHost, InstallAnalyzer* installAnalyzer,
    ProtonManager* protonManager, SteamlessService* steamless, Hooks hooks, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_libraryStore(libraryStore)
    , m_jobStore(jobStore)
    , m_jobs(jobs)
    , m_jobOrchestrator(jobOrchestrator)
    , m_pluginHost(pluginHost)
    , m_installAnalyzer(installAnalyzer)
    , m_protonManager(protonManager)
    , m_steamless(steamless)
    , m_hooks(std::move(hooks))
{
}

void InstallSessionService::startPluginInstall(const CatalogEntry& entry, const QString& sourceId,
                                               const QString& savePath, JobKind kind,
                                               const QString& libraryId, const QString& jobId)
{
    if (m_installingEntries.contains(entry.id)) {
        m_hooks.showNotice(QCoreApplication::translate("Core", "Installation of %1 is already in progress")
                               .arg(entry.title),
                           true);
        return;
    }

    const QString libId = libraryId.isEmpty() ? m_settings->defaultLibraryId() : libraryId;
    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = entry.id;
    ctx.sourceId = sourceId;
    ctx.title = entry.title;
    const LibraryGame* existing = m_libraryStore->gameById(entry.id);
    const bool replacing = existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists();
    ctx.targetPath = replacing ? existing->installPath : m_settings->gameDirFor(libId, entry.id);
    const bool managedReplacement = replacing && !existing->isLocalImport();
    ctx.downloadsPath = m_settings->resolvedDownloadsRoot(libId);
    ctx.downloadPath = savePath;
    ctx.magnetUri = entry.magnetUris.value(0);
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    if (const auto patch = catalogPatch(QUrl(ctx.magnetUri))) {
        if (!managedReplacement || existing->sourceId != sourceId || existing->version != patch->baseVersion
            || ctx.version != patch->targetVersion) {
            const QString error = QCoreApplication::translate("Core", "This patch requires a different base version");
            if (!jobId.isEmpty())
                m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"),
                                               QStringLiteral("Install failed: %1").arg(error));
            clearSession(entry.id);
            m_hooks.showNotice(error, true);
            return;
        }
    }
    m_hooks.fillProtonInstallFields(
        ctx.entryId, m_settings->resolvedProtonId(QString(), *m_protonManager),
        &ctx.protonExecutable, &ctx.compatDataPath, &ctx.steamCompatClientPath);

    const InstallPlan plan = m_installAnalyzer ? m_installAnalyzer->resolveDownload(ctx) : InstallPlan{};
    if (!plan.installerPlugin) {
        if (!jobId.isEmpty()) {
            clearSession(entry.id);
            m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"),
                                          QStringLiteral("Installation required"));
        }
        m_hooks.showNotice(QCoreApplication::translate(
                               "Core", "Automatic installation is unavailable for %1").arg(entry.title),
                           true);
        return;
    }

    m_installingEntries.insert(entry.id);
    const InstallKind detectedKind = plan.analysis.kind;
    ctx.installKind = detectedKind;
    ctx.installMode = kind == JobKind::Update ? QStringLiteral("update") : QStringLiteral("install");
    QString receipt;
    if (managedReplacement
        && plan.installerPlugin->capabilities().contains(portableUpdateCapability)) {
        receipt = QUuid::createUuid().toString(QUuid::Id128);
        ctx.installMode = portableUpdateMode(receipt);
    }
    if (!jobId.isEmpty()) {
        const JobEntry* job = m_jobStore->jobById(jobId);
        const bool saveAttempt = !receipt.isEmpty() || (job && !job->portableReplacementReceipt.isEmpty());
        if (saveAttempt && !m_jobOrchestrator->beginInstallAttempt(jobId, receipt)) {
            const QString error = QCoreApplication::translate("Core", "Could not save the installation task");
            m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"),
                                           QStringLiteral("Install failed: %1").arg(error));
            m_installingEntries.remove(entry.id);
            clearSession(entry.id);
            m_hooks.showNotice(QCoreApplication::translate("Core", "Install failed for %1: %2")
                                   .arg(entry.title, error),
                               true);
            return;
        }
        if (m_installSessions.contains(entry.id)) {
            syncInstallSessionPhase(entry.id);
        } else if (!saveAttempt) {
            m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("installing"),
                                           QStringLiteral("Installing…"));
        }
    }
    m_hooks.syncCatalogInstallKind(entry.id, detectedKind);

    m_pluginHost->runInstallAsync(
        plan.installerPlugin, ctx,
        [this, entry, sourceId, savePath, kind, libId, jobId, detectedKind, receipt,
         targetPath = ctx.targetPath](const InstallResult& result) {
            m_installingEntries.remove(entry.id);
            const auto published = publishedPortableReplacement(targetPath, receipt);
            const bool awaitingCommit = published.value_or(false);
            const QFileInfo installedPath(result.installPath);
            const QString alternatePath = externalReplacementPath(targetPath, receipt);
            const bool installedSeparately = !alternatePath.isEmpty() && !installedPath.isSymLink()
                && !installedPath.isJunction() && installedPath.absoluteFilePath() == alternatePath;
            QString error = result.error;
            bool installed = false;
            if (result.success && !published) {
                error = install_replacement::recoveryError(portableReplacementPath(targetPath));
            } else if (result.success && installedPath.isDir()
                       && (!awaitingCommit || installedPath.canonicalFilePath() == QFileInfo(targetPath).canonicalFilePath())) {
                installed = commitInstalledCatalogGame(entry, sourceId, savePath, libId, result.installPath,
                                                       detectedKind, awaitingCommit || installedSeparately ? receipt : QString());
                if (!installed)
                    error = QCoreApplication::translate("Core", "Could not save the game library");
            } else if (result.success) {
                error = QStringLiteral("Missing installation directory");
            }
            if (!installed) {
                QString recoveryError;
                if (awaitingCommit && !recoverPortableReplacement(targetPath, &recoveryError, {}, receipt))
                    error += QStringLiteral("\n") + recoveryError;
                const QString detail = error.isEmpty() ? QStringLiteral("Install failed")
                                                       : QStringLiteral("Install failed: %1").arg(error);
                if (!jobId.isEmpty())
                    m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"), detail);
                clearSession(entry.id);
                m_hooks.showNotice(QCoreApplication::translate("Core", "Install failed for %1: %2")
                                       .arg(entry.title, error),
                                   true);
                if (!jobId.isEmpty()) {
                    if (const JobEntry* job = m_jobStore->jobById(jobId);
                        job && !catalogPatch(QUrl(job->magnetUri)))
                        m_hooks.offerManualInstall(*job);
                }
                return;
            }

            if (GameInstallSession* session = m_installSessions.contains(entry.id)
                                                  ? &m_installSessions[entry.id]
                                                  : nullptr) {
                session->gameInstallDone = true;
                session->installStep = 1;
                syncInstallSessionPhase(entry.id);
                advanceInstallSession(entry.id);
            } else {
                for (const auto& addon : entry.addons) {
                    if (!m_hooks.isAddonInstalled(entry.id, addon.id)) {
                        const QString artifactPath = m_hooks.addonArtifactPath(entry.id, addon.id);
                        if (!artifactPath.isEmpty())
                            startPluginAddonInstall(entry, addon, sourceId, artifactPath, jobId);
                    }
                }
                if (!jobId.isEmpty())
                    m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"),
                                                   QStringLiteral("Installed"));
            }
            m_hooks.reconcileJobInstallState();
            m_hooks.showNotice(kind == JobKind::Update
                                   ? QCoreApplication::translate("Core", "Update installed: %1").arg(entry.title)
                                   : QCoreApplication::translate("Core", "Installed: %1").arg(entry.title),
                               true);
        });
}

void InstallSessionService::beginInstallSession(const QString& entryId, const QString& gameJobId,
                                                const QString& sourceId, const QStringList& addonIds)
{
    m_installSessions.insert(
        entryId, {gameJobId, sourceId, addonIds, 1, 1 + static_cast<int>(addonIds.size()), false});
    m_installSelectedAddons.insert(entryId, addonIds);
}

void InstallSessionService::syncInstallSessionPhase(const QString& entryId, const QString& stepTitle)
{
    const auto it = m_installSessions.constFind(entryId);
    if (it == m_installSessions.cend() || it->gameJobId.isEmpty())
        return;
    QString title = stepTitle;
    if (title.isEmpty()) {
        if (const CatalogEntry* entry = m_hooks.findCatalogEntry(entryId))
            title = entry->title;
    }
    const int step = qMax(1, it->installStep);
    const int total = qMax(1, it->installTotal);
    const QString detail = title.isEmpty()
                               ? QStringLiteral("Installing (%1/%2)").arg(step).arg(total)
                               : QStringLiteral("Installing (%1/%2) - %3").arg(step).arg(total).arg(title);
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("installing"), detail);
}

void InstallSessionService::advanceInstallSession(const QString& entryId)
{
    auto it = m_installSessions.find(entryId);
    if (it == m_installSessions.end() || !it->gameInstallDone)
        return;
    const CatalogEntry* parent = m_hooks.findCatalogEntry(entryId);
    if (!parent)
        return;
    // Don't require isEntryPlayable here: job may still be settling, and Steam DLC
    // has no separate artifact - mark selected ids as soon as the game is committed.

    int installedCount = 1;
    for (const QString& addonId : it->selectedAddonIds) {
        if (m_hooks.isAddonInstalled(entryId, addonId))
            ++installedCount;
    }
    for (const QString& addonId : it->selectedAddonIds) {
        if (m_hooks.isAddonInstalled(entryId, addonId))
            continue;
        const CatalogComponent* addon = m_hooks.findCatalogAddon(*parent, addonId);
        const bool hasHttp =
            addon
            && ((!addon->downloadUrl.isEmpty()
                 && addon->downloadUrl.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
                || (!addon->magnetUris.isEmpty()
                    && addon->magnetUris.first().startsWith(QStringLiteral("http"),
                                                           Qt::CaseInsensitive)));
        const bool hasMagnet =
            addon && !addon->magnetUris.isEmpty()
            && addon->magnetUris.first().startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive);
        it->installStep = installedCount + 1;
        const QString stepTitle =
            (addon && !addon->title.isEmpty()) ? addon->title : addonId;
        syncInstallSessionPhase(entryId, stepTitle);
        if (!addon || (!hasHttp && !hasMagnet)) {
            // Owns_download / Steam DLC (or catalog row missing): already on disk with the game.
            m_hooks.markAddonInstalled(entryId, addonId, addon ? addon->uploadDate : QString());
            ++installedCount;
            continue;
        }
        const QString artifactPath = m_hooks.addonArtifactPath(entryId, addonId);
        if (artifactPath.isEmpty()) {
            bool addonJobActive = false;
            for (const JobEntry& job : m_jobStore->jobs()) {
                if (job.parentEntryId == entryId && job.entryId == addonId
                    && !isJobTerminal(job.status)) {
                    addonJobActive = true;
                    break;
                }
            }
            if (addonJobActive)
                return;
            // Stalled addon (no file, no job) - skip so the parent job can finish.
            m_hooks.markAddonInstalled(entryId, addonId, addon ? addon->uploadDate : QString());
            ++installedCount;
            continue;
        }
        startPluginAddonInstall(*parent, *addon, it->sourceId, artifactPath, it->gameJobId,
                                [this, entryId](bool success) {
                                    if (!success)
                                        clearSession(entryId);
                                    else
                                        advanceInstallSession(entryId);
                                });
        return;
    }
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("completed"),
                                   QStringLiteral("Installed"));
    clearSession(entryId);
    m_hooks.reconcileJobInstallState();
}

void InstallSessionService::completePluginDownload(const CatalogEntry& entry, const QString& sourceId,
                                                   const QString& savePath, const QString& libraryId,
                                                   const QString& artifactPath, const QString& jobId)
{
    if (!commitInstalledCatalogGame(entry, sourceId, savePath, libraryId, artifactPath, entry.installKind)) {
        const auto error = QCoreApplication::translate("Core", "Could not save the game library");
        clearSession(entry.id);
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"), QStringLiteral("Install failed: %1").arg(error));
        m_hooks.showNotice(error, true);
        return;
    }
    if (GameInstallSession* session = m_installSessions.contains(entry.id) ? &m_installSessions[entry.id]
                                                                             : nullptr) {
        session->gameInstallDone = true;
        session->installStep = 1;
        syncInstallSessionPhase(entry.id);
        advanceInstallSession(entry.id);
    } else {
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"), QStringLiteral("Installed"));
    }
}

void InstallSessionService::cancelEntry(const QString& entryId)
{
    m_installingEntries.remove(entryId);
    clearSession(entryId);
}

void InstallSessionService::clearSession(const QString& entryId)
{
    m_installSessions.remove(entryId);
    m_installSelectedAddons.remove(entryId);
}

} // namespace arachnel::core
