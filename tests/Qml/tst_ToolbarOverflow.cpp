#include <QtTest>
#include <QAccessible>
#include <QQuickView>
#include <QQuickItem>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QApplication>
#include <QScreen>
#include <QWidget>
#include <QDir>
#include <QtQml/qqmlextensionplugin.h>
#include "ToolbarFrame.h"
#include "platform/PlatformCapabilities.h"
#include "qml/QmlWindowedToolbar.h"
#include "qml/ToolbarOverflowLayout.h"
#include "qml/ToolbarOverflowPopup.h"
#include "qml/PinToolbarViewModel.h"
#include "qml/QmlFloatingToolbar.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/CanvasToolbarViewModel.h"
#include "tools/ToolId.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include <QScopeGuard>
#include "tools/ToolbarTraits.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace SnapTray {
class TestToolbarOverflow : public QObject
{
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(QRegularExpression(".*Binding loop.*")); }
    void standaloneEngineCanImportModule();
    void textLabelsCreatedOnlyWhenNeeded();
    void hostCommandBoundaries();
    void layout_data();
    void layout();
    void safePositioning();
    void menuActionsAndLifetime();
    void recognitionSuggestions_data();
    void recognitionSuggestions();
    void collapsesByPriority();
    void activeToolStaysVisible();
    void keepToolStaysVisibleBesideActiveTool();
    void groupGapCountsInWidth();
    void finishGroupHasNoTint();
    void captureToolbarOverflows();
    void cutoutStaysReachable();
    void resetClampsToolbar();
    void selectionPlacementStaysOnScreen_data();
    void selectionPlacementStaysOnScreen();
    void overflowClosesOnRelayout();
    void keyboardFocusSurvivesOverflowChanges();
    void overflowReturnsFocusToMore();
    void keyboardSkipsDisabledButtonsAndOpensMore();
    void buttonsAndMoreRowsAreNamedForScreenReaders();
    void disabledButtonsReadAsUnavailableButKeepTooltips();
};

void TestToolbarOverflow::standaloneEngineCanImportModule()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl("qrc:/SnapTrayQml/toolbar/WidthSection.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> item(component.create());
    QVERIFY(item);
}

void TestToolbarOverflow::textLabelsCreatedOnlyWhenNeeded()
{
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(100, 60);
    QQuickItem parent(window.contentItem());
    QQmlComponent component(&engine, QUrl("qrc:/SnapTrayQml/components/ToolbarButton.qml"));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> object(component.create());
    auto* button = qobject_cast<QQuickItem*>(object.data());
    QVERIFY(button);
    button->setParentItem(&parent);
    window.show();
    QTRY_VERIFY(window.isExposed());
    auto label = [button]() -> QQuickItem* {
        // Loader items belong to the visual tree, which need not match QObject ownership.
        QList<QQuickItem*> pending{button};
        while (!pending.isEmpty()) {
            auto* item = pending.takeLast();
            if (item->objectName() == QStringLiteral("toolbarTextLabel")) {
                return item;
            }
            pending.append(item->childItems());
        }
        return nullptr;
    };
    QVERIFY(!label()); // Visible icon-only button.

    button->setVisible(false);
    button->setProperty("textLabel", QStringLiteral("\u22ef"));
    QVERIFY(!label()); // Hidden More button must not initialize text either.

    button->setProperty("iconNormalColor", QColor(Qt::red));
    button->setProperty("iconActiveColor", QColor(Qt::blue));
    parent.setVisible(false);
    button->setVisible(true);
    QVERIFY(!label()); // An initially hidden ancestor also defers creation.
    parent.setVisible(true);
    QTRY_VERIFY(label());
    QPointer<QQuickItem> originalLabel(label());
    QCOMPARE(label()->property("text").toString(), QStringLiteral("\u22ef"));
    QCOMPARE(label()->property("color").value<QColor>(), QColor(Qt::red));
    QTRY_VERIFY(label()->width() > 0);
    // Qt centers odd-sized text on whole pixels by default.
    constexpr qreal kCenterRoundingTolerance = 0.5;
    QTRY_VERIFY(qAbs(label()->mapToItem(button, label()->boundingRect().center()).x()
                     - button->boundingRect().center().x()) <= kCenterRoundingTolerance);
    QTRY_VERIFY(qAbs(label()->mapToItem(button, label()->boundingRect().center()).y()
                     - button->boundingRect().center().y()) <= kCenterRoundingTolerance);
    button->setProperty("isActive", true);
    QCOMPARE(label()->property("color").value<QColor>(), QColor(Qt::blue));
    button->setProperty("textLabel", QStringLiteral("More"));
    QCOMPARE(label()->property("text").toString(), QStringLiteral("More"));

    for (int i = 0; i < 3; ++i) {
        button->setVisible(false);
        QCoreApplication::processEvents();
        QVERIFY(originalLabel);
        QCOMPARE(label(), originalLabel.data());
        QVERIFY(!label()->isVisible());
        button->setVisible(true);
        QCOMPARE(label(), originalLabel.data());
        QVERIFY(label()->isVisible());

        parent.setVisible(false);
        QCoreApplication::processEvents();
        QVERIFY(originalLabel);
        QCOMPARE(label(), originalLabel.data());
        QVERIFY(!label()->isVisible());
        parent.setVisible(true);
        QCOMPARE(label(), originalLabel.data());
        QVERIFY(label()->isVisible());
    }
    QCOMPARE(label()->property("text").toString(), QStringLiteral("More"));
    QCOMPARE(label()->property("color").value<QColor>(), QColor(Qt::blue));
    QSignalSpy clicked(button, SIGNAL(clicked(int)));
    QVERIFY(clicked.isValid());
    const QPoint clickPosition = button->mapToScene(button->boundingRect().center()).toPoint();
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, clickPosition);
    QCOMPARE(clicked.count(), 1);
    button->setProperty("isDisabled", true);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, clickPosition);
    QCOMPARE(clicked.count(), 1);
    button->setProperty("isDisabled", false);
    button->setProperty("textLabel", QString());
    QTRY_VERIFY(!label());
    QTRY_VERIFY(originalLabel.isNull());
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, clickPosition);
    QCOMPARE(clicked.count(), 2);
    button->setParentItem(nullptr);
}


