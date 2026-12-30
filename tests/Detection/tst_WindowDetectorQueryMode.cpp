#include <QtTest/QtTest>

#include <algorithm>
#include <optional>
#include <QCursor>
#include <QGuiApplication>
#include <QScreen>

#include "WindowDetector.h"
#ifdef Q_OS_WIN
#include "platform/WindowElementProbe_win.h"
#endif
#include "capture/ICaptureEngine.h"
#include "../../src/WindowDetectorWinFilters.h"

#ifdef Q_OS_LINUX
#include <QByteArray>
#include <QtGui/qguiapplication_platform.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

namespace {

QRect clampRectToScreen(const QRect& screenRect, const QPoint& center, const QSize& size)
{
    if (!screenRect.isValid() || size.isEmpty()) {
        return {};
    }

    const int maxX = screenRect.right() - size.width() + 1;
    const int maxY = screenRect.bottom() - size.height() + 1;
    const int x = qBound(screenRect.left(), center.x() - size.width() / 2, maxX);
    const int y = qBound(screenRect.top(), center.y() - size.height() / 2, maxY);
    return QRect(QPoint(x, y), size);
}

DetectedElement makeElement(
    const QRect& bounds,
    int layer = 0,
    ElementType elementType = ElementType::Window)
{
    DetectedElement element;
    element.bounds = bounds;
    element.windowTitle = QStringLiteral("test");
    element.ownerApp = QStringLiteral("SnapTrayTests");
    element.windowLayer = layer;
    element.windowId = static_cast<uint32_t>(layer + 1);
    element.elementType = elementType;
    element.ownerPid = 4242;
    return element;
}

class TestWindowDetector final : public WindowDetector
{
public:
    using WindowDetector::WindowDetector;

    mutable int childQueryCount = 0;
    std::optional<DetectedElement> childResult;

protected:
    std::optional<DetectedElement> detectChildElementAt(
        const QPoint& screenPos,
        const DetectedElement& topWindow,
        size_t topLevelIndex) const override
    {
        Q_UNUSED(screenPos);
        Q_UNUSED(topWindow);
        Q_UNUSED(topLevelIndex);
        ++childQueryCount;
        return childResult;
    }
};

} // namespace

class tst_WindowDetectorQueryMode : public QObject
{
    Q_OBJECT

private slots:
#ifdef Q_OS_WIN
    void testWindowsRefreshPublishesOnlyLatestSnapshot();
    void testWindowsRapidCachedCrossings();
    void testWindowsMenuSurvivesQueryUpgrade();
    void testWindowsScreenChangeInvalidatesRefresh();
    void testWindowsInvalidElementTargetFallsBack();
#endif
    void testTopLevelOnlySkipsChildQuery();
    void testVisibleTopLevelRegionExcludesFrontWindows();
    void testTopLevelCacheDoesNotPretendChildControlsAreReady();
    void testTopLevelSnapshotOnlyAfterTopLevelRefresh();
    void testIncludeChildControlsUsesChildQuery();
    void testContextMenuPrefersTopLevelBounds();
    void testQueryUpgradePreservesMissingTopLevelElements();
    void testQueryUpgradeDoesNotDuplicateMatchingTopLevelElements();
#ifdef Q_OS_MACOS
    void testMacRefreshRequestInvalidatesPreviousWork();
    void testMacChildCacheRejectsDifferentWindow();
#endif
    void testWindowsModernUiRecognizesOnlyImeAndTooltipClasses();
    void testWindowsModernUiDoesNotMaskStyleOrOwnerClassification();
    void testLinuxX11TopLevelWindowDetectionFindsVisibleWindow();
};

