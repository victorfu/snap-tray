#include <QtTest>

#include "WindowDetectorMacFilters.h"

class tst_WindowDetectorMacFilters : public QObject
{
    Q_OBJECT

private slots:
    void testTopLevelRejectsNearTransparentWindow();
    void testTopLevelRejectsOffscreenWindow();
    void testScreenshotOverlay_data();
    void testScreenshotOverlay();
    void testAXRejectsHiddenElement();
    void testAXCacheRequiresSameWindow();
    void testAXRejectsVisibleFalseElement();
    void testPriorityContainerRoleClassification();
    void testGenericContainerRoleClassification();
    void testMenuContainerRoleClassification();
    void testMenuItemRoleClassification();
    void testAXRejectsContainerAtOrAboveRatioLimit();
    void testAXKeepsRegularRoleBelowRatioLimit();
    void testCandidateBoundsAcceptMeaningfulInset();
    void testCandidateBoundsAcceptMeaningfulAreaReduction();
    void testCandidateBoundsRejectsOutsideHitPoint();
    void testCandidateBoundsRejectsBelowMinimumSize();
    void testCandidateBoundsRejectsTinyAdjustment();
    void testPriorityContainerBeatsLeafCandidate();
    void testGenericContainerBeatsLeafCandidate();
    void testLargerContainerWinsWithinTier();
    void testLeafCandidatePrefersDeeperDepth();
};

void tst_WindowDetectorMacFilters::testTopLevelRejectsNearTransparentWindow()
{
    using namespace WindowDetectorMacFilters;
    QVERIFY(shouldRejectTopLevelByAlpha(0.0));
    QVERIFY(!shouldRejectTopLevelByAlpha(kMinVisibleWindowAlpha));
    QVERIFY(!shouldRejectTopLevelByAlpha(1.0));
    // A window that reports no alpha is kept.
    QVERIFY(!shouldRejectTopLevelByAlpha(std::nullopt));
}

void tst_WindowDetectorMacFilters::testTopLevelRejectsOffscreenWindow()
{
    using namespace WindowDetectorMacFilters;
    QVERIFY(shouldRejectTopLevelByOnscreen(false));
    QVERIFY(!shouldRejectTopLevelByOnscreen(true));
    // A window that does not report the flag is kept.
    QVERIFY(!shouldRejectTopLevelByOnscreen(std::nullopt));
}

void tst_WindowDetectorMacFilters::testScreenshotOverlay_data()
{
    QTest::addColumn<QString>("bundleId");
    QTest::addColumn<int>("layer");
    QTest::addColumn<QRectF>("bounds");
    QTest::addColumn<QRectF>("display");
    QTest::addColumn<bool>("reject");

    const QString screenshot = QStringLiteral("com.apple.screencaptureui");
    const QRectF primary(0, 0, 1920, 1080);
    const QRectF secondary(-1440, -100, 1440, 900);
    QTest::newRow("overlay") << screenshot << 24 << primary << primary << true;
    QTest::newRow("secondary-overlay") << screenshot << 24 << secondary << secondary << true;
    QTest::newRow("other-owner") << QStringLiteral("org.example.app") << 24 << primary << primary << false;
    QTest::newRow("unknown-owner") << QString() << 24 << primary << primary << false;
    QTest::newRow("menu-bar") << screenshot << 24 << QRectF(0, 0, 1920, 30) << primary << false;
    QTest::newRow("popup") << screenshot << 24 << QRectF(50, 30, 400, 500) << primary << false;
    QTest::newRow("context-menu-layer") << screenshot << 101 << primary << primary << false;
    QTest::newRow("offset") << screenshot << 24 << primary.translated(1, 0) << primary << false;
    QTest::newRow("missing-display") << screenshot << 24 << QRectF() << QRectF() << false;
}