static QVariantList fakeButtons()
{
    // id, group, priority — mirrors the Region Selector row.
    const QList<std::tuple<int, int, int>> spec = {
        {int(ToolId::Shape), 0, 999}, {int(ToolId::Arrow), 0, 998}, {int(ToolId::Text), 0, 996},
        {int(ToolId::Mosaic), 0, 70}, {int(ToolId::Eraser), 0, 60}, {int(ToolId::StepBadge), 0, 50},
        {int(ToolId::EmojiSticker), 0, 40}, {int(ToolId::Undo), 1, kNeverCollapse},
        {int(ToolId::Redo), 1, kNeverCollapse}, {int(ToolId::OCR), 1, 20},
        {int(ToolId::QRCode), 1, 10},
        {int(ToolId::Pin), 2, kNeverCollapse}, {int(ToolId::Save), 2, kNeverCollapse},
        {int(ToolId::Copy), 2, kNeverCollapse}};
    QVariantList out;
    int previous = -1;
    for (const auto& [id, group, priority] : spec) {
        out.append(QVariantMap{{"id", id}, {"group", group}, {"collapsePriority", priority},
                               {"groupStart", previous != -1 && previous != group},
                               {"separatorBefore", previous != -1 && previous != group}});
        previous = group;
    }
    return out;
}

static QList<int> ids(const QVariantList& list)
{
    QList<int> r;
    for (const auto& v : list) r.append(v.toMap().value("id").toInt());
    return r;
}

void TestToolbarOverflow::recognitionSuggestions_data()
{
    QTest::addColumn<int>("id");
    QTest::addColumn<Qt::MouseButton>("button");
    QTest::addColumn<bool>("disabled");
    const auto addRows = [](const char* name, ToolId tool) {
        QTest::addRow("%s-right", name) << int(tool) << Qt::RightButton << false;
        QTest::addRow("%s-left", name) << int(tool) << Qt::LeftButton << false;
        QTest::addRow("%s-shortcut", name) << int(tool) << Qt::NoButton << false;
        QTest::addRow("%s-disabled", name) << int(tool) << Qt::NoButton << true;
    };
    if (currentPlatformCapabilities().supportsOCR)
        addRows("ocr", ToolId::OCR);
    addRows("qr-code", ToolId::QRCode);
}

void TestToolbarOverflow::recognitionSuggestions()
{
    QFETCH(int, id);
    QFETCH(Qt::MouseButton, button);
    QFETCH(bool, disabled);
    RegionToolbarViewModel vm(nullptr, true);
    QQuickWindow owner;
    QRect bounds(0, 0, 320, 400);
    bounds.moveCenter(QGuiApplication::primaryScreen()->availableGeometry().center());
    owner.setGeometry(bounds);
    owner.show();
    QVERIFY(Test::waitForToolbarFrame(&owner));
    ToolbarOverflowPopup popup(&vm, &owner);
    QSignalSpy suggestions(&vm, &ToolbarViewModelBase::suggestionsRequested);
    QSignalSpy ocr(&vm, &RegionToolbarViewModel::ocrClicked);
    QSignalSpy qr(&vm, &RegionToolbarViewModel::qrCodeClicked);
    QVariantList buttons;
    for (const auto& entry : vm.buttons()) {
        if (entry.toMap().value("id").toInt() == id)
            buttons.append(entry);
    }
    QCOMPARE(buttons.size(), 1);
    if (disabled) {
        // Use the same disabled predicate as an empty Undo.
        auto entry = buttons.first().toMap();
        entry.insert("isUndo", true);
        buttons[0] = entry;
        vm.setCanUndo(false);
    }

    vm.setSuggestedTools({});
    const QRect anchor(bounds.topLeft() + QPoint(50, 50), QSize(28, 24));
    popup.toggle(buttons, anchor, bounds);
    QVERIFY(popup.isVisible());
    QVERIFY(Test::waitForToolbarFrame(popup.m_view));
    auto* list = popup.m_rootItem->findChild<QQuickItem*>("toolbarOverflowList");
    QVERIFY(list);
    auto* row = list->property("currentItem").value<QQuickItem*>();
    QVERIFY(row && row->isVisible());
    QCOMPARE(row->objectName(), QStringLiteral("overflowButton_%1").arg(id));
    auto* dot = row->findChild<QQuickItem*>(QStringLiteral("suggestionDot_%1").arg(id));
    QVERIFY(dot);
    QVERIFY(!dot->isVisible());
    const QPoint center = row->mapToScene(row->boundingRect().center()).toPoint();
    QKeyEvent actions(QEvent::KeyPress, Qt::Key_F10, Qt::ShiftModifier);
    popup.m_rootItem->setProperty("selectedIndex", 0);
    if (button == Qt::RightButton)
        QTest::mouseClick(popup.window(), button, Qt::NoModifier, center);
    else if (button == Qt::NoButton)
        QVERIFY(popup.handleKey(&actions));
    QVERIFY(popup.isVisible());
    QVERIFY(suggestions.isEmpty());

    // Recognition may finish while More is already open.
    vm.setSuggestedTools({id});
    QTRY_VERIFY(dot->isVisible());
    if (button == Qt::NoButton)
        QVERIFY(popup.handleKey(&actions));
    else
        QTest::mouseClick(popup.window(), button, Qt::NoModifier, center);

    const bool primary = button == Qt::LeftButton;
    QCOMPARE(ocr.count(), int(primary && id == int(ToolId::OCR)));
    QCOMPARE(qr.count(), int(primary && id == int(ToolId::QRCode)));
    QCOMPARE(suggestions.count(), int(!primary && !disabled));
    QCOMPARE(popup.isVisible(), disabled);
}

