#include <QtTest/QtTest>

#include "beautify/FrameStyleLibrary.h"
#include "qml/BeautifyPanelBackend.h"
#include "qml/QmlBeautifyPanel.h"
#include "qml/QmlOverlayManager.h"
#include "settings/BeautifySettingsManager.h"
#include "settings/Settings.h"
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"

#include <QAccessible>
#include <QMouseEvent>
#include <QQuickItem>
#include <QScreen>
#include <QScopeGuard>
#include <QStyleHints>
#include <QQuickView>
#include <QQmlContext>
#include <QQmlProperty>
#include <QSignalSpy>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

// QmlBeautifyPanel keeps this gap to the screen edges.
constexpr int kScreenEdgeMargin = 16;

// Repeater delegates are visual children, not QObject children.
QQuickItem* findItem(QQuickItem* node, const QString& name)
{
    if (!node)
        return nullptr;
    if (node->objectName() == name)
        return node;
    for (QQuickItem* child : node->childItems()) {
        if (QQuickItem* found = findItem(child, name))
            return found;
    }
    return nullptr;
}

// Shows the panel; returns null if its QML did not load.
QQuickView* openPanel(SnapTray::QmlBeautifyPanel& panel,
                      const BeautifySettings& settings = BeautifySettings{},
                      const QRect& anchor = QRect(100, 100, 400, 300))
{
    panel.setSettings(settings);
    panel.showNear(anchor);
    auto* view = qobject_cast<QQuickView*>(panel.window());
    return view && view->rootObject() ? view : nullptr;
}

void clearSavedStyles()
{
    auto settings = SnapTray::getSettings();
    settings.remove(QStringLiteral("beautify/customStyles"));
    settings.remove(QStringLiteral("beautify/frameStyles"));
    settings.sync();
    SnapTray::FrameStyleLibrary::instance().reload();
}

// Counts picks instead of opening the file dialog.
class PickCountingBackend final : public SnapTray::BeautifyPanelBackend
{
    Q_OBJECT

public:
    Q_INVOKABLE void pickBackgroundImage() { ++pickCount; }
    int pickCount = 0;
};

} // namespace

class tst_BeautifyPanelQml : public QObject
{
    Q_OBJECT

private slots:
    void testDismissButton_DoesNotOverlapDragArea();
    void testSliderBindingSurvivesReopen_data();
    void testSliderBindingSurvivesReopen();
    void testResultsComeFirst_CustomizeCollapsed();
    void testScreenSizedPanelPosition_data();
    void testScreenSizedPanelPosition();
    void testPositionNearRightEdge_data();
    void testPositionNearRightEdge();
    void testStyleCardAndShadowToggle();
    void testHoveredPresetTracksTheme();
    void testCustomizeAlignmentAndImageExportState();
    void testKeyboardAcrossLayouts();
    void testAccessiblePressActivatesOnce();
    void testTallPanelScrollsOnShortScreen();
    void testCustomizeNearScreenBottomStaysOnScreen();
    void testSaveStyleByName();
    void testRenameFollowsTheStyleWhenAnotherIsDeleted();
    void testSaveExplainsAFullList();
};

void tst_BeautifyPanelQml::testSliderBindingSurvivesReopen_data()
{
    QTest::addColumn<QString>("rowName");
    QTest::addColumn<QByteArray>("property");
    QTest::addColumn<int>("movedValue");
    QTest::newRow("padding") << QString("beautifyPaddingSlider") << QByteArray("padding") << 80;
    QTest::newRow("corners") << QString("beautifyCornerSlider") << QByteArray("cornerRadius") << 14;
    QTest::newRow("blur") << QString("beautifyBlurSlider") << QByteArray("shadowBlur") << 24;
}

void tst_BeautifyPanelQml::testSliderBindingSurvivesReopen()
{
    QFETCH(QString, rowName);
    QFETCH(QByteArray, property);
    QFETCH(int, movedValue);
    SnapTray::QmlBeautifyPanel panel;
    BeautifySettings saved;
    saved.padding = 64;
    saved.cornerRadius = 8;
    saved.shadowBlur = 12;
    saved.shadowEnabled = true;
    auto* view = openPanel(panel, saved);
    QVERIFY(view);
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    QVERIFY(backend);
    auto* row = view->rootObject()->findChild<QObject*>(rowName);
    QVERIFY(row);
    auto* slider = row->findChild<QObject*>(QStringLiteral("settingsSliderInput"));
    QVERIFY(slider);
    const int savedValue = backend->property(property.constData()).toInt();
    slider->setProperty("value", movedValue);
    QVERIFY(QMetaObject::invokeMethod(slider, "moved", Qt::DirectConnection));
    QCOMPARE(backend->property(property.constData()).toInt(), movedValue);
    backend->requestClose();
    QVERIFY(!panel.isVisible());
    panel.setSettings(saved);
    panel.showNear(QRect(100, 100, 400, 300));
    QCOMPARE(panel.window(), static_cast<QWindow*>(view));
    QCOMPARE(row->property("value").toInt(), savedValue);
    QCOMPARE(slider->property("value").toInt(), savedValue);
    QCOMPARE(backend->property(property.constData()).toInt(), savedValue);
}

