#include <QtTest/QtTest>

#include <QWidget>
#include <memory>

#include "cursor/CursorAuthority.h"
#include "cursor/CursorManager.h"
#include "cursor/CursorStyleCatalog.h"

namespace {
void verifyMoveCursor(const QCursor& cursor)
{
#ifdef Q_OS_MACOS
    const QCursor expected =
        CursorStyleCatalog::instance().cursorForStyle(CursorStyleSpec::fromShape(Qt::SizeAllCursor));
    QCOMPARE(cursor.shape(), Qt::BitmapCursor);
    QVERIFY(!cursor.pixmap().isNull());
    QCOMPARE(cursor.hotSpot(), expected.hotSpot());
    QCOMPARE(cursor.pixmap().deviceIndependentSize(),
             expected.pixmap().deviceIndependentSize());
#else
    QCOMPARE(cursor.shape(), Qt::SizeAllCursor);
#endif
}
}  // namespace

class TestCursorManagerWidget : public QWidget
{
    Q_OBJECT
public:
    int cleanupCount() const { return receivers(SIGNAL(destroyed(QObject*))); }
};

class TestCursorManager : public QObject
{
    Q_OBJECT

private slots:
    void clearDoesNotAccumulateConnections()
    {
        auto& manager = CursorManager::instance();
        auto& authority = CursorAuthority::instance();
        auto widget = std::make_unique<TestCursorManagerWidget>();
        manager.registerWidget(widget.get());
        const auto initial = widget->cleanupCount();
        for (int i = 0; i < 20; ++i) {
            manager.clearAllForWidget(widget.get());
            manager.pushCursorForWidget(widget.get(), CursorContext::Hover, Qt::ArrowCursor);
        }
        QCOMPARE(widget->cleanupCount(), initial);
        auto* key = widget.get();
        QVERIFY(!authority.surfaceIdForWidget(key).isEmpty());
        widget.reset();
        QVERIFY(authority.surfaceIdForWidget(key).isEmpty());
    }
    void testShadowModeKeepsLegacyCursor();
    void testAuthorityModeUsesResolvedCursorAndRestores();
    void testSelectionDragUsesArrowAndRestores();
    void testSelectionBodyUsesArrowCursor();
    void testWindowEdgeUsesResizeMapping_data();
    void testWindowEdgeUsesResizeMapping();
};

void TestCursorManager::testShadowModeKeepsLegacyCursor()
{
    TestCursorManagerWidget widget;
    auto& manager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    manager.registerWidget(&widget);
    authority.registerWidgetSurface(&widget, QStringLiteral("UnknownSurface"),
                                    CursorSurfaceMode::Shadow);

    manager.pushCursorForWidget(&widget, CursorContext::Tool, Qt::CrossCursor);
    authority.submitWidgetRequest(
        &widget, QStringLiteral("floating.overlay"), CursorRequestSource::Overlay,
        CursorStyleSpec::fromShape(Qt::PointingHandCursor));
    manager.reapplyCursorForWidget(&widget);

    QCOMPARE(widget.cursor().shape(), Qt::CrossCursor);

    authority.clearWidgetRequest(&widget, QStringLiteral("floating.overlay"));
    manager.unregisterWidget(&widget);
}

void TestCursorManager::testAuthorityModeUsesResolvedCursorAndRestores()
{
    TestCursorManagerWidget widget;
    auto& manager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    manager.registerWidget(&widget);
    authority.registerWidgetSurface(&widget, QStringLiteral("RegionSelector"),
                                    CursorSurfaceMode::Authority);

    manager.pushCursorForWidget(&widget, CursorContext::Tool, Qt::CrossCursor);
    manager.reapplyCursorForWidget(&widget);
    QCOMPARE(widget.cursor().shape(), Qt::CrossCursor);

    authority.submitWidgetRequest(
        &widget, QStringLiteral("floating.overlay"), CursorRequestSource::Overlay,
        CursorStyleSpec::fromShape(Qt::PointingHandCursor));
    manager.reapplyCursorForWidget(&widget);

    QCOMPARE(widget.cursor().shape(), Qt::PointingHandCursor);
    QVERIFY(authority.lastLegacyComparisonMismatched(authority.surfaceIdForWidget(&widget)));

    authority.clearWidgetRequest(&widget, QStringLiteral("floating.overlay"));
    manager.reapplyCursorForWidget(&widget);
    QCOMPARE(widget.cursor().shape(), Qt::CrossCursor);

    manager.unregisterWidget(&widget);
}

