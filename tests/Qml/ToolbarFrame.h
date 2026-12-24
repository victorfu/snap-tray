#pragma once

#include <QQuickWindow>
#include <QSignalSpy>
#include <QtTest/QTest>

namespace SnapTray::Test {

// Exposure can still describe the previous show when a popup is reopened.
// Wait for the new delegates and their hit regions to reach a rendered frame.
inline bool waitForToolbarFrame(QQuickWindow* window)
{
    if (!window || !QTest::qWaitForWindowExposed(window)) {
        qWarning() << "Toolbar window not exposed" << window;
        return false;
    }
    QSignalSpy frames(window, &QQuickWindow::frameSwapped);
    window->update();
    if (!QTest::qWaitFor([&] { return !frames.isEmpty(); })) {
        qWarning() << "No toolbar frame" << window << window->isVisible() << window->isExposed();
        return false;
    }
    return true;
}

} // namespace SnapTray::Test
