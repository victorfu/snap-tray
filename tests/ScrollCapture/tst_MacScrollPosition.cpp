#include "scrollcapture/MacScrollPosition.h"

#include <QtTest>

using namespace snaptray::scrollcapture;

class tst_MacScrollPosition : public QObject
{
    Q_OBJECT
private slots:
    void scrollAreaMustCoverHitPoint();
    void pointerParkingOutsideCrop_data();
    void pointerParkingOutsideCrop();
    void embeddedWebPanel();
    void linkPreviewBounds();
    void retainedAnchorMotion();
    void finderViewportRequiresCorroboratedHeader();
    void webViewportDoesNotProveEndpoints();
    void webScrollBarStillReportsEndpoints_data();
    void webScrollBarStillReportsEndpoints();
    void nativeDocumentGeometry_data();
    void nativeDocumentGeometry();
    void viewportGeometryWithScrollBar_data();
    void viewportGeometryWithScrollBar();
    void viewportGeometryWithOnlyThumbRatio();
};

void tst_MacScrollPosition::retainedAnchorMotion()
{
    const QRectF row(-200, 325, 100, 18);
    QCOMPARE(macAnchorShift(row, row.translated(0, -128.5)).value(), 128.5);
    QCOMPARE(macAnchorShift(row, row.translated(0, 24)).value(), -24.);
    QVERIFY(!macAnchorShift(row, row.translated(1, -128)));
    QVERIFY(!macAnchorShift(row, row.adjusted(0, 0, 0, -1)));
    QVERIFY(!macAnchorShift(row, {}));
}

void tst_MacScrollPosition::scrollAreaMustCoverHitPoint()
{
    const QPoint hit(736, 450);
    QVERIFY(!macScrollAreaContainsPoint(QRect(0, 956, 234, 72), hit)); // Safari, #428
    QVERIFY(!macScrollAreaContainsPoint(QRect(), QPoint()));
    QVERIFY(macScrollAreaContainsPoint(QRect(123, 123, 1324, 833), hit));
    QVERIFY(macScrollAreaContainsPoint(QRect(-800, 0, 800, 600), QPoint(-1, 599)));
}

void tst_MacScrollPosition::pointerParkingOutsideCrop_data()
{
    QTest::addColumn<int>("left");
    QTest::addColumn<int>("right");
    QTest::addColumn<int>("expectedX");
    QTest::newRow("overlay") << 17 << 17 << 5;
    QTest::newRow("left track") << 15 << 0 << 5;
    QTest::newRow("right track") << 0 << 15 << 954;
    QTest::newRow("no side margin") << 0 << 0 << -1;
    QTest::newRow("both insets touch content") << 5 << 5 << -1;
    QTest::newRow("only right inset clears content") << 5 << 6 << 954;
}

void tst_MacScrollPosition::pointerParkingOutsideCrop()
{
    QFETCH(int, left);
    QFETCH(int, right);
    QFETCH(int, expectedX);
    for (const QPoint origin : {QPoint(150, 203), QPoint(-1770, -697)}) {
        const QRect viewport(origin, QSize(960, 577));
        const QRect crop = viewport.adjusted(left, 1, -right, -1);
        const QPoint hit = crop.center();
        const auto point = macPointerParkingPoint(viewport, crop, hit);
        const auto rightEdge = macPointerEdge(viewport, crop, hit, Qt::RightEdge);
        QCOMPARE(rightEdge.has_value(), right > 5);
        if (rightEdge) QCOMPARE(*rightEdge, QPoint(viewport.right() - 5, hit.y()));
        QCOMPARE(point.has_value(), expectedX >= 0);
        if (point) {
            QCOMPARE(*point, QPoint(origin.x() + expectedX, hit.y()));
            QVERIFY(viewport.contains(*point));
            QVERIFY(!crop.contains(*point));
        }
        QVERIFY(!macPointerParkingPoint(viewport, crop, origin));
        QVERIFY(!macPointerParkingPoint(viewport, crop.translated(0, 2), hit));
    }
}

void tst_MacScrollPosition::linkPreviewBounds()
{
    const QRectF area(49, 107, 996, 673);
    const QRectF tooltip(470, 609, 200, 34);
    QVERIFY(macHoverTooltipBounds(area, tooltip, {470, 590}));
    QVERIFY(!macHoverTooltipBounds(area, tooltip, {460, 590}));
    QVERIFY(!macHoverTooltipBounds(area, tooltip, {470, 520}));
    QVERIFY(!macHoverTooltipBounds(area, tooltip.adjusted(0, 0, 0, 120), {470, 590}));
    const QRectF window(-1100, 52, 1030, 715);
    QVERIFY(macLinkPreviewBounds(window, {-1100, 743, 380, 24}));
    QVERIFY(macLinkPreviewBounds(window, {-454, 740, 380, 24}));
    QVERIFY(!macLinkPreviewBounds(window, {-1100, 743, 1030, 24}));
    QVERIFY(!macLinkPreviewBounds(window, {-1100, 660, 380, 107}));
    QVERIFY(!macLinkPreviewBounds(window, {-1100, 500, 380, 24}));
    QVERIFY(!macLinkPreviewBounds(window, {-900, 743, 380, 24}));
    QVERIFY(macLinkPreviewBounds(window, {-1101, 746, 299, 22}));
    QVERIFY(!macLinkPreviewBounds(window, {-1102, 743, 380, 24}));
}

