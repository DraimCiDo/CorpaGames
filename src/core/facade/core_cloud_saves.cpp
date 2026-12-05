#include "core_controller_impl.h"

#include "cloud_save_profile.h"
#include "cloud_save_snapshot.h"
#include "platform_account.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFutureWatcher>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrent>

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
        return checkedSaveDirectory(game.installPath, profile.directory);
    if (profile.runtime == QLatin1String("proton")) {
        if (!proton || !portableSavePath(game.id) || game.id.contains(u'/'))
            return {};
        const auto windowsPath = root == QLatin1String("documents") ? QStringLiteral("Documents")
            : root == QLatin1String("roaming") ? QStringLiteral("AppData/Roaming") : QStringLiteral("AppData/Local");
        const auto prefix = game.id + QStringLiteral("/pfx/drive_c/users/steamuser/") + windowsPath;
        return checkedSaveDirectory(proton->compatDataRoot(), prefix + u'/' + profile.directory);
    }
    QString anchor;
    if (profile.runtime == QLatin1String("windows")) {
        anchor = root == QLatin1String("documents") ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
            : root == QLatin1String("roaming") ? qEnvironmentVariable("APPDATA") : qEnvironmentVariable("LOCALAPPDATA");
    } else {
        anchor = QStandardPaths::writableLocation(root == QLatin1String("data")
            ? QStandardPaths::GenericDataLocation : QStandardPaths::GenericConfigLocation);
    }
    return checkedSaveDirectory(anchor, profile.directory);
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

} // namespace

ConfiguredCloudSave CoreController::configuredCloudSave(const QString& gameId) const
{
    const auto publicKey = QByteArray::fromBase64(QByteArrayLiteral(CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY), QByteArray::Base64UrlEncoding);
    const auto* game = m_libraryStore.gameById(gameId);
    if (!game || game->platformGameId.isEmpty() || game->installPath.isEmpty() || publicKey.size() != 32)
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

    const auto options = m_launchController ? m_launchController->availableLaunchOptions(gameId) : game->launchOptions;
    const auto runtime = nativeRuntime(*game, options);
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

QVariantMap CoreController::cloudSaveInfo(const QString& gameId) const
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.profile.slot.isEmpty())
        return {};
    QSettings settings;
    return {
        {QStringLiteral("supported"), true},
        {QStringLiteral("ready"), !selection.directory.isEmpty()},
        {QStringLiteral("enabled"), !selection.settingsKey.isEmpty()
             && settings.value(selection.settingsKey + QStringLiteral("/enabled")).toBool()},
        {QStringLiteral("busy"), !m_cloudSaveBusyGame.isEmpty()},
        {QStringLiteral("canRestart"), !selection.settingsKey.isEmpty()
             && settings.contains(selection.settingsKey + QStringLiteral("/observedGeneration"))},
    };
}

void CoreController::setCloudSaveEnabled(const QString& gameId, bool enabled)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || !m_cloudSaveBusyGame.isEmpty())
        return;
    QSettings settings;
    settings.setValue(selection.settingsKey + QStringLiteral("/enabled"), enabled);
    emit cloudSaveChanged(gameId, {});
}

void CoreController::uploadCloudSave(const QString& gameId, bool afterReset)
{
    const auto selection = configuredCloudSave(gameId);
    if (selection.settingsKey.isEmpty() || selection.directory.isEmpty() || !m_cloudSaveBusyGame.isEmpty())
        return;
    if (gameRunning() || !QSettings().value(selection.settingsKey + QStringLiteral("/enabled")).toBool())
        return;
    const auto token = m_platformAccount->m_accessToken;
    const auto complete = [this, gameId](const QString& status) {
        m_cloudSaveBusyGame.clear();
        emit cloudSaveChanged(gameId, status);
    };
    m_cloudSaveBusyGame = gameId;
    emit cloudSaveChanged(gameId, QStringLiteral("capturing"));
    auto* watcher = new QFutureWatcher<SaveSnapshot>(this);
    connect(watcher, &QFutureWatcher<SaveSnapshot>::finished, this, [this, watcher, selection, gameId, afterReset, token, complete]() {
        const auto snapshot = watcher->result();
        watcher->deleteLater();
        if (snapshot.status != QLatin1String("ready")) {
            complete(snapshot.status);
            return;
        }
        const auto current = configuredCloudSave(gameId);
        if (!m_platformAccount || m_platformAccount->m_accessToken != token || gameRunning()
            || current.settingsKey != selection.settingsKey || current.directory != selection.directory) {
            complete(QStringLiteral("cancelled"));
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

        const auto route = QStringLiteral("/v1/me/saves/") + selection.profile.gameId
            + u'/' + selection.profile.slot + QStringLiteral("/versions/") + id;
        const QJsonObject body{{QStringLiteral("generation"), nullableId(generation)},
                               {QStringLiteral("baseRevision"), nullableId(base)},
                               {QStringLiteral("device"), device}, {QStringLiteral("files"), snapshot.files}};
        auto request = m_platformAccount->apiRequest(route);
        request.setTransferTimeout(30000);
        auto* reply = m_platformAccount->m_network.put(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        emit cloudSaveChanged(gameId, QStringLiteral("uploading"));
        connect(reply, &QNetworkReply::finished, this, [reply, selection, id, generation, base, contentHash, afterReset, repeat, complete]() {
            reply->deleteLater();
            const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto response = QJsonDocument::fromJson(reply->readAll()).object();
            const auto status = response.value(QStringLiteral("status")).toString();
            const auto revision = response.value(QStringLiteral("revision")).toObject().value(QStringLiteral("id")).toString();
            QSettings settings;
            settings.beginGroup(selection.settingsKey);
            if ((code == 200 && status == QLatin1String("published") && revision == id)
                || (code == 409 && status == QLatin1String("conflict_saved") && revision == id)) {
                settings.setValue(QStringLiteral("generation"), generation);
                if (code == 200)
                    settings.setValue(QStringLiteral("baseRevision"), id);
                else if (afterReset)
                    settings.remove(QStringLiteral("baseRevision"));
                settings.setValue(QStringLiteral("lastContentHash"), contentHash);
                settings.setValue(QStringLiteral("lastRevisionId"), id);
                settings.setValue(QStringLiteral("lastSentBase"), base);
                settings.setValue(QStringLiteral("lastSentGeneration"), generation);
                settings.remove(QStringLiteral("observedGeneration"));
                settings.remove(QStringLiteral("pendingId"));
                settings.remove(QStringLiteral("pendingFingerprint"));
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
            complete(code == 413 ? QStringLiteral("limit") : QStringLiteral("unavailable"));
        });
    });
    watcher->setFuture(QtConcurrent::run([selection]() {
        return captureCloudSave(selection.directory, selection.profile.patterns);
    }));
}

} // namespace arachnel::core
