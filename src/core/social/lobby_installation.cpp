#include "lobby_installation.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace arachnel::core {
namespace {

QString installedVersion(const QVariantMap& game)
{
    if (game.value("sourceId") != QStringLiteral("steam-import"))
        return game.value("version").toString();
    const auto id = game.value("id").toString();
    static const QRegularExpression imported(QStringLiteral("^steam-import-([0-9]{1,10})$"));
    const auto match = imported.match(id);
    if (!match.hasMatch())
        return {};
    QFile manifest(QDir(game.value("installPath").toString()).filePath(
        QStringLiteral("../../appmanifest_%1.acf").arg(match.captured(1))));
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 1024 * 1024)
        return {};
    const auto data = QString::fromUtf8(manifest.readAll());
    static const QRegularExpression build(QStringLiteral("\"buildid\"\\s+\"([0-9]+)\""));
    static const QRegularExpression app(QStringLiteral("\"appid\"\\s+\"([0-9]+)\""));
    if (app.match(data).captured(1) != match.captured(1))
        return {};
    return build.match(data).captured(1);
}

QString installationStatus(const QVariantMap& record, const QVariantMap& mapping,
                           const QVariantMap& game, const QString& platform)
{
    if (record.value("platform").toString() != platform)
        return QStringLiteral("platform");
    const auto version = installedVersion(game);
    if ((game.value("sourceId") == QStringLiteral("steam-import") && version.isEmpty())
        || mapping.value("version").toString() != version)
        return QStringLiteral("version");
    const auto relative = mapping.value("file").toString();
    const auto parts = relative.split(u'/');
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains(u'\\')
        || relative.contains(u':') || parts.contains(QString()) || parts.contains(QStringLiteral(".."))
        || parts.contains(QStringLiteral(".")))
        return QStringLiteral("fingerprint");
    const auto root = QFileInfo(game.value("installPath").toString()).canonicalFilePath();
    const auto target = QFileInfo(QDir(root).filePath(relative));
    const auto path = target.canonicalFilePath();
    if (root.isEmpty() || path.isEmpty() || !target.isFile()
        || !path.startsWith(root + u'/'))
        return QStringLiteral("missing");
    const auto runtime = game.value("sourceId") == QStringLiteral("steam-import")
        ? QStringLiteral("steam")
        : (platform != QLatin1String("windows") && relative.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)
            ? game.value("protonRuntime").toString() : QStringLiteral("native"));
    if (runtime != record.value("runtime").toString())
        return QStringLiteral("runtime");
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)
        || QString::fromLatin1(hash.result().toHex()) != mapping.value("sha256").toString())
        return QStringLiteral("fingerprint");
    return QStringLiteral("matched");
}

}

QString lobbyOfferStatus(const QVariantList& records, const QString& mode, const QString& sourceId,
                         const QString& entryId, const QString& version, const QString& platform)
{
    if (version.isEmpty())
        return QStringLiteral("pending");
    bool incompatible = false;
    bool pending = false;
    for (const auto& value : records) {
        const auto record = value.toMap();
        if (record.value("mode").toString() != mode || record.value("platform").toString() != platform)
            continue;
        for (const auto& item : record.value("installations").toList()) {
            const auto mapping = item.toMap();
            if (sourceId.isEmpty() || entryId.isEmpty() || mapping.value("sourceId").toString() != sourceId
                || mapping.value("entryId").toString() != entryId || mapping.value("version").toString() != version)
                continue;
            const auto status = record.value("status").toString();
            if (status == QLatin1String("manual"))
                return QStringLiteral("manual");
            if (status == QLatin1String("incompatible"))
                incompatible = true;
            else
                pending = true;
        }
    }
    return incompatible && !pending ? QStringLiteral("incompatible") : QStringLiteral("pending");
}

bool lobbySetupCompatible(const QVariantMap& record, const QVariantMap& selected)
{
    const auto mode = record.value("mode").toString();
    if (mode.isEmpty() || selected.value("mode").toString() != mode)
        return false;
    const auto group = record.value("crossplayGroup").toString();
    if (!group.isEmpty() && group == selected.value("crossplayGroup").toString())
        return true;
    for (const auto* key : {"edition", "store", "platform", "build", "runtime"}) {
        if (record.value(key).toString().isEmpty() || record.value(key) != selected.value(key))
            return false;
    }
    return true;
}

QUrl steamLobbyJoinUrl(const QString& invitation, const QString& expectedAppId)
{
    static const QRegularExpression pattern(QStringLiteral(
        "\\Asteam://joinlobby/([1-9][0-9]{0,9})/([1-9][0-9]{0,19})/([1-9][0-9]{0,19})\\z"));
    const auto match = pattern.match(invitation);
    if (!match.hasMatch() || match.captured(1) != expectedAppId)
        return {};
    bool appOk = false, lobbyOk = false, ownerOk = false;
    const auto app = match.captured(1).toUInt(&appOk);
    const auto lobby = match.captured(2).toULongLong(&lobbyOk);
    const auto owner = match.captured(3).toULongLong(&ownerOk);
    if (!appOk || !lobbyOk || !ownerOk || !app || !lobby || !owner)
        return {};
    return QUrl(invitation, QUrl::StrictMode);
}

QVariantList matchLobbyInstallations(const QString& gameId, const QVariantList& records,
                                    const QVariantList& games, const QString& platform)
{
    QVariantList result;
    for (qsizetype index = 0; index < records.size(); ++index) {
        auto record = records.at(index).toMap();
        QVariantList local;
        for (const auto& value : games) {
            const auto game = value.toMap();
            if (gameId.isEmpty() || (!game.value("gameId").toString().isEmpty()
                && game.value("gameId").toString() != gameId))
                continue;
            QString status = QStringLiteral("unmapped");
            for (const auto& entry : record.value("installations").toList()) {
                const auto mapping = entry.toMap();
                if (mapping.value("sourceId") != game.value("sourceId")
                    || mapping.value("entryId") != game.value("id"))
                    continue;
                status = installationStatus(record, mapping, game, platform);
                if (status == QLatin1String("matched"))
                    break;
            }
            if (status == QLatin1String("unmapped") && game.value("gameId").toString() != gameId)
                continue;
            local.append(QVariantMap{{"id", game.value("id")}, {"title", game.value("title")},
                                     {"status", status}});
        }
        record.insert(QStringLiteral("localInstallations"), local);
        record.insert(QStringLiteral("setupIndex"), index);
        result.append(record);
    }
    return result;
}

}