#ifdef Q_OS_WIN
void tst_WindowDetectorQueryMode::testWindowsMenuSurvivesQueryUpgrade()
{
    using Mode = WindowDetector::QueryMode;
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const auto center = screen->geometry().center();
    auto app = makeElement(screen->geometry());
    auto pane = makeElement(QRect(center - QPoint(100, 100), QSize(200, 200)), 1);
    auto menu = makeElement(QRect(center - QPoint(40, 40), QSize(80, 80)), 0, ElementType::ContextMenu);
    menu.windowId = 3;
    auto submenu = makeElement(QRect(center, QSize(60, 60)), 0, ElementType::PopupMenu);
    submenu.windowId = 4;
    WindowDetector detector;
    detector.setScreen(screen);
    detector.m_enabled = detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_cacheQueryMode = Mode::IncludeChildControls;
    detector.m_windowCache = {app, pane};
    WindowDetector::mergePreservedTopLevelElements(detector.m_windowCache, {submenu, menu, app},
        Mode::TopLevelOnly, screen, Mode::IncludeChildControls, screen);
    const auto hit = [&](QPoint point) {
        const auto target = detector.detectWindowAt(point);
        return target ? target->windowId : 0U;
    };
    QCOMPARE(hit(center + QPoint(80, 80)), pane.windowId);
    QCOMPARE(hit(center - QPoint(10, 10)), menu.windowId);
    QCOMPARE(hit(center + QPoint(10, 10)), submenu.windowId);
}

void tst_WindowDetectorQueryMode::testWindowsRapidCachedCrossings()
{
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    WindowDetector detector;
    detector.setScreen(screen);
    detector.m_cacheScreen = screen;
    detector.m_cacheReady = true;
    detector.m_cacheQueryMode = WindowDetector::QueryMode::IncludeChildControls;
    constexpr int windows = 4;
    constexpr int children = 50;
    const QSize cell(screen->geometry().width() / windows, screen->geometry().height() / children);
    QVERIFY(!cell.isEmpty());
    const auto origin = screen->geometry().topLeft();
    for (int i = 0; i < windows; ++i) {
        const QRect parent(origin + QPoint(i * cell.width(), 0), QSize(cell.width(), children * cell.height()));
        detector.m_windowCache.push_back(makeElement(parent));
        for (int j = 0; j < children; ++j) {
            detector.m_windowCache.push_back(makeElement(QRect(parent.topLeft() + QPoint(0, j * cell.height()), cell), 1));
        }
    }
    using Mode = WindowDetector::QueryMode;
    for (auto mode : {Mode::TopLevelOnly, Mode::IncludeChildControls}) {
        QList<qint64> times;
        constexpr int samples = 5000;
        times.reserve(samples);
        for (int i = 0; i < samples; ++i) {
            const int column = i % windows;
            const int row = (i / windows) % children;
            const auto point = origin + QPoint(column * cell.width(), row * cell.height());
            QElapsedTimer timer;
            timer.start();
            const auto hit = detector.detectWindowAt(point, mode);
            times.append(timer.nsecsElapsed());
            QVERIFY(hit);
            const int index = column * (children + 1) + (mode == Mode::TopLevelOnly ? 0 : row + 1);
            QCOMPARE(hit->bounds, detector.m_windowCache[index].bounds);
        }
#ifndef QT_DEBUG
        std::sort(times.begin(), times.end());
        qInfo() << (mode == Mode::TopLevelOnly ? "window" : "child")
                << "cached lookup ns n p50 p95 max" << samples << times[samples / 2 - 1]
                << times[samples * 95 / 100 - 1] << times.last();
#endif
    }
}

void tst_WindowDetectorQueryMode::testWindowsRefreshPublishesOnlyLatestSnapshot()
{
    WindowDetector detector;
    detector.setScreen(QGuiApplication::primaryScreen());
    QSignalSpy ready(&detector, &WindowDetector::windowListReady);
    using Mode = WindowDetector::QueryMode;
    detector.refreshWindowListAsync(Mode::TopLevelOnly);
    QVERIFY(!detector.isRefreshComplete());
    QVERIFY(!detector.isWindowCacheReady());
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(detector.isWindowCacheReady());
    detector.refreshWindowListAsync(Mode::IncludeChildControls);
    QVERIFY(detector.isWindowCacheReady());
    QVERIFY(!detector.isWindowCacheReady(Mode::IncludeChildControls));
    detector.refreshWindowListAsync(Mode::TopLevelOnly);
    QTRY_COMPARE(ready.size(), 2);
    QTRY_VERIFY(detector.findChildren<QFutureWatcherBase*>().isEmpty());
    QCOMPARE(ready.size(), 2);
    QVERIFY(detector.isRefreshComplete());
    QVERIFY(detector.isWindowCacheReady());
    QVERIFY(!detector.isWindowCacheReady(Mode::IncludeChildControls));
}

