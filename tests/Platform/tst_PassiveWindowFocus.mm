#include <QtTest>
#include <QCursor>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QWidget>
#include <QWindow>
#include <QtQml/qqmlextensionplugin.h>

#include <memory>

#include "../Qml/ToolbarFrame.h"
#include "PinWindow.h"
#include "RecordingManager.h"
#include "capture/PostCaptureCard.h"
#include "pinwindow/PinHoverBar.h"
#include "qml/PinHoverBarViewModel.h"
#include "qml/QmlRecordingControlBar.h"
#include "qml/QmlToast.h"

#import <AppKit/AppKit.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

constexpr int kActivationSettleMs = 300;
constexpr int kClickStepMs = 60;

// Position in the window server's front-to-back list.
int depth(WId id)
{
    const CGWindowID wanted = static_cast<CGWindowID>([reinterpret_cast<NSView*>(id) window].windowNumber);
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

// The toast does not expose its window.
QWindow* windowShownSince(const QWindowList& before)
{
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (!before.contains(window) && window->isVisible()) {
            return window;
        }
    }
    return nullptr;
}

struct PointerRestorer
{
    const QPoint position = QCursor::pos();
    ~PointerRestorer() { QCursor::setPos(position); }
};

void postMouse(CGEventType type, const QPoint& position)
{
    CGEventRef event = CGEventCreateMouseEvent(nullptr, type, CGPointMake(position.x(), position.y()),
                                               kCGMouseButtonLeft);
    CGEventPost(kCGHIDEventTap, event);
    CFRelease(event);
    QTest::qWait(kClickStepMs);
}

void clickScreen(const QPoint& position)
{
    for (const CGEventType type : {kCGEventMouseMoved, kCGEventLeftMouseDown, kCGEventLeftMouseUp}) {
        postMouse(type, position);
    }
}

QPoint screenCenter(QQuickItem* item)
{
    return item->mapToGlobal(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}

bool isHovered(QQuickItem* button)
{
    for (QQuickItem* child : button->childItems()) {
        if (child->property("containsMouse").toBool()) {
            return true;
        }
    }
    return false;
}

} // namespace

// #532: windows that appear on their own must not take the keyboard from the
// app the user is working in. QWindow::raise() does that on macOS.
class tst_PassiveWindowFocus : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void hoverBarAndTooltip();
    void screenToast();
    void pinToast();
    void postCaptureCard();
    void recordingControlBarAndTooltip();
    void clickingRecordingControlsKeepsFocus();
    void recordingControlsHoverWhileInactive();
    void inactivePinShowsHoverBar();
    void pinHoverBarHoverWhileInactive();
    void postCaptureCardHoverWhileInactive();
    void countdownReturnsFocus_data();
    void countdownReturnsFocus();

private:
    std::unique_ptr<QWidget> m_pin;
};

void tst_PassiveWindowFocus::init()
{
    if (QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        QSKIP("Requires native Cocoa windows");
    }
    NSRunningApplication* other = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!other || [other isEqual:NSRunningApplication.currentApplication]) {
        QSKIP("Needs another app in front");
    }

    m_pin = std::make_unique<QWidget>();
    m_pin->setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
    m_pin->setAttribute(Qt::WA_MacAlwaysShowToolWindow);
    m_pin->setGeometry(300, 300, 320, 240);
    m_pin->show();

    [NSApp activateIgnoringOtherApps:YES];
    m_pin->activateWindow();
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
}

void tst_PassiveWindowFocus::cleanup()
{
    m_pin.reset();
}

void tst_PassiveWindowFocus::hoverBarAndTooltip()
{
    PinHoverBarViewModel viewModel;
    PinHoverBar bar(&viewModel, m_pin->windowHandle());
    bar.setPinGeometry(m_pin->geometry());
    bar.setPinVisible(true);

    bar.showNow();
    QVERIFY(bar.isBarVisible());
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    const int barDepth = depth(bar.barWindow()->winId());
    QVERIFY(barDepth >= 0 && barDepth < depth(m_pin->winId()));

    QVERIFY(QMetaObject::invokeMethod(&bar, "onIconHovered", Q_ARG(QString, QStringLiteral("Zoom")),
                                      Q_ARG(double, 0), Q_ARG(double, 0),
                                      Q_ARG(double, 24), Q_ARG(double, 24)));
    QTRY_VERIFY(bar.tooltipWindow() && bar.tooltipWindow()->isVisible());
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
}

