#include "library_store.h"

#include "catalog_types.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace arachnel::core {

namespace {

QString libraryFilePath()
{
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/library.json");
}

QJsonArray componentsToJson(const QVector<InstalledComponent>& components)
{
    QJsonArray array;
    for (const auto& component : components) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), component.id);
        obj.insert(QStringLiteral("title"), component.title);
        obj.insert(QStringLiteral("uploadDate"), component.uploadDate);
        obj.insert(QStringLiteral("installed"), component.installed);
        obj.insert(QStringLiteral("enabled"), component.enabled);
        array.append(obj);
    }
    return array;
}

QVector<InstalledComponent> componentsFromJson(const QJsonArray& array)
{
    QVector<InstalledComponent> components;
    components.reserve(array.size());
    for (const QJsonValue& value : array) {
        const QJsonObject obj = value.toObject();
        InstalledComponent component;
        component.id = obj.value(QStringLiteral("id")).toString();
        component.title = obj.value(QStringLiteral("title")).toString();
        component.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
        component.installed = obj.value(QStringLiteral("installed")).toBool();
        // Missing key → on (legacy library.json).
        component.enabled = obj.contains(QStringLiteral("enabled"))
                                ? obj.value(QStringLiteral("enabled")).toBool()
                                : true;
        components.append(component);
    }
    return components;
}

QJsonArray launchOptionsToJson(const QVector<GameLaunchOption>& options)
{
    QJsonArray array;
    for (const auto& opt : options) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), opt.id);
        obj.insert(QStringLiteral("title"), opt.title);
        obj.insert(QStringLiteral("executable"), opt.executable);
        obj.insert(QStringLiteral("workingDirectory"), opt.workingDirectory);
        obj.insert(QStringLiteral("arguments"), QJsonArray::fromStringList(opt.arguments));
        obj.insert(QStringLiteral("type"), opt.type);
        obj.insert(QStringLiteral("isDefault"), opt.isDefault);
        array.append(obj);
    }
    return array;
}

QVector<GameLaunchOption> launchOptionsFromJson(const QJsonArray& array)
{
    QVector<GameLaunchOption> options;
    options.reserve(array.size());
    for (const QJsonValue& value : array) {
        const QJsonObject obj = value.toObject();
        GameLaunchOption opt;
        opt.id = obj.value(QStringLiteral("id")).toString();
        opt.title = obj.value(QStringLiteral("title")).toString();
        opt.executable = obj.value(QStringLiteral("executable")).toString();
        opt.workingDirectory = obj.value(QStringLiteral("workingDirectory")).toString();
        const QJsonArray argsArr = obj.value(QStringLiteral("arguments")).toArray();
        for (const QJsonValue& a : argsArr)
            opt.arguments.append(a.toString());
        opt.type = obj.value(QStringLiteral("type")).toString();
        opt.isDefault = obj.value(QStringLiteral("isDefault")).toBool();
        options.append(opt);
    }
    return options;
}

} // namespace

LibraryStore::LibraryStore(QObject* parent)
    : QObject(parent)
{
    // upsertGame / setGames / removeGame each save; installs and cover applies fire them in
    // bursts, and every save rewrote the whole indented JSON. Coalesce into one write.
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &LibraryStore::flush);
    if (QCoreApplication::instance())
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
                &LibraryStore::flush);
}

LibraryStore::~LibraryStore()
{
    flush();
}

void LibraryStore::setGames(QVector<LibraryGame> games)
{
    m_games = std::move(games);
    emit gamesChanged();
    save();
}

const LibraryGame* LibraryStore::gameById(const QString& id) const
{
    const QString resolved = repairCatalogEntryId(id);
    for (const auto& game : m_games) {
        if (game.id == resolved || game.id == id)
            return &game;
    }
    return nullptr;
}

static void upsert(QVector<LibraryGame>& games, const LibraryGame& game)
{
    const auto existing = std::find_if(games.begin(), games.end(),
                                       [&](const LibraryGame& item) { return item.id == game.id; });
    if (existing == games.end()) {
        games.append(game);
    } else {
        const bool sourceChanged = existing->sourceId != game.sourceId;
        *existing = game;
        if (sourceChanged)
            existing->platformGameId.clear();
    }
}