void TestToolbarOverflow::collapsesByPriority()
{
    const QVariantList buttons = fakeButtons();
    // One pixel short: More takes one button's room, so two collapse — QR then OCR,
    // not Copy and Save from the tail. Overflow keeps row order.
    auto layout = computeToolbarOverflow(buttons, toolbarContentWidth(buttons, true, false, {}) - 1, -1);
    QCOMPARE(ids(layout.overflowButtons), (QList<int>{int(ToolId::OCR), int(ToolId::QRCode)}));
    // Exactly four collapse: QR, OCR, Emoji, Step Badge. Overflow keeps row order.
    QVariantList withoutFour;
    for (const auto& v : buttons) {
        const int id = v.toMap().value("id").toInt();
        if (id != int(ToolId::QRCode) && id != int(ToolId::OCR) && id != int(ToolId::StepBadge)
            && id != int(ToolId::EmojiSticker))
            withoutFour.append(v);
    }
    const int width = toolbarContentWidth(restampGroupStarts(withoutFour), true, true, {});
    layout = computeToolbarOverflow(buttons, width, -1);
    QCOMPARE(ids(layout.overflowButtons),
             (QList<int>{int(ToolId::StepBadge), int(ToolId::EmojiSticker), int(ToolId::OCR),
                         int(ToolId::QRCode)}));
    for (int id : {int(ToolId::Pin), int(ToolId::Save), int(ToolId::Copy), int(ToolId::Undo),
                   int(ToolId::Redo)})
        QVERIFY(ids(layout.visibleButtons).contains(id));
    QVERIFY(layout.width <= width);
}

void TestToolbarOverflow::activeToolStaysVisible()
{
    const QVariantList buttons = fakeButtons();
    const int width = toolbarContentWidth(buttons, true, false, {}) - 5 * 30;
    const auto layout = computeToolbarOverflow(buttons, width, int(ToolId::EmojiSticker));
    QVERIFY(ids(layout.visibleButtons).contains(int(ToolId::EmojiSticker)));
    QVERIFY(!ids(layout.overflowButtons).contains(int(ToolId::EmojiSticker)));
    QVERIFY(layout.width <= width);
}

void TestToolbarOverflow::keepToolStaysVisibleBesideActiveTool()
{
    // Canvas whiteboard/blackboard holds the highlight (activeTool) while the
    // drawing tool in use is passed as keepToolId; neither may collapse.
    const QVariantList buttons = fakeButtons();
    const int width = toolbarContentWidth(buttons, true, false, {}) - 5 * 30;
    const auto layout = computeToolbarOverflow(buttons, width, int(ToolId::StepBadge), {},
                                               int(ToolId::EmojiSticker));
    for (int id : {int(ToolId::StepBadge), int(ToolId::EmojiSticker)}) {
        QVERIFY(ids(layout.visibleButtons).contains(id));
        QVERIFY(!ids(layout.overflowButtons).contains(id));
    }
    QVERIFY(!layout.overflowButtons.isEmpty());
    QVERIFY(layout.width <= width);
}

void TestToolbarOverflow::groupGapCountsInWidth()
{
    const QVariantList buttons = fakeButtons();
    ToolbarLayoutMetrics m;
    const int withGap = toolbarContentWidth(buttons, true, false, m);
    m.groupGap = 0;
    QCOMPARE(withGap - toolbarContentWidth(buttons, true, false, m), 2 * ToolbarLayoutMetrics{}.groupGap);
}


void TestToolbarOverflow::finishGroupHasNoTint()
{
    auto check = [](QQuickItem* root) {
        QVERIFY(root);
        QCOMPARE(root->property("groupGap").toInt(), ToolbarLayoutMetrics{}.groupGap);
        // Loader delegates belong to the visual tree.
        QList<QQuickItem*> pending{root};
        while (!pending.isEmpty()) {
            auto* item = pending.takeLast();
            QVERIFY(!item->objectName().startsWith(QStringLiteral("toolbarFinishTint_")));
            pending.append(item->childItems());
        }
    };

    QmlWindowedToolbar pinToolbar;
    pinToolbar.ensureView();
    pinToolbar.applyOverflowLayout(QRect(10, 10, 1900, 1000));
    QCoreApplication::processEvents();
    check(pinToolbar.m_rootItem);

    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    for (int width : {1900, 300}) {
        toolbar.applyOverflowLayout(QRect(0, 0, width, 1000));
        QCoreApplication::processEvents();
        QCOMPARE(toolbar.m_rootItem->height(), 36);
        QCOMPARE(toolbar.m_rootItem->property("buttonWidth").toInt(), 28);
        QCOMPARE(toolbar.m_rootItem->property("buttonHeight").toInt(), 28);
        check(toolbar.m_rootItem);
    }
}


