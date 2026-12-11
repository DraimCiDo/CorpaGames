#include "core_controller_impl.h"

#include "cloud_save_profile.h"
#include "cloud_save_restore.h"
#include "cloud_save_resolution.h"
#include "cloud_save_snapshot.h"
#include "platform_account.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFutureWatcher>
#include <QHostInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QStandardPaths>
#include <QSaveFile>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>
#include <QtConcurrent>
#include <memory>
#include <utility>

namespace arachnel::core {

struct ConfiguredCloudSave {
    SaveProfile profile;
    QString directory;
    QString settingsKey;
};

namespace {

QString nativeRuntime(const LibraryGame& game, const QVector<GameLaunchOption>& options)
{
#if defined(Q_OS_WIN)
    Q_UNUSED(options)
    return game.isSteamImport() ? QString() : QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    if (game.isSteamImport())
        return {};
    QString executable = game.executableOverride;
    if (executable.isEmpty()) {
        for (const auto& option : options) {
            if (option.id == game.selectedLaunchOptionId || (game.selectedLaunchOptionId.isEmpty() && options.size() == 1)) {
                executable = option.executable;
                break;
            }
        }
    }
    if (!QFileInfo(executable).isFile())
        return {};
    return executable.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)
        ? QStringLiteral("proton") : QStringLiteral("linux");
#else
    Q_UNUSED(game)
    Q_UNUSED(options)
    return {};
#endif
}

QString profileDirectory(const SaveProfile& profile, const LibraryGame& game, const ProtonManager* proton)
{
    const auto& root = profile.root;
    if (root == QLatin1String("install"))
        return checkedSaveDirectory(game.installPath, profile.directory, true);
    if (profile.runtime == QLatin1String("proton")) {
        if (!proton || !portableSavePath(game.id) || game.id.contains(u'/'))
            return {};
        const auto windowsPath = root == QLatin1String("documents") ? QStringLiteral("Documents")
            : root == QLatin1String("roaming") ? QStringLiteral("AppData/Roaming") : QStringLiteral("AppData/Local");
        const auto prefix = game.id + QStringLiteral("/pfx/drive_c/users/steamuser/") + windowsPath;
        return checkedSaveDirectory(proton->compatDataRoot(), prefix + u'/' + profile.directory, true);
    }
    QString anchor;
    if (profile.runtime == QLatin1String("windows")) {
        anchor = root == QLatin1String("documents") ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
            : root == QLatin1String("roaming") ? qEnvironmentVariable("APPDATA") : qEnvironmentVariable("LOCALAPPDATA");
    } else {
        anchor = QStandardPaths::writableLocation(root == QLatin1String("data")
            ? QStandardPaths::GenericDataLocation : QStandardPaths::GenericConfigLocation);
    }
    return checkedSaveDirectory(anchor, profile.directory, true);
}

QString hashKey(const QJsonArray& values)
{
    const auto bytes = QJsonDocument(values).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QJsonValue nullableId(const QString& id)
{
    return id.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(id);
}

QString deviceLabel()
{
    const auto name = QHostInfo::localHostName().trimmed();
    return name.isEmpty() ? QStringLiteral("CorpaGames") : name.left(64);
}

QString cloudSaveRoute(const SaveProfile& profile)
{
    return QStringLiteral("/v1/me/saves/") + profile.gameId + u'/' + profile.slot;
}

bool loopbackHost(const QString& host)
{
    return QHostAddress(host).isLoopback() || host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0;
}

bool validDownloadUrl(const QUrl& url, const QUrl& api)
{
    return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() && !url.hasFragment()
        && (url.scheme() == QLatin1String("https")
            || (url.scheme() == QLatin1String("http") && loopbackHost(url.host()) && loopbackHost(api.host())));
}

constexpr qsizetype maxSaveMetadataBytes = 512 * 1024;

void consumeResponse(QNetworkReply* reply, qsizetype limit, QObject* context,
                     const std::function<void(bool, int, QByteArray)>& done)
{
    auto contents = std::make_shared<QByteArray>();
    const auto read = [reply, contents, limit]() {
        const qsizetype available = reply->bytesAvailable();
        if (available > limit - contents->size()) {
            reply->abort();
            return false;
        }
        if (available > 0)
            contents->append(reply->read(available));
        return true;
    };
    reply->setReadBufferSize(limit + 1);
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [read]() { read(); });
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, contents, read, done]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = reply->error() == QNetworkReply::NoError && read();
        done(ok, status, std::move(*contents));
    });
    QTimer::singleShot(30000, reply, [reply]() {
        if (reply->isRunning())
            reply->abort();
    });
}

} // namespace

ConfiguredCloudSave CoreController::configuredCloudSave(const QString& gameId) const
{
    const auto* game = m_libraryStore.gameById(gameId);
    return game ? configuredCloudSave(*game, m_launchController ? m_launchController->availableLaunchOptions(gameId)
                                                               : game->launchOptions) : ConfiguredCloudSave{};
}

