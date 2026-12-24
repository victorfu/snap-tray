#pragma once

#include "PlatformFeatures.h"

#include <QGuiApplication>
#include <QQuickView>
#include <QtTest/QTest>

namespace SnapTray::Test {

// Invoking a QML action directly does not give the preview keyboard focus.
inline bool activatePreviewForKeys(QQuickView* view)
{
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == QStringLiteral("cocoa") && !view->isActive())
        PlatformFeatures::activateApp();
#endif
    view->requestActivate();
    return QTest::qWaitFor([view] {
        return QGuiApplication::focusWindow() == view && view->isActive() && view->activeFocusItem();
    });
}

} // namespace SnapTray::Test