// #531: hosts of nonactivating toolbars route keys through handleNavigationKey().
void TestToolbarOverflow::keyboardSkipsDisabledButtonsAndOpensMore()
{
    RegionToolbarViewModel vm;
    vm.setCanUndo(false);
    vm.setCanRedo(false);
    QmlFloatingToolbar toolbar(&vm);
    const auto press = [&toolbar](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        return toolbar.handleNavigationKey(&event);
    };
    QVERIFY(!press(Qt::Key_Tab)); // Hidden toolbar.
    toolbar.applyOverflowLayout(QRect(0, 0, 300, 400));
    toolbar.show();
    // X11 delivers the initial move/resize asynchronously. Those events
    // invalidate pending tooltips, so navigate once the toolbar is laid out.
    QVERIFY(Test::waitForToolbarFrame(toolbar.m_view));
    QVERIFY(!press(Qt::Key_Return)); // Tab must enter first.

    const auto focused = [&] { return toolbar.m_rootItem->property("keyboardButton").toInt(); };
    QVERIFY(press(Qt::Key_Tab));
    QVERIFY(toolbar.hasKeyboardFocus());
    QList<int> visited{focused()};
    const int limit = toolbar.m_rootItem->property("displayButtons").toList().size() + 1;
    for (int i = 0; i < limit; ++i) {
        QVERIFY(press(Qt::Key_Right));
        if (focused() == visited.first()) break;
        visited << focused();
    }
    QCOMPARE(focused(), visited.first());
    QVERIFY(press(Qt::Key_End));
    QCOMPARE(focused(), visited.last());
    QTRY_VERIFY(toolbar.tooltipWindow() && toolbar.tooltipWindow()->isVisible());
    auto* tip = qobject_cast<QQuickView*>(toolbar.tooltipWindow());
    QVERIFY(tip && tip->rootObject());
    QCOMPARE(tip->rootObject()->property("tooltipText").toString(), QStringLiteral("More"));
    const auto evidence = qEnvironmentVariable("SNAPTRAY_TEST_ARTIFACT_DIR");
    if (!evidence.isEmpty()) {
        QVERIFY(QDir().mkpath(evidence));
        QVERIFY(Test::waitForToolbarFrame(toolbar.m_view));
        QVERIFY(toolbar.m_view->grabWindow().save(QDir(evidence).filePath("toolbar-keyboard.png")));
    }
    QVERIFY(press(Qt::Key_Home));
    QCOMPARE(focused(), visited.first());
    QVERIFY(press(Qt::Key_Tab));
    QVERIFY(!toolbar.hasKeyboardFocus());
    QVERIFY(!tip->isVisible());
    QVERIFY(visited.contains(int(ToolId::Copy)));
    QVERIFY(!visited.contains(int(ToolId::Undo)));
    QCOMPARE(visited.constLast(), toolbar.m_rootItem->property("moreKeyboardButton").toInt());

    QKeyEvent back(QEvent::KeyPress, Qt::Key_Backtab, Qt::ShiftModifier);
    QVERIFY(toolbar.handleNavigationKey(&back));
    QVERIFY(press(Qt::Key_Return));
    QVERIFY(toolbar.m_overflow->isVisible());
    QVERIFY(press(Qt::Key_Left));
    QVERIFY(!toolbar.m_overflow->isVisible());
    toolbar.hide();
    QVERIFY(!toolbar.hasKeyboardFocus());
}

void TestToolbarOverflow::resetClampsToolbar()
{
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    const QRect bounds(10, 40, 500, 400);
    toolbar.applyOverflowLayout(bounds);
    auto& settings = RegionCaptureSettingsManager::instance();
    settings.setHiddenToolbarTools({"QRCode", "Arrow", "Shape", "Pencil", "Text", "Mosaic",
                                    "Marker", "Eraser", "EmojiSticker", "StepBadge"});
    vm.refreshButtons();
    toolbar.setPosition({bounds.right() - toolbar.geometry().width() + 1, bounds.top()});
    const auto compact = toolbar.geometry();
    const auto overflow = toolbar.m_rootItem->property("overflowButtons").toList();
    settings.setHiddenToolbarTools({});
    vm.refreshButtons();
    QVERIFY(!ids(overflow).contains(int(ToolId::QRCode)));
    QVERIFY(toolbar.geometry().width() > compact.width());
    QVERIFY(bounds.contains(toolbar.geometry()));
    for (auto id : {ToolId::Pin, ToolId::Save, ToolId::Copy})
        QVERIFY(ids(toolbar.m_rootItem->property("displayButtons").toList()).contains(int(id)));
}

void TestToolbarOverflow::cutoutStaysReachable()
{
    if (!currentPlatformCapabilities().supportsForegroundCutout) QSKIP("No cutout button");
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 360, 400));
    const auto visible = [&] { return ids(toolbar.m_rootItem->property("displayButtons").toList()); };
    const int id = int(ToolId::RemoveBackground);
    QVERIFY(!visible().contains(id));
    vm.setActiveTool(int(ToolId::Pencil));
    vm.setCutoutState(true, true, true);
    QVERIFY(visible().contains(id));
    vm.setCutoutState(true, false, true);
    QVERIFY(visible().contains(id));
    QVERIFY(visible().contains(int(ToolId::Pencil)));
    vm.setCutoutState(false, false, true);
    QVERIFY(!visible().contains(id));
}

void TestToolbarOverflow::captureToolbarOverflows()
{
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 300, 400));
    QCoreApplication::processEvents();
    QVERIFY(toolbar.m_view->width() <= 300);
    const QVariantList overflow = toolbar.m_rootItem->property("overflowButtons").toList();
    QVERIFY(ids(overflow).contains(int(ToolId::QRCode)));
    for (int id : {int(ToolId::Copy), int(ToolId::Save), int(ToolId::Pin)})
        QVERIFY(ids(toolbar.m_rootItem->property("displayButtons").toList()).contains(id));
}

void TestToolbarOverflow::selectionPlacementStaysOnScreen_data()
{
    QTest::addColumn<QRect>("selection");
    QTest::newRow("left-edge") << QRect(0, 200, 120, 80);
    QTest::newRow("right-edge") << QRect(1800, 200, 120, 80);
    QTest::newRow("bottom-edge") << QRect(600, 1000, 200, 80);
    QTest::newRow("tiny") << QRect(900, 500, 20, 20);
}

void TestToolbarOverflow::selectionPlacementStaysOnScreen()
{
    QFETCH(QRect, selection);
    const QRect viewport(0, 0, 1920, 1080);
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(viewport.adjusted(10, 10, -10, -10));
    const QSize size = toolbar.m_view->size();
    const QPoint topLeft = QmlFloatingToolbar::resolveTopLeftForSelection(
        selection, size, viewport, QmlFloatingToolbar::HorizontalAlignment::Center);
    QVERIFY(viewport.contains(QRect(topLeft, size)));
    // A narrow viewport (e.g. a portrait side monitor) still fits after collapsing.
    const QRect narrow(0, 0, 360, 800);
    toolbar.applyOverflowLayout(narrow.adjusted(10, 10, -10, -10));
    const QSize narrowSize = toolbar.m_view->size();
    QVERIFY(narrow.contains(QRect(QmlFloatingToolbar::resolveTopLeftForSelection(
        QRect(300, 300, 50, 50), narrowSize, narrow, QmlFloatingToolbar::HorizontalAlignment::Center),
        narrowSize)));
}