ConfiguredCloudSave CoreController::configuredCloudSave(const LibraryGame& installation, QVector<GameLaunchOption> options) const
{
    const auto* game = &installation;
    const auto& gameId = game->id;
    const auto publicKey = QByteArray::fromBase64(QByteArrayLiteral(CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY), QByteArray::Base64UrlEncoding);
    if (game->platformGameId.isEmpty() || game->installPath.isEmpty() || publicKey.size() != 32)
        return {};
    const auto appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty())
        return {};
    QFile file(QDir(appData).filePath(QStringLiteral("save-profiles.json")));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const auto envelope = file.read(256 * 1024 + 1);
    const auto profiles = verifiedSaveProfiles(envelope, publicKey);
    if (profiles.isEmpty())
        return {};

    LibraryGame runtimeGame = installation;
    if (options.isEmpty() && m_pluginHost) {
        if (auto* plugin = m_pluginHost->plugin(game->sourceId)) {
            options = plugin->launchOptions(installation);
            if (runtimeGame.executableOverride.isEmpty())
                runtimeGame.executableOverride = plugin->launchInfo(installation).executable;
        }
    }
    if (options.isEmpty())
        options = game->launchOptions;
    const auto runtime = nativeRuntime(runtimeGame, options);
    const auto* profile = selectSaveProfile(profiles, {
        game->platformGameId, game->sourceId, game->id, game->version, runtime, game->selectedLaunchOptionId,
    });
    if (!profile)
        return {};
    const auto directory = profileDirectory(*profile, *game, m_protonManager);
    auto settingsKey = QString();
    if (m_platformAccount && m_platformAccount->signedIn()) {
        settingsKey = QStringLiteral("cloudSaves/") + hashKey({
            m_platformAccount->m_apiUrl.toString(), m_platformAccount->profileId(), profile->gameId, profile->source,
            profile->entry, profile->version, runtime, profile->launchOption, profile->slot, profile->root,
            profile->directory, QJsonArray::fromStringList(profile->patterns), game->installPath,
        });
    }
    return {*profile, directory, settingsKey};
}

bool CoreController::preserveInstallationSaves(const LibraryGame& previous, const LibraryGame& next,
                                              const QString& previousRoot)
{
    if (previous.sourceId != next.sourceId || previous.id != next.id || previousRoot.isEmpty())
        return true;
    LibraryGame sourceGame = previous;
    const auto relocate = [&previous, &previousRoot](const QString& path) {
        const auto relative = QDir(previous.installPath).relativeFilePath(path);
        return portableSavePath(relative) ? QDir(previousRoot).filePath(relative) : path;
    };
    sourceGame.installPath = previousRoot;
    if (!sourceGame.executableOverride.isEmpty())
        sourceGame.executableOverride = relocate(sourceGame.executableOverride);
    for (auto& option : sourceGame.launchOptions)
        option.executable = relocate(option.executable);
    const auto source = configuredCloudSave(sourceGame);
    const auto target = configuredCloudSave(next);
    if (source.profile.slot.isEmpty() || source.profile.root != QLatin1String("install"))
        return true;
    const bool compatible = target.profile.slot == source.profile.slot && target.profile.root == QLatin1String("install")
        && source.profile.runtime == target.profile.runtime && source.profile.gameId == target.profile.gameId;
    if (!cloudSavePlainEntry(previousRoot) || !cloudSavePlainEntry(next.installPath))
        return false;
    QString directory = QFileInfo(previousRoot).canonicalFilePath();
    if (directory.isEmpty() || !cloudSavePlainEntry(directory))
        return false;
    for (const auto& part : source.profile.directory.split(u'/')) {
        directory = QDir(directory).filePath(part);
        const QFileInfo entry(directory);
        if (!entry.exists() && !entry.isSymLink() && !entry.isJunction())
            return true;
        if (!entry.isDir() || !cloudSavePlainEntry(directory))
            return false;
    }
    QString destination = QFileInfo(next.installPath).canonicalFilePath();
    if (destination.isEmpty() || !cloudSavePlainEntry(destination))
        return false;
    if (!compatible) {
        const auto result = migrateInstallationSaveDirectory(directory,
            QDir(next.installPath).filePath(source.profile.directory), source.profile.patterns, source.profile.patterns,
            QFileInfo(next.installPath).absolutePath(), true);
        if (result == QLatin1String("backed_up"))
            showNotice(QCoreApplication::translate("Core", "Local saves for %1 were backed up in the library folder. Transfer them manually for this build.").arg(next.title));
        return result == QLatin1String("backed_up") || result == QLatin1String("empty");
    }
    const auto parts = target.profile.directory.split(u'/');
    for (qsizetype index = 0; index < parts.size() - 1; ++index) {
        destination = QDir(destination).filePath(parts[index]);
        const QFileInfo entry(destination);
        if (!entry.exists() && !entry.isSymLink() && !entry.isJunction() && !QDir().mkdir(destination))
            return false;
        if (!QFileInfo(destination).isDir() || !cloudSavePlainEntry(destination))
            return false;
    }
    destination = checkedSaveDirectory(next.installPath, target.profile.directory, true);
    if (destination.isEmpty())
        return false;
    const auto result = migrateInstallationSaveDirectory(directory, destination, source.profile.patterns, target.profile.patterns, QFileInfo(next.installPath).absolutePath());
    return result == QLatin1String("empty") || result == QLatin1String("unchanged")
        || result == QLatin1String("restored") || result == QLatin1String("restored_backup");
}