void tst_MacScrollPosition::embeddedWebPanel()
{
    const QRect window(32, 32, 1030, 750);
    ScrollAreaSnapshot panel;
    panel.bounds = QRect(62, 287, 970, 250);
    panel.availableLevels = 2;
    panel.processId = 42;
    panel.diagnostics = {{"bundleIdentifier", "com.apple.Safari"},
                         {"contentsRole", "AXWebArea"}, {"hasVerticalScrollBar", false},
                         {"rolePath", QJsonArray{"AXLink", "AXWebArea", "AXScrollArea",
                                                 "AXWebArea", "AXScrollArea", "AXWindow"}}};
    QVERIFY(macEmbeddedWebPanel(panel, window));
    auto parent = panel;
    parent.availableLevels = 1;
    parent.bounds = QRect(32, 104, 1030, 678);
    QVERIFY(macWebPanelParent(panel, parent));
    QVERIFY(!macEmbeddedWebPanel(parent, window));
    auto other = parent;
    other.diagnostics.insert("bundleIdentifier", "com.google.Chrome");
    QVERIFY(!macWebPanelParent(panel, other));
    other = parent;
    other.processId++;
    QVERIFY(!macWebPanelParent(panel, other));
    other = parent;
    other.bounds.translate(100, 0);
    QVERIFY(!macWebPanelParent(panel, other));
    other = parent;
    other.bounds.setHeight(460);
    QVERIFY(!macWebPanelParent(panel, other));
    other = parent;
    other.availableLevels++;
    QVERIFY(!macWebPanelParent(panel, other));

    panel.position.fraction = 0.0;
    QVERIFY(!macEmbeddedWebPanel(panel, window));
    panel.position = {};
    panel.position.contentHeight = 251;
    QVERIFY(!macEmbeddedWebPanel(panel, window));
    panel.position = {};
    panel.diagnostics.insert("hasVerticalScrollBar", true);
    QVERIFY(!macEmbeddedWebPanel(panel, window));
    panel.diagnostics.insert("hasVerticalScrollBar", false);
    panel.availableLevels = 1;
    panel.diagnostics.insert("rolePath", QJsonArray{"AXLink", "AXWebArea", "AXScrollArea"});
    QVERIFY(macEmbeddedWebPanel(panel, window));
    panel.diagnostics.insert("bundleIdentifier", "com.google.Chrome");
    QVERIFY(!macEmbeddedWebPanel(panel, window));
}

void tst_MacScrollPosition::finderViewportRequiresCorroboratedHeader()
{
    const QRect area(385, 107, 665, 463);
    const QRect header(385, 107, 665, 28);
    const QRect track(1032, 134, 19, 437);
    const auto body = finderListViewport(area, header, track);
    QCOMPARE(body, QRect(385, 135, 665, 435));
    QVERIFY(!macScrollAreaContainsPoint(body, QPoint(700, 134)));
    QVERIFY(macScrollAreaContainsPoint(body, QPoint(700, 135)));
    QVERIFY(finderListViewport(area, header, {}).isEmpty());
    QVERIFY(finderListViewport(area, header.translated(0, 1), track).isEmpty());
    QVERIFY(finderListViewport(area, header.adjusted(0, 0, -1, 0), track).isEmpty());
    QVERIFY(finderListViewport(area, header, track.translated(0, -2)).isEmpty());
    QVERIFY(finderListViewport(area, header, track.translated(80, 0)).isEmpty());
    QVERIFY(finderListViewport(area, area, track).isEmpty());
}

void tst_MacScrollPosition::webViewportDoesNotProveEndpoints()
{
    // Chrome #265: both frames are the viewport even after the page scrolls.
    const QRectF viewport(0, 120, 1470, 836);
    ScrollPosition position;
    resolveMacScrollPosition(position, viewport, QStringLiteral("AXWebArea"), viewport);
    QVERIFY(!position.contentHeight);
    QVERIFY(!position.offset);
    QVERIFY(!position.viewportRatio);
    QVERIFY(!position.fraction);
    QVERIFY(!position.atTop);
    QVERIFY(!position.atBottom);
    QVERIFY(position.sources.isEmpty());
    // Unknown end must not activate the probe's early-exit guard.
    QVERIFY(!position.atBottom.value_or(false));
}

void tst_MacScrollPosition::webScrollBarStillReportsEndpoints_data()
{
    QTest::addColumn<double>("fraction");
    QTest::addColumn<bool>("top");
    QTest::addColumn<bool>("bottom");
    QTest::newRow("top") << 0.0 << true << false;
    QTest::newRow("middle") << 0.5 << false << false;
    QTest::newRow("bottom") << 1.0 << false << true;
}