void tst_BeautifyPanelQml::testDismissButton_DoesNotOverlapDragArea()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("Beautify panel QML interaction test requires a real screen");
    }

    SnapTray::BeautifyPanelBackend backend;

    QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    view.rootContext()->setContextProperty(QStringLiteral("beautifyBackend"), &backend);
    view.setResizeMode(QQuickView::SizeViewToRootObject);
    view.setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/panels/BeautifyPanel.qml")));

    if (view.status() != QQuickView::Ready) {
        const auto errors = view.errors();
        QStringList messages;
        for (const auto& error : errors) {
            messages.append(error.toString());
        }
        QFAIL(qPrintable(messages.join('\n')));
    }

    view.show();
    if (!QTest::qWaitForWindowExposed(&view)) {
        QSKIP("Beautify panel test window could not be exposed");
    }

    auto* rootItem = view.rootObject();
    QVERIFY(rootItem);

    auto* dismissButton = rootItem->findChild<QQuickItem*>(QStringLiteral("beautifyPanelDismissButton"));
    QVERIFY(dismissButton);
    QTRY_VERIFY(dismissButton->width() > 0.0);
    QTRY_VERIFY(dismissButton->height() > 0.0);

    auto* dragArea = rootItem->findChild<QQuickItem*>(QStringLiteral("beautifyPanelDragArea"));
    QVERIFY(dragArea);
    QTRY_VERIFY(dragArea->width() > 0.0);

    const QRectF dismissRect = dismissButton->mapRectToScene(
        QRectF(0.0, 0.0, dismissButton->width(), dismissButton->height()));
    const QRectF dragRect = dragArea->mapRectToScene(
        QRectF(0.0, 0.0, dragArea->width(), dragArea->height()));

    QVERIFY2(!dragRect.intersects(dismissRect),
             "Dismiss button hit area must stay outside the draggable title bar region.");
    QVERIFY2(dragRect.right() <= dismissRect.left(),
             "Drag area should end before the dismiss button begins.");
}

void tst_BeautifyPanelQml::testResultsComeFirst_CustomizeCollapsed()
{
    // #227: styles and backgrounds are visible; the pixel controls wait under
    // Customize, and opening it grows the panel without moving it off screen.
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();

    for (int i = 0; i < 4; ++i) {
        auto* card = findItem(root, QStringLiteral("beautifyStyle%1").arg(i));
        QVERIFY(card);
        QVERIFY(card->isVisible());
    }
    for (int i = 0; i < 8; ++i) {
        QVERIFY(findItem(root, QStringLiteral("beautifyBackground%1").arg(i)));
    }
    auto* standard = findItem(root, QStringLiteral("beautifyStyle1"));
    QVERIFY(standard->property("chosen").toBool());
    auto* custom = findItem(root, QStringLiteral("beautifyCustomStyleCaption"));
    QVERIFY(custom);
    QVERIFY(!custom->isVisible());

    auto* content = findItem(root, QStringLiteral("beautifyCustomizeContent"));
    QVERIFY(content);
    QVERIFY(!content->isVisible());
    const qreal collapsed = root->height();

    root->setProperty("customizeExpanded", true);
    QVERIFY(content->isVisible());
    QTRY_VERIFY(root->property("wide").toBool() ? root->height() == collapsed : root->height() >= collapsed);
    QTRY_COMPARE(qreal(view->height()), root->height());
    // The panel moves up after it grows; on macOS the move lands a little later.
    if (QScreen* screen = view->screen()) {
        QTRY_VERIFY(view->geometry().bottom() <= screen->availableGeometry().bottom());
    }

    // Stays as left while the panel is reused.
    panel.hide();
    panel.showNear(QRect(100, 100, 400, 300));
    QVERIFY(root->property("customizeExpanded").toBool());
}

void tst_BeautifyPanelQml::testScreenSizedPanelPosition_data()
{
    QTest::addColumn<int>("extraSize");
    QTest::newRow("one-pixel-room") << -1;
    QTest::newRow("exact-fit") << 0;
    QTest::newRow("oversized") << 100;
}

