#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QStringList>
#include <QUrl>

#include "play_time_session.h"
#include <QString>

namespace arachnel::core {

struct PlayTimeUpload {
    PlayTimeInterval interval;
    QString platformGameId;
};

class PlayTimeStore : public QObject
{
public:
    explicit PlayTimeStore(QString path, QObject* parent = nullptr, const QUrl& endpoint = {});
    ~PlayTimeStore() override;

    PlayTimeStore(const PlayTimeStore&) = delete;
    PlayTimeStore& operator=(const PlayTimeStore&) = delete;

    bool record(const PlayTimeInterval& interval);
    qint64 milliseconds(const QString& gameId);
    void bindGame(const QString& gameId, const QString& platformGameId);
    QStringList unmapped(const QString& profileId);
    QList<PlayTimeUpload> pending(const QString& profileId);
    bool acknowledge(const PlayTimeInterval& interval);
    void invalidateMapping(const PlayTimeUpload& event);

private:
    bool open();

    QString m_path;
    QString m_scope;
    QString m_unmappedCursor;
    QSqlDatabase m_db;
};

}