void tst_WindowDetectorQueryMode::testWindowsScreenChangeInvalidatesRefresh()
{
    WindowDetector detector;
    detector.setScreen(QGuiApplication::primaryScreen());
    QSignalSpy ready(&detector, &WindowDetector::windowListReady);
    detector.refreshWindowListAsync();
    detector.setScreen(nullptr);
    QTRY_VERIFY(detector.findChildren<QFutureWatcherBase*>().isEmpty());
    QVERIFY(ready.isEmpty());
    QVERIFY(detector.isRefreshComplete());
    QVERIFY(!detector.isWindowCacheReady());
}

void tst_WindowDetectorQueryMode::testWindowsInvalidElementTargetFallsBack()
{
    QVERIFY(snaptray::platform::probeWindowElement(0, 0, QPoint()).isEmpty());
}
#endif

void tst_WindowDetectorQueryMode::testVisibleTopLevelRegionExcludesFrontWindows()
{
    TestWindowDetector detector;
    const auto front = makeElement(QRect(0, 0, 100, 100));
    const auto target = makeElement(QRect(50, 50, 200, 200));
    const auto behind = makeElement(QRect(120, 120, 200, 200));
    detector.m_windowCache = {front, target, behind};
#ifdef Q_OS_MACOS
    // A higher Core Graphics layer wins even if it occurs later in the cache.
    detector.m_windowCache.push_back(makeElement(QRect(210, 210, 40, 40), 3));
#else
    detector.m_windowCache.insert(detector.m_windowCache.begin() + 1,
                                  makeElement(QRect(120, 120, 40, 40), 1));
#endif
    const auto region = detector.visibleTopLevelRegion(target);
    QVERIFY(!region.contains(QPoint(80, 80)));
    QVERIFY(region.contains(QPoint(130, 130)));
#ifdef Q_OS_MACOS
    QVERIFY(!region.contains(QPoint(220, 220)));
#endif
}

void tst_WindowDetectorQueryMode::testTopLevelOnlySkipsChildQuery()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector query mode test.");
    }

    const QRect topBounds = clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(220, 160));
    const QPoint hitPoint = topBounds.center();

    TestWindowDetector detector;
    detector.m_enabled = true;
    detector.setScreen(screen);
    detector.m_refreshComplete = true;
    detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_windowCache = {makeElement(topBounds)};
    detector.childResult = makeElement(QRect(hitPoint.x() - 20, hitPoint.y() - 15, 40, 30), 1);

    const auto result = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::TopLevelOnly);

    QVERIFY(result.has_value());
    QCOMPARE(result->bounds, topBounds);
    QCOMPARE(detector.childQueryCount, 0);
}

void tst_WindowDetectorQueryMode::testTopLevelCacheDoesNotPretendChildControlsAreReady()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector cache readiness test.");
    }

    const QRect topBounds = clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(220, 160));
    const QPoint hitPoint = topBounds.center();
    TestWindowDetector detector;
    detector.m_enabled = true;
    detector.setScreen(screen);
    detector.m_refreshComplete = true;
    detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_cacheQueryMode = WindowDetector::QueryMode::TopLevelOnly;
    detector.m_windowCache = {makeElement(topBounds)};
    detector.childResult = makeElement(QRect(hitPoint.x() - 20, hitPoint.y() - 15, 40, 30), 1);

    QVERIFY(detector.isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly));
    QVERIFY(!detector.isWindowCacheReady(WindowDetector::QueryMode::IncludeChildControls));

    const auto result = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::IncludeChildControls);

    QVERIFY(result.has_value());
    QCOMPARE(result->bounds, topBounds);
    QCOMPARE(detector.childQueryCount, 0);
}

