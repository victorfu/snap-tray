#pragma once

#include <QAccessible>
#include <QQuickItem>
#include <QQuickView>
#include <QtTest>
#include "InlineTextEditor.h"
#include "qml/PinToolOptionsViewModel.h"
#include "qml/QmlFloatingSubToolbar.h"
#include "qml/ToolbarViewModelBase.h"
#include "tools/ToolId.h"

inline QQuickItem* findPaletteSwatch(QQuickItem* root, int index)
{
    const auto name = QStringLiteral("colorSwatch_%1").arg(index);
    QList<QQuickItem*> pending{root};
    while (!pending.isEmpty()) {
        auto* item = pending.takeLast();
        if (item->objectName() == name) return item;
        pending.append(item->childItems());
    }
    return nullptr;
}

// Send every key to the widget that actually owns keyboard focus.
inline void verifyToolbarHostKeys(QWidget& host, SnapTray::QmlFloatingSubToolbar& sub,
                                  ToolbarViewModelBase* toolbar, InlineTextEditor* editor,
                                  Qt::Key activate)
{
    sub.showForTool(static_cast<int>(ToolId::Pencil));
    QVERIFY(sub.isVisible());
    auto* view = qobject_cast<QQuickView*>(sub.window());
    QVERIFY(view && view->rootObject());
    auto* root = view->rootObject();
    constexpr int narrowWidth = 120;
    QVERIFY(root->setProperty("maximumWidth", narrowWidth));
    QTest::keyClick(&host, Qt::Key_Tab);
    const auto current = [&] { return root->property("keyboardOption").value<QQuickItem*>(); };
    QVERIFY(current());
    QCOMPARE(current(), findPaletteSwatch(root, 0));
    QTest::keyClick(&host, Qt::Key_End); // Pencil ends with the line style menu.
    QVERIFY(current());
    auto* menu = QAccessible::queryAccessibleInterface(current());
    QVERIFY(menu && menu->role() == QAccessible::ButtonMenu);
    QTest::keyClick(&host, Qt::Key_Left);
    QVERIFY(current());
    QCOMPARE(current()->objectName(), QStringLiteral("colorPickButton"));
    QTest::keyClick(&host, Qt::Key_Left);
    const auto palette = sub.viewModel()->colorPalette();
    const int last = palette.size() - 1;
    auto* swatch = findPaletteSwatch(root, last);
    QCOMPARE(current(), swatch);
    QVERIFY(swatch);
    QTRY_VERIFY(swatch->mapToScene(QPointF(swatch->width(), 0)).x() <= narrowWidth);
    QVERIFY(swatch->mapToScene(QPointF()).x() >= 0);
    QTest::keyClick(&host, activate);
    QCOMPARE(sub.viewModel()->currentColor(), palette.last().value<QColor>());

    QVERIFY(toolbar && editor);
    QSignalSpy opened(toolbar, &ToolbarViewModelBase::suggestionsRequested);
    toolbar->setSuggestedTools({static_cast<int>(ToolId::QRCode)});
    QTest::keyClick(&host, Qt::Key_F10, Qt::ShiftModifier);
    QCOMPARE(opened.size(), 1);
    toolbar->setSuggestedTools({static_cast<int>(ToolId::QRCode)});
    editor->startEditing(QPoint(30, 30), host.rect());
    QVERIFY(editor->isEditing());
    QTest::keyClick(&host, Qt::Key_F10, Qt::ShiftModifier);
    QCOMPARE(opened.size(), 1);
}
