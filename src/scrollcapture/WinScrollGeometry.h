#pragma once

#include <QRectF>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

namespace snaptray::scrollcapture {

// At fractional DPI Chromium may round the UIA document down the
// screen by one pixel. Never include the taskbar or the browser toolbar.
inline QRect verifiedDocumentPixels(QRect uia, QRect renderer, QRect workArea)
{
    // 2560 / 1.5 rounds up to 1707 logical columns. Both Chromium
    // rectangles can consequently extend one pixel into the next screen.
    // Only the scrollbar gutter may overhang on that side.
    if (renderer.isEmpty() || renderer.top() < workArea.top()
        || renderer.left() != workArea.left() || renderer.right() < workArea.right()
        || renderer.right() > workArea.right() + 1 || renderer.bottom() != workArea.bottom())
        return {};
    if (uia != renderer && uia != renderer.translated(0, 1)) return {};
    return uia.intersected(renderer).intersected(workArea);
}

// In F11 mode there is no title bar or inset frame. Require the root
// window to cover exactly this monitor, with no vertical rounding at all.
inline QRect fullscreenDocumentPixels(QRect uia, QRect renderer, QRect root, QRect monitor)
{
    if (monitor.isEmpty() || root != monitor || renderer.top() != monitor.top()
        || uia != renderer) return {};
    return verifiedDocumentPixels(uia, renderer, monitor);
}

// A nested document (e.g. Chromium's PDF viewer) can have its own
// toolbar and thumbnail rail. Its right edge rounds independently of
// the renderer. Only the scrollbar can extend beyond the screen.
inline QRect fullscreenPanePixels(QRect pane, QRect renderer, QRect root, QRect monitor, QRect enclosing)
{
    const QRect visible = fullscreenDocumentPixels(enclosing, renderer, root, monitor);
    // Edge's full-width nested viewer reports both vertical edges one
    // pixel below the toolbar boundary and the screen bottom. The first
    // row is a divider. Keep only visible interior pixels, mark both
    // edges clipped and never use this segment for full-range claims.
    if (!visible.isEmpty() && pane.left() == renderer.left() && pane.right() == renderer.right()
        && pane.top() > visible.top() && pane.bottom() == visible.bottom() + 1)
        return pane.adjusted(0, 1, 0, 0).intersected(visible);
    if (visible.isEmpty() || pane.isEmpty() || !visible.contains(pane.topLeft())
        || pane.top() <= visible.top() || pane.bottom() != visible.bottom()
        || pane.right() < visible.right() || pane.right() > renderer.right() + 1) return {};
    return visible.intersected(pane);
}

// A maximized Chrome PDF viewer has a thumbnail rail and toolbar inside
// a second document. The outer UIA origin and height can both round up.
// Keep the renderer and work area as hard limits, including on monitor 2.
inline QRect maximizedPanePixels(QRect pane, QRect renderer, QRect workArea, QRect enclosing)
{
    const QRect outer = renderer.translated(0, 1);
    if (enclosing != outer && enclosing != outer.adjusted(0, 0, 0, 1)) return {};
    const QRect visible = verifiedDocumentPixels(outer, renderer, workArea);
    if (visible.isEmpty() || !visible.contains(pane.topLeft())
        || pane.left() <= enclosing.left() || pane.top() <= enclosing.top()
        || pane.bottom() != enclosing.bottom() || pane.right() < enclosing.right()
        || pane.right() > enclosing.right() + 1) return {};
    return pane.intersected(visible);
}

inline constexpr int kPaneRoundingPixels = 2;

// Chromium computes ScrollPattern percentages from integer pixel extents.
// Its nested document rectangle can round outwards at both ends. Recover
// the extent only if a unique pair agrees with BOTH reported percentages.
inline std::optional<double> paneContentPixels(int boundsHeight, double viewRatio, double fraction)
{
    constexpr double kNumericErrorPx = 1e-7;
    if (boundsHeight <= kPaneRoundingPixels || !(viewRatio > 0 && viewRatio < 1)
        || !(fraction >= 0 && fraction <= 1)) return {};
    std::optional<double> match;
    for (int inset = 0; inset <= kPaneRoundingPixels; ++inset) {
        const int visible = boundsHeight - inset;
        const double total = visible / viewRatio;
        if (!std::isfinite(total) || total > (std::numeric_limits<int>::max)()
            || std::abs(total - std::round(total)) > kNumericErrorPx)
            continue;
        const double offset = fraction * (std::round(total) - visible);
        if (std::abs(offset - std::round(offset)) > kNumericErrorPx) continue;
        if (match) return {};
        match = std::round(total);
    }
    return match;
}

// Only an inset, full-length document can define a paper column. Require
// both margins, the original hit and the complete scroll extent at the top.
inline QRect documentColumn(QRect pane, QRect paper, QPoint hit, double total, qreal scale)
{
    constexpr int kMaxMarginDip = 8;
    if (!std::isfinite(scale) || scale <= 0) return {};
    const double margin = std::ceil(kMaxMarginDip * scale);
    const int top = paper.top() - pane.top();
    const double bottom = total - top - paper.height();
    if (paper.isEmpty() || !pane.contains(hit) || !paper.contains(hit)
        || paper.left() <= pane.left() || paper.right() >= pane.right()
        || qint64(paper.width()) * 2 < pane.width() || paper.height() <= pane.height()
        || top < 0 || top > margin || !std::isfinite(bottom) || bottom < 0 || bottom > margin) return {};
    return QRect(paper.left(), pane.top(), paper.width(), pane.height());
}

// Maximized Edge leaves a four-DIP frame around the renderer.
// Its right edge may round one pixel outwards. Unlike a work-area-wide
// document this is still a rounded viewport, even with exact UIA bounds.
inline constexpr qreal kEdgeBlendedFrameScale = 1.5;
inline constexpr qreal kScale125 = 1.25;
inline constexpr qreal kScale200 = 2.0;
inline QRect insetEdgePixels(QRect uia, QRect renderer, QRect workArea, qreal scale)
{
    constexpr int kFrameDip = 4;
    if (scale != 1 && scale != kScale125 && scale != kEdgeBlendedFrameScale && scale != kScale200)
        return {};
    const int inset = qRound(kFrameDip * scale);
    const int right = workArea.right() - renderer.right();
    if (renderer.isEmpty() || renderer != uia || !workArea.contains(renderer)
        || renderer.left() - workArea.left() != inset
        || workArea.bottom() - renderer.bottom() != inset
        || (right != inset && !(scale == kEdgeBlendedFrameScale && right == inset - 1))) return {};
    return renderer;
}

// A restored window may have a short viewport even when the article
// fits on a maximized screen. At 100% both Chromium renderers agree
// exactly with UIA and sit inside the native resize frame.
inline QRect restoredDocumentPixels100(QRect uia, QRect renderer, QRect window)
{
    constexpr int kResizeFrame = 8;
    if (renderer.isEmpty() || renderer != uia
        || !window.adjusted(kResizeFrame, kResizeFrame, -kResizeFrame, -kResizeFrame).contains(renderer))
        return {};
    return renderer;
}

// Restored Chrome at 150% paints one row below the renderer origin.
// UIA rounds the origin and extent independently. The client bottom,
// not the last UIA row, separates the page from the resize border.
inline QRect restoredChromePixels150(QRect uia, QRect renderer, QRect client)
{
    const auto rounded = [](int delta) { return delta == 0 || delta == 1; };
    if (client.isEmpty() || renderer.isEmpty() || uia.width() != renderer.width()
        || renderer.left() != client.left() || renderer.top() < client.top()
        || !rounded(renderer.right() - client.right())
        || !rounded(renderer.bottom() - client.bottom())
        || !rounded(uia.left() - renderer.left()) || !rounded(uia.top() - renderer.top())
        || std::abs(uia.bottom() - renderer.bottom()) > 1) return {};
    const QRect visible = renderer.intersected(client).adjusted(0, 1, 0, 0);
    const int hidden = uia.height() - visible.height();
    if (visible.isEmpty() || (hidden != 1 && hidden != 2)) return {};
    return visible;
}

// Only a full-height pair of flanking panes with a common top can
// delimit an article. Select the rectangle once, before the first input.
inline QRect articleColumn(QRect viewport, QRect main, QRect left, QRect right, QPoint hit)
{
    if (viewport.isEmpty() || !main.contains(hit) || !viewport.contains(hit)
        || left.isEmpty() || right.isEmpty() || left.right() >= main.left()
        || right.left() <= hit.x() || left.top() != right.top()
        || left.bottom() < viewport.bottom() || right.bottom() < viewport.bottom()
        || main.bottom() < viewport.bottom() || main.top() > left.top()
        || left.left() < viewport.left() || right.right() > viewport.right()) return {};
    const QRect column(QPoint(main.left(), qMax(left.top(), viewport.top())),
                       QPoint(qMin(main.right(), right.left() - 1), viewport.bottom()));
    return column.contains(hit) && viewport.contains(column) ? column : QRect{};
}

enum class LandmarkRole { Main, Article, Sidebar, Banner };

struct Landmark {
    LandmarkRole role;
    QRect bounds;
};

struct ReadingColumn {
    int body = -1;
    int right = -1;
    QRect pixels;
    int banner = -1;
    int rail = -1;
    int sharedLeft = -1;