void tst_WindowDetectorQueryMode::testTopLevelSnapshotOnlyAfterTopLevelRefresh()
{
    TestWindowDetector detector;
    QVERIFY(detector.topLevelWindowsSnapshot().empty()); // nothing cached yet

    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen != nullptr);
    detector.setScreen(screen);
    detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_cacheQueryMode = WindowDetector::QueryMode::TopLevelOnly;
    detector.m_windowCache = {makeElement(QRect(0, 0, 100, 100), 0), makeElement(QRect(50, 50, 100, 100), 3)};
    const auto snapshot = detector.topLevelWindowsSnapshot();
    QCOMPARE(snapshot.size(), size_t(2));
    QCOMPARE(snapshot[1].windowLayer, 3);

    // A cache that also holds child controls is not a top-level snapshot.
    detector.m_cacheQueryMode = WindowDetector::QueryMode::IncludeChildControls;
    QVERIFY(detector.topLevelWindowsSnapshot().empty());
}

void tst_WindowDetectorQueryMode::testIncludeChildControlsUsesChildQuery()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector query mode test.");
    }

    const QRect topBounds = clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(220, 160));
    const QPoint hitPoint = topBounds.center();
    const QRect childBounds = QRect(hitPoint.x() - 24, hitPoint.y() - 18, 48, 36);

    TestWindowDetector detector;
    detector.m_enabled = true;
    detector.setScreen(screen);
    detector.m_refreshComplete = true;
    detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_cacheQueryMode = WindowDetector::QueryMode::IncludeChildControls;
    detector.m_windowCache = {makeElement(topBounds)};
    detector.childResult = makeElement(childBounds, 1);

    const auto result = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::IncludeChildControls);

    QVERIFY(result.has_value());
    QCOMPARE(result->bounds, childBounds);
    QCOMPARE(detector.childQueryCount, 1);
}

void tst_WindowDetectorQueryMode::testContextMenuPrefersTopLevelBounds()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector query mode test.");
    }

    const QRect topBounds = clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(220, 260));
    const QPoint hitPoint = topBounds.center();
    const QRect rowBounds = QRect(hitPoint.x() - 100, hitPoint.y() - 12, 200, 24);

    TestWindowDetector detector;
    detector.m_enabled = true;
    detector.setScreen(screen);
    detector.m_refreshComplete = true;
    detector.m_cacheReady = true;
    detector.m_cacheScreen = screen;
    detector.m_cacheQueryMode = WindowDetector::QueryMode::IncludeChildControls;
    detector.m_windowCache = {makeElement(topBounds, 100, ElementType::ContextMenu)};
    detector.childResult = makeElement(rowBounds, 101);

    const auto result = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::IncludeChildControls);

    QVERIFY(result.has_value());
    QCOMPARE(result->bounds, topBounds);
    QCOMPARE(result->elementType, ElementType::ContextMenu);
    QCOMPARE(detector.childQueryCount, 0);
}

void tst_WindowDetectorQueryMode::testQueryUpgradePreservesMissingTopLevelElements()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector query mode test.");
    }

    const QRect appBounds = clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(320, 240));
    const QRect popupBounds = clampRectToScreen(
        screen->geometry(),
        QPoint(screen->geometry().center().x(), screen->geometry().top() + 80),
        QSize(260, 180));

    std::vector<DetectedElement> newCache{makeElement(appBounds, 0, ElementType::Window)};
    DetectedElement preservedPopup = makeElement(popupBounds, 27, ElementType::StatusBarItem);
    preservedPopup.windowId = 777;
    preservedPopup.ownerPid = 5150;

    WindowDetector::mergePreservedTopLevelElements(
        newCache,
        {preservedPopup},
        WindowDetector::QueryMode::TopLevelOnly,
        screen,
        WindowDetector::QueryMode::IncludeChildControls,
        screen);

    QCOMPARE(newCache.size(), size_t(2));
    QVERIFY(std::any_of(
        newCache.cbegin(),
        newCache.cend(),
        [&popupBounds](const DetectedElement& element) {
            return element.bounds == popupBounds &&
                   element.elementType == ElementType::StatusBarItem;
        }));
}