QVariantMap CoreController::cloudSaveInfo(const QString& gameId) const
{
    const auto selection = configuredCloudSave(gameId);
    const bool canRefresh = m_platformAccount && m_platformAccount->configured()
        && QByteArray::fromBase64(QByteArrayLiteral(CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY), QByteArray::Base64UrlEncoding).size() == 32;
    if (selection.profile.slot.isEmpty())
        return {{QStringLiteral("canRefresh"), canRefresh}};
    QSettings settings;
    return {
        {QStringLiteral("supported"), true},
        {QStringLiteral("canRefresh"), canRefresh},
        {QStringLiteral("ready"), QFileInfo(selection.directory).isDir()},
        {QStringLiteral("canRestore"), !selection.directory.isEmpty()},
        {QStringLiteral("scope"), selection.settingsKey},
        {QStringLiteral("pending"), !selection.settingsKey.isEmpty()
             && settings.value(selection.settingsKey + QStringLiteral("/automaticPending")).toBool()},
        {QStringLiteral("paused"), !selection.settingsKey.isEmpty()
             && settings.value(selection.settingsKey + QStringLiteral("/automaticPaused")).toBool()},
        {QStringLiteral("enabled"), !selection.settingsKey.isEmpty()
             && settings.value(selection.settingsKey + QStringLiteral("/enabled")).toBool()},
        {QStringLiteral("busy"), !m_cloudSaveBusyGame.isEmpty()},
        {QStringLiteral("canRestart"), !selection.settingsKey.isEmpty()
             && settings.contains(selection.settingsKey + QStringLiteral("/observedGeneration"))},
    };
}

void CoreController::refreshCloudSaveProfiles()
{
    const auto key = QByteArray::fromBase64(QByteArrayLiteral(CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY),
                                          QByteArray::Base64UrlEncoding);
    if (!m_platformAccount || !m_platformAccount->configured() || key.size() != 32 || m_cloudSaveProfilesBusy)
        return;
    if (!m_cloudSaveBusyGame.isEmpty() || !m_cloudLaunchGame.isEmpty() || gameRunning() || m_runtimeSetupInProgress) {
        emit cloudSaveProfilesChanged(QStringLiteral("deferred"));
        return;
    }
    const auto appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty())
        return;
    m_cloudSaveProfilesBusy = true;
    emit cloudSaveProfilesChanged(QStringLiteral("loading"));
    auto* reply = m_platformAccount->m_network.get(m_platformAccount->apiRequest(QStringLiteral("/v1/saves/profiles"), false));
    consumeResponse(reply, 256 * 1024, this, [this, key, appData](bool ok, int code, QByteArray bytes) {
        m_cloudSaveProfilesBusy = false;
        if (!ok || code != 200 || !parseVerifiedSaveProfiles(bytes, key)) {
            emit cloudSaveProfilesChanged(QStringLiteral("unavailable"));
            return;
        }
        if (!m_cloudSaveBusyGame.isEmpty() || !m_cloudLaunchGame.isEmpty() || gameRunning() || m_runtimeSetupInProgress) {
            emit cloudSaveProfilesChanged(QStringLiteral("deferred"));
            return;
        }
        QSaveFile file(QDir(appData).filePath(QStringLiteral("save-profiles.json")));
        if (!QDir().mkpath(appData) || !file.open(QIODevice::WriteOnly)
            || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
            || file.write(bytes) != bytes.size() || !file.commit()) {
            emit cloudSaveProfilesChanged(QStringLiteral("unavailable"));
            return;
        }
        emit cloudSaveProfilesChanged(QStringLiteral("updated"));
    });
}

void CoreController::setCloudSaveEnabled(const QString& gameId, bool enabled)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || !m_cloudSaveBusyGame.isEmpty())
        return;
    QSettings settings;
    const auto key = selection.settingsKey + QStringLiteral("/enabled");
    const auto previous = settings.value(key).toBool();
    settings.setValue(key, enabled);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        settings.setValue(key, previous);
        emit cloudSaveChanged(gameId, QStringLiteral("settings_failed"));
        return;
    }
    emit cloudSaveChanged(gameId, {});
}

