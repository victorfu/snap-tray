#include <QtTest/QtTest>

#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QtQml/qqmlextensionplugin.h>

#include "qml/PinToolOptionsViewModel.h"
#include "tools/ToolId.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

// #305: the eyedropper sat between the custom color and the presets, so a faint
// line icon cut the row of solid swatches in two and read as a disabled button.
// The swatches now run unbroken and the eyedropper ends the row, set apart by
// spacing alone (the strip has no separators between its own sections either).
class tst_ColorPaletteSectionQml : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void swatchesRunUnbrokenAndTheEyedropperEndsTheRow();
    void hitTargetsReachTheEdges_data();
    void hitTargetsReachTheEdges();
    void narrowStripScrollsWithoutMovingTargets();
    void snapToTextSitsRightAfterTheEyedropper();
    void eyedropperIsNotDimmedAtRest();
    void hoveringTheEyedropperRequestsItsNameAndShortcut();
    void leavingOrPressingTheEyedropperDismissesItsTooltip();

private:
    std::unique_ptr<QQuickView> load(PinToolOptionsViewModel& viewModel);
    static QQuickItem* item(QQuickView& view, const char* objectName);
    static QRectF rectIn(QQuickItem* item, QQuickItem* root);
    static QPoint centerInWindow(QQuickItem* item);
};

void tst_ColorPaletteSectionQml::initTestCase()
{
    if (QGuiApplication::screens().isEmpty())
        QSKIP("The style strip needs a screen");
}

std::unique_ptr<QQuickView> tst_ColorPaletteSectionQml::load(PinToolOptionsViewModel& viewModel)
{
    auto view = std::make_unique<QQuickView>();
    view->rootContext()->setContextProperty(QStringLiteral("pinToolOptionsViewModel"), &viewModel);
    view->setResizeMode(QQuickView::SizeViewToRootObject);
    view->setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/toolbar/ToolOptionsStrip.qml")));
    if (view->status() != QQuickView::Ready) return nullptr;
    view->show();
    if (!QTest::qWaitForWindowExposed(view.get())) return nullptr;
    return view;
}

QQuickItem* tst_ColorPaletteSectionQml::item(QQuickView& view, const char* objectName)
{
    // Walk the visual tree: Repeater delegates (the preset swatches) are not
    // QObject children of the strip, so findChild() cannot see them.
    const QString name = QString::fromLatin1(objectName);
    QList<QQuickItem*> pending{view.rootObject()};
    while (!pending.isEmpty()) {
        QQuickItem* node = pending.takeFirst();
        if (node->objectName() == name)
            return node;
        pending.append(node->childItems());
    }
    return nullptr;
}

QRectF tst_ColorPaletteSectionQml::rectIn(QQuickItem* item, QQuickItem* root)
{
    return item->mapRectToItem(root, QRectF(0, 0, item->width(), item->height()));
}

QPoint tst_ColorPaletteSectionQml::centerInWindow(QQuickItem* item)
{
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
}

