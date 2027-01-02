#pragma once

#include "WindowScrollBackend.h"
#include <QImage>

namespace SnapTray::mac {
enum class ManualBrowser { None, Safari, Chrome };

// A permanent scroll bar track is cut off on its side. Without one,
// edgeMargin is cut off on both sides. Manual browser capture also excludes
// shaded rows at the outer window edges.
QRect captureBounds(const QRect& viewport, const QRect& window, const QRect& gutter = {},
                    int edgeMargin = 0, ManualBrowser manual = ManualBrowser::None);
std::optional<ScrollCorners> measureCorners(const QImage& window, const QRect& cropPixels);
int stepSize(int height);
} // namespace SnapTray::mac
