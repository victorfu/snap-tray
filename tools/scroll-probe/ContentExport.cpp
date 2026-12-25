#include "ContentExport.h"

#include <QDir>
#include <QJsonArray>
#include <QMap>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QSaveFile>
#include <QTemporaryFile>

#include <cmath>

namespace snaptray::scrollcapture::probe {

QString webPositionConflict(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                            const ShiftEstimate& visual)
{
    const auto role = QStringLiteral("contentsRole");
    if (before.diagnostics.value(role) != QStringLiteral("AXWebArea")) return {};
    if (after.diagnostics.value(role) != before.diagnostics.value(role) || before.bounds != after.bounds)
        return QStringLiteral("web_target_changed");
    const auto frame = QStringLiteral("contentsFrame");
    const auto height = QStringLiteral("height");
    if (before.diagnostics.value(frame).toObject().value(height)
        != after.diagnostics.value(frame).toObject().value(height))
        return QStringLiteral("web_height_changed");
    if (visual.status != ShiftEstimate::Status::Found || !before.position.fraction
        || !after.position.fraction) return {};
    const double delta = *after.position.fraction - *before.position.fraction;
    if (!std::isfinite(delta) || (visual.shift > 0 && delta <= 0)
        || (visual.shift < 0 && delta >= 0) || (visual.shift == 0 && delta != 0))
        return QStringLiteral("web_progress_conflict");
    return {};
}

// Diagnostic only: an AXWebArea may describe the viewport itself. Never
// synthesize a platform offset or use this calculation as a shift prior.
QJsonObject webPositionEvidence(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                                const ShiftEstimate& visual, double scale)
{
    QJsonObject result;
    const auto report = [&](const QString& status) {
        result.insert("status", status);
        return result;
    };
    const auto conflict = webPositionConflict(before, after, visual);
    if (!conflict.isEmpty()) return report(conflict);
    if (before.diagnostics.value("contentsRole") != QStringLiteral("AXWebArea")
        || !before.position.fraction || !after.position.fraction
        || visual.status != ShiftEstimate::Status::Found || visual.shift == 0
        || !std::isfinite(scale) || scale <= 0 || before.bounds.isEmpty())
        return report(QStringLiteral("unavailable"));

    const auto first = before.diagnostics.value("contentsFrame").toObject();
    const auto last = after.diagnostics.value("contentsFrame").toObject();
    if (!first.value("height").isDouble() || !first.value("y").isDouble() || !last.value("y").isDouble()
        || first.value("width") != last.value("width") || first.value("x") != last.value("x"))
        return report(QStringLiteral("geometry_unavailable"));
    const double range = first.value("height").toDouble() - before.bounds.height();
    if (range <= 0) return report(QStringLiteral("viewport_only"));
    const double start = before.bounds.y() - first.value("y").toDouble();
    const double end = after.bounds.y() - last.value("y").toDouble();
    const double startError = (start - range * *before.position.fraction) * scale;
    const double endError = (end - range * *after.position.fraction) * scale;
    const double shiftError = (end - start) * scale - visual.shift;
    result.insert("startPt", start);
    result.insert("endPt", end);
    result.insert("rangePt", range);
    result.insert("fractionErrorBeforePx", startError);
    result.insert("fractionErrorAfterPx", endError);
    result.insert("visualErrorPx", shiftError);
    constexpr double kHalfPixel = 0.5;
    if (start < 0 || start > range || end < 0 || end > range
        || std::abs(startError) > kHalfPixel || std::abs(endError) > kHalfPixel)
        return report(QStringLiteral("fraction_disagrees"));
    if (std::abs(shiftError) > kHalfPixel) return report(QStringLiteral("image_disagrees"));
    return report(QStringLiteral("consistent"));
}

namespace {
const QString kWebOrigin = QStringLiteral("experimental.AXWebArea.origin");
}

// Work on a probe-local snapshot. The absolute candidate is the displacement
// of the document origin, never the fraction multiplied by an assumed range.
ScrollAreaSnapshot safariCandidate(ScrollAreaSnapshot area)
{
    auto& pos = area.position;
    const auto frame = area.diagnostics.value("contentsFrame").toObject();
    if (area.diagnostics.value("bundleIdentifier") != QStringLiteral("com.apple.Safari")
        || area.diagnostics.value("contentsRole") != QStringLiteral("AXWebArea")
        || area.level != 0 || area.availableLevels != 1 || area.bounds.isEmpty()
        || !pos.sources.contains(QStringLiteral("AXVerticalScrollBar.AXValue"))
        || !pos.fraction || !std::isfinite(*pos.fraction) || *pos.fraction < 0 || *pos.fraction > 1
        || pos.offset || pos.contentHeight
        || !frame.value("x").isDouble() || !frame.value("y").isDouble()
        || frame.value("x").toDouble() != area.bounds.x()
        || frame.value("width").toDouble() != area.bounds.width()
        || frame.value("height").toDouble() <= area.bounds.height()) return area;

    const double height = frame.value("height").toDouble();
    const double offset = area.bounds.y() - frame.value("y").toDouble();
    const double range = height - area.bounds.height();
    if (!std::isfinite(offset) || !std::isfinite(range) || offset < 0 || offset > range
        || ((*pos.fraction == 0) != (offset == 0)) || ((*pos.fraction == 1) != (offset == range)))
        return area;
    pos.offset = offset;
    pos.contentHeight = height;
    pos.sources << kWebOrigin;
    return area;
}

std::optional<int> safariOverlayStepLimit(const ScrollAreaSnapshot& first, int maxSteps)
{
    if (maxSteps <= 0 || !first.position.sources.contains(kWebOrigin)
        || !first.position.contentHeight || first.bounds.isEmpty()) return std::nullopt;
    const double height = *first.position.contentHeight;
    const double viewport = first.bounds.height();
    const auto bar = first.diagnostics.value("scrollBarFrame").toObject();
    const double track = bar.value("height").toDouble();
    const double width = bar.value("width").toDouble();
    if (!std::isfinite(height) || height <= viewport || !(track > 0 && track <= viewport)
        || !(width > 0 && width < track)) return std::nullopt;

    // The thumb travels down as the content moves up. A large step can
    // align the newly exposed background with background beyond the old
    // thumb, which correctly triggers the conservative edge veto. Aim to
    // keep their relative travel within the thumb, allowing for rounded
    // ends. This estimate only caps input; every pixel check still runs.
    const double ratio = track / height;
    const double thumb = viewport * ratio;
    const double endAllowance = width / 2;
    const int cap = static_cast<int>(std::floor((thumb - endAllowance) / (1.0 + ratio)));
    if (cap < 1 || double(cap) * maxSteps < height - viewport) return std::nullopt;
    return cap;
}

// Three distinct, ordered objects. The platform retains their identities
// and rechecks the collection size and indices on every snapshot.
static QVector<QRectF> anchorBoxes(const ScrollAreaSnapshot& area)
{
    const auto& d = area.diagnostics;
    const auto frames = d.value("anchorFrames").toArray();
    const auto kind = d.value("anchorKind").toString();
    const bool chrome = kind == "chrome_range" && d.value("bundleIdentifier") == "com.google.Chrome"
        && d.value("contentsRole") == "AXWebArea";
    const bool finder = kind == "finder_row" && d.value("bundleIdentifier") == "com.apple.finder"
        && d.value("contentsRole") == "AXOutline";
    if ((!chrome && !finder) || area.bounds.isEmpty() || frames.size() != 3
        || d.value("anchorItemCount").toInteger() < 3) return {};
    QVector<QRectF> boxes;
    for (const auto& value : frames) {
        const auto o = value.toObject();
        if (!o.value("x").isDouble() || !o.value("y").isDouble()) return {};
        QRectF rect(o.value("x").toDouble(), o.value("y").toDouble(),
                    o.value("width").toDouble(), o.value("height").toDouble());
        if (!rect.isValid() || !std::isfinite(rect.bottom())
            || (chrome && rect.top() <= area.bounds.top())
            || rect.left() < area.bounds.left() || rect.right() > area.bounds.x() + area.bounds.width()
            || (!boxes.isEmpty() && rect.top() < boxes.last().bottom())) return {};
        boxes.append(rect);
    }
    return boxes;
}

// A visible paragraph is useful only while it is completely inside the
// same viewport. Native sampling verifies the retained AX object sequence.
static QMap<int, QRectF> visibleBlocks(const ScrollAreaSnapshot& area)
{
    const auto& d = area.diagnostics;
    const auto count = d.value("anchorItemCount").toInteger();
    const auto bundle = d.value("bundleIdentifier");
    if (d.value("anchorKind") != "chrome_visible"
        || (bundle != "com.google.Chrome" && bundle != "com.google.chrome.for.testing")
        || d.value("contentsRole") != "AXWebArea" || area.level != 0 || area.availableLevels != 1
        || area.bounds.isEmpty() || count < 3) return {};
    const QRectF viewport(area.bounds);
    QMap<int, QRectF> result;
    for (const auto& entry : d.value("anchorFrames").toArray()) {
        const auto box = entry.toObject();
        const int index = box.value("index").toInt(-1);
        const QRectF rect(box.value("x").toDouble(), box.value("y").toDouble(),
                          box.value("width").toDouble(), box.value("height").toDouble());
        if (index < 0 || index >= count || !box.value("x").isDouble() || !box.value("y").isDouble()
            || !rect.isValid() || !viewport.contains(rect) || rect.top() <= viewport.top()
            || rect.bottom() >= viewport.bottom()
            || (!result.isEmpty() && (index <= result.lastKey() || rect.top() < result.last().bottom())))
            return {};
        result.insert(index, rect);
    }
    if (result.size() < 3 || result.last().top() - result.first().top() < viewport.height() / 2) return {};
    return result;
}

static std::optional<double> visibleBlockShift(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after)
{
    if (before.processId != after.processId || before.bounds != after.bounds
        || before.diagnostics.value("bundleIdentifier") != after.diagnostics.value("bundleIdentifier")
        || before.diagnostics.value("anchorItemCount") != after.diagnostics.value("anchorItemCount")) return {};
    const auto first = visibleBlocks(before);
    const auto last = visibleBlocks(after);
    int matches = 0;
    double shift = 0;
    double firstY = 0;
    double lastY = 0;
    for (auto it = first.cbegin(); it != first.cend(); ++it) {
        const auto next = last.constFind(it.key());
        if (next == last.cend()) continue;
        const double delta = it->top() - next->top();
        if (it->size() != next->size() || it->x() != next->x() || (matches && delta != shift)) return {};
        if (!matches) firstY = it->top();
        lastY = it->top();
        shift = delta;
        ++matches;
    }
    if (matches < 3 || lastY - firstY < before.bounds.height() / 2.0) return {};
    return shift;
}

ScrollAreaSnapshot visibleChromeCandidate(ScrollAreaSnapshot area, const ScrollAreaSnapshot* previous)
{
    const auto blocks = visibleBlocks(area);
    if (blocks.isEmpty() || area.position.offset || area.position.contentHeight || area.position.fraction)
        return area;
    // Only AX geometry contributes to this segment-local coordinate.
    // Never use a requested wheel amount or an image estimate to fill gaps.
    if (previous) {
        const auto delta = visibleBlockShift(*previous, area);
        if (!delta || !previous->position.offset || !previous->diagnostics.value("anchorsReady").toBool())
            return area;
        area.position.offset = *previous->position.offset + *delta;
    } else {
        area.position.offset = area.bounds.top() - blocks.first().top();
    }
    area.position.sources << QStringLiteral("experimental.visibleChromeBlocks");
    area.diagnostics.insert("anchorsReady", true);
    return area;
}

// A trusted test controller observes the root scroller independently of AX.
// Only the first sample can establish an origin. Later samples must agree
// exactly with the displacement of the retained AX blocks.
ScrollAreaSnapshot chromeDocumentCandidate(ScrollAreaSnapshot area, const ScrollAreaSnapshot* previous,
                                           const QJsonObject& sample)
{
    auto candidate = visibleChromeCandidate(area, previous);
    const auto blocks = visibleBlocks(candidate);
    const int height = sample.value("height").toInt(-1);
    const qint64 range = qint64(height) - area.bounds.height();
    const double y = sample.value("top").toDouble(-1);
    const auto document = sample.value("document").toString();
    const auto window = area.diagnostics.value("windowBounds").toObject();
    if (!candidate.diagnostics.value("anchorsReady").toBool() || blocks.isEmpty()
        || !sample.value("active").toBool() || document.isEmpty()
        || sample.value("pid").toInteger(-1) != area.processId
        || window.isEmpty() || sample.value("window").toObject() != window
        || sample.value("width").toInt() != area.bounds.width()
        || sample.value("view").toInt() != area.bounds.height()
        || sample.value("scale").toDouble() <= 0 || range <= 0 || !std::isfinite(y) || y < 0 || y > range
        || (y == 0 && blocks.firstKey() != 0)
        || (previous && (previous->diagnostics.value("chromeDocument") != document
            || previous->diagnostics.value("chromeScale") != sample.value("scale")
            || previous->position.contentHeight != height))) {
        area.diagnostics.insert("chromeGeometryRejected", true);
        return area;
    }
    if (previous && candidate.position.offset != y) {
        // AX may lag the compositor. Keep only the AX coordinate so the
        // existing bounded sync loop can re-read both providers and pixels.
        candidate.diagnostics.insert("anchorsReady", false);
        return candidate;
    }
    if (y == range && blocks.lastKey() != area.diagnostics.value("anchorItemCount").toInt() - 1)
        return area;
    candidate.diagnostics.insert("chromeDocument", document);
    candidate.diagnostics.insert("chromeScale", sample.value("scale"));
    auto& pos = candidate.position;
    pos.sources << QStringLiteral("experimental.chromeRootScroller");
    pos.offset = y;
    pos.contentHeight = height;
    pos.fraction = y / range;
    pos.atTop = y == 0;
    pos.atBottom = y == range;
    return candidate;
}

ScrollAreaSnapshot structuralCandidate(ScrollAreaSnapshot area)
{
    const auto boxes = anchorBoxes(area);
    if (boxes.isEmpty()) return area;
    if (area.diagnostics.value("anchorKind") == "chrome_range") {
        // Relative to a fixed trailing glyph, not a page origin. A
        // visible first/last glyph cannot prove that a page margin is visible.
        if (area.level != 0 || area.availableLevels != 1 || area.position.offset
            || area.position.fraction || area.position.contentHeight) return area;
        area.position.offset = area.bounds.top() - boxes.last().top();
        area.position.sources << QStringLiteral("experimental.AXBoundsForRange");
    } else if (!area.position.sources.contains(QStringLiteral("AXContents"))) {
        return area;
    }
    area.diagnostics.insert("anchorsReady", true);
    return area;
}

QString anchorConflict(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                       const ShiftEstimate& visual, double scale)
{
    if (before.diagnostics.value("anchorKind") == "chrome_visible") {
        const auto delta = visibleBlockShift(before, after);
        if (!delta || !before.position.offset || !after.position.offset
            || !before.diagnostics.value("anchorsReady").toBool() || !after.diagnostics.value("anchorsReady").toBool()
            || !std::isfinite(scale) || scale <= 0 || visual.status != ShiftEstimate::Status::Found)
            return QStringLiteral("anchor_evidence_missing");
        if (*before.position.offset + *delta != *after.position.offset
            || std::abs(*delta * scale - visual.shift) > 0.5)
            return QStringLiteral("anchor_motion_disagrees");
        return {};
    }
    const auto first = anchorBoxes(before);
    const auto last = anchorBoxes(after);
    if (first.isEmpty() || last.isEmpty() || !before.position.offset || !after.position.offset
        || !before.diagnostics.value("anchorsReady").toBool() || !after.diagnostics.value("anchorsReady").toBool()
        || !std::isfinite(scale) || scale <= 0 || visual.status != ShiftEstimate::Status::Found)
        return QStringLiteral("anchor_evidence_missing");
    if (before.processId != after.processId || before.bounds != after.bounds
        || before.diagnostics.value("anchorKind") != after.diagnostics.value("anchorKind")
        || before.diagnostics.value("anchorItemCount") != after.diagnostics.value("anchorItemCount"))
        return QStringLiteral("anchor_target_changed");
    constexpr double kHalfPixel = 0.5;
    const double platform = (*after.position.offset - *before.position.offset) * scale;
    if (!std::isfinite(platform) || std::abs(platform - visual.shift) > kHalfPixel)
        return QStringLiteral("anchor_position_disagrees");
    for (int i = 0; i < first.size(); ++i) {
        if (first[i].x() != last[i].x() || first[i].size() != last[i].size())
            return QStringLiteral("anchor_geometry_changed");
        const double shift = (first[i].y() - last[i].y()) * scale;
        if (std::abs(shift - visual.shift) > kHalfPixel || std::abs(shift - platform) > kHalfPixel)
            return QStringLiteral("anchor_motion_disagrees");
    }
    return {};
}

QJsonObject textAnchorEvidence(const ScrollAreaSnapshot& before, const ScrollAreaSnapshot& after,
                               const ShiftEstimate& visual, double scale)
{
    const auto key = QStringLiteral("textAnchorFrame");
    if (!before.diagnostics.contains(key) && !after.diagnostics.contains(key)) return {};
    const auto first = before.diagnostics.value(key).toObject();
    const auto last = after.diagnostics.value(key).toObject();
    QJsonObject result{{"before", first}, {"after", last}, {"status", "unavailable"}};
    const auto rect = [](const QJsonObject& value) {
        return QRectF(value.value("x").toDouble(), value.value("y").toDouble(),
                      value.value("width").toDouble(), value.value("height").toDouble());
    };
    const auto a = rect(first);
    const auto b = rect(last);
    if (!a.isValid() || !b.isValid() || before.bounds != after.bounds
        || !(scale > 0) || !std::isfinite(scale)) return result;
    // Chromium can clip the same AXStaticText node to the viewport. Its
    // origin is meaningful only while both boxes remain fully interior.
    const QRectF interior = QRectF(before.bounds).adjusted(1, 1, -1, -1);
    if (!interior.contains(a) || !interior.contains(b) || a.size() != b.size() || a.x() != b.x()) {
        result.insert("status", "clipped_or_changed");
        return result;
    }
    const double shift = (a.y() - b.y()) * scale;
    result.insert("shiftPx", shift);
    if (visual.status == ShiftEstimate::Status::Found) {
        result.insert("status", std::abs(shift - visual.shift) <= 0.5 ? "consistent" : "disagrees");
    }
    return result;
}

bool sameRestartDocument(const ScrollAreaSnapshot& changed, const ScrollAreaSnapshot& current)
{
    return changed.diagnostics.value("webDocumentVerified").toBool()
        && current.diagnostics.value("webDocumentVerified").toBool()
        && changed.processId == current.processId && changed.bounds == current.bounds
        && changed.level == current.level && changed.role == current.role
        && changed.position.contentHeight && changed.position.contentHeight == current.position.contentHeight
        && current.position.sources.contains(kWebOrigin);
}

bool positionSupportsShift(double offsetDeltaPx, int measuredShiftPx, int tolerancePx)
{
    if (!std::isfinite(offsetDeltaPx)) return false;
    if (measuredShiftPx == 0) return std::abs(offsetDeltaPx) < 0.5;
    // A provider that has not advanced cannot confirm observed motion, even
    // when its reported offset falls inside the pixel search window.
    return (measuredShiftPx > 0 ? offsetDeltaPx >= 0.5 : offsetDeltaPx <= -0.5)
        && std::abs(offsetDeltaPx - measuredShiftPx) <= tolerancePx;
}

QString positionSyncUnavailableReason(bool settled, bool hasOffsetBefore, bool hasOffsetAfter,
                                      const ShiftEstimate& visual)
{
    if (!settled) return QStringLiteral("not_settled");
    if (!hasOffsetBefore) return QStringLiteral("position_missing_offset_before");
    if (!hasOffsetAfter) return QStringLiteral("position_missing_offset_after");
    if (visual.status != ShiftEstimate::Status::Found)
        return QStringLiteral("visual_shift_") + QLatin1String(shiftEstimateStatusName(visual.status));
    return {};
}

ContentRepeat validateContentRepeat(const QImage& before, const QImage& after,
                                    FrameSettleDetector::Outcome settle,
                                    const QString& positionSync, bool sameBounds,
                                    const ShiftEstimate& dominant, const QString& syncUnavailableReason)
{
    const auto rejected = [](const QString& reason) { return ContentRepeat{std::nullopt, reason, false}; };
    if (before.isNull() || after.isNull()) return rejected(QStringLiteral("capture_failed"));
    if (settle != FrameSettleDetector::Outcome::Settled) {
        return rejected(QStringLiteral("settle_") + QLatin1String(settleOutcomeName(settle)));
    }
    if (!sameBounds || before.size() != after.size()) return rejected(QStringLiteral("geometry_changed"));
    // Use the reason recorded by the sync gate, not the later prior-constrained estimate.
    if (positionSync == QLatin1String("not_available")
        && !syncUnavailableReason.isEmpty()) {
        return rejected(syncUnavailableReason);
    }
    if (positionSync != QLatin1String("within_search_window")) {
        return rejected(QStringLiteral("position_sync_") + positionSync);
    }
    if (before == after) return {std::nullopt, {}, true};
    if (dominant.status != ShiftEstimate::Status::Found) {
        return rejected(QStringLiteral("dominant_shift_") + QLatin1String(shiftEstimateStatusName(dominant.status)));
    }
    if (dominant.shift <= 0) return rejected(QStringLiteral("non_positive_shift"));
    if (dominant.shift >= before.height() / 2) return rejected(QStringLiteral("shift_too_large"));
    return {ScrollContentPair{before, after, dominant.shift}, {}, false};
}

QString contentOutputPathError(const QString& path)
{
    const QFileInfo destination(path);
    if (destination.exists() && !destination.isFile()) return QStringLiteral("destination is not a regular file");
    const QDir parent = destination.absoluteDir();
    if (!parent.exists()) return QStringLiteral("parent directory does not exist");
    QTemporaryFile check(parent.filePath(QStringLiteral(".snaptray-content-XXXXXX")));
    if (!check.open()) return check.errorString();
    return {};
}

ContentSaveResult saveContentImage(const QImage& image, const QString& path,
                                   const std::function<bool()>& cancelled,
                                   const std::function<bool()>& beginCommit)
{
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)) return {QStringLiteral("open"), output.errorString()};
    QImageWriter writer(&output, "PNG");
    if (!writer.write(image)) {
        const QString detail = writer.errorString();
        output.cancelWriting();
        return {QStringLiteral("encode"), detail};
    }
    if ((cancelled && cancelled()) || (beginCommit && !beginCommit())) {
        output.cancelWriting();
        return {QStringLiteral("interrupted"), {}};
    }
    if (!output.commit()) return {QStringLiteral("commit"), output.errorString()};
    return {};
}