void CoreController::uploadCloudSave(const QString& gameId, bool afterReset)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || !QFileInfo(selection.directory).isDir() || !m_cloudSaveBusyGame.isEmpty())
        return;
    if (gameRunning() || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;
    const auto token = m_platformAccount->m_accessToken;
    const auto complete = [this, gameId, key = selection.settingsKey](const QString& status) {
        QSettings settings;
        bool changed = false;
        if (status == QLatin1String("published") || status == QLatin1String("unchanged")
            || status == QLatin1String("conflict_saved") || status == QLatin1String("empty")) {
            settings.remove(key + QStringLiteral("/automaticPending"));
            settings.setValue(key + QStringLiteral("/automaticPaused"), status == QLatin1String("conflict_saved"));
            changed = true;
        } else if (status == QLatin1String("generation_changed") || status == QLatin1String("limit")
                   || status == QLatin1String("unsafe") || status == QLatin1String("version_deleted")) {
            settings.setValue(key + QStringLiteral("/automaticPaused"), true);
            changed = true;
        }
        if (changed)
            settings.sync();
        m_cloudSaveBusyGame.clear();
        emit cloudSaveChanged(gameId, changed && settings.status() != QSettings::NoError
            ? QStringLiteral("settings_failed") : status);
    };
    m_cloudSaveBusyGame = gameId;
    emit cloudSaveChanged(gameId, QStringLiteral("capturing"));
    auto* watcher = new QFutureWatcher<SaveSnapshot>(this);
    connect(watcher, &QFutureWatcher<SaveSnapshot>::finished, this, [this, watcher, selection, gameId, afterReset, token, complete]() {
        const auto snapshot = watcher->result();
        watcher->deleteLater();
        const auto current = configuredCloudSave(gameId);
        if (!m_platformAccount || m_platformAccount->m_accessToken != token || gameRunning()
            || current.settingsKey != selection.settingsKey || current.directory != selection.directory) {
            complete(QStringLiteral("cancelled"));
            return;
        }
        if (snapshot.status != QLatin1String("ready")) {
            complete(snapshot.status);
            return;
        }
        QSettings settings;
        settings.beginGroup(selection.settingsKey);
        if (!settings.value(QStringLiteral("enabled")).toBool()
            || (afterReset && !settings.contains(QStringLiteral("observedGeneration")))) {
            complete(QStringLiteral("cancelled"));
            return;
        }
        const auto device = deviceLabel();
        const auto content = QJsonDocument(snapshot.files).toJson(QJsonDocument::Compact);
        const auto contentHash = hashKey({device, QString::fromLatin1(
            QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex())});
        const bool repeat = !afterReset && settings.value(QStringLiteral("lastContentHash")).toString() == contentHash;
        const auto generation = settings.value(afterReset ? QStringLiteral("observedGeneration")
            : repeat ? QStringLiteral("lastSentGeneration") : QStringLiteral("generation")).toString();
        const auto base = afterReset ? QString()
            : settings.value(repeat ? QStringLiteral("lastSentBase") : QStringLiteral("baseRevision")).toString();
        const auto fingerprint = hashKey({generation, base, contentHash});
        QString id = repeat ? settings.value(QStringLiteral("lastRevisionId")).toString() : QString();
        if (id.isEmpty()) {
            id = settings.value(QStringLiteral("pendingFingerprint")).toString() == fingerprint
                ? settings.value(QStringLiteral("pendingId")).toString() : QString();
            if (id.isEmpty())
                id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        }
        settings.setValue(QStringLiteral("pendingId"), id);
        settings.setValue(QStringLiteral("pendingFingerprint"), fingerprint);
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            complete(QStringLiteral("unavailable"));
            return;
        }

        const auto route = cloudSaveRoute(selection.profile) + QStringLiteral("/versions/") + id;
        const auto manifestRevision = settings.value(QStringLiteral("deltaRevision")).toString();
        const bool canReuse = (!base.isEmpty() && manifestRevision == base) || (repeat && manifestRevision == id);
        const auto baseManifest = canReuse
            ? QJsonDocument::fromJson(settings.value(QStringLiteral("deltaManifest")).toByteArray()).array() : QJsonArray();
        const auto uploadFiles = cloudSaveUploadFiles(snapshot.files, baseManifest);
        QJsonArray manifest;
        for (const auto& entry : snapshot.files) {
            auto file = entry.toObject();
            file.remove(QStringLiteral("data"));
            manifest.append(file);
        }
        const auto savedManifest = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
        const QJsonObject body{{QStringLiteral("generation"), nullableId(generation)},
                               {QStringLiteral("baseRevision"), nullableId(base)},
                               {QStringLiteral("device"), device}, {QStringLiteral("files"), uploadFiles}};
        auto request = m_platformAccount->apiRequest(route);
        request.setTransferTimeout(30000);
        auto* reply = m_platformAccount->m_network.put(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::uploadProgress, this, [this, gameId, token](qint64 sent, qint64 total) {
            if (m_platformAccount->m_accessToken == token && m_cloudSaveBusyGame == gameId
                && total > 0 && sent >= 0 && sent <= total)
                emit cloudSaveTransferProgress(gameId, sent, total);
        });
        emit cloudSaveChanged(gameId, QStringLiteral("uploading"));
        consumeResponse(reply, maxSaveMetadataBytes, this,
                        [this, selection, gameId, token, id, generation, base, contentHash, savedManifest, afterReset, repeat, complete](bool ok, int code, QByteArray bytes) {
            const auto current = configuredCloudSave(gameId);
            if (m_platformAccount->m_accessToken != token || current.settingsKey != selection.settingsKey
                || current.directory != selection.directory || gameRunning()) {
                complete(QStringLiteral("cancelled"));
                return;
            }
            const auto response = QJsonDocument::fromJson(bytes).object();
            const auto status = response.value(QStringLiteral("status")).toString();
            const auto revision = response.value(QStringLiteral("revision")).toObject().value(QStringLiteral("id")).toString();
            QSettings settings;
            settings.beginGroup(selection.settingsKey);
            if ((ok && code == 200 && status == QLatin1String("published") && revision == id)
                || (code == 409 && status == QLatin1String("conflict_saved") && revision == id)) {
                settings.setValue(QStringLiteral("generation"), generation);
                if (code == 200) {
                    settings.setValue(QStringLiteral("baseRevision"), id);
                    settings.setValue(QStringLiteral("deltaRevision"), id);
                    settings.setValue(QStringLiteral("deltaManifest"), savedManifest);
                } else if (afterReset)
                    settings.remove(QStringLiteral("baseRevision"));
                settings.setValue(QStringLiteral("lastContentHash"), contentHash);
                settings.setValue(QStringLiteral("lastRevisionId"), id);
                settings.setValue(QStringLiteral("lastSentBase"), base);
                settings.setValue(QStringLiteral("lastSentGeneration"), generation);
                settings.remove(QStringLiteral("observedGeneration"));
                settings.remove(QStringLiteral("pendingId"));
                settings.remove(QStringLiteral("pendingFingerprint"));
                settings.sync();
                if (settings.status() != QSettings::NoError) {
                    complete(QStringLiteral("settings_failed"));
                    return;
                }
                complete(repeat && code == 200 ? QStringLiteral("unchanged") : status);
                return;
            }
            if (code == 409 && status == QLatin1String("generation_changed")) {
                const auto serverGeneration = QUuid::fromString(response.value(QStringLiteral("generation")).toString());
                if (!serverGeneration.isNull())
                    settings.setValue(QStringLiteral("observedGeneration"), serverGeneration.toString(QUuid::WithoutBraces));
                complete(QStringLiteral("generation_changed"));
                return;
            }
            if (code == 409 && status == QLatin1String("version_deleted")) {
                settings.remove(QStringLiteral("lastContentHash"));
                settings.remove(QStringLiteral("pendingId"));
                settings.remove(QStringLiteral("pendingFingerprint"));
                complete(status);
                return;
            }
            if (code == 409 && status == QLatin1String("base_not_found")) {
                settings.remove(QStringLiteral("deltaRevision"));
                settings.remove(QStringLiteral("deltaManifest"));
            }
            complete(code == 413 ? QStringLiteral("limit") : QStringLiteral("unavailable"));
        });
    });
    watcher->setFuture(QtConcurrent::run([selection]() {
        return captureCloudSave(selection.directory, selection.profile.patterns);
    }));
}

