#pragma once

#include <QHash>
#include <QList>
#include <QString>

namespace SnapTray::Sync {

// A sliding-window limit per key (usually a host address). Each kind of
// traffic gets its own limiter, so one kind (say spoofed UDP probes) cannot
// use up another's table. The table is bounded: once full, a new key is
// admitted only after an existing key's history has aged out of this
// limiter's own window; live keys are never forgotten, so a flood of new keys
// cannot reset another host's limit.
class RateLimiter
{
public:
    RateLimiter(int maxEvents, qint64 windowMs, int maxKeys);

    // Record an event for key at nowMs; false if it is over the limit (or the
    // table is full of live keys).
    bool consume(const QString& key, qint64 nowMs);
    int keyCount() const { return int(m_buckets.size()); }

private:
    int m_maxEvents;
    qint64 m_windowMs;
    int m_maxKeys;
    QHash<QString, QList<qint64>> m_buckets;
};

} // namespace SnapTray::Sync
