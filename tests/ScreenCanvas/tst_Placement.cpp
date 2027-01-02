#include <QtTest/QtTest>

#include <QGuiApplication>
#include <QCursor>
#include <QMouseEvent>
#include <QRegion>
#include <QScreen>

#include "annotations/AnnotationLayer.h"
#include "annotations/PencilStroke.h"
#include "ScreenCanvas.h"
#include "ScreenCanvasSession.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/QmlFloatingToolbar.h"
#include "settings/ScreenCanvasSettingsManager.h"

#ifdef Q_OS_LINUX
#include <QtGui/qguiapplication_platform.h>
#include <X11/Xlib.h>
#include <X11/extensions/shape.h>
#endif

namespace {
constexpr int kToolbarMargin = 8;
constexpr int kViewportInset = 10;
constexpr int kInsideInset = 8;

QScreen* primaryOrFirstScreen()
{
    if (QScreen* primaryScreen = QGuiApplication::primaryScreen()) {
        return primaryScreen;
    }

    const QList<QScreen*> screens = QGuiApplication::screens();
    return screens.isEmpty() ? nullptr : screens.first();
}

QRect clampBoundsForScreen(QScreen* screen)
{
    if (!screen) {
        return {};
    }

    return screen->availableGeometry().isValid()
        ? screen->availableGeometry()
        : screen->geometry();
}

QRect expectedCanvasSurfaceGeometry(QScreen* screen)
{
    if (!screen) {
        return {};
    }

    return screen->geometry();
}

qint64 overlapArea(const QRect& a, const QRect& b)
{
    const QRect intersection = a.intersected(b);
    if (!intersection.isValid() || intersection.isEmpty()) {
        return 0;
    }

    return static_cast<qint64>(intersection.width()) * intersection.height();
}

QRect insetViewportRect(const QRect& viewportRect, int inset)
{
    if (!viewportRect.isValid()) {
        return {};
    }

    const QRect insetRect = viewportRect.adjusted(inset, inset, -inset, -inset);
    return insetRect.isValid() && !insetRect.isEmpty() ? insetRect : viewportRect;
}

QRect insideSafeRect(const QRect& selectionRect)
{
    if (!selectionRect.isValid() || selectionRect.isEmpty()) {
        return {};
    }

    const QRect safeRect = selectionRect.adjusted(
        kInsideInset, kInsideInset, -kInsideInset, -kInsideInset);
    return safeRect.isValid() && !safeRect.isEmpty() ? safeRect : QRect();
}

qint64 selectionEdgeOverlapArea(const QRect& toolbarRect, const QRect& selectionRect)
{
    const QRect normalizedSelection = selectionRect.normalized();
    const QRect safeRect = insideSafeRect(normalizedSelection);
    const qint64 selectionOverlap = overlapArea(toolbarRect, normalizedSelection);
    const qint64 safeOverlap = safeRect.isValid() ? overlapArea(toolbarRect, safeRect) : 0;
    return qMax<qint64>(0, selectionOverlap - safeOverlap);
}

QPoint outsideBelowRightTopLeft(const QRect& selectionRect, const QSize& toolbarSize)
{
    return QPoint(selectionRect.right() + 1 - toolbarSize.width(),
                  selectionRect.bottom() + kToolbarMargin);
}

QPoint outsideAboveRightTopLeft(const QRect& selectionRect, const QSize& toolbarSize)
{
    return QPoint(selectionRect.right() + 1 - toolbarSize.width(),
                  selectionRect.top() - toolbarSize.height() - kToolbarMargin);
}

QPoint insideBottomRightTopLeft(const QRect& selectionRect, const QSize& toolbarSize)
{
    return QPoint(selectionRect.right() + 1 - kInsideInset - toolbarSize.width(),
                  selectionRect.bottom() + 1 - kInsideInset - toolbarSize.height());
}

QPoint insideTopRightTopLeft(const QRect& selectionRect, const QSize& toolbarSize)
{
    return QPoint(selectionRect.right() + 1 - kInsideInset - toolbarSize.width(),
                  selectionRect.top() + kInsideInset);
}

QPoint outsideAboveSharedRowRightTopLeft(const QRect& selectionRect,
                                         const QSize& toolbarSize,
                                         const QRect& avoidRect)
{
    return QPoint(
        qMax(selectionRect.right() + 1 - toolbarSize.width(),
             avoidRect.right() + 1 + kToolbarMargin),
        avoidRect.top() + (avoidRect.height() - toolbarSize.height()) / 2);
}

QString rectSummary(const QRect& rect)
{
    return QStringLiteral("%1,%2 %3x%4")
        .arg(rect.x())
        .arg(rect.y())
        .arg(rect.width())
        .arg(rect.height());
}

}

