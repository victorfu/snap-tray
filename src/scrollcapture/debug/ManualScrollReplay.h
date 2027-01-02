#pragma once

#include "scrollcapture/ScrollAreaLocator.h"
#include "scrollcapture/ScrollContentAssembler.h"

#include <QByteArray>
#include <optional>

namespace snaptray::scrollcapture {

bool verifiedStickyRail(const QImage& first, const QImage& next, int step);

// Downward capture with backtracking. If available, supply the
// synchronized absolute offset of this viewport in logical pixels, including
// on the seed. Never substitute wheel deltas or an estimated end position.
class ManualScrollReplay
{
public:
    enum class Result { Started, Unchanged, Advanced, Revisited, NeedOverlap, InvalidFrame, Limit, Refreshed };

    explicit ManualScrollReplay(qint64 maxPixels = kDefaultMaxScrollContentPixels);
    Result observe(const QImage& frame, const ScrollPosition& viewport = {});
    // A live caller stops publication on a miss and asks the user to
    // retrace the gap. Rejected views are not required archival frames.
    Result observeLive(const QImage& frame, const ScrollPosition& viewport = {});
    // The browser path can freeze overlays away from a verified join.
    Result observeBrowser(const QImage& frame, const ScrollPosition& viewport = {});
    // The masked side never participates in shift discovery. Only publish
    // its visible pixels if they agree at every accepted body position.
    Result observeRoundedBrowser(const QImage& body, const ScrollPosition& viewport,
                                 const QImage& left, int topMask, int bottomMask);
    int retainedLeftWidth() const
    {
        return m_left.size() == qsizetype(height()) * m_leftWidth * qsizetype(sizeof(QRgb)) ? m_leftWidth : 0;
    }
    bool awaitingBrowserRepaint() const
    {
        return m_footerCandidate.rows || m_pendingHoverPosition || !m_pendingBrowserTail.isNull();
    }
    QImage thumbnail(QSize bounds) const;
    int position() const { return m_position; }
    int height() const;
    int fixedHeaderHeight() const { return m_header; }
    int fixedFooterHeight() const { return m_footer; }
    QRect fixedSidebar() const { return m_sidebars.isEmpty() ? QRect{} : m_sidebars.first().bounds(); }
    bool hasGap() const { return m_untracked || !m_missing.isEmpty(); }
    // Local repaint decisions are heuristic even with a synchronized offset.
    bool hasDynamicContent() const { return m_browserRepaint || !m_dynamic.isEmpty(); }
    // A spatially aligned prefix, never a claim that the end of the document was reached.
    QImage prefix() const;

private:
    struct MissingFrame {
        QImage image;
        std::optional<int> top;
        bool operator==(const MissingFrame& other) const
        {
            return top == other.top && image == other.image;
        }
    };

    enum class Source { Archive, Live, Browser };
    Result sampleBrowser(const QImage& frame, const ScrollPosition& viewport);
    Result sample(const QImage& input, const ScrollPosition& viewport, Source source);
    Result refreshBrowserTail(const QImage& frame, QVector<quint64> hashes, int tail);
    Result tryHoverColumns(const QImage& frame, std::optional<int> top, std::optional<int> pendingPosition,
                           const QImage& pending);
    Result confirmBrowserTail(const QImage& frame, const QImage& pending);
    Result tryBrowserOverlap(const QImage& frame, std::optional<int> top, const QImage& pending = {});
    Result observePacked(const QImage& frame, std::optional<int> top);
    Result tryRepaint(const QImage& frame, int top);
    Result trySidebar(const QImage& frame, std::optional<int> measuredTop, bool browser);
    Result miss(const QImage& frame, std::optional<int> top);
    void resolve(int previousHeight);

    qint64 m_limit;
    std::optional<double> m_origin;
    QImage m_anchor;
    QImage m_pendingBrowserTail;
    std::optional<int> m_pendingHoverPosition;
    int m_browserAppendRows = 0;
    struct Sidebar {
        QImage image;
        int x;
        int footer = 0;
        QRect bounds() const { return QRect(x, 0, image.width(), image.height()); }
    };
    QVector<Sidebar> m_sidebars;
    QVector<quint64> m_rows;
    QByteArray m_output;
    QByteArray m_left;
    int m_leftWidth = 0;
    int m_topMask = 0;
    int m_bottomMask = 0;
    QRect m_dynamic; // Last observed repaint in document pixels.
    int m_position = 0;
    int m_header = 0;
    int m_footer = 0;
    struct FooterCandidate {
        int position = 0;
        int rows = 0;
    } m_footerCandidate;
    int m_lastGrowth = 0;
    QVector<MissingFrame> m_missing;
    bool m_browserRepaint = false;
    bool m_untracked = false;
};

} // namespace snaptray::scrollcapture
