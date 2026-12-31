#include "recording/RecordingFrameFilter.h"
#include <QPainter>

namespace SnapTray {
namespace {
// Use one preview instant for all titles and shapes, including both sides
// of the zoom transform. Normally this is the start of the frame. If a
// whole retained annotation fits inside the hold, sample its midpoint.
// Prefer the longest visible interval, then the earliest one on ties.
qint64 annotationTime(const OverlayTrack& overlays, const ShapeTrack& shapes,
                      const TimelineMap& timeline, qint64 clipEnd, qint64 start, qint64 end)
{
    if (end <= start || (overlays.isEmpty() && shapes.isEmpty())) return start;
    qint64 partStart = 0;
    const int index = timeline.segmentAt(start);
    if (index >= 0) {
        const auto& part = timeline.segments()[size_t(index)];
        partStart = part.startMs;
        clipEnd = clipEnd < 0 ? part.endMs : qMin(clipEnd, part.endMs);
    }
    qint64 sample = start;
    qint64 longest = 0;
    const auto consider = [&](qint64 from, qint64 to) {
        from = qMax(from, partStart);
        if (clipEnd >= 0) to = to < 0 ? clipEnd : qMin(to, clipEnd);
        if (from < start || to <= from || to > end) return;
        const auto duration = to - from;
        const auto middle = from + duration / 2;
        if (duration > longest || (duration == longest && middle < sample)) {
            sample = middle;
            longest = duration;
        }
    };
    for (const auto& title : overlays.segments) consider(title.startMs, title.endMs);
    for (const auto& shape : shapes.segments) consider(shape.startMs, shape.endMs);
    return sample;
}
} // namespace

std::function<void(QImage&, qint64, qint64)> recordingFrameFilter(
    const PreviewEditState& state, const QSize& videoSize, const TimelineMap& editTimeline,
    std::shared_ptr<const CursorTimeline> timeline, std::shared_ptr<const KeyTimeline> keyTimeline,
    std::shared_ptr<const ZoomTrack> preparedZoom, qint64 clipEndMs, double outputFps)
{
    const QRectF bounds = state.crop.isEmpty() ? QRectF(QPointF(), QSizeF(videoSize)) : QRectF(state.crop);
    const auto availability = CursorEffectAvailability::of(timeline.get());
    const auto cursor = availability.cursor && (state.cursor.showCursor || (state.cursor.clickStyle != CursorEffectSettings::ClickStyle::Off && availability.clicks))
        ? std::make_shared<CursorEffectRenderer>(*timeline, state.cursor,
              clipEndMs >= 0 ? clipEndMs : (editTimeline.isEmpty() ? -1 : editTimeline.sourceEndMs()))
        : std::shared_ptr<CursorEffectRenderer>();
    if (cursor && !editTimeline.isEmpty()) cursor->setTimeline(editTimeline);
    if (cursor) cursor->setLoopBounds(bounds);
    const bool loopBack = state.cursor.loopBack;
    std::shared_ptr<const ZoomTrack> zoom = std::move(preparedZoom);
    if (!zoom && state.zoom.isActive()) {
        auto built = std::make_shared<ZoomTrack>(state.zoom);
        if (timeline) built->prepareFollow(*timeline, state.cursor, editTimeline, bounds);
        zoom = std::move(built);
    }
    const auto redaction = state.redaction.isEmpty() ? std::shared_ptr<RedactionTrack>()
        : std::make_shared<RedactionTrack>(state.redaction);
    const auto appearance = state.appearance.enabled && !bounds.isEmpty()
        ? std::make_shared<const RecordingAppearanceRenderer>(state.appearance, bounds.size().toSize(),
              state.appearance.background == RecordingAppearance::Background::Image
                  ? QImage(state.appearance.imagePath) : QImage())
        : std::shared_ptr<const RecordingAppearanceRenderer>();
    const bool blurredBackground = appearance
        && state.appearance.background == RecordingAppearance::Background::BlurredVideo;
    std::shared_ptr<KeyOverlayRenderer> keys;
    if (keyTimeline && state.keys.enabled) {
        keys = std::shared_ptr<KeyOverlayRenderer>(new KeyOverlayRenderer(*keyTimeline, state.keys),
            [held = keyTimeline](KeyOverlayRenderer* renderer) { delete renderer; });
        keys->setTimeline(editTimeline);
    }
    const auto overlays = std::make_shared<const OverlayTrack>(state.overlays);
    const auto shapes = std::make_shared<const ShapeTrack>(state.shapes);
    return [shapes, timeline, editTimeline, cursor, zoom, redaction, appearance, blurredBackground, keys, overlays, bounds, videoSize, loopBack, clipEndMs, outputFps](
               QImage& frame, qint64 sourceMs, qint64 sourceEndMs) {
        if (frame.format() != QImage::Format_RGB32 && frame.format() != QImage::Format_ARGB32_Premultiplied) {
            frame = frame.convertToFormat(QImage::Format_RGB32);
        }
        if (frame.isNull()) return;
        // Masks first, on the source content: nothing they cover can come
        // back through the zoom's resampling.
        // Never skip masks for lack of geometry: without a known size the
        // frame itself is the source area.
        if (redaction) {
            // Preserve conservative lookahead within the current kept part only.
            // Neither a held frame nor the legacy guard may include a deleted gap.
            qint64 maskEndMs = qMax(sourceEndMs, sourceMs + SnapTray::RedactionTrack::kFrameHoldMs);
            const int part = editTimeline.segmentAt(sourceMs);
            if (part >= 0)
                maskEndMs = qMin(maskEndMs, editTimeline.segments()[size_t(part)].endMs);
            redaction->apply(frame, sourceMs,
                             bounds.isEmpty() ? QRectF(QPointF(0, 0), QSizeF(frame.size())) : bounds, maskEndMs);
        }
        if (frame.isNull()) return;
        const auto annotationMs = annotationTime(*overlays, *shapes, editTimeline, clipEndMs, sourceMs, sourceEndMs);
        shapes->paint(frame, annotationMs, ShapeSegment::Content, bounds, videoSize);
        // A blurred background comes from the masked picture, before zoom and
        // pointer: nothing a mask covers can show through it.
        const QImage blurSource = blurredBackground
            ? SnapTray::RecordingAppearanceRenderer::blurSourceFor(frame) : QImage();
        // The frame shows `bounds`; a zoom shows part of it, scaled to fill.
        QRectF shown = bounds;
        if (zoom) {
            shown = zoom->loopViewportAt(sourceMs, bounds, editTimeline, loopBack, clipEndMs);
            zoom->resample(frame, sourceMs, bounds, editTimeline, loopBack, outputFps, clipEndMs);
        }
        if (frame.isNull()) return;
        if (cursor) cursor->paint(frame, sourceMs, {shown, videoSize, frame.size()});
        if (keys) keys->paint(frame, sourceMs);
        overlays->paint(frame, annotationMs);
        shapes->paint(frame, annotationMs, ShapeSegment::Screen, bounds, videoSize);
        if (appearance) frame = appearance->compose(frame, blurSource);
    };
}

} // namespace SnapTray
