#include <QtTest>
#include <QWidget>
#include <QTextEdit>
#include <QFontMetrics>
#include <QTextBlock>
#include <QTextLayout>
#include <QTextDocument>
#include "annotations/TextBoxAnnotation.h"
#include "history/AnnotationSerializer.h"
#include "utils/TextLayoutUtils.h"
#include "TextFormattingState.h"
#include "TransformationGizmo.h"
#include "annotations/AnnotationLayer.h"
#include "region/TextAnnotationEditor.h"
#include "InlineTextEditor.h"
#include <QPoint>
#include <QPointF>

/**
 * @brief Standalone test class for TextAnnotationEditor logic.
 *
 * Since TextAnnotationEditor depends on AnnotationLayer and InlineTextEditor,
 * we test the core logic directly here without needing those dependencies.
 */
class tst_TextAnnotationEditor : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    // TextFormattingState tests
    void testTextFormattingStateDefault();
    void testTextFormattingStateToQFont();
    void testTextFormattingStateFromQFont();

    // Edit session guard tests
    void testFinishEditing_DuplicateCommitIgnored();
    void testCancelEditing_DisarmsSession();
    void dragIsOneUndoStep();
    void escapeCancelRestores();
    void reEditIsOneUndoStep();
    void emptyReEditRecordsNothingAndStaysVisible();
    void reEditSurvivesItemRemovedUnderneath();
    void dragReleaseDoesNotEndReEdit();
    void testInlineTextEditor_ClampedNewTextBaseline();
    void testInlineTextEditor_NewBoxAfterReEdit();
    void testInlineTextEditor_PreserveExistingTextBaseline();
    void testInlineTextEditor_CommittedBaselineMatchesRequestedBaseline();
    void testInlineTextEditor_BaselineStableAcrossSessions();
    void testInlineTextEditor_UsesBlueFocusBorderStyle();
    void testInlineTextEditor_UsesDarkBackdropForLightText();
    void testTextLayoutRoundtrip_data();
    void testTextLayoutRoundtrip();
};

void tst_TextAnnotationEditor::initTestCase()
{
}

void tst_TextAnnotationEditor::cleanupTestCase()
{
}

void tst_TextAnnotationEditor::testTextFormattingStateDefault()
{
    TextFormattingState state;
    QCOMPARE(state.bold, true);
    QCOMPARE(state.italic, false);
    QCOMPARE(state.underline, false);
    QCOMPARE(state.fontSize, 16);
    QVERIFY(state.fontFamily.isEmpty());
}

void tst_TextAnnotationEditor::testTextFormattingStateToQFont()
{
    TextFormattingState state;
    state.bold = true;
    state.italic = true;
    state.underline = true;
    state.fontSize = 24;
    state.fontFamily = "Arial";

    QFont font = state.toQFont();

    QCOMPARE(font.bold(), true);
    QCOMPARE(font.italic(), true);
    QCOMPARE(font.underline(), true);
    QCOMPARE(font.pointSize(), 24);
    QCOMPARE(font.family(), QString("Arial"));
}

void tst_TextAnnotationEditor::testTextFormattingStateFromQFont()
{
    QFont font;
    font.setBold(true);
    font.setItalic(false);
    font.setUnderline(true);
    font.setPointSize(18);
    font.setFamily("Courier New");

    TextFormattingState state = TextFormattingState::fromQFont(font);

    QCOMPARE(state.bold, true);
    QCOMPARE(state.italic, false);
    QCOMPARE(state.underline, true);
    QCOMPARE(state.fontSize, 18);
    QCOMPARE(state.fontFamily, QString("Courier New"));
}

void tst_TextAnnotationEditor::testFinishEditing_DuplicateCommitIgnored()
{
    QWidget parent;
    AnnotationLayer layer;
    InlineTextEditor inlineEditor(&parent);
    TextAnnotationEditor editor;
    editor.setAnnotationLayer(&layer);
    editor.setTextEditor(&inlineEditor);
    editor.setParentWidget(&parent);

    editor.startEditing(QPoint(120, 140), QRect(0, 0, 800, 600), QColor(Qt::red));

    const bool firstCommit = editor.finishEditing("dedupe", QPoint(120, 140), QColor(Qt::red));
    const bool secondCommit = editor.finishEditing("dedupe", QPoint(120, 140), QColor(Qt::red));

    QVERIFY(firstCommit);
    QVERIFY(!secondCommit);
    QCOMPARE(layer.itemCount(), static_cast<size_t>(1));
}