void tst_PassiveWindowFocus::screenToast()
{
    const auto before = QGuiApplication::topLevelWindows();
    SnapTray::QmlToast::screenToast().showToast(SnapTray::QmlToast::Level::Success, QStringLiteral("Saved"));
    QTRY_VERIFY(windowShownSince(before));
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    // Qt reports a panel macOS hides from inactive apps as visible.
    QVERIFY(depth(windowShownSince(before)->winId()) >= 0);
}

void tst_PassiveWindowFocus::pinToast()
{
    SnapTray::QmlToast toast(m_pin.get());
    const auto before = QGuiApplication::topLevelWindows();
    toast.showToast(SnapTray::QmlToast::Level::Success, QStringLiteral("Copied"));
    QTRY_VERIFY(windowShownSince(before));
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    const int toastDepth = depth(windowShownSince(before)->winId());
    QVERIFY(toastDepth >= 0 && toastDepth < depth(m_pin->winId()));
}

void tst_PassiveWindowFocus::postCaptureCard()
{
    QPixmap pixmap(200, 100);
    pixmap.fill(Qt::darkCyan);
    PostCaptureCard card(pixmap, QGuiApplication::primaryScreen());
    QTRY_VERIFY(depth(card.winId()) >= 0);
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
}

void tst_PassiveWindowFocus::recordingControlBarAndTooltip()
{
    SnapTray::QmlRecordingControlBar bar;
    bar.show();
    QTRY_VERIFY(depth(bar.winId()) >= 0);
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);

    const auto before = QGuiApplication::topLevelWindows();
    QVERIFY(QMetaObject::invokeMethod(&bar, "onButtonHovered", Q_ARG(int, 0), Q_ARG(double, 0),
                                      Q_ARG(double, 0), Q_ARG(double, 24), Q_ARG(double, 24)));
    QTRY_VERIFY(windowShownSince(before));
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
}

// Only a click from the window server activates the app. An NSEvent sent inside
// the process does not.
void tst_PassiveWindowFocus::clickingRecordingControlsKeepsFocus()
{
    if (!CGPreflightPostEventAccess()) {
        QSKIP("Needs permission to post mouse events");
    }
    const auto before = QGuiApplication::topLevelWindows();
    SnapTray::QmlRecordingControlBar bar;
    connect(&bar, &SnapTray::QmlRecordingControlBar::pauseRequested, &bar, [&bar] { bar.setPaused(true); });
    connect(&bar, &SnapTray::QmlRecordingControlBar::resumeRequested, &bar, [&bar] { bar.setPaused(false); });
    QSignalSpy paused(&bar, &SnapTray::QmlRecordingControlBar::pauseRequested);
    QSignalSpy resumed(&bar, &SnapTray::QmlRecordingControlBar::resumeRequested);
    bar.show();
    bar.setPreparing(false);
    QTRY_VERIFY(depth(bar.winId()) >= 0);
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);

    auto* view = qobject_cast<QQuickView*>(windowShownSince(before));
    QVERIFY(view);
    QQuickItem* button = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("pauseResumeButton"));
    QVERIFY(button);
    const QPoint center = screenCenter(button);
    NSWindow* window = [reinterpret_cast<NSView*>(bar.winId()) window];

    const PointerRestorer restorePointer;
    clickScreen(center);
    QTRY_COMPARE(paused.count(), 1);
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    QVERIFY(!window.isKeyWindow);

    clickScreen(center);
    QTRY_COMPARE(resumed.count(), 1);
    QTest::qWait(kActivationSettleMs);
    QVERIFY(!NSApp.isActive);
    QVERIFY(!window.isKeyWindow);
}