void tst_BeautifyPanelQml::testScreenSizedPanelPosition()
{
    QFETCH(int, extraSize);
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect available = screen->availableGeometry();
    const QRect anchor(available.center(), QSize(1, 1));
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel, BeautifySettings{}, anchor);
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    panel.hide();

    // Force the boundary sizes on every host, including large desktop screens.
    // Keep maxHeight unchanged on reopen so these dimensions survive until polish.
    const QSize insetSize = available.size()
        - QSize(2 * kScreenEdgeMargin, 2 * kScreenEdgeMargin)
        + QSize(extraSize, extraSize);
    view->rootObject()->setSize(insetSize);
    view->resize(insetSize);
    panel.showNear(anchor);
    const int remainingSpace = qMax(0, -extraSize);
    QCOMPARE(view->position(), available.topLeft()
        + QPoint(kScreenEdgeMargin, kScreenEdgeMargin + remainingSpace));

    // Dragging uses the whole available screen without the opening margin.
    const QSize dragSize = available.size() + QSize(extraSize, extraSize);
    view->rootObject()->setSize(dragSize);
    view->resize(dragSize);
    QVERIFY(QMetaObject::invokeMethod(&panel, "onDragStarted", Qt::DirectConnection));
    QVERIFY(QMetaObject::invokeMethod(&panel, "onDragMoved", Qt::DirectConnection,
                                     Q_ARG(double, 0.0), Q_ARG(double, 0.0)));
    QCOMPARE(view->position(), available.topLeft() + QPoint(remainingSpace, remainingSpace));
    QVERIFY(QMetaObject::invokeMethod(&panel, "onDragFinished", Qt::DirectConnection));
    QCOMPARE(view->y(), available.top() + kScreenEdgeMargin);
}

void tst_BeautifyPanelQml::testPositionNearRightEdge_data()
{
    QTest::addColumn<int>("overflow");
    QTest::newRow("fits-at-right-edge") << 0;
    QTest::newRow("one-pixel-overflow") << 1;
}

void tst_BeautifyPanelQml::testPositionNearRightEdge()
{
    QFETCH(int, overflow);
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect available = screen->availableGeometry();
    SnapTray::QmlBeautifyPanel panel;
    panel.setSettings(BeautifySettings{});
    panel.showNear(available);
    panel.hide();
    auto* view = qobject_cast<QQuickView*>(panel.window());
    QVERIFY(view && view->rootObject());
    constexpr int kAnchorGap = 8;
    // On smaller displays exercise placement at compact width, as in
    // testScreenSizedPanelPosition. Keep the left edge fixed so the
    // one-pixel overflow doesn't require a half-point macOS window origin.
    const int panelWidth = qMin(view->width(), available.width() / 2 - kAnchorGap - kScreenEdgeMargin);
    QVERIFY(panelWidth > 0);
    view->rootObject()->setWidth(panelWidth);
    view->resize(panelWidth, view->height());
    const int rightmost = available.right() + 1 - kScreenEdgeMargin - panelWidth;
    const QRect anchor(QPoint(rightmost - kAnchorGap, available.center().y()), QSize(1 + overflow, 1));
    panel.showNear(anchor);
    QCOMPARE(panel.window()->x(), overflow == 0
        ? rightmost : anchor.left() - panelWidth - kAnchorGap);
}