void tst_ColorPaletteSectionQml::swatchesRunUnbrokenAndTheEyedropperEndsTheRow()
{
    PinToolOptionsViewModel viewModel;
    viewModel.showForTool(static_cast<int>(ToolId::Pencil));
    auto view = load(viewModel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();

    QQuickItem* custom = item(*view, "customColorSwatch");
    QQuickItem* pick = item(*view, "colorPickButton");
    QVERIFY(custom && custom->isVisible());
    QVERIFY(pick && pick->isVisible());

    const qsizetype presetCount = viewModel.colorPaletteOptions().size();
    QVERIFY(presetCount > 0);

    // Adjacent hit targets include the inset around each 20px face.
    QRectF previous = rectIn(custom, root);
    QCOMPARE(previous.size(), QSizeF(24, 24));
    for (qsizetype i = 0; i < presetCount; ++i) {
        QQuickItem* swatch = item(*view, qPrintable(QStringLiteral("colorSwatch_%1").arg(i)));
        QVERIFY2(swatch, qPrintable(QStringLiteral("colorSwatch_%1 missing").arg(i)));
        const QRectF current = rectIn(swatch, root);
        QCOMPARE(current.size(), previous.size());
        QCOMPARE(current.left(), previous.right());
        QCOMPARE(current.top(), previous.top());
        previous = current;
    }

    // The eyedropper comes after the last preset, a wider step away, on
    // the same row and at the same height as the swatches.
    const QRectF pickRect = rectIn(pick, root);
    QCOMPARE(pickRect.left() - previous.right(), 5.0);
    QCOMPARE(pickRect.size(), previous.size());
    QCOMPARE(pickRect.top(), previous.top());
    QCOMPARE(pickRect.height(), previous.height());
    QVERIFY(pickRect.left() > rectIn(custom, root).right());
}

void tst_ColorPaletteSectionQml::narrowStripScrollsWithoutMovingTargets()
{
    PinToolOptionsViewModel vm;
    vm.showForTool(int(ToolId::Pencil));
    auto view = load(vm);
    QVERIFY(view);
    auto* root = view->rootObject();
    auto* viewport = item(*view, "toolOptionsViewport");
    auto* previous = item(*view, "toolOptionsPrevious");
    auto* next = item(*view, "toolOptionsNext");
    auto* pick = item(*view, "colorPickButton");
    QVERIFY(viewport && previous && next && pick);
    const int wide = view->width();
    QVERIFY(wide >= root->property("contentWidth").toReal() + root->property("panelRightMargin").toInt());
    QVERIFY(!previous->isVisible() && !next->isVisible());
    constexpr int narrow = 160;
    QVERIFY(root->setProperty("maximumWidth", narrow));
    QTRY_COMPARE(view->width(), narrow);
    QTRY_VERIFY(next->isVisible());
    QVERIFY(!previous->isVisible());
    const QRectF region = rectIn(viewport, root);
    QVERIFY(region.right() <= rectIn(next, root).left());
    QSignalSpy picked(&vm, &PinToolOptionsViewModel::colorPickRequested);
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(next));
    QTRY_VERIFY(previous->isVisible());
    QCOMPARE(rectIn(viewport, root), region);
    QVERIFY(rectIn(previous, root).right() <= region.left());
    for (int i = 0; i < 8 && next->isVisible(); ++i)
        QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(next));
    QTRY_VERIFY(!next->isVisible());
    QVERIFY(region.contains(rectIn(pick, root)));
    QVERIFY(picked.isEmpty());
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(pick));
    QCOMPARE(picked.count(), 1);
    QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(previous));
    QTRY_VERIFY(next->isVisible());
    QVERIFY(root->setProperty("maximumWidth", wide));
    QTRY_COMPARE(view->width(), wide);
    QTRY_VERIFY(!previous->isVisible() && !next->isVisible());
    QCOMPARE(viewport->property("contentX").toReal(), 0);

    // Keep the already focused color visible when the host moves to a narrower screen.
    const auto last = vm.colorPaletteOptions().size() - 1;
    auto* focused = item(*view, qPrintable(QStringLiteral("colorSwatch_%1").arg(last)));
    QVERIFY(focused);
    QVERIFY(root->setProperty("keyboardOption", QVariant::fromValue(focused)));
    QVERIFY(root->setProperty("maximumWidth", narrow));
    QTRY_COMPARE(view->width(), narrow);
    QTRY_VERIFY(rectIn(viewport, root).contains(rectIn(focused, root).adjusted(-2, 0, 2, 0)));
}

void tst_ColorPaletteSectionQml::hitTargetsReachTheEdges_data()
{
    QTest::addColumn<bool>("fractionalLabel");
    QTest::newRow("native font") << false;
    QTest::newRow("fractional label advance") << true;
}

