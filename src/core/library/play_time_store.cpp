#include "play_time_store.h"

#include "play_time_session.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlQuery>
#include <QVariant>

#include <utility>

namespace arachnel::core {

PlayTimeStore::PlayTimeStore(QString path, QObject* parent)
    : QObject(parent), m_path(std::move(path)) {}

PlayTimeStore::~PlayTimeStore()
{
    const QString name = m_db.connectionName();
    m_db = {};
    if (!name.isEmpty())
        QSqlDatabase::removeDatabase(name);
}

bool PlayTimeStore::open()
{
    if (m_db.isOpen())
        return true;
    if (m_path.isEmpty() || !QDir().mkpath(QFileInfo(m_path).absolutePath()))
        return false;

    if (!m_db.isValid()) {
        if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE")))
            return false;
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QUuid::createUuid().toString());
        m_db.setDatabaseName(m_path);
        m_db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=100"));
    }
    if (!m_db.open())
        return false;

    QSqlQuery query(m_db);
    if (query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS play_intervals ("
            "session_id TEXT NOT NULL, ordinal INTEGER NOT NULL, game_id TEXT NOT NULL, "
            "started_at_ms INTEGER NOT NULL, duration_ms INTEGER NOT NULL CHECK(duration_ms > 0), "
            "PRIMARY KEY(session_id, ordinal))"))
        && query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS play_intervals_game_idx "
                                     "ON play_intervals(game_id)")))
        return true;

    m_db.close();
    return false;
}

bool PlayTimeStore::record(const PlayTimeInterval& interval)
{
    if (interval.sessionId.isNull() || interval.gameId.isEmpty() || interval.durationMs <= 0 || !open())
        return false;

    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO play_intervals (session_id, ordinal, game_id, started_at_ms, duration_ms) "
        "VALUES (?, ?, ?, ?, ?) ON CONFLICT(session_id, ordinal) DO NOTHING"));
    query.addBindValue(interval.sessionId.toString(QUuid::WithoutBraces));
    query.addBindValue(interval.ordinal);
    query.addBindValue(interval.gameId);
    query.addBindValue(interval.startedAtMs);
    query.addBindValue(interval.durationMs);
    return query.exec();
}

qint64 PlayTimeStore::milliseconds(const QString& gameId)
{
    if (gameId.isEmpty() || !open())
        return 0;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT COALESCE(SUM(duration_ms), 0) "
                                 "FROM play_intervals WHERE game_id = ?"));
    query.addBindValue(gameId);
    return query.exec() && query.next() ? query.value(0).toLongLong() : 0;
}

}