void tst_BeautifyPanelQml::testHoveredPresetTracksTheme()
{
    const auto original = ToolbarStyleConfig::loadStyle();
    const auto apply = [](ToolbarStyleType style) {
        ToolbarStyleConfig::saveStyle(style);
        DesignSystem::instance().refreshTheme();
    };
    const auto restore = qScopeGuard([&] { apply(original); });
    apply(ToolbarStyleType::Dark);
    SnapTray::QmlBeautifyPanel panel;
    panel.setSettings(BeautifySettings{});
    panel.showNear(QRect(100, 100, 400, 300));
    auto* view = qobject_cast<QQuickView*>(panel.window());
    QVERIFY(view && QTest::qWaitForWindowExposed(view));
    auto* swatch = findItem(view->rootObject(), QStringLiteral("beautifyBackground2"));
    QVERIFY(swatch && !swatch->property("chosen").toBool());
    swatch->parentItem()->ensurePolished();
    // Keep the simulated hover through both theme changes. Processing queued
    // native moves here can replace it with the desktop cursor position.
    const auto center = swatch->mapToScene(swatch->boundingRect().center());
    QMouseEvent hover(QEvent::MouseMove, center, view->mapToGlobal(center),
                      Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(view, &hover);
    const auto border = [&] { return QQmlProperty::read(swatch, "border.color").value<QColor>(); };
    const auto dark = DesignSystem::instance().beautifyPresetHoverRing();
    QCOMPARE(border(), dark);
    apply(ToolbarStyleType::Light);
    const auto light = DesignSystem::instance().beautifyPresetHoverRing();
    QVERIFY(light != dark);
    QCOMPARE(border(), light);
    apply(ToolbarStyleType::Dark);
    QCOMPARE(border(), dark);
}

void tst_BeautifyPanelQml::testStyleCardAndShadowToggle()
{
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel);
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QQuickItem* root = view->rootObject();
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    QVERIFY(backend);

    auto* flat = findItem(root, QStringLiteral("beautifyStyle3"));
    QVERIFY(flat);
    const QPointF center = flat->mapToScene(QPointF(flat->width() / 2, flat->height() / 3));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, center.toPoint());
    QTRY_COMPARE(backend->currentStyle(), 3);
    QVERIFY(flat->property("chosen").toBool());
    QVERIFY(!backend->shadowEnabled());

    // Keyboard: Space on a focused card applies it.
    auto* compact = findItem(root, QStringLiteral("beautifyStyle0"));
    compact->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(backend->currentStyle(), 0);
    // Return does the same.
    auto* standard = findItem(root, QStringLiteral("beautifyStyle1"));
    QVERIFY(standard);
    standard->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE(backend->currentStyle(), 1);
    compact->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(backend->currentStyle(), 0);

    // Background swatches take Space and Return too.
    auto* swatch2 = findItem(root, QStringLiteral("beautifyBackground2"));
    auto* swatch5 = findItem(root, QStringLiteral("beautifyBackground5"));
    QVERIFY(swatch2 && swatch5);
    swatch2->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(backend->currentPreset(), 2);
    swatch5->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE(backend->currentPreset(), 5);
    QCOMPARE(backend->currentStyle(), 0); // a background leaves the style alone

    // The shared switch now drives the shadow, and the blur slider follows it.
    auto* toggle = root->findChild<QObject*>(QStringLiteral("beautifyShadowToggle"));
    auto* blur = findItem(root, QStringLiteral("beautifyBlurSlider"));
    QVERIFY(toggle && blur);
    QVERIFY(toggle->property("checked").toBool());
    QVERIFY(blur->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(toggle, "toggled", Q_ARG(bool, false)));
    QVERIFY(!backend->shadowEnabled());
    QVERIFY(!toggle->property("checked").toBool());
    QVERIFY(!blur->isEnabled());
    // Compact without its shadow is no longer Compact.
    QCOMPARE(backend->currentStyle(), -1);
    auto* custom = findItem(root, QStringLiteral("beautifyCustomStyleCaption"));
    QVERIFY(custom);
    QTRY_VERIFY(custom->isVisible());
    QVERIFY(!compact->property("chosen").toBool());

    // A value no style has shows "Custom".
    backend->applyStyle(1);
    QTRY_VERIFY(!custom->isVisible());
    backend->setPadding(150);
    QTRY_VERIFY(custom->isVisible());

    // The Customize header opens and closes with Space and Return.
    auto* customize = findItem(root, QStringLiteral("beautifyCustomizeToggle"));
    QVERIFY(customize);
    const bool expanded = root->property("customizeExpanded").toBool();
    customize->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_COMPARE(root->property("customizeExpanded").toBool(), !expanded);
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE(root->property("customizeExpanded").toBool(), expanded);
}

