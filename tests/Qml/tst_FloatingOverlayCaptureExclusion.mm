#include <QtTest/QtTest>
#include <QMenu>
#include <QQuickItem>
#include <QQuickView>
#include <QWidget>

#import <Cocoa/Cocoa.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <atomic>
#include <memory>

#include "RegionSelector.h"
#include "detection/RecognitionSession.h"
#include "pinwindow/PinHoverBar.h"
#include "qml/CanvasToolbarViewModel.h"
#include "qml/PinHoverBarViewModel.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlEmojiPickerPopup.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/QmlToast.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/ToolbarTooltipController.h"

namespace {

NSWindow* nsWindowForQWindow(QWindow* window)
{
    if (!window) {
        return nil;
    }

    NSView* view = reinterpret_cast<NSView*>(window->winId());
    if (!view) {
        return nil;
    }

    return [view window];
}

} // namespace

class tst_FloatingOverlayCaptureExclusion : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void testToolbarWindowExcludedFromCapture();
    void testOcrMenuAboveFloatingToolbar();
    void testSubToolbarWindowExcludedFromCapture();
    void testEmojiPickerWindowExcludedFromCapture();
    void testScreenToastExcludedFromCapture();
    void testPinHoverWindowsExcludedFromCapture();
    void testPinTooltipDiscoverableBeforeHover_data();
    void testPinTooltipDiscoverableBeforeHover();
    void testPinHoverWindowsStayOnDeactivate();
    void testRegionSelectorRestoresOrderedOutWindow();
};

void tst_FloatingOverlayCaptureExclusion::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("No screens available for floating overlay capture exclusion tests.");
    }
}

void tst_FloatingOverlayCaptureExclusion::testToolbarWindowExcludedFromCapture()
{
    CanvasToolbarViewModel viewModel;
    SnapTray::QmlFloatingToolbar toolbar(&viewModel);

    toolbar.show();
    QTRY_VERIFY(toolbar.isVisible());

    NSWindow* window = nsWindowForQWindow(toolbar.window());
    QVERIFY(window != nil);
    QCOMPARE((NSInteger)[window sharingType], (NSInteger)NSWindowSharingNone);
}

void tst_FloatingOverlayCaptureExclusion::testOcrMenuAboveFloatingToolbar()
{
    QWidget host;
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    [nsWindowForQWindow(host.windowHandle()) setLevel:kCGScreenSaverWindowLevel];

    RegionToolbarViewModel model(nullptr, true);
    SnapTray::QmlFloatingToolbar toolbar(&model);
    toolbar.setParentWidget(&host);
    toolbar.show();
    QTRY_VERIFY(toolbar.isVisible());
    NSWindow* bar = nsWindowForQWindow(toolbar.window());
    QVERIFY([bar level] > kCGScreenSaverWindowLevel);

    const RecognitionSession::Key key{1, 1, host.rect(), {}};
    RecognitionSession session(&host, [key] { return key; },
        [&host] { return QPixmap(host.size()); },
        [](const QPixmap&, const OCRCallback& done) { done({true, "hello"}); }, {});
    session.attach(&model, [] { return true; });
    session.requestText({});
    emit model.suggestionsRequested();

    QPointer<QMenu> menu = host.findChild<QMenu*>();
    QVERIFY(menu && menu->isVisible());
    QTRY_VERIFY(menu && menu->isVisible() &&
                [nsWindowForQWindow(menu->windowHandle()) level] > [bar level]);
}

void tst_FloatingOverlayCaptureExclusion::testSubToolbarWindowExcludedFromCapture()
{
    PinToolOptionsViewModel viewModel;
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);

    subToolbar.show();
    QTRY_VERIFY(subToolbar.isVisible());

    NSWindow* window = nsWindowForQWindow(subToolbar.window());
    QVERIFY(window != nil);
    QCOMPARE((NSInteger)[window sharingType], (NSInteger)NSWindowSharingNone);
}

void tst_FloatingOverlayCaptureExclusion::testEmojiPickerWindowExcludedFromCapture()
{
    SnapTray::QmlEmojiPickerPopup popup;

    popup.showAt(QRect(40, 40, 10, 10));
    QTRY_VERIFY(popup.isVisible());

    NSWindow* window = nsWindowForQWindow(popup.window());
    QVERIFY(window != nil);
    QCOMPARE((NSInteger)[window sharingType], (NSInteger)NSWindowSharingNone);
}

// A toast still on screen when Region Capture starts must not be in its frame.
void tst_FloatingOverlayCaptureExclusion::testScreenToastExcludedFromCapture()
{
    const QString title = QStringLiteral("Toast capture exclusion");
    SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Success, title);

    const auto toastWindow = [&title]() -> QQuickView* {
        const auto windows = QGuiApplication::topLevelWindows();
        for (QWindow* window : windows) {
            auto* view = qobject_cast<QQuickView*>(window);
            if (view && view->isVisible() && view->rootObject()
                && view->rootObject()->property("title").toString() == title) {
                return view;
            }
        }
        return nullptr;
    };
    QTRY_VERIFY_WITH_TIMEOUT(toastWindow() != nullptr, 1000);

    NSWindow* window = nsWindowForQWindow(toastWindow());
    QVERIFY(window != nil);
    QCOMPARE((NSInteger)[window sharingType], (NSInteger)NSWindowSharingNone);
}

