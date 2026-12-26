#include <QtTest/QtTest>

#include <QAccessible>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QWindow>

#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingSubToolbar.h"

namespace {

QRect testToolbarRect()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        return {};
    }

    const QRect available = screen->availableGeometry().isValid()
        ? screen->availableGeometry()
        : screen->geometry();
    return QRect(available.topLeft() + QPoint(80, 80), QSize(260, 36));
}

const QString kMosaicWidthPresetRow = QStringLiteral("mosaicWidthPresetRow");
const QString kMarkerTextSnapToggle = QStringLiteral("markerTextSnapToggle");
const QString kColorPickButton = QStringLiteral("colorPickButton");

} // namespace

// The sub-toolbar draws hover tooltips for its controls (the eyedropper #305,
// and the marker's Snap to text toggle #304) in one separate
// input-transparent window.
class TestQmlFloatingSubToolbarTooltip : public QObject
{
    Q_OBJECT

private slots:
    void testArrowBindingToggle() {
        PinToolOptionsViewModel viewModel;
        viewModel.setArrowBindingEnabled(false);
        SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
        subToolbar.showForTool(static_cast<int>(ToolId::Arrow));
        QTRY_VERIFY(subToolbar.isVisible());
        auto* toggle = subToolbar.m_rootItem->findChild<QQuickItem*>(QStringLiteral("arrowBindingToggle"));
        QVERIFY(toggle);
        QVERIFY(toggle->isVisible());
        QVERIFY(toggle->width() > 0);
        QVERIFY(!toggle->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QVERIFY(viewModel.arrowBindingEnabled());
        QTRY_VERIFY(toggle->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QVERIFY(!viewModel.arrowBindingEnabled());
        subToolbar.showForTool(static_cast<int>(ToolId::Shape));
        QTRY_VERIFY(!toggle->isVisible());
        subToolbar.close();
    }
    void initTestCase();
    void testControlTooltipLifecycle();
    void keyboardTogglesKeepFocus();
    void hoverDelayAndEdgePlacement();
    void testMarkerTextSnapTooltip();
    void testEyedropperTooltipLifecycle();
    void testControlsShareOneTooltip();

private:
    static bool tooltipVisible(SnapTray::QmlFloatingSubToolbar& subToolbar);
    static QString tooltipText(SnapTray::QmlFloatingSubToolbar& subToolbar);
};

bool TestQmlFloatingSubToolbarTooltip::tooltipVisible(SnapTray::QmlFloatingSubToolbar& subToolbar)
{
    return subToolbar.m_tooltip.window() && subToolbar.m_tooltip.window()->isVisible();
}

QString TestQmlFloatingSubToolbarTooltip::tooltipText(SnapTray::QmlFloatingSubToolbar& subToolbar)
{
    auto* view = qobject_cast<QQuickView*>(subToolbar.m_tooltip.window());
    return view && view->rootObject()
        ? view->rootObject()->property("tooltipText").toString()
        : QString();
}

void TestQmlFloatingSubToolbarTooltip::initTestCase()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("Sub-toolbar tooltip tests require a screen");
    }
}

void TestQmlFloatingSubToolbarTooltip::hoverDelayAndEdgePlacement()
{
    using namespace SnapTray;
    const QRect bounds = QGuiApplication::primaryScreen()->availableGeometry();
    QWindow owner;
    owner.setFlags(Qt::Tool | Qt::FramelessWindowHint);
    owner.setGeometry(testToolbarRect());
    owner.show();
    QVERIFY(QTest::qWaitForWindowExposed(&owner));
    ToolbarTooltipController tip;
    const QRect topLeft(bounds.topLeft(), QSize(24, 24));
    const QRect bottomRight(bounds.bottomRight() - QPoint(23, 23), topLeft.size());
    tip.showOnHover("First", topLeft, &owner, TooltipPlacement::Above);
    QCoreApplication::processEvents();
    QVERIFY(!tip.window());
    tip.hide();
    tip.showOnHover("Second", topLeft, &owner, TooltipPlacement::Above);
    QTRY_VERIFY(tip.window() && tip.window()->isVisible());
    auto* view = qobject_cast<QQuickView*>(tip.window());
    QVERIFY(view && view->rootObject());
    QCOMPARE(view->rootObject()->property("tooltipText").toString(), QStringLiteral("Second"));
    QTRY_VERIFY(bounds.contains(view->geometry()));
    QVERIFY(view->y() > topLeft.bottom());
    const int shortHeight = view->height();
    tip.showOnHover(QString(600, 'W'), bottomRight, &owner, TooltipPlacement::Below);
    QTRY_VERIFY(view->height() > shortHeight);
    QVERIFY(view->geometry().bottom() < bottomRight.top());
    QVERIFY(bounds.contains(view->geometry()));
    tip.close();
    QVERIFY(!tip.window());
}

