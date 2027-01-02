#include "WindowScrollCapture.h"

#include "PinWindowManager.h"
#include "settings/Settings.h"
#include "PlatformFeatures.h"
#include "capture/ScreenSnapshot.h"
#include "hotkey/HotkeyManager.h"
#include "pinwindow/PinWindowPlacement.h"
#include "qml/QmlOverlayManager.h"
#include "region/RegionExportManager.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RegionalColumn.h"
#include "scrollcapture/RegionalRaster.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QCoreApplication>
#include <QCursor>
#include <QColorSpace>
#include <QEvent>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QPainter>
#include <QQuickView>
#include <QRegion>
#include <QScreen>
#include <QSet>
#include <QtConcurrentRun>
#include <QtQml/qqml.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace SnapTray {
using namespace snaptray::scrollcapture;

namespace {
constexpr int kIntervalMs = 80;
constexpr int kManualMotionIntervalMs = 32;
constexpr int kStableMs = 150;
constexpr int kTimeoutMs = 2400;
constexpr int kAttachTimeoutMs = 4500;
constexpr int kNoMotionMs = 1400;
// A rejected step is judged once more. An unchanged frame first gets this
// long for a late repaint or position update.
constexpr int kRetryMs = 900;
constexpr int kBrowserPopupGraceMs = 4000;
constexpr int kActivateMs = 350;
// A backstop only. A long page stops at the image size limit first.
constexpr int kMargin = 14;
constexpr int kCaptureClearance = 8;
constexpr QMargins kCaptureMargins(kCaptureClearance, kCaptureClearance, kCaptureClearance, kCaptureClearance);
constexpr int kControlsWidth = 450;
constexpr int kMinimumControlsWidth = 380;
constexpr int kToolbarHeight = 64;
constexpr int kMinimumPreviewHeight = 160;
constexpr int kMaximumPreviewHeight = 480;
constexpr auto kPreviewSetting = "scrollCapture/showThumbnail";
constexpr double kPositionTolerancePx = 0.5;
// Device pixels. Covers the drop shadow or border of a sticky bar.
constexpr int kMaxShadeRows = 48;

// A provider can settle by a fraction of a pixel after the frame is stable.
// Allow the same tolerance as an accepted step. The document geometry and
// both endpoint flags must still agree exactly.
bool samePosition(const ScrollPosition& a, const ScrollPosition& b, qreal scale)
{
    if (a.viewportRatio != b.viewportRatio || a.contentHeight != b.contentHeight
        || a.atTop != b.atTop || a.atBottom != b.atBottom
        || a.offset.has_value() != b.offset.has_value()) return false;
    if (a.relativeOffset != b.relativeOffset || (a.relativeOffset && a.fraction != b.fraction)) return false;
    if (!a.offset) return a.fraction == b.fraction;
    return a.fraction.has_value() == b.fraction.has_value()
        && std::abs(*a.offset - *b.offset) * scale <= kPositionTolerancePx;
}

// While a relative AX measurement is reported it must corroborate the
// step. A backend may stop reporting one, never start. Safari can
// supply a fraction without a range, so cross-check later fractions
// against travel verified since attachment to detect changing heights.
bool anchorsMatch(const ScrollPosition& start, const ScrollPosition& before,
                  const ScrollPosition& after, int shift, int totalShift, qreal scale)
{
    // UIA offsets must agree both with this join and with the full travel.
    // Two half-pixel rounding errors cannot justify a missing row.
    if (start.offset || before.offset || after.offset) {
        if (!start.offset || !before.offset || !after.offset) return false;
        const double movement = (*after.offset - *before.offset) * scale;
        const double travel = (*after.offset - *start.offset) * scale;
        if (!std::isfinite(movement) || std::abs(movement - shift) > kPositionTolerancePx
            || !std::isfinite(travel) || std::abs(travel - totalShift) > kPositionTolerancePx)
            return false;
    }
    if (!before.relativeOffset || !after.relativeOffset) return !after.relativeOffset;
    if (before.fraction.has_value() != after.fraction.has_value()) return false;
    const double movement = (*after.relativeOffset - *before.relativeOffset) * scale;
    if (!std::isfinite(movement) || std::abs(movement - shift) > kPositionTolerancePx) return false;
    // Rebinding anchors must not give each step a fresh rounding budget.
    if (!start.relativeOffset) return false;
    const double actual = *after.relativeOffset - *start.relativeOffset;
    if (!std::isfinite(actual) || std::abs(actual * scale - totalShift) > kPositionTolerancePx) return false;
    if (!start.fraction || !before.fraction || *before.fraction == *start.fraction) return true;
    const double range = (*before.relativeOffset - *start.relativeOffset)
        / (*before.fraction - *start.fraction);
    const double predicted = (*after.fraction - *start.fraction) * range;
    return std::abs(predicted - actual) * scale <= kPositionTolerancePx;
}

// Remaining physical rows for a recovery donor. AX can supply a calibrated
// offset, or just a fraction and relative motion from retained web anchors.
std::optional<double> recoveryRoom(const ScrollPosition& start, const ScrollPosition& at,
                                   bool upward, qreal scale)
{
    if (at.offset && at.contentHeight && at.viewportRatio) {
        const double range = *at.contentHeight * (1 - *at.viewportRatio);
        return (upward ? *at.offset : range - *at.offset) * scale;
    }
    if (!at.fraction || !start.fraction || *start.fraction == *at.fraction
        || !start.relativeOffset || !at.relativeOffset) return {};
    const double range = (*at.relativeOffset - *start.relativeOffset) / (*at.fraction - *start.fraction);
    return (upward ? *at.fraction : 1 - *at.fraction) * range * scale;
}

bool fixedOutside(const QImage& first, const QImage& other, const QRect& body)
{
    if (first.size() != other.size() || first.format() != other.format()
        || first.colorSpace() != other.colorSpace()) return false;
    return regional::seam::matches(first, other, QRect(0, 0, body.left(), first.height()))
        && regional::seam::matches(first, other, QRect(body.right() + 1, 0,
                                                     first.width() - body.right() - 1, first.height()));
}

// Use row votes only to propose a split. Every mismatch must fall in a
// stationary edge band. The moving body then passes the full, independent
// shift estimator, exact pixel comparison and native offset check.
WindowScrollCapture::FixedBands fixedBands(const QImage& previous, const QImage& frame)
{
    const auto a = computeRowHashes(previous);
    const auto b = computeRowHashes(frame);
    ShiftEstimatorOptions options;
    options.minMatchRatio = 0;
    const auto motion = estimateVerticalShift(a, b, options);
    const int height = frame.height();
    if (motion.status != ShiftEstimate::Status::Found || motion.shift <= 0
        || motion.shift >= height / 2) return {};

    int first = 0;
    int last = height - 1;
    while (first < height && a[first] == b[first]) ++first;
    while (last >= first && a[last] == b[last]) --last;
    WindowScrollCapture::FixedBands bands;
    for (int i = 0; i + motion.shift < height; ++i) {
        if (a[i + motion.shift] == b[i]) continue;
        const bool leading = i < first;
        const bool trailing = i + motion.shift > last;
        if (leading && trailing) return {};
        if (leading) {
            bands.leading = i + 1;
        } else if (trailing) {
            if (!bands.trailing) bands.trailing = height - i - motion.shift;
        // A shaded row changes with the content under it. A row that
        // stayed the same is part of a bar whose other rows changed.
        } else if (first && i < first + kMaxShadeRows && a[i] != b[i]) {
            bands.leading = first;
            bands.leadingShade = i + 1 - first;
        } else if (last < height - 1 && i + motion.shift > last - kMaxShadeRows
                   && a[i + motion.shift] != b[i + motion.shift]) {
            if (!bands.trailing) {
                bands.trailing = height - 1 - last;
                bands.trailingShade = last + 1 - i - motion.shift;
            }
        } else {
            return {};
        }
    }
    // Do not infer a fixed bar from plain or repetitive background rows.
    const auto detailed = [&](int start, int rows) {
        if (!rows) return true;
        QSet<quint64> detail;
        for (int i = start; i < start + rows; ++i) detail.insert(a[i]);
        return detail.size() >= options.minDistinctMatches;
    };
    if (motion.shift >= (height - bands.start() - bands.end()) / 2
        || !detailed(0, bands.leading) || !detailed(height - bands.trailing, bands.trailing))
        return {};
    return bands;
}

// Where the strict split fails, keep the longest run of rows that
// travelled together and treat the rest of each edge as a band. A
// floating button, a progress bar or a late repaint ends up in a band,
// which is copied once from the first or the last frame. The body still
// has to pass the exact comparison.
WindowScrollCapture::FixedBands looseBands(const QImage& previous, const QImage& frame,
                                           WindowScrollCapture::FixedBands bands, int requiredShift = 0)
{
    constexpr int kMinBodyDivisor = 2;
    const auto a = computeRowHashes(previous);
    const auto b = computeRowHashes(frame);
    ShiftEstimatorOptions options;
    options.minMatchRatio = 0;
    const auto motion = estimateVerticalShift(a, b, options);
    const int height = frame.height();
    if (motion.status != ShiftEstimate::Status::Found || motion.shift <= 0
        || motion.shift >= height / 2 || (requiredShift && motion.shift != requiredShift)) return {};
    int start = 0;
    int count = 0;
    int run = 0;
    // A known band may hold plain rows that seem to travel.
    for (int i = bands.start(); i + motion.shift < height - bands.end(); ++i) {
        run = a[i + motion.shift] == b[i] ? run + 1 : 0;
        if (run > count) {
            count = run;
            start = i + 1 - run;
        }
    }
    const int end = start + count + motion.shift;
    if (end - start < height / kMinBodyDivisor) return {};
    WindowScrollCapture::FixedBands found;
    found.relaxed = true;
    found.leading = start;
    found.trailing = end < height - bands.end() ? height - end : bands.end();
    return found;
}

// A side column that stays put, or travels differently, fails the
// comparison on every row. Estimate the travel of vertical strips, keep
// the longest run that agrees, and cut off each edge up to its last pixel
// that did not travel with that run. Blank margins travel trivially and
// are kept, so wider content further down is not cut.
std::optional<std::pair<int, int>> movingColumns(const QImage& previous, const QImage& frame)
{
    constexpr int kStrips = 16;
    constexpr int kMinRun = 4;
    constexpr int kMinBodyDivisor = 4;
    constexpr int kMinWidthDivisor = 3;
    const int width = frame.width();
    const int height = frame.height();
    const int strip = width / kStrips;
    if (previous.size() != frame.size() || previous.format() != QImage::Format_ARGB32
        || frame.format() != previous.format() || strip < 1) return std::nullopt;
    ShiftEstimatorOptions options;
    options.minMatchRatio = 0;
    int shift = 0;
    int start = 0;
    int count = 0;
    int runShift = 0;
    int runStart = 0;
    for (int i = 0; i < kStrips; ++i) {
        const QRect area(i * strip, 0, strip, height);
        const auto motion = estimateVerticalShift(computeRowHashes(previous.copy(area)),
                                                  computeRowHashes(frame.copy(area)), options);
        const int found = motion.status == ShiftEstimate::Status::Found && motion.shift > 0
            && motion.shift < height / 2 ? motion.shift : 0;
        if (found != runShift) {
            runShift = found;
            runStart = i;
        }
        if (found && i - runStart + 1 > count) {
            shift = found;
            start = runStart;
            count = i - runStart + 1;
        }
    }
    if (count < kMinRun) return std::nullopt;
    // A narrow fixed item can hide inside an agreeing strip at either end.
    const int first = (start + 1) * strip;
    const int last = (start + count - 1) * strip - 1;
    const auto line = [](const QImage& image, int y) {
        return reinterpret_cast<const QRgb*>(image.constScanLine(y));
    };
    // A sparse sidebar can have only a few inked rows, and only one
    // line reaching its inner edge. Measure the spread of each contiguous
    // run of columns separately so a nearby local edit cannot widen it.
    constexpr int kSections = 3;
    constexpr unsigned kAllSections = (1u << kSections) - 1;
    struct Column {
        unsigned sections = 0;
        int firstRow = -1;
        int lastRow = -1;
        bool stationary = true;
    };
    QVector<Column> columns(width);
    int body = 0;
    for (int y = 0; y + shift < height; ++y) {
        const auto* a = line(previous, y + shift);
        const auto* b = line(frame, y);
        if (std::memcmp(a + first, b + first, (last - first + 1) * sizeof(QRgb))) continue;
        ++body;
        const unsigned section = 1u << (y * kSections / (height - shift));
        const auto* still = line(previous, y);
        const auto record = [&](int x) {
            auto& column = columns[x];
            if (still[x] != b[x]) column.stationary = false;
            if (a[x] == b[x]) return;
            column.sections |= section;
            if (column.firstRow < 0) column.firstRow = y;
            column.lastRow = y;
        };
        for (int x = 0; x < first; ++x) record(x);
        for (int x = last + 1; x < width; ++x) record(x);
    }
    const int minimumRows = qMax(1, height / kMinBodyDivisor);
    const auto cut = [&](int start, int stop, int direction) {
        int count = 0;
        unsigned sections = 0;
        for (int x = start; x != stop; x += direction) {
            // Two sparse lines can span a third of the overlap without
            // reaching its last section. The fixed-column exception
            // must not supply evidence to an adjacent moving column.
            const auto& column = columns.at(x);
            const bool fixed = column.stationary
                && column.lastRow - column.firstRow >= (height - shift) / kSections;
            if (x != start && columns.at(x - direction).stationary != column.stationary)
                sections = 0;
            sections = column.sections ? sections | column.sections : 0;
            if (fixed || sections == kAllSections)
                count = (x - start) * direction + 1;
        }
        return count;
    };
    const int left = cut(0, first, 1);
    const int right = width - cut(width - 1, last, -1);
    if ((left == 0 && right == width) || body < minimumRows
        || right - left < width / kMinWidthDivisor) return std::nullopt;
    return std::pair{left, right - left};
}

QImage rectangularBody(const QImage& frame, ScrollCorners corners)
{
    if (!corners.width) return frame;
    return frame.copy(0, corners.top, frame.width(), frame.height() - corners.top - corners.bottom);
}

// A loose split may explain a stable header or new body rows. If those
// rows had an earlier copy, the source must be a stationary overlay in the
// proposed footer. A narrow glyph may expose just part of that overlay.
// Find the whole stationary run, bounded by motion or the viewport edge.
bool explainedByBands(const QImage& previous, const QImage& frame, ScrollCorners corners,
                      WindowScrollCapture::FixedBands bands, const JoinExamination& join, int maxSide,
                      const QImage& rejected, const QImage& captured)
{
    const auto split = looseBands(rectangularBody(previous, corners), rectangularBody(frame, corners),
                                  bands, join.shift);
    if (!split.any()) return false;
    const int end = frame.height() - corners.bottom - split.end();
    const int growth = split.leading - bands.start();
    const int headerEnd = corners.top + split.leading;
    const auto stableHeader = [&] {
        if (growth <= 0 || growth > qMin(join.shift, maxSide) || rejected.size() != captured.size())
            return false;
        // Compare the candidate header exactly. Only previously verified
        // spots outside it may blink between attempts at this displacement.
        for (int y = 0; y < captured.height(); ++y) {
            if (!std::memcmp(captured.constScanLine(y), rejected.constScanLine(y),
                             captured.width() * sizeof(QRgb))) continue;
            if (y < headerEnd) return false;
            for (int x = 0; x < captured.width(); ++x) {
                if (captured.pixel(x, y) == rejected.pixel(x, y)) continue;
                if (std::none_of(join.expected.cbegin(), join.expected.cend(),
                                 [&](const QRect& spot) { return spot.contains(x, y); })) return false;
            }
        }
        return true;
    };
    const bool header = stableHeader();
    QPoint checked(-1, -1);
    for (const auto p : join.unexplained) {
        // A small new header can cover only rows already captured in
        // the previous body. The remaining overlap must still join exactly.
        if (header && p.y() >= corners.top + bands.start() && p.y() < corners.top + split.leading)
            continue;
        if (p.y() < end - join.shift || p.y() >= end) return false;
        const auto source = p + QPoint(0, join.shift);
        if (source.y() >= frame.height()) continue;
        if (source.y() == checked.y() && source.x() <= checked.x()) continue;
        const auto stationary = [&](int x) {
            return previous.pixel(x, source.y()) == frame.pixel(x, source.y());
        };
        if (!split.trailing || !stationary(source.x())) return false;
        int left = source.x(), right = source.x();
        while (left > 0 && stationary(left - 1)) --left;
        while (right + 1 < frame.width() && stationary(right + 1)) ++right;
        // A flat margin on both sides can stay identical as the page
        // moves. Require a distinct foreground under the mismatch.
        if (right - left + 1 > maxSide || right - left + 1 == frame.width()) {
            const auto background = frame.pixel(left, source.y());
            if (background != frame.pixel(right, source.y())) return false;
            while (left <= right && frame.pixel(left, source.y()) == background) ++left;
            while (right >= left && frame.pixel(right, source.y()) == background) --right;
            if (source.x() < left || source.x() > right) return false;
        }
        if (right - left + 1 > maxSide || right - left + 1 == frame.width()) return false;
        checked = QPoint(right, source.y());
    }
    return true;
}

// Check every visible overlapping pixel outside the corner masks,
// including a last displacement shorter than the reserved band. A relaxed
// band is copied from one frame and needs no comparison.
bool cornerRowsMatch(const QImage& previous, const QImage& frame, int shift, ScrollCorners corners,
                     WindowScrollCapture::FixedBands bands)
{
    const auto matches = [&](int y, int count, bool fixed) {
        if (!count || (fixed && bands.relaxed)) return true;
        const QRect band(corners.width, y, frame.width() - corners.width - corners.rightWidth, count);
        const auto before = previous.copy(band.translated(0, fixed ? 0 : shift));
        return !before.isNull() && before == frame.copy(band);
    };
    const int end = frame.height() - corners.bottom;
    return matches(0, corners.top, bands.leading)
        && matches(bands.trailing ? end : end - shift, corners.bottom, bands.trailing);
}

// In capture order, include the leading band as it first appeared and the
// trailing band as it last appeared, each exactly once. Write directly in
// reading order to avoid allocating additional full-size flipped images on
// upward captures.
QImage assembleInReadingOrder(const QImage& kept, const QImage& body, const QImage& prefix, const QImage& head,
                              const QImage& last, ScrollCorners corners, int end, bool upward)
{
    if (!corners.width && !end && head.isNull() && kept.isNull()) return upward ? body.flipped(Qt::Vertical) : body;
    const auto fits = [&](const QImage& part) {
        return part.isNull() || (part.width() == body.width() && part.format() == body.format());
    };
    if (body.format() != QImage::Format_ARGB32 || last.format() != body.format()
        || body.width() != last.width() || prefix.height() != corners.top
        || !fits(prefix) || !fits(head) || !fits(kept)
        || end + corners.top + corners.bottom >= last.height()) return {};
    const int fixed = head.height() + kept.height() + end;
    QImage image(body.width(), body.height() + fixed + corners.top + corners.bottom, body.format());
    if (image.isNull()) return {};
    image.setColorSpace(body.colorSpace());
    int y = 0;
    const auto appendRows = [&](const QImage& source, int start, int count) {
        for (int i = 0; i < count; ++i, ++y)
            std::memcpy(image.scanLine(upward ? image.height() - 1 - y : y),
                        source.constScanLine(start + i), body.width() * sizeof(QRgb));
    };
    appendRows(prefix, 0, corners.top);
    // A leading bar may have changed or left since the first frame.
    // Rows beside a bar are shown once, as they first or last appeared.
    appendRows(head, 0, head.height());
    appendRows(kept, 0, kept.height());
    appendRows(body, 0, body.height());
    appendRows(last, last.height() - corners.bottom - end, end);
    appendRows(last, last.height() - corners.bottom, corners.bottom);
    return image;
}

void registerScrollRaster()
{
    qmlRegisterType<ScrollRaster>("SnapTray.Scroll", 1, 0, "ScrollRaster");
}
Q_COREAPP_STARTUP_FUNCTION(registerScrollRaster)

QImage extendThumbnail(const QImage& previous, const QImage& frame, int rows, int added)
{
    // Only the thumbnail is rescaled. Assembly always retains original pixels.
    const QSize size = QSize(frame.width(), rows).scaled(kControlsWidth, kMaximumPreviewHeight, Qt::KeepAspectRatio)
        .expandedTo(QSize(1, 1));
    QImage thumb(size, QImage::Format_ARGB32);
    if (thumb.isNull()) return {};
    QPainter painter(&thumb);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const int tail = qMax(1, qRound(double(added) * size.height() / rows));
    if (!previous.isNull())
        painter.drawImage(QRect(0, 0, size.width(), size.height() - tail), previous, previous.rect());
    painter.drawImage(QRect(0, size.height() - tail, size.width(), tail), frame,
                      QRect(0, frame.height() - added, frame.width(), added));
    return thumb;
}
}

