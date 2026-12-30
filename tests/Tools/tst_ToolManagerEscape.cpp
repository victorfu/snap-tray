#include <QtTest/QtTest>
#include <QSignalSpy>

#include "tools/ToolManager.h"
#include "tools/IToolHandler.h"
#include "annotations/AnnotationLayer.h"
#include "annotations/ArrowAnnotation.h"
#include "annotations/ShapeAnnotation.h"
#include "region/ShapeAnnotationEditor.h"

class FakeEscapeHandler : public IToolHandler
{
public:
    explicit FakeEscapeHandler(bool escapeHandled)
        : m_escapeHandled(escapeHandled)
    {
    }

    ToolId toolId() const override
    {
        return ToolId::Pencil;
    }

    bool handleEscape(ToolContext* ctx) override
    {
        Q_UNUSED(ctx);
        ++m_escapeCallCount;
        return m_escapeHandled;
    }

    int escapeCallCount() const
    {
        return m_escapeCallCount;
    }

private:
    bool m_escapeHandled = false;
    int m_escapeCallCount = 0;
};

class TestToolManagerEscape : public QObject
{
    Q_OBJECT

private slots:
    void testHandleEscape_ClearsSelectionWhenHandlerIgnoresEscape();
    void testHandleEscape_PreservesSelectionWhenHandlerConsumesEscape();
    void testHandleEscape_ReturnsFalseWhenNothingHandled();
    void shapeEscapeRestoresTransform();
    void switchCancelsPendingDrawing_data();
    void switchCancelsPendingDrawing();

private:
    static void addSelectableArrow(AnnotationLayer& layer)
    {
        auto arrow = std::make_unique<ArrowAnnotation>(
            QPoint(10, 10), QPoint(120, 90), Qt::red, 3);
        layer.addItem(std::move(arrow));
        layer.setSelectedIndex(0);
    }
};

void TestToolManagerEscape::testHandleEscape_ClearsSelectionWhenHandlerIgnoresEscape()
{
    ToolManager manager;
    AnnotationLayer layer;
    manager.setAnnotationLayer(&layer);

    auto* handler = new FakeEscapeHandler(false);
    manager.registerHandler(std::unique_ptr<IToolHandler>(handler));
    manager.setCurrentTool(ToolId::Pencil);

    addSelectableArrow(layer);
    QCOMPARE(layer.selectedIndex(), 0);

    QSignalSpy repaintSpy(&manager, &ToolManager::needsRepaint);

    const bool handled = manager.handleEscape();
    QVERIFY(handled);
    QCOMPARE(handler->escapeCallCount(), 1);
    QCOMPARE(layer.selectedIndex(), -1);
    QCOMPARE(repaintSpy.count(), 1);
}

void TestToolManagerEscape::testHandleEscape_PreservesSelectionWhenHandlerConsumesEscape()
{
    ToolManager manager;
    AnnotationLayer layer;
    manager.setAnnotationLayer(&layer);

    auto* handler = new FakeEscapeHandler(true);
    manager.registerHandler(std::unique_ptr<IToolHandler>(handler));
    manager.setCurrentTool(ToolId::Pencil);

    addSelectableArrow(layer);
    QCOMPARE(layer.selectedIndex(), 0);

    QSignalSpy repaintSpy(&manager, &ToolManager::needsRepaint);

    const bool handled = manager.handleEscape();
    QVERIFY(handled);
    QCOMPARE(handler->escapeCallCount(), 1);
    QCOMPARE(layer.selectedIndex(), 0);
    QCOMPARE(repaintSpy.count(), 0);
}

void TestToolManagerEscape::testHandleEscape_ReturnsFalseWhenNothingHandled()
{
    ToolManager manager;
    AnnotationLayer layer;
    manager.setAnnotationLayer(&layer);

    auto* handler = new FakeEscapeHandler(false);
    manager.registerHandler(std::unique_ptr<IToolHandler>(handler));
    manager.setCurrentTool(ToolId::Pencil);

    QSignalSpy repaintSpy(&manager, &ToolManager::needsRepaint);

    const bool handled = manager.handleEscape();
    QVERIFY(!handled);
    QCOMPARE(handler->escapeCallCount(), 1);
    QCOMPARE(layer.selectedIndex(), -1);
    QCOMPARE(repaintSpy.count(), 0);
}

void TestToolManagerEscape::switchCancelsPendingDrawing_data()
{
    QTest::addColumn<ToolId>("tool");
    QTest::newRow("pencil") << ToolId::Pencil;
    QTest::newRow("shape") << ToolId::Shape;
}

void TestToolManagerEscape::switchCancelsPendingDrawing()
{
    QFETCH(ToolId, tool);
    AnnotationLayer layer;
    ToolManager manager;
    manager.setAnnotationLayer(&layer);
    manager.registerDefaultHandlers();
    manager.setCurrentTool(tool);
    manager.handleMousePress(QPoint(10, 10));
    manager.handleMouseMove(QPoint(50, 40));
    QVERIFY(manager.isDrawing());
    manager.setCurrentTool(ToolId::Selection);
    manager.handleMouseRelease(QPoint(50, 40));
    manager.setCurrentTool(tool);
    manager.handleMouseMove(QPoint(80, 90));
    QVERIFY(!manager.isDrawing());
    QVERIFY(layer.isEmpty());
    manager.handleMousePress(QPoint(10, 10));
    manager.handleMouseMove(QPoint(30, 30));
    manager.handleMouseRelease(QPoint(30, 30));
    QCOMPARE(layer.itemCount(), size_t(1));
}

// #237: Escape during a shape rotation puts the shape back instead of
// keeping the half-done rotation.
void TestToolManagerEscape::shapeEscapeRestoresTransform()
{
    ToolManager manager;
    AnnotationLayer layer;
    ShapeAnnotationEditor editor;
    editor.setAnnotationLayer(&layer);
    manager.setAnnotationLayer(&layer);
    manager.setShapeAnnotationEditor(&editor);
    manager.registerDefaultHandlers();
    manager.setCurrentTool(ToolId::Shape);
    layer.addItem(std::make_unique<ShapeAnnotation>(QRect(10, 10, 40, 30), ShapeType::Rectangle, Qt::red, 3, false));
    layer.setSelectedIndex(0);
    editor.startTransformation(QPoint(60, 25), GizmoHandle::Rotation);
    editor.updateTransformation(QPoint(30, 60));
    auto* shape = static_cast<ShapeAnnotation*>(layer.itemAt(0));
    QVERIFY(shape->rotation() != 0.0);
    QVERIFY(manager.handleEscape());
    QCOMPARE(shape->rotation(), 0.0);
    QVERIFY(!editor.isTransforming());
}

QTEST_MAIN(TestToolManagerEscape)
#include "tst_ToolManagerEscape.moc"