    QRect capturePixels() const
    {
        return sharedLeft < 0 ? pixels : pixels.adjusted(1, 0, 0, 0);
    }
};

// Resolve nested landmarks before input. A centered main alone isn't
// evidence of a sidebar: keep the full document on ordinary pages.
inline ReadingColumn readingColumn(QRect viewport, QPoint hit, const std::vector<Landmark>& nodes)
{
    if (!viewport.contains(hit)) return {};
    int main = -1, article = -1, banner = -1;
    const int count = static_cast<int>(nodes.size());
    for (int i = 0; i < count; ++i) {
        const auto& node = nodes[i];
        if (node.role == LandmarkRole::Banner) {
            const auto band = node.bounds.intersected(viewport);
            if (band.width() == viewport.width() && band.top() == viewport.top()
                && band.bottom() < hit.y()) {
                if (banner >= 0) return {};
                banner = i;
            }
            continue;
        }
        if (node.role == LandmarkRole::Sidebar || !node.bounds.contains(hit)) continue;
        int& index = node.role == LandmarkRole::Article ? article : main;
        if (index >= 0) return {};
        index = i;
    }
    const int body = article >= 0 ? article : main;
    if (body < 0 || (article >= 0 && main >= 0
                     && !nodes[main].bounds.contains(nodes[article].bounds))) return {};
    const QRect content = nodes[body].bounds;
    QRect pixels = content.intersected(viewport);
    if (pixels.width() != content.width() || pixels.bottom() != viewport.bottom()
        || pixels.height() * 2 < viewport.height()) return {};
    int right = -1, rail = -1, sharedLeft = -1;
    bool flanked = false;
    for (int i = 0; i < count; ++i) {
        if (nodes[i].role != LandmarkRole::Sidebar) continue;
        const QRect band = nodes[i].bounds.intersected(viewport);
        if (band.isEmpty() || band.top() > hit.y() || band.bottom() < hit.y()) continue;
        if (band.contains(hit)) {
            // Previous/next page controls can share a viewport-sized
            // navigation container around both sides of a book.
            if (band.top() != viewport.top() || band.bottom() != viewport.bottom()
                || band.left() >= content.left() || band.right() <= content.right()) return {};
        } else if (band.right() < hit.x()) {
            if (band.right() >= pixels.left()) {
                // Fractional UIA rounding can assign the divider to both
                // landmarks. Exclude that one shared column before input,
                // retaining the original main for all geometry checks.
                if (band.right() != pixels.left() || article >= 0 || sharedLeft >= 0
                    || band.top() != pixels.top() || band.bottom() != pixels.bottom()) return {};
                sharedLeft = i;
            }
        } else if (band.left() <= content.right()) {
            // A table of contents may be part of main, never cut an article.
            if (article >= 0 || right >= 0 || band.right() > content.right()) return {};
            right = i;
            pixels.setRight(band.left() - 1);
        } else if (article >= 0 && content.top() < viewport.top() && banner >= 0
                   && band.top() > nodes[banner].bounds.bottom() && band.bottom() == viewport.bottom()) {
            // When starting partway through an article, an overlaid banner
            // can cast a shadow beyond its bounds. A separate tall rail
            // gives a visible start below it before any input is sent.
            if (rail >= 0) return {};
            rail = i;
            pixels.setTop(band.top());
        }
        flanked = true;
    }
    if (!flanked || pixels.width() == viewport.width() || pixels.height() * 2 < viewport.height()) return {};
    return {body, right, pixels, rail >= 0 ? banner : -1, rail, sharedLeft};
}

// A sticky header may collapse. Never follow a different column, extend
// into a page footer or accept a table of contents that moves sideways.
inline bool coversReadingColumn(QRect pixels, QRect body, std::optional<QRect> toc,
                                QRect relativeToc = {})
{
    if (pixels.isEmpty() || !body.contains(pixels) || body.left() != pixels.left()) return false;
    if (!toc) return body.right() == pixels.right();
    if (toc->isEmpty() || toc->left() != pixels.right() + 1 || toc->right() > body.right())
        return false;
    if (toc->top() <= pixels.bottom() && toc->bottom() >= pixels.top()) return true;
    // A short inline navigation block can leave the viewport with the
    // article. Require the original block at its exact in-body position.
    return body.contains(*toc) && toc->translated(-body.topLeft()) == relativeToc;
}

// Some documents expose only a two-child group. Keep the gutter in
// the capture: a hit there still belongs to the original parent.
inline QRect splitGroupColumn(QRect viewport, QPoint hit, QRect group, QRect rail, QRect content)
{
    if (group.isEmpty() || content.isEmpty() || content.top() != group.top()
        || !group.contains(content) || content.right() != group.right()
        || content.bottom() != group.bottom() || group.left() != rail.left()
        || rail.isEmpty() || rail.right() >= content.left()
        || rail.top() > hit.y() || rail.bottom() < hit.y()
        || content.top() > viewport.top() || content.bottom() < viewport.bottom()
        || group.left() < viewport.left() || group.right() > viewport.right()) return {};
    const QRect column(QPoint(rail.right() + 1, viewport.top()),
                       QPoint(content.right(), viewport.bottom()));
    return column.contains(hit) ? column : QRect{};
}

// Use the start of the first heading, including overhanging text.
// The navigation's bounding rectangle need not include its shadow.
inline QRect headedColumn(QRect viewport, QPoint hit, QRect nav, QRect main,
                          QRect section, QRect heading, QRect text)
{
    if (nav.top() != viewport.top() || nav.left() != viewport.left()
        || nav.right() != viewport.right() || nav.isEmpty()
        || main.left() != viewport.left() || main.right() != viewport.right()
        || main.bottom() < viewport.bottom() || std::abs(main.top() - nav.bottom() - 1) > 1
        || section.top() != main.top() || !main.contains(section)
        || !section.contains(heading) || !section.contains(text) || !heading.intersects(text))
        return {};
    const int start = std::min(heading.top(), text.top());
    if (start <= nav.bottom() || start > hit.y() || !section.contains(hit)) return {};
    viewport.setTop(start);
    return viewport;
}

// The footer below main may reflow. The retained main must remain
// rigidly attached to the document, including on the step that resized it.
inline bool tracksDocument(QRect initial, QRect current, double documentDeltaPx)
{
    constexpr double kHalfPixel = 0.5;
    return !initial.isEmpty() && initial.size() == current.size()
        && initial.left() == current.left()
        && std::abs(initial.top() - current.top() - documentDeltaPx) <= kHalfPixel;
}

// Lazy content may add rows to an article during a downward step.
// The retained article must account for the entire document growth
// and its top must still move by the measured document offset.
inline bool tracksGrowingArticle(QRect initial, QRect current, double documentDeltaPx,
                                 double growthPx)
{
    constexpr double kHalfPixel = 0.5;
    const int added = current.height() - initial.height();
    return !initial.isEmpty() && added > 0 && std::abs(added - growthPx) <= kHalfPixel
        && tracksDocument(initial.adjusted(0, 0, 0, added), current, documentDeltaPx);
}

// At 125% the scroll range and landmark heights can round differently.
// Only resolve a one-pixel discrepancy when two retained, nested UIA
// rectangles agree on both the exact growth and the document motion.
inline bool confirmsRoundedGrowth(QRect article, QRect current, QRect main, QRect currentMain,
                                  double deltaPx, double growthPx, qreal scale)
{
    const int added = current.height() - article.height();
    return scale == kScale125 && growthPx > 0
        && (qFuzzyCompare(growthPx, added + 1.0) || qFuzzyCompare(growthPx, added - 1.0))
        && main.contains(article) && currentMain.contains(current)
        && tracksGrowingArticle(article, current, deltaPx, added)
        && tracksGrowingArticle(main, currentMain, deltaPx, added);
}

// Containing the crop is not enough. A tall article can shift under the
// viewport or reflow while the document's scroll range stays unchanged.
inline bool tracksReadingArticle(QRect article, QRect current, QRect main, QRect currentMain,
                                 double deltaPx, double growthPx, qreal scale)
{
    if (growthPx == 0) return tracksDocument(article, current, deltaPx);
    if (!(growthPx > 0)) return false;
    return tracksGrowingArticle(article, current, deltaPx, growthPx)
        || confirmsRoundedGrowth(article, current, main, currentMain, deltaPx, growthPx, scale);
}

enum class ChromiumFrame { Rectangular, RoundedChrome, RoundedEdge, InsetEdge };

// Chromium's standard classic scrollbar occupies 15 CSS px (23 device
// pixels at 150%). Keep the UIA edges in device pixels until the grab.
inline QRect chromiumContentPixels(QRect physical, QPoint origin, qreal scale,
                                   ChromiumFrame frame = ChromiumFrame::Rectangular)
{
    constexpr int kClassicScrollbar = 15;
    constexpr int kBorderPixels = 1;
    if (!std::isfinite(scale) || scale <= 0 || physical.isEmpty()) return {};
    physical.translate(-origin);
    physical.adjust(0, 0, -qRound(kClassicScrollbar * scale), 0);
    if ((frame == ChromiumFrame::InsetEdge || frame == ChromiumFrame::RoundedEdge)
        && scale == kScale125) {
        // At 125% the third column and row are only intermittently
        // blended on both maximized and restored Edge windows. A single
        // sample in the middle can miss the shadow.
        constexpr int kShadowPixels = 3;
        physical.adjust(kShadowPixels, kShadowPixels, 0, -kBorderPixels);
    } else if ((frame == ChromiumFrame::RoundedEdge || frame == ChromiumFrame::InsetEdge)
               && scale == kEdgeBlendedFrameScale) {
        // Edge blends the top row and left column with its rounded frame
        // at 150%. The last renderer row still contains page pixels.
        physical.adjust(kBorderPixels, kBorderPixels, 0, 0);
    } else if (frame != ChromiumFrame::Rectangular && frame != ChromiumFrame::InsetEdge) {
        // Restored Chrome can include its bottom window border in UIA.
        physical.adjust(0, 0, 0, -kBorderPixels);
    }
    return physical.isEmpty() ? QRect{} : physical;
}

// A rounded-up renderer can extend one column past the client or work
// area. Charge that column to the scrollbar before clipping the grab.
inline QRect verifiedContentPixels(QRect visible, int rendererWidth, QPoint origin, qreal scale)
{
    QRect document = visible;
    document.setWidth(rendererWidth);
    return chromiumContentPixels(document, origin, scale).intersected(visible.translated(-origin));
}

// Rounded corners still need masking, but restoredChromePixels150 has
// already removed the native border. Do not trim the visible bottom a
// second time or charge the scrollbar against the clipped client width.
inline QRect roundedDocumentContentPixels(QRect visible, QPoint origin, qreal scale,
                                          bool edge, std::optional<int> rendererWidth)
{
    if (!edge && rendererWidth)
        return verifiedContentPixels(visible, *rendererWidth, origin, scale);
    const auto frame = !edge ? ChromiumFrame::RoundedChrome
        : rendererWidth ? ChromiumFrame::InsetEdge : ChromiumFrame::RoundedEdge;
    return chromiumContentPixels(visible, origin, scale, frame);
}

// Use the original UIA rectangle, before clipping to the renderer and
// removing browser shadows. Both rectangles must use the same pixel origin.
inline Qt::Edges clippedDocumentEdges(const QRect& document, const QRect& crop)
{
    Qt::Edges edges;
    if (crop.top() > document.top()) edges |= Qt::TopEdge;
    if (crop.bottom() < document.bottom()) edges |= Qt::BottomEdge;
    return edges;
}

// Convert a native non-browser crop once. Dividing a 2560 pixel screen
// by its rounded 1707 logical columns gives the wrong device pixel ratio.
inline QRect nativeContentPixels(QRect physical, QPoint origin, int gutter, int side, int border)
{
    if (gutter <= 0 || side < 0 || border < 0) return {};
    physical.translate(-origin);
    physical.adjust(side, border, -gutter - side, -border);
    return physical.isEmpty() ? QRect{} : physical;
}

// Whole DIPs and whole physical pixels coincide every four DIPs at
// 125%, every two at 150%, and every DIP at 100%.
inline double scrollQuantum(double scale)
{
    for (int units = 1; units <= 4; ++units) {
        const double pixels = units * scale;
        if (pixels == std::floor(pixels)) return pixels;
    }
    return 1;
}

// A whole-DIP step at 125% ends on a five-pixel grid. Before the
// first grab, move the crop bottom inward so the last step can reach
// the article boundary exactly. Keep the original crop if the document
// ends too soon to expose those rows or if the hit would be lost.
inline std::optional<QRect> alignedArticlePixels125(QRect pixels, QRect article, QPoint hit, double travel)
{
    const int unit = qRound(scrollQuantum(kScale125));
    if (pixels.isEmpty() || !article.contains(pixels) || pixels.width() != article.width())
        return std::nullopt;
    const int room = article.bottom() - pixels.bottom();
    if (room < unit) return std::nullopt;
    const int inset = (unit - room % unit) % unit;
    const QRect aligned = pixels.adjusted(0, 0, 0, -inset);
    if (!aligned.contains(hit) || !(travel >= double(room) + inset)) return std::nullopt;
    return aligned;
}

// The ratio uses the provider viewport, while the overlap limit applies
// to the (possibly smaller) captured body. Keep a majority overlap and
// leave room for fixed headers. Avoid fractional device-pixel requests.
inline std::optional<double> nextScrollPercent(double fraction, double viewRatio,
                                               double viewportPixels, bool upward,
                                               double bodyPixels, double scale, bool integerDip,
                                               std::optional<int> remaining = std::nullopt,
                                               int cornerBand = 0, std::optional<int> maxRows = std::nullopt,
                                               int revealRows = 0)
{
    constexpr double stepRatio = 0.375;
    constexpr double percent = 100;
    if (!(fraction >= 0 && fraction <= 1 && viewRatio > 0 && viewRatio < 1
          && viewportPixels > 0 && bodyPixels > 0 && scale > 0)
        || !std::isfinite(viewportPixels) || !std::isfinite(bodyPixels) || !std::isfinite(scale))
        return {};
    double travel = viewportPixels * (1 - viewRatio) / viewRatio;
    double limit = std::min(viewportPixels, bodyPixels) * stepRatio;
    if (remaining) limit = std::min(limit, double(*remaining));
    if (maxRows) limit = std::min(limit, double(*maxRows));
    // For rounded full documents, advance by whole corner bands when
    // possible. Fractional-band positions can change rasterization even
    // on a static page. Never round past the requested overlap or apply
    // this coarser grid to the last few rows of an article.
    const double unit = scrollQuantum(scale);
    // A covered edge needs two distinct positions. If the normal step
    // would exhaust either range, take only the minimum donor step.
    const double donor = std::ceil(revealRows / unit) * unit;
    if (donor > 0) {
        constexpr double epsilon = 1e-6;
        double room = (upward ? fraction : 1 - fraction) * travel;
        if (remaining) room = std::min(room, double(*remaining));
        if (room + epsilon < donor + unit || limit < donor) return {};
        if (room + epsilon < limit + unit) limit = donor;
    }
    const double quantum = !remaining && cornerBand > 0 && cornerBand <= limit
        && std::floor(limit / cornerBand) * cornerBand >= donor
        && std::fmod(cornerBand, unit) == 0 ? cornerBand : unit;
    const double step = std::floor(limit / quantum) * quantum;
    if (!std::isfinite(travel) || travel <= 0 || step <= 0) return {};
    double target = fraction * travel + (upward ? -step : step);
    if (integerDip) {
        // Notepad floors requests to a DIP. Only use this model when
        // the view ratio independently implies an integral document.
        const double view = std::round(viewportPixels / scale);
        const double document = view / viewRatio;
        constexpr double integralTolerance = 0.001;
        if (view > 0 && std::abs(document - std::round(document)) < integralTolerance
            && std::round(document) > view) {
            travel = (std::round(document) - view) * scale;
            target = fraction * travel + (upward ? -step : step);
            if (target > 0 && target < travel) {
                // Stay inside the DIP cell without spending the entire
                // half-pixel validation allowance on the first request.
                constexpr double biasPx = 0.375;
                target = std::floor(target / quantum) * quantum + biasPx;
            }
        } else {
            // At 150% Notepad can report a 546 px range for view size
            // but use 545 px for the returned position. Limit a request
            // to less than half the range so a one-pixel discrepancy
            // stays below the unchanged position check in either direction.
            constexpr double maxFraction = 0.4;
            const double bounded = std::max(quantum, std::floor(travel * maxFraction / quantum) * quantum);
            const double delta = std::min(step, bounded);
            if (delta < donor) return {};
            target = fraction * travel + (upward ? -delta : delta);
        }
    }
    const double next = std::clamp(target / travel, 0.0, 1.0);
    if (upward ? next >= fraction : next <= fraction) return {};
    return next * percent;
}

inline QRect logicalScrollBounds(const QRectF& physicalBounds, const QPoint& screenOrigin,
                                 qreal devicePixelRatio, QRect screen = {}, QSize fullscreenPixels = {})
{
    const QPointF origin(screenOrigin);
    const QPointF topLeft = origin + (physicalBounds.topLeft() - origin) / devicePixelRatio;
    const QPointF bottomRight = origin + (physicalBounds.bottomRight() - origin) / devicePixelRatio;
    const auto aligned = QRectF(topLeft, bottomRight).toAlignedRect();
    // Only an exact HWND/monitor match can account for Qt rounding the
    // logical screen inward. Never hide a physical overhang.
    if (!fullscreenPixels.isEmpty() && screen.topLeft() == screenOrigin
        && screen.size() == fullscreenPixels / devicePixelRatio
        && QRectF(origin, fullscreenPixels).contains(physicalBounds))
        return aligned.intersected(screen);
    return aligned;
}

} // namespace snaptray::scrollcapture