class TestScreenCanvasPlacement : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void testSettingsRoundTrip();
    void testResolveToolbarPlacementUsesSavedScreen();
    void testResolveToolbarPlacementFallsBackToActivationScreen();
    void testResolveToolbarPlacementDefaultsToActivationScreenBottomCenter();
    void testVirtualDesktopGeometryMatchesScreenUnion();
    void testDesktopCoordinateRoundTrip();
    void testSurfaceInitializationUsesExpectedCanvasGeometry();
#ifdef Q_OS_LINUX
    void testLinuxOpenKeepsSurfaceAtFullScreenGeometry();
    void testLinuxOpenDoesNotRequestFullscreenWindowState();
    void testLinuxOpenKeepsFloatingUiClickableAboveBypassCanvas();
    void testLinuxInputHolesPreserveNativeBounds_data();
    void testLinuxInputHolesPreserveNativeBounds();
#endif
    void testOpenPositionsSubToolbarAwayFromMainToolbar();
    void testSubToolbarUsesAvailableScreenBoundsNearBottomPanel();
    void testGrabbedDrawingUsesCurrentCursorPositionDuringDrag();
    void testToolbarDragClampSnapsToNearestVisibleScreen();
    void testSelectionToolbarPlacementPrefersBelowRightWhenClear();
    void testSelectionToolbarPlacementUsesAboveRightWhenBottomSpaceTight();
    void testSelectionToolbarPlacementSharesTopRowWithAvoidRectWhenWidthAllows();
    void testSelectionToolbarPlacementPrefersOutsideBelowWhenOnlyAboveBlocked();
    void testSelectionToolbarPlacementUsesWidgetTopForAboveFallback();
    void testSelectionToolbarPlacementUsesInsideBottomRightWhenOutsideCandidatesBlocked();
    void testSelectionToolbarPlacementUsesInsideTopRightWhenInsideBottomBlocked();
    void testSelectionToolbarPlacementAvoidsSelectionOverlapInBottomRightCorner();
    void testSelectionToolbarPlacementPrefersInsideSafeCandidateOverLegacyTopClamp();

private:
    ScreenCanvasToolbarPlacement m_originalPlacement;
    bool m_hadOriginalPlacement = false;
};

void TestScreenCanvasPlacement::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("No screens available for ScreenCanvas tests in this environment.");
    }
}

void TestScreenCanvasPlacement::init()
{
    auto& settingsManager = ScreenCanvasSettingsManager::instance();
    m_originalPlacement = settingsManager.loadToolbarPlacement();
    m_hadOriginalPlacement = m_originalPlacement.isValid();
    settingsManager.clearToolbarPlacement();
}

void TestScreenCanvasPlacement::cleanup()
{
    auto& settingsManager = ScreenCanvasSettingsManager::instance();
    if (m_hadOriginalPlacement) {
        settingsManager.saveToolbarPlacement(
            m_originalPlacement.screenId,
            m_originalPlacement.topLeftInScreen);
    } else {
        settingsManager.clearToolbarPlacement();
    }
}

void TestScreenCanvasPlacement::testSettingsRoundTrip()
{
    auto& settingsManager = ScreenCanvasSettingsManager::instance();

    QVERIFY(settingsManager.loadToolbarScreenId().isEmpty());
    QCOMPARE(settingsManager.loadToolbarPositionInScreen(), QPoint());

    settingsManager.saveToolbarPlacement(QStringLiteral("screen-a"), QPoint(12, 34));

    QCOMPARE(settingsManager.loadToolbarScreenId(), QStringLiteral("screen-a"));
    QCOMPARE(settingsManager.loadToolbarPositionInScreen(), QPoint(12, 34));

    const ScreenCanvasToolbarPlacement placement = settingsManager.loadToolbarPlacement();
    QVERIFY(placement.isValid());
    QCOMPARE(placement.screenId, QStringLiteral("screen-a"));
    QCOMPARE(placement.topLeftInScreen, QPoint(12, 34));
}

