#pragma once

#include <QImage>
#include <QVector>

namespace snaptray::scrollcapture {

// Frames arrive in capture order, top first. The platform adapter flips
// upward captures before matching, so there is only one seam convention.
class StripCapture
{
public:
    static constexpr int minimumEdge = 100;
    // A positive result is the actual displacement in physical rows.
    // Zero is a stationary viewport, -1 means no reliable overlap.
    static int displacement(const QImage& a, const QImage& b, int expected);
    bool append(const QImage& frame, int shift);
    QImage finish(bool upward) const;
    int height() const { return m_height; }

private:
    QVector<QImage> m_strips;
    QImage m_last;
    int m_start = 0;
    int m_height = 0;
};

} // namespace snaptray::scrollcapture