bool CoreController::prepareCloudSaveLaunch(const QString& gameId)
{
    if (m_cloudSaveBusyGame == gameId && !m_cloudSaveRestoring) {
        showNotice(QCoreApplication::translate("Core", "Wait for the cloud save operation to finish"));
        return false;
    }
    if (m_cloudSaveRestoring) {
        showNotice(QCoreApplication::translate("Core", "Wait for cloud save recovery to finish"));
        return false;
    }
    const auto selection = configuredCloudSave(gameId);
    if (!selection.directory.isEmpty() && !recoverCloudSaveDirectory(selection.directory)) {
        showNotice(QCoreApplication::translate("Core", "Could not recover the local save folder"));
        return false;
    }
    return true;
}

bool CoreController::checkCloudSaveBeforeLaunch(const QString& gameId, const QString& optionId)
{
    if (!m_cloudLaunchGame.isEmpty() || m_runtimeSetupInProgress || gameRunning())
        return false;
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty()
        || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return true;
    if (!prepareCloudSaveLaunch(gameId) || !m_cloudSaveBusyGame.isEmpty())
        return false;
    m_cloudLaunchGame = gameId;
    m_cloudLaunchOption = optionId;
    m_cloudLaunchScope = selection.settingsKey;
    m_cloudLaunchHead.clear();
    m_cloudSaveBusyGame = gameId;
    const auto token = m_platformAccount->m_accessToken;
    emit cloudSaveChanged(gameId, QStringLiteral("checking_before_launch"));
    auto* reply = m_platformAccount->m_network.get(m_platformAccount->apiRequest(cloudSaveRoute(selection.profile), false));
    consumeResponse(reply, maxSaveMetadataBytes, this,
                    [this, gameId, token, key = selection.settingsKey](bool ok, int code, QByteArray bytes) {
        m_cloudSaveBusyGame.clear();
        if (m_platformAccount->m_accessToken != token || configuredCloudSave(gameId).settingsKey != key) {
            resolveCloudSaveLaunch(false);
            emit cloudSaveChanged(gameId, QStringLiteral("cancelled"));
            return;
        }
        const auto history = QJsonDocument::fromJson(bytes).object();
        const auto head = history.value(QStringLiteral("head"));
        const auto generation = history.value(QStringLiteral("generation"));
        const bool valid = history.value(QStringLiteral("versions")).isArray()
            && (head.isNull() || !QUuid(head.toString()).isNull())
            && (generation.isNull() || !QUuid(generation.toString()).isNull());
        if (!ok || code != 200 || !valid) {
            emit cloudSaveLaunchChoice(gameId, QStringLiteral("offline"), false);
            return;
        }
        emit cloudSaveHistoryChanged(gameId, history.toVariantMap());
        m_cloudLaunchHead = head.toString();
        QSettings settings;
        const bool sameGeneration = settings.value(key + QStringLiteral("/generation")).toString() == generation.toString();
        const bool sameHead = settings.value(key + QStringLiteral("/baseRevision")).toString() == head.toString();
        const bool paused = settings.value(key + QStringLiteral("/automaticPaused")).toBool();
        if (sameGeneration && sameHead && !paused) {
            resolveCloudSaveLaunch(true);
            return;
        }
        emit cloudSaveLaunchChoice(gameId, QStringLiteral("cloud_changed"), !m_cloudLaunchHead.isEmpty());
    });
    return false;
}