void tst_WindowDetectorQueryMode::testQueryUpgradeDoesNotDuplicateMatchingTopLevelElements()
{
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
    if (!screen) {
        QSKIP("No screen available for WindowDetector query mode test.");
    }

    const QRect popupBounds = clampRectToScreen(
        screen->geometry(),
        QPoint(screen->geometry().center().x(), screen->geometry().top() + 80),
        QSize(260, 180));

    DetectedElement preservedPopup = makeElement(popupBounds, 27, ElementType::StatusBarItem);
    preservedPopup.windowId = 777;
    preservedPopup.ownerPid = 5150;

    DetectedElement livePopup = makeElement(popupBounds.adjusted(2, 1, 2, 1), 27, ElementType::StatusBarItem);
    livePopup.windowId = 0;
    livePopup.ownerPid = 5150;

    std::vector<DetectedElement> newCache{livePopup};

    WindowDetector::mergePreservedTopLevelElements(
        newCache,
        {preservedPopup},
        WindowDetector::QueryMode::TopLevelOnly,
        screen,
        WindowDetector::QueryMode::IncludeChildControls,
        screen);

    QCOMPARE(newCache.size(), size_t(1));
    QCOMPARE(newCache.front().bounds, livePopup.bounds);
    QCOMPARE(newCache.front().ownerPid, livePopup.ownerPid);
}

#ifdef Q_OS_MACOS
void tst_WindowDetectorQueryMode::testMacChildCacheRejectsDifferentWindow()
{
    WindowDetector detector;
    detector.m_accessibilityPromptRequested = true; // Never prompt during tests.
    auto window = makeElement(QRect(0, 0, 100, 100));
    window.ownerPid = QCoreApplication::applicationPid();
    detector.m_axCache = window;
    detector.m_axCacheWindowId = window.windowId;
    detector.m_axCacheTimer.start();
    ++window.windowId;
    detector.detectChildElementAt(window.bounds.center(), window, 0);
    QVERIFY(!detector.m_axCacheTimer.isValid() || detector.m_axCacheWindowId == window.windowId);
}

void tst_WindowDetectorQueryMode::testMacRefreshRequestInvalidatesPreviousWork()
{
    WindowDetector detector;

    const auto firstRequest = detector.beginRefreshRequest();
    QVERIFY(firstRequest.cancelled);
    QVERIFY(!firstRequest.cancelled->load(std::memory_order_acquire));

    const auto secondRequest = detector.beginRefreshRequest();
    QVERIFY(secondRequest.cancelled);
    QVERIFY(firstRequest.cancelled->load(std::memory_order_acquire));
    QVERIFY(!secondRequest.cancelled->load(std::memory_order_acquire));
    QVERIFY(secondRequest.id > firstRequest.id);
    QCOMPARE(detector.m_refreshRequestId.load(), secondRequest.id);
    QCOMPARE(detector.m_refreshCancellationToken, secondRequest.cancelled);
}
#endif

void tst_WindowDetectorQueryMode::testWindowsModernUiRecognizesOnlyImeAndTooltipClasses()
{
    using namespace WindowDetectorWinFilters;

    for (const std::wstring_view className : {
             std::wstring_view(L"IME"),
             std::wstring_view(L"MSCTFIME UI"),
             std::wstring_view(L"tooltips_class32")}) {
        TopLevelWindowTraits traits;
        traits.className = className;
        traits.modernUiEnabled = true;
        QCOMPARE(classifyTopLevelWindow(traits), TopLevelWindowKind::PopupMenu);
    }

    TopLevelWindowTraits ordinaryWindow;
    ordinaryWindow.className = L"Chrome_WidgetWin_1";
    ordinaryWindow.modernUiEnabled = true;
    QCOMPARE(classifyTopLevelWindow(ordinaryWindow), TopLevelWindowKind::Window);
}