static void describeExport(QJsonObject& content, const ScrollContentResult& assembled)
{
    const QRect& rect = assembled.contentRect;
    content.insert(QStringLiteral("status"), QStringLiteral("exported"));
    content.insert(QStringLiteral("viewportPx"), QJsonObject{{QStringLiteral("x"), rect.x()},
        {QStringLiteral("y"), rect.y()}, {QStringLiteral("width"), rect.width()},
        {QStringLiteral("height"), rect.height()}});
    content.insert(QStringLiteral("outputWidth"), assembled.image.width());
    content.insert(QStringLiteral("outputHeight"), assembled.image.height());
    content.insert(QStringLiteral("initialFrameFullWidth"), true);
    content.insert(QStringLiteral("excludedColumns"), QStringLiteral("transparent_after_initial_frame"));
    content.insert(QStringLiteral("overlapValidation"), QStringLiteral("exact_pixels_all_pairs"));
}

QString AutoScrollSession::checkTarget(const ScrollAreaSnapshot& area) const
{
    const auto& pos = area.position;
    if (area.diagnostics.contains("webDocumentVerified") && !area.diagnostics.value("webDocumentVerified").toBool())
        return QStringLiteral("web_document_unverified");
    if (area.bounds.isEmpty() || area.bounds != m_start.bounds || area.processId != m_start.processId
        || area.level != m_start.level || area.role != m_start.role
        || area.diagnostics.value("contentsRole") != m_start.diagnostics.value("contentsRole"))
        return QStringLiteral("target_changed");
    if (m_chrome) {
        if (!area.diagnostics.value("anchorsReady").toBool()
            || area.diagnostics.value("chromeDocument").toString().isEmpty()
            || area.diagnostics.value("chromeDocument") != m_start.diagnostics.value("chromeDocument")
            || !pos.sources.contains("experimental.visibleChromeBlocks")
            || !pos.sources.contains("experimental.chromeRootScroller")
            || pos.contentHeight != m_start.position.contentHeight
            || !pos.offset || !pos.contentHeight || !pos.fraction || !pos.atTop || !pos.atBottom)
            return QStringLiteral("chrome_geometry_unverified");
        return {};
    }
    if (!pos.sources.contains(m_safari ? kWebOrigin : QStringLiteral("AXContents"))
        || !pos.sources.contains(QStringLiteral("AXVerticalScrollBar.AXValue"))
        || !pos.offset || !pos.fraction || !pos.contentHeight || !pos.atTop || !pos.atBottom
        || !std::isfinite(*pos.offset) || !std::isfinite(*pos.fraction) || !std::isfinite(*pos.contentHeight)
        || *pos.fraction < 0 || *pos.fraction > 1 || *pos.contentHeight <= 0)
        return QStringLiteral("position_unavailable");
    if (pos.contentHeight != m_start.position.contentHeight) return QStringLiteral("height_changed");
    return {};
}

