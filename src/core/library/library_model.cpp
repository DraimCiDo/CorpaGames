#include "library_model.h"

#include "catalog_types.h"

#include <QMap>
#include <QSet>
#include <QSortFilterProxyModel>

namespace arachnel::core {

namespace {

int installedComponentCount(const QVector<InstalledComponent>& components)
{
    int count = 0;
    for (const auto& component : components) {
        if (component.installed)
            ++count;
    }
    return count;
}

} // namespace

class LibraryFilter final : public QSortFilterProxyModel
{
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    void setFilters(const QString& query, const QString& sourceId, bool updatesOnly,
                    bool favoritesOnly, const QStringList& favorites,
                    bool collectionOnly, const QStringList& collection)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        beginFilterChange();
#endif
        m_terms = query.simplified().split(u' ', Qt::SkipEmptyParts);
        m_sourceId = sourceId;
        m_updatesOnly = updatesOnly;
        m_favoritesOnly = favoritesOnly;
        m_collectionOnly = collectionOnly;
        m_favorites = repairedIds(favorites);
        m_collection = repairedIds(collection);
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        endFilterChange(Direction::Rows);
#elif QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        invalidateRowsFilter();
#else
        invalidateFilter();
#endif
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        const auto index = sourceModel()->index(row, 0, parent);
        const auto id = index.data(LibraryModel::GameIdRole).toString();
        if ((!m_sourceId.isEmpty() && index.data(LibraryModel::SourceIdRole).toString() != m_sourceId)
            || (m_updatesOnly && !index.data(LibraryModel::HasUpdateRole).toBool())
            || (m_favoritesOnly && !m_favorites.contains(id))
            || (m_collectionOnly && !m_collection.contains(id)))
            return false;
        if (m_terms.isEmpty())
            return true;
        const QString searchText = index.data(LibraryModel::TitleRole).toString() + u' '
            + index.data(LibraryModel::GenresRole).toString() + u' '
            + index.data(LibraryModel::SourceNameRole).toString();
        for (const auto& term : m_terms) {
            if (!searchText.contains(term, Qt::CaseInsensitive))
                return false;
        }
        return true;
    }

private:
    static QSet<QString> repairedIds(const QStringList& ids)
    {
        QSet<QString> result;
        for (const auto& id : ids) {
            result.insert(id);
            result.insert(repairCatalogEntryId(id));
        }
        return result;
    }

    QStringList m_terms;
    QString m_sourceId;
    QSet<QString> m_favorites;
    QSet<QString> m_collection;
    bool m_updatesOnly = false;
    bool m_favoritesOnly = false;
    bool m_collectionOnly = false;
};

LibraryModel::LibraryModel(QObject* parent)
    : QAbstractListModel(parent), m_filter(new LibraryFilter(this))
{
    m_filter->setSourceModel(this);
}

int LibraryModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return m_games.size();
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size())
        return {};

    const auto& game = m_games.at(index.row());
    switch (role) {
    case GameIdRole:
        return game.id;
    case TitleRole:
        return game.title;
    case CoverUrlRole:
        return game.coverUrl;
    case SourceIdRole:
        return game.sourceId;
    case SourceNameRole:
        return game.sourceName;
    case VersionRole:
        return game.version;
    case InstallPathRole:
        return game.installPath;
    case DescriptionRole:
        return game.description;
    case GenresRole:
        return game.genres;
    case SizeLabelRole:
        return game.sizeLabel;
    case InstallKindRole:
        return static_cast<int>(game.installKind);
    case InstallKindLabelRole:
        return installKindLabel(game.installKind);
    case HasUpdateRole:
        return game.hasUpdate;
    case UploadDateRole:
        return game.uploadDate;
    case DownloadPathRole:
        return game.downloadPath;
    case LibraryIdRole:
        return game.libraryId;
    case ComponentCountRole:
        return game.components.size();
    case InstalledComponentCountRole:
        return installedComponentCount(game.components);
    default:
        return {};
    }
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {
        {GameIdRole, "gameId"},
        {TitleRole, "title"},
        {CoverUrlRole, "coverUrl"},
        {SourceIdRole, "sourceId"},
        {SourceNameRole, "sourceName"},
        {VersionRole, "version"},
        {InstallPathRole, "installPath"},
        {DescriptionRole, "description"},
        {GenresRole, "genres"},
        {SizeLabelRole, "sizeLabel"},
        {InstallKindRole, "installKind"},
        {InstallKindLabelRole, "installKindLabel"},
        {HasUpdateRole, "hasUpdate"},
        {UploadDateRole, "uploadDate"},
        {DownloadPathRole, "downloadPath"},
        {LibraryIdRole, "libraryId"},
        {ComponentCountRole, "componentCount"},
        {InstalledComponentCountRole, "installedComponentCount"},
    };
}