void tst_BeautifyPanelQml::testKeyboardAcrossLayouts()
{
    // Native macOS Tab navigation may exclude switches. Exercise the
    // full keyboard traversal contract without changing the user's policy.
    auto* hints = QGuiApplication::styleHints();
    const auto previous = hints->tabFocusBehavior();
    const auto restorePolicy = qScopeGuard([=] { hints->setTabFocusBehavior(previous); });
    hints->setTabFocusBehavior(Qt::TabFocusAllControls);
    SnapTray::QmlBeautifyPanel panel;
    BeautifySettings look;
    look.alignment = BeautifyAlignment::BottomRight;
    look.borderEnabled = true;
    look.borderWidth = 4;
    auto* view = openPanel(panel, look);
    QVERIFY(view && QTest::qWaitForWindowExposed(view));
    auto* root = view->rootObject();
    root->setProperty("customizeExpanded", true);
    root->setProperty("maxHeight", 680);
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    for (const auto* name : {"beautifyColorStart", "beautifyColorEnd"}) {
        auto* chip = findItem(root, name);
        QVERIFY(chip && chip->isVisible() && chip->width() >= 28 && chip->height() >= 28);
    }
    auto* border = findItem(root, "beautifyBorderToggle");
    auto* center = findItem(root, "beautifyAnchor4");
    auto* corner = findItem(root, "beautifyAnchor8");
    QVERIFY(backend && border && center && corner);
    QSignalSpy changes(backend, &SnapTray::BeautifyPanelBackend::settingsStateChanged);
    for (int width : {360, 1120}) {
        root->setProperty("maxWidth", width);
        QTRY_COMPARE(view->width(), width);
        QCOMPARE(changes.count(), 0);
        auto* toggle = border->nextItemInFocusChain();
        QVERIFY(toggle && border->isAncestorOf(toggle));
        toggle->forceActiveFocus();
        QTest::keyClick(view, Qt::Key_Space);
        QVERIFY(!backend->borderEnabled());
        QCOMPARE(changes.count(), 1);
        center->forceActiveFocus();
        QCOMPARE(backend->alignment(), 8);
        QTest::keyClick(view, Qt::Key_Return);
        QCOMPARE(backend->alignment(), 4);
        QCOMPARE(changes.count(), 2);
        corner->forceActiveFocus();
        QTest::keyClick(view, Qt::Key_Space);
        toggle->forceActiveFocus();
        QTest::keyClick(view, Qt::Key_Space);
        QCOMPARE(changes.count(), 4);
        QCOMPARE(backend->settings().borderWidth, 4);
        QVERIFY(backend->borderEnabled());
        QCOMPARE(backend->alignment(), 8);
        changes.clear();
    }
}

void tst_BeautifyPanelQml::testCustomizeAlignmentAndImageExportState()
{
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel, BeautifySettings{}, QRect(80, 80, 320, 240));
    QVERIFY(view);
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    QVERIFY(backend);
    auto* root = view->rootObject();
    root->setProperty("customizeExpanded", true);
    auto* anchor = findItem(root, "beautifyAnchor8");
    auto* exportButton = findItem(root, "beautifyExportButton");
    QVERIFY(anchor && exportButton && anchor->isVisible());
    anchor->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QCOMPARE(backend->alignment(), int(BeautifyAlignment::BottomRight));
    backend->setBackgroundType(int(BeautifyBackgroundType::Image));
    QVERIFY(!exportButton->isEnabled());
    backend->setBackgroundType(int(BeautifyBackgroundType::Transparent));
    QVERIFY(exportButton->isEnabled());

    auto* save = findItem(root, "beautifySaveButton");
    QVERIFY(save);
    QSignalSpy saves(backend, &SnapTray::BeautifyPanelBackend::saveRequested);
    QSignalSpy exports(backend, &SnapTray::BeautifyPanelBackend::exportRequested);
    save->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Return);
    QCOMPARE(saves.count(), 1);
    auto* menu = root->findChild<QObject*>("beautifyExportMenu");
    QVERIFY(menu);
    exportButton->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Space);
    QTRY_VERIFY(menu->property("opened").toBool());
    // Simulate a native resize returning keyboard focus to the panel.
    save->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("visible").toBool());
    QVERIFY(view->isVisible());
    QCOMPARE(exports.count(), 0);
    QTRY_VERIFY(exportButton->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Down);
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE(exports.count(), 1);
    QCOMPARE(saves.count(), 1);
}

// SettingsButton answers accessible presses itself. A second handler on the
// instance runs as well, which opened the image picker twice.
void tst_BeautifyPanelQml::testAccessiblePressActivatesOnce()
{
    PickCountingBackend backend;
    QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
    view.rootContext()->setContextProperty(QStringLiteral("beautifyBackend"), &backend);
    view.setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/panels/BeautifyPanel.qml")));
    QCOMPARE(view.status(), QQuickView::Ready);
    QQuickItem* root = view.rootObject();
    QVERIFY(root);
    root->setProperty("customizeExpanded", true);
    const auto press = [](QQuickItem* item) {
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(item);
        if (!iface || !iface->actionInterface())
            return false;
        iface->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        return true;
    };

    QQuickItem* anchor = findItem(root, QStringLiteral("beautifyAnchor8"));
    QVERIFY(anchor);
    QSignalSpy anchorClicked(anchor, SIGNAL(clicked()));
    QVERIFY(press(anchor));
    QCOMPARE(anchorClicked.count(), 1);
    QCOMPARE(backend.alignment(), int(BeautifyAlignment::BottomRight));

    backend.setBackgroundType(int(BeautifyBackgroundType::Image));
    QQuickItem* chooseImage = findItem(root, QStringLiteral("beautifyChooseImage"));
    QVERIFY(chooseImage);
    QVERIFY(press(chooseImage));
    QCOMPARE(backend.pickCount, 1);
}