void tst_MacScrollPosition::webScrollBarStillReportsEndpoints()
{
    QFETCH(double, fraction);
    QFETCH(bool, top);
    QFETCH(bool, bottom);
    const QRectF viewport(0, 120, 1470, 836);
    ScrollPosition position;
    position.fraction = fraction;
    position.sources << QStringLiteral("AXVerticalScrollBar.AXValue");
    resolveMacScrollPosition(position, viewport, QStringLiteral("AXWebArea"), viewport);
    QCOMPARE(position.atTop.value(), top);
    QCOMPARE(position.atBottom.value(), bottom);
    QVERIFY(!position.offset);
    QVERIFY(!position.contentHeight);
    QCOMPARE(position.sources.size(), 1);

    // If a real scrollbar also supplies a visible/content ratio, keep its
    // geometry rather than replacing it with the AXWebArea viewport height.
    position.viewportRatio = 0.25;
    resolveMacScrollPosition(position, viewport, QStringLiteral("AXWebArea"), viewport);
    QCOMPARE(position.contentHeight.value(), 3344.0);
    QCOMPARE(position.offset.value(), fraction * 2508.0);
    QCOMPARE(position.atTop.value(), top);
    QCOMPARE(position.atBottom.value(), bottom);
}

void tst_MacScrollPosition::nativeDocumentGeometry_data()
{
    QTest::addColumn<double>("height");
    QTest::addColumn<double>("offset");
    QTest::addColumn<bool>("top");
    QTest::addColumn<bool>("bottom");
    QTest::newRow("top") << 2000.0 << 0.0 << true << false;
    QTest::newRow("middle") << 2000.0 << 120.0 << false << false;
    QTest::newRow("bottom") << 2000.0 << 1500.0 << false << true;
    QTest::newRow("fits") << 500.0 << 0.0 << true << true;
}

void tst_MacScrollPosition::nativeDocumentGeometry()
{
    QFETCH(double, height);
    QFETCH(double, offset);
    QFETCH(bool, top);
    QFETCH(bool, bottom);
    ScrollPosition position;
    resolveMacScrollPosition(position, QRectF(0, 100, 800, 500), QStringLiteral("AXOutline"),
                             QRectF(0, 100 - offset, 800, height));
    QCOMPARE(position.contentHeight.value(), height);
    QCOMPARE(position.offset.value(), offset);
    QCOMPARE(position.atTop.value(), top);
    QCOMPARE(position.atBottom.value(), bottom);
    QCOMPARE(position.sources, QStringList{QStringLiteral("AXContents")});
}

void tst_MacScrollPosition::viewportGeometryWithScrollBar_data()
{
    QTest::addColumn<double>("fraction");
    QTest::addColumn<bool>("hasRatio");
    QTest::newRow("settings-top") << 0.0 << true;
    QTest::newRow("settings-scrolled") << 0.9532871972318339 << true;
    QTest::newRow("settings-bottom") << 1.0 << true;
    QTest::newRow("fraction-only-top") << 0.0 << false;
    QTest::newRow("fraction-only-middle") << 0.5 << false;
    QTest::newRow("fraction-only-bottom") << 1.0 << false;
}

void tst_MacScrollPosition::viewportGeometryWithScrollBar()
{
    QFETCH(double, fraction);
    QFETCH(bool, hasRatio);
    const QRectF viewport(695, 211, 232, 527);
    constexpr double ratio = 0.5113421550094518;
    ScrollPosition position;
    position.fraction = fraction;
    position.sources << QStringLiteral("AXVerticalScrollBar.AXValue");
    if (hasRatio) {
        position.viewportRatio = ratio;
        position.sources << QStringLiteral("AXValueIndicator");
    }
    const QStringList sources = position.sources;
    resolveMacScrollPosition(position, viewport, QStringLiteral("AXOutline"), viewport);
    QCOMPARE(position.atTop.value(), fraction == 0.0);
    QCOMPARE(position.atBottom.value(), fraction == 1.0);
    QCOMPARE(position.sources, sources);
    if (hasRatio) {
        QCOMPARE(position.contentHeight.value(), viewport.height() / ratio);
        QCOMPARE(position.offset.value(), fraction * (viewport.height() / ratio - viewport.height()));
    } else {
        QVERIFY(!position.contentHeight);
        QVERIFY(!position.offset);
        QVERIFY(!position.viewportRatio);
    }
}

void tst_MacScrollPosition::viewportGeometryWithOnlyThumbRatio()
{
    const QRectF viewport(695, 211, 232, 527);
    ScrollPosition position;
    position.viewportRatio = 0.5;
    position.sources << QStringLiteral("AXValueIndicator");
    resolveMacScrollPosition(position, viewport, QStringLiteral("AXOutline"), viewport);
    QCOMPARE(position.contentHeight.value(), 1054.0);
    QVERIFY(!position.offset);
    QVERIFY(!position.fraction);
    QVERIFY(!position.atTop);
    QVERIFY(!position.atBottom);
    QCOMPARE(position.sources, QStringList{QStringLiteral("AXValueIndicator")});
}

QTEST_GUILESS_MAIN(tst_MacScrollPosition)
#include "tst_MacScrollPosition.moc"