// Qt drops pointer moves while the app is inactive, and these windows no longer
// activate it.
void tst_PassiveWindowFocus::recordingControlsHoverWhileInactive()
{
    if (!CGPreflightPostEventAccess()) {
        QSKIP("Needs permission to post mouse events");
    }
    auto before = QGuiApplication::topLevelWindows();
    SnapTray::QmlRecordingControlBar bar;
    bar.show();
    bar.setPreparing(false);
    QTRY_VERIFY(depth(bar.winId()) >= 0);
    auto* view = qobject_cast<QQuickView*>(windowShownSince(before));
    QVERIFY(view);
    auto* pause = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("pauseResumeButton"));
    auto* stop = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("stopButton"));
    QVERIFY(pause && stop);

    const PointerRestorer restorePointer;
    before = QGuiApplication::topLevelWindows();
    postMouse(kCGEventMouseMoved, screenCenter(pause));
    QTRY_VERIFY(isHovered(pause));
    QTRY_VERIFY(windowShownSince(before));
    QWindow* tooltip = windowShownSince(before);
    const QRect pauseTooltip = tooltip->geometry();

    postMouse(kCGEventMouseMoved, screenCenter(stop));
    QTRY_VERIFY(isHovered(stop) && !isHovered(pause));
    QTRY_VERIFY(tooltip->isVisible() && tooltip->geometry() != pauseTooltip);

    postMouse(kCGEventMouseMoved, view->geometry().topLeft() - QPoint(40, 40));
    QTRY_VERIFY(!isHovered(stop));
    QTRY_VERIFY(!tooltip->isVisible());
    QVERIFY(!NSApp.isActive);
}

void tst_PassiveWindowFocus::inactivePinShowsHoverBar()
{
    // Moving a real pin under the pointer also triggers AppKit's tracking area
    // on machines without permission to post mouse events.
    const bool canPost = CGPreflightPostEventAccess();
    const PointerRestorer restorePointer;
    QScreen* screen = QGuiApplication::screenAt(restorePointer.position);
    if (!screen || !screen->availableGeometry().contains(restorePointer.position))
        QSKIP("Needs a pointer over the desktop");
    const QRect area = screen->availableGeometry();
    m_pin->hide();
    QPixmap pixmap(480, 320);
    pixmap.fill(Qt::darkCyan);
    const QPoint outside = restorePointer.position.x() > area.center().x() ? area.topLeft()
        : area.topRight() - pixmap.rect().topRight();
    PinWindow pin(pixmap, outside, nullptr, false, false);
    pin.setAttribute(Qt::WA_ShowWithoutActivating);
    pin.showPreparedWindow();
    QTRY_VERIFY(depth(pin.winId()) >= 0);
    QVERIFY(!NSApp.isActive);
    if (pin.geometry().contains(restorePointer.position) || pin.geometry().contains(QCursor::pos()))
        QSKIP("Needs the pointer outside the initial pin");
    const auto hoverBar = [&pin] { return pin.findChild<PinHoverBar*>(); };
    QVERIFY(!hoverBar() || !hoverBar()->isBarVisible());

    if (canPost)
        postMouse(kCGEventMouseMoved, pin.geometry().center());
    else
        pin.move(QCursor::pos() - pin.rect().center());
    QTRY_VERIFY_WITH_TIMEOUT(hoverBar() && hoverBar()->isBarVisible(), 5 * PinHoverBar::kShowDelayMs);
    auto* bar = hoverBar();
    QTRY_VERIFY(depth(bar->barWindow()->winId()) >= 0);
    QVERIFY(!NSApp.isActive);
    if (canPost)
        postMouse(kCGEventMouseMoved, restorePointer.position);
    else
        pin.move(outside);
    QTRY_VERIFY(!bar->isBarVisible());
    QVERIFY(!NSApp.isActive);
}

