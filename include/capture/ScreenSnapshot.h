#ifndef SCREENSNAPSHOT_H
#define SCREENSNAPSHOT_H

#include <QImage>
#include <QPixmap>

class QScreen;

namespace snaptray::capture {

QPixmap captureScreenSnapshot(QScreen* screen);

// Global logical bounds on one screen. The returned image carries the
// measured device scale. Reject partial regions instead of padding them.
QImage captureScreenRegionSnapshot(QScreen* screen, const QRect& bounds);

} // namespace snaptray::capture

#endif // SCREENSNAPSHOT_H