void LibraryStore::upsertGame(const LibraryGame& game)
{
    upsert(m_games, game);
    emit gamesChanged();
    save();
}

bool LibraryStore::commitInstalledGame(const LibraryGame& game)
{
    return commitGame(game, {});
}

bool LibraryStore::commitPortableReplacement(const LibraryGame& game, const QString& receipt)
{
    return commitGame(game, receipt);
}

bool LibraryStore::commitGame(const LibraryGame& game, const QString& receipt)
{
    auto next = m_games;
    auto receipts = m_portableReplacementReceipts;
    upsert(next, game);
    if (receipt.isEmpty())
        receipts.remove(repairCatalogEntryId(game.id));
    else
        receipts.insert(repairCatalogEntryId(game.id), receipt);
    if (!write(next, receipts))
        return false;
    m_games = std::move(next);
    m_portableReplacementReceipts = std::move(receipts);
    m_dirty = false;
    m_saveTimer.stop();
    emit gamesChanged();
    return true;
}

QString LibraryStore::portableReplacementReceipt(const QString& gameId) const
{
    return m_portableReplacementReceipts.value(repairCatalogEntryId(gameId));
}

QString LibraryStore::importLocalExecutable(const QString& path)
{
    const QFileInfo selected(path);
    if (!selected.isFile() || !selected.isReadable())
        return {};
    const bool windowsExecutable = selected.suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0;
#if defined(Q_OS_WIN)
    if (!windowsExecutable)
        return {};
#else
    if (!windowsExecutable && !selected.isExecutable())
        return {};
#endif

    const auto canonicalPath = selected.canonicalFilePath();
    if (canonicalPath.isEmpty())
        return {};
    auto identity = canonicalPath;
#if defined(Q_OS_WIN)
    identity = identity.toCaseFolded();
#endif
    const auto hash = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex();
    const QString id = QStringLiteral("local-import-") + QString::fromLatin1(hash);
    if (gameById(id))
        return id;
    for (const auto& game : m_games) {
        const auto existing = QFileInfo(game.executableOverride).canonicalFilePath();
#if defined(Q_OS_WIN)
        if (existing.compare(canonicalPath, Qt::CaseInsensitive) == 0)
#else
        if (existing == canonicalPath)
#endif
            return game.id;
    }

    LibraryGame game;
    game.id = id;
    game.title = selected.completeBaseName();
    game.sourceId = QStringLiteral("local-import");
    game.sourceName = tr("Local import");
    game.installPath = selected.absolutePath();
    game.executableOverride = selected.absoluteFilePath();
    game.autoUpdate = false;
    auto next = m_games;
    next.append(std::move(game));
    if (!write(next, m_portableReplacementReceipts))
        return {};
    m_games = std::move(next);
    m_dirty = false;
    m_saveTimer.stop();
    emit gamesChanged();
    return id;
}