void tst_PassiveWindowFocus::pinHoverBarHoverWhileInactive()
{
    if (!CGPreflightPostEventAccess()) {
        QSKIP("Needs permission to post mouse events");
    }
    PinHoverBarViewModel viewModel;
    PinHoverBar bar(&viewModel, m_pin->windowHandle());
    bar.setPinGeometry(m_pin->geometry());
    bar.setPinVisible(true);
    bar.showNow();
    QTRY_VERIFY(bar.isBarVisible() && depth(bar.barWindow()->winId()) >= 0);
    auto* view = qobject_cast<QQuickView*>(bar.barWindow());
    QVERIFY(SnapTray::Test::waitForToolbarFrame(view));
    auto* zoom = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("pinHoverZoom"));
    auto* annotate = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("pinHoverAnnotate"));
    auto* more = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("pinHoverMore"));
    QVERIFY(zoom && annotate && annotate->isVisible() && more);

    const PointerRestorer restorePointer;
    postMouse(kCGEventMouseMoved, screenCenter(zoom));
    QTRY_VERIFY(isHovered(zoom));
    // Native mouse moves may be coalesced. Drive the pointer over the
    // button until Qt has seen it, then check the tooltip independently.
    const auto moveOnto = [](QQuickItem* button) {
        return QTest::qWaitFor([&] {
            postMouse(kCGEventMouseMoved, screenCenter(button));
            return isHovered(button);
        });
    };
    QVERIFY(moveOnto(annotate));
    QTRY_VERIFY(bar.tooltipWindow() && bar.tooltipWindow()->isVisible());
    const QRect annotateTooltip = bar.tooltipWindow()->geometry();
    QVERIFY(moveOnto(more));
    QTRY_VERIFY(bar.tooltipWindow()->isVisible() && bar.tooltipWindow()->geometry() != annotateTooltip);
    postMouse(kCGEventMouseMoved, m_pin->geometry().center());
    QTRY_VERIFY(!bar.tooltipWindow()->isVisible());
    QTRY_VERIFY(!isHovered(zoom));
    QVERIFY(!NSApp.isActive);
}

// The card stays open while the pointer is on it.
void tst_PassiveWindowFocus::postCaptureCardHoverWhileInactive()
{
    if (!CGPreflightPostEventAccess()) {
        QSKIP("Needs permission to post mouse events");
    }
    QPixmap pixmap(200, 100);
    pixmap.fill(Qt::darkCyan);
    PostCaptureCard card(pixmap, QGuiApplication::primaryScreen());
    QTRY_VERIFY(depth(card.winId()) >= 0);

    const PointerRestorer restorePointer;
    postMouse(kCGEventMouseMoved, card.geometry().center());
    // Fail before the card closes and deletes itself.
    QTRY_VERIFY_WITH_TIMEOUT(card.underMouse(), 1000);
    postMouse(kCGEventMouseMoved, card.geometry().topLeft() - QPoint(40, 40));
    QTRY_VERIFY(!card.underMouse());
    QVERIFY(!NSApp.isActive);
}

void tst_PassiveWindowFocus::countdownReturnsFocus_data()
{
    QTest::addColumn<bool>("cancelled");
    QTest::newRow("finished") << false;
    QTest::newRow("cancelled") << true;
}

// The countdown needs the keyboard for Esc. The recording after it does not.
void tst_PassiveWindowFocus::countdownReturnsFocus()
{
    QFETCH(bool, cancelled);
    const pid_t other = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
    RecordingManager manager;
    manager.m_targetScreen = QGuiApplication::primaryScreen();
    manager.m_recordingRegion = QGuiApplication::primaryScreen()->geometry();
    manager.m_countdownSeconds = 10;
    manager.setState(RecordingManager::State::Preparing);
    manager.m_controlBar = new SnapTray::QmlRecordingControlBar(&manager);
    manager.m_controlBar->show();

    manager.startCountdown();
    QTRY_VERIFY(NSApp.isActive);
    QTest::qWait(kActivationSettleMs);
    if (cancelled) {
        manager.onCountdownCancelled();
    } else {
        manager.startRecordingAfterCountdown();
        QCOMPARE(manager.state(), RecordingManager::State::Recording);
    }
    QTRY_VERIFY(!NSApp.isActive);
    QTest::qWait(kActivationSettleMs);
    QCOMPARE(NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier, other);
    manager.cancelRecording();
}

QTEST_MAIN(tst_PassiveWindowFocus)
#include "tst_PassiveWindowFocus.moc"
