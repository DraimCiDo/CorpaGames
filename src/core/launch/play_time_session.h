#pragma once

#include <QString>
#include <QUuid>
#include <QList>

#include <functional>

namespace arachnel::core {

struct PlayTimeInterval {
    QUuid sessionId;
    QString gameId;
    int ordinal = 0;
    qint64 startedAtMs = 0;
    qint64 durationMs = 0;
    QString profileId;
};

class PlayTimeSession
{
public:
    using Record = std::function<bool(const PlayTimeInterval&)>;

    void start(QString gameId, const QUuid& sessionId, const QString& profileId = {});
    void observe(bool running, qint64 monotonicMs, qint64 utcMs, const Record& record);
    void finish(const Record& record);

private:
    void checkpoint(const Record& record);

    PlayTimeInterval m_interval;
    QList<PlayTimeInterval> m_pending;
    qint64 m_lastMonotonicMs = 0;
    qint64 m_lastUtcMs = 0;
    bool m_confirmed = false;
};

}
