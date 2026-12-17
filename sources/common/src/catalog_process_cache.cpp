#include "plugin_catalog_json.h"
#include "catalog_parser.h"
#include <QTemporaryDir>
#include "catalog_process_cache.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QHash>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>

namespace corpagames {
QString findSourcePython()
{
#if defined(Q_OS_WIN)
    const QString primary = QStringLiteral("python");
    const QString fallback = QStringLiteral("python3");
#else
    const QString primary = QStringLiteral("python3");
    const QString fallback = QStringLiteral("python");
#endif
    const QString executable = QStandardPaths::findExecutable(primary);
    return executable.isEmpty() ? QStandardPaths::findExecutable(fallback) : executable;
}

QByteArray readSourceCatalog(const QString& pluginRoot, const QString& sourceId, bool force)
{
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/plugin-catalog-cache/") + sourceId;
    QDir().mkpath(folder);
    const QString path = folder + QStringLiteral("/games-arachnel.json");
    bool needsSeed = !QFileInfo::exists(path);
    if (!needsSeed) {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly))
            needsSeed = !QJsonDocument::fromJson(existing.readAll()).object().contains(QStringLiteral("sync"));
    }
    if (needsSeed) {
        QFile bundled(pluginRoot + QStringLiteral("/games-arachnel.json"));
        if (bundled.open(QIODevice::ReadOnly)) {
            QSaveFile out(path);
            const auto bytes = bundled.readAll();
            if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size())
                out.commit();
        }
    }
    static QMutex mutex;
    static QHash<QString, qint64> attempted;
    {
        QMutexLocker lock(&mutex);
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (force || now - attempted.value(path) >= 60) {
            attempted[path] = now;
            const QString script = pluginRoot + QStringLiteral("/tools/catalog_sync.py");
            const QString python = findSourcePython();
            if (!python.isEmpty() && QFileInfo::exists(script)) {
                QProcess process;
                process.setProgram(python);
                QStringList args{script, QStringLiteral("--source"), sourceId,
                                 QStringLiteral("--output"), path};
                if (force)
                    args.append(QStringLiteral("--force"));
                process.setArguments(args);
                process.setStandardOutputFile(folder + QStringLiteral("/sync.log"), QIODevice::Append);
                process.setStandardErrorFile(folder + QStringLiteral("/sync.log"), QIODevice::Append);
                process.startDetached();
            }
        }
    }
    QFile cache(path);
    if (!cache.open(QIODevice::ReadOnly))
        return {};
    return cache.readAll();
}
arachnel::core::CatalogEntry resolveSourceDownload(const QString& pluginRoot, const QString& sourceId,
                                                   const arachnel::core::CatalogEntry& entry)
{
    if (entry.sourcePageUrl.trimmed().isEmpty())
        return entry;
    QTemporaryDir temporary;
    if (!temporary.isValid())
        return entry;
    const QString output = temporary.filePath(QStringLiteral("resolved.json"));
    const QString previous = temporary.filePath(QStringLiteral("previous.json"));
    QFile seed(previous);
    if (!seed.open(QIODevice::WriteOnly))
        return entry;
    seed.write(arachnel::core::serializePluginCatalogJson({entry}));
    seed.close();
    const QString python = findSourcePython();
    if (python.isEmpty())
        return entry;
    QProcess process;
    process.start(python, {pluginRoot + QStringLiteral("/tools/catalog_sync.py"),
        QStringLiteral("--source"), sourceId, QStringLiteral("--article"), entry.sourcePageUrl,
        QStringLiteral("--previous"), previous, QStringLiteral("--output"), output});
    if (!process.waitForFinished(60000)) {
        process.kill();
        process.waitForFinished(3000);
        return entry;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return entry;
    QFile file(output);
    if (!file.open(QIODevice::ReadOnly))
        return entry;
    const auto rows = arachnel::core::parseCatalogFeed(file.readAll(), sourceId);
    if (rows.size() != 1)
        return entry;
    auto resolved = rows.first();
    if (resolved.sourcePageUrl != entry.sourcePageUrl)
        return entry;
    resolved.id = entry.id;
    resolved.sourceId = entry.sourceId;
    if (resolved.steamAppId.isEmpty())
        resolved.steamAppId = entry.steamAppId;
    if (resolved.coverUrl.isEmpty())
        resolved.coverUrl = entry.coverUrl;
    if (resolved.remoteCoverUrl.isEmpty())
        resolved.remoteCoverUrl = entry.remoteCoverUrl;
    return resolved;
}

}