void tst_WindowDetectorMacFilters::testScreenshotOverlay()
{
    QFETCH(QString, bundleId);
    QFETCH(int, layer);
    QFETCH(QRectF, bounds);
    QFETCH(QRectF, display);
    QFETCH(bool, reject);
    const auto lookup = [&bundleId] { return bundleId; };
    QCOMPARE(WindowDetectorMacFilters::isScreenshotOverlay(layer, bounds, display, lookup), reject);
}

void tst_WindowDetectorMacFilters::testAXCacheRequiresSameWindow()
{
    using namespace WindowDetectorMacFilters;
    QVERIFY(canReuseAxHit(42, 7, 42, 7, kAxCacheLifetimeMs - 1));
    QVERIFY(!canReuseAxHit(42, 7, 42, 8, 1));
    QVERIFY(!canReuseAxHit(42, 7, 43, 7, 1));
    QVERIFY(!canReuseAxHit(42, 0, 42, 0, 1));
    QVERIFY(!canReuseAxHit(42, 7, 42, 7, kAxCacheLifetimeMs));
}

void tst_WindowDetectorMacFilters::testAXRejectsHiddenElement()
{
    QVERIFY(WindowDetectorMacFilters::shouldRejectAxByVisibility(true, true));
}

void tst_WindowDetectorMacFilters::testAXRejectsVisibleFalseElement()
{
    QVERIFY(WindowDetectorMacFilters::shouldRejectAxByVisibility(false, false));
}

void tst_WindowDetectorMacFilters::testPriorityContainerRoleClassification()
{
    QCOMPARE(WindowDetectorMacFilters::candidateTierForRole(QStringLiteral("AXSheet")),
             WindowDetectorMacFilters::AxCandidateTier::PriorityContainer);
    QCOMPARE(WindowDetectorMacFilters::candidateTierForRole(QStringLiteral("AXDialog")),
             WindowDetectorMacFilters::AxCandidateTier::PriorityContainer);
}

void tst_WindowDetectorMacFilters::testGenericContainerRoleClassification()
{
    QCOMPARE(WindowDetectorMacFilters::candidateTierForRole(QStringLiteral("AXGroup")),
             WindowDetectorMacFilters::AxCandidateTier::GenericContainer);
    QCOMPARE(WindowDetectorMacFilters::candidateTierForRole(QStringLiteral("AXScrollArea")),
             WindowDetectorMacFilters::AxCandidateTier::GenericContainer);
    QCOMPARE(WindowDetectorMacFilters::candidateTierForRole(QStringLiteral("AXButton")),
             WindowDetectorMacFilters::AxCandidateTier::LeafControl);
}

void tst_WindowDetectorMacFilters::testMenuContainerRoleClassification()
{
    QVERIFY(WindowDetectorMacFilters::isMenuContainerRole(QStringLiteral("AXMenu")));
    QVERIFY(!WindowDetectorMacFilters::isMenuContainerRole(QStringLiteral("AXButton")));
}

void tst_WindowDetectorMacFilters::testMenuItemRoleClassification()
{
    QVERIFY(WindowDetectorMacFilters::isMenuItemRole(QStringLiteral("AXMenuItem")));
    QVERIFY(WindowDetectorMacFilters::isMenuItemRole(QStringLiteral("AXMenuBarItem")));
    QVERIFY(!WindowDetectorMacFilters::isMenuItemRole(QStringLiteral("AXRow")));
}

void tst_WindowDetectorMacFilters::testAXRejectsContainerAtOrAboveRatioLimit()
{
    const QString containerRole = QStringLiteral("AXGroup");
    QVERIFY(!WindowDetectorMacFilters::isAreaRatioAllowed(containerRole, 60.0, 100.0));
}

void tst_WindowDetectorMacFilters::testAXKeepsRegularRoleBelowRatioLimit()
{
    const QString regularRole = QStringLiteral("AXButton");
    QVERIFY(WindowDetectorMacFilters::isAreaRatioAllowed(regularRole, 89.0, 100.0));
}