int AutoScrollSession::nextAmount(const ScrollAreaSnapshot& before, bool adaptive)
{
    if (stopped()) return 0;
    if (!m_stream.count()) m_start = m_last = before;
    m_error = checkTarget(before);
    if (!m_error.isEmpty()) return 0;
    const auto& pos = before.position;
    if (!m_chrome && !m_stream.count() && before.diagnostics.value("anchorsReady").toBool()) {
        const auto rows = anchorBoxes(before);
        if (rows.isEmpty() || !QRectF(before.bounds).contains(rows.first())) {
            m_error = QStringLiteral("anchor_endpoint_unverified");
            return 0;
        }
    }
    const auto bar = before.diagnostics.value("scrollBarFrame").toObject();
    const double topOffset = m_safari ? 0.0 : before.bounds.y() - bar.value("y").toDouble(before.bounds.y());
    constexpr double kTopTolerancePt = 2.0;
    if (!m_stream.count() && (!*pos.atTop || *pos.fraction != 0 || *pos.atBottom
                              || std::abs(*pos.offset - topOffset) > kTopTolerancePt))
        m_error = QStringLiteral("start_not_at_top");
    else if (pos.offset != m_last.position.offset || pos.fraction != m_last.position.fraction
             || pos.atBottom != m_last.position.atBottom)
        m_error = QStringLiteral("position_discontinuous");
    if (!m_error.isEmpty()) return 0;

    // Native measurements: avoid a two-row Finder period and use the
    // 64-point Preview step. Leave at least two thirds of the viewport.
    constexpr int kListStep = 38;
    constexpr int kDocumentStep = 64;
    const int step = before.diagnostics.value("contentsRole") == QStringLiteral("AXOutline")
        ? kListStep : kDocumentStep;
    const int limit = before.bounds.height() / 3;
    int amount = std::min(step, limit);
    if (adaptive && step == kListStep && before.diagnostics.value("anchorsReady").toBool()) {
        // Prefer a longer whole-pixel step only on uniform lists. Avoid
        // stepping by an exact row period, which aliases repeated icons.
        const auto rows = anchorBoxes(before);
        const auto count = before.diagnostics.value("anchorItemCount").toInteger();
        if (!rows.isEmpty() && rows.first().height() == rows[1].height()
            && rows.first().height() == rows.last().height()) {
            const double pitch = rows.first().height();
            const bool uniform = rows[1].y() - rows.first().y() == (count / 2) * pitch
                && rows.last().y() - rows.first().y() == (count - 1) * pitch;
            const int candidate = std::min(kDocumentStep, limit);
            if (uniform && pitch * 3 <= candidate && std::fmod(double(candidate), pitch) != 0)
                amount = candidate;
        }
    }
    if (adaptive && step == kDocumentStep) {
        // Use the measured 64 pt cadence for document rendering. Retain
        // at least two thirds of the viewport, even on the last input.
        const double remaining = *pos.contentHeight - *pos.offset - before.bounds.height();
        constexpr int kLargeStep = 2 * kDocumentStep;
        if (limit >= kLargeStep && remaining >= kLargeStep) amount = kLargeStep;
        // Avoid a tiny extra scroll if the remaining distance fits in
        // this step's overlap budget. Never infer completion from this.
        if (remaining > amount && remaining <= limit && remaining < amount + kDocumentStep / 2)
            amount = static_cast<int>(std::ceil(remaining));
    }
    if (!amount) m_error = QStringLiteral("viewport_too_small");
    return amount;
}