void TestScreenCanvasPlacement::testResolveToolbarPlacementUsesSavedScreen()
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    QScreen* savedScreen = screens.size() > 1 ? screens.last() : activationScreen;
    QVERIFY(savedScreen);

    const QSize toolbarSize(220, 72);
    const ScreenCanvasToolbarPlacement savedPlacement{
        ScreenCanvasSettingsManager::screenIdentifier(savedScreen),
        QPoint(24, 36)
    };

    const auto resolution = ScreenCanvasSession::resolveToolbarPlacement(
        savedPlacement,
        screens,
        activationScreen,
        toolbarSize);

    const QPoint expectedGlobalTopLeft = ScreenCanvasSession::clampToolbarTopLeftToBounds(
        savedScreen->geometry().topLeft() + savedPlacement.topLeftInScreen,
        clampBoundsForScreen(savedScreen),
        toolbarSize);

    QVERIFY(resolution.usedStoredPlacement);
    QCOMPARE(resolution.screenId, ScreenCanvasSettingsManager::screenIdentifier(savedScreen));
    QCOMPARE(resolution.globalTopLeft, expectedGlobalTopLeft);
    QCOMPARE(resolution.topLeftInScreen,
             expectedGlobalTopLeft - savedScreen->geometry().topLeft());
}

void TestScreenCanvasPlacement::testResolveToolbarPlacementFallsBackToActivationScreen()
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    const QSize toolbarSize(220, 72);
    const ScreenCanvasToolbarPlacement savedPlacement{
        QStringLiteral("missing-screen"),
        QPoint(99999, 99999)
    };

    const auto resolution = ScreenCanvasSession::resolveToolbarPlacement(
        savedPlacement,
        screens,
        activationScreen,
        toolbarSize);

    const QPoint expectedGlobalTopLeft = ScreenCanvasSession::clampToolbarTopLeftToBounds(
        activationScreen->geometry().topLeft() + savedPlacement.topLeftInScreen,
        clampBoundsForScreen(activationScreen),
        toolbarSize);

    QVERIFY(resolution.usedStoredPlacement);
    QCOMPARE(resolution.screenId, ScreenCanvasSettingsManager::screenIdentifier(activationScreen));
    QCOMPARE(resolution.globalTopLeft, expectedGlobalTopLeft);
    QCOMPARE(resolution.topLeftInScreen,
             expectedGlobalTopLeft - activationScreen->geometry().topLeft());
}

void TestScreenCanvasPlacement::testResolveToolbarPlacementDefaultsToActivationScreenBottomCenter()
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    const QSize toolbarSize(220, 72);
    const ScreenCanvasToolbarPlacement savedPlacement;

    const auto resolution = ScreenCanvasSession::resolveToolbarPlacement(
        savedPlacement,
        screens,
        activationScreen,
        toolbarSize);

    const QPoint expectedGlobalTopLeft = ScreenCanvasSession::defaultToolbarTopLeftForScreen(
        clampBoundsForScreen(activationScreen),
        toolbarSize);

    QVERIFY(!resolution.usedStoredPlacement);
    QCOMPARE(resolution.screenId, ScreenCanvasSettingsManager::screenIdentifier(activationScreen));
    QCOMPARE(resolution.globalTopLeft, expectedGlobalTopLeft);
    QCOMPARE(resolution.topLeftInScreen,
             expectedGlobalTopLeft - activationScreen->geometry().topLeft());
}

void TestScreenCanvasPlacement::testVirtualDesktopGeometryMatchesScreenUnion()
{
    const QList<QScreen*> screens = QGuiApplication::screens();

    QRect expectedGeometry;
    for (QScreen* screen : screens) {
        expectedGeometry = expectedGeometry.isValid()
            ? expectedGeometry.united(screen->geometry())
            : screen->geometry();
    }

    QCOMPARE(ScreenCanvasSession::virtualDesktopGeometry(screens), expectedGeometry);
}

