#include "play_time_session.h"

#include <utility>

namespace arachnel::core {
namespace {

constexpr qint64 checkpointMs = 15'000;
constexpr qint64 maxObservationGapMs = 5'000;
constexpr qint64 maxClockDriftMs = 1'500;

}

void PlayTimeSession::start(QString gameId, const QUuid& sessionId, const QString& profileId)
{
    m_interval = {sessionId, std::move(gameId), 0, 0, 0, profileId};
    m_confirmed = false;
}

void PlayTimeSession::observe(bool running, qint64 monotonicMs, qint64 utcMs, const Record& record)
{
    if (m_interval.sessionId.isNull())
        return;

    const qint64 elapsed = monotonicMs - m_lastMonotonicMs;
    const qint64 wallElapsed = utcMs - m_lastUtcMs;
    const bool continuous = running && m_confirmed && elapsed > 0 && elapsed <= maxObservationGapMs
        && qAbs(wallElapsed - elapsed) <= maxClockDriftMs;
    if (!continuous) {
        checkpoint(record);
        if (m_interval.durationMs == 0)
            m_interval.startedAtMs = utcMs;
    } else {
        if (m_interval.durationMs == 0)
            m_interval.startedAtMs = m_lastUtcMs;
        m_interval.durationMs += elapsed;
        if (m_interval.durationMs >= checkpointMs)
            checkpoint(record);
    }

    m_confirmed = running;
    m_lastMonotonicMs = monotonicMs;
    m_lastUtcMs = utcMs;
}

void PlayTimeSession::finish(const Record& record)
{
    checkpoint(record);
    m_interval = {};
    m_confirmed = false;
}

void PlayTimeSession::checkpoint(const Record& record)
{
    if (m_interval.durationMs > 0) {
        m_pending.append(m_interval);
        ++m_interval.ordinal;
        m_interval.durationMs = 0;
    }
    while (record && !m_pending.isEmpty() && record(m_pending.first()))
        m_pending.removeFirst();
}

}
