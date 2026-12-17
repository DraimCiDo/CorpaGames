#pragma once

#include <QDateTime>
#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

namespace arachnel::core {

struct JobEntry;

struct DownloadCompletion {
    QString id;
    QDateTime occurredAt;
};

class DownloadCompletionOutbox final : public QObject
{
public:
    explicit DownloadCompletionOutbox(QString databasePath, QObject* parent = nullptr);
    ~DownloadCompletionOutbox() override;

    bool record(const JobEntry& job);
    QVector<DownloadCompletion> pending(int limit);
    bool acknowledge(const QString& eventId);

private:
    bool open();

    QString m_databasePath;
    QSqlDatabase m_database;
};

}