void TestQmlFloatingSubToolbarTooltip::keyboardTogglesKeepFocus()
{
    PinToolOptionsViewModel vm;
    SnapTray::QmlFloatingSubToolbar strip(&vm);
    strip.showForTool(int(ToolId::Text));
    QTRY_VERIFY(strip.isVisible());
    auto press = [&](int key, bool repeat = false) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier, {}, repeat);
        return strip.handleNavigationKey(&event);
    };
    QVERIFY(strip.enterKeyboardFocus(false));
    const auto focused = [&] { return strip.m_rootItem->property("keyboardOption").value<QQuickItem*>(); };
    const auto name = [&] {
        auto* iface = focused() ? QAccessible::queryAccessibleInterface(focused()) : nullptr;
        return iface ? iface->text(QAccessible::Name) : QString();
    };
    for (int i = 0; i < 16 && name() != "Bold"; ++i)
        QVERIFY(press(Qt::Key_Right));
    QCOMPARE(name(), QStringLiteral("Bold"));
    const bool initial = vm.isBold();
    QVERIFY(press(Qt::Key_Space));
    QCOMPARE(vm.isBold(), !initial);
    QCoreApplication::processEvents();
    QCOMPARE(name(), QStringLiteral("Bold"));
    QVERIFY(press(Qt::Key_Space, true));
    QCOMPARE(vm.isBold(), !initial);
    QVERIFY(press(Qt::Key_Return));
    QCOMPARE(vm.isBold(), initial);

    strip.showForTool(int(ToolId::Mosaic));
    QVERIFY(!strip.hasKeyboardFocus());
    QVERIFY(strip.enterKeyboardFocus(false));
    QVERIFY(press(Qt::Key_End));
    QVERIFY(press(Qt::Key_Space));
    QCOMPARE(vm.currentWidth(), 30);
    QVERIFY(press(Qt::Key_Escape));
    QVERIFY(!strip.hasKeyboardFocus());
}

void TestQmlFloatingSubToolbarTooltip::testControlTooltipLifecycle()
{
    PinToolOptionsViewModel viewModel;
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
    const QRect toolbarRect = testToolbarRect();
    QVERIFY(toolbarRect.isValid());

    subToolbar.showForTool(static_cast<int>(ToolId::Mosaic));
    QTRY_VERIFY(subToolbar.isVisible());
    subToolbar.positionBelow(toolbarRect);

    const QString text = QStringLiteral("Control tooltip");
    QVERIFY(subToolbar.controlGlobalRect(kMosaicWidthPresetRow).isValid());
    subToolbar.onControlTooltipRequested(kMosaicWidthPresetRow, text);

    QCOMPARE(subToolbar.m_tooltipControl ? subToolbar.m_tooltipControl->objectName() : QString(),
             kMosaicWidthPresetRow);
    QTRY_VERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), text);
    QVERIFY(subToolbar.m_tooltip.window()->flags().testFlag(Qt::WindowTransparentForInput));
    QVERIFY(subToolbar.m_tooltip.window()->flags().testFlag(Qt::WindowDoesNotAcceptFocus));

    subToolbar.positionBelow(toolbarRect.translated(10, 10));
    QVERIFY(subToolbar.m_tooltipControl);

    // Switching tools hides the control under a still pointer: the tooltip goes too.
    viewModel.showLaserPointerOptions();
    QVERIFY(!subToolbar.m_tooltipControl);
    QVERIFY(!subToolbar.m_tooltip.window()->isVisible());

    subToolbar.showForTool(static_cast<int>(ToolId::Mosaic));
    subToolbar.positionBelow(toolbarRect);
    subToolbar.onControlTooltipRequested(kMosaicWidthPresetRow, text);
    QVERIFY(subToolbar.m_tooltipControl);

    subToolbar.onControlTooltipDismissed(kMosaicWidthPresetRow);
    QVERIFY(!subToolbar.m_tooltipControl);

    // A hidden control cannot ask for a tooltip.
    subToolbar.showForTool(static_cast<int>(ToolId::Pencil));
    subToolbar.onControlTooltipRequested(kMosaicWidthPresetRow, text);
    QVERIFY(!subToolbar.m_tooltipControl);

    subToolbar.close();
}