void CoreController::resolveCloudSaveLaunch(bool useLocal)
{
    const auto game = std::exchange(m_cloudLaunchGame, {});
    const auto option = std::exchange(m_cloudLaunchOption, {});
    const auto scope = std::exchange(m_cloudLaunchScope, {});
    m_cloudLaunchHead.clear();
    m_cloudLaunchRestoring = false;
    if (game.isEmpty())
        return;
    if (useLocal && configuredCloudSave(game).settingsKey == scope
        && QSettings().value(scope + QStringLiteral("/enabled")).toBool()) {
        emit cloudSaveChanged(game, {});
        launchPreparedGame(game, option);
    } else {
        emit cloudSaveChanged(game, QStringLiteral("cancelled"));
    }
}

void CoreController::restoreCloudSaveAndLaunch()
{
    const auto game = m_cloudLaunchGame;
    if (game.isEmpty() || m_cloudLaunchHead.isEmpty() || m_cloudLaunchRestoring
        || !m_cloudSaveBusyGame.isEmpty())
        return;
    const auto selection = configuredCloudSave(game);
    if (selection.settingsKey != m_cloudLaunchScope || selection.directory.isEmpty()) {
        resolveCloudSaveLaunch(false);
        return;
    }
    m_cloudLaunchRestoring = true;
    restoreCloudSave(game, m_cloudLaunchHead);
    if (!m_cloudSaveRestoring) {
        resolveCloudSaveLaunch(false);
        showNotice(QCoreApplication::translate("Core", "Could not restore cloud saves. Launch was cancelled."));
    }
}

void CoreController::rememberCloudSaveSession(const QString& gameId)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty())
        return;
    QSettings settings;
    const auto key = selection.settingsKey;
    if (!settings.value(key + QStringLiteral("/enabled")).toBool())
        return;
    settings.setValue(key + QStringLiteral("/automaticPending"), true);
    settings.sync();
    emit cloudSaveChanged(gameId, settings.status() == QSettings::NoError ? QString() : QStringLiteral("settings_failed"));
}

void CoreController::retryCloudSaveUploads()
{
    if (!m_platformAccount || !m_platformAccount->signedIn() || gameRunning()
        || m_runtimeSetupInProgress || !m_cloudSaveBusyGame.isEmpty() || !m_cloudLaunchGame.isEmpty())
        return;
    QSettings settings;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    for (const auto& game : m_libraryStore.games()) {
        const auto selection = configuredCloudSave(game.id);
        const auto key = selection.settingsKey;
        if (key.isEmpty() || !settings.value(key + QStringLiteral("/enabled")).toBool()
            || !settings.value(key + QStringLiteral("/automaticPending")).toBool()
            || settings.value(key + QStringLiteral("/automaticPaused")).toBool())
            continue;
        const auto last = settings.value(key + QStringLiteral("/lastAutomaticAttempt")).toLongLong();
        if (last <= now && now - last < 55000)
            continue;
        settings.setValue(key + QStringLiteral("/lastAutomaticAttempt"), now);
        uploadCloudSave(game.id);
        if (!m_cloudSaveBusyGame.isEmpty())
            return;
    }
}

void CoreController::loadCloudSaveHistory(const QString& gameId)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || !m_cloudSaveBusyGame.isEmpty()
        || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;

    const auto token = m_platformAccount->m_accessToken;
    m_cloudSaveBusyGame = gameId;
    emit cloudSaveChanged(gameId, QStringLiteral("loading_history"));
    auto* reply = m_platformAccount->m_network.get(m_platformAccount->apiRequest(cloudSaveRoute(selection.profile), false));
    consumeResponse(reply, maxSaveMetadataBytes, this, [this, gameId, key = selection.settingsKey, token](bool ok, int code, QByteArray bytes) {
        m_cloudSaveBusyGame.clear();
        const auto response = QJsonDocument::fromJson(bytes).object();
        if (m_platformAccount->m_accessToken != token || configuredCloudSave(gameId).settingsKey != key) {
            emit cloudSaveChanged(gameId, QStringLiteral("cancelled"));
            return;
        }
        if (!ok || code != 200 || !response.value(QStringLiteral("versions")).isArray()) {
            emit cloudSaveHistoryChanged(gameId, {});
            emit cloudSaveChanged(gameId, QStringLiteral("history_failed"));
            return;
        }
        emit cloudSaveHistoryChanged(gameId, response.toVariantMap());
        emit cloudSaveChanged(gameId, QStringLiteral("history_ready"));
    });
}