ScrollRaster::ScrollRaster()
{
    connect(this, &ScrollRaster::imageChanged, this, [this] { update(); });
    connect(this, &ScrollRaster::regionChanged, this, [this] { update(); });
}

void ScrollRaster::paint(QPainter* painter)
{
    if (m_image.isNull()) return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    if (!m_region.isEmpty()) {
        painter->drawImage(boundingRect(), m_image, m_region);
        return;
    }
    QRectF fitted(QPointF(), QSizeF(m_image.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio));
    fitted.moveCenter(boundingRect().center());
    painter->drawImage(fitted, m_image, m_image.rect());
}

WindowScrollCapture::WindowScrollCapture(PinWindowManager* pins, QObject* parent)
    : QObject(parent), m_pins(pins)
{
    m_timer.setInterval(kIntervalMs);
    connect(&m_timer, &QTimer::timeout, this, &WindowScrollCapture::poll);
}

WindowScrollCapture::~WindowScrollCapture()
{
    resetFrames();
    closeView();
}

QString WindowScrollCapture::status() const
{
    switch (m_phase) {
    case Idle: return "idle";
    case Selecting: return "selecting";
    case Attaching: return "attaching";
    case Permission: return "permission";
    case Arming: return "arming";
    case Capturing: return "capturing";
    case Checking: return "checking";
    case Preview: return "preview";
    case Failed: return "failed";
    }
    return {};
}

void WindowScrollCapture::setPhase(Phase phase, const QString& message)
{
    const bool wasActive = active();
    m_phase = phase;
    m_message = message;
    emit changed();
    if (active() != wasActive) emit activeChanged();
}

bool WindowScrollCapture::canFinish() const
{
    return m_phase == Capturing && m_rows > m_previous.height() && !m_finishRequested && !m_recovering;
}

QRect WindowScrollCapture::placeControls(const QRect& available, const QRect& region)
{
    const int width = qMin(kControlsWidth, available.width());
    if (width < kMinimumControlsWidth || available.height() < kToolbarHeight) return {};
    const auto heightFor = [](int space) {
        if (space < kToolbarHeight) return 0;
        if (space < kToolbarHeight + kMinimumPreviewHeight) return kToolbarHeight;
        return qMin(space, kToolbarHeight + kMaximumPreviewHeight);
    };
    const int height = heightFor(available.height());
    const int bottom = qBound(available.top() + height - 1, region.bottom(), available.bottom());
    const int rightSpace = available.right() - region.right() - kMargin + 1;
    const int leftSpace = region.left() - available.left() - kMargin + 1;
    if (rightSpace >= kMinimumControlsWidth)
        return {region.right() + kMargin, bottom - height + 1, qMin(width, rightSpace), height};
    if (leftSpace >= kMinimumControlsWidth) {
        const int sideWidth = qMin(width, leftSpace);
        return {region.left() - sideWidth - kMargin + 1, bottom - height + 1, sideWidth, height};
    }

    // A maximized browser may only leave its title bar above the selection.
    const int x = qBound(available.left(), region.center().x() - width / 2,
                         available.right() - width + 1);
    const int below = heightFor(available.bottom() - region.bottom() - kMargin + 1);
    const int above = heightFor(region.top() - available.top() - kMargin + 1);
    if (below > above) return {x, region.bottom() + kMargin, width, below};
    if (above) return {x, region.top() - kMargin - above + 1, width, above};
    // Edge with vertical tabs can leave exactly 72 DIPs above the page.
    // Drop decorative spacing only. Keep the same exclusion as grab().
    if (region.top() - available.top() >= kToolbarHeight + kCaptureClearance)
        return {x, available.top(), width, kToolbarHeight};
    return {};
}

int WindowScrollCapture::toolbarHeight() const
{
    return kToolbarHeight;
}

void WindowScrollCapture::layoutControls(bool expanded)
{
    QRect bounds = m_dock;
    if (!expanded) bounds.setTop(bounds.bottom() - kToolbarHeight + 1);
    m_view->setGeometry(bounds);
}

void WindowScrollCapture::toggleThumbnail()
{
    if (!m_view || !canExpand() || (m_phase != Arming && m_phase != Capturing)) return;
    const bool expand = m_view->height() == kToolbarHeight;
    layoutControls(expand);
    getSettings().setValue(kPreviewSetting, expand);
}

void WindowScrollCapture::closeView()
{
    if (!m_view) return;
    auto* view = m_view.data();
    m_view = nullptr;
    view->hide();
    view->deleteLater();
}

