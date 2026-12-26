#pragma once

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QPointer>

class QQuickView;
class QQuickItem;
class QWidget;

namespace SnapTray {

/**
 * @brief QML-based toast notification, drop-in replacement for UnifiedToast.
 *
 * Loads Toast.qml via QmlOverlayManager and exposes the same public API
 * as UnifiedToast so callers can migrate with minimal changes.
 *
 * Usage:
 *   // Screen-level (replaces UnifiedToast::screenToast()):
 *   QmlToast::screenToast().showToast(Level::Success, "Saved", "File saved to ~/Desktop");
 *
 *   // Parent-anchored:
 *   auto* toast = new QmlToast(parentWidget);
 *   toast->showToast(Level::Success, "Copied to clipboard");
 *
 *   // Near selection:
 *   auto* toast = new QmlToast(this);
 *   toast->showNearRect(Level::Error, "No text found", selectionRect);
 */
class QmlToast : public QObject
{
    Q_OBJECT

public:
    enum class Level { Success = 0, Error = 1, Warning = 2, Info = 3 };

    static constexpr int kDefaultDurationMs = 2500;
    // Omitted durations follow the severity and the amount of text to read.
    static constexpr int kAutomaticDuration = -1;
    enum class Announcement { Default, Assertive };

    enum class AnchorMode {
        ScreenTopRight,    ///< Floating top-level window, top-right of screen
        ParentTopCenter,   ///< Centered at top of parent widget
        NearRect           ///< Centered above a given QRect
    };

    /**
     * @brief Get the screen-level toast singleton.
     */
    static QmlToast& screenToast();

    /**
     * @brief Create a parent-anchored toast.
     * @param parent The parent widget
     * @param shadowMargin Margin offset from parent edges
     */
    explicit QmlToast(QWidget* parent, int shadowMargin = 8);

    ~QmlToast() override;

    /**
     * @brief Show a toast message.
     */
    void showToast(Level level, const QString& title,
                   const QString& message = QString(), int durationMs = kAutomaticDuration,
                   Announcement announcement = Announcement::Default);

    /**
     * @brief Show a toast anchored near a specific rect.
     */
    void showNearRect(Level level, const QString& title,
                      const QRect& anchorRect, int durationMs = kAutomaticDuration);

    void setShadowMargin(int margin) { m_shadowMargin = margin; }

    // Call right before copying the screen for a capture. The screen toast is
    // excluded from screen copies where the platform can do that. Elsewhere a
    // toast still on screen is closed here, and the call then blocks for
    // kCaptureSettleDelayMs so the compositor presents a frame without it.
    // Returns at once when no toast is showing.
    static constexpr int kCaptureSettleDelayMs = 100;
    static void keepScreenToastOutOfCapture();
    static void keepScreenToastOutOfCapture(bool platformExcludesToast);

    static QRect preferredScreenGeometryForScreenToast(const QRect& activeWindowGeometry,
                                                       const QRect& cursorScreenGeometry,
                                                       const QRect& primaryScreenGeometry);
    static QPoint screenTopRightPositionForGeometry(const QRect& geometry,
                                                    const QSize& toastSize,
                                                    int margin);

private:
    /// Private constructor for screen-level singleton
    QmlToast();

private slots:
    void cleanupForShutdown();
    void hideNativeWindow();

private:
    void ensureView();
    bool closeNow();
    void destroyView();
    void setQmlProperties(Level level, const QString& title, const QString& message, int durationMs);
    void positionAndShow(Announcement announcement = Announcement::Default);
    void positionScreenTopRight();
    void positionParentTopCenter();
    void positionNearRect();

    // State
    AnchorMode m_anchorMode = AnchorMode::ScreenTopRight;
    AnchorMode m_defaultAnchorMode = AnchorMode::ScreenTopRight;
    int m_shadowMargin = 8;
    QRect m_anchorRect;
    bool m_isScreenLevel = false;

    // QML view
    QPointer<QQuickView> m_view;
    QPointer<QQuickItem> m_rootItem;
    QPointer<QWidget> m_parentWidget;
    quint64 m_generation = 0;
    bool m_shutdownCleanupStarted = false;

    // Layout constants (matching UnifiedToast)
    static constexpr int kScreenMargin = 20;
};

} // namespace SnapTray
