#include <QtTest>
#include <QWidget>
#include <QWindow>
#include <QtQml/qqmlextensionplugin.h>

#include "pinwindow/PinHoverBar.h"
#include "qml/PinHoverBarViewModel.h"

#import <AppKit/AppKit.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

constexpr int kActivationSettleMs = 300;

NSWindow* nativeWindow(QWindow* window)
{
    return [reinterpret_cast<NSView*>(window->winId()) window];
}

// Position in the window server's front-to-back list.
int depth(QWindow* window)
{
    const CGWindowID wanted = static_cast<CGWindowID>(nativeWindow(window).windowNumber);
    NSArray* windows = [(NSArray*)CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly, kCGNullWindowID)
        autorelease];
    int index = 0;
    for (NSDictionary* info in windows) {
        if ([info[(NSString*)kCGWindowNumber] unsignedIntValue] == wanted) {
            return index;
        }
        ++index;
    }
    return -1;
}

} // namespace

// #532: a capture that ends with the pointer on a pin hands focus back to the
// previous app, and the hover bar shows up right after that.
class tst_PinHoverBarFocus : public QObject
{
    Q_OBJECT

private slots:
    void hoverWindowsLeaveFocusWithOtherApp();
};

void tst_PinHoverBarFocus::hoverWindowsLeaveFocusWithOtherApp()
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        QSKIP("Requires native Cocoa windows");
    }
    NSRunningApplication* other = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!other || [other isEqual:NSRunningApplication.currentApplication]) {
        QSKIP("Needs another app in front");
    }

    QWidget pin;
    pin.setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    pin.setAttribute(Qt::WA_MacAlwaysShowToolWindow);
    pin.setGeometry(300, 300, 320, 240);
    pin.show();
    PinHoverBarViewModel viewModel;
    PinHoverBar bar(&viewModel, pin.windowHandle());
    bar.setPinGeometry(pin.geometry());
    bar.setPinVisible(true);

    [NSApp activateIgnoringOtherApps:YES];
    pin.activateWindow();
    if (!QTest::qWaitFor([] { return bool(NSApp.isActive); })) {
        QSKIP("Could not activate the test app");
    }
    [NSApp yieldActivationToApplication:other];
    [other activateFromApplication:NSRunningApplication.currentApplication options:0];
    if (!QTest::qWaitFor([] { return !NSApp.isActive; })) {
        QSKIP("Could not hand focus to another app");
    }
    QTest::qWait(kActivationSettleMs);
    if (NSApp.isActive) {
        QSKIP("Another app did not keep focus");
    }

    bar.showNow();
    QVERIFY(bar.isBarVisible());
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    const int barDepth = depth(bar.barWindow());
    QVERIFY(barDepth >= 0 && barDepth < depth(pin.windowHandle()));

    QVERIFY(QMetaObject::invokeMethod(&bar, "onIconHovered", Q_ARG(QString, QStringLiteral("Zoom")),
                                      Q_ARG(double, 0), Q_ARG(double, 0),
                                      Q_ARG(double, 24), Q_ARG(double, 24)));
    QTRY_VERIFY(bar.tooltipWindow() && bar.tooltipWindow()->isVisible());
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
}

QTEST_MAIN(tst_PinHoverBarFocus)
#include "tst_PinHoverBarFocus.moc"