// PR #241 review: the pin hover bar, value panel and tooltip are never captured.
void tst_FloatingOverlayCaptureExclusion::testPinHoverWindowsExcludedFromCapture()
{
    PinHoverBarViewModel viewModel;
    PinHoverBar bar(&viewModel, nullptr);

    const QList<WId> ids = bar.captureExclusionWindowIds();
    QCOMPARE(ids.size(), 3);
    for (QWindow* w : {bar.barWindow(), bar.panelWindow(), bar.tooltipWindow()}) {
        NSWindow* window = nsWindowForQWindow(w);
        QVERIFY(window != nil);
        QCOMPARE((NSInteger)[window sharingType], (NSInteger)NSWindowSharingNone);
    }
}

void tst_FloatingOverlayCaptureExclusion::testPinTooltipDiscoverableBeforeHover_data()
{
    QTest::addColumn<bool>("widgetOwner");
    QTest::newRow("hover-bar-icons") << false;
    QTest::newRow("live-indicator") << true;
}

void tst_FloatingOverlayCaptureExclusion::testPinTooltipDiscoverableBeforeHover()
{
    QFETCH(bool, widgetOwner);
    if (QGuiApplication::platformName() != "cocoa") QSKIP("Requires native Cocoa windows.");
    if (@available(macOS 14.4, *)) {
        PinHoverBarViewModel viewModel;
        PinHoverBar bar(&viewModel, nullptr);
        QWidget pin;
        SnapTray::ToolbarTooltipController liveTooltip;
        QWindow* tooltipWindow = nullptr;
        if (widgetOwner) {
            pin.winId();
            liveTooltip.setAssociatedWidget(&pin);
            tooltipWindow = liveTooltip.prepareCaptureExclusion(pin.windowHandle());
        } else {
            const QList<WId> ids = bar.captureExclusionWindowIds();
            QCOMPARE(ids.size(), 3);
            tooltipWindow = bar.tooltipWindow();
        }
        QVERIFY(tooltipWindow);
        NSWindow* tooltip = nsWindowForQWindow(tooltipWindow);
        QVERIFY(tooltip != nil);
        QVERIFY([tooltip windowNumber] > 0);
        QVERIFY(![tooltip hasShadow]);
        QVERIFY([tooltip ignoresMouseEvents]);

        struct Result {
            QSet<quintptr> windowIds;
            QString error;
            std::atomic<bool> done{false};
        };
        const auto result = std::make_shared<Result>();
        [SCShareableContent getCurrentProcessShareableContentWithCompletionHandler:
            ^(SCShareableContent* content, NSError* error) {
                if (error) result->error = QString::fromNSString(error.localizedDescription);
                for (SCWindow* window in content.windows) result->windowIds.insert(window.windowID);
                result->done = true;
            }];
        QTRY_VERIFY_WITH_TIMEOUT(result->done.load(), 10000);
        QVERIFY2(result->error.isEmpty(), qPrintable(result->error));
        QVERIFY2(result->windowIds.contains(static_cast<quintptr>([tooltip windowNumber])),
                 "Tooltip must be discoverable by SCK before the first hover");
    } else {
        QSKIP("Current-process SCK enumeration requires macOS 14.4.");
    }
}

// PR #241 review: Cocoa hides Qt::Tool windows when the app deactivates; the
// pin stays, so its hover bar and panel stay too.
void tst_FloatingOverlayCaptureExclusion::testPinHoverWindowsStayOnDeactivate()
{
    PinHoverBarViewModel viewModel;
    PinHoverBar bar(&viewModel, nullptr);
    const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
    bar.setPinGeometry(QRect(screen.topLeft() + QPoint(200, 200), QSize(480, 320)));
    bar.showNow();
    QVERIFY(bar.isBarVisible());
    viewModel.openPanel(PinHoverBarViewModel::ZoomPanel);
    QVERIFY(bar.isPanelVisible());
    for (QWindow* w : {bar.barWindow(), bar.panelWindow()}) {
        NSWindow* window = nsWindowForQWindow(w);
        QVERIFY(window != nil);
        QVERIFY(![window hidesOnDeactivate]);
    }
}

void tst_FloatingOverlayCaptureExclusion::testRegionSelectorRestoresOrderedOutWindow()
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        QSKIP("Requires native Cocoa window ordering");
    }
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    QVERIFY(screen);
    QPixmap frame(screen->size());
    frame.fill(Qt::darkCyan);
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.initializeForScreen(screen, frame);
    selector.show();
    NSWindow* window = nsWindowForQWindow(selector.windowHandle());
    QVERIFY(window);
    QTRY_VERIFY([window isVisible]);
    QVERIFY(![window hidesOnDeactivate]);
    const auto original = selector.backgroundPixmap().cacheKey();

    [window orderOut:nil];
    QVERIFY(![window isVisible]);
    QVERIFY(selector.isVisible());
    selector.restoreCaptureWindow();
    QTRY_VERIFY([window isVisible]);
    QCOMPARE(selector.backgroundPixmap().cacheKey(), original);

    selector.hide();
    selector.restoreCaptureWindow();
    QVERIFY(![window isVisible]);
}

QTEST_MAIN(tst_FloatingOverlayCaptureExclusion)
#include "tst_FloatingOverlayCaptureExclusion.moc"
