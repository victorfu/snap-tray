#pragma once

#include "WindowScrollBackend.h"
#include <QImage>

namespace SnapTray::mac {
// A permanent scroll bar track is cut off on its side. Without one,
// edgeMargin is cut off on both sides. One point is always cut off at
// the top and bottom.
QRect captureBounds(const QRect& viewport, const QRect& window, const QRect& gutter = {},
                    int edgeMargin = 0);
std::optional<ScrollCorners> measureCorners(const QImage& window, const QRect& cropPixels);
int stepSize(int height);
} // namespace SnapTray::mac
