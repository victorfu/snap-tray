#pragma once

#include "RegionalSeam.h"

namespace snaptray::scrollcapture::regional {

inline bool canRecoverEdge(const SeamResult& segment, int height, bool up)
{
    const int missing = up ? segment.trimTop : segment.trimBottom;
    if (segment.disputedEdge || segment.overlays.isEmpty() || missing <= 0
        || segment.revealRows <= 0 || segment.revealRows > missing
        || (up ? segment.trimBottom : segment.trimTop) != 0) return false;
    for (const auto& rect : segment.overlays) {
        if (up ? rect.bottom() >= segment.revealRows : rect.top() < height - segment.revealRows) return false;
    }
    return true;
}

// The controller must retain the same target, geometry, scale and session.
// Offsets are signed physical pixels relative to the first viewport. Keep
// the partial result intact unless two further observations prove its edge.
inline bool recoverCoveredEdge(SeamResult& segment, int step,
                               const SeamObservation& donor, const SeamObservation& check)
{
    const auto& image = segment.image;
    const int height = donor.frame.height();
    const int width = image.width();
    const bool up = step < 0;
    const int missing = up ? segment.trimTop : segment.trimBottom;
    if (!segment.error.isEmpty() || image.isNull() || !canRecoverEdge(segment, height, up)
        || !step || step <= -height / 2 || step >= height / 2
        || image.height() + qint64(missing) != height + qint64(qAbs(step))
        || qint64(width) * (height + qint64(qAbs(step))) > kDefaultMaxScrollContentPixels
        || (image.format() != QImage::Format_RGB32 && image.format() != QImage::Format_ARGB32))
        return false;

    const int clean = height - missing;
    const auto distance = [&](const SeamObservation& view) {
        return up ? step - qint64(view.shiftFromFirst) : qint64(view.shiftFromFirst) - step;
    };
    const auto donorDistance = distance(donor);
    const auto proofDistance = distance(check);
    // A shorter donor is sufficient when the output also withheld a
    // clean but uncorroborated strip. Both new views still have to agree
    // across the entire withheld strip.
    if (donorDistance < segment.revealRows || proofDistance <= donorDistance
        || proofDistance >= (height - segment.revealRows) / 2 || proofDistance >= clean) return false;

    // Compare in scroll order. Only the unmasked side of either new frame
    // may be used. Never extend beyond the originally requested range.
    const auto row = [up](const QImage& frame, int y) {
        return frame.constScanLine(up ? frame.height() - 1 - y : y);
    };
    const auto anchor = image.copy(0, up ? 0 : image.height() - clean, width, clean);
    if (anchor.isNull()) return false;
    const auto reference = computeRowHashes(anchor);
    const size_t bytes = width * sizeof(QRgb);
    for (const auto* view : {&donor, &check}) {
        const auto& frame = view->frame;
        if (frame.width() != width || frame.height() != height || frame.format() != image.format()
            || frame.devicePixelRatio() != image.devicePixelRatio() || frame.colorSpace() != image.colorSpace())
            return false;
        const int advance = int(distance(*view));
        const auto visible = frame.copy(0, up ? missing : 0, width, clean);
        if (visible.isNull()) return false;
        const auto motion = estimateVerticalShift(reference, computeRowHashes(visible));
        if (motion.status != ShiftEstimate::Status::Found || motion.shift != (up ? -advance : advance))
            return false;
        for (int y = advance; y < clean; ++y) {
            if (std::memcmp(row(anchor, y), row(frame, y - advance), bytes)) return false;
        }
    }

    // Two new matching views cannot overrule a pixel that was already
    // visible before the last control covered it.
    for (auto it = segment.edgeEvidence.cbegin(); it != segment.edgeEvidence.cend(); ++it) {
        const QPoint p = it.key() + QPoint(0, up ? int(donorDistance) : -int(donorDistance));
        if (!donor.frame.valid(p) || donor.frame.pixel(p) != it.value()) return false;
    }
    QImage extended(width, image.height() + missing, image.format());
    if (extended.isNull()) return false;
    extended.setColorSpace(image.colorSpace());
    extended.setDevicePixelRatio(image.devicePixelRatio());
    for (int y = 0; y < image.height(); ++y)
        std::memcpy(extended.scanLine(y + segment.trimTop), image.constScanLine(y), bytes);
    for (int i = 0; i < missing; ++i) {
        const auto* source = row(donor.frame, clean - int(donorDistance) + i);
        if (std::memcmp(source, row(check.frame, clean - int(proofDistance) + i), bytes)) return false;
        const auto* pixels = reinterpret_cast<const QRgb*>(source);
        if (std::any_of(pixels, pixels + width, [](QRgb pixel) { return qAlpha(pixel) != 255; }))
            return false;
        std::memcpy(extended.scanLine(up ? missing - 1 - i : image.height() + i), source, bytes);
    }
    segment.image = extended;
    segment.trimTop = segment.trimBottom = segment.revealRows = 0;
    segment.edgeEvidence.clear();
    return true;
}

} // namespace snaptray::scrollcapture::regional