void tst_TextAnnotationEditor::testCancelEditing_DisarmsSession()
{
    QWidget parent;
    AnnotationLayer layer;
    InlineTextEditor inlineEditor(&parent);
    TextAnnotationEditor editor;
    editor.setAnnotationLayer(&layer);
    editor.setTextEditor(&inlineEditor);
    editor.setParentWidget(&parent);

    editor.startEditing(QPoint(80, 90), QRect(0, 0, 800, 600), QColor(Qt::red));
    editor.cancelEditing();

    const bool committedAfterCancel =
        editor.finishEditing("should-not-commit", QPoint(80, 90), QColor(Qt::red));
    QVERIFY(!committedAfterCancel);
    QCOMPARE(layer.itemCount(), static_cast<size_t>(0));
}

void tst_TextAnnotationEditor::testInlineTextEditor_ClampedNewTextBaseline()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);
    QSignalSpy finishedSpy(&inlineEditor, &InlineTextEditor::editingFinished);

    const QRect bounds(0, 0, 200, 120);
    const QPoint requestedBaseline(195, 110);
    inlineEditor.startEditing(requestedBaseline, bounds);
    inlineEditor.textEdit()->setPlainText("edge");
    inlineEditor.finishEditing();

    QCOMPARE(finishedSpy.count(), 1);
    const QList<QVariant> args = finishedSpy.takeFirst();
    QCOMPARE(args.size(), 2);
    const QPoint committedBaseline = args.at(1).toPoint();

    // New text should commit at the clamped on-screen input location.
    QVERIFY(committedBaseline.x() < requestedBaseline.x());
    QVERIFY(committedBaseline != requestedBaseline);
}

void tst_TextAnnotationEditor::testInlineTextEditor_NewBoxAfterReEdit()
{
    QWidget parent;
    parent.resize(900, 400);
    InlineTextEditor editor(&parent);
    const QPoint atRight(880, 100);
    editor.startEditing(atRight, parent.rect());
    const QRect fresh = editor.textEdit()->geometry();
    QVERIFY(parent.rect().contains(fresh));
    editor.cancelEditing();

    editor.startEditingExisting({40, 100}, parent.rect(), QStringLiteral("wide\ntext"), 700);
    QVERIFY(editor.textEdit()->width() > fresh.width());
    editor.finishEditing();
    editor.startEditing(atRight, parent.rect());
    QCOMPARE(editor.textEdit()->geometry(), fresh);
}

void tst_TextAnnotationEditor::testInlineTextEditor_PreserveExistingTextBaseline()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);
    QSignalSpy finishedSpy(&inlineEditor, &InlineTextEditor::editingFinished);

    const QRect bounds(0, 0, 200, 120);
    const QPoint existingBaseline(195, 110);
    inlineEditor.startEditingExisting(existingBaseline, bounds, "old");
    inlineEditor.textEdit()->setPlainText("updated");
    inlineEditor.finishEditing();

    QCOMPARE(finishedSpy.count(), 1);
    const QList<QVariant> args = finishedSpy.takeFirst();
    QCOMPARE(args.size(), 2);
    const QPoint committedBaseline = args.at(1).toPoint();

    // Re-edit should keep the original annotation baseline unless user drags.
    QCOMPARE(committedBaseline, existingBaseline);
}

void tst_TextAnnotationEditor::testInlineTextEditor_CommittedBaselineMatchesRequestedBaseline()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);
    QSignalSpy finishedSpy(&inlineEditor, &InlineTextEditor::editingFinished);

    const QRect bounds(0, 0, 420, 260);
    const QPoint requestedBaseline(140, 120);  // Keep away from edges (no clamp).
    inlineEditor.startEditing(requestedBaseline, bounds);
    QVERIFY(inlineEditor.textEdit() != nullptr);
    const QFontMetrics fm(inlineEditor.font());
    constexpr int kExpectedTextInset = 5;  // 1px border + 4px padding
    QCOMPARE(inlineEditor.textEdit()->geometry().x(), requestedBaseline.x() - kExpectedTextInset);
    QCOMPARE(inlineEditor.textEdit()->geometry().y(),
             requestedBaseline.y() - (fm.ascent() + kExpectedTextInset));
    inlineEditor.textEdit()->setPlainText("A");
    inlineEditor.finishEditing();

    QCOMPARE(finishedSpy.count(), 1);
    const QList<QVariant> args = finishedSpy.takeFirst();
    QCOMPARE(args.size(), 2);
    const QPoint committedBaseline = args.at(1).toPoint();
    QCOMPARE(committedBaseline, requestedBaseline);
}