void TestToolbarOverflow::keyboardFocusSurvivesOverflowChanges()
{
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    const QRect narrow(0, 0, 300, 400);
    const QRect wide(0, 0, 1600, 400);
    toolbar.applyOverflowLayout(narrow);
    toolbar.show();
    QKeyEvent back(QEvent::KeyPress, Qt::Key_Backtab, Qt::ShiftModifier);
    QVERIFY(toolbar.handleNavigationKey(&back));
    auto* root = toolbar.m_rootItem;
    const auto more = root->property("moreKeyboardButton");
    QCOMPARE(root->property("keyboardButton"), more);
    toolbar.applyOverflowLayout(wide);
    QVERIFY(toolbar.hasKeyboardFocus());
    QVERIFY(root->property("keyboardButton") != more);
    root->setProperty("keyboardButton", int(ToolId::QRCode));
    QVERIFY(toolbar.hasKeyboardFocus());
    toolbar.applyOverflowLayout(narrow);
    QCOMPARE(root->property("keyboardButton"), more);
    toolbar.clearKeyboardFocus();
    toolbar.applyOverflowLayout(wide);
    QVERIFY(!toolbar.hasKeyboardFocus());
}

void TestToolbarOverflow::overflowClosesOnRelayout()
{
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 300, 400));
    toolbar.show();
    toolbar.onOverflowRequested(0, 0, 28, 24);
    QVERIFY(toolbar.m_overflow && toolbar.m_overflow->isVisible());
    toolbar.applyOverflowLayout(QRect(0, 0, 260, 400));
    QVERIFY(!toolbar.m_overflow->isVisible());
    toolbar.hide();
}

void TestToolbarOverflow::overflowReturnsFocusToMore()
{
    RegionToolbarViewModel vm;
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 300, 400));
    toolbar.show();
    toolbar.onOverflowRequested(0, 0, 28, 24);
    QVERIFY(toolbar.m_overflow->isVisible());
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QVERIFY(toolbar.m_overflow->handleKey(&esc));
    QVERIFY(!toolbar.m_overflow->isVisible());
    auto* more = toolbar.m_rootItem->findChild<QQuickItem*>("toolbarMoreButton");
    QVERIFY(more);
    // The toolbar window never takes keyboard focus; More holds focus within it.
    QTRY_VERIFY(more->hasFocus());
    toolbar.hide();
}

// #238: VoiceOver read the capture toolbar as unnamed groups. Every button is
// named by its tooltip, the active drawing tool reads as checked (an action
// such as Copy is not a toggle), and More rows are named, pressable menu items.
void TestToolbarOverflow::buttonsAndMoreRowsAreNamedForScreenReaders()
{
    RegionToolbarViewModel vm;
    vm.setActiveTool(int(ToolId::Arrow));
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 300, 400));
    toolbar.show();
    QCoreApplication::processEvents();

    QHash<int, QAccessibleInterface*> buttons;
    QStringList unnamed;
    QList<QQuickItem*> pending{toolbar.m_rootItem};
    while (!pending.isEmpty()) {
        QQuickItem* node = pending.takeLast();
        pending.append(node->childItems());
        // ToolbarButton items (their Loader also carries buttonId).
        if (!node->isVisible() || !node->property("accessibleCheckable").isValid()) continue;
        QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(node);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::Button);
        if (accessible->text(QAccessible::Name).trimmed().isEmpty())
            unnamed << node->objectName() + QLatin1Char('#') + node->property("buttonId").toString();
        buttons.insert(node->property("buttonId").toInt(), accessible);
    }
    QVERIFY2(unnamed.isEmpty(), qPrintable(unnamed.join(QLatin1String(", "))));
    QVERIFY(buttons.contains(int(ToolId::Arrow)));
    QVERIFY(buttons.contains(int(ToolId::Copy)));
    QVERIFY(buttons.value(int(ToolId::Arrow))->state().checkable);
    QVERIFY(buttons.value(int(ToolId::Arrow))->state().checked);
    QVERIFY(!buttons.value(int(ToolId::Copy))->state().checkable);
    QVERIFY(buttons.value(int(ToolId::Arrow))->text(QAccessible::Name).contains(QStringLiteral("Arrow")));

    toolbar.onOverflowRequested(0, 0, 28, 24);
    QVERIFY(toolbar.m_overflow->isVisible());
    QQuickItem* menuRoot = toolbar.m_overflow->m_rootItem;
    QVERIFY(menuRoot);
    QList<QQuickItem*> rows;
    pending = {menuRoot};
    while (!pending.isEmpty()) {
        QQuickItem* node = pending.takeLast();
        pending.append(node->childItems());
        if (node->objectName().startsWith(QLatin1String("overflowButton_"))) rows << node;
    }
    QVERIFY(!rows.isEmpty());
    QQuickItem* pressable = nullptr;
    for (QQuickItem* row : rows) {
        QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(row);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::MenuItem);
        QVERIFY2(!accessible->text(QAccessible::Name).trimmed().isEmpty(), qPrintable(row->objectName()));
        if (!pressable && !accessible->state().disabled) pressable = row;
    }
    QVERIFY(pressable);
    QSignalSpy triggered(menuRoot, SIGNAL(actionTriggered(int)));
    QAccessibleInterface* row = QAccessible::queryAccessibleInterface(pressable);
    QVERIFY(row->actionInterface());
    row->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QCOMPARE(triggered.count(), 1);
    QCOMPARE(QStringLiteral("overflowButton_%1").arg(triggered.at(0).at(0).toInt()), pressable->objectName());
    toolbar.hide();
}

// #248: a button only drawn as disabled (Undo with nothing to undo) was read
// as available. It is disabled for screen readers now, and still shows its
// tooltip on hover through the toolbar's hover layer.
void TestToolbarOverflow::disabledButtonsReadAsUnavailableButKeepTooltips()
{
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() != "cocoa")
        QSKIP("QmlFloatingToolbar::show requires a native NSView.");