bool WindowScrollCapture::eventFilter(QObject* watched, QEvent* event)
{
    // Match the disabled Close button while saving or copying. Otherwise a
    // native close can hide the only copy of a segment before a failed save.
    if (watched == m_view && event->type() == QEvent::Close && (m_delivering || !m_delivered)) {
        event->ignore();
        requestClose();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

bool WindowScrollCapture::showView(QQuickView* view, const QString& file, const QRect& bounds)
{
    closeView();
    m_view = view;
    view->setScreen(m_screen);
    bool activatePicker = m_phase == Selecting;
#ifdef Q_OS_WIN
    // Chromium shrinks a fullscreen window by one physical row on
    // deactivation. Keep the selector mouse-only and use the HUD Escape
    // shortcut so the selected HWND never changes size under the picker.
    if (activatePicker && m_backend
        && !m_backend->targetAt(QRect(bounds.center(), QSize(1, 1))).fullscreenPixels.isEmpty()) {
        activatePicker = false;
        view->setFlag(Qt::WindowDoesNotAcceptFocus);
    }
#endif
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->setInitialProperties({{"controller", QVariant::fromValue(static_cast<QObject*>(this))}});
    view->setSource(QUrl("qrc:/scroll/" + file + ".qml"));
    if (view->status() != QQuickView::Ready) {
        cancel();
        return false;
    }
    view->setGeometry(bounds);
    if (m_phase == Preview) view->installEventFilter(this);
    connect(view, &QWindow::visibleChanged, this, [this, view](bool visible) {
        if (!visible && m_view == view && !m_delivering) cancel();
    });
    view->show();
    QmlOverlayManager::preventWindowHideOnDeactivate(view);
    view->raise();
    if (activatePicker || m_phase == Permission || m_phase == Preview) {
        view->requestActivate();
    } else {
        // The source application keeps focus while the HUD is visible.
        HotkeyManager::registerSessionShortcut("Esc", view, [owner=QPointer<WindowScrollCapture>(this), view] {
            if (owner && owner->m_view == view) owner->cancel();
        });
    }
    return true;
}

void WindowScrollCapture::start(QScreen* screen)
{
    if (active() || !screen) return;
    m_backend = WindowScrollBackend::create();
    if (!m_backend) return;
    m_screen = screen;
    m_screenRect = screen->geometry();
    m_scale = screen->devicePixelRatio();
    const auto permissionError = m_backend->permissionError();
    setPhase(permissionError.isEmpty() ? Selecting : Permission, permissionError);
    showView(QmlOverlayManager::instance().createScreenOverlay(), "Select", m_screenRect);
}

void WindowScrollCapture::openPermissions()
{
    if (m_phase != Permission) return;
    auto backend = std::move(m_backend);
    cancel();
    backend->openPermissions();
}

QRect WindowScrollCapture::highlight() const
{
    if (!m_view || m_region.isEmpty()) return {};
    return m_region.translated(-m_view->position());
}

void WindowScrollCapture::hover(QPoint local)
{
    if (m_phase != Selecting || !m_view) return;
    m_target = m_backend->targetAt(QRect(m_view->position() + local, QSize(1, 1)), m_view);
    m_region = m_target.bounds.toAlignedRect().intersected(m_screenRect);
    setPhase(Selecting, m_target.window ? QString{}
                                        : tr("Move the pointer over an unobstructed window"));
}

void WindowScrollCapture::select(QPoint local, bool upward, bool manualMode)
{
    if (m_phase != Selecting || !m_view || !m_screen) return;
    const auto shown = m_target;
    hover(local);
    if (!m_target.window || (shown.window && !shown.matches(m_target))) {
        setPhase(Selecting, tr("The window changed. Click again."));
        return;
    }
    if (manualMode) m_manual = std::make_shared<Manual>();
    m_upward = upward && !manualMode;
    const QPoint hit = m_view->position() + local;
    m_hit = hit;
    setPhase(Attaching);
    // Keep Cancel and Escape available while attaching to the source.
    const auto available = m_screen->availableGeometry();
    QRect pending(0, 0, qMin(available.width(), kControlsWidth), kToolbarHeight);
    pending.moveCenter(available.center());
    if (hit.y() > available.center().y()) pending.moveTop(available.top() + kMargin);
    else pending.moveBottom(available.bottom() - kMargin);
    auto* panel = QmlOverlayManager::instance().createToolPanelWindow();
    panel->setFlag(Qt::NoDropShadowWindowHint);
    if (!showView(panel, "Controls", pending)) return;
    m_backend->setManualScroll(manualMode);
    if (!m_backend->activate(m_target, hit, m_screen)) {
        const auto error = m_backend->permissionError();
        fail(error.isEmpty() ? tr("Cannot activate the source window.") : error);
        return;
    }
    m_unsettled.start();
    m_timer.start();
}

void WindowScrollCapture::attach()
{
    if (!m_screen || m_screen->geometry() != m_screenRect || !m_backend || !m_view) {
        cancel();
        return;
    }
    if (m_unsettled.elapsed() > kAttachTimeoutMs) {
        fail(tr("No scrollable area found. Click the main text or chat."));
        return;
    }
    const auto attachment = m_backend->attach(m_view);
    if (attachment.status == WindowScrollBackend::Attachment::Pending) return;
    if (attachment.status == WindowScrollBackend::Attachment::BrowserControl) {
        fail(tr("Select page text away from buttons and popups."));
        return;
    }
    if (attachment.status != WindowScrollBackend::Attachment::Attached
        || attachment.crop.isEmpty() || !attachment.viewport.contains(attachment.crop)
        || !m_screenRect.contains(attachment.viewport)) {
        fail(tr("The area is too small, spans screens, or is obstructed."));
        return;
    }
    m_region = attachment.crop;
    m_corners = m_backend->corners();
    if (m_upward) std::swap(m_corners.top, m_corners.bottom);
    auto dock = placeControls(m_screen->availableGeometry(), attachment.viewport);
#ifdef Q_OS_WIN
    // A fullscreen browser has no title bar. Keep the capture on its
    // original screen and move only the controls to a clear display.
    if (dock.isEmpty() && !m_target.fullscreenPixels.isEmpty() && m_backend->isBrowserDocument()) {
        for (auto* other : QGuiApplication::screens()) {
            if (other == m_screen) continue;
            const auto available = other->availableGeometry();
            const QSize size = QSize(kControlsWidth, kToolbarHeight + kMaximumPreviewHeight)
                                   .boundedTo(available.size());
            if (size.width() < kMinimumControlsWidth || size.height() < kToolbarHeight) continue;
            QRect candidate(QPoint(), size);
            if (size.height() < kToolbarHeight + kMinimumPreviewHeight)
                candidate.setHeight(kToolbarHeight);
            candidate.moveCenter(available.center());
            if (candidate.marginsAdded(kCaptureMargins).intersects(m_region)) continue;
            m_view->setScreen(other);
            dock = candidate;
            break;
        }
    }
#endif
    if (dock.isEmpty()) {
        fail(tr("No room for the toolbar. Shrink the window and try again."));
        return;
    }
    m_dock = dock;
    layoutControls(getSettings().value(kPreviewSetting, true).toBool());
    setPhase(Arming, !manual() && m_backend->hasHoverSensitiveList()
        ? tr("Move the pointer off the list to avoid highlighting rows.") : QString{});
    m_attempt = m_session.start(m_backend->maxScrollSteps(), 1, false);
    if (!manual()) m_stream = std::make_shared<Stream>();
    m_unsettled.start();
}

void WindowScrollCapture::resetFrames()
{
    m_timer.stop();
    m_timer.setInterval(kIntervalMs);
    m_attempt.cancel();
    m_manual.reset();
    m_reviewPending = false;
    m_recovering = false;
    m_stream.reset();
    m_backend.reset();
    m_target = {};
    m_hit = {};
    m_sequence = {};
    m_witness = {};
    m_rawPrevious = {};
    m_rasterAdjusted = false;
    m_rejectedPosition.reset();
    m_requestedRows = 0;
    m_region = {};
    m_dock = {};
    m_finishRequested = m_sent = false;
    m_busy = false;
    m_unsettled.invalidate();
    m_browserRepaintWait.invalidate();
    m_stable.invalidate();
    m_result = m_previous = m_candidate = m_rejected = m_thumb = {};
    m_rejectedSpots.clear();
    m_spots.clear();
    m_beforeInputSpots.clear();
    m_candidateSpots.clear();
    m_spotWatch.clear();
    m_probeSpots.clear();
    m_spotCount = 0;
    m_probe = {};
    m_probed = false;
    m_uncovered = {};
    m_pinnedRows = 0;
    m_corners = {};
    m_prefix = {};
    m_head = m_kept = {};
    m_columnStart = m_columnCount = 0;
    m_notice.clear();
    m_clippingWarning.clear();
    m_coverage.clear();
    m_complete = false;
    m_delivered = m_saveFailed = false;
    m_start = m_before = {};
    m_verified.reset();
    m_rows = 0;
    m_bands = {};
}

void WindowScrollCapture::requestClose()
{
    if (m_delivering) return;
    if (m_phase == Preview && !m_delivered && m_view) {
        if (m_view->visibility() == QWindow::Minimized) m_view->showNormal();
        m_view->raise();
        m_view->requestActivate();
        emit confirmDiscard();
        return;
    }
    cancel();
}

void WindowScrollCapture::cancel()
{
    if (!active() || m_delivering) return;
    resetFrames();
    closeView();
    setPhase(Idle);
}

void WindowScrollCapture::retry()
{
    if (m_phase != Failed && !(m_phase == Capturing && manual() && m_recovering && !hasSegment())) return;
    const auto screen = m_screen;
    cancel();
    start(screen);
}

void WindowScrollCapture::discard(const QString& reason)
{
    resetFrames();
    setPhase(Failed, reason);
    if (!m_view || !m_view->screen() || !m_view->rootObject()) return;

    // Capture has stopped, so the recovery panel may grow into the old viewport.
    const QRect available = m_view->screen()->availableGeometry();
    QRect bounds = m_view->geometry();
    const int height = m_view->rootObject()->property("recoveryHeight").toInt();
    bounds.setTop(bounds.bottom() - qBound(kToolbarHeight, height, available.height()) + 1);
    if (bounds.top() < available.top()) bounds.moveTop(available.top());
    m_view->setGeometry(bounds);
}

void WindowScrollCapture::fail(const QString& reason)
{
    m_probe = {};
    // Joins that passed every check stay deliverable. Only the step that
    // failed is dropped, and the preview states why the capture stopped.
    if (m_phase == Capturing && m_rows > m_previous.height()) finalize(reason);
    else discard(reason);
}

int WindowScrollCapture::remainingRows(int width, int rows)
{
    if (width <= 0 || rows < 0) return 0;
    return qMax(0, int(kDefaultMaxScrollContentPixels / width) - rows);
}

void WindowScrollCapture::dispatch(const QImage& frame)
{
    if (m_finishRequested) {
        stopAtBoundary();
        return;
    }
    // The first step scrolls the leading rows out of view. A late overlay
    // there cannot be disproved by any subsequent overlap check.
    if (!matchesLastFrame(frame)) {
        fail(tr("The source window or its contents changed."));
        return;
    }
    m_before = m_witness.step ? m_witness.position : *m_verified;
    if ((m_upward ? m_before.atTop : m_before.atBottom).value_or(false)) {
        stopAtBoundary();
        return;
    }
    // Stop at the last representable article row without claiming a
    // document endpoint or sending input into the following section.
    if (m_backend->atSegmentLimit(m_upward)) {
        m_finishRequested = true;
        stopAtBoundary();
        return;
    }
    int available = remainingRows(frame.width(), m_rows) - m_witness.step;
    const int bodyHeight = frame.height() - m_corners.top - m_corners.bottom;
    const int quantum = (std::max)(1, m_backend->minimumScrollRows());
    int reveal = 0;
    if (m_witness.step || m_sequence.active()) {
        // The second observation must stay strictly inside half of the
        // unobstructed body. Use the actual first displacement on re-entry.
        constexpr int kEvidenceDivisor = 6;
        const int covered = m_sequence.covered();
        const int limit = (bodyHeight - covered) / 2 - 1;
        available = (std::min)(available, limit - m_witness.step);
        if (covered && !m_witness.step) {
            if (!m_sequence.canRecover(frame.height())) {
                fail(tr("Scrolling stopped. Cannot verify the scroll distance."));
                return;
            }
            // Round the donor up to a representable movement and leave
            // at least one more input and one quantum for confirmation.
            reveal = ((covered + quantum - 1) / quantum) * quantum;
            available -= quantum;
            if (m_session.remaining() < 2 || available < reveal) {
                fail(tr("Capture limit reached."));
                return;
            }
        } else if (m_witness.step < covered) {
            fail(tr("Scroll position does not match the capture."));
            return;
        }
        available = (std::min)(available, (std::max)(bodyHeight / kEvidenceDivisor, reveal));
        if (covered) {
            const auto room = recoveryRoom(m_start, m_before, m_upward, m_scale);
            constexpr double kRoundingError = 1e-6;
            if (room && (!std::isfinite(*room) || *room + kRoundingError < reveal + quantum)) {
                fail(tr("Capture limit reached."));
                return;
            }
            // Reserve a second position on the donor step. Cap the
            // confirmation itself so a wheel event cannot overshoot.
            if (room && *room + kRoundingError < available + quantum) {
                if (reveal) available = reveal;
                else if (*room < available) available = qFloor(*room + kRoundingError);
            }
        }
    } else if (m_backend->isBrowserDocument() && m_rows == frame.height()) {
        // Establish a short, independently verified checkpoint before a
        // collapsing toolbar or a responsive layout changes the page.
        constexpr int kInitialDivisor = 8;
        constexpr int kDocumentDivisor = 4;
        const bool measuredDocument = !m_upward && m_backend->hasFullViewport()
            && m_before.offset && m_before.atTop.value_or(false);
        available = (std::min)(available, bodyHeight / (measuredDocument ? kDocumentDivisor : kInitialDivisor));
    }
    // Leave enough clear rows below a newly pinned panel to prove the
    // next seam. This only limits the request, never its verification.
    if (!m_upward && m_backend->isBrowserDocument() && m_backend->hasFullViewport()
        && m_before.offset && m_rows > frame.height() && !m_witness.step && !reveal
        && !m_sequence.withheld() && (m_sequence.active() || m_rows < 2 * frame.height())) {
        constexpr int kRailStepDivisor = 8;
        available = (std::min)(available, bodyHeight / kRailStepDivisor);
    }
    if (!m_session.remaining() || available < quantum) {
        fail(tr("Capture limit reached."));
        return;
    }
    m_requestedRows = available;
    m_inputClock.start();
    using Input = WindowScrollBackend::InputResult;
    const bool requireAnchors = (m_witness.step || m_sequence.active()) && !m_before.offset;
    const auto result = m_backend->scroll(m_upward, available, reveal, requireAnchors);
    if (result != Input::Sent) {
        if (result == Input::Limit) fail(tr("Capture limit reached."));
        else if (result == Input::LostPosition) fail(tr("Scroll position does not match the capture."));
        else fail(tr("Cannot scroll this area. Check system permissions."));
        return;
    }
    m_sent = true;
    // Retain only the small patches, never another full-screen snapshot.
    m_beforeInputSpots.clear();
    for (const auto& rect : std::as_const(m_spots)) {
        const auto pixels = frame.copy(rect);
        if (!pixels.isNull()) m_beforeInputSpots.append({rect, pixels});
    }
    m_probed = false;
    m_probeSpots.clear();
    m_unsettled.start();
    emit changed();
}

void WindowScrollCapture::stopAtBoundary()
{
    if (m_rows <= m_previous.height()) {
        if (m_witness.step) {
            const auto reason = m_witness.reason;
            return fail(reason);
        }
        fail(m_upward ? tr("No scrolling detected. Check for content above.")
                      : tr("No scrolling detected. At the bottom? Shift+click to capture up."));
        return;
    }
    finalize(m_witness.step ? m_witness.reason : QString{});
}

bool WindowScrollCapture::staysInPlace(const QRect& spot) const
{
    if (!m_bands.any()) return false;
    const int top = m_bands.leading ? m_corners.top + m_bands.start() : 0;
    const int bottom = m_previous.height() - (m_bands.trailing ? m_corners.bottom + m_bands.end() : 0);
    return spot.bottom() < top || spot.top() >= bottom;
}

bool WindowScrollCapture::sameAtRest(const QImage& frame, const QImage& reference, QVector<QRect>& spots)
{
    if (frame == reference) return true;
    const auto limits = m_backend ? m_backend->animatedSpotLimits() : std::nullopt;
    if (!limits || frame.isNull() || reference.isNull()) return false;
    const auto found = snaptray::scrollcapture::spotDifference(frame, reference, spots, *limits, m_scale);
    if (!found) return false;
    const auto added = snaptray::scrollcapture::absorbSpots(spots, *found, *limits, m_scale);
    if (!added) return false;
    if (&spots == &m_spots) m_spotCount += *added;
    return true;
}

bool WindowScrollCapture::matchesLastFrame(const QImage& frame)
{
    if (frame.isNull() || !m_verified) return false;
    const auto current = m_backend->position();
    if (m_witness.step || m_sequence.active() || !m_rawPrevious.isNull()) {
        const auto& expected = m_witness.step ? m_witness.frame
            : m_rawPrevious.isNull() ? m_previous : m_rawPrevious;
        return current && samePosition(m_witness.step ? m_witness.position : *m_verified, *current, m_scale)
            && frame == expected;
    }
    return current && samePosition(*m_verified, *current, m_scale)
        && (frame == m_previous || current->offset || current->fraction || current->relativeOffset)
        && sameAtRest(frame, m_previous, m_spots);
}

bool WindowScrollCapture::verifiesFullRange() const
{
    const auto& top = m_upward ? *m_verified : m_start;
    const auto& bottom = m_upward ? m_start : *m_verified;
    const int travel = m_rows - m_previous.height();
    // Scope is the selected scroll range. An endpoint alone cannot prove
    // coverage, nor can a clipped or horizontally cropped article.
    return !m_sequence.active() && !m_rasterAdjusted && !m_columnCount && !m_spotCount
        && m_backend->hasFullViewport() && !m_backend->clippedDocumentEdges()
        && travel > 0 && top.atTop.value_or(false) && bottom.atBottom.value_or(false)
        && !top.atBottom.value_or(false) && !bottom.atTop.value_or(false)
        && top.fraction && bottom.fraction && top.offset && bottom.offset
        && std::abs(*top.offset) * m_scale <= kPositionTolerancePx
        && *top.fraction >= 0 && *top.fraction * travel <= kPositionTolerancePx
        && *bottom.fraction <= 1 && (1 - *bottom.fraction) * travel <= kPositionTolerancePx
        && top.contentHeight && top.contentHeight == bottom.contentHeight
        && std::abs(*top.contentHeight * m_scale - m_rows) <= kPositionTolerancePx
        && std::abs(*bottom.offset * m_scale - travel) <= kPositionTolerancePx
        // Opposite rounding errors in total height and travel can hide a missing row.
        && top.viewportRatio && top.viewportRatio == bottom.viewportRatio
        && std::abs(*top.viewportRatio * *top.contentHeight * m_scale - m_previous.height())
            <= kPositionTolerancePx;
}

QImage WindowScrollCapture::grab() const
{
    if (!m_backend || !m_screen || !m_view || !m_view->isVisible()
        || m_screen->geometry() != m_screenRect || m_screen->devicePixelRatio() != m_scale
        || !m_backend->canSample()
        || m_view->frameGeometry().marginsAdded(kCaptureMargins).intersects(m_region)
        || !m_target.matches(m_backend->targetAt(m_region))) return {};
    QImage image;
    const QRect pixels = m_backend->nativePixelCrop();
    if (pixels.isEmpty()) {
        image = snaptray::capture::captureScreenRegionSnapshot(m_screen, m_region);
    } else {
        const auto local = m_region.translated(-m_screenRect.topLeft());
        QRectF covered(local);
        // Qt rounds the logical screen size, so a fullscreen edge may
        // represent a fraction more than its integer DIP coordinate.
        if (!m_target.fullscreenPixels.isEmpty()) {
            if (m_region.right() == m_screenRect.right())
                covered.setRight(m_target.fullscreenPixels.width() / m_scale);
            if (m_region.bottom() == m_screenRect.bottom())
                covered.setBottom(m_target.fullscreenPixels.height() / m_scale);
        }
        const QRectF source(QPointF(pixels.topLeft()) / m_scale,
                            QPointF(pixels.x() + pixels.width(), pixels.y() + pixels.height()) / m_scale);
        if (!covered.contains(source)) return {};
        const auto full = snaptray::capture::captureScreenSnapshot(m_screen);
        if (!full.rect().contains(pixels) || full.devicePixelRatio() != m_scale) return {};
        image = full.copy(pixels).toImage();
    }
    if (image.isNull() || image.devicePixelRatio() != m_scale
        || !m_target.matches(m_backend->targetAt(m_region))) return {};
    image.setDevicePixelRatio(1);
    // Normalise the direction for the downward-only exact assembler.
    // Flip back only after checking the last live frame.
    image = image.convertToFormat(QImage::Format_ARGB32);
    if (m_upward) image = image.flipped(Qt::Vertical);
    if (m_corners.width) {
        if (m_corners.width + m_corners.rightWidth >= image.width() || m_corners.top + m_corners.bottom >= image.height())
            return {};
        // Never copy another window's pixels through a rounded corner.
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        const auto mask = [&](int x, int width) {
            painter.fillRect(x, 0, width, m_corners.top, Qt::transparent);
            painter.fillRect(x, image.height() - m_corners.bottom, width, m_corners.bottom, Qt::transparent);
        };
        mask(0, m_corners.width);
        mask(image.width() - m_corners.rightWidth, m_corners.rightWidth);
    }
    if (m_columnCount) image = image.copy(m_columnStart, 0, m_columnCount, image.height());
    return image;
}

void WindowScrollCapture::poll()
{
    if (m_phase == Attaching) {
        attach();
        return;
    }
    if (m_probe.step) {
        probe(m_sampleFrame());
        return;
    }
    if (m_busy || (m_phase != Arming && m_phase != Capturing)) return;
    if (m_phase == Arming && m_unsettled.elapsed() < kActivateMs) return;
    if (manual()) {
        pollManual();
        return;
    }
    if (m_phase == Arming && m_backend && m_backend->hasHoverSensitiveList()
        && m_region.contains(QCursor::pos())) {
        // Keep the original hit for every UIA check. Never warp the cursor.
        if (m_unsettled.elapsed() > kTimeoutMs)
            fail(tr("Pointer over list. Reselect and move it to the toolbar."));
        return;
    }
    if (m_phase == Capturing && !m_sent) {
        dispatch(m_sampleFrame());
        return;
    }
    observe(m_sampleFrame());
}

void WindowScrollCapture::manualWarning()
{
    m_finishRequested = false;
    m_recovering = true;
    setPhase(Capturing, tr("Scroll back to the last captured section."));
}

void WindowScrollCapture::pollManual()
{
    const auto before = m_backend->position();
    auto frame = before ? m_sampleFrame() : QImage{};
    if (before && frame.isNull() && m_phase == Capturing && m_backend->isBrowserDocument()
        && m_screen && m_screen->geometry() == m_screenRect && m_screen->devicePixelRatio() == m_scale
        && m_view && m_view->isVisible() && !m_view->frameGeometry().marginsAdded(kCaptureMargins).intersects(m_region)) {
        if (auto sample = m_backend->linkPreviewSample(m_region)) {
            m_busy = true;
            auto* watcher = new QFutureWatcher<QImage>(this);
            connect(watcher, &QFutureWatcher<QImage>::finished, this,
                    [this, watcher, capture=m_manual, before, finalSample=m_finishRequested] {
                watcher->deleteLater();
                if (capture != m_manual) return;
                m_busy = false;
                if (m_reviewPending) return reviewSegment();
                auto isolated = watcher->result();
                if (!m_screen || m_screen->geometry() != m_screenRect || isolated.devicePixelRatio() != m_scale
                    || m_screen->devicePixelRatio() != m_scale || isolated.size() != m_region.size() * m_scale
                    || (!m_target.matches(m_backend->targetAt(m_region)) && !m_backend->linkPreviewSample(m_region)))
                    isolated = {};
                processManualFrame(before, std::move(isolated), finalSample);
            });
            watcher->setFuture(QtConcurrent::run(std::move(sample)));
            return;
        }
    }
    processManualFrame(before, std::move(frame), m_finishRequested);
}

void WindowScrollCapture::processManualFrame(const std::optional<Position>& before, QImage frame, bool finalSample)
{
    const auto after = before ? m_backend->position() : std::nullopt;
    // A compositor transition can briefly drop the frame profile.
    // Skip that sample instead of assigning a guessed profile.
    if (after && m_phase == Capturing && m_backend->isBrowserDocument()
        && frame.colorSpace().isValid() != m_previous.colorSpace().isValid())
        frame = {};
    // Browser link previews can briefly cover the crop. Never publish
    // those pixels. Retry only while the original pane is still valid.
    const bool popup = after && frame.isNull() && m_backend->isBrowserDocument();
    if (!after && m_phase == Capturing && m_backend->pastArticleEnd()) {
        m_stable.invalidate();
        if (!m_recovering || m_finishRequested) manualWarning();
        return;
    }
    const bool obstructed = !after && m_backend->manualHitObstructed();
    if (popup || obstructed || (!after && m_backend->viewportSettling())) {
        if (!m_stable.isValid()) m_stable.start();
        if (m_stable.elapsed() < kRetryMs) return;
        if ((popup || obstructed) && m_phase == Capturing && m_stable.elapsed() < kBrowserPopupGraceMs) {
            if (!m_recovering || m_finishRequested) manualWarning();
            return;
        }
    }
    m_stable.invalidate();
    if (!after || frame.isNull()) {
        qDebug() << "Scroll capture: lost manual source" << before.has_value() << after.has_value()
                 << frame.isNull();
        fail(tr("The window is obstructed, moved, or unreadable."));
        return;
    }
    QImage left;
    if (m_backend->isBrowserDocument() && !m_backend->nativePixelCrop().isEmpty()
        && m_corners.width && !m_corners.rightWidth && m_corners.top && m_corners.bottom) {
        left = frame.copy(0, 0, m_corners.width, frame.height());
        left.setDevicePixelRatio(m_scale);
    }
    // A rectangular strip avoids copying transparent window corners into
    // the RGB canvas or leaving stationary black patches across a seam.
    if (m_corners.width || m_corners.rightWidth)
        frame = frame.copy(frame.rect().adjusted(m_corners.width, 0, -m_corners.rightWidth, 0));
    frame.setDevicePixelRatio(m_scale);
    const bool seed = m_phase == Arming;
    // During continuous scrolling the native position may advance while
    // the screen is sampled. Use only visual overlap for those frames.
    // The origin and the user's finish request need stationary samples.
    const bool aligned = samePosition(*before, *after, m_scale);
    if (!aligned && (seed || finalSample)) {
        if (seed) {
            setPhase(Arming, tr("Pause scrolling to start."));
        } else {
            m_finishRequested = false;
            setPhase(Capturing, tr("Stop scrolling, then finish again."));
        }
        return;
    }
    if (seed) m_start = *after;
    Position position;
    if (aligned && m_start.offset && after->offset) {
        if (*after->offset < *m_start.offset) {
            m_finishRequested = false;
            m_recovering = true;
            setPhase(Capturing, tr("Above the start. Scroll down slowly."));
            return;
        }
        position.offset = after->offset;
    }

    struct Update {
        Manual::Result result;
        QImage thumbnail;
    };
    m_busy = true;
    auto* watcher = new QFutureWatcher<Update>(this);
    connect(watcher, &QFutureWatcher<Update>::finished, this,
            [this, watcher, capture=m_manual, frame, seed, finalSample] {
        watcher->deleteLater();
        if (capture != m_manual) return;
        m_busy = false;
        const auto update = watcher->result();
        if (m_reviewPending) {
            m_rows = capture->height();
            return reviewSegment();
        }
        using Result = Manual::Result;
        if (update.result == Result::Limit || update.result == Result::InvalidFrame) {
            qDebug() << "Scroll capture: rejected manual frame" << int(update.result)
                     << frame.size() << frame.devicePixelRatio()
                     << (frame.colorSpace() == m_previous.colorSpace());
            fail(update.result == Result::Limit ? tr("Image size limit reached.")
                                                : tr("The window is obstructed, moved, or unreadable."));
            return;
        }
        // Sample moving pages more often to keep overlap during wheel
        // bursts. Leave the normal cadence in place while idle or blocked.
        const bool moving = update.result == Result::Advanced || update.result == Result::Revisited
            || capture->awaitingBrowserRepaint();
        const int interval = moving ? kManualMotionIntervalMs : kIntervalMs;
        if (m_timer.interval() != interval) m_timer.setInterval(interval);
        // Hover transitions can briefly obscure a join. Never publish the
        // rejected sample or delay confirmation of a user's Finish request.
        if (update.result == Result::NeedOverlap && m_backend->isBrowserDocument()) {
            constexpr int kHoverGraceMs = 2 * kIntervalMs;
            const int grace = capture->awaitingBrowserRepaint() ? kRetryMs
                : capture->hasDynamicContent() && !m_finishRequested && !m_recovering ? kHoverGraceMs : 0;
            if (!m_browserRepaintWait.isValid()) m_browserRepaintWait.start();
            if (m_browserRepaintWait.elapsed() < grace) return;
        }
        m_browserRepaintWait.invalidate();
        if (update.result == Result::NeedOverlap) {
            manualWarning();
            return;
        }
        if (seed) m_previous = frame;
        if (!update.thumbnail.isNull()) m_thumb = update.thumbnail;
        m_rows = capture->height();
        const bool notify = m_recovering || !m_message.isEmpty() || update.result != Result::Unchanged;
        m_recovering = false;
        if (finalSample) {
            finalize();
        } else if (m_finishRequested) {
            // Finish may have been clicked while processing an older frame.
            pollManual();
        } else if (notify) {
            setPhase(Capturing);
        }
    });
    watcher->setFuture(QtConcurrent::run([capture=m_manual, frame, position, browser=m_backend->isBrowserDocument(),
                                          left, corners=m_corners] {
        const auto result = !left.isNull()
            ? capture->observeRoundedBrowser(frame, position, left, corners.top, corners.bottom)
            : browser ? capture->observeBrowser(frame, position) : capture->observeLive(frame, position);
        const bool changed = result == Manual::Result::Started || result == Manual::Result::Advanced
            || result == Manual::Result::Refreshed;
        const QSize bounds = QSize(kControlsWidth, kMaximumPreviewHeight) * frame.devicePixelRatio();
        return Update{result, changed ? capture->thumbnail(bounds) : QImage{}};
    }));
}

void WindowScrollCapture::observe(QImage frame)
{
    if (frame.isNull()) {
        fail(tr("The window is obstructed, moved, or unreadable."));
        return;
    }
    if (m_unsettled.elapsed() > kTimeoutMs) {
        fail(tr("Content keeps changing. Cannot verify the overlap."));
        return;
    }
    const auto limits = m_backend ? m_backend->animatedSpotLimits() : std::nullopt;
    const auto resetCandidate = [&] {
        m_candidate = frame;
        m_candidateSpots.clear();
        m_spotWatch.clear();
        if (m_sent) m_firstStableMs = m_inputClock.elapsed();
        m_stable.start();
    };
    if (frame != m_candidate) {
        // A transition ends and an animation does not. A small change in a
        // new place is only an animated spot once that place has changed
        // again after the probe time. Until then the frame must come to
        // rest exactly. Each place is timed by itself: a dot that already
        // pulses says nothing about a button that fades in beside it.
        if (!limits || m_candidate.isNull()) return resetCandidate();
        auto scanLimits = *limits;
        scanLimits.maxSpots += int(m_candidateSpots.size());
        const auto fresh = spotDifference(frame, m_candidate, m_candidateSpots, scanLimits, m_scale);
        if (!fresh) return resetCandidate();
        // Check the combined limits now, but keep separate clocks for
        // growth outside the previous bounds until it too is confirmed.
        m_candidateSpots += *fresh;
        QVector<QRect> combined;
        if (!absorbSpots(combined, m_candidateSpots, *limits, m_scale)) return resetCandidate();
        m_spotWatch.resize(m_candidateSpots.size());
        bool waiting = false;
        for (qsizetype i = 0; i < m_candidateSpots.size(); ++i) {
            auto& watch = m_spotWatch[i];
            const auto& spot = m_candidateSpots.at(i);
            if (watch.confirmed) continue;
            // Padding can overlap an earlier pulse. Its pixels cannot
            // keep the clock running for the newly exposed part.
            QRegion freshArea(spot);
            for (qsizetype j = 0; j < i; ++j) freshArea -= m_candidateSpots.at(j);
            if (std::none_of(freshArea.cbegin(), freshArea.cend(), [&](const QRect& area) {
                return frame.copy(area) != m_candidate.copy(area);
            })) continue;
            if (!watch.seen.isValid()) {
                // A spot in a fixed band is where the last frame had it.
                watch.confirmed = std::any_of(m_spots.cbegin(), m_spots.cend(), [&](const QRect& known) {
                    return staysInPlace(known) && known.contains(spot);
                });
                if (watch.confirmed) continue;
                watch.seen.start();
            }
            watch.confirmed = watch.seen.elapsed() >= limits->probeMs;
            waiting |= !watch.confirmed;
        }
        if (waiting) {
            m_candidate = frame;
            m_stable.start();
            return;
        }
    }
    if (m_stable.elapsed() < kStableMs) return;
    // A page that did not move may still show its animated spots in another
    // state. A sparse page that did move can look the same, so the position
    // decides.
    const auto& lastRaw = m_witness.step ? m_witness.frame
        : m_rawPrevious.isNull() ? m_previous : m_rawPrevious;
    bool unmoved = frame == lastRaw;
    auto atRestSpots = m_spots;
    if (!unmoved && m_sent && limits) {
        const auto at = m_backend->position();
        // A position without an offset or a fraction cannot tell.
        unmoved = at && (at->offset || at->fraction || at->relativeOffset)
            && samePosition(*at, m_before, m_scale) && sameAtRest(frame, lastRaw, atRestSpots);
    }
    if (m_sent && unmoved && m_unsettled.elapsed() < kNoMotionMs) return;
    if (!m_rejected.isNull() && m_unsettled.elapsed() < kRetryMs) {
        if (frame == m_rejected) return;
        // A blink inside the rejected frame's confirmed spots does not
        // mean the delayed position report has caught up.
        if (limits && !m_rejectedSpots.isEmpty()) {
            const auto fresh = spotDifference(frame, m_rejected, m_rejectedSpots, *limits, m_scale);
            if (fresh && fresh->isEmpty()) return;
        }
    }
    // Merge only after the frame settles. Discard areas that stopped
    // changing before their own observation period ended.
    QVector<QRect> confirmed;
    for (qsizetype i = 0; i < m_spotWatch.size(); ++i) {
        if (!m_spotWatch.at(i).confirmed) continue;
        if (!limits || !absorbSpots(confirmed, {m_candidateSpots.at(i)}, *limits, m_scale))
            return resetCandidate();
    }
    m_candidateSpots = std::move(confirmed);
    m_spotWatch.clear();
    m_candidate = {};
    if (m_phase == Arming) {
        const auto current = m_backend->position();
        if (!current) {
            fail(tr("The source window or its contents changed."));
            return;
        }
        m_start = *current;
        m_verified = current;
        if (m_corners.top) m_prefix = frame.copy(0, 0, frame.width(), m_corners.top);
        m_previous = frame;
        m_spots = std::exchange(m_candidateSpots, {});
        m_spotCount = int(m_spots.size());
        m_rows = frame.height();
        m_thumb = extendThumbnail({}, frame, m_rows, m_rows);
        setPhase(Capturing);
        return;
    }
    m_unsettled.invalidate();
    if (unmoved) {
        const auto atRest = m_backend->position();
        if (!atRest || !samePosition(*atRest, m_before, m_scale)) {
            fail(tr("Scroll position does not match the capture."));
            return;
        }
        // Position reports can lag the pixels. Until no motion is confirmed,
        // the two ends of a real scroll must not authorize a repair.
        m_spotCount += int(atRestSpots.size() - m_spots.size());
        m_spots = std::move(atRestSpots);
        // A stationary frame is a stopping condition only, never a
        // declaration that the entire document has been captured. Without
        // a join, keep the hint about content in the other direction.
        if (m_rows <= m_previous.height()) stopAtBoundary();
        else fail(tr("No further movement detected. The endpoint is unverified."));
    } else {
        m_confirmedMs = m_inputClock.elapsed();
        acceptFrame(std::move(frame));
    }
}

QString WindowScrollCapture::append(ScrollContentStream& stream, const QImage& previous,
                                    const QImage& frame, int& shift, FixedBands* bands,
                                    ScrollCorners corners)
{
    if (previous.isNull() || previous.size() != frame.size()) return tr("The capture size changed.");
    // When relaxed, only the first join proves that a band is stationary.
    // Later a bar may change its label or slide away. The body is still
    // compared in full, and every row of the page has passed through it.
    const bool first = !stream.count();
    const bool relaxed = bands && bands->relaxed;
    if (corners.width) {
        auto candidate = stream;
        auto error = append(candidate, rectangularBody(previous, corners), rectangularBody(frame, corners),
                            shift, bands);
        if (!error.isEmpty()) return error;
        if (!cornerRowsMatch(previous, frame, shift, corners, bands ? *bands : FixedBands{}))
            return tr("Overlap mismatch. Check for fixed headers or moving content.");
        stream = std::move(candidate);
        return {};
    }
    if (bands && first) {
        *bands = fixedBands(previous, frame);
        bands->relaxed = relaxed;
    }
    // An edge that fails the strict test may still frame a travelling body.
    const auto loosely = [&](const QString& error) {
        if (error.isEmpty() || !relaxed || !first) return error;
        const auto found = looseBands(previous, frame, {});
        if (!found.any()) return error;
        const auto body = frame.rect().adjusted(0, found.leading, 0, -found.trailing);
        int travelled = 0;
        if (!append(stream, previous.copy(body), frame.copy(body), travelled).isEmpty()) return error;
        *bands = found;
        shift = travelled;
        return QString();
    };
    if (bands && bands->any()) {
        const auto stationary = [&](int start, int rows) {
            if (!rows) return true;
            const QRect band(0, start, frame.width(), rows);
            const auto fixed = previous.copy(band);
            return !fixed.isNull() && fixed == frame.copy(band);
        };
        if ((first || !relaxed) && (!stationary(0, bands->leading)
                                    || !stationary(frame.height() - bands->trailing, bands->trailing)))
            return loosely(tr("A fixed header or footer changed."));
        const auto body = frame.rect().adjusted(0, bands->start(), 0, -bands->end());
        return loosely(append(stream, previous.copy(body), frame.copy(body), shift));
    }
    if (relaxed && first) return loosely(append(stream, previous, frame, shift));
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto oldRows = computeRowHashes(previous);
    const auto newRows = computeRowHashes(frame);
    const auto estimate = estimateVerticalShift(oldRows, newRows, options);
    if (estimate.status != ShiftEstimate::Status::Found || estimate.shift <= 0
        || estimate.shift >= frame.height() / 2)
        return tr("Scrolling stopped. Cannot verify the scroll distance.");
    shift = estimate.shift;
    const auto rows = frame.height() - shift;
    const auto before = toComparableFormat(previous);
    const auto after = toComparableFormat(frame);
    if (before.isNull() || after.isNull() || before.format() != after.format())
        return tr("The capture size changed.");
    for (int y = 0; y < rows; ++y) {
        if (std::memcmp(before.constScanLine(y + shift), after.constScanLine(y),
                        size_t(frame.width()) * sizeof(QRgb)))
            return tr("Overlap mismatch. Check for fixed headers or moving content.");
    }
    // A second displacement with identical overlap is not evidence of
    // a unique scroll, even when the dominant vote was strong.
    for (int other = 1; other < frame.height() / 2; ++other) {
        if (other != shift && std::equal(oldRows.cbegin() + other, oldRows.cend(), newRows.cbegin()))
            return tr("Repeated content prevents verifying the scroll distance.");
    }
    const auto error = stream.add({previous, frame, shift});
    if (error == QStringLiteral("pixel_budget_exceeded") || error == QStringLiteral("capture_budget_exceeded"))
        return tr("Capture limit reached.");
    return error.isEmpty() ? QString() : tr("Cannot stitch images reliably (%1)").arg(error);
}

QImage WindowScrollCapture::uncoverHeader(const QImage& previous, const QImage& frame,
                                         const QImage& rawPrevious, int& pinnedRows)
{
    // A section toolbar can scroll with the document until it reaches
    // the viewport edge. Measure motion independently below that edge.
    constexpr int kMaxHeaderDivisor = 8;
    const int height = frame.height();
    const int limit = height / kMaxHeaderDivisor;
    if (!limit || previous.size() != frame.size() || rawPrevious.size() != frame.size()
        || previous.format() != QImage::Format_ARGB32 || frame.format() != previous.format())
        return {};
    const auto a = computeRowHashes(previous);
    const auto b = computeRowHashes(frame);
    ShiftEstimatorOptions options;
    options.minMatchRatio = 1.0;
    const auto motion = estimateVerticalShift(a.mid(limit), b.mid(limit), options);
    if (motion.status != ShiftEstimate::Status::Found || motion.shift <= 0
        || motion.shift >= height / 2) return {};
    int rows = pinnedRows;
    if (rows) {
        if (frame.copy(0, 0, frame.width(), rows) != rawPrevious.copy(0, 0, frame.width(), rows))
            return {};
    } else {
        int first = 0;
        while (first < limit && a[first + motion.shift] == b[first]) ++first;
        if (first == limit) return {};
        rows = limit;
        while (a[rows - 1 + motion.shift] == b[rows - 1]) --rows;
        // The entire changed strip must have appeared once in the
        // preceding viewport, moving less than the text below it.
        QSet<quint64> detail;
        for (int i = first; i < rows; ++i) detail.insert(b[i]);
        if (detail.size() < options.minDistinctMatches) return {};
        int source = -1;
        for (int y = 1; y < motion.shift; ++y) {
            if (!std::equal(b.cbegin() + first, b.cbegin() + rows, a.cbegin() + first + y)) continue;
            if (source >= 0) return {};
            source = y;
        }
        if (source < 0 || frame.copy(0, first, frame.width(), rows - first)
                != previous.copy(0, first + source, frame.width(), rows - first)) return {};
    }
    // Only restore pixels already captured. The caller still requires
    // an exact join and matching native movement before committing.
    QImage result = frame.copy();
    if (result.isNull()) return {};
    for (int i = 0; i < rows; ++i)
        std::memcpy(result.scanLine(i), previous.constScanLine(i + motion.shift),
                    frame.width() * sizeof(QRgb));
    pinnedRows = rows;
    return result;
}

bool WindowScrollCapture::regionalReady() const
{
    // The regional assembler cannot yet restore masked corner rows.
    // Leave those targets on the exact, corner-aware path.
    return !m_corners.width && m_backend && m_backend->isBrowserDocument() && m_verified
        && (m_verified->offset || m_verified->relativeOffset)
        && !m_bands.any() && m_kept.isNull() && m_uncovered.isNull()
        && m_spots.isEmpty() && m_candidateSpots.isEmpty() && m_probeSpots.isEmpty();
}

void WindowScrollCapture::retryRegional(QImage frame, const Position& position)
{
    // Leave the input outstanding. The settle timer and beginRecheck()
    // permit one more judgement without another scroll or step ticket.
    m_rejected = std::move(frame);
    m_rejectedPosition = position;
    m_unsettled.start();
    setPhase(Capturing, tr("Checking this step again…"));
}

void WindowScrollCapture::assessRegional(QImage frame, const Position& position, const QString& reason)
{
    // The caller has completed this step's ticket. A lookahead consumes a
    // fresh ticket and goes through the normal settle, focus and stop gates.
    const int direction = m_upward ? -1 : 1;
    const auto metric = [](const Position& p) { return p.offset ? p.offset : p.relativeOffset; };
    const auto origin = metric(m_before);
    const auto current = metric(position);
    const double delta = origin && current ? direction * (*current - *origin) * m_scale : 0;
    const int bodyHeight = frame.height() - m_corners.top - m_corners.bottom;
    if (!regionalReady() || !std::isfinite(delta) || delta < kPositionTolerancePx || delta >= bodyHeight / 2
        || m_before.offset.has_value() != position.offset.has_value()
        || m_before.contentHeight != position.contentHeight || m_before.viewportRatio != position.viewportRatio
        || (m_before.fraction && (!position.fraction || direction * (*position.fraction - *m_before.fraction) <= 0))) {
        fail(reason);
        return;
    }
    const int advance = qRound(delta);
    const int step = m_witness.step + advance;
    const int travel = m_rows - m_previous.height();
    if (step >= bodyHeight / 2 || advance > m_requestedRows
        || step > remainingRows(frame.width(), m_rows)
        || !anchorsMatch(m_start, m_before, position, direction * advance, direction * (travel + step), m_scale)) {
        fail(tr("Scroll position does not match the capture."));
        return;
    }

    struct Decision {
        RegionalSequence sequence;
        QRect column;
        bool sample = false;
        QImage aligned;
        std::shared_ptr<Stream> stream;
    };
    m_busy = true;
    const auto first = !m_witness.step;
    const bool mayCrop = !travel && !m_columnCount && !m_start.offset;
    auto* watcher = new QFutureWatcher<Decision>(this);
    connect(watcher, &QFutureWatcher<Decision>::finished, this,
            [this, watcher, attempt=m_attempt, frame, position, step, reason] {
        watcher->deleteLater();
        if (attempt.cancelled() || m_phase != Capturing || !m_backend) return;
        m_busy = false;
        const auto now = m_backend->position();
        if (!now || !samePosition(position, *now, m_scale)) {
            fail(tr("Scrolling stopped because the source changed."));
            return;
        }
        auto decision = watcher->future().takeResult();
        if (!decision.sample && !decision.sequence.active() && !decision.stream) {
            if (m_rejected.isNull() && !m_finishRequested) {
                retryRegional(frame, position);
                return;
            }
            fail(reason);
            return;
        }
        m_sent = false;
        m_candidate = m_rejected = {};
        m_rejectedPosition.reset();
        m_rejectedSpots.clear();
        if (decision.sample) {
            m_witness = {frame, position, step, reason};
            setPhase(Capturing, tr("Checking this step again…"));
            return;
        }
        const int priorRows = pixels();
        m_witness = {};
        m_verified = position;
        m_rows += step;
        m_message.clear();
        if (decision.stream) {
            m_rasterAdjusted = true;
            m_stream = std::move(decision.stream);
            m_rawPrevious = frame;
            m_previous = std::move(decision.aligned);
            m_thumb = extendThumbnail(m_thumb, m_previous, m_rows, step);
        } else {
            m_sequence = std::move(decision.sequence);
            m_stream.reset();
            m_rawPrevious = {};
            m_previous = frame;
            if (!decision.column.isEmpty()) {
                m_columnStart = decision.column.x();
                m_columnCount = decision.column.width();
                m_previous = frame.copy(m_columnStart, 0, m_columnCount, frame.height());
            }
            // The initial full viewport can contain a sidebar or a button
            // removed by the verified join. Never reuse it as the prefix.
            const bool whole = m_sequence.last().height() == pixels();
            m_thumb = extendThumbnail(whole ? QImage{} : m_thumb, m_sequence.last(),
                                      pixels(), whole ? pixels() : pixels() - priorRows);
        }
        emit changed();
    });

    const int hitY = qRound((m_hit.y() - m_region.top()) * m_scale);
    const auto hit = QPoint(qRound((m_hit.x() - m_region.left()) * m_scale),
                            (m_upward ? frame.height() - 1 - hitY : hitY) - m_corners.top);
    watcher->setFuture(QtConcurrent::run([previous=m_previous, frame, first, step, travel, mayCrop, hit,
                                         measuredDown=!m_upward && m_start.offset.has_value(),
                                         middle=m_witness.frame, mid=m_witness.step, attempt=m_attempt,
                                         sequence=m_sequence, stream=m_stream,
                                         scale=m_scale, seen=m_rejected]() mutable -> Decision {
        if (attempt.cancelled() || previous.size() != frame.size()
            || previous.colorSpace() != frame.colorSpace()) return {};
        const auto scaled = [scale](QImage image) {
            image.setDevicePixelRatio(scale);
            return image;
        };
        auto a = scaled(previous);
        auto b = scaled(frame);
        if (a.isNull() || b.isNull()) return {};
        if (first) {
            if (measuredDown && !sequence.withheld() && sequence.overlays().isEmpty()
                && (seen.isNull() || seen == frame) && verifiedStickyRail(a, b, step)) {
                if (!sequence.active() && travel) {
                    const auto prior = stream->finish([&] { return attempt.cancelled(); });
                    if (!prior.ok() || prior.contentRect != a.rect() || prior.image.height() != a.height() + travel
                        || !sequence.seed(prior.image)) return {};
                }
                if (!sequence.appendStickyRail(a, b, step)) return {};
                return {std::move(sequence), {}, false, {}, {}};
            }
            // Once a column is bound, a single exact step can reach the
            // endpoint. Do not hold it for a witness that cannot arrive.
            if (sequence.active() && !sequence.covered()) {
                auto exact = regional::exactPair(a, b, step);
                if (!exact.image.isNull()) {
                    if (!sequence.append(std::move(exact), step, b.height())) return {};
                    return {std::move(sequence), {}, false, {}, {}};
                }
            }
            if (!sequence.active() && seen == frame) {
                auto aligned = regional::reconcileRaster(a, b, step);
                if (!aligned.isNull()) {
                    aligned.setDevicePixelRatio(1);
                    auto candidate = std::make_shared<Stream>(*stream);
                    int measured = 0;
                    if (append(*candidate, previous, aligned, measured).isEmpty() && measured == step)
                        return {{}, {}, false, aligned, candidate};
                }
            }
            // Require a measured moving body before collecting more input.
            // A sidebar may veto whole-frame alignment, so test the hit column.
            const auto motion = regional::estimateRegionalMotion(a, b, step, sequence.covered()
                ? regional::DuplicatePolicy::CheckExposedCopies : regional::DuplicatePolicy::Veto);
            using Status = regional::RegionalMotion::Status;
            if (motion.status == Status::Conflict || motion.status == Status::PositionMismatch) return {};
            const bool redraw = !sequence.active() && !seen.isNull() && seen != frame;
            if (redraw) {
                if (seen.size() != a.size() || seen.format() != a.format()
                    || seen.colorSpace() != a.colorSpace()) return {};
                const auto prior = regional::estimateRegionalMotion(a, scaled(seen), step);
                if (prior.status == Status::Conflict || prior.status == Status::PositionMismatch) return {};
            }
            bool supported = motion.status == Status::Candidate;
            if (mayCrop && a.rect().contains(hit) && !regional::detectArticleColumn(a, a, b, hit, step)) {
                // A narrow, static rail can fall below the article detector's
                // minimum width. Keep the original exact crop only if every
                // excluded pixel stayed fixed and the hit remains inside.
                if (const auto columns = movingColumns(a, b)) {
                    const QRect body(columns->first, 0, columns->second, a.height());
                    const QRect left(0, 0, body.left(), a.height());
                    const QRect right(body.right() + 1, 0, a.width() - body.right() - 1, a.height());
                    const auto fixed = [&](const QRect& area) {
                        return area.isEmpty() || (area.width() < qCeil(regional::kMinRailPt * scale)
                            && regional::seam::matches(a, b, area)
                            && (!redraw || regional::seam::matches(a, seen, area)));
                    };
                    if (body.width() > a.width() / 2 && body.contains(hit) && fixed(left) && fixed(right)) {
                        auto exact = regional::exactPair(a.copy(body), b.copy(body), step);
                        if (!exact.image.isNull() && sequence.append(std::move(exact), step, a.height()))
                            return {std::move(sequence), body, false, {}, {}};
                    }
                }
            }
            // A changed retry can prove an exact body, never a lookahead.
            if (redraw) return {};
            if (motion.status == Status::Insufficient && mayCrop && a.rect().contains(hit)) {
                constexpr int kHitStripDivisor = 3;
                const int width = a.width() / kHitStripDivisor;
                const QRect area(std::clamp(hit.x() - width / 2, 0, a.width() - width), 0, width, a.height());
                const auto local = estimateVerticalShift(computeRowHashes(a.copy(area)), computeRowHashes(b.copy(area)));
                supported = local.status == ShiftEstimate::Status::Found && local.shift == step;
            }
            if (!supported || attempt.cancelled()) return {};
            return {{}, {}, true, {}, {}};
        }

        auto p = scaled(middle);
        if (p.isNull() || attempt.cancelled()) return {};
        if (sequence.covered()) {
            if (!seen.isNull() && seen != frame
                && regional::conflictsBeforeJoin(a, p, scaled(seen), step, mid,
                                                  regional::DuplicatePolicy::CheckExposedCopies))
                return {};
            const auto recovery = sequence.advanceCovered(a, step, p, mid, b);
            if (recovery == RegionalSequence::Recovery::Rejected) return {};
            if (recovery == RegionalSequence::Recovery::Pending) return {{}, {}, true, {}, {}};
            return {std::move(sequence), {}, false, {}, {}};
        }
        auto joined = regional::verifyRegionalSeam(a, b, step, regional::SeamObservation{p, mid});
        QRect column;
        if (joined.image.isNull() && mayCrop) {
            if (regional::conflictsBeforeJoin(a, p, b, step, mid, regional::DuplicatePolicy::Veto))
                return {};
            const auto selected = regional::detectArticleColumn(a, p, b, hit, step - mid);
            if (selected) {
                column = *selected;
                // A retry can settle the body but cannot erase evidence
                // that a proposed rail moved during the same input.
                if (!seen.isNull() && seen != frame) {
                    if (!fixedOutside(a, seen, column)) return {};
                    if (regional::conflictsBeforeJoin(a, p, scaled(seen), step, mid,
                                                      regional::DuplicatePolicy::Veto)) return {};
                }
                a = a.copy(column);
                p = p.copy(column);
                b = b.copy(column);
                joined = regional::verifyRegionalSeam(a, b, step, regional::SeamObservation{p, mid});
            }
        }
        if (attempt.cancelled() || joined.image.isNull()) return {};
        if (!sequence.active() && travel) {
            const auto prior = stream->finish([&] { return attempt.cancelled(); });
            if (!prior.ok() || prior.contentRect != a.rect() || prior.image.height() != a.height() + travel
                || !sequence.seed(prior.image)) return {};
        }
        if (!sequence.append(std::move(joined), step, b.height()) || attempt.cancelled()) return {};
        return {std::move(sequence), column, false, {}, {}};
    }));
}

void WindowScrollCapture::acceptFrame(QImage frame)
{
    const auto step = m_rejected.isNull() ? m_session.beginStep(m_attempt)
                                          : m_session.beginRecheck(m_attempt);
    if (!step) {
        fail(tr("Capture limit reached."));
        return;
    }
    if (m_witness.step || m_sequence.active()) {
        if (!m_session.completeStep(*step)) return;
        const auto at = m_backend->position();
        if (!at) return fail(tr("Scrolling stopped because the source changed."));
        if (m_rejected.isNull() && samePosition(*at, m_before, m_scale)) {
            retryRegional(std::move(frame), *at);
            return;
        }
        if (m_rejectedPosition && !samePosition(*m_rejectedPosition, m_before, m_scale)
            && !samePosition(*m_rejectedPosition, *at, m_scale)) {
            fail(tr("Scroll position does not match the capture."));
            return;
        }
        assessRegional(std::move(frame), *at, tr("Scrolling stopped. Cannot verify the scroll distance."));
        return;
    }
    m_busy = true;
    emit changed();
    judge(std::move(frame), *step, m_probed ? Repair::Known : Repair::Probe);
}

void WindowScrollCapture::probe(const QImage& now)
{
    if (!m_probe.step) return;
    auto state = std::exchange(m_probe, {});
    const auto limits = m_backend ? m_backend->animatedSpotLimits() : std::nullopt;
    const auto at = m_backend ? m_backend->position() : std::nullopt;
    if (now.isNull() && state.clock.elapsed() < (limits ? limits->probeMs : 0)) {
        // One unreadable grab is no evidence either way.
        m_probe = std::move(state);
        return;
    }
    // The page must rest where it was, and nothing else may change. The
    // spots known before this step may: they are no part of the question.
    const auto known = m_candidateSpots + state.ignored + m_probeSpots;
    auto probeLimits = limits.value_or(snaptray::scrollcapture::SpotLimits{});
    probeLimits.maxSpots += int(known.size());
    auto found = limits && state.clock.elapsed() < limits->probeMs && at && samePosition(*at, state.position, m_scale)
        ? snaptray::scrollcapture::spotDifference(now, state.frame, known, probeLimits, m_scale)
        : std::nullopt;
    const int maxSide = limits ? qFloor(limits->maxSidePt * m_scale) : 0;
    const int gap = limits ? qCeil(limits->mergeGapPt * m_scale) : 0;
    for (qsizetype i = 0; found && i < found->size(); ++i) {
        const auto& rect = found->at(i);
        bool watched = false;
        bool fits = true;
        for (qsizetype r = 0; r < state.rects.size(); ++r) {
            const auto overlap = state.rects[r] & rect;
            if (overlap.isEmpty()) continue;
            if (std::none_of(state.unexplained.cbegin(), state.unexplained.cend(), [&](QPoint p) {
                return overlap.contains(p) && now.pixel(p) != state.frame.pixel(p);
            })) continue;
            // A pulse can be larger in one state than in another.
            state.rects[r] |= rect;
            watched = true;
            fits &= state.rects[r].width() <= maxSide && state.rects[r].height() <= maxSide;
        }
        // A known spot in a larger state.
        const bool grown = !watched && std::any_of(known.cbegin(), known.cend(), [&](const QRect& spot) {
            return spot.adjusted(-gap, -gap, gap, gap).intersects(rect);
        });
        if (!fits || (!watched && !grown)) found.reset();
    }
    // Grouping and padding are for repair, not evidence. Each connected
    // patch of actual mismatches must pulse, possibly on different grabs.
    if (found) {
        QVector<QPoint> work;
        for (const auto p : std::as_const(state.unexplained)) {
            if (now.pixel(p) != state.frame.pixel(p) && state.pending.remove(p))
                work.append(p);
        }
        while (!work.isEmpty()) {
            const auto p = work.takeLast();
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const auto next = p + QPoint(dx, dy);
                    if (state.pending.remove(next)) work.append(next);
                }
            }
        }
    }
    if (found && state.pending.isEmpty()) {
        qDebug() << "Scroll capture: probe saw" << state.rects.size() << "animated area(s)";
        // Settling and probing establish complementary evidence for the
        // same frame. Both must survive a position-only recheck.
        m_probeSpots += std::exchange(m_candidateSpots, {}) + state.rects;
        judge(std::move(state.frame), *state.step, Repair::Known);
    } else if (!found || state.clock.elapsed() >= limits->probeMs) {
        // No evidence: the difference is treated as content, as without spots.
        qDebug() << "Scroll capture: probe ended without evidence";
        judge(std::move(state.frame), *state.step, Repair::Off);
    } else {
        m_probe = std::move(state);
    }
}