void CoreController::deleteCloudSaveVersion(const QString& gameId, const QString& revisionId, const QString& generation)
{
    const auto selection = configuredCloudSave(gameId);
    const auto revision = QUuid::fromString(revisionId);
    const auto epoch = QUuid::fromString(generation);
    if (selection.settingsKey.isEmpty() || revision.isNull() || (!generation.isEmpty() && epoch.isNull())
        || !m_cloudSaveBusyGame.isEmpty() || !m_cloudLaunchGame.isEmpty()
        || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;
    const auto token = m_platformAccount->m_accessToken;
    const auto id = revision.toString(QUuid::WithoutBraces);
    auto request = m_platformAccount->apiRequest(cloudSaveRoute(selection.profile) + QStringLiteral("/versions/") + id, false);
    if (!epoch.isNull()) {
        auto url = request.url();
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("generation"), epoch.toString(QUuid::WithoutBraces));
        url.setQuery(query);
        request.setUrl(url);
    }
    m_cloudSaveBusyGame = gameId;
    emit cloudSaveChanged(gameId, QStringLiteral("deleting_version"));
    auto* reply = m_platformAccount->m_network.deleteResource(request);
    consumeResponse(reply, maxSaveMetadataBytes, this,
                    [this, gameId, token, key = selection.settingsKey](bool ok, int code, QByteArray bytes) {
        m_cloudSaveBusyGame.clear();
        if (m_platformAccount->m_accessToken != token || configuredCloudSave(gameId).settingsKey != key) {
            emit cloudSaveChanged(gameId, QStringLiteral("cancelled"));
            return;
        }
        const auto status = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("status")).toString();
        if (ok && code == 200 && status == QLatin1String("deleted")) {
            emit cloudSaveChanged(gameId, QStringLiteral("deleted_version"));
            showNotice(QCoreApplication::translate("Core", "The cloud save version was deleted."));
            loadCloudSaveHistory(gameId);
            return;
        }
        emit cloudSaveChanged(gameId, code == 409 ? QStringLiteral("delete_conflict") : QStringLiteral("delete_failed"));
        showNotice(code == 409
            ? QCoreApplication::translate("Core", "The cloud save changed. Refresh the versions before deleting.")
            : QCoreApplication::translate("Core", "Could not delete the cloud save version."));
        if (code == 409 || code == 404)
            loadCloudSaveHistory(gameId);
    });
}

void CoreController::useCloudSaveVersion(const QString& gameId, const QString& revisionId,
                                        const QString& generation, const QString& head)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || selection.directory.isEmpty()
        || !m_cloudSaveBusyGame.isEmpty() || !m_cloudLaunchGame.isEmpty()
        || gameRunning() || m_runtimeSetupInProgress
        || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;
    const auto token = m_platformAccount->m_accessToken;
    m_cloudSaveBusyGame = gameId;
    m_cloudSaveRestoring = true;
    emit cloudSaveChanged(gameId, QStringLiteral("selecting_version"));
    resolveCloudSaveVersion(m_platformAccount->m_network,
        m_platformAccount->apiRequest(cloudSaveRoute(selection.profile)), selection.settingsKey,
        {revisionId, generation, head, deviceLabel()}, this,
        [this, selection, gameId, token](const CloudSaveResolutionResult& result) {
            m_cloudSaveBusyGame.clear();
            m_cloudSaveRestoring = false;
            const auto current = configuredCloudSave(gameId);
            if (m_platformAccount->m_accessToken != token || current.settingsKey != selection.settingsKey
                || current.directory != selection.directory || gameRunning() || m_runtimeSetupInProgress
                || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool()) {
                emit cloudSaveChanged(gameId, QStringLiteral("cancelled"));
                return;
            }
            if (result.status == QLatin1String("selected") || result.status == QLatin1String("selection_conflict")
                || result.status == QLatin1String("selection_missing"))
                emit cloudSaveHistoryChanged(gameId, {});
            if (result.status == QLatin1String("selected")) {
                restoreCloudSave(gameId, result.revision);
                return;
            }
            emit cloudSaveChanged(gameId, result.status);
        });
}