void TestScreenCanvasPlacement::testDesktopCoordinateRoundTrip()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    const QRect desktopGeometry = ScreenCanvasSession::virtualDesktopGeometry(QGuiApplication::screens());
    const QPoint globalPoint = activationScreen->geometry().topLeft() + QPoint(40, 50);
    const QPoint desktopPoint = ScreenCanvasSession::globalToDesktop(globalPoint, desktopGeometry);
    const QPoint localPoint = ScreenCanvasSession::desktopToLocal(
        desktopPoint,
        activationScreen->geometry(),
        desktopGeometry);

    QCOMPARE(localPoint, QPoint(40, 50));
    QCOMPARE(desktopPoint + desktopGeometry.topLeft(), globalPoint);
}

void TestScreenCanvasPlacement::testSurfaceInitializationUsesExpectedCanvasGeometry()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    const QRect desktopGeometry = ScreenCanvasSession::virtualDesktopGeometry(QGuiApplication::screens());

    ScreenCanvas canvas;
    canvas.initializeForScreenSurface(activationScreen, desktopGeometry);

    const QRect expectedGeometry = expectedCanvasSurfaceGeometry(activationScreen);
    QCOMPARE(canvas.geometry(), expectedGeometry);
    QCOMPARE(canvas.size(), expectedGeometry.size());
    QCOMPARE(canvas.annotationOffset(),
             expectedGeometry.topLeft() - desktopGeometry.topLeft());
}

#ifdef Q_OS_LINUX
void TestScreenCanvasPlacement::testLinuxOpenKeepsSurfaceAtFullScreenGeometry()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    auto* session = new ScreenCanvasSession;
    session->open(activationScreen);
    QVERIFY(session->m_activeSurface);

    ScreenCanvas* surface = session->m_activeSurface.data();
    QTRY_VERIFY(surface->isVisible());
    QTRY_COMPARE(surface->geometry(), expectedCanvasSurfaceGeometry(activationScreen));

    session->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void TestScreenCanvasPlacement::testLinuxOpenDoesNotRequestFullscreenWindowState()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    auto* session = new ScreenCanvasSession;
    session->open(activationScreen);
    QVERIFY(session->m_activeSurface);

    ScreenCanvas* surface = session->m_activeSurface.data();
    QTRY_VERIFY(surface->isVisible());
    QVERIFY2(!surface->isFullScreen(),
             "Screen Canvas must not request fullscreen on Linux because that hides desktop panels.");
    QVERIFY2(!(surface->windowState() & Qt::WindowFullScreen),
             "Screen Canvas must stay a normal overlay window so system tray/menu bar remains visible.");

    session->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

namespace {
QRegion nativeShapeRegion(QWidget* widget, int kind)
{
    auto* application = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    int count = 0;
    int ordering = 0;
    XRectangle* rectangles = XShapeGetRectangles(application->display(), widget->winId(),
                                                kind, &count, &ordering);
    QRegion region;
    for (int i = 0; i < count; ++i) {
        const XRectangle& r = rectangles[i];
        region += QRect(r.x, r.y, r.width, r.height);
    }
    XFree(rectangles);
    return region;
}

QRegion nativePixels(const QRegion& logical, qreal scale)
{
    QRegion result;
    for (const QRect& rect : logical) {
        const int x = qRound(rect.x() * scale);
        const int y = qRound(rect.y() * scale);
        result += QRect(x, y, qRound((rect.x() + rect.width()) * scale) - x,
                        qRound((rect.y() + rect.height()) * scale) - y);
    }
    return result;
}
}

void TestScreenCanvasPlacement::testLinuxInputHolesPreserveNativeBounds_data()
{
    QTest::addColumn<bool>("whiteboard");
    QTest::newRow("whiteboard") << true;
    QTest::newRow("blackboard") << false;
}