void TestQmlFloatingSubToolbarTooltip::testMarkerTextSnapTooltip()
{
    PinToolOptionsViewModel viewModel;
    viewModel.setMarkerTextSnapAvailable(true);
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
    const QRect toolbarRect = testToolbarRect();
    QVERIFY(toolbarRect.isValid());

    subToolbar.showForTool(static_cast<int>(ToolId::Marker));
    QTRY_VERIFY(subToolbar.isVisible());
    subToolbar.positionBelow(toolbarRect);

    // The toggle is a fixed 24x24 icon button whatever the locale.
    const QRect toggleRect = subToolbar.controlGlobalRect(kMarkerTextSnapToggle);
    QVERIFY(toggleRect.isValid());
    QCOMPARE(toggleRect.size(), QSize(24, 24));

    // The QML control sends its own text, so hover the real signal path.
    QQuickItem* toggle = subToolbar.m_rootItem->findChild<QQuickItem*>(kMarkerTextSnapToggle);
    QVERIFY(toggle);
    const QString text = toggle->property("tooltipText").toString();
    QCOMPARE(text, QStringLiteral("Snap to text: marker strokes align to detected text lines"));
    QVERIFY(QMetaObject::invokeMethod(subToolbar.m_rootItem, "controlTooltipRequested",
                                      Q_ARG(QString, kMarkerTextSnapToggle),
                                      Q_ARG(QString, text)));

    QCOMPARE(subToolbar.m_tooltipControl.data(), toggle);
    QTRY_VERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), text);

    // Toggling keeps the tooltip; only the preference changes.
    QVERIFY(!viewModel.markerTextSnapEnabled());
    QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
    QVERIFY(viewModel.markerTextSnapEnabled());
    QVERIFY(subToolbar.m_tooltipControl);

    // Dismissing another control leaves this tooltip alone.
    subToolbar.onControlTooltipDismissed(kColorPickButton);
    QVERIFY(subToolbar.m_tooltipControl);

    // Leaving Marker hides the toggle under a still pointer: the tooltip goes too.
    viewModel.showForTool(static_cast<int>(ToolId::Pencil));
    QVERIFY(!toggle->isVisible());
    QVERIFY(!subToolbar.m_tooltipControl);
    QVERIFY(!subToolbar.m_tooltip.window()->isVisible());

    subToolbar.close();
}