// A border or rounded corner can spoil a strip hash while the next
// column carries part of a glyph. Once the displacement is independently
// verified, individual changing pixels can veto a crop, never prove motion.
static QRect movingWebColumns(const ScrollContentPair& pair)
{
    const auto before = pair.before.convertToFormat(QImage::Format_ARGB32);
    const auto after = pair.after.convertToFormat(QImage::Format_ARGB32);
    if (before.isNull() || after.isNull() || before.size() != after.size()
        || pair.shift <= 0 || pair.shift >= before.height()) return {};
    const int width = before.width();
    const int threshold = ShiftEstimatorOptions{}.minDistinctMatches;
    QVector<int> matches(width, 0);
    int left = width;
    int right = -1;
    for (int y = 0; y < before.height() - pair.shift; ++y) {
        const auto* original = reinterpret_cast<const QRgb*>(before.constScanLine(y));
        const auto* shifted = reinterpret_cast<const QRgb*>(before.constScanLine(y + pair.shift));
        const auto* current = reinterpret_cast<const QRgb*>(after.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            if (original[x] != current[x] && shifted[x] == current[x] && ++matches[x] == threshold) {
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
    }
    return left <= right ? QRect(left, 0, right - left + 1, 1) : QRect{};
}

void AutoScrollSession::accept(const ContentRepeat& repeat, const ScrollAreaSnapshot& after, double scale)
{
    if (stopped()) return;
    if (!repeat.error.isEmpty()) { m_error = repeat.error; return; }
    if (!repeat.pair || repeat.noMotion) { m_error = QStringLiteral("no_motion_before_bottom"); return; }
    m_error = checkTarget(after);
    if (!m_error.isEmpty()) return;
    if (!m_stream.count()) m_scale = scale;
    const auto& pair = *repeat.pair;
    if (!std::isfinite(scale) || scale <= 0 || m_scale != scale
        || pair.before.size() != QSize(qRound(after.bounds.width() * scale), qRound(after.bounds.height() * scale))) {
        m_error = QStringLiteral("geometry_changed");
        return;
    }
    if (m_chrome && after.diagnostics.value("chromeScale").toDouble() != scale) {
        m_error = QStringLiteral("chrome_scale_changed");
        return;
    }
    if (m_safari) {
        ShiftEstimate measured;
        measured.status = ShiftEstimate::Status::Found;
        measured.shift = pair.shift;
        const auto evidence = webPositionEvidence(m_last, after, measured, scale);
        if (evidence.value("status") != QStringLiteral("consistent")) {
            m_error = QStringLiteral("web_position_unverified");
            return;
        }
    }
    if (m_safari || m_chrome) {
        const QRect columns = movingWebColumns(pair);
        if (columns.isEmpty()) {
            m_error = QStringLiteral("web_motion_unverified");
            return;
        }
        m_webMovingColumns |= columns;
    }
    const auto& pos = after.position;
    if (!m_chrome && m_start.diagnostics.value("anchorsReady").toBool()) {
        const auto rows = anchorBoxes(after);
        if (rows.isEmpty() || (*pos.atBottom && !QRectF(after.bounds).contains(rows.last()))) {
            m_error = QStringLiteral("anchor_endpoint_unverified");
            return;
        }
    }
    const double delta = (*pos.offset - *m_last.position.offset) * scale;
    const double total = (*pos.offset - *m_start.position.offset) * scale;
    constexpr double kHalfPixel = 0.5;
    if (*pos.fraction <= *m_last.position.fraction || *pos.atTop
        || std::abs(delta - pair.shift) > kHalfPixel || std::abs(total - (m_shift + pair.shift)) > kHalfPixel) {
        m_error = QStringLiteral("position_conflict");
        return;
    }
    // Finder includes the fixed column header in its bounds. Its native
    // content origin is negative at the top, but the lower edge still agrees.
    constexpr double kEdgeTolerancePt = 2.0;
    const double remaining = *pos.contentHeight - *pos.offset - after.bounds.height();
    if (*pos.atBottom != (*pos.fraction == 1.0)
        || (*pos.atBottom && std::abs(remaining) > kEdgeTolerancePt)) {
        m_error = QStringLiteral("ambiguous_endpoint");
        return;
    }
    m_error = m_stream.add(pair);
    if (!m_error.isEmpty()) return;
    m_shift += pair.shift;
    if ((m_safari || m_chrome) && !m_stream.mayCoverColumns(m_webMovingColumns.left(), m_webMovingColumns.right())) {
        m_error = QStringLiteral("web_content_outside_crop");
        return;
    }
    m_last = after;
    m_bottom = *pos.atBottom;
}

QJsonObject AutoScrollSession::finish(const QString& path, const std::function<bool()>& cancelled,
                                      const std::function<ScrollAreaSnapshot()>& snapshot,
                                      const std::function<QImage(const QRect&)>& capture,
                                      const std::function<bool()>& beginCommit)
{
    QJsonObject result{{"path", path}, {"status", "rejected"}, {"complete", false},
                       {"acceptedPairs", m_stream.count()}, {"retainedBytes", m_stream.retainedBytes()},
                       {"totalShiftPx", m_shift}};
    const auto reject = [&](const QString& reason) {
        result.insert("reason", reason);
        result.insert("staleFileAtPath", QFile::exists(path));
        return result;
    };
    if (cancelled()) return reject(QStringLiteral("interrupted"));
    if (!m_error.isEmpty()) return reject(m_error);
    if (!m_bottom) return reject(QStringLiteral("repeat_limit_before_bottom"));
    QRect columns;
    if (m_chrome) {
        const auto blocks = visibleBlocks(m_last);
        if (blocks.isEmpty()) return reject(QStringLiteral("chrome_endpoint_unverified"));
        const auto& block = blocks.last();
        const int left = qFloor((block.left() - m_last.bounds.x()) * m_scale);
        const int right = qCeil((block.right() - m_last.bounds.x()) * m_scale);
        columns = QRect(left, 0, right - left, 1) | m_webMovingColumns;
    }
    const auto assembled = m_stream.finish(cancelled, columns);
    if (!assembled.ok()) return reject(assembled.error);
    if ((m_safari || m_chrome) && (m_webMovingColumns.left() < assembled.contentRect.left()
                     || m_webMovingColumns.right() > assembled.contentRect.right()))
        return reject(QStringLiteral("web_content_outside_crop"));
    if (cancelled()) return reject(QStringLiteral("interrupted"));
    // After replay, the same viewport must still show the last verified body.
    // The initial frame prefix and discarded chrome are outside this check.
    const auto last = capture(m_last.bounds);
    QRect body = assembled.contentRect;
    const auto margin = assembled.endpointRows;
    body.setBottom(assembled.image.height() - int(m_shift) - margin.height() - 1);
    if (m_chrome) {
        const auto blocks = visibleBlocks(m_last);
        if (blocks.isEmpty() || (blocks.last().bottom() - m_last.bounds.y()) * m_scale > body.bottom() + 1)
            return reject(QStringLiteral("chrome_endpoint_cropped"));
        if (!margin.isEmpty()) {
            // Only a blank continuation below the last AX block is eligible.
            const auto strip = assembled.image.copy(margin.translated(0, int(m_shift)));
            if (strip.isNull() || !last.rect().contains(margin)
                || strip != last.copy(margin).convertToFormat(QImage::Format_ARGB32))
                return reject(QStringLiteral("endpoint_margin_changed"));
            const auto color = strip.pixel(0, 0);
            for (int y = 0; y < strip.height(); ++y)
                for (int x = 0; x < strip.width(); ++x)
                    if (strip.pixel(x, y) != color) return reject(QStringLiteral("endpoint_margin_nonuniform"));
            result.insert("endpointMarginPx", QJsonObject{{"x", margin.x()}, {"y", margin.y()},
                {"width", margin.width()}, {"height", margin.height()}});
        }
    }
    const auto actual = last.copy(body).convertToFormat(QImage::Format_ARGB32);
    const auto expected = assembled.image.copy(body.translated(0, int(m_shift)));
    if (last.size() != QSize(qRound(m_last.bounds.width() * m_scale), qRound(m_last.bounds.height() * m_scale))
        || actual.isNull() || expected.isNull() || actual != expected)
        return reject(QStringLiteral("endpoint_image_changed"));
    const auto end = snapshot();
    if (m_start.diagnostics.value("anchorsReady").toBool()
        && (!end.diagnostics.value("anchorsReady").toBool()
            || end.diagnostics.value("anchorFrames") != m_last.diagnostics.value("anchorFrames")))
        return reject(QStringLiteral("anchor_endpoint_changed"));
    if (!checkTarget(end).isEmpty() || end.position.offset != m_last.position.offset
        || end.position.fraction != m_last.position.fraction || !end.position.atBottom.value_or(false))
        return reject(QStringLiteral("endpoint_changed"));
    if (cancelled()) return reject(QStringLiteral("interrupted"));
    const auto saved = saveContentImage(assembled.image, path, cancelled, beginCommit);
    if (!saved.ok()) {
        result.insert("stage", saved.stage);
        result.insert("detail", saved.detail);
        return reject(saved.stage == "interrupted" ? QStringLiteral("interrupted") : QStringLiteral("save_failed"));
    }
    describeExport(result, assembled);
    result.insert("complete", true);
    return result;
}

void ContentExportSession::add(int repeatIndex, const ContentRepeat& repeat)
{
    if (!m_error.isEmpty()) return;
    if (!repeat.error.isEmpty()) {
        m_error = repeat.error;
    } else if (repeat.noMotion) {
        if (m_stream || m_pairs.isEmpty()) m_error = QStringLiteral("no_scroll_motion");
        else if (!m_endedAtRepeat) m_endedAtRepeat = repeatIndex;
    } else if (m_endedAtRepeat) {
        m_error = QStringLiteral("motion_after_no_motion_repeat");
    } else if (!repeat.pair) {
        m_error = QStringLiteral("invalid_content_repeat");
    } else {
        const qint64 pixels = qint64(repeat.pair->before.width()) * repeat.pair->before.height() * 2;
        if (pixels > m_maxPixels - m_retainedPixels) {
            m_error = QStringLiteral("capture_budget_exceeded");
        } else {
            m_retainedPixels += pixels;
            if (m_stream) {
                m_error = m_stream->add(*repeat.pair);
                const auto span = movingWebColumns(*repeat.pair);
                m_movingColumns |= span;
                if (m_error.isEmpty() && (span.isEmpty()
                    || !m_stream->mayCoverColumns(m_movingColumns.left(), m_movingColumns.right())))
                    m_error = QStringLiteral("anchor_content_outside_crop");
            } else {
                m_pairs.append(*repeat.pair);
            }
        }
    }
    if (!m_error.isEmpty()) {
        m_failedRepeat = repeatIndex;
        m_pairs.clear();
    }
}

QJsonObject ContentExportSession::finish(const QString& path, bool interrupted,
                                         const std::function<bool()>& beginCommit,
                                         const std::function<bool(const ScrollContentResult&)>& verifyEnd,
                                         const std::function<bool()>& cancelled) const
{
    QJsonObject content{{QStringLiteral("status"), QStringLiteral("rejected")},
                        {QStringLiteral("path"), path}};
    QString error = interrupted ? QStringLiteral("interrupted") : m_error;
    if (error.isEmpty()) {
        const auto assembled = m_stream ? m_stream->finish(cancelled) : assembleScrollContent(m_pairs, m_maxPixels);
        if (!assembled.ok()) {
            error = assembled.error;
        } else if (m_stream && (m_movingColumns.left() < assembled.contentRect.left()
                                || m_movingColumns.right() > assembled.contentRect.right())) {
            error = QStringLiteral("anchor_content_outside_crop");
        } else if (m_stream && (!verifyEnd || !verifyEnd(assembled))) {
            error = QStringLiteral("anchor_endpoint_changed");
        } else {
            const auto saved = saveContentImage(assembled.image, path, cancelled, beginCommit);
            if (!saved.ok()) {
                error = QStringLiteral("save_failed");
                content.insert(QStringLiteral("stage"), saved.stage);
                content.insert(QStringLiteral("detail"), saved.detail);
            } else {
                describeExport(content, assembled);
            }
        }
    }
    if (!error.isEmpty()) {
        content.insert(QStringLiteral("reason"), error);
        content.insert(QStringLiteral("staleFileAtPath"), QFile::exists(path));
        if (m_failedRepeat) content.insert(QStringLiteral("repeatIndex"), *m_failedRepeat);
    }
    if (m_endedAtRepeat) content.insert(QStringLiteral("endedAtNoMotionRepeat"), *m_endedAtRepeat);
    return content;
}

} // namespace snaptray::scrollcapture::probe
