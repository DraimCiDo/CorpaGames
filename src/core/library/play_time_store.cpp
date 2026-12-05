#include "play_time_store.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSqlQuery>
#include <QVariant>

#include <utility>

namespace arachnel::core {

PlayTimeStore::PlayTimeStore(QString path, QObject* parent, const QUrl& endpoint)
    : QObject(parent), m_path(std::move(path)),
      m_scope(endpoint.adjusted(QUrl::NormalizePathSegments | QUrl::StripTrailingSlash)
                  .toString(QUrl::FullyEncoded)) {}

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
                                     "ON play_intervals(game_id)"))
        && query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS play_time_outbox ("
            "session_id TEXT NOT NULL, ordinal INTEGER NOT NULL, scope TEXT NOT NULL, profile_id TEXT NOT NULL, "
            "PRIMARY KEY(session_id, ordinal))"))
        && query.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS play_time_outbox_owner_idx ON play_time_outbox(scope, profile_id)"))
        && query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS play_time_catalog_ids ("
            "scope TEXT NOT NULL, game_id TEXT NOT NULL, platform_id TEXT NOT NULL, "
            "PRIMARY KEY(scope, game_id))")))
        return true;

    m_db.close();
    return false;
}

bool PlayTimeStore::record(const PlayTimeInterval& interval)
{
    if (interval.sessionId.isNull() || interval.gameId.isEmpty() || interval.durationMs <= 0 || !open())
        return false;

    if (!m_db.transaction())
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
    bool saved = query.exec();
    if (saved && query.numRowsAffected() == 1 && !m_scope.isEmpty() && !QUuid(interval.profileId).isNull()) {
        query.prepare(QStringLiteral("INSERT INTO play_time_outbox (session_id, ordinal, scope, profile_id) "
                                     "VALUES (?, ?, ?, ?)"));
        query.addBindValue(interval.sessionId.toString(QUuid::WithoutBraces));
        query.addBindValue(interval.ordinal);
        query.addBindValue(m_scope);
        query.addBindValue(interval.profileId);
        saved = query.exec();
    }
    query.finish();
    if (saved && m_db.commit())
        return true;
    m_db.rollback();
    return false;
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

void PlayTimeStore::bindGame(const QString& gameId, const QString& platformGameId)
{
    if (m_scope.isEmpty() || gameId.isEmpty() || QUuid(platformGameId).isNull() || !open())
        return;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "INSERT INTO play_time_catalog_ids (scope, game_id, platform_id) VALUES (?, ?, ?) "
        "ON CONFLICT(scope, game_id) DO UPDATE SET platform_id = excluded.platform_id"));
    query.addBindValue(m_scope);
    query.addBindValue(gameId);
    query.addBindValue(platformGameId);
    if (!query.exec())
        qWarning("Could not save the game identifier for play time synchronization");
}

QStringList PlayTimeStore::unmapped(const QString& profileId)
{
    if (m_scope.isEmpty() || profileId.isEmpty() || !open())
        return {};
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT play.game_id FROM play_time_outbox AS outbox "
        "JOIN play_intervals AS play USING(session_id, ordinal) "
        "LEFT JOIN play_time_catalog_ids AS catalog ON catalog.scope = outbox.scope AND catalog.game_id = play.game_id "
        "WHERE outbox.scope = ? AND outbox.profile_id = ? AND catalog.platform_id IS NULL "
        "AND play.game_id > ? GROUP BY play.game_id ORDER BY play.game_id LIMIT 4"));
    query.addBindValue(m_scope);
    query.addBindValue(profileId);
    query.addBindValue(m_unmappedCursor.isNull() ? QStringLiteral("") : m_unmappedCursor);
    QStringList result;
    if (query.exec()) {
        while (query.next())
            result.append(query.value(0).toString());
    }
    m_unmappedCursor = result.size() == 4 ? result.last() : QString();
    return result;
}

QList<PlayTimeUpload> PlayTimeStore::pending(const QString& profileId)
{
    if (m_scope.isEmpty() || profileId.isEmpty() || !open())
        return {};
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral(
        "SELECT play.session_id, play.game_id, play.ordinal, play.started_at_ms, play.duration_ms, catalog.platform_id "
        "FROM play_time_outbox AS outbox JOIN play_intervals AS play USING(session_id, ordinal) "
        "JOIN play_time_catalog_ids AS catalog ON catalog.scope = outbox.scope AND catalog.game_id = play.game_id "
        "WHERE outbox.scope = ? AND outbox.profile_id = ? AND play.started_at_ms + play.duration_ms <= ? "
        "ORDER BY play.started_at_ms, play.session_id, play.ordinal LIMIT 64"));
    query.addBindValue(m_scope);
    query.addBindValue(profileId);
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    QList<PlayTimeUpload> result;
    if (query.exec()) {
        while (query.next()) {
            PlayTimeInterval interval{QUuid(query.value(0).toString()), query.value(1).toString(),
                                      query.value(2).toInt(), query.value(3).toLongLong(),
                                      query.value(4).toLongLong(), profileId};
            result.append({std::move(interval), query.value(5).toString()});
        }
    }
    return result;
}

bool PlayTimeStore::acknowledge(const PlayTimeInterval& interval)
{
    if (!open())
        return false;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM play_time_outbox WHERE session_id = ? AND ordinal = ? "
                                 "AND scope = ? AND profile_id = ?"));
    query.addBindValue(interval.sessionId.toString(QUuid::WithoutBraces));
    query.addBindValue(interval.ordinal);
    query.addBindValue(m_scope);
    query.addBindValue(interval.profileId);
    return query.exec();
}

void PlayTimeStore::invalidateMapping(const PlayTimeUpload& event)
{
    if (!open())
        return;
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("DELETE FROM play_time_catalog_ids WHERE scope = ? AND game_id = ? AND platform_id = ?"));
    query.addBindValue(m_scope);
    query.addBindValue(event.interval.gameId);
    query.addBindValue(event.platformGameId);
    if (!query.exec())
        qWarning("Could not invalidate the play time catalog identifier");
}

}