void tst_ColorPaletteSectionQml::hitTargetsReachTheEdges()
{
    QFETCH(bool, fractionalLabel);
    PinToolOptionsViewModel vm;
    vm.showForTool(int(ToolId::Pencil));
    auto view = load(vm);
    QVERIFY(view);
    QSignalSpy custom(&vm, &PinToolOptionsViewModel::customColorPickerRequested);
    QSignalSpy selected(&vm, &PinToolOptionsViewModel::colorSelected);
    QSignalSpy picked(&vm, &PinToolOptionsViewModel::colorPickRequested);
    if (fractionalLabel) {
        auto* label = item(*view, "toolOptionsTargetLabel");
        QVERIFY(label && !label->childItems().isEmpty());
        auto* text = label->childItems().first();
        const qreal width = qFloor(text->implicitWidth()) + 0.25;
        text->setImplicitWidth(width);
        label->parentItem()->ensurePolished();
        QCOMPARE(text->implicitWidth(), width);
    }
    const auto clickEdges = [&](QQuickItem* target) {
        QVERIFY(target);
        const QRect rect = rectIn(target, view->rootObject()).toRect();
        QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, rect.topLeft());
        QTest::mouseClick(view.get(), Qt::LeftButton, Qt::NoModifier, rect.bottomRight());
    };
    clickEdges(item(*view, "customColorSwatch"));
    QCOMPARE(custom.count(), 2);
    for (int i = 0; i < vm.colorPaletteOptions().size(); ++i) {
        auto* swatch = item(*view, qPrintable(QStringLiteral("colorSwatch_%1").arg(i)));
        QVERIFY(swatch);
        clickEdges(swatch);
        QCOMPARE(selected.count(), 2);
        for (const auto& args : selected)
            QCOMPARE(args.first().value<QColor>(), swatch->property("color").value<QColor>());
        selected.clear();
    }
    clickEdges(item(*view, "colorPickButton"));
    QCOMPARE(picked.count(), 2);
    QCOMPARE(custom.count(), 2);
    QVERIFY(selected.isEmpty());
}