void WindowScrollCapture::judge(QImage frame, Session::Step step, Repair repair)
{
    struct Outcome {
        QString error;
        int shift;
        FixedBands bands;
        std::shared_ptr<Stream> stream;
        QImage kept;
        QImage uncovered;
        int pinnedRows;
        // The frame with its known spots frozen, when that made the join pass.
        QImage frozen;
        // Spots of the accepted frame, and how many of them are new.
        QVector<QRect> spots;
        int added;
        // Small unknown differences to watch at rest. Nothing was joined.
        // `spots` then holds the places of the spots known before.
        QVector<QRect> probe;
        QVector<QPoint> unexplained;
    };
    auto* watcher = new QFutureWatcher<Outcome>(this);
    connect(watcher, &QFutureWatcher<Outcome>::finished, this, [this, watcher, step, frame] {
        watcher->deleteLater();
        auto [error, shift, bands, stream, kept, uncovered, pinnedRows, frozen, spots, added, unknown, pixels]
            = watcher->result();
        if (!unknown.isEmpty()) {
            if (step.attempt.cancelled() || m_phase != Capturing || !m_backend) return;
            if (const auto at = m_backend->position()) {
                m_probed = true;
                if (m_probeShift != shift) m_probeSpots.clear();
                m_probeShift = shift;
                m_probe = Probe{frame, unknown, QSet<QPoint>(pixels.cbegin(), pixels.cend()),
                                {}, *at, step, spots, pixels};
                m_probe.clock.start();
            } else {
                judge(frame, step, Repair::Off);
            }
            return;
        }
        if (!m_session.completeStep(step)) return;
        m_busy = false;
        const auto after = m_backend->position();
        if (!after) {
            fail(tr("Scrolling stopped because the source changed."));
            return;
        }
        const int direction = m_upward ? -1 : 1;
        const bool sameRange = after->contentHeight == m_before.contentHeight
            && after->viewportRatio == m_before.viewportRatio;
        const auto confirmedGrowth = [&] {
            return !m_upward && !m_backend->hasFullViewport() && m_before.offset && m_before.fraction
                && m_before.contentHeight && after->contentHeight && *after->contentHeight > *m_before.contentHeight
                && m_before.viewportRatio && after->viewportRatio && *after->viewportRatio < *m_before.viewportRatio
                && std::abs(*after->contentHeight * *after->viewportRatio
                            - *m_before.contentHeight * *m_before.viewportRatio) * m_scale <= kPositionTolerancePx
                && m_backend->confirmsArticleGrowth(*after);
        };
        const bool pixelFailure = !error.isEmpty();
        if (error.isEmpty() && ((m_requestedRows > 0 && shift > m_requestedRows)
            || !anchorsMatch(m_start, m_before, *after, direction * shift,
                             direction * (m_rows - m_previous.height() + shift), m_scale)
            || (m_before.fraction && (!after->fraction || direction * (*after->fraction - *m_before.fraction) <= 0))
            || (!sameRange && !confirmedGrowth()))) {
            qDebug() << "Scroll capture position mismatch" << direction * shift
                     << toJson(m_before) << toJson(*after);
            // The pixels passed even if the position report did not.
            // Preserve settling evidence also when no probe was needed.
            if (!m_candidateSpots.isEmpty()) {
                if (m_probeShift != shift) m_probeSpots.clear();
                m_probeShift = shift;
                m_probeSpots += std::exchange(m_candidateSpots, {});
            }
            error = tr("Scroll position does not match the capture.");
        }
        const bool lostAnchor = regionalReady() && m_before.relativeOffset && !m_before.offset
            && !after->relativeOffset && !after->offset;
        if (pixelFailure && error != tr("Capture limit reached.") && !m_finishRequested
            && regionalReady() && !lostAnchor && !m_rejected.isNull()
            && (frame == m_rejected || (!m_start.offset && !m_columnCount && m_rows == m_previous.height()))
            && m_rejectedPosition
            && (samePosition(*m_rejectedPosition, *after, m_scale)
                || (frame == m_rejected && m_before.relativeOffset && !m_before.offset
                    && samePosition(*m_rejectedPosition, m_before, m_scale)))) {
            // A late AX offset still has to agree with the measured
            // pixels, the requested step and total travel.
            assessRegional(frame, *after, error);
            return;
        }
        // An absolute UIA position binds us to the original native crop.
        // Never hide a mismatch by narrowing it after input.
        if (pixelFailure && (!regionalReady() || lostAnchor) && !m_rejected.isNull() && !m_start.offset
            && !m_columnCount && m_rows == m_previous.height()) {
            if (const auto columns = movingColumns(m_previous, frame)) {
                const QRect body(columns->first, 0, columns->second, frame.height());
                const int hitX = qRound((m_hit.x() - m_region.left()) * m_scale);
                if (hitX < body.left() || hitX > body.right()) return fail(error);
                if (m_backend->isBrowserDocument()) {
                    // Disabled regional verification cannot authorize a
                    // wider or moving rail, even with a valid AX offset.
                    const int limit = qCeil(regional::kMinRailPt * m_scale);
                    if (m_finishRequested || !sameRange || frame != m_rejected || !m_rejectedPosition
                        || !samePosition(*m_rejectedPosition, *after, m_scale)
                        || body.left() >= limit || frame.width() - body.right() - 1 >= limit
                        || body.width() <= frame.width() / 2 || !fixedOutside(m_previous, frame, body))
                        return fail(error);
                    const auto motion = regional::estimateRegionalMotion(m_previous, frame);
                    if (motion.status != regional::RegionalMotion::Status::Candidate) return fail(error);
                    const int measured = motion.support.firstKey();
                    if (measured <= 0 || measured > m_requestedRows
                        || regional::exactPair(m_previous.copy(body), frame.copy(body), measured).image.isNull())
                        return fail(error);
                }
                // Judge the first step again without the fixed columns.
                // Nothing has been joined yet.
                qDebug() << "Scroll capture: fixed side columns" << columns->first
                         << frame.width() - columns->first - columns->second;
                m_columnStart = columns->first;
                m_columnCount = columns->second;
                m_previous = m_previous.copy(m_columnStart, 0, m_columnCount, m_previous.height());
                const auto cropSpots = [this](QVector<QRect>& spots) {
                    for (auto& spot : spots)
                        spot = spot.translated(-m_columnStart, 0) & m_previous.rect();
                    spots.removeIf([](const QRect& spot) { return spot.isEmpty(); });
                };
                cropSpots(m_spots);
                cropSpots(m_probeSpots);
                for (auto& sample : m_beforeInputSpots) sample.rect.translate(-m_columnStart, 0);
                // Nothing was joined, so only these are in the image.
                m_spotCount = int(m_spots.size());
                if (!m_prefix.isNull()) m_prefix = m_prefix.copy(m_columnStart, 0, m_columnCount, m_prefix.height());
                m_thumb = extendThumbnail({}, m_previous, m_rows, m_rows);
                m_candidate = m_rejected = {};
                m_unsettled.start();
                return;
            }
        }
        if (!error.isEmpty()) {
            // A second rejection ends the capture. Until then every check
            // runs again from the last verified frame.
            if (!m_rejected.isNull()) {
                fail(error);
                return;
            }
            m_rejectedPosition = after;
            m_rejected = frame;
            m_rejectedSpots = std::move(spots);
            m_unsettled.start();
            setPhase(Capturing, tr("Checking this step again…"));
            return;
        }
        m_sent = false;
        m_rejected = {};
        m_rejectedSpots.clear();
        m_message.clear();
        m_verified = *after;
        m_rejectedPosition.reset();
        m_rawPrevious = {};
        m_stream = std::move(stream);
        if (m_rows == m_previous.height() && bands.start())
            m_head = m_previous.copy(0, m_corners.top, m_previous.width(), bands.start());
        m_kept = std::move(kept);
        m_bands = bands;
        m_backend->reserveFixedRows(bands.start() + bands.end());
        m_rows += shift;
        // Inside a known spot the capture keeps the state it first recorded.
        const auto& accepted = frozen.isNull() ? frame : frozen;
        m_thumb = extendThumbnail(m_thumb, accepted, m_rows, shift);
        m_uncovered = std::move(uncovered);
        m_pinnedRows = pinnedRows;
        m_previous = accepted;
        m_spots = std::move(spots);
        m_spotCount += added;
        m_candidateSpots.clear();
        m_spotWatch.clear();
        m_probeSpots.clear();
        emit changed();
    });
    const bool checkBands = m_backend->supportsFixedBands();
    const bool relaxed = checkBands && m_backend->supportsChangingBands();
    const bool allowPin = checkBands && !relaxed && !m_upward && !m_corners.width && !m_bands.any()
        && m_start.offset && m_before.offset && m_before.fraction && m_backend->hasFullViewport();
    watcher->setFuture(QtConcurrent::run([verified=m_stream, raw=m_previous, captured=frame, checkBands,
                                         previous=m_uncovered.isNull() ? m_previous : m_uncovered,
                                         allowPin, relaxed, pinned=m_pinnedRows,
                                         bands=m_bands, rows=m_rows, corners=m_corners,
                                         attempt=m_attempt, kept=m_kept, known=m_spots,
                                         beforeInput=m_beforeInputSpots, rejected=m_rejected,
                                         arrived=m_candidateSpots, probed=m_probeSpots, probeShift=m_probeShift,
                                         limits=m_backend->animatedSpotLimits(),
                                         useRegional=regionalReady(), scale=m_scale, repair]() mutable {
        using namespace snaptray::scrollcapture;
        auto frame = captured;
        // Judge the step on a copy. The verified joins must survive a
        // rejected pixel or position check unchanged.
        auto stream = std::make_shared<Stream>(*verified);
        int shift = 0;
        auto fixed = bands;
        // On the first join a loose split can hide a small difference by
        // treating all rows below it as a footer. Try an exact repair first.
        const bool deferLoose = relaxed && limits && !verified->count();
        fixed.relaxed = relaxed && !deferLoose;
        auto error = append(*stream, previous, frame, shift, checkBands ? &fixed : nullptr, corners);
        // A few coincidentally stationary rows beneath a floating button
        // can also satisfy a shaded band. Require a third view in this case.
        if (useRegional && error.isEmpty() && !verified->count() && fixed.any()
            && regional::looksStationary(previous, frame, limits.value_or(SpotLimits{}), scale)) {
            error = tr("Overlap mismatch. Check for fixed headers or moving content.");
        }
        // The strict join comes first: a join that passes is never
        // examined. A failure that lies only in known spots is repaired
        // by showing each spot as the previous frame had it, and then the
        // same strict join must pass.
        QVector<QRect> repaired;
        // Once a join has shown the fixed rows, a spot is expected in one
        // place only. The bands are measured below the masked corner rows.
        std::optional<JoinBands> joined;
        if (verified->count()) {
            joined = JoinBands{};
            if (bands.leading) {
                joined->leading = corners.top + bands.leading;
                joined->leadingShade = bands.leadingShade;
            }
            if (bands.trailing) {
                joined->trailing = corners.bottom + bands.trailing;
                joined->trailingShade = bands.trailingShade;
            }
            joined->changing = relaxed;
        }
        auto found = !error.isEmpty() && limits && repair != Repair::Off
            ? examineJoin(previous, frame, known, arrived, *limits, scale, joined, beforeInput) : std::nullopt;
        // AX may correct its position report without the pixels moving. Use
        // the pixel shift, not that report, to validate a probe on recheck.
        if (!probed.isEmpty() && (found ? found->shift : shift) == probeShift) {
            arrived += probed;
            if (found) found = examineJoin(previous, frame, known, arrived, *limits, scale, joined, beforeInput);
        }
        QVector<QRect> unknown, rects;
        if (found) {
            for (const auto& spot : found->spots)
                (spot.known ? rects : unknown).append(spot.rect);
        }
        if (!rects.isEmpty()) {
            const int bodyStart = joined ? joined->leading + joined->leadingShade : 0;
            const int bodyEnd = frame.height() - (joined ? joined->trailing + joined->trailingShade : 0);
            // A spot belongs to a fixed band or travels with the page. With
            // no bands known yet, try the page first. A wrong guess copies
            // unrelated pixels and fails the strict join.
            const auto frozenFor = [&](bool flip) {
                QVector<bool> inPlace;
                for (const auto& rect : rects)
                    inPlace.append((bands.any() && (rect.bottom() < bodyStart || rect.top() >= bodyEnd)) != flip);
                const QRect body(0, bodyStart, frame.width(), bodyEnd - bodyStart);
                return freezeSpots(previous, frame, rects, inPlace, found->shift, body);
            };
            const auto first = frozenFor(false);
            // A strict join may prove that a possible footer is just new
            // content. Never freeze an unproven difference in the overlap.
            const bool unresolvedOverlap = std::any_of(found->unexplained.cbegin(), found->unexplained.cend(),
                [&](QPoint p) { return joined || p.y() < frame.height() - found->shift; });
            for (const bool flip : {false, true}) {
                if (unresolvedOverlap || (flip && bands.any())) break;
                const auto candidate = flip ? frozenFor(true) : first;
                auto retry = std::make_shared<Stream>(*verified);
                auto retryBands = bands;
                retryBands.relaxed = relaxed && !deferLoose;
                int measured = 0;
                if (candidate.isNull()
                    || !append(*retry, previous, candidate, measured, checkBands ? &retryBands : nullptr, corners).isEmpty())
                    continue;
                stream = std::move(retry);
                fixed = retryBands;
                shift = measured;
                frame = candidate;
                repaired = rects;
                error.clear();
                break;
            }
            // The rescues below also judge the frame without its known spots.
            if (!error.isEmpty() && !first.isNull()) {
                frame = first;
                repaired = rects;
            }
        }
        // Infer bands from the travelling pixels after known animations
        // have been frozen. Only the original unknowns need explanation.
        const bool structural = !error.isEmpty() && relaxed && !unknown.isEmpty()
            && (rects.isEmpty() || !repaired.isEmpty())
            && explainedByBands(previous, frame, corners, bands, *found, qFloor(limits->maxSidePt * scale),
                                found->shift == probeShift ? rejected : QImage{}, captured);
        if (!error.isEmpty() && !unknown.isEmpty() && !structural) {
            if (repair == Repair::Probe) {
                Outcome watch{};
                watch.error = error;
                watch.shift = found->shift;
                watch.probe = unknown;
                watch.spots = found->expected;
                watch.unexplained = std::move(found->unexplained);
                return watch;
            }
            frame = captured;
            repaired.clear();
        }
        // A loose split must not hide an unresolved body difference inside
        // an invented band, including on a later step or after a failed probe.
        // A floating control can leave an otherwise exact prefix. Don't
        // commit its whole row as a footer before checking a third view.
        const bool possibleOverlay = useRegional && relaxed && !error.isEmpty()
            && !bands.any() && limits && regional::looksStationary(previous, captured, *limits, scale);
        const bool allowLoose = !possibleOverlay && repair != Repair::Off && (unknown.isEmpty() || structural)
            && !(found && found->floating);
        if (!error.isEmpty() && deferLoose && allowLoose) {
            stream = std::make_shared<Stream>(*verified);
            fixed = bands;
            fixed.relaxed = true;
            error = append(*stream, previous, frame, shift, &fixed, corners);
        }
        if (!error.isEmpty() && relaxed && verified->count() && allowLoose) {
            // A bar that arrives later narrows the body. Close the rows
            // verified so far and continue with a new body below it.
            const auto before = rectangularBody(previous, corners);
            const auto after = rectangularBody(frame, corners);
            const auto found = looseBands(before, after, bands);
            const auto done = found.any() && (found.leading > bands.start() || found.trailing > bands.end())
                ? verified->finish([&] { return attempt.cancelled(); }) : ScrollContentResult{};
            const auto body = after.rect().adjusted(0, found.leading, 0, -found.trailing);
            const int closed = done.image.height() - (after.height() - bands.start() - bands.end())
                + found.leading - bands.start();
            auto next = std::make_shared<Stream>();
            if (done.ok() && done.image.width() == after.width() && closed > 0 && closed <= done.image.height()
                && done.contentRect.height() == after.height() - bands.start() - bands.end()
                && append(*next, before.copy(body), after.copy(body), shift).isEmpty()
                && cornerRowsMatch(previous, frame, shift, corners, found)) {
                QImage joined(after.width(), kept.height() + closed, QImage::Format_ARGB32);
                if (!joined.isNull()) {
                    joined.setColorSpace(done.image.colorSpace());
                    QPainter painter(&joined);
                    painter.setCompositionMode(QPainter::CompositionMode_Source);
                    painter.drawImage(0, 0, kept);
                    painter.drawImage(0, kept.height(), done.image, 0, 0, after.width(), closed);
                    painter.end();
                    kept = std::move(joined);
                    stream = std::move(next);
                    fixed = found;
                    error.clear();
                }
            }
        }
        QImage uncovered;
        int pinnedRows = 0;
        if (!error.isEmpty() && allowPin) {
            pinnedRows = pinned;
            uncovered = uncoverHeader(previous, frame, raw, pinnedRows);
            if (!uncovered.isNull()) {
                stream = std::make_shared<Stream>(*verified);
                fixed = {};
                error = append(*stream, previous, uncovered, shift);
            }
        }
        if (error.isEmpty() && shift > remainingRows(frame.width(), rows))
            error = tr("Capture limit reached.");
        // A retry can discover a footer or measure a different shift. Its
        // exact overlap check cannot detect edits to the newly exposed rows.
        if (error.isEmpty() && !repaired.isEmpty()) {
            const int end = frame.height() - (fixed.trailing ? corners.bottom + fixed.end() : 0);
            for (int y = end - shift; y < end; ++y) {
                if (std::memcmp(frame.constScanLine(y), captured.constScanLine(y),
                                size_t(frame.width()) * sizeof(QRgb)) != 0) {
                    error = tr("Overlap mismatch. Check for fixed headers or moving content.");
                    break;
                }
            }
        }
        // What the accepted frame carries on: the previous frame's spots
        // where they now lie, the ones just repaired and its own.
        QVector<QRect> spots;
        int added = 0;
        if (error.isEmpty()) {
            spots = carrySpots(known, shift, fixed.leading ? corners.top + fixed.start() : 0,
                               frame.height() - (fixed.trailing ? corners.bottom + fixed.end() : 0), frame.size());
            for (qsizetype i = 0; limits && i < repaired.size() + arrived.size(); ++i) {
                const bool frozen = i < repaired.size();
                const auto count = absorbSpots(spots, {frozen ? repaired.at(i) : arrived.at(i - repaired.size())},
                                               *limits, scale);
                if (count) {
                    added += *count;
                } else if (frozen) {
                    // Pixels of the previous frame were put into this one
                    // for a spot the limits leave no room for.
                    qDebug() << "Scroll capture: repaired area exceeds the spot limits";
                    error = tr("Overlap mismatch. Check for fixed headers or moving content.");
                    break;
                } else {
                    // Seen changing at rest and in the image, but beyond
                    // the limits: counted and not followed. A later change
                    // there is content, as without spots.
                    ++added;
                }
            }
        }
        const bool changed = !uncovered.isNull() ? false : frame != captured;
        return Outcome{error, shift, fixed, std::move(stream), std::move(kept), std::move(uncovered), pinnedRows,
                       changed ? frame : QImage(), std::move(spots), added, {}, {}};
    }));
}