void tst_BeautifyPanelQml::testTallPanelScrollsOnShortScreen()
{
    // With Customize open the panel is taller than a 768 px laptop screen.
    // It must stop at the height it is given and scroll, so Copy/Save stay reachable.
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();
    // showNear limits the panel to the anchor screen, less the edge margins.
    if (QScreen* screen = QGuiApplication::screenAt(QPoint(300, 250))) {
        QCOMPARE(root->property("maxHeight").toInt(),
                 screen->availableGeometry().height() - 2 * kScreenEdgeMargin);
    }
    auto* scroller = findItem(root, QStringLiteral("beautifyPanelScroller"));
    auto* preview = findItem(root, QStringLiteral("beautifyPreviewFrame"));
    auto* save = findItem(root, QStringLiteral("beautifySaveButton"));
    QVERIFY(preview && scroller && save);
    root->setProperty("maxWidth", 960);
    root->setProperty("maxHeight", 620);
    QVERIFY(root->property("wide").toBool());
    QCOMPARE(root->width(), 960);
    QCOMPARE(scroller->width(), 304);
    const auto fixedPreview = preview->size();
    root->setProperty("customizeExpanded", true);
    QTRY_VERIFY(scroller->property("interactive").toBool());
    QCOMPARE(preview->size(), fixedPreview);
    QVERIFY(QMetaObject::invokeMethod(root, "startNamingStyle"));
    auto* input = findItem(root, QStringLiteral("beautifyStyleNameInput"));
    QVERIFY(input);
    input->setProperty("text", QStringLiteral("Draft"));
    QTRY_VERIFY(input->hasActiveFocus());
    root->setProperty("maxWidth", 959);
    QCOMPARE(root->width(), 360);
    root->setProperty("maxHeight", 500);
    root->setProperty("maxWidth", 1120);
    QCOMPARE(root->width(), 360);
    QTRY_COMPARE(view->height(), 500);
    QVERIFY(scroller->property("interactive").toBool());
    QVERIFY(save->mapToScene(QPointF()).y() >= scroller->y() + scroller->height());
    QVERIFY(preview->height() < 204);
    root->setProperty("maxHeight", 740);
    QTRY_COMPARE(view->width(), 1120);
    QCOMPARE(input->property("text").toString(), QStringLiteral("Draft"));
    QVERIFY(input->hasActiveFocus());
    panel.setOutputBusy(true);
    QVERIFY(!save->isEnabled());
    panel.setOutputBusy(false);
    QVERIFY(save->isEnabled());
}

void tst_BeautifyPanelQml::testCustomizeNearScreenBottomStaysOnScreen()
{
    // Anchored at the bottom of the screen, opening Customize grows the panel;
    // it moves up and keeps the edge margin.
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect available = screen->availableGeometry();
    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel, BeautifySettings{},
                           QRect(available.left() + 50, available.bottom() - 120, 200, 100));
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QQuickItem* root = view->rootObject();
    const qreal collapsed = root->height();

    root->setProperty("customizeExpanded", true);
    QTRY_VERIFY(root->property("wide").toBool() ? root->height() == collapsed : root->height() >= collapsed);
    QTRY_COMPARE(qreal(view->height()), root->height());
    QTRY_COMPARE(view->geometry().bottom(), available.bottom() - kScreenEdgeMargin);
    QVERIFY(view->geometry().top() >= available.top() + kScreenEdgeMargin);

    // Leave room above the panel so top-edge fallback cannot hide an off-by-one
    // in keepOnScreen(), even when the expanded panel fills a short screen.
    const int reducedHeight = qMin(view->height() - 1, available.height() / 2);
    view->setY(available.bottom() - kScreenEdgeMargin);
    root->setProperty("maxHeight", reducedHeight);
    QTRY_COMPARE(view->height(), reducedHeight);
    QTRY_COMPARE(view->geometry().bottom(), available.bottom() - kScreenEdgeMargin);
}