int LibraryStore::importSteamLibraries(const QStringList& libraries)
{
    auto next = m_games;
    QSet<QString> ownedPaths;
    QSet<QString> ownedIds;
    for (const auto& game : std::as_const(m_games)) {
        ownedIds.insert(game.id);
        if (!game.installPath.isEmpty())
            ownedPaths.insert(QDir(game.installPath).canonicalPath());
    }
    static const QRegularExpression field(QStringLiteral(R"acf(^\s*"(appid|name|installdir|StateFlags)"[ \t]+"([^"\r\n]*)")acf"),
                                           QRegularExpression::MultilineOption);
    int added = 0;
    for (const auto& library : libraries) {
        const QDir steamApps(QDir(library).filePath(QStringLiteral("steamapps")));
        const QDir common(steamApps.filePath(QStringLiteral("common")));
        const QString root = common.canonicalPath();
        if (root.isEmpty())
            continue;
        const auto manifests = steamApps.entryList({QStringLiteral("appmanifest_*.acf")}, QDir::Files | QDir::NoSymLinks);
        for (const auto& name : manifests) {
            QFile manifest(steamApps.filePath(name));
            if (!manifest.open(QIODevice::ReadOnly))
                continue;
            QHash<QString, QString> values;
            auto fields = field.globalMatch(QString::fromUtf8(manifest.readAll()));
            while (fields.hasNext()) {
                const auto match = fields.next();
                values.insert(match.captured(1), match.captured(2));
            }
            const QString appId = values.value(QStringLiteral("appid"));
            const QString title = values.value(QStringLiteral("name")).trimmed();
            const QString directory = values.value(QStringLiteral("installdir"));
            bool validAppId = false;
            const uint numericId = appId.toUInt(&validAppId);
            if (!validAppId || !numericId || appId != QString::number(numericId)
                || name != QStringLiteral("appmanifest_%1.acf").arg(appId) || title.isEmpty() || directory.isEmpty()
                || directory.contains(u'/') || directory.contains(u'\\') || directory == "." || directory == ".."
                || (values.value(QStringLiteral("StateFlags")).toUInt() & 4) == 0)
                continue;
            const QFileInfo target(common.filePath(directory));
            const QString path = target.canonicalFilePath();
            const QString id = QStringLiteral("steam-import-") + appId;
            if (!target.isDir() || path != QDir(root).filePath(directory) || ownedPaths.contains(path)
                || ownedIds.contains(id))
                continue;
            LibraryGame game;
            game.id = id;
            game.title = title;
            game.sourceId = QStringLiteral("steam-import");
            game.sourceName = QStringLiteral("Steam");
            game.steamAppId = appId;
            game.installPath = path;
            game.autoUpdate = false;
            next.append(std::move(game));
            ownedPaths.insert(path);
            ownedIds.insert(id);
            ++added;
        }
    }
    if (added == 0 || !write(next, m_portableReplacementReceipts))
        return 0;
    m_games = std::move(next);
    m_dirty = false;
    m_saveTimer.stop();
    emit gamesChanged();
    return added;
}

void LibraryStore::removeGame(const QString& id)
{
    const auto it = std::find_if(m_games.begin(), m_games.end(),
                                 [&](const LibraryGame& game) { return game.id == id; });
    if (it == m_games.end())
        return;
    m_portableReplacementReceipts.remove(repairCatalogEntryId(id));
    m_games.erase(it);
    emit gamesChanged();
    save();
}

void LibraryStore::load()
{
    QFile file(libraryFilePath());
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
        return;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray())
        return;

    QVector<LibraryGame> games;
    QHash<QString, QString> receipts;
    const QJsonArray array = doc.array();
    games.reserve(array.size());
    for (const auto& value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject obj = value.toObject();
        LibraryGame game;
        game.id = obj.value(QStringLiteral("id")).toString();
        game.title = obj.value(QStringLiteral("title")).toString();
        game.coverUrl = obj.value(QStringLiteral("coverUrl")).toString();
        game.sourceId = obj.value(QStringLiteral("sourceId")).toString();
        game.sourceName = obj.value(QStringLiteral("sourceName")).toString();
        game.version = obj.value(QStringLiteral("version")).toString();
        game.installPath = obj.value(QStringLiteral("installPath")).toString();
        game.description = obj.value(QStringLiteral("description")).toString();
        game.genres = obj.value(QStringLiteral("genres")).toString();
        game.sizeLabel = obj.value(QStringLiteral("sizeLabel")).toString();
        game.installKind =
            static_cast<InstallKind>(obj.value(QStringLiteral("installKind")).toInt());
        game.hasUpdate = obj.value(QStringLiteral("hasUpdate")).toBool();
        game.autoUpdate = obj.value(QStringLiteral("autoUpdate")).toBool(true);
        game.uploadDate = obj.value(QStringLiteral("uploadDate")).toString();
        game.magnetUri = obj.value(QStringLiteral("magnetUri")).toString();
        game.downloadPath = obj.value(QStringLiteral("downloadPath")).toString();
        game.libraryId = obj.value(QStringLiteral("libraryId")).toString();
        game.lastPlayedAt = obj.value(QStringLiteral("lastPlayedAt")).toString();
        game.launchArgs = obj.value(QStringLiteral("launchArgs")).toString();
        game.executableOverride = obj.value(QStringLiteral("executableOverride")).toString();
        game.protonId = obj.value(QStringLiteral("protonId")).toString();
        game.steamAppId = obj.value(QStringLiteral("steamAppId")).toString();
        game.platformGameId = obj.value(QStringLiteral("platformGameId")).toString();
        const QString receipt = obj.value(QStringLiteral("portableReplacementReceipt")).toString();
        if (!receipt.isEmpty())
            if (receipt.isEmpty())
        receipts.remove(repairCatalogEntryId(game.id));
    else
        receipts.insert(repairCatalogEntryId(game.id), receipt);
        game.selectedLaunchOptionId = obj.value(QStringLiteral("selectedLaunchOptionId")).toString();
        game.launchOptions = launchOptionsFromJson(obj.value(QStringLiteral("launchOptions")).toArray());
        game.components = componentsFromJson(obj.value(QStringLiteral("components")).toArray());
        games.append(game);
    }
    m_games = std::move(games);
    m_portableReplacementReceipts = std::move(receipts);
    emit gamesChanged();
}

void LibraryStore::save()
{
    m_dirty = true;
    if (!m_saveTimer.isActive())
        m_saveTimer.start();
}

void LibraryStore::flush()
{
    m_saveTimer.stop();
    if (m_dirty && write(m_games, m_portableReplacementReceipts))
        m_dirty = false;
}

bool LibraryStore::write(const QVector<LibraryGame>& games, const QHash<QString, QString>& receipts)
{
    QJsonArray array;
    for (const auto& game : games) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), game.id);
        obj.insert(QStringLiteral("title"), game.title);
        obj.insert(QStringLiteral("coverUrl"), game.coverUrl);
        obj.insert(QStringLiteral("sourceId"), game.sourceId);
        obj.insert(QStringLiteral("sourceName"), game.sourceName);
        obj.insert(QStringLiteral("version"), game.version);
        obj.insert(QStringLiteral("installPath"), game.installPath);
        obj.insert(QStringLiteral("description"), game.description);
        obj.insert(QStringLiteral("genres"), game.genres);
        obj.insert(QStringLiteral("sizeLabel"), game.sizeLabel);
        obj.insert(QStringLiteral("installKind"), static_cast<int>(game.installKind));
        obj.insert(QStringLiteral("hasUpdate"), game.hasUpdate);
        obj.insert(QStringLiteral("autoUpdate"), game.autoUpdate);
        obj.insert(QStringLiteral("uploadDate"), game.uploadDate);
        obj.insert(QStringLiteral("magnetUri"), game.magnetUri);
        obj.insert(QStringLiteral("downloadPath"), game.downloadPath);
        obj.insert(QStringLiteral("libraryId"), game.libraryId);
        obj.insert(QStringLiteral("lastPlayedAt"), game.lastPlayedAt);
        obj.insert(QStringLiteral("launchArgs"), game.launchArgs);
        obj.insert(QStringLiteral("executableOverride"), game.executableOverride);
        obj.insert(QStringLiteral("protonId"), game.protonId);
        obj.insert(QStringLiteral("steamAppId"), game.steamAppId);
        if (!game.platformGameId.isEmpty())
            obj.insert(QStringLiteral("platformGameId"), game.platformGameId);
        const QString receipt = receipts.value(repairCatalogEntryId(game.id));
        if (!receipt.isEmpty())
            obj.insert(QStringLiteral("portableReplacementReceipt"), receipt);
        if (!game.selectedLaunchOptionId.isEmpty())
            obj.insert(QStringLiteral("selectedLaunchOptionId"), game.selectedLaunchOptionId);
        if (!game.launchOptions.isEmpty())
            obj.insert(QStringLiteral("launchOptions"), launchOptionsToJson(game.launchOptions));
        obj.insert(QStringLiteral("components"), componentsToJson(game.components));
        array.append(obj);
    }

    // QSaveFile writes a temp file and renames it: a crash mid-write can't leave a truncated
    // library.json behind.
    QSaveFile file(libraryFilePath());
    const auto data = QJsonDocument(array).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

} // namespace arachnel::core
