#pragma once
#include "scrollcapture/StripCapture.h"
#include <optional>

namespace snaptray::scrollcapture {

// All offsets are physical rows. Automatic frames are normalized so that
// new content arrives at the bottom, regardless of wheel direction.
class AutomaticCapture
{
public:
    static int stepPoints(int height);
    static std::optional<int> measure(const QImage& previous, const QImage& frame,
                                      int stepPoints, bool settled);
    bool push(const QImage& frame, int shift);
    QImage finish(bool upward) const { return m_body.finish(upward); }
    int height() const { return m_body.height(); }
    const QImage& reference() const { return m_body.last(); }

private:
    StripCapture m_body;
};

class ManualCapture
{
public:
    enum class Result { Seed, Stationary, Reverse, Moved, Limit };
    static std::optional<int> measure(const QImage& previous, const QImage& frame, int wheelHint = 0);
    static std::optional<int> visionShift(const QImage& previous, const QImage& frame);
    Result push(const QImage& frame, int dy);
    bool upward() const { return m_distance < 0; }
    int idleMs() const;
    int height() const { return m_body.height(); }
    const QImage& reference() const { return m_reference; }
    QImage finish() const { return m_body.finish(upward()); }

private:
    QImage m_reference;
    StripCapture m_body;
    int m_distance = 0;
};

} // namespace snaptray::scrollcapture