void CoreController::restoreCloudSave(const QString& gameId, const QString& revisionId)
{
    const auto selection = configuredCloudSave(gameId);
    const auto revision = QUuid::fromString(revisionId);
    if (selection.settingsKey.isEmpty() || selection.directory.isEmpty() || revision.isNull()
        || !m_cloudSaveBusyGame.isEmpty() || gameRunning() || m_runtimeSetupInProgress
        || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;
    QSettings settings;
    settings.setValue(selection.settingsKey + QStringLiteral("/automaticPaused"), true);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        emit cloudSaveChanged(gameId, QStringLiteral("settings_failed"));
        return;
    }
    const auto id = revision.toString(QUuid::WithoutBraces);
    const auto token = m_platformAccount->m_accessToken;
    const auto complete = [this, gameId](const QString& status) {
        m_cloudSaveRestoring = false;
        m_cloudSaveBusyGame.clear();
        const bool continueLaunch = m_cloudLaunchRestoring && m_cloudLaunchGame == gameId;
        emit cloudSaveChanged(gameId, status);
        if (continueLaunch) {
            const bool restored = status == QLatin1String("restored") || status == QLatin1String("restored_backup");
            resolveCloudSaveLaunch(restored);
            if (!restored)
                showNotice(QCoreApplication::translate("Core", "Could not restore cloud saves. Launch was cancelled."));
        }
    };
    const auto stillSelected = [this, gameId, selection, token]() {
        const auto current = configuredCloudSave(gameId);
        return m_platformAccount->m_accessToken == token && !gameRunning() && !m_runtimeSetupInProgress
            && current.directory == selection.directory && current.settingsKey == selection.settingsKey;
    };
    m_cloudSaveRestoring = true;
    m_cloudSaveBusyGame = gameId;
    emit cloudSaveChanged(gameId, QStringLiteral("downloading_save"));
    auto request = m_platformAccount->apiRequest(cloudSaveRoute(selection.profile) + QStringLiteral("/versions/") + id, false);
    auto* reply = m_platformAccount->m_network.get(request);
    consumeResponse(reply, maxSaveMetadataBytes, this,
                    [this, gameId, id, selection, stillSelected, complete](bool ok, int code, QByteArray details) {
        if (!stillSelected()) {
            complete(QStringLiteral("cancelled"));
            return;
        }
        const auto metadata = QJsonDocument::fromJson(details).object();
        if (!ok || code != 200) {
            complete(QStringLiteral("download_failed"));
            return;
        }
        const auto manifest = metadata.value(QStringLiteral("manifest")).toArray();
        const auto size = metadata.value(QStringLiteral("size")).toInteger(-1);
        const auto generation = metadata.value(QStringLiteral("generation"));
        const QUrl url(metadata.value(QStringLiteral("downloadUrl")).toString(), QUrl::StrictMode);
        if (metadata.value(QStringLiteral("id")).toString() != id || manifest.isEmpty() || manifest.size() > 256
            || size < 0 || size > cloudSaveMaxBytes || (!generation.isNull() && QUuid(generation.toString()).isNull())
            || !validDownloadUrl(url, m_platformAccount->m_apiUrl)) {
            complete(QStringLiteral("invalid_cloud_save"));
            return;
        }

        QNetworkRequest download(url);
        download.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        download.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        download.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        download.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        download.setTransferTimeout(15000);
        auto* network = new QNetworkAccessManager(this);
        auto* object = network->get(download);
        connect(object, &QNetworkReply::downloadProgress, this, [this, gameId, size, stillSelected](qint64 received, qint64) {
            if (stillSelected() && received >= 0 && received <= size)
                emit cloudSaveTransferProgress(gameId, received, size);
        });
        consumeResponse(object, size, this,
                        [this, gameId, id, selection, manifest, size, generation, stillSelected, complete, network](
                             bool ok, int code, QByteArray bytes) {
            network->deleteLater();
            if (!stillSelected()) {
                complete(QStringLiteral("cancelled"));
                return;
            }
            if (!ok || code != 200 || bytes.size() != size) {
                complete(QStringLiteral("download_failed"));
                return;
            }
            const auto files = verifyCloudSave(manifest, bytes, selection.profile.patterns);
            if (!files) {
                complete(QStringLiteral("invalid_cloud_save"));
                return;
            }
            emit cloudSaveChanged(gameId, QStringLiteral("applying_save"));
            auto* watcher = new QFutureWatcher<QString>(this);
            const auto cancelled = std::make_shared<std::atomic_bool>(false);
            const auto checkSelection = [stillSelected, cancelled]() {
                if (!stillSelected())
                    cancelled->store(true);
            };
            connect(m_platformAccount, &PlatformAccount::stateChanged, watcher, checkSelection);
            connect(&m_libraryStore, &LibraryStore::gamesChanged, watcher, checkSelection);
            connect(watcher, &QFutureWatcher<QString>::finished, this, [watcher, selection, generation, id, complete]() {
                auto status = watcher->result();
                watcher->deleteLater();
                if (status == QLatin1String("restored") || status == QLatin1String("restored_backup")) {
                    QSettings settings;
                    settings.beginGroup(selection.settingsKey);
                    settings.setValue(QStringLiteral("generation"), generation.toString());
                    settings.setValue(QStringLiteral("baseRevision"), id);
                    settings.remove(QStringLiteral("automaticPending"));
                    settings.remove(QStringLiteral("automaticPaused"));
                    for (const auto* key : {"observedGeneration", "pendingId", "pendingFingerprint", "lastContentHash"})
                        settings.remove(QString::fromLatin1(key));
                    settings.sync();
                    if (settings.status() != QSettings::NoError) {
                        settings.setValue(QStringLiteral("automaticPaused"), true);
                        status = QStringLiteral("settings_failed");
                    }
                }
                complete(status);
            });
            watcher->setFuture(QtConcurrent::run([selection, files = *files, cancelled]() {
                return restoreCloudSaveDirectory(selection.directory, files, selection.profile.patterns, cancelled.get());
            }));
        });
    });
}

} // namespace arachnel::core
