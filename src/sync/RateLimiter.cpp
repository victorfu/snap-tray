#include "sync/RateLimiter.h"

#include <algorithm>
#include <iterator>

namespace SnapTray::Sync {

RateLimiter::RateLimiter(int maxEvents, qint64 windowMs, int maxKeys)
    : m_maxEvents(maxEvents)
    , m_windowMs(windowMs)
    , m_maxKeys(maxKeys)
{
}

bool RateLimiter::consume(const QString& key, qint64 nowMs)
{
    if (!m_buckets.contains(key) && m_buckets.size() >= m_maxKeys) {
        for (auto it = m_buckets.begin(); it != m_buckets.end();) {
            const bool expired = it->isEmpty() || nowMs - it->last() > m_windowMs;
            it = expired ? m_buckets.erase(it) : std::next(it);
        }
        if (m_buckets.size() >= m_maxKeys) {
            return false;
        }
    }
    QList<qint64>& events = m_buckets[key];
    events.erase(std::remove_if(events.begin(), events.end(), [&](qint64 t) { return nowMs - t > m_windowMs; }),
                 events.end());
    if (events.size() >= m_maxEvents) {
        return false;
    }
    events.append(nowMs);
    return true;
}

} // namespace SnapTray::Sync