void WindowScrollCapture::reviewSegment()
{
    if (m_phase != Capturing || !manual() || !m_recovering || !hasSegment()) return;
    // Wait for a pending read or join before freezing the verified prefix.
    // The rejected frame is never used as the final frame.
    m_timer.stop();
    m_reviewPending = m_busy;
    if (!m_busy) finalize(tr("The last step was not included. %1").arg(QString{}).trimmed());
}

void WindowScrollCapture::finish()
{
    if (!canFinish()) return;
    m_finishRequested = true;
    emit changed();
    if (manual()) {
        if (!m_busy) pollManual();
        return;
    }
    if (!m_sent && !m_busy) stopAtBoundary();
}

void WindowScrollCapture::finalize(const QString& reason)
{
    const auto unusable = tr("Final frame or overlap check failed. No image was created.");
    if (!m_session.beginFinalization(m_attempt)) {
        discard(reason.isEmpty() ? unusable : reason);
        return;
    }
    // Recheck a pending observation against its raw viewport, never
    // against the last visible row of the trimmed output.
    const bool pending = m_witness.step || m_sequence.covered();
    const bool endpoint = m_verified
        && (m_upward ? m_verified->atTop : m_verified->atBottom).value_or(false);
    const bool early = !reason.isEmpty() || m_witness.step || (pending && (m_finishRequested || !endpoint));
    const bool recheck = !manual() && (!early || pending);
    bool moved = recheck && !matchesLastFrame(m_sampleFrame());
    m_timer.stop();
    setPhase(Checking);
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this,
            [this, watcher, attempt=m_attempt, reason, early, recheck, moved, unusable]() mutable {
        watcher->deleteLater();
        if (attempt.cancelled()) return;
        // Release the future's reference before changing the device scale.
        // Detaching a shared 64 Mi-pixel ARGB image would copy 256 MiB.
        auto image = watcher->future().takeResult();
        // A removed display ends the capture but not the verified rows.
        if (!m_screen) m_screen = QGuiApplication::primaryScreen();
        const int retained = m_manual ? m_manual->retainedLeftWidth() : 0;
        if (image.isNull() || image.size() != QSize(m_previous.width() + retained, pixels()) || !m_screen) {
            discard(unusable);
            return;
        }
        if (recheck && !matchesLastFrame(m_sampleFrame())) moved = true;
        if (!attempt.beginCommit() || !m_session.finish(attempt, true)) return;
        m_result = std::move(image);
        // Reading order: an upward capture grew from its top edge.
        if (m_witness.step) {
            m_notice = tr("The last step was not included. %1").arg(reason).trimmed();
        } else if (early) {
            m_notice = (m_upward ? tr("Stopped early. The top edge is the last verified frame. %1")
                                 : tr("Stopped early. The bottom edge is the last verified frame. %1")).arg(reason).trimmed();
        }
        if (moved) {
            if (!m_notice.isEmpty()) m_notice += QLatin1Char(' ');
            m_notice += m_upward ? tr("The view changed after the last verified frame. Check the top edge.")
                                 : tr("The view changed after the last verified frame. Check the bottom edge.");
        }
        if (m_spotCount > 0) {
            if (!m_notice.isEmpty()) m_notice += QLatin1Char(' ');
            m_notice += tr("Contains %n animated area(s) that were not verified.", nullptr, m_spotCount);
        }
        const bool stopped = early || moved || m_finishRequested;
        m_complete = !m_sequence.covered() && !stopped && verifiesFullRange();
        if (stopped) m_coverage = tr("Stopped early");
        else if (m_complete) m_coverage = tr("Full scroll range verified");
        else m_coverage = m_upward ? tr("Reached the top · partial capture")
                                   : tr("Reached the bottom · partial capture");
        if (manual()) {
            m_coverage = tr("Manual scroll · captured segment");
            if (m_manual->hasDynamicContent()) {
                if (!m_notice.isEmpty()) m_notice += QLatin1Char(' ');
                m_notice += tr("Check moving content. Some areas were frozen.");
            }
            m_manual.reset();
            m_recovering = false;
        }
        const auto clipped = m_backend->clippedDocumentEdges();
        QStringList warnings;
        if (clipped.testFlag(Qt::TopEdge)) warnings << tr("Top edge clipped.");
        if (clipped.testFlag(Qt::BottomEdge)) warnings << tr("Bottom edge clipped.");
        m_clippingWarning = warnings.join(QLatin1Char(' '));
        m_backend.reset();
        m_result.setDevicePixelRatio(m_scale);
        m_stream.reset();
        m_sequence = {};
        m_witness = {};
        m_rawPrevious = {};
        m_rows = m_result.height();
        // Preview paints directly from m_result. In particular, a failed
        // step must not keep the rejected full-size frame alive until close.
        m_previous = m_uncovered = m_candidate = m_rejected = m_prefix = m_head = m_kept = m_thumb = {};
        setPhase(Preview);
        auto* view = QmlOverlayManager::instance().createUtilityWindow();
        view->setTitle(m_complete ? tr("Scrolling capture · SnapTray")
                                  : tr("Scrolling capture segment · SnapTray"));
        view->setMinimumSize({620, 420});
        const auto available = m_screen->availableGeometry();
        QRect bounds(QPoint(), QSize(950, 760).boundedTo(available.size()));
        bounds.moveCenter(available.center());
        showView(view, "Preview", bounds);
    });
    watcher->setFuture(QtConcurrent::run([manualCapture=m_manual, stream=m_stream, sequence=m_sequence, attempt=m_attempt,
                                         last=m_uncovered.isNull() ? m_previous : m_uncovered,
                                         bands=m_bands, rows=m_rows, upward=m_upward,
                                         corners=m_corners, prefix=m_prefix, head=m_head, kept=m_kept] {
        if (manualCapture) return attempt.cancelled() ? QImage{} : manualCapture->prefix();
        if (sequence.active()) return sequence.finish(upward, [&] { return attempt.cancelled(); });
        const auto result = stream->finish([&] { return attempt.cancelled(); });
        const auto inner = rectangularBody(last, corners);
        const auto endpoint = bands.any()
            ? inner.copy(inner.rect().adjusted(0, bands.start(), 0, -bands.end())) : inner;
        // Rows before a bar arrived were closed with an earlier body.
        const int bodyRows = rows - head.height() - kept.height() - bands.end() - corners.top - corners.bottom;
        if (!result.ok() || result.image.size() != QSize(last.width(), bodyRows)
            || endpoint.isNull() || attempt.cancelled()
            || result.image.copy(0, bodyRows - endpoint.height(), endpoint.width(), endpoint.height()) != endpoint)
            return QImage{};
        return assembleInReadingOrder(kept, result.image, prefix, head, last, corners, bands.end(), upward);
    }));
}

