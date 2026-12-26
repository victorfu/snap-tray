#pragma once

class QKeyEvent;
class QQuickItem;

namespace SnapTray {
class QmlFloatingSubToolbar;
class ToolbarOverflowPopup;

// The widget keeps native focus. These two nonactivating surfaces share one
// Tab sequence: options, main toolbar, then back to the host.
namespace ToolbarNavigation {
bool active(QQuickItem* item);
void clear(QQuickItem* item);
bool route(QKeyEvent* event, QQuickItem* main, ToolbarOverflowPopup* overflow,
           QmlFloatingSubToolbar* options);
}
} // namespace SnapTray