#endif
    RegionToolbarViewModel vm;
    vm.setCanUndo(false);
    QmlFloatingToolbar toolbar(&vm);
    toolbar.applyOverflowLayout(QRect(0, 0, 1600, 400));
    toolbar.show();
    QVERIFY(Test::waitForToolbarFrame(toolbar.m_view));

    QQuickItem* undo = nullptr;
    QList<QQuickItem*> pending{toolbar.m_rootItem};
    while (!pending.isEmpty() && !undo) {
        QQuickItem* node = pending.takeLast();
        pending.append(node->childItems());
        if (node->property("accessibleCheckable").isValid()
                && node->property("buttonId").toInt() == int(ToolId::Undo))
            undo = node;
    }
    QVERIFY(undo);
    QVERIFY(undo->property("isDisabled").toBool());
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(undo);
    QVERIFY(accessible);
    QVERIFY(accessible->state().disabled);

    // Repeater delegates are in the visual tree, not QObject children.
    QQuickItem* hover = nullptr;
    const QString hoverName = QStringLiteral("toolbarDisabledHover_%1").arg(int(ToolId::Undo));
    pending = {toolbar.m_rootItem};
    while (!pending.isEmpty() && !hover) {
        QQuickItem* node = pending.takeLast();
        pending.append(node->childItems());
        if (node->objectName() == hoverName) hover = node;
    }
    QVERIFY(hover);
    QVERIFY(hover->property("enabled").toBool());
    QSignalSpy hovered(toolbar.m_rootItem, SIGNAL(buttonHovered(int,double,double,double,double)));
    QSignalSpy unhovered(toolbar.m_rootItem, SIGNAL(buttonUnhovered()));
    QVERIFY(hovered.isValid());
    QVERIFY(unhovered.isValid());
    const QPoint center = hover->mapToScene(hover->boundingRect().center()).toPoint();
    const QPoint outside(center.x(), 1);
    // Start outside even when the real cursor was over Undo at show time.
    QTest::mouseMove(toolbar.m_view, outside);
    QTRY_VERIFY(!hover->property("containsMouse").toBool());
    hovered.clear();
    QTest::mouseMove(toolbar.m_view, center);
    QTRY_VERIFY(hover->property("containsMouse").toBool());
    QTRY_VERIFY(!hovered.isEmpty());
    QCOMPARE(hovered.last().at(0).toInt(), int(ToolId::Undo));

    // Leaving the disabled button hides its tooltip.
    unhovered.clear();
    QTest::mouseMove(toolbar.m_view, outside);
    QTRY_VERIFY(!hover->property("containsMouse").toBool());
    QVERIFY(!unhovered.isEmpty());

    // Re-enable Undo while the pointer rests on it.
    QTest::mouseMove(toolbar.m_view, center);
    QTRY_VERIFY(hover->property("containsMouse").toBool());
    hovered.clear();
    unhovered.clear();

    // Once available, the button is enabled again and the layer steps aside.
    // The row may be rebuilt, so look both items up again.
    vm.setCanUndo(true);
    const auto findNamed = [&](const std::function<bool(QQuickItem*)>& match) -> QQuickItem* {
        QList<QQuickItem*> nodes{toolbar.m_rootItem};
        while (!nodes.isEmpty()) {
            QQuickItem* node = nodes.takeLast();
            nodes.append(node->childItems());
            if (match(node)) return node;
        }
        return nullptr;
    };
    QTRY_VERIFY([&] {
        QQuickItem* button = findNamed([](QQuickItem* node) {
            return node->property("accessibleCheckable").isValid()
                && node->property("buttonId").toInt() == int(ToolId::Undo);
        });
        QQuickItem* layer = findNamed([&](QQuickItem* node) { return node->objectName() == hoverName; });
        QAccessibleInterface* now = button ? QAccessible::queryAccessibleInterface(button) : nullptr;
        // MouseArea.enabled (not Item::isEnabled) decides whether it takes hover.
        return now && !now->state().disabled && layer && !layer->property("enabled").toBool();
    }());
    QQuickItem* layer = findNamed([&](QQuickItem* node) { return node->objectName() == hoverName; });
    QVERIFY(layer);
    QTRY_VERIFY(!layer->property("containsMouse").toBool());
    QTRY_VERIFY(!hovered.isEmpty());
    QCOMPARE(hovered.last().at(0).toInt(), int(ToolId::Undo));
    toolbar.hide();
}

void TestToolbarOverflow::hostCommandBoundaries()
{
    auto& settings = PinWindowSettingsManager::instance();
    const auto hidden = settings.hiddenToolbarTools();
    const auto restore = qScopeGuard([&] { settings.setHiddenToolbarTools(hidden); });
    RegionToolbarViewModel capture;
    CanvasToolbarViewModel canvas;
    PinToolbarViewModel pin;
    QVERIFY(!ids(capture.buttons()).contains(int(ToolId::Measure)));
    QVERIFY(!ids(canvas.buttons()).contains(int(ToolId::Measure)));
    QVERIFY(!ids(capture.buttons()).contains(int(ToolId::Crop)));
    QVERIFY(!ids(canvas.buttons()).contains(int(ToolId::Crop)));
    QVERIFY(ids(canvas.buttons()).contains(10001));
    for (const bool hideDone : {false, true}) {
        settings.setHiddenToolbarTools(hideDone ? QStringList{"Done"} : QStringList{});
        pin.refreshButtons();
        QSignalSpy done(&pin, &PinToolbarViewModel::doneClicked);
        pin.handleButtonClicked(PinToolbarViewModel::ButtonDone);
        QCOMPARE(done.size(), int(!hideDone));
        for (const int width : {1, 100, 300, 640}) {
            const auto layout = computeToolbarOverflow(pin.buttons(), width, int(ToolId::Arrow));
            const auto main = ids(layout.visibleButtons);
            const auto more = ids(layout.overflowButtons);
            const auto all = main + more;
            QCOMPARE(all.count(int(ToolId::Measure)), 1);
            QCOMPARE(all.count(int(ToolId::Crop)), 1);
            QCOMPARE(all.count(PinToolbarViewModel::ButtonDone), int(!hideDone));
            QVERIFY(layout.width <= width);
            if (width <= 100) {
                QVERIFY(!layout.showDragHandle);
                QVERIFY(main.isEmpty());
                QCOMPARE(more, ids(pin.buttons()));
            } else {
                QVERIFY(main.contains(int(ToolId::Copy)));
                QVERIFY(main.contains(int(ToolId::Save)));
                QCOMPARE(main.contains(PinToolbarViewModel::ButtonDone), !hideDone);
            }
        }
    }
}

