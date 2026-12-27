#pragma once

#include "WindowScrollBackend.h"
#include <QImage>

namespace SnapTray::mac {
QRect captureBounds(const QRect& viewport, const QRect& window, const QRect& gutter = {});
std::optional<ScrollCorners> measureCorners(const QImage& window, const QRect& cropPixels);
int stepSize(int height);
} // namespace SnapTray::mac