void tst_BeautifyPanelQml::testSaveStyleByName()
{
    QTest::failOnWarning(QRegularExpression(".*Binding loop detected for property .height.*"));
    // #227: "Save style…" asks for a name inline; Esc cancels the name without
    // closing the panel; Return saves; the saved card can be deleted by key.
    clearSavedStyles();
    auto cleanup = qScopeGuard([] { clearSavedStyles(); });

    SnapTray::QmlBeautifyPanel panel;
    BeautifySettings look;
    look.padding = 101; // no built-in style: "Custom"
    auto* view = openPanel(panel, look);
    QVERIFY(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    view->requestActivate();
    QQuickItem* root = view->rootObject();
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    QVERIFY(backend);

    auto* saveButton = findItem(root, QStringLiteral("beautifySaveStyleButton"));
    QVERIFY(saveButton && saveButton->isVisible());
    QVERIFY(QMetaObject::invokeMethod(root, "startNamingStyle"));
    QVERIFY(root->property("namingStyle").toBool());
    auto* input = findItem(root, QStringLiteral("beautifyStyleNameInput"));
    QVERIFY(input);
    QCOMPARE(input->property("text").toString(), QStringLiteral("My style 1"));
    QTRY_VERIFY(input->hasActiveFocus());

    QTest::keyClick(view, Qt::Key_Escape);
    QVERIFY(!root->property("namingStyle").toBool());
    QVERIFY(panel.isVisible()); // Esc cancelled the name, not the panel
    QCOMPARE(backend->customStyleModel().size(), 0);

    QVERIFY(QMetaObject::invokeMethod(root, "startNamingStyle"));
    QTRY_VERIFY(input->hasActiveFocus());
    input->setProperty("text", QStringLiteral("Release notes"));
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(!root->property("namingStyle").toBool());
    QCOMPARE(backend->customStyleModel().size(), 1);
    QCOMPARE(backend->currentCustomStyle(), 0);
    QVERIFY(!saveButton->isVisible()); // already a saved style

    QQuickItem* card = nullptr;
    QTRY_VERIFY((card = findItem(root, QStringLiteral("beautifySavedStyle0"))) != nullptr);
    QVERIFY(card->property("chosen").toBool());

    // Rename: F2 on the focused card opens the name field with its name.
    backend->setPadding(150);
    QVERIFY(backend->saveCustomStyle(QStringLiteral("Slides")));
    // A new model rebuilds the cards.
    QTRY_VERIFY(findItem(root, QStringLiteral("beautifySavedStyle1")) != nullptr);
    card = findItem(root, QStringLiteral("beautifySavedStyle0"));
    QVERIFY(card);
    card->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_F2);
    QVERIFY(root->property("namingStyle").toBool());
    QCOMPARE(root->property("renamingIndex").toInt(), 0);
    QCOMPARE(input->property("text").toString(), QStringLiteral("Release notes"));
    auto* save = findItem(root, QStringLiteral("beautifyStyleNameSave"));
    auto* taken = findItem(root, QStringLiteral("beautifyStyleNameTaken"));
    QVERIFY(save && taken);
    // Another style's name: refused, with a message, and Return keeps the field open.
    input->setProperty("text", QStringLiteral("slides"));
    QTRY_VERIFY(taken->isVisible());
    QVERIFY(!save->isEnabled());
    QTRY_VERIFY(input->hasActiveFocus());
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(root->property("namingStyle").toBool());
    QCOMPARE(backend->customStyleModel().at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("Release notes"));
    // Esc cancels the rename only.
    QTest::keyClick(view, Qt::Key_Escape);
    QVERIFY(!root->property("namingStyle").toBool());
    QVERIFY(panel.isVisible());
    // The pencil button opens it too; Return renames.
    auto* pencil = findItem(card, QStringLiteral("beautifyStyleRename"));
    QVERIFY(pencil);
    QAccessibleInterface* pencilIface = QAccessible::queryAccessibleInterface(pencil);
    QVERIFY(pencilIface && pencilIface->actionInterface());
    pencilIface->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QVERIFY(root->property("namingStyle").toBool());
    QTRY_VERIFY(input->hasActiveFocus());
    input->setProperty("text", QStringLiteral("Changelog"));
    QVERIFY(!taken->isVisible());
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(!root->property("namingStyle").toBool());
    QCOMPARE(backend->customStyleModel().at(0).toMap().value(QStringLiteral("name")).toString(),
             QStringLiteral("Changelog"));
    // Focus returns to the renamed card.
    QTRY_VERIFY(findItem(root, QStringLiteral("beautifySavedStyle0"))
                && findItem(root, QStringLiteral("beautifySavedStyle0"))->hasActiveFocus());
    backend->deleteCustomStyle(1);

    QTRY_VERIFY(findItem(root, QStringLiteral("beautifySavedStyle1")) == nullptr);
    card = findItem(root, QStringLiteral("beautifySavedStyle0"));
    QVERIFY(card);
    card->forceActiveFocus();
    QTest::keyClick(view, Qt::Key_Delete);
    QCOMPARE(backend->customStyleModel().size(), 0);

    QTest::keyClick(view, Qt::Key_Escape); // now Esc closes the panel again
    QTRY_VERIFY(!panel.isVisible());
}