void TestToolbarOverflow::layout_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<bool>("ocr");
    for (int width : {1, 100, 300, 500, 640, 1920})
        for (bool ocr : {false, true})
            QTest::newRow(qPrintable(QString("%1-ocr-%2").arg(width).arg(ocr))) << width << ocr;
}

void TestToolbarOverflow::layout()
{
    QFETCH(int, width);
    QFETCH(bool, ocr);
    QmlWindowedToolbar toolbar;
    toolbar.viewModel()->setOCRAvailable(ocr);
    toolbar.ensureView();
    QVERIFY(toolbar.m_rootItem);
    QCOMPARE(toolbar.m_view->status(), QQuickView::Ready);
    const QRect bounds = toolbarUsableBounds(QRect(-width, -200, width, 400));
    toolbar.applyOverflowLayout(bounds);
    const QSize expectedSize(toolbar.m_rootItem->property("constrainedWidth").toInt(),
                             toolbar.m_rootItem->property("barHeight").toInt());
    // Native windows and QQuickView can finish resizing in follow-up events;
    // one processEvents() pass does not guarantee their geometry has settled.
    QCoreApplication::processEvents();
    QTRY_COMPARE(toolbar.m_view->size(), expectedSize);
    QCOMPARE(toolbar.m_rootItem->size(), QSizeF(expectedSize));
    QVERIFY2(toolbar.m_view->width() <= bounds.width(),
             qPrintable(QString("toolbar width %1 exceeds usable width %2")
                 .arg(toolbar.m_view->width()).arg(bounds.width())));
    QSet<int> expected;
    for (const auto& b : toolbar.viewModel()->buttons())
        if (ocr || !b.toMap().value("isOCR").toBool()) expected.insert(b.toMap().value("id").toInt());
    QSet<int> actual;
    for (const char* property : {"displayButtons", "overflowButtons"}) {
        for (const auto& b : toolbar.m_rootItem->property(property).toList()) {
            const int id = b.toMap().value("id").toInt();
            QVERIFY(!actual.contains(id));
            actual.insert(id);
        }
    }
    QCOMPARE(actual, expected);
    if (width >= 300) {
        QSet<int> visible;
        for (const auto& b : toolbar.m_rootItem->property("displayButtons").toList())
            visible.insert(b.toMap().value("id").toInt());
        QVERIFY(visible.contains(int(ToolId::Save)));
        QVERIFY(visible.contains(int(ToolId::Copy)));
        QVERIFY(visible.contains(PinToolbarViewModel::ButtonDone));
    }
    // Rendered buttons must fit the computed view, not merely its model.
    for (QQuickItem* item : toolbar.m_rootItem->findChildren<QQuickItem*>()) {
        if (!item->isVisible() || item->metaObject()->indexOfProperty("buttonId") < 0) continue;
        const QRectF geometry = item->mapRectToItem(toolbar.m_rootItem, item->boundingRect());
        QVERIFY2(geometry.left() >= 0 && geometry.right() <= toolbar.m_view->width(),
                  qPrintable(QString("button %1 outside width %2: %3..%4")
                      .arg(item->property("buttonId").toInt()).arg(toolbar.m_view->width())
                      .arg(geometry.left()).arg(geometry.right())));
    }
    toolbar.applyOverflowLayout(QRect(10, 10, 1900, 1000));
    const int expandedWidth = toolbar.m_rootItem->property("constrainedWidth").toInt();
    QCoreApplication::processEvents();
    QTRY_COMPARE(toolbar.m_view->width(), expandedWidth);
    QVERIFY(toolbar.m_rootItem->property("overflowButtons").toList().isEmpty());
    QVERIFY(toolbar.m_rootItem->property("showDragHandle").toBool());
}

void TestToolbarOverflow::safePositioning()
{
    for (const QRect screen : {QRect(0, 0, 640, 480), QRect(-500, -300, 500, 300),
                                QRect(0, 0, 1, 1), QRect()}) {
        const QRect bounds = toolbarUsableBounds(screen);
        for (const QSize size : {QSize(638, 32), QSize(2000, 900), QSize(28, 24)}) {
            const QPoint pos = boundToolbarPosition(QPoint(9000, -9000), size, bounds);
            if (bounds.isEmpty()) { QCOMPARE(pos, QPoint()); continue; }
            QVERIFY(pos.x() >= bounds.left());
            QVERIFY(pos.y() >= bounds.top());
            if (size.width() <= bounds.width()) QVERIFY(pos.x() + size.width() <= bounds.x() + bounds.width());
            if (size.height() <= bounds.height()) QVERIFY(pos.y() + size.height() <= bounds.y() + bounds.height());
        }
    }
}