void tst_WindowDetectorMacFilters::testCandidateBoundsAcceptMeaningfulInset()
{
    const QRect rawBounds(0, 0, 100, 100);
    const QRect candidateBounds(4, 0, 96, 100);
    const QPoint hitPoint(40, 40);

    QVERIFY(WindowDetectorMacFilters::shouldAcceptCandidateBounds(
        rawBounds, candidateBounds, hitPoint, 30));
}

void tst_WindowDetectorMacFilters::testCandidateBoundsAcceptMeaningfulAreaReduction()
{
    const QRect rawBounds(0, 0, 100, 100);
    const QRect candidateBounds(3, 3, 94, 94);
    const QPoint hitPoint(40, 40);

    QVERIFY(WindowDetectorMacFilters::shouldAcceptCandidateBounds(
        rawBounds, candidateBounds, hitPoint, 30));
}

void tst_WindowDetectorMacFilters::testCandidateBoundsRejectsOutsideHitPoint()
{
    const QRect rawBounds(0, 0, 120, 120);
    const QRect candidateBounds(10, 10, 80, 80);
    const QPoint hitPoint(5, 5);

    QVERIFY(!WindowDetectorMacFilters::shouldAcceptCandidateBounds(
        rawBounds, candidateBounds, hitPoint, 30));
}

void tst_WindowDetectorMacFilters::testCandidateBoundsRejectsBelowMinimumSize()
{
    const QRect rawBounds(0, 0, 120, 120);
    const QRect candidateBounds(8, 8, 20, 20);
    const QPoint hitPoint(12, 12);

    QVERIFY(!WindowDetectorMacFilters::shouldAcceptCandidateBounds(
        rawBounds, candidateBounds, hitPoint, 30));
}

void tst_WindowDetectorMacFilters::testCandidateBoundsRejectsTinyAdjustment()
{
    const QRect rawBounds(0, 0, 100, 100);
    const QRect candidateBounds(1, 1, 98, 98);
    const QPoint hitPoint(40, 40);

    QVERIFY(!WindowDetectorMacFilters::shouldAcceptCandidateBounds(
        rawBounds, candidateBounds, hitPoint, 30));
}

void tst_WindowDetectorMacFilters::testPriorityContainerBeatsLeafCandidate()
{
    QVERIFY(WindowDetectorMacFilters::shouldPreferAxCandidate(
        WindowDetectorMacFilters::AxCandidateTier::PriorityContainer, 6000.0, 2,
        WindowDetectorMacFilters::AxCandidateTier::LeafControl, 800.0, 0));
}

void tst_WindowDetectorMacFilters::testGenericContainerBeatsLeafCandidate()
{
    QVERIFY(WindowDetectorMacFilters::shouldPreferAxCandidate(
        WindowDetectorMacFilters::AxCandidateTier::GenericContainer, 5000.0, 2,
        WindowDetectorMacFilters::AxCandidateTier::LeafControl, 900.0, 0));
}

void tst_WindowDetectorMacFilters::testLargerContainerWinsWithinTier()
{
    QVERIFY(WindowDetectorMacFilters::shouldPreferAxCandidate(
        WindowDetectorMacFilters::AxCandidateTier::GenericContainer, 7200.0, 2,
        WindowDetectorMacFilters::AxCandidateTier::GenericContainer, 6400.0, 1));
}

void tst_WindowDetectorMacFilters::testLeafCandidatePrefersDeeperDepth()
{
    QVERIFY(!WindowDetectorMacFilters::shouldPreferAxCandidate(
        WindowDetectorMacFilters::AxCandidateTier::LeafControl, 900.0, 2,
        WindowDetectorMacFilters::AxCandidateTier::LeafControl, 1200.0, 1));
}

QTEST_MAIN(tst_WindowDetectorMacFilters)
#include "tst_WindowDetectorMacFilters.moc"