void TestCursorManager::testSelectionDragUsesArrowAndRestores()
{
    TestCursorManagerWidget widget;
    auto& manager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    manager.registerWidget(&widget);
    authority.registerWidgetSurface(&widget, QStringLiteral("RegionSelector"),
                                    CursorSurfaceMode::Authority);

    manager.pushCursorForWidget(&widget, CursorContext::Tool, Qt::CrossCursor);
    manager.reapplyCursorForWidget(&widget);
    QCOMPARE(widget.cursor().shape(), Qt::CrossCursor);

    manager.setDragStateForWidget(&widget, DragState::SelectionDrag);
    QCOMPARE(widget.cursor().shape(), Qt::ArrowCursor);

    manager.setDragStateForWidget(&widget, DragState::WidgetDrag);
    QCOMPARE(widget.cursor().shape(), Qt::ClosedHandCursor);

    manager.setDragStateForWidget(&widget, DragState::None);
    QCOMPARE(widget.cursor().shape(), Qt::CrossCursor);

    manager.unregisterWidget(&widget);
}

void TestCursorManager::testSelectionBodyUsesArrowCursor()
{
    TestCursorManagerWidget widget;
    auto& manager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    manager.registerWidget(&widget);
    authority.registerWidgetSurface(&widget, QStringLiteral("RegionSelector"),
                                    CursorSurfaceMode::Authority);

    manager.pushCursorForWidget(&widget, CursorContext::Tool, Qt::CrossCursor);
    manager.setHoverTargetForWidget(&widget, HoverTarget::SelectionBody);
    QCOMPARE(widget.cursor().shape(), Qt::ArrowCursor);

    manager.setDragStateForWidget(&widget, DragState::SelectionDrag);
    QCOMPARE(widget.cursor().shape(), Qt::ArrowCursor);

    manager.setDragStateForWidget(&widget, DragState::None);
    QCOMPARE(widget.cursor().shape(), Qt::ArrowCursor);

    // Annotations keep the move cursor.
    manager.setHoverTargetForWidget(&widget, HoverTarget::Annotation);
    verifyMoveCursor(widget.cursor());

    manager.unregisterWidget(&widget);
}

void TestCursorManager::testWindowEdgeUsesResizeMapping_data()
{
    QTest::addColumn<int>("edge");
    QTest::addColumn<int>("expectedCursor");

    QTest::newRow("left") << static_cast<int>(ResizeHandler::Edge::Left)
                           << static_cast<int>(Qt::SizeHorCursor);
    QTest::newRow("top") << static_cast<int>(ResizeHandler::Edge::Top)
                          << static_cast<int>(Qt::SizeVerCursor);
    QTest::newRow("top-left") << static_cast<int>(ResizeHandler::Edge::TopLeft)
                               << static_cast<int>(Qt::SizeFDiagCursor);
    QTest::newRow("top-right") << static_cast<int>(ResizeHandler::Edge::TopRight)
                                << static_cast<int>(Qt::SizeBDiagCursor);
}

void TestCursorManager::testWindowEdgeUsesResizeMapping()
{
    QFETCH(int, edge);
    QFETCH(int, expectedCursor);

    TestCursorManagerWidget widget;
    auto& manager = CursorManager::instance();
    auto& authority = CursorAuthority::instance();

    manager.registerWidget(&widget);
    authority.registerWidgetSurface(&widget, QStringLiteral("PinWindow"),
                                    CursorSurfaceMode::Authority);

    manager.pushCursorForWidget(&widget, CursorContext::Tool, Qt::ArrowCursor);
    manager.setHoverTargetForWidget(&widget, HoverTarget::WindowEdge, edge);
    QCOMPARE(widget.cursor().shape(), static_cast<Qt::CursorShape>(expectedCursor));

    manager.unregisterWidget(&widget);
}

QTEST_MAIN(TestCursorManager)
#include "tst_CursorManager.moc"
