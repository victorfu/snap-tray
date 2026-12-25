#pragma once

#include <QRect>

namespace SnapTray::mac {
QRect captureBounds(const QRect& viewport, const QRect& window);
int stepSize(int height);
} // namespace SnapTray::mac
