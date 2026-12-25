#include <QtTest>

#include <QGuiApplication>
#include <QScreen>
#include <QQuickView>
#include <QtQml/qqmlextensionplugin.h>

#include "RegionSelector.h"
#include "platform/PlatformCapabilities.h"
#include "platform/WindowLevel.h"
#include "RegionSelectorTestAccess.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

constexpr int kAttachmentGap = 8;

QRect toGlobalRect(const QWidget& widget, const QRect& localRect)
{
    return localRect.isValid() && !localRect.isEmpty()
        ? QRect(widget.mapToGlobal(localRect.topLeft()), localRect.size())
        : QRect();
}

QRect rectInWindowGlobalCoords(const QRect& windowGeometry, const QRect& windowLocalRect)
{
    return windowGeometry.isValid() &&
        !windowGeometry.isEmpty() &&
        windowLocalRect.isValid() &&
        !windowLocalRect.isEmpty()
        ? windowLocalRect.translated(windowGeometry.topLeft())
        : QRect();
}

void prepareCompletedSelection(RegionSelector& selector,
                               const QRect& hostGeometry,
                               const QRect& selectionRect)
{
    // RegionSelector is production-owned via WA_DeleteOnClose, but this test
    // stack-owns it and drives the event loop while floating windows settle.
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.setGeometry(hostGeometry);
    selector.show();
    QCoreApplication::processEvents();
    // Production reveal raises the host above the menu bar; floating panels
    // derive their level from it. Without this, macOS pushes them below it.
    raiseWindowAboveMenuBar(&selector);
    RegionSelectorTestAccess::markInitialRevealRevealed(selector);
    RegionSelectorTestAccess::setSelectionRect(selector, selectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Arrow);

    RegionSelectorTestAccess::syncFloatingUiLayoutFromPaint(selector, QRegion(selector.rect()));
    QCoreApplication::processEvents();
    RegionSelectorTestAccess::syncFloatingUiLayoutFromPaint(selector, QRegion(selector.rect()));
    QCoreApplication::processEvents();
}

} // namespace

class tst_RegionSelectorAttachmentLayout : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void testRegionControlPanelMovesInsideSelectionWhenTopToolbarOverlaps();
    void testRegionControlAtTopEdge_data();
    void testRegionControlAtTopEdge();
    void testWideShortSelectionKeepsRegionControlPanelVisible();
    void testTallNarrowSelectionHidesRegionControlPanelButKeepsStandardSizeWidgetPlacement();
};

void tst_RegionSelectorAttachmentLayout::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("No screens available for RegionSelector attachment layout tests.");
    }
}

void tst_RegionSelectorAttachmentLayout::testRegionControlPanelMovesInsideSelectionWhenTopToolbarOverlaps()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);

    const QRect hostGeometry = screen->availableGeometry().adjusted(40, 40, -40, -120);
    if (hostGeometry.width() < 980 || hostGeometry.height() < 520) {
        QSKIP("Primary screen is too small for toolbar/control overlap verification.");
    }

    const QRect selectionRect(80, hostGeometry.height() - 120, 760, 100);

    RegionSelector selector;
    prepareCompletedSelection(selector, hostGeometry, selectionRect);

    const QRect toolbarGeometry = RegionSelectorTestAccess::toolbarGeometry(selector);
    const QRect regionControlGeometry = RegionSelectorTestAccess::regionControlGeometry(selector);
    const QRect regionControlAnchorRect = RegionSelectorTestAccess::regionControlAnchorRect(selector);
    const QRect dimensionInfoGeometry =
        toGlobalRect(selector, RegionSelectorTestAccess::dimensionInfoRect(selector));
    const QRect selectionGlobalRect = toGlobalRect(selector, selectionRect);
    const QRect regionControlMainGeometry =
        rectInWindowGlobalCoords(regionControlGeometry, regionControlAnchorRect);

    if (!toolbarGeometry.isValid() || toolbarGeometry.isEmpty() ||
        !regionControlGeometry.isValid() || regionControlGeometry.isEmpty() ||
        !regionControlAnchorRect.isValid() || regionControlAnchorRect.isEmpty() ||
        !dimensionInfoGeometry.isValid() || dimensionInfoGeometry.isEmpty()) {
        QSKIP("Attachment geometry did not stabilize in this environment.");
    }

    const QRect defaultExternalRect(
        QPoint(dimensionInfoGeometry.right() + 1 + kAttachmentGap,
               dimensionInfoGeometry.top() +
                   (dimensionInfoGeometry.height() - regionControlAnchorRect.height()) / 2),
        regionControlAnchorRect.size());

    QVERIFY(toolbarGeometry.bottom() < selectionGlobalRect.top());
    if (!defaultExternalRect.intersects(toolbarGeometry)) {
        QSKIP("Default external region-control placement did not overlap the toolbar in this environment.");
    }
    QVERIFY(selectionGlobalRect.contains(regionControlMainGeometry));
    QVERIFY(!regionControlMainGeometry.intersects(toolbarGeometry));
}

void tst_RegionSelectorAttachmentLayout::testRegionControlAtTopEdge_data()
{
    QTest::addColumn<int>("selectionTop");
    QTest::addColumn<bool>("labelInside");
    QTest::addColumn<bool>("popupBelow");

    QTest::newRow("inside") << 0 << true << true;
    QTest::newRow("only-label-fits-above") << 42 << false << true;
    QTest::newRow("both-fit-above") << 100 << false << false;
}