void tst_TextAnnotationEditor::testInlineTextEditor_BaselineStableAcrossSessions()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);
    QSignalSpy finishedSpy(&inlineEditor, &InlineTextEditor::editingFinished);

    const QRect bounds(0, 0, 500, 320);
    const QPoint requestedBaseline(220, 160);  // Keep away from edges (no clamp).

    inlineEditor.startEditing(requestedBaseline, bounds);
    inlineEditor.textEdit()->setPlainText("first");
    inlineEditor.finishEditing();

    inlineEditor.startEditing(requestedBaseline, bounds);
    inlineEditor.textEdit()->setPlainText("second");
    inlineEditor.finishEditing();

    QCOMPARE(finishedSpy.count(), 2);
    const QPoint firstBaseline = finishedSpy.at(0).at(1).toPoint();
    const QPoint secondBaseline = finishedSpy.at(1).at(1).toPoint();

    QCOMPARE(firstBaseline, secondBaseline);
    QCOMPARE(firstBaseline, requestedBaseline);
}

void tst_TextAnnotationEditor::testInlineTextEditor_UsesBlueFocusBorderStyle()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);

    inlineEditor.startEditing(QPoint(120, 100), QRect(0, 0, 500, 300));
    QVERIFY(inlineEditor.textEdit() != nullptr);

    const QString styleSheet = inlineEditor.textEdit()->styleSheet();
    QVERIFY(styleSheet.contains("border: 1px solid rgba(0, 174, 255, 125)"));
    QVERIFY(styleSheet.contains("QTextEdit:focus"));
    QVERIFY(styleSheet.contains("border: 1px solid rgba(0, 174, 255, 220)"));
}

void tst_TextAnnotationEditor::testInlineTextEditor_UsesDarkBackdropForLightText()
{
    QWidget parent;
    InlineTextEditor inlineEditor(&parent);
    inlineEditor.setColor(Qt::white);

    inlineEditor.startEditing(QPoint(120, 100), QRect(0, 0, 500, 300));
    QVERIFY(inlineEditor.textEdit() != nullptr);

    const QString styleSheet = inlineEditor.textEdit()->styleSheet();
    QVERIFY(styleSheet.contains("background: rgba(0, 0, 0, 110)"));
    QVERIFY(styleSheet.contains("QTextEdit:focus"));
    QVERIFY(styleSheet.contains("background: rgba(0, 0, 0, 150)"));
}

namespace {
QVector<QPair<int, int>> lineSpans(QTextDocument& document)
{
    (void)document.size();
    QVector<QPair<int, int>> result;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
        for (int i = 0; i < block.layout()->lineCount(); ++i) {
            const auto line = block.layout()->lineAt(i);
            result.append({block.position() + line.textStart(), line.textLength()});
        }
    }
    return result;
}
QImage renderText(const AnnotationItem& item, qreal dpr)
{
    QImage image(QSize(qRound(1500 * dpr), qRound(350 * dpr)), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    item.draw(painter);
    return image;
}
}

void tst_TextAnnotationEditor::testTextLayoutRoundtrip_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<qreal>("dpr");
    const QStringList cases{"  A   B  ", "first\n\n  second  ",
        QStringLiteral("這是一段沒有空白的中文文字").repeated(4),
        QStringLiteral("abcdefghijklmno").repeated(4),
        QStringLiteral("Cafe\u0301 👨‍👩‍👧‍👦 中文 ").repeated(3)};
    for (int i = 0; i < cases.size(); ++i) {
        for (qreal dpr : {1.0, 1.5, 2.0}) {
            QTest::addRow("text-%d-dpr-%g", i, dpr) << cases[i] << dpr;
        }
    }
}

