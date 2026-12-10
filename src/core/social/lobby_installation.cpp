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
    if (mapping.value("version").toString().isEmpty()
        || mapping.value("version").toString() != installedVersion(game))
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
