#pragma once

#include <QVariantList>

class QKeyEvent;
class RegionControlViewModel;
class QQuickItem;

namespace SnapTray {
class QmlFloatingSubToolbar;
class ToolbarOverflowPopup;

// The widget keeps native focus. Tab visits visible groups in order:
// options, main toolbar, region controls, then back to the host.
namespace ToolbarNavigation {
bool active(QQuickItem* item);
void clear(QQuickItem* item);
void setButtons(QQuickItem* item, const QVariantList& visible, const QVariantList& overflow);
bool route(QKeyEvent* event, QQuickItem* main, ToolbarOverflowPopup* overflow,
           QmlFloatingSubToolbar* options, RegionControlViewModel* region = nullptr);
}
} // namespace SnapTray
