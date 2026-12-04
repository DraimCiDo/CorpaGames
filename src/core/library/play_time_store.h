#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QString>

namespace arachnel::core {

struct PlayTimeInterval;

class PlayTimeStore : public QObject
{
public:
    explicit PlayTimeStore(QString path, QObject* parent = nullptr);
    ~PlayTimeStore() override;

    PlayTimeStore(const PlayTimeStore&) = delete;
    PlayTimeStore& operator=(const PlayTimeStore&) = delete;

    bool record(const PlayTimeInterval& interval);
    qint64 milliseconds(const QString& gameId);

private:
    bool open();

    QString m_path;
    QSqlDatabase m_db;
};

}