void tst_WindowDetectorQueryMode::testWindowsModernUiDoesNotMaskStyleOrOwnerClassification()
{
    using namespace WindowDetectorWinFilters;

    TopLevelWindowTraits traits;
    traits.className = L"Chrome_WidgetWin_1";
    traits.modernUiEnabled = true;
    traits.toolWindow = true;
    QCOMPARE(classifyTopLevelWindow(traits), TopLevelWindowKind::ToolWindow);

    traits.toolWindow = false;
    traits.modalFrame = true;
    QCOMPARE(classifyTopLevelWindow(traits), TopLevelWindowKind::Dialog);

    traits.modalFrame = false;
    traits.hasOwner = true;
    QCOMPARE(classifyTopLevelWindow(traits), TopLevelWindowKind::Dialog);

    traits.className = L"ComboLBox";
    QCOMPARE(classifyTopLevelWindow(traits), TopLevelWindowKind::PopupMenu);
}

void tst_WindowDetectorQueryMode::testLinuxX11TopLevelWindowDetectionFindsVisibleWindow()
{
#ifndef Q_OS_LINUX
    QSKIP("Linux X11 window detection is only tested on Linux.");
#else
    if (QGuiApplication::platformName() != QStringLiteral("xcb")) {
        QSKIP("Linux window detection currently supports X11/xcb only.");
    }

    auto* x11Application = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!x11Application || !x11Application->display()) {
        QSKIP("No X11 display available for window detection test.");
    }

    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        QSKIP("No screen available for Linux window detection test.");
    }

    const QRect testBounds =
        clampRectToScreen(screen->geometry(), screen->geometry().center(), QSize(260, 180));
    if (!testBounds.isValid()) {
        QSKIP("Screen geometry is too small for Linux window detection test.");
    }

    Display* display = x11Application->display();
    const int defaultScreen = DefaultScreen(display);
    const ::Window rootWindow = RootWindow(display, defaultScreen);
    const ::Window testWindow = XCreateSimpleWindow(
        display,
        rootWindow,
        testBounds.x(),
        testBounds.y(),
        static_cast<unsigned int>(testBounds.width()),
        static_cast<unsigned int>(testBounds.height()),
        0,
        BlackPixel(display, defaultScreen),
        WhitePixel(display, defaultScreen));
    QVERIFY(testWindow != 0);

    struct WindowGuard
    {
        Display* display = nullptr;
        ::Window window = 0;

        ~WindowGuard()
        {
            if (display && window != 0) {
                XUnmapWindow(display, window);
                XDestroyWindow(display, window);
                XFlush(display);
            }
        }
    } windowGuard{display, testWindow};

    const QByteArray title("SnapTray X11 detector test");
    XStoreName(display, testWindow, title.constData());

    const Atom utf8StringAtom = XInternAtom(display, "UTF8_STRING", False);
    const Atom wmNameAtom = XInternAtom(display, "_NET_WM_NAME", False);
    XChangeProperty(
        display,
        testWindow,
        wmNameAtom,
        utf8StringAtom,
        8,
        PropModeReplace,
        reinterpret_cast<const unsigned char*>(title.constData()),
        title.size());

    const Atom pidAtom = XInternAtom(display, "_NET_WM_PID", False);
    const unsigned long externalPid = static_cast<unsigned long>(::getpid()) + 100000UL;
    XChangeProperty(
        display,
        testWindow,
        pidAtom,
        XA_CARDINAL,
        32,
        PropModeReplace,
        reinterpret_cast<const unsigned char*>(&externalPid),
        1);

    const Atom windowTypeAtom = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
    const Atom normalTypeAtom = XInternAtom(display, "_NET_WM_WINDOW_TYPE_NORMAL", False);
    XChangeProperty(
        display,
        testWindow,
        windowTypeAtom,
        XA_ATOM,
        32,
        PropModeReplace,
        reinterpret_cast<const unsigned char*>(&normalTypeAtom),
        1);

    XMapRaised(display, testWindow);
    XFlush(display);
    XSync(display, False);

    WindowDetector detector;
    detector.setScreen(screen);
    detector.setEnabled(true);

    const QPoint hitPoint = testBounds.center();
    std::optional<DetectedElement> result;

    QTRY_VERIFY_WITH_TIMEOUT(([&]() {
        detector.refreshWindowList(WindowDetector::QueryMode::TopLevelOnly);
        result = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::TopLevelOnly);
        return result.has_value() && result->bounds.contains(hitPoint);
    }()), 3000);

    QVERIFY(result.has_value());
    QCOMPARE(result->elementType, ElementType::Window);
    QVERIFY(result->bounds.intersects(testBounds.adjusted(-8, -8, 8, 8)));
    QVERIFY(result->nativePhysicalBounds.has_value());
    QVERIFY(result->nativePhysicalBounds->intersects(testBounds));