void tst_TextAnnotationEditor::testTextLayoutRoundtrip()
{
    QFETCH(QString, text);
    QFETCH(qreal, dpr);
    QWidget parent;
    parent.resize(240, 300);
    parent.show();
    AnnotationLayer layer;
    InlineTextEditor input(&parent);
    TextAnnotationEditor editor;
    editor.setParentWidget(&parent);
    editor.setTextEditor(&input);
    editor.setAnnotationLayer(&layer);
    connect(&input, &InlineTextEditor::editingFinished, &editor,
        [&](const QString& value, const QPoint& position) { editor.finishEditing(value, position, Qt::black); });
    editor.startEditing(QPoint(20, 40), parent.rect(), Qt::black);
    input.textEdit()->setPlainText(text);
    QCoreApplication::processEvents();
    const auto editingLines = lineSpans(*input.textEdit()->document());
    const qreal editingWidth = input.textEdit()->document()->textWidth();
    QCOMPARE(input.finishEditing(), text);
    auto* item = dynamic_cast<TextBoxAnnotation*>(layer.itemAt(0));
    QVERIFY(item);
    QCOMPARE(item->text(), text);
    QCOMPARE(item->wrapWidth(), editingWidth);
    QTextDocument rendered;
    TextLayoutUtils::populate(rendered, item->text(), item->font(), item->wrapWidth());
    QCOMPARE(lineSpans(rendered), editingLines);
    QVERIFY(item->box().width() <= parent.width());
    QVERIFY(item->box().height() >= rendered.size().height());
    const QImage image = renderText(*item, dpr);
    for (int y = 0; y < image.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = qRound(parent.width() * dpr); x < image.width(); ++x) QVERIFY(qAlpha(row[x]) == 0);
    }
    QCOMPARE(renderText(*item->clone(), dpr), image);
    AnnotationLayer restored;
    QVERIFY(SnapTray::deserializeAnnotationLayer(SnapTray::serializeAnnotationLayer(layer), &restored, {}));
    auto* restoredText = dynamic_cast<TextBoxAnnotation*>(restored.itemAt(0));
    QVERIFY(restoredText);
    QCOMPARE(restoredText->wrapWidth(), item->wrapWidth());
    QCOMPARE(renderText(*restoredText, dpr), image);
    editor.startReEditing(0, Qt::black);
    QCoreApplication::processEvents();
    QCOMPARE(lineSpans(*input.textEdit()->document()), editingLines);
    input.finishEditing();
    QCOMPARE(renderText(*layer.itemAt(0), dpr), image);
    if (text == "  A   B  ") {
        TextBoxAnnotation collapsed(item->position(), "A B", item->font(), item->color());
        collapsed.setWrapWidth(item->wrapWidth());
        QVERIFY(renderText(collapsed, dpr) != image);
    }
}

void tst_TextAnnotationEditor::dragIsOneUndoStep()
{
    AnnotationLayer layer;
    layer.addItem(std::make_unique<TextBoxAnnotation>(QPointF(10, 10), QStringLiteral("Drag"), QFont(), Qt::red));
    layer.setSelectedIndex(0);
    TextAnnotationEditor editor;
    editor.setAnnotationLayer(&layer);
    editor.startDragging(QPoint(20, 20));
    editor.updateDragging(QPoint(25, 20));
    editor.updateDragging(QPoint(35, 20));
    editor.finishDragging();
    auto* text = static_cast<TextBoxAnnotation*>(layer.itemAt(0));
    QCOMPARE(text->position(), QPointF(25, 10));
    layer.undo();
    QCOMPARE(text->position(), QPointF(10, 10));
    QCOMPARE(layer.itemCount(), size_t(1));
}

void tst_TextAnnotationEditor::escapeCancelRestores()
{
    AnnotationLayer layer;
    layer.addItem(std::make_unique<TextBoxAnnotation>(QPointF(10, 10), QStringLiteral("Turn"), QFont(), Qt::red));
    layer.setSelectedIndex(0);
    TextAnnotationEditor editor;
    editor.setAnnotationLayer(&layer);
    const auto token = layer.historyStateToken();
    auto* text = static_cast<TextBoxAnnotation*>(layer.itemAt(0));
    const QPoint center = text->center().toPoint();
    editor.startTransformation(center + QPoint(40, 0), GizmoHandle::Rotation);
    editor.updateTransformation(center + QPoint(0, 40));
    QVERIFY(text->rotation() != 0.0);
    editor.cancelInteraction();
    QCOMPARE(text->rotation(), 0.0);
    QVERIFY(!editor.isTransforming());
    QCOMPARE(layer.historyStateToken(), token);
}

namespace {
struct ReEditFixture {
    QWidget parent;
    AnnotationLayer layer;
    InlineTextEditor inlineEditor{&parent};
    TextAnnotationEditor editor;
    ReEditFixture()
    {
        editor.setAnnotationLayer(&layer);
        editor.setTextEditor(&inlineEditor);
        editor.setParentWidget(&parent);
    }
    TextBoxAnnotation* add(const QString& text, QPointF at)
    {
        layer.addItem(std::make_unique<TextBoxAnnotation>(at, text, QFont(), Qt::red));
        return static_cast<TextBoxAnnotation*>(layer.itemAt(int(layer.itemCount()) - 1));
    }
};
} // namespace