void tst_BeautifyPanelQml::testRenameFollowsTheStyleWhenAnotherIsDeleted()
{
    // Renaming B while A is deleted must still rename B, not the style that
    // moved into B's place; deleting B itself ends the rename.
    clearSavedStyles();
    auto cleanup = qScopeGuard([] { clearSavedStyles(); });

    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();
    auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
    QVERIFY(backend);
    for (const QString& name : {QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C")}) {
        QVERIFY(backend->saveCustomStyle(name));
    }
    auto* input = findItem(root, QStringLiteral("beautifyStyleNameInput"));
    QVERIFY(input);

    QVERIFY(QMetaObject::invokeMethod(root, "startRenamingStyle", Q_ARG(QVariant, 1)));
    QCOMPARE(root->property("renamingIndex").toInt(), 1);
    backend->deleteCustomStyle(0);
    QCOMPARE(root->property("renamingIndex").toInt(), 0);
    input->setProperty("text", QStringLiteral("B2"));
    QVariant ok;
    QVERIFY(QMetaObject::invokeMethod(root, "finishNamingStyle", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, true)));
    QVERIFY(ok.toBool());
    auto stored = BeautifySettingsManager::instance().loadFrameStyles();
    QCOMPARE(stored.size(), 2);
    QCOMPARE(stored.at(0).name, QStringLiteral("B2"));
    QCOMPARE(stored.at(1).name, QStringLiteral("C"));

    QVERIFY(QMetaObject::invokeMethod(root, "startRenamingStyle", Q_ARG(QVariant, 1)));
    QVERIFY(root->property("namingStyle").toBool());
    backend->deleteCustomStyle(1);
    QVERIFY(!root->property("namingStyle").toBool());
    QCOMPARE(root->property("renamingIndex").toInt(), -1);
}

void tst_BeautifyPanelQml::testSaveExplainsAFullList()
{
    QTest::failOnWarning(QRegularExpression(".*Binding loop detected for property .height.*"));
    // The shared list can fill up from another panel or the recording editor
    // while a name is typed here: Save is refused with the reason shown.
    clearSavedStyles();
    auto cleanup = qScopeGuard([] { clearSavedStyles(); });

    SnapTray::QmlBeautifyPanel panel;
    auto* view = openPanel(panel);
    QVERIFY(view);
    QQuickItem* root = view->rootObject();
    auto* input = findItem(root, QStringLiteral("beautifyStyleNameInput"));
    auto* save = findItem(root, QStringLiteral("beautifyStyleNameSave"));
    auto* full = findItem(root, QStringLiteral("beautifyStyleNameFull"));
    QVERIFY(input && save && full);

    QVERIFY(QMetaObject::invokeMethod(root, "startNamingStyle"));
    QVERIFY(root->property("namingStyle").toBool());
    QVERIFY(!full->isVisible());
    auto& library = SnapTray::FrameStyleLibrary::instance();
    for (int i = 0; i < BeautifySettingsManager::kMaxCustomStyles; ++i) {
        QVERIFY(library.save(QStringLiteral("Elsewhere %1").arg(i), SnapTray::FrameStyle()));
    }
    input->setProperty("text", QStringLiteral("Mine"));
    QTRY_VERIFY(full->isVisible());
    QVERIFY(!save->isEnabled());
    QVariant ok;
    QVERIFY(QMetaObject::invokeMethod(root, "finishNamingStyle", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, true)));
    QVERIFY(!ok.toBool());
    QVERIFY(root->property("namingStyle").toBool()); // still open, with the reason
    QCOMPARE(library.count(), BeautifySettingsManager::kMaxCustomStyles);

    // A saved name updates that style, which still fits.
    input->setProperty("text", QStringLiteral("elsewhere 3"));
    QTRY_VERIFY(!full->isVisible());
    QVERIFY(save->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(root, "finishNamingStyle", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, true)));
    QVERIFY(!ok.toBool());
    QTRY_VERIFY(root->property("confirming").toBool());
    const auto before = library.revision();
    QTest::keyClick(view, Qt::Key_Escape);
    QCOMPARE(library.revision(), before);
    QVERIFY(root->property("namingStyle").toBool());
    QVERIFY(QMetaObject::invokeMethod(root, "finishNamingStyle", Q_ARG(QVariant, true)));
    QVERIFY(QMetaObject::invokeMethod(root, "applyUpdate"));
    QCOMPARE(library.revision(), before + 1);
    QCOMPARE(library.count(), BeautifySettingsManager::kMaxCustomStyles);
    QVERIFY(!root->property("namingStyle").toBool());
}

QTEST_MAIN(tst_BeautifyPanelQml)
#include "tst_BeautifyPanelQml.moc"
