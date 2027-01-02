#pragma once

#include "scrollcapture/RegionalRecovery.h"
#include <functional>

namespace SnapTray {

// All frames here are in capture order. Upward frames were flipped by grab().
// A worker advances a copy. Only the owner may commit it after rechecking the
// position and session ticket. Closed strips are implicitly shared.
class RegionalSequence
{
public:
    using Seam = snaptray::scrollcapture::regional::SeamResult;
    bool active() const { return !m_last.image.isNull(); }
    int height() const { return m_closed + m_last.image.height(); }
    int width() const { return m_last.image.width(); }
    int covered() const { return m_last.trimBottom ? m_last.revealRows : 0; }
    int withheld() const { return m_last.trimBottom; }
    const QVector<QRect>& overlays() const { return m_last.overlays; }
    bool canRecover(int height) const
    {
        return snaptray::scrollcapture::regional::canRecoverEdge(m_last, height, false);
    }
    const QImage& last() const { return m_last.image; }

    // Attach the exact stream already accepted before the first fallback.
    bool seed(QImage image);
    bool appendStickyRail(const QImage& previous, const QImage& frame, int step);
    bool append(Seam next, int step, int viewportHeight);
    enum class Recovery { Rejected, Pending, Verified };
    Recovery advanceCovered(const QImage& previous, int step, const QImage& middle,
                            int intermediate, const QImage& end);
    QImage finish(bool upward, const std::function<bool()>& cancelled) const;

private:
    QVector<QImage> m_strips;
    int m_closed = 0;
    int m_step = 0;
    Seam m_last;
};

} // namespace SnapTray