// #305: hovering the eyedropper names it and its shortcut through the same
// tooltip, anchored on the eyedropper itself.
void TestQmlFloatingSubToolbarTooltip::testEyedropperTooltipLifecycle()
{
    PinToolOptionsViewModel viewModel;
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
    const QRect toolbarRect = testToolbarRect();
    QVERIFY(toolbarRect.isValid());

    subToolbar.showForTool(static_cast<int>(ToolId::Pencil));
    QTRY_VERIFY(subToolbar.isVisible());
    subToolbar.positionBelow(toolbarRect);

    auto* pick = subToolbar.m_rootItem->findChild<QQuickItem*>(kColorPickButton);
    QVERIFY(pick);
    const auto pickCenterX = [pick]() {
        return qRound(pick->mapToGlobal(QPointF(pick->width() / 2.0, 0.0)).x());
    };
    const auto tooltipOverPick = [&]() {
        return tooltipVisible(subToolbar)
            && qAbs(subToolbar.m_tooltip.window()->geometry().center().x() - pickCenterX()) <= 2;
    };
    const QString text = QStringLiteral("Pick color from screen (I)");
    const auto requestTooltip = [&]() {
        // Emitting the strip's QML signal also proves the sub-toolbar listens to it.
        return QMetaObject::invokeMethod(subToolbar.m_rootItem, "controlTooltipRequested",
                                         Q_ARG(QString, kColorPickButton),
                                         Q_ARG(QString, text));
    };

    QVERIFY(requestTooltip());
    QTRY_VERIFY(tooltipOverPick());
    QCOMPARE(tooltipText(subToolbar), text);

    // Moving the strip carries the tooltip along with the eyedropper.
    subToolbar.positionBelow(toolbarRect.translated(40, 10));
    QTRY_VERIFY(tooltipOverPick());

    QVERIFY(QMetaObject::invokeMethod(subToolbar.m_rootItem, "controlTooltipDismissed",
                                      Q_ARG(QString, kColorPickButton)));
    QTRY_VERIFY(!tooltipVisible(subToolbar));
    // A later move must not bring a dismissed tooltip back.
    subToolbar.positionBelow(toolbarRect);
    QTest::qWait(50);
    QVERIFY(!tooltipVisible(subToolbar));

    // Switching to a tool without colors hides it, and a move keeps it hidden.
    QVERIFY(requestTooltip());
    QTRY_VERIFY(tooltipOverPick());
    subToolbar.showForTool(static_cast<int>(ToolId::Mosaic));
    QTRY_VERIFY(!tooltipVisible(subToolbar));
    subToolbar.positionBelow(toolbarRect);
    QTest::qWait(50);
    QVERIFY(!tooltipVisible(subToolbar));

    // Hiding the strip hides the tooltip.
    subToolbar.showForTool(static_cast<int>(ToolId::Pencil));
    subToolbar.positionBelow(toolbarRect);
    QVERIFY(requestTooltip());
    QTRY_VERIFY(tooltipOverPick());
    subToolbar.hide();
    QTRY_VERIFY(!tooltipVisible(subToolbar));

    subToolbar.close();
}

// Controls share one tooltip (#305): whichever asks last owns it, a hidden
// control cannot take it, and withdrawing one never closes another's.
void TestQmlFloatingSubToolbarTooltip::testControlsShareOneTooltip()
{
    PinToolOptionsViewModel viewModel;
    viewModel.setMarkerTextSnapAvailable(true);
    SnapTray::QmlFloatingSubToolbar subToolbar(&viewModel);
    const QRect toolbarRect = testToolbarRect();
    QVERIFY(toolbarRect.isValid());

    // Marker shows both the eyedropper and the Snap to text toggle.
    subToolbar.showForTool(static_cast<int>(ToolId::Marker));
    QTRY_VERIFY(subToolbar.isVisible());
    subToolbar.positionBelow(toolbarRect);

    const QString pickText = QStringLiteral("Pick color from screen (I)");
    subToolbar.onControlTooltipRequested(kColorPickButton, pickText);
    QTRY_VERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), pickText);

    // Marker has no Mosaic presets: a request for the hidden row leaves the tooltip up.
    subToolbar.onControlTooltipRequested(kMosaicWidthPresetRow, QStringLiteral("Presets"));
    QCOMPARE(subToolbar.m_tooltipControl->objectName(), kColorPickButton);
    QVERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), pickText);

    // Another visible control takes over without hiding the tooltip...
    const QString snapText = QStringLiteral("Control tooltip");
    subToolbar.onControlTooltipRequested(kMarkerTextSnapToggle, snapText);
    QCOMPARE(subToolbar.m_tooltipControl->objectName(), kMarkerTextSnapToggle);
    QVERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), snapText);
    // ...and the eyedropper's hover exit leaves it alone.
    subToolbar.onControlTooltipDismissed(kColorPickButton);
    QVERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), snapText);

    // The eyedropper takes over again, and a late dismissal of the toggle leaves it up.
    subToolbar.onControlTooltipRequested(kColorPickButton, pickText);
    QCOMPARE(tooltipText(subToolbar), pickText);
    subToolbar.onControlTooltipDismissed(kMarkerTextSnapToggle);
    QCOMPARE(subToolbar.m_tooltipControl->objectName(), kColorPickButton);
    QVERIFY(tooltipVisible(subToolbar));
    QCOMPARE(tooltipText(subToolbar), pickText);

    subToolbar.close();
}

QTEST_MAIN(TestQmlFloatingSubToolbarTooltip)
#include "tst_FloatingSubToolbarTooltip.moc"