void tst_ColorPaletteSectionQml::snapToTextSitsRightAfterTheEyedropper()
{
    // Marker shows the colors followed by the "Snap to text" toggle. The two
    // icon buttons sit together, 2px apart like Shape's buttons, rather than a
    // full section gap apart (#304 review), so the icons themselves are as far
    // apart as the last swatch is from the eyedropper icon.
    PinToolOptionsViewModel viewModel;
    viewModel.showForTool(static_cast<int>(ToolId::Marker));
    viewModel.setMarkerTextSnapAvailable(true);
    auto view = load(viewModel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();

    QQuickItem* pick = item(*view, "colorPickButton");
    QQuickItem* next = item(*view, "markerTextSnapToggle");
    const qsizetype presetCount = viewModel.colorPaletteOptions().size();
    QQuickItem* lastSwatch = item(*view, qPrintable(QStringLiteral("colorSwatch_%1").arg(presetCount - 1)));
    QVERIFY(pick && next && lastSwatch);
    QTRY_VERIFY(next->isVisible());

    const QRectF pickRect = rectIn(pick, root);
    const QRectF nextRect = rectIn(next, root);
    const qreal gapToSwatches = pickRect.left() - rectIn(lastSwatch, root).right();
    const qreal gapToNext = nextRect.left() - pickRect.right();
    QVERIFY2(gapToSwatches > 0,
             qPrintable(QStringLiteral("eyedropper is not after the swatches (gap %1)")
                            .arg(gapToSwatches)));
    QCOMPARE(gapToNext, root->property("markerTextSnapGap").toReal());
    QCOMPARE(gapToNext, 2.0);
    // Both 14px icons are centered in 24px targets.
    constexpr qreal kIconSize = 14.0;
    const qreal iconGap = (gapToNext + (pickRect.width() - kIconSize) / 2.0
                           + (nextRect.width() - kIconSize) / 2.0);
    constexpr qreal swatchInset = 2.0;
    const qreal swatchToIcon = swatchInset + gapToSwatches + (pickRect.width() - kIconSize) / 2.0;
    QCOMPARE(iconGap, swatchToIcon);
    QCOMPARE(pickRect.center().y(), nextRect.center().y());
}

void tst_ColorPaletteSectionQml::eyedropperIsNotDimmedAtRest()
{
    // At 0.6 the idle icon sat between an enabled toolbar icon (1.0) and a
    // disabled one (0.4) and read as unavailable.
    PinToolOptionsViewModel viewModel;
    viewModel.showForTool(static_cast<int>(ToolId::Pencil));
    auto view = load(viewModel);
    QVERIFY(view);

    QQuickItem* icon = item(*view, "colorPickIcon");
    QVERIFY(icon && icon->isVisible());
    QCOMPARE(icon->opacity(), 1.0);
}

void tst_ColorPaletteSectionQml::hoveringTheEyedropperRequestsItsNameAndShortcut()
{
    PinToolOptionsViewModel viewModel;
    viewModel.showForTool(static_cast<int>(ToolId::Pencil));
    auto view = load(viewModel);
    QVERIFY(view);

    QSignalSpy requested(view->rootObject(), SIGNAL(controlTooltipRequested(QString,QString)));
    QVERIFY(requested.isValid());

    QQuickItem* pick = item(*view, "colorPickButton");
    QQuickItem* custom = item(*view, "customColorSwatch");
    QVERIFY(pick && custom);
    // Start off the eyedropper: a move to the cursor's current position delivers no hover.
    QTest::mouseMove(view.get(), centerInWindow(custom));
    QTest::mouseMove(view.get(), centerInWindow(pick));

    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(requested.at(0).at(0).toString(), QStringLiteral("colorPickButton"));
    QCOMPARE(requested.at(0).at(1).toString(), QStringLiteral("Pick color from screen (I)"));
}

void tst_ColorPaletteSectionQml::leavingOrPressingTheEyedropperDismissesItsTooltip()
{
    PinToolOptionsViewModel viewModel;
    viewModel.showForTool(static_cast<int>(ToolId::Pencil));
    auto view = load(viewModel);
    QVERIFY(view);

    QSignalSpy requested(view->rootObject(), SIGNAL(controlTooltipRequested(QString,QString)));
    QSignalSpy dismissed(view->rootObject(), SIGNAL(controlTooltipDismissed(QString)));
    QSignalSpy pickRequested(&viewModel, &PinToolOptionsViewModel::colorPickRequested);
    QVERIFY(requested.isValid() && dismissed.isValid());

    QQuickItem* pick = item(*view, "colorPickButton");
    QQuickItem* custom = item(*view, "customColorSwatch");
    QVERIFY(pick && custom);

    // Start off the eyedropper: a move to the cursor's current position (where
    // the previous test left it) delivers no hover.
    QTest::mouseMove(view.get(), centerInWindow(custom));
    QTest::mouseMove(view.get(), centerInWindow(pick));
    QTRY_COMPARE(requested.count(), 1);
    QTest::mouseMove(view.get(), centerInWindow(custom));
    QTRY_COMPARE(dismissed.count(), 1);
    // It names itself, so a late dismissal cannot close another control's tooltip.
    QCOMPARE(dismissed.at(0).at(0).toString(), QStringLiteral("colorPickButton"));

    // Pressing starts picking, so the tooltip must not sit over the session.
    QTest::mouseMove(view.get(), centerInWindow(pick));
    QTRY_COMPARE(requested.count(), 2);
    const QColor hover = pick->property("color").value<QColor>();
    QTest::mousePress(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(pick));
    QVERIFY(pick->property("color").value<QColor>() != hover);
    QVERIFY(pickRequested.isEmpty());
    QTest::mouseRelease(view.get(), Qt::LeftButton, Qt::NoModifier, centerInWindow(pick));
    QTRY_COMPARE(pickRequested.count(), 1);
    QCOMPARE(dismissed.count(), 2);
}

QTEST_MAIN(tst_ColorPaletteSectionQml)
#include "tst_ColorPaletteSectionQml.moc"