void WindowScrollCapture::deliverResult(const QString& text)
{
    m_delivering = false;
    m_message = text;
    emit changed();
    if (!m_view || !m_view->isVisible()) cancel();
}

void WindowScrollCapture::copy()
{
    if (m_phase != Preview || m_delivering) return;
    m_delivering = true;
    emit changed();
    const auto request = PlatformFeatures::reserveClipboardRequest();
    PlatformFeatures::instance().copyImageToClipboardForGuiAsync(m_result, this, [this](auto result) {
        if (result == PlatformFeatures::ClipboardCopyResult::Success) m_delivered = true;
        deliverResult(result == PlatformFeatures::ClipboardCopyResult::Success
            ? (m_complete ? tr("Capture copied") : tr("Segment copied"))
            : PlatformFeatures::clipboardErrorMessage(result));
    }, request);
}

void WindowScrollCapture::save()
{
    saveImage(false);
}

void WindowScrollCapture::saveAs()
{
    saveImage(true);
}

void WindowScrollCapture::saveImage(bool chooseDestination)
{
    if (m_phase != Preview || m_delivering) return;
    m_delivering = true;
    emit changed();
    auto* exporter = new RegionExportManager(this);
    exporter->setSourceScreen(m_screen);
    exporter->setDevicePixelRatio(m_scale);
    // The native save dialog can run a nested event loop during shutdown.
    const QPointer<WindowScrollCapture> owner(this);
    const QRect bounds(QPoint(), m_result.deviceIndependentSize().toSize());
    const auto request = chooseDestination ? exporter->createManualSaveRequest(bounds)
                                           : exporter->createSaveRequest(bounds);
    if (!owner) return;
    if (!request.isValid()) {
        exporter->deleteLater();
        if (!request.cancelled) m_saveFailed = true;
        deliverResult(request.cancelled ? m_message : request.error);
        return;
    }
    connect(exporter, &RegionExportManager::saveCompleted, this,
            [this, exporter](const QPixmap&, const QImage&, const QString& path) {
        exporter->deleteLater();
        m_saveFailed = false;
        m_delivered = true;
        deliverResult(tr("Saved to %1").arg(path));
    });
    connect(exporter, &RegionExportManager::saveFailed, this,
            [this, exporter](const QString&, const QString& detail) {
        exporter->deleteLater();
        m_saveFailed = true;
        deliverResult(detail);
    });
    exporter->savePreparedExportAsync({QPixmap::fromImage(m_result), m_result}, request);
}

void WindowScrollCapture::pin()
{
    if (m_phase != Preview || m_delivering || !m_pins || !m_view || !m_view->screen()) return;
    const auto pixmap = QPixmap::fromImage(m_result);
    const auto placement = computeInitialPinWindowPlacement(pixmap, m_view->screen()->availableGeometry());
    if (m_pins->createPinWindow(pixmap, placement.position, true, placement.zoomLevel)) cancel();
    else deliverResult(tr("Failed to pin segment"));
}
} // namespace SnapTray