void LibraryModel::setGames(QVector<LibraryGame> games)
{
    const int oldCount = m_games.size();
    const int newCount = games.size();

    if (newCount == 0) {
        if (oldCount > 0) {
            beginRemoveRows({}, 0, oldCount - 1);
            m_games.clear();
            endRemoveRows();
            emit countChanged();
            emit libraryChanged();
        } else {
            emit libraryChanged();
        }
        return;
    }

    if (oldCount == 0) {
        beginInsertRows({}, 0, newCount - 1);
        m_games = std::move(games);
        endInsertRows();
        emit countChanged();
        emit libraryChanged();
        return;
    }

    if (newCount > oldCount) {
        beginInsertRows({}, oldCount, newCount - 1);
        m_games = std::move(games);
        endInsertRows();
        emit dataChanged(index(0), index(oldCount - 1));
    } else if (newCount < oldCount) {
        beginRemoveRows({}, newCount, oldCount - 1);
        m_games = std::move(games);
        endRemoveRows();
        if (newCount > 0)
            emit dataChanged(index(0), index(newCount - 1));
    } else {
        m_games = std::move(games);
        emit dataChanged(index(0), index(newCount - 1));
    }
    emit countChanged();
    emit libraryChanged();
}

void LibraryModel::setGamesIncremental(QVector<LibraryGame> games)
{
    if (m_games.size() == games.size()) {
        bool sameIds = true;
        for (int i = 0; i < m_games.size(); ++i) {
            if (m_games.at(i).id != games.at(i).id) {
                sameIds = false;
                break;
            }
        }
        if (sameIds) {
            m_games = std::move(games);
            if (!m_games.isEmpty())
                emit dataChanged(index(0), index(m_games.size() - 1));
            emit libraryChanged();
            return;
        }
    }
    setGames(std::move(games));
}

bool LibraryModel::replaceGame(const LibraryGame& game)
{
    for (int row = 0; row < m_games.size(); ++row) {
        if (m_games.at(row).id != game.id)
            continue;
        m_games[row] = game;
        const QModelIndex idx = index(row);
        emit dataChanged(idx, idx);
        emit libraryChanged();
        return true;
    }
    return false;
}

const LibraryGame* LibraryModel::gameById(const QString& id) const
{
    const QString resolved = repairCatalogEntryId(id);
    for (const auto& game : m_games) {
        if (game.id == resolved || game.id == id)
            return &game;
    }
    return nullptr;
}

QString LibraryModel::entryForPlatformGame(const QString& platformId) const
{
    if (platformId.isEmpty())
        return {};
    for (const auto& game : m_games) {
        if (game.platformGameId == platformId)
            return game.id;
    }
    return {};
}

QVariantList LibraryModel::sourceOptions() const
{
    QMap<QString, QString> sources;
    for (const auto& game : m_games) {
        if (!game.sourceId.isEmpty())
            sources.insert(game.sourceId, game.sourceName.isEmpty() ? game.sourceId : game.sourceName);
    }
    QVariantList result;
    for (auto it = sources.cbegin(); it != sources.cend(); ++it)
        result.append(QVariantMap{{"value", it.key()}, {"label", it.value()}});
    return result;
}

QAbstractItemModel* LibraryModel::filtered() const
{
    return m_filter;
}

