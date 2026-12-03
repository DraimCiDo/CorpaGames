#include "game_update_service.h"
#include "catalog_update_policy.h"

#include "job_orchestrator.h"
#include "library_store.h"
#include "plugin_host.h"
#include "plugin_interface.h"
#include "settings_store.h"

#include <QDate>
#include <QDateTime>
#include <QFileInfo>

namespace arachnel::core {

GameUpdateService::GameUpdateService(LibraryStore* store, SettingsStore* settings,
                                     PluginHost* plugins, JobOrchestrator* jobs,
                                     const QVector<CatalogEntry>* catalog, Hooks hooks)
    : m_store(store), m_settings(settings), m_plugins(plugins), m_jobs(jobs), m_catalog(catalog),
      m_hooks(std::move(hooks))
{}

bool GameUpdateService::isRemoteUploadDateNewer(const QString& remote, const QString& local) const
{
    return sourceUploadDateNewer(remote, local);
}

bool GameUpdateService::gameHasUpdate(const LibraryGame& game, const CatalogEntry& remote) const
{
    if (remote.id.isEmpty() || (!game.sourceId.isEmpty() && !remote.sourceId.isEmpty()
        && game.sourceId != remote.sourceId))
        return false;

    const auto compared = compareSourceVersions(remote.version, game.version);
    if (compared) {
        if (*compared > 0)
            return true;
    } else {
        if (sourceReleaseIsNewer(game, remote))
            return true;
        // Legacy snapshots may contain an upload date in the version field.
        const bool legacyDate = QDate::fromString(remote.version, Qt::ISODate).isValid();
        if (!legacyDate && !remote.version.isEmpty() && !game.version.isEmpty()) {
            if (ISourcePlugin* plugin = m_plugins ? m_plugins->plugin(game.sourceId) : nullptr) {
                if (m_plugins->pluginCatalogEntryLayoutTrusted(game.sourceId)
                    && plugin->detectUpdate(game, remote))
                    return true;
            }
        }
    }

    for (const InstalledComponent& component : game.components) {
        if (!component.installed)
            continue;
        for (const CatalogComponent& addon : remote.addons) {
            if (addon.id == component.id
                && isRemoteUploadDateNewer(addon.uploadDate, component.uploadDate))
                return true;
        }
    }
    return false;
}

int GameUpdateService::recalculateLibraryUpdates(bool notify)
{
    if (!m_catalog || m_catalog->isEmpty())
        return 0;
    // Look up only the library's own ids. This used to copy all ~125k catalog rows into a
    // QHash on every call (after each catalog load and install): ~100 ms and a 75 MB spike.
    auto findRemote = [this](const QString& id) -> const CatalogEntry* {
        if (m_hooks.findCachedEntry)
            return m_hooks.findCachedEntry(id);
        for (const CatalogEntry& entry : *m_catalog) {
            if (entry.id == id)
                return &entry;
        }
        return nullptr;
    };

    QVector<LibraryGame> games = m_store->games();
    int updates = 0;
    bool changed = false;
    for (LibraryGame& game : games) {
        const auto sourceEntry = m_hooks.findSourceEntry
            ? m_hooks.findSourceEntry(game.id, game.sourceId) : std::nullopt;
        const CatalogEntry* remote = sourceEntry ? &*sourceEntry : findRemote(game.id);
        const bool hasUpdate = remote && gameHasUpdate(game, *remote);
        if (game.hasUpdate != hasUpdate) {
            game.hasUpdate = hasUpdate;
            changed = true;
        }
        updates += hasUpdate;
    }
    // setGames() rewrites library.json: only do it when an update flag actually flipped.
    if (changed) {
        m_store->setGames(games);
        if (m_hooks.syncLibrary)
            m_hooks.syncLibrary();
    }
    if (notify && m_hooks.notice)
        m_hooks.notice(updates ? QStringLiteral("%1 update(s) available").arg(updates)
                               : QStringLiteral("No updates"));
    return updates;
}

void GameUpdateService::checkUpdates(bool catalogAvailable)
{
    if (!catalogAvailable) {
        if (m_hooks.refreshCatalog)
            m_hooks.refreshCatalog();
        return;
    }
    recalculateLibraryUpdates(true);
}

void GameUpdateService::runAutoInstallUpdates()
{
    if (!m_settings->autoInstallUpdates() || !m_catalog)
        return;
    int started = 0;
    for (const LibraryGame& game : m_store->games()) {
        if (!game.hasUpdate || !game.autoUpdate
            || (m_hooks.entryPlayable && !m_hooks.entryPlayable(game.id))
            || (m_hooks.entryHasActiveJob && m_hooks.entryHasActiveJob(game.id))
            || (m_hooks.catalogUpdateHasDlcRisk && m_hooks.catalogUpdateHasDlcRisk(game.id)))
            continue;
        const CatalogEntry* match = nullptr;
        if (m_hooks.findCachedEntry) {
            match = m_hooks.findCachedEntry(game.id);
        } else {
            for (const CatalogEntry& entry : *m_catalog) {
                if (entry.id == game.id) {
                    match = &entry;
                    break;
                }
            }
        }
        if (match) {
            if (m_hooks.updateCatalogEntry) {
                m_hooks.updateCatalogEntry(game.id);
                ++started;
            }
        }
    }
    if (started && m_hooks.notice)
        m_hooks.notice(QStringLiteral("Started %1 update(s)").arg(started));
}

} // namespace arachnel::core
