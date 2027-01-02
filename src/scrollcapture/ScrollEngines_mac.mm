#include "scrollcapture/ScrollEngines.h"
#include <QColorSpace>
#include <algorithm>
#include <cmath>
#include <cstring>
#import <Vision/Vision.h>

namespace snaptray::scrollcapture {
namespace {
constexpr int kMaxStepPoints = 100;
constexpr int kDirectionThreshold = 100;
constexpr int kStartTimeoutMs = 10000;
constexpr int kIdleTimeoutMs = 3000;
constexpr double kManualOverlay = 0.70;

bool compatible(const QImage& a, const QImage& b)
{
    return !a.isNull() && a.size() == b.size() && a.format() == QImage::Format_ARGB32
        && a.format() == b.format() && a.colorSpace() == b.colorSpace()
        && qFuzzyCompare(a.devicePixelRatio(), b.devicePixelRatio());
}

// Repeated paragraphs can produce a convincing registration with the wrong
// sign. Prefer a complete overlap in either direction over partial tile votes.
bool matchesRows(const QImage& old, const QImage& next, int delta)
{
    const int rows = old.height() - delta;
    const int bytes = old.width() * 4;
    // Reject an entirely blank overlap (e.g. a changing footer), and
    // cheaply discard wrong offsets before comparing the whole image.
    bool textured = false;
    for (int y : {rows / 2, 0, rows - 1, rows / 4, rows * 3 / 4}) {
        if (std::memcmp(old.constScanLine(delta + y), next.constScanLine(y), bytes)) return false;
        if (std::memcmp(next.constScanLine(0), next.constScanLine(y), bytes)) textured = true;
    }
    if (!textured) return false;
    if (old.bytesPerLine() == bytes && next.bytesPerLine() == bytes)
        return !std::memcmp(old.constScanLine(delta), next.constBits(), size_t(bytes) * rows);
    for (int y = 0; y < rows; ++y)
        if (std::memcmp(old.constScanLine(y + delta), next.constScanLine(y), bytes)) return false;
    return true;
}
}

int AutomaticCapture::stepPoints(int height)
{
    return std::min(kMaxStepPoints, height / 3);
}

std::optional<int> AutomaticCapture::measure(const QImage& previous, const QImage& frame,
                                              int stepPoints, bool settled)
{
    if (!compatible(previous, frame)) return {};
    const int step = qRound(stepPoints * frame.devicePixelRatio());
    const int shift = StripCapture::displacement(previous, frame, step, !settled);
    if (shift < 0) return {};
    return shift;
}

bool AutomaticCapture::push(const QImage& frame, int shift)
{
    if (!m_body.height()) return m_body.append(frame, shift);
    if (!compatible(reference(), frame) || shift <= 0 || shift > frame.height() - frame.height() / 3
        || qint64(height() + shift) * frame.width() > StripCapture::maxPixels) return false;
    // Keep one uncommitted viewport. At rest the duplicate is never inserted
    // and the preceding short step is still available at full resolution.
    if (m_pendingRows && !m_body.append(m_pending, m_pendingRows)) return false;
    m_pending = frame;
    m_pendingRows = shift;
    return true;
}

QImage AutomaticCapture::finish(bool upward, int stepPoints) const
{
    if (!m_pendingRows) return m_body.finish(upward);
    auto result = m_body;
    const int h = m_pending.height();
    // The final crop uses the unscaled step. A jump beyond a normal wheel
    // step needs the overlap midpoint instead to avoid copying a sticky edge.
    const int cut = m_pendingRows < qRound(stepPoints * m_pending.devicePixelRatio())
        && (h - stepPoints) / 2 - m_pendingRows >= h / 6
        ? h - (h - stepPoints) / 2 : (h - m_pendingRows) / 2;
    if (!result.append(m_pending, m_pendingRows, cut)) return {};
    return result.finish(upward);
}

std::optional<int> ManualCapture::visionShift(const QImage& previous, const QImage& frame)
{
    if (!compatible(previous, frame)) return {};
    @autoreleasepool {
        const int dx = frame.width() / 7;
        const int dy = frame.height() / 5;
        const QRect roi = frame.rect().adjusted(dx, dy, -dx, -dy);
        const auto target = previous.copy(roi);
        const auto input = frame.copy(roi);
        CGImageRef a = target.toCGImage();
        CGImageRef b = input.toCGImage();
        if (!a || !b) {
            if (a) CGImageRelease(a);
            if (b) CGImageRelease(b);
            return {};
        }
        auto* request = [[VNTranslationalImageRegistrationRequest alloc]
            initWithTargetedCGImage:a options:@{}];
        auto* handler = [[VNImageRequestHandler alloc] initWithCGImage:b options:@{}];
        CGImageRelease(a);
        CGImageRelease(b);
        if (![handler performRequests:@[request] error:nullptr]) return {};
        VNImageTranslationAlignmentObservation* observation = request.results.firstObject;
        if (!observation) return {};
        const auto transform = observation.alignmentTransform;
        if (!std::isfinite(transform.ty) || std::abs(transform.ty) > frame.height() * 2.0 / 3
            || std::abs(transform.tx) > 2) return {};
        return qRound(transform.ty);
    }
}

std::optional<int> ManualCapture::measure(const QImage& previous, const QImage& frame, int wheelHint)
{
    if (!compatible(previous, frame)) return {};
    if (previous == frame) return 0;
    const auto dy = visionShift(previous, frame);
    if (wheelHint) {
        const bool up = wheelHint < 0;
        const auto& a = up ? frame : previous;
        const auto& b = up ? previous : frame;
        const int expected = qRound(std::abs(wheelHint) * frame.devicePixelRatio());
        // The event may precede the corresponding repaint. Require the
        // same pixel evidence as for a normal fixed step.
        if (StripCapture::displacement(a, b, expected, true) == expected)
            return up ? -expected : expected;
        if (!dy || !*dy || (*dy < 0) != up) {
            const int d = StripCapture::displacement(a, b, 0);
            if (d > 0) return up ? -d : d;
        }
    }
    if (dy && *dy > 0 && matchesRows(previous, frame, *dy)) return dy;
    if (dy && *dy < 0 && matchesRows(frame, previous, -*dy)) return dy;
    for (int d = 1; d <= frame.height() * 2 / 3; ++d) {
        if (matchesRows(previous, frame, d)) return d;
        if (matchesRows(frame, previous, d)) return -d;
    }
    // Vision may estimate zero on blank or repetitive crops. Verify against
    // actual rows before moving the seam. Recover either sign on a miss.
    if (dy && *dy) {
        const int measured = *dy > 0
            ? StripCapture::displacement(previous, frame, *dy, true)
            : StripCapture::displacement(frame, previous, -*dy, true);
        if (measured == std::abs(*dy)) return *dy;
    }
    const bool up = dy && *dy < 0;
    const int first = StripCapture::displacement(up ? frame : previous, up ? previous : frame, 0);
    if (first > 0) return up ? -first : first;
    const int other = StripCapture::displacement(up ? previous : frame, up ? frame : previous, 0);
    if (other > 0) return up ? other : -other;
    if (first == 0 || other == 0) return 0;
    return {};
}

ManualCapture::Result ManualCapture::push(const QImage& frame, int dy)
{
    if (m_reference.isNull()) {
        if (dy || !m_body.append(frame, 0)) return Result::Limit;
        m_reference = frame;
        return Result::Seed;
    }
    if (!compatible(m_reference, frame)) return Result::Limit;
    if (!dy) {
        // Refresh the registration target after a repaint without extending
        // the idle deadline or adding another strip.
        m_reference = frame;
        return Result::Stationary;
    }
    const bool reversing = (dy < 0 && m_distance > 0) || (dy > 0 && m_distance < 0);
    if (reversing && (std::abs(m_distance) >= kDirectionThreshold || std::abs(dy) <= std::abs(m_distance)))
        return Result::Reverse;
    // Normalize once the first movement gives us a direction. Keep the raw
    // reference for the next Vision request, including when going up.
    const auto normalized = dy < 0 ? frame.flipped(Qt::Vertical) : frame;
    const int cut = frame.height() - int(frame.height() * kManualOverlay);
    if (reversing || (!m_distance && dy < 0)) {
        // Before direction lock, crossing back past the starting position
        // spans all earlier rows. Rebase at the far edge, counting them once.
        StripCapture body;
        const auto start = dy < 0 ? m_reference.flipped(Qt::Vertical) : m_reference;
        if (!body.append(start, 0) || !body.append(normalized, std::abs(dy), cut))
            return Result::Limit;
        m_body = std::move(body);
        m_distance = 0;
    } else if (!m_body.append(normalized, std::abs(dy), cut)) {
        return Result::Limit;
    }
    m_distance += dy;
    m_reference = frame;
    return Result::Moved;
}

int ManualCapture::idleMs() const
{
    return std::abs(m_distance) > kDirectionThreshold ? kIdleTimeoutMs : kStartTimeoutMs;
}
} // namespace snaptray::scrollcapture