void TestScreenCanvasPlacement::testLinuxInputHolesPreserveNativeBounds()
{
    QFETCH(bool, whiteboard);
    if (!qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
        QSKIP("Native input shape verification requires X11.");
    }
    ScreenCanvasSession session;
    session.m_bgMode = whiteboard ? CanvasBackgroundMode::Whiteboard
                                 : CanvasBackgroundMode::Blackboard;
    ScreenCanvas surface(&session);
    surface.resize(320, 240);
    surface.show();
    QVERIFY(QTest::qWaitForWindowExposed(&surface));
    const QRegion full(surface.rect());
    const qreal scale = surface.devicePixelRatioF();
    const QRect firstHole(40, 60, 50, 40);
    const QRect secondHole(180, 60, 50, 40);
    for (const QRect& hole : {firstHole, secondHole}) {
        const QRegion input = full - hole;
        surface.setFloatingUiInputRegion(input);
        QCOMPARE(nativeShapeRegion(&surface, ShapeBounding), nativePixels(full, scale));
        QCOMPARE(nativeShapeRegion(&surface, ShapeInput), nativePixels(input, scale));
        QVERIFY(surface.mask().isEmpty());
        const QImage rendered = surface.grab().toImage();
        const auto pixel = [&](const QPoint& point) {
            return rendered.pixelColor(qRound(point.x() * scale), qRound(point.y() * scale));
        };
        QCOMPARE(pixel(hole.center()).alpha(), 0);
        const QPoint filled = hole == secondHole ? firstHole.center() : secondHole.center();
        QCOMPARE(pixel(filled), whiteboard ? QColor(Qt::white) : QColor(Qt::black));
    }
    // Closing a floating panel restores both input and painted canvas coverage.
    surface.setFloatingUiInputRegion(full);
    QCOMPARE(nativeShapeRegion(&surface, ShapeInput), nativePixels(full, scale));
    const QImage restored = surface.grab().toImage();
    QCOMPARE(restored.pixelColor(qRound(secondHole.center().x() * scale),
                                 qRound(secondHole.center().y() * scale)).alpha(), 255);
}

void TestScreenCanvasPlacement::testLinuxOpenKeepsFloatingUiClickableAboveBypassCanvas()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    auto* session = new ScreenCanvasSession;
    session->open(activationScreen);
    QVERIFY(session->m_activeSurface);
    QVERIFY(session->m_qmlToolbar);
    QVERIFY(session->m_qmlSubToolbar);

    QTRY_VERIFY(session->m_activeSurface->isVisible());
    QTRY_VERIFY(session->m_qmlToolbar->isVisible());
    QTRY_VERIFY(session->m_qmlSubToolbar->isVisible());

    QWindow* toolbarWindow = session->m_qmlToolbar->window();
    QWindow* subToolbarWindow = session->m_qmlSubToolbar->window();
    QVERIFY(toolbarWindow);
    QVERIFY(subToolbarWindow);
    QVERIFY2(!toolbarWindow->flags().testFlag(Qt::X11BypassWindowManagerHint),
             "Screen Canvas toolbar must stay WM-managed so QML pointer handling works normally.");
    QVERIFY2(!subToolbarWindow->flags().testFlag(Qt::X11BypassWindowManagerHint),
             "Screen Canvas sub-toolbar must stay WM-managed so QML pointer handling works normally.");

    const QRegion inputMask = session->m_activeSurface->floatingUiInputRegion();
    QVERIFY2(!inputMask.isEmpty(),
             "Screen Canvas must shape its input region around floating UI on Linux.");

    const QPoint toolbarLocal =
        session->m_activeSurface->mapFromGlobal(session->m_qmlToolbar->geometry().center());
    const QPoint subToolbarLocal =
        session->m_activeSurface->mapFromGlobal(session->m_qmlSubToolbar->geometry().center());
    QVERIFY2(!inputMask.contains(toolbarLocal),
             "Canvas input region must leave the main toolbar clickable.");
    QVERIFY2(!inputMask.contains(subToolbarLocal),
             "Canvas input region must leave the sub-toolbar clickable.");

    const QPoint canvasPoint(session->m_activeSurface->width() / 2, 20);
    if (!session->m_qmlToolbar->geometry().contains(session->m_activeSurface->mapToGlobal(canvasPoint)) &&
        !session->m_qmlSubToolbar->geometry().contains(session->m_activeSurface->mapToGlobal(canvasPoint))) {
        QVERIFY2(inputMask.contains(canvasPoint),
                 "Canvas input region must keep drawable canvas areas active.");
    }

    session->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
#endif

