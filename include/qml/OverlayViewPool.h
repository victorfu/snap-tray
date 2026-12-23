#pragma once

#include <QPointer>
#include <QQuickView>
#include <QUrl>
#include <QVariantMap>

#include <memory>

namespace SnapTray {

/**
 * @brief Keeps one hidden screen overlay view ready between captures.
 *
 * On Windows every QQuickWindow owns a graphics device that is created on its
 * first expose. That alone can exceed the release-to-toolbar budget, so the
 * short-lived capture toolbar borrows a view whose device already exists.
 *
 * Only the native window and its scene graph are reused. Each borrower loads
 * its own QML root, and a returned view renders an empty frame off screen
 * before it is offered again, so no earlier toolbar can flash.
 *
 * Pooling starts with prewarm(). Until then, and on platforms where a new view
 * is cheap, acquire() creates and release() destroys. A view whose display
 * scale changed or whose graphics device was reset is replaced, not reused.
 * GUI thread only.
 */
class OverlayViewPool
{
public:
    static OverlayViewPool& instance();

    /** Start pooling, and compile @p source while preparing the first view. */
    void prewarm(const QUrl& source, const QVariantMap& initialProperties);

    /** Caller owns the hidden, empty view and hands it back with release(). */
    QQuickView* acquire(qreal devicePixelRatio);
    void release(QQuickView* view);

    bool hasIdleView() const { return m_idleView && !m_parking; }

private:
    struct GraphicsDevice;

    OverlayViewPool();
    ~OverlayViewPool();
    void park(QQuickView* view);
    void shutdown();

    QPointer<QQuickView> m_idleView;
    std::shared_ptr<GraphicsDevice> m_device;
    bool m_enabled = false;
    bool m_parking = false;
};

} // namespace SnapTray