#ifdef SNAPTRAY_ENABLE_LINUX_RECORDING
    const auto captureScreen = CaptureScreenInfo::fromScreen(screen);
    QVERIFY(!captureScreen.physicalGeometry.isEmpty());
    QVERIFY(captureScreen.physicalGeometry.contains(*result->nativePhysicalBounds));
#endif
    if (qEnvironmentVariableIntValue("SNAPTRAY_TEST_X11_DETECTION") != 1) {
        return; // Only change root properties on CTest's private Xvfb display.
    }
    const auto setProperty = [display](::Window window, const char* name, Atom type, unsigned long value) {
        XChangeProperty(display, window, XInternAtom(display, name, False), type, 32,
                        PropModeReplace, reinterpret_cast<const unsigned char*>(&value), 1);
    };
    const auto detected = [&]() {
        detector.refreshWindowList(WindowDetector::QueryMode::TopLevelOnly);
        const auto hit = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::TopLevelOnly);
        return hit && hit->windowId == testWindow;
    };
    QVERIFY(detected());
    setProperty(testWindow, "_NET_WM_STATE", XA_ATOM, XInternAtom(display, "_NET_WM_STATE_HIDDEN", False));
    QVERIFY(!detected());
    XDeleteProperty(display, testWindow, XInternAtom(display, "_NET_WM_STATE", False));
    setProperty(testWindow, "_NET_WM_DESKTOP", XA_CARDINAL, 1);
    QVERIFY(detected()); // No workspace information on the root.
    setProperty(rootWindow, "_NET_CURRENT_DESKTOP", XA_CARDINAL, 0);
    QVERIFY(!detected());
    setProperty(rootWindow, "_NET_CURRENT_DESKTOP", XA_CARDINAL, 1);
    QVERIFY(detected());
    setProperty(testWindow, "_NET_WM_DESKTOP", XA_CARDINAL, 0xffffffffUL);
    QVERIFY(detected());

    const auto boundsWithExtents = [&](const char* name, const unsigned long (&values)[4]) {
        XChangeProperty(display, testWindow, XInternAtom(display, name, False), XA_CARDINAL, 32,
                        PropModeReplace, reinterpret_cast<const unsigned char*>(values), 4);
        detector.refreshWindowList(WindowDetector::QueryMode::TopLevelOnly);
        const auto hit = detector.detectWindowAt(hitPoint, WindowDetector::QueryMode::TopLevelOnly);
        return hit ? hit->nativePhysicalBounds.value_or(QRect()) : QRect();
    };
    QCOMPARE(boundsWithExtents("_GTK_FRAME_EXTENTS", {7, 9, 11, 13}),
             testBounds.adjusted(7, 11, -9, -13));
    QCOMPARE(boundsWithExtents("_GTK_FRAME_EXTENTS", {200, 200, 0, 0}), testBounds);
    QCOMPARE(boundsWithExtents("_NET_FRAME_EXTENTS", {3, 4, 28, 5}),
             testBounds.adjusted(-3, -28, 4, 5));
#endif
}

QTEST_MAIN(tst_WindowDetectorQueryMode)
#include "tst_WindowDetectorQueryMode.moc"