void TestScreenCanvasPlacement::testOpenPositionsSubToolbarAwayFromMainToolbar()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    auto* session = new ScreenCanvasSession;
    session->open(activationScreen);

    QVERIFY(session->m_qmlToolbar);
    QVERIFY(session->m_qmlSubToolbar);
    QTRY_VERIFY(session->m_qmlToolbar->isVisible());
    QTRY_VERIFY(session->m_qmlSubToolbar->isVisible());

    const QRect toolbarRect = session->m_qmlToolbar->geometry();
    const QRect subToolbarRect = session->m_qmlSubToolbar->geometry();
    QVERIFY(toolbarRect.isValid());
    QVERIFY(subToolbarRect.isValid());
    QVERIFY2(!toolbarRect.intersects(subToolbarRect),
             qPrintable(QStringLiteral("toolbar=%1 subToolbar=%2")
                            .arg(rectSummary(toolbarRect), rectSummary(subToolbarRect))));

    session->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void TestScreenCanvasPlacement::testSubToolbarUsesAvailableScreenBoundsNearBottomPanel()
{
    QScreen* screen = primaryOrFirstScreen();
    QVERIFY(screen);

    const QRect availableBounds = clampBoundsForScreen(screen);
    const QRect screenBounds = screen->geometry();
    if (!availableBounds.isValid() ||
        availableBounds.bottom() >= screenBounds.bottom() - 4) {
        QSKIP("Screen does not expose a bottom reserved work area.");
    }

    PinToolOptionsViewModel viewModel;
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
    subToolbar.showForTool(static_cast<int>(ToolId::Pencil));
    QTRY_VERIFY(subToolbar.isVisible());

    const QRect toolbarRect(
        QPoint(availableBounds.left() + 120, availableBounds.bottom() - 32 + 1),
        QSize(260, 32));
    subToolbar.positionBelow(toolbarRect);
    QCoreApplication::processEvents();

    const QRect subToolbarRect = subToolbar.geometry();
    QVERIFY(subToolbarRect.isValid());
    QVERIFY2(subToolbarRect.bottom() < toolbarRect.top(),
             qPrintable(QStringLiteral("toolbar=%1,%2 %3x%4 subToolbar=%5,%6 %7x%8")
                            .arg(toolbarRect.x())
                            .arg(toolbarRect.y())
                            .arg(toolbarRect.width())
                            .arg(toolbarRect.height())
                            .arg(subToolbarRect.x())
                            .arg(subToolbarRect.y())
                            .arg(subToolbarRect.width())
                            .arg(subToolbarRect.height())));

    subToolbar.close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void TestScreenCanvasPlacement::testGrabbedDrawingUsesCurrentCursorPositionDuringDrag()
{
    QScreen* activationScreen = primaryOrFirstScreen();
    QVERIFY(activationScreen);

    auto* session = new ScreenCanvasSession;
    session->open(activationScreen);
    QVERIFY(session->m_activeSurface);
    QVERIFY(session->m_annotationLayer);

    ScreenCanvas* surface = session->m_activeSurface.data();
    QTRY_VERIFY(surface->isVisible());

    // A remote desktop may recenter the system pointer after a warp. Leave
    // it untouched and put the synthetic press well away from the pointer.
    const QPoint cursorLocal = surface->mapFromGlobal(QCursor::pos());
    const QPoint startLocal = (cursorLocal - QPoint(40, 40)).manhattanLength() > 160
        ? QPoint(40, 40) : QPoint(200, 200);
    const QPoint staleLocal = startLocal + QPoint(5, 5);
    const QPoint staleGlobal = surface->mapToGlobal(staleLocal);

    QMouseEvent pressEvent(QEvent::MouseButtonPress,
                           startLocal,
                           surface->mapToGlobal(startLocal),
                           Qt::LeftButton,
                           Qt::LeftButton,
                           Qt::NoModifier);
    session->handleSurfaceMousePress(surface, &pressEvent);

    QCOMPARE(session->m_grabbedSurface.data(), surface);
    QMouseEvent moveEvent(QEvent::MouseMove,
                          staleLocal,
                          staleGlobal,
                          Qt::NoButton,
                          Qt::LeftButton,
                          Qt::NoModifier);
    session->handleSurfaceMouseMove(surface, &moveEvent);

    QMouseEvent releaseEvent(QEvent::MouseButtonRelease,
                             staleLocal,
                             staleGlobal,
                             Qt::LeftButton,
                             Qt::NoButton,
                             Qt::NoModifier);
    const QPoint cursorGlobal = QCursor::pos();
    session->handleSurfaceMouseRelease(surface, &releaseEvent);

    QCOMPARE(session->m_annotationLayer->itemCount(), static_cast<size_t>(1));
    auto* stroke = dynamic_cast<PencilStroke*>(session->m_annotationLayer->itemAt(0));
    QVERIFY(stroke);
    QVERIFY(!stroke->points().isEmpty());

    const QPoint expectedAnnotationPoint =
        ScreenCanvasSession::globalToDesktop(cursorGlobal, session->m_desktopGeometry);
    const QPoint staleAnnotationPoint = surface->toAnnotationPoint(staleLocal);
    const QPointF actualPoint = stroke->points().last();
    const QPointF expectedPoint(expectedAnnotationPoint);
    const QPointF stalePoint(staleAnnotationPoint);

    QVERIFY2(qAbs(actualPoint.x() - expectedPoint.x()) <= 3.0 &&
                 qAbs(actualPoint.y() - expectedPoint.y()) <= 3.0,
             qPrintable(QStringLiteral("Final point (%1,%2) is not near cursor point (%3,%4)")
                            .arg(actualPoint.x())
                            .arg(actualPoint.y())
                            .arg(expectedPoint.x())
                            .arg(expectedPoint.y())));
    QVERIFY2(qAbs(actualPoint.x() - stalePoint.x()) > 20.0 ||
                 qAbs(actualPoint.y() - stalePoint.y()) > 20.0,
             qPrintable(QStringLiteral("Final point (%1,%2) still matches stale event point (%3,%4)")
                            .arg(actualPoint.x())
                            .arg(actualPoint.y())
                            .arg(stalePoint.x())
                            .arg(stalePoint.y())));

    session->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void TestScreenCanvasPlacement::testToolbarDragClampSnapsToNearestVisibleScreen()
{
    const QList<QRect> bounds = {
        QRect(0, 0, 1920, 1080),
        QRect(1920, 200, 1600, 900)
    };

    const QPoint clamped = SnapTray::QmlFloatingToolbar::clampTopLeftToBounds(
        QPoint(2100, 40),
        QSize(220, 72),
        bounds);

    QCOMPARE(clamped, QPoint(2100, 200));
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementPrefersBelowRightWhenClear()
{
    const QRect selectionRect(100, 80, 160, 120);
    const QSize toolbarSize(220, 32);
    const QRect viewportRect(0, 0, 640, 480);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge);

    QCOMPARE(topLeft, QPoint(selectionRect.right() + 1 - toolbarSize.width(),
                             selectionRect.bottom() + 8));
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementUsesAboveRightWhenBottomSpaceTight()
{
    const QRect selectionRect(180, 360, 160, 100);
    const QSize toolbarSize(220, 32);
    const QRect viewportRect(0, 0, 640, 480);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge);

    QCOMPARE(topLeft, QPoint(selectionRect.right() + 1 - toolbarSize.width(),
                              selectionRect.top() - toolbarSize.height() - 8));
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementSharesTopRowWithAvoidRectWhenWidthAllows()
{
    const QRect selectionRect(160, 360, 240, 100);
    const QRect avoidRect(160, 324, 120, 28);
    const QSize toolbarSize(180, 32);
    const QRect viewportRect(0, 0, 640, 480);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        avoidRect);
    const QRect toolbarRect(topLeft, toolbarSize);

    QCOMPARE(topLeft, outsideAboveSharedRowRightTopLeft(selectionRect, toolbarSize, avoidRect));
    QCOMPARE(overlapArea(toolbarRect, avoidRect), 0);
    QVERIFY(toolbarRect.bottom() >= avoidRect.top());
    QVERIFY(toolbarRect.top() <= avoidRect.bottom());
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementPrefersOutsideBelowWhenOnlyAboveBlocked()
{
    const QRect selectionRect(180, 30, 220, 100);
    const QSize toolbarSize(200, 32);
    const QRect viewportRect(0, 0, 640, 480);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge);

    QCOMPARE(topLeft, outsideBelowRightTopLeft(selectionRect, toolbarSize));
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementUsesWidgetTopForAboveFallback()
{
    const QRect selectionRect(180, 120, 220, 190);
    const QRect widgetRect(180, 72, 120, 28);
    const QSize toolbarSize(220, 32);
    const QRect viewportRect(0, 0, 500, 320);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        widgetRect);

    QCOMPARE(topLeft, QPoint(selectionRect.right() + 1 - toolbarSize.width(),
                             widgetRect.top() - toolbarSize.height() - 8));
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementUsesInsideBottomRightWhenOutsideCandidatesBlocked()
{
    const QRect selectionRect(180, 8, 220, 304);
    const QRect avoidRect(180, 16, 120, 24);
    const QSize toolbarSize(200, 32);
    const QRect viewportRect(0, 0, 640, 320);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        avoidRect);
    const QRect toolbarRect(topLeft, toolbarSize);

    QCOMPARE(topLeft, insideBottomRightTopLeft(selectionRect, toolbarSize));
    QVERIFY(insideSafeRect(selectionRect).contains(toolbarRect));
    QCOMPARE(selectionEdgeOverlapArea(toolbarRect, selectionRect), 0);
    QCOMPARE(overlapArea(toolbarRect, avoidRect), 0);
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementUsesInsideTopRightWhenInsideBottomBlocked()
{
    const QRect selectionRect(180, 8, 220, 464);
    const QRect avoidRect(286, 430, 106, 26);
    const QSize toolbarSize(200, 32);
    const QRect viewportRect(0, 0, 640, 480);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge,
        avoidRect);
    const QRect toolbarRect(topLeft, toolbarSize);

    QCOMPARE(topLeft, insideTopRightTopLeft(selectionRect, toolbarSize));
    QVERIFY(insideSafeRect(selectionRect).contains(toolbarRect));
    QCOMPARE(selectionEdgeOverlapArea(toolbarRect, selectionRect), 0);
    QCOMPARE(overlapArea(toolbarRect, avoidRect), 0);
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementAvoidsSelectionOverlapInBottomRightCorner()
{
    // Keep the selection pinned to the bottom-right while leaving enough
    // headroom for the "above selection" placement this test is asserting.
    const QRect selectionRect(390, 60, 220, 390);
    const QSize toolbarSize(220, 32);
    const QRect viewportRect(0, 0, 640, 480);
    const QRect forbiddenRect = selectionRect.adjusted(-8, -8, 8, 8);

    const QPoint topLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge);
    const QRect toolbarRect(topLeft, toolbarSize);

    QVERIFY(insetViewportRect(viewportRect, 10).contains(toolbarRect));
    QCOMPARE(overlapArea(toolbarRect, forbiddenRect), 0);
    QCOMPARE(toolbarRect.bottom(), selectionRect.top() - 8 - 1);
}

void TestScreenCanvasPlacement::testSelectionToolbarPlacementPrefersInsideSafeCandidateOverLegacyTopClamp()
{
    const QRect selectionRect(30, 30, 240, 160);
    const QSize toolbarSize(220, 72);
    const QRect viewportRect(0, 0, 300, 220);
    const QRect forbiddenRect = selectionRect.adjusted(-8, -8, 8, 8);

    const QPoint resolvedTopLeft = SnapTray::QmlFloatingToolbar::resolveTopLeftForSelection(
        selectionRect,
        toolbarSize,
        viewportRect,
        SnapTray::QmlFloatingToolbar::HorizontalAlignment::RightEdge);
    const QRect resolvedRect(resolvedTopLeft, toolbarSize);

    // Compare against the legacy "inside at bottom" fallback that used to be
    // chosen once above/below no longer fit cleanly.
    const QRect legacyRect(
        QPoint(qBound(10,
                      selectionRect.right() + 1 - toolbarSize.width(),
                      viewportRect.width() - toolbarSize.width() - 10),
               selectionRect.bottom() - toolbarSize.height() - 10),
        toolbarSize);

    QCOMPARE(resolvedTopLeft, insideBottomRightTopLeft(selectionRect, toolbarSize));
    QVERIFY(insideSafeRect(selectionRect).contains(resolvedRect));
    QCOMPARE(selectionEdgeOverlapArea(resolvedRect, selectionRect), 0);
    QVERIFY(overlapArea(resolvedRect, forbiddenRect) <= overlapArea(legacyRect, forbiddenRect));
}

QTEST_MAIN(TestScreenCanvasPlacement)
#include "tst_Placement.moc"