void LibraryModel::setFilters(const QString& query, const QString& sourceId, bool updatesOnly,
                              bool favoritesOnly, const QStringList& favorites,
                              bool collectionOnly, const QStringList& collection)
{
    m_filter->setFilters(query, sourceId, updatesOnly, favoritesOnly, favorites, collectionOnly, collection);
}

QVariantMap LibraryModel::toMap(const LibraryGame& game) const
{
    QVariantList components;
    components.reserve(game.components.size());
    for (const InstalledComponent& c : game.components) {
        components.append(QVariantMap{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("title"), c.title},
            {QStringLiteral("uploadDate"), c.uploadDate},
            {QStringLiteral("installed"), c.installed},
            {QStringLiteral("enabled"), c.enabled},
        });
    }
    QVariantList options;
    options.reserve(game.launchOptions.size());
    for (const GameLaunchOption& opt : game.launchOptions) {
        options.append(QVariantMap{
            {QStringLiteral("id"), opt.id},
            {QStringLiteral("title"), opt.title},
            {QStringLiteral("executable"), opt.executable},
            {QStringLiteral("workingDirectory"), opt.workingDirectory},
            {QStringLiteral("arguments"), opt.arguments},
            {QStringLiteral("type"), opt.type},
            {QStringLiteral("isDefault"), opt.isDefault},
        });
    }
    return {
        {QStringLiteral("gameId"), game.id},
        {QStringLiteral("entryId"), game.id},
        {QStringLiteral("title"), game.title},
        {QStringLiteral("coverUrl"), game.coverUrl},
        {QStringLiteral("sourceId"), game.sourceId},
        {QStringLiteral("sourceName"), game.sourceName},
        {QStringLiteral("version"), game.version},
        {QStringLiteral("installPath"), game.installPath},
        {QStringLiteral("description"), game.description},
        {QStringLiteral("genres"), game.genres},
        {QStringLiteral("sizeLabel"), game.sizeLabel},
        {QStringLiteral("installKind"), static_cast<int>(game.installKind)},
        {QStringLiteral("installKindLabel"), installKindLabel(game.installKind)},
        {QStringLiteral("hasUpdate"), game.hasUpdate},
        {QStringLiteral("autoUpdate"), game.autoUpdate},
        {QStringLiteral("uploadDate"), game.uploadDate},
        {QStringLiteral("downloadPath"), game.downloadPath},
        {QStringLiteral("libraryId"), game.libraryId},
        {QStringLiteral("lastPlayedAt"), game.lastPlayedAt},
        {QStringLiteral("launchArgs"), game.launchArgs},
        {QStringLiteral("executableOverride"), game.executableOverride},
        {QStringLiteral("protonId"), game.protonId},
        {QStringLiteral("steamAppId"), game.steamAppId},
        {QStringLiteral("platformGameId"), game.platformGameId},
        {QStringLiteral("selectedLaunchOptionId"), game.selectedLaunchOptionId},
        {QStringLiteral("launchOptions"), options},
        {QStringLiteral("componentCount"), game.components.size()},
        {QStringLiteral("installedComponentCount"), installedComponentCount(game.components)},
        {QStringLiteral("components"), components},
        {QStringLiteral("installed"), true},
    };
}

QVariantMap LibraryModel::gameAt(int row) const
{
    if (row < 0 || row >= m_games.size())
        return {};
    return toMap(m_games.at(row));
}

QVariantMap LibraryModel::mostRecentGame() const
{
    if (m_games.isEmpty())
        return {};

    const LibraryGame* best = &m_games.front();
    for (const auto& game : m_games) {
        if (game.lastPlayedAt.isEmpty())
            continue;
        if (best->lastPlayedAt.isEmpty() || game.lastPlayedAt > best->lastPlayedAt)
            best = &game;
    }

    if (!best->lastPlayedAt.isEmpty())
        return toMap(*best);

    return {};
}

QVariantMap LibraryModel::gameInfo(const QString& id) const
{
    const LibraryGame* game = gameById(id);
    if (!game)
        return {};
    return toMap(*game);
}

int LibraryModel::updateCount() const
{
    int count = 0;
    for (const auto& game : m_games) {
        if (game.hasUpdate)
            ++count;
    }
    return count;
}

} // namespace arachnel::core