void tst_RegionSelectorAttachmentLayout::testRegionControlAtTopEdge()
{
    QFETCH(int, selectionTop);
    QFETCH(bool, labelInside);
    QFETCH(bool, popupBelow);

    const QRect host = QGuiApplication::primaryScreen()->geometry();
    const QRect selection(40, selectionTop, 640, 200);
    RegionSelector selector;
    prepareCompletedSelection(selector, host, selection);
    QGuiApplication::sync();

    auto* view = RegionSelectorTestAccess::regionControlView(selector);
    QVERIFY(view && view->isVisible());
    if (SnapTray::currentDisplayServerKind() == SnapTray::DisplayServerKind::X11) {
        QVERIFY(view->flags().testFlag(Qt::X11BypassWindowManagerHint));
    }

    const QRect label = toGlobalRect(selector, RegionSelectorTestAccess::dimensionInfoRect(selector));
    const QRect window = RegionSelectorTestAccess::regionControlGeometry(selector);
    const QRect buttons = rectInWindowGlobalCoords(
        window, RegionSelectorTestAccess::regionControlAnchorRect(selector));
    QVERIFY(label.isValid());
    QVERIFY(buttons.isValid());
    QCOMPARE(toGlobalRect(selector, selection).contains(label), labelInside);
    QCOMPARE(view->mapToGlobal(RegionSelectorTestAccess::regionControlAnchorRect(selector).topLeft()),
             QPoint(label.right() + kAttachmentGap, label.top()));
    QCOMPARE(buttons.top(), label.top());
    QCOMPARE(buttons.left(), label.right() + kAttachmentGap);
    QVERIFY(window.top() >= host.top());
    QCOMPARE(buttons.top() == window.top(), popupBelow);
}

void tst_RegionSelectorAttachmentLayout::testWideShortSelectionKeepsRegionControlPanelVisible()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);

    const QRect hostGeometry = screen->availableGeometry().adjusted(40, 40, -40, -120);
    if (hostGeometry.width() < 920 || hostGeometry.height() < 260) {
        QSKIP("Primary screen is too small for wide-short selection verification.");
    }

    const QRect selectionRect(80, hostGeometry.height() - 120, 600, 30);

    RegionSelector selector;
    prepareCompletedSelection(selector, hostGeometry, selectionRect);

    const QRect dimensionInfoGeometry =
        toGlobalRect(selector, RegionSelectorTestAccess::dimensionInfoRect(selector));
    const QRect selectionGlobalRect = toGlobalRect(selector, selectionRect);

    if (!dimensionInfoGeometry.isValid() || dimensionInfoGeometry.isEmpty()) {
        QSKIP("Wide-short attachment geometry did not stabilize in this environment.");
    }

    QVERIFY(RegionSelectorTestAccess::regionControlVisible(selector));
    QVERIFY(dimensionInfoGeometry.bottom() < selectionGlobalRect.top());
    QVERIFY(dimensionInfoGeometry.left() >= selectionGlobalRect.left());
}

void tst_RegionSelectorAttachmentLayout::testTallNarrowSelectionHidesRegionControlPanelButKeepsStandardSizeWidgetPlacement()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);

    const QRect hostGeometry = screen->availableGeometry().adjusted(40, 40, -40, -120);
    if (hostGeometry.width() < 760 || hostGeometry.height() < 420) {
        QSKIP("Primary screen is too small for tall-narrow selection verification.");
    }

    RegionSelector selector;
    prepareCompletedSelection(selector, hostGeometry, QRect(80, hostGeometry.height() - 320, 420, 220));

    const QRect seedRegionControlAnchorRect = RegionSelectorTestAccess::regionControlAnchorRect(selector);
    const QRect seedDimensionInfoGeometry =
        toGlobalRect(selector, RegionSelectorTestAccess::dimensionInfoRect(selector));

    if (!seedRegionControlAnchorRect.isValid() || seedRegionControlAnchorRect.isEmpty() ||
        !seedDimensionInfoGeometry.isValid() || seedDimensionInfoGeometry.isEmpty()) {
        QSKIP("Seed geometry did not stabilize for tall-narrow selection verification.");
    }

    const int targetWidth =
        seedDimensionInfoGeometry.width() + kAttachmentGap + (seedRegionControlAnchorRect.width() / 2);
    if (targetWidth <= seedDimensionInfoGeometry.width() + 10 ||
        targetWidth >= seedDimensionInfoGeometry.width() + kAttachmentGap + seedRegionControlAnchorRect.width()) {
        QSKIP("Could not derive a stable narrow-width-for-control scenario.");
    }

    const QRect selectionRect(80, hostGeometry.height() - 320, targetWidth, 220);
    RegionSelectorTestAccess::setSelectionRect(selector, selectionRect);
    RegionSelectorTestAccess::setCurrentTool(selector, ToolId::Arrow);
    RegionSelectorTestAccess::syncFloatingUiLayoutFromPaint(selector, QRegion(selector.rect()));
    QCoreApplication::processEvents();
    RegionSelectorTestAccess::syncFloatingUiLayoutFromPaint(selector, QRegion(selector.rect()));
    QCoreApplication::processEvents();

    const QRect dimensionInfoGeometry =
        toGlobalRect(selector, RegionSelectorTestAccess::dimensionInfoRect(selector));
    const QRect selectionGlobalRect = toGlobalRect(selector, selectionRect);

    if (!dimensionInfoGeometry.isValid() || dimensionInfoGeometry.isEmpty()) {
        QSKIP("Tall-narrow attachment geometry did not stabilize in this environment.");
    }

    QVERIFY(!RegionSelectorTestAccess::regionControlVisible(selector));
    QCOMPARE(dimensionInfoGeometry.left(), selectionGlobalRect.left());
    QVERIFY(dimensionInfoGeometry.bottom() < selectionGlobalRect.top());
}

QTEST_MAIN(tst_RegionSelectorAttachmentLayout)
#include "tst_AttachmentLayout.moc"
