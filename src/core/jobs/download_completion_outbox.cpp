#include "download_completion_outbox.h"

#include "job_model.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

#include <utility>

namespace arachnel::core {

DownloadCompletionOutbox::DownloadCompletionOutbox(QString databasePath, QObject* parent)
    : QObject(parent), m_databasePath(std::move(databasePath))
{
}

DownloadCompletionOutbox::~DownloadCompletionOutbox()
{
    const QString connection = m_database.connectionName();
    m_database = {};
    if (!connection.isEmpty())
        QSqlDatabase::removeDatabase(connection);
}

bool DownloadCompletionOutbox::open()
{
    if (m_database.isOpen())
        return true;
    if (!QDir().mkpath(QFileInfo(m_databasePath).absolutePath()))
        return false;
    if (!m_database.isValid()) {
        if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
            qWarning("The download event queue requires the Qt SQLite driver");
            return false;
        }
        m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QUuid::createUuid().toString());
        m_database.setDatabaseName(m_databasePath);
        m_database.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=100"));
    }
    if (!m_database.open()) {
        qWarning() << "Could not open the download event queue:" << m_database.lastError().nativeErrorCode();
        return false;
    }
    QSqlQuery schema(m_database);
    if (schema.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS download_completions ("
            "id TEXT NOT NULL PRIMARY KEY, occurred_at TEXT NOT NULL, "
            "acknowledged INTEGER NOT NULL DEFAULT 0 CHECK (acknowledged IN (0, 1)))")))
        return true;
    qWarning() << "Could not initialize the download event queue:" << schema.lastError().nativeErrorCode();
    m_database.close();
    return false;
}

bool DownloadCompletionOutbox::record(const JobEntry& job)
{
    if (job.kind != JobKind::Download || job.status != QStringLiteral("completed")
        || job.entryId.isEmpty() || job.sourceId.isEmpty() || !job.parentEntryId.isEmpty())
        return true;
    const QUuid id(job.id);
    const QDateTime occurredAt = QDateTime::fromString(job.completedAt, Qt::ISODate);
    if (id.isNull() || !occurredAt.isValid() || !open())
        return false;
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT INTO download_completions (id, occurred_at) VALUES (?, ?) ON CONFLICT(id) DO NOTHING"));
    query.addBindValue(id.toString(QUuid::WithoutBraces));
    query.addBindValue(occurredAt.toUTC().toString(Qt::ISODateWithMs));
    return query.exec();
}

QVector<DownloadCompletion> DownloadCompletionOutbox::pending(int limit)
{
    QVector<DownloadCompletion> batch;
    if (limit <= 0 || !open())
        return batch;
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT id, occurred_at FROM download_completions WHERE acknowledged = 0 ORDER BY occurred_at, id LIMIT ?"));
    query.addBindValue(limit);
    if (!query.exec()) {
        qWarning() << "Could not read the download event queue:" << query.lastError().nativeErrorCode();
        return batch;
    }
    while (query.next()) {
        batch.append({query.value(0).toString(), QDateTime::fromString(query.value(1).toString(), Qt::ISODateWithMs)});
    }
    return batch;
}

bool DownloadCompletionOutbox::acknowledge(const QString& eventId)
{
    const QUuid id(eventId);
    if (id.isNull() || !open())
        return false;
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral("UPDATE download_completions SET acknowledged = 1 WHERE id = ?"));
    query.addBindValue(id.toString(QUuid::WithoutBraces));
    return query.exec();
}

}