void TestToolbarOverflow::menuActionsAndLifetime()
{
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == "offscreen") QSKIP("Native popup lifecycle requires Cocoa");
#endif
    QWidget host;
    host.resize(200, 100);
    host.show();
    QmlWindowedToolbar toolbar;
    toolbar.setAssociatedWidgets(&host, nullptr);
    toolbar.show();
    toolbar.applyOverflowLayout(QRect(10, 10, 100, 200));
    auto* more = toolbar.m_rootItem->findChild<QQuickItem*>("toolbarMoreButton");
    QVERIFY(more);
    QVERIFY(more->isVisible());
    QSignalSpy closed(&toolbar, &QmlWindowedToolbar::closeRequested);
    QSignalSpy undo(toolbar.viewModel(), &PinToolbarViewModel::undoClicked);
    QTRY_VERIFY(toolbar.m_view->isExposed());
    const QPoint moreCenter = more->mapToScene(more->boundingRect().center()).toPoint();
    QTest::mouseMove(toolbar.m_view, QPoint(1, 1));
    QTest::mouseMove(toolbar.m_view, moreCenter);
    QTRY_VERIFY(toolbar.tooltipWindow() && toolbar.tooltipWindow()->isVisible());
    auto* tip = qobject_cast<QQuickView*>(toolbar.tooltipWindow());
    QVERIFY(tip && tip->rootObject());
    QCOMPARE(tip->rootObject()->property("tooltipText").toString(), more->property("tooltipText").toString());
    QCOMPARE(tip->transientParent(), toolbar.window());
    QTest::mousePress(toolbar.m_view, Qt::LeftButton, Qt::NoModifier, moreCenter);
    QVERIFY(!tip->isVisible());
    QTest::mouseRelease(toolbar.m_view, Qt::LeftButton, Qt::NoModifier, moreCenter);
    QTRY_VERIFY(toolbar.m_overflow->m_rootItem);
    QCOMPARE(toolbar.m_overflow->m_view->status(), QQuickView::Ready);
    QVERIFY(toolbar.m_overflow->m_view->isVisible());
    QVERIFY(toolbar.m_overflow->m_view->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
    QVERIFY(toolbar.m_view->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(toolbar.m_view, &leave);
    QVERIFY(toolbar.m_overflow->m_view->isVisible());
    const auto buttons = toolbar.m_overflow->m_rootItem->property("buttons").toList();
    const int beautifyIndex = ids(buttons).indexOf(int(ToolId::Beautify));
    QVERIFY(beautifyIndex >= 0);
    toolbar.viewModel()->setOutputEnabled(false);
    toolbar.m_overflow->m_rootItem->setProperty("selectedIndex", beautifyIndex);
    QSignalSpy actions(toolbar.m_overflow->m_rootItem, SIGNAL(actionTriggered(int)));
    QVERIFY(QMetaObject::invokeMethod(toolbar.m_overflow->m_rootItem, "activateSelected"));
    QVERIFY(actions.isEmpty());
    QVERIFY(toolbar.m_overflow->isVisible());
    toolbar.viewModel()->setOutputEnabled(true);
    int undoIndex = -1;
    for (int i = 0; i < buttons.size(); ++i)
        if (buttons[i].toMap().value("id").toInt() == int(ToolId::Undo)) undoIndex = i;
    QVERIFY(undoIndex >= 0);
    toolbar.m_overflow->m_rootItem->setProperty("selectedIndex", undoIndex);
    QMetaObject::invokeMethod(toolbar.m_overflow->m_rootItem, "activateSelected");
    QCOMPARE(undo.count(), 0);
    toolbar.viewModel()->setCanUndo(true);
    QMetaObject::invokeMethod(toolbar.m_overflow->m_rootItem, "activateSelected");
    QCOMPARE(undo.count(), 1);
    QVERIFY(!toolbar.m_overflow->m_view->isVisible());
    QCOMPARE(closed.count(), 0);
    toolbar.onOverflowRequested(8, 4, 28, 24);
    QTest::keyClick(&host, Qt::Key_Down);
    QVERIFY(toolbar.m_overflow->m_rootItem->property("selectedIndex").toInt() >= 0);
    QTest::keyClick(&host, Qt::Key_Escape);
    QVERIFY(!toolbar.m_overflow->m_view->isVisible());
    QCOMPARE(closed.count(), 0);
    toolbar.onOverflowRequested(8, 4, 28, 24);
    toolbar.m_overflow->m_rootItem->setProperty("maximumHeight", 80);
    toolbar.m_overflow->m_rootItem->setProperty("selectedIndex", buttons.size() - 2);
    QMetaObject::invokeMethod(toolbar.m_overflow->m_rootItem, "moveSelection", Q_ARG(QVariant, 1));
    QCoreApplication::processEvents();
    auto* list = toolbar.m_overflow->m_rootItem->findChild<QQuickItem*>("toolbarOverflowList");
    QVERIFY(list);
    QVERIFY(list->property("contentY").toReal() > 0);
    QSignalSpy done(toolbar.viewModel(), &PinToolbarViewModel::doneClicked);
    QTest::keyClick(&host, Qt::Key_Return);
    QCOMPARE(done.count(), 1);
    QCOMPARE(closed.count(), 0);
    toolbar.onOverflowRequested(8, 4, 28, 24);
    toolbar.hide();
    QVERIFY(!toolbar.m_overflow->m_view->isVisible());

    const QString artifactDir = qEnvironmentVariable("SNAPTRAY_TEST_ARTIFACT_DIR");
    if (!artifactDir.isEmpty()) {
        QVERIFY(QDir().mkpath(artifactDir));
        toolbar.show();
        toolbar.applyOverflowLayout(QRect(10, 10, 480, 400));
        QTest::qWait(100);
        QVERIFY(toolbar.m_view->grabWindow().save(QDir(artifactDir).filePath("toolbar-500.png")));
        const QPointF anchor = more->mapToItem(toolbar.m_rootItem, QPointF());
        toolbar.onOverflowRequested(anchor.x(), anchor.y(), more->width(), more->height());
        QTest::qWait(100);
        QVERIFY(toolbar.m_overflow->m_view->grabWindow().save(QDir(artifactDir).filePath("toolbar-overflow.png")));
    }
    toolbar.close();
    QVERIFY(!toolbar.overflowWindow());
    QVERIFY(!toolbar.tooltipWindow());
}
}

QTEST_MAIN(SnapTray::TestToolbarOverflow)
#include "tst_ToolbarOverflow.moc"