// #237: a re-edit is one undo step: content, colour and position come back together.
void tst_TextAnnotationEditor::reEditIsOneUndoStep()
{
    ReEditFixture f;
    TextBoxAnnotation* text = f.add(QStringLiteral("Old"), QPointF(30, 40));
    const QRectF oldBox = text->box();
    const QPointF oldPosition = text->position();
    f.editor.startReEditing(0, Qt::red);
    QVERIFY(!f.layer.canUndo());   // no undo underneath an open edit
    f.editor.finishEditing(QStringLiteral("New, much longer"), QPoint(200, 160), Qt::blue);
    QCOMPARE(text->text(), QStringLiteral("New, much longer"));
    QCOMPARE(text->color(), QColor(Qt::blue));
    QVERIFY(f.layer.canUndo());
    f.layer.undo();
    text = static_cast<TextBoxAnnotation*>(f.layer.itemAt(0));
    QVERIFY(text);
    QCOMPARE(text->text(), QStringLiteral("Old"));
    QCOMPARE(text->color(), QColor(Qt::red));
    QCOMPARE(text->box(), oldBox);
    QCOMPARE(text->position(), oldPosition);
    QVERIFY(text->isVisible());
    f.layer.redo();
    QCOMPARE(text->text(), QStringLiteral("New, much longer"));
}

void tst_TextAnnotationEditor::emptyReEditRecordsNothingAndStaysVisible()
{
    ReEditFixture f;
    TextBoxAnnotation* text = f.add(QStringLiteral("Keep"), QPointF(30, 40));
    const auto token = f.layer.historyStateToken();
    f.editor.startReEditing(0, Qt::red);
    f.editor.cancelEditing();
    QCOMPARE(f.layer.historyStateToken(), token);
    QVERIFY(text->isVisible());
    QVERIFY(!f.layer.isGestureActive());

    f.editor.startReEditing(0, Qt::red);
    f.editor.finishEditing(QString(), QPoint(30, 40), Qt::red);
    QCOMPARE(f.layer.historyStateToken(), token);
    QVERIFY(text->isVisible());
    QCOMPARE(text->text(), QStringLiteral("Keep"));
    QVERIFY(!f.layer.isGestureActive());
}

void tst_TextAnnotationEditor::reEditSurvivesItemRemovedUnderneath()
{
    ReEditFixture f;
    f.add(QStringLiteral("First"), QPointF(10, 10));
    TextBoxAnnotation* second = f.add(QStringLiteral("Second"), QPointF(10, 80));
    f.editor.startReEditing(1, Qt::red);
    f.layer.setSelectedIndex(0);
    QVERIFY(f.layer.removeSelectedItem());
    QCOMPARE(f.editor.editingIndex(), 0);
    f.editor.finishEditing(QStringLiteral("Edited"), QPoint(10, 80), Qt::red);
    QCOMPARE(f.layer.itemCount(), size_t(1));
    QCOMPARE(second->text(), QStringLiteral("Edited"));
    QVERIFY(second->isVisible());
}

// Review #237-2: a slow double-click starts a drag, then the re-edit; the
// drag's release must not end the re-edit's undo step.
void tst_TextAnnotationEditor::dragReleaseDoesNotEndReEdit()
{
    ReEditFixture f;
    TextBoxAnnotation* text = f.add(QStringLiteral("Old"), QPointF(30, 40));
    f.layer.setSelectedIndex(0);
    f.editor.startDragging(QPoint(35, 45));
    f.editor.startReEditing(0, Qt::red);
    f.editor.finishDragging();
    QVERIFY(f.layer.isGestureActive());
    QVERIFY(!f.layer.canUndo());
    f.editor.finishEditing(QStringLiteral("New"), QPoint(40, 60), Qt::red);
    QCOMPARE(text->text(), QStringLiteral("New"));
    f.layer.undo();
    QCOMPARE(static_cast<TextBoxAnnotation*>(f.layer.itemAt(0))->text(), QStringLiteral("Old"));
}

QTEST_MAIN(tst_TextAnnotationEditor)
#include "tst_TextAnnotationEditor.moc"
