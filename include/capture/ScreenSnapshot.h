#ifndef SCREENSNAPSHOT_H
#define SCREENSNAPSHOT_H

#include <QImage>
#include <QPixmap>
#include <QPointer>
#include <QScreen>

#include <future>

#ifdef Q_OS_MACOS
struct CGImage;
#endif

namespace snaptray::capture {

#ifdef Q_OS_MACOS
// Preserve the source color profile for comparisons with screen snapshots.
QImage fromWindowSnapshot(CGImage* image);
#endif

QPixmap captureScreenSnapshot(QScreen* screen);

// A frame of one screen that may still be copying. Windows copies the desktop
// on a worker, because the copy mostly waits on the graphics driver and the
// GUI thread can create its (still hidden) windows meanwhile. Other platforms
// finish the copy in the constructor. Until take() returns, do not show, hide
// or move anything that belongs in the frame, and do not run an event loop.
class PendingScreenSnapshot
{
public:
    explicit PendingScreenSnapshot(QScreen* screen);
    explicit PendingScreenSnapshot(const QPixmap& snapshot);

    bool isReady() const;
    QPixmap take();

private:
    QPointer<QScreen> m_screen;
    QPixmap m_snapshot;
    std::future<QImage> m_image;
};

// Global logical bounds on one screen. The returned image carries the
// measured device scale. Reject partial regions instead of padding them.
QImage captureScreenRegionSnapshot(QScreen* screen, const QRect& bounds);

} // namespace snaptray::capture

#endif // SCREENSNAPSHOT_H
