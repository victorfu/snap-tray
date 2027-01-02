#pragma once

#include "scrollcapture/AnimatedSpots.h"
#include "scrollcapture/ScrollAreaLocator.h"
#include "scrollcapture/ScrollInjector.h"

#include <QImage>
#include <QRect>
#include <QString>
#include <functional>
#include <memory>
#include <optional>

class QScreen;
class QWindow;

namespace SnapTray {

// Physical rows where the window corners can expose another window.
// Windows already excludes the right corner with the scrollbar gutter.
struct ScrollCorners {
    int width = 0;
    int top = 0;
    int bottom = 0;
    int rightWidth = 0;
};

struct ScrollTarget {
    qint64 pid = 0;
    quintptr window = 0;
    QRectF bounds;
    QSize fullscreenPixels{};

    bool matches(const ScrollTarget& other) const
    {
        return window && pid && pid == other.pid && window == other.window && bounds == other.bounds
            && fullscreenPixels == other.fullscreenPixels;
    }
};

// One GUI-thread instance per attempt. Destruction releases the retained
// target and any temporary input/accessibility state, including on failure.
class WindowScrollBackend
{
public:
    struct Attachment {
        enum Status { Pending, Invalid, BrowserControl, Attached } status = Pending;
        QRect viewport;
        QRect crop;
    };

    static std::unique_ptr<WindowScrollBackend> create();
    virtual ~WindowScrollBackend() = default;

    // A manual session must leave the pointer over the user's scroll target.
    void setManualScroll(bool manual) { m_manualScroll = manual; }

    virtual QString permissionError() const = 0;
    virtual void openPermissions() const = 0;

    // All rectangles and points are global logical coordinates. Only the
    // given overlay may be ignored during selection and attachment.
    virtual ScrollTarget targetAt(const QRect& area, QWindow* overlay = nullptr) const = 0;
    // A worker-safe, isolated window sample for a verified browser link popup.
    // Empty for unrelated occlusions. The caller rechecks identity on return.
    virtual std::function<QImage()> linkPreviewSample(const QRect&) const { return {}; }
    virtual bool activate(const ScrollTarget& target, QPoint hit, QScreen* screen) = 0;
    virtual Attachment attach(QWindow* overlay) = 0;

    // nullopt means lost identity or focus. A valid target can still have
    // no position data, in which case all ScrollPosition fields are unset.
    virtual std::optional<snaptray::scrollcapture::ScrollPosition> position() const = 0;
    // A retained viewport can be briefly unreadable or displaced.
    // Revalidate the document and exact crop before resuming sampling.
    virtual bool viewportSettling() const { return false; }
    // A nested scroller crossing the retained manual hit can clear when
    // the user scrolls back. No frame is valid until the hit matches again.
    virtual bool manualHitObstructed() const { return false; }
    virtual bool pastArticleEnd() const { return false; }
    // Polling can skip the descendant search. Revalidate the retained
    // element before input, on acceptance and on both final checks.
    virtual bool canSample() const { return position().has_value(); }
    // The remaining output budget is in physical rows. Never round up
    // to a movement larger than the space left in the image.
    virtual int minimumScrollRows() const { return 1; }
    static constexpr int kDefaultMaxSteps = 128;
    static constexpr int kBrowserMaxSteps = 512;
    virtual int maxScrollSteps() const { return isBrowserDocument() ? kBrowserMaxSteps : kDefaultMaxSteps; }
    // Nonzero only for the first recovery observation. The input must
    // expose at least revealRows physical rows without exceeding maxRows.
    enum class InputResult { Sent, Limit, LostPosition, Failed };
    // A regional continuation cannot fall back to unanchored pixels.
    virtual InputResult scroll(bool upward, int maxRows, int revealRows, bool requireAnchors) = 0;
    // A selected article may end before the document's scroll range.
    virtual bool atSegmentLimit(bool) const { return false; }
    // A retained article can independently corroborate document growth
    // during a verified downward step. The result is always partial.
    virtual bool confirmsArticleGrowth(const snaptray::scrollcapture::ScrollPosition&) const { return false; }
    // Stationary physical rows found on the first accepted step. Until this
    // call a backend that sizes its own steps must leave room for them.
    virtual void reserveFixedRows(int) {}
    virtual ScrollCorners corners() const { return {}; }
    virtual bool hasFullViewport() const { return false; }
    // Each native backend must confirm a browser document before enabling
    // regional recovery, longer captures and bounded animation handling.
    virtual bool isBrowserDocument() const { return false; }
    // Requires a pixel-calibrated position to corroborate every body shift.
    virtual bool supportsFixedBands() const { return false; }
    // Web pages change their bars while scrolling. Accept a band that
    // changes, floats or arrives late. Its rows are copied once from the
    // first or the last frame. The body is still compared exactly.
    // A full viewport keeps the strict pinned-header path for range verification.
    virtual bool supportsChangingBands() const { return isBrowserDocument() && !hasFullViewport(); }
    // Limits for small areas that change by themselves, such as a pulsing
    // dot. Without a value every comparison stays exact.
    virtual std::optional<snaptray::scrollcapture::SpotLimits> animatedSpotLimits() const
    {
        if (!isBrowserDocument()) return std::nullopt;
        return snaptray::scrollcapture::SpotLimits{};
    }
    // Optional exact crop in screen-local physical pixels. The logical
    // attachment must enclose every pixel for occlusion and HUD checks.
    virtual QRect nativePixelCrop() const { return {}; }
    virtual bool hasHoverSensitiveList() const { return false; }
    virtual Qt::Edges clippedDocumentEdges() const { return {}; }

    // Native request units differ from the controller's physical row limit.
    const snaptray::scrollcapture::ScrollRequest& lastRequest() const { return m_lastRequest; }

private:
    bool m_manualScroll = false;

protected:
    bool manualScroll() const { return m_manualScroll; }
    snaptray::scrollcapture::ScrollRequest m_lastRequest;
};

} // namespace SnapTray
