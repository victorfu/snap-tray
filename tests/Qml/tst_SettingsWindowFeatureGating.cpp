#include <QtTest/QtTest>

#include "qml/QmlOverlayManager.h"
#include "qml/SettingsBackend.h"
#include "WatermarkRenderer.h"
#include "tools/ToolRegistry.h"
#include "qml/PinToolbarViewModel.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/SvgIconItem.h"
#include "qml/ScreenPickerViewModel.h"
#include "settings/Settings.h"
#include "settings/RecordingSettingsManager.h"
#include "settings/PinWindowSettingsManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "settings/DeviceSyncSettingsManager.h"
#include "sync/DeviceSyncController.h"
#include <QPainter>
#include <QJSValue>
#include <QInputMethodEvent>
#include <QQmlExpression>
#include <QQuickView>

#include <QAccessible>
#include <QHash>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QScopeGuard>
#include <QScreen>
#include <QStyleHints>
#include <QtQml/qqmlextensionplugin.h>

#include <memory>
#include <optional>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

struct SettingSnapshot
{
    bool existed = false;
    QVariant value;
};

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

// Creates a settings page without a window. Errors go to the log.
std::unique_ptr<QObject> createPage(QQmlEngine& engine, SnapTray::SettingsBackend& backend, const QString& name)
{
    engine.rootContext()->setContextProperty(QStringLiteral("settingsBackend"), &backend);
    QQmlComponent component(&engine, QUrl(QStringLiteral("qrc:/SnapTrayQml/settings/%1.qml").arg(name)));
    std::unique_ptr<QObject> root(component.create());
    if (!root)
        qWarning().noquote() << component.errorString();
    return root;
}

// Shows a settings page and waits for the window. QQuickView logs QML errors.
bool showPage(QQuickView& view, SnapTray::SettingsBackend& backend, const QString& name, QSize size)
{
    view.rootContext()->setContextProperty(QStringLiteral("settingsBackend"), &backend);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/settings/%1.qml").arg(name)));
    if (view.status() != QQuickView::Ready)
        return false;
    view.resize(size);
    view.show();
    return QTest::qWaitForWindowExposed(&view);
}

// Whether the settings window opened the page; no value if the call itself failed.
std::optional<bool> selectPage(QObject* root, const QString& key)
{
    QVariant opened;
    if (!QMetaObject::invokeMethod(root, "selectPage", Q_RETURN_ARG(QVariant, opened), Q_ARG(QVariant, key)))
        return std::nullopt;
    return opened.toBool();
}

// On Windows the Hotkeys page may ask about the Print Screen shortcut in a
// modal box, which would block the test; answer "don't ask again" for it.
[[nodiscard]] auto suppressPrintScreenPrompt()
{
    const QString promptKey = QStringLiteral("hotkeys/ignorePrintScreenSnippingPrompt");
    const QVariant savedPrompt = SnapTray::getSettings().value(promptKey);
    {
        auto settings = SnapTray::getSettings();
        settings.setValue(promptKey, true);
        settings.sync();
    }
    return qScopeGuard([promptKey, savedPrompt] {
        auto settings = SnapTray::getSettings();
        if (savedPrompt.isValid())
            settings.setValue(promptKey, savedPrompt);
        else
            settings.remove(promptKey);
        settings.sync();
    });
}

} // namespace

class tst_SettingsWindowFeatureGating : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void cliOperationCompletionRestoresControls();
    void sidebarModelHidesUnsupportedPages();
    void sidebarGroupsPagesByTask();
    void taskPagesHoldTheFormerSettings_data();
    void taskPagesHoldTheFormerSettings();
    void libraryLimitStepperFollowsTheBackend();
    void settingsWindowFitsWorkArea()
    {
        SnapTray::SettingsBackend backend;
        std::unique_ptr<QQuickView> view(SnapTray::QmlOverlayManager::instance().createSettingsWindow());
        QVERIFY(showPage(*view, backend, "SettingsWindow", view->minimumSize()));
        const QRect available = view->screen()->availableGeometry();
        QTRY_VERIFY(available.contains(view->frameGeometry()));
        QVERIFY(selectPage(view->rootObject(), "pins").value_or(false));
        auto* loader = view->rootObject()->findChild<QObject*>("settingsPageLoader_pins");
        QVERIFY(loader);
        QQuickItem* page = nullptr;
        QTRY_VERIFY((page = loader->property("item").value<QQuickItem*>()));
        auto* button = findItem(page, "customizeToolbar");
        QVERIFY(button);
        QTRY_VERIFY(page->height() > 0);
        page->setProperty("contentY", qMax(0.0, page->property("contentHeight").toReal() - page->height()));
        const QRectF bounds = button->mapRectToScene(button->boundingRect());
        QVERIFY(button->isVisible());
        QVERIFY(view->contentItem()->boundingRect().contains(bounds));
        QVERIFY(available.contains(bounds.translated(view->position()).toAlignedRect()));

        auto* editor = page->findChild<QObject*>("toolbarEditor");
        QVERIFY(editor);
        constexpr int edgeInset = 2;
        const QPoint nearBottom(qRound(bounds.center().x()), qRound(bounds.bottom()) - edgeInset);
        QTest::mouseClick(view.get(), Qt::LeftButton, {}, nearBottom);
        QTRY_VERIFY(editor->property("opened").toBool());
        QTest::keyClick(view.get(), Qt::Key_Escape);
        QTRY_VERIFY(!editor->property("visible").toBool());
    }
    void toolbarSettings_data()
    {
        QTest::addColumn<bool>("pin");
        QTest::newRow("capture") << false;
        QTest::newRow("pin") << true;
    }
    void toolbarSettings()
    {
        QFETCH(bool, pin);
        SnapTray::SettingsBackend backend;
        auto reset = qScopeGuard([&] { backend.resetToolbar(pin); });
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("settingsBackend", &backend);
        QQmlComponent component(&engine, QUrl(pin ? "qrc:/SnapTrayQml/settings/PinWindowSettings.qml"
                                                  : "qrc:/SnapTrayQml/settings/CaptureSettings.qml"));
        QQuickWindow window;
        window.resize(860, 560);
        QScopedPointer<QObject> page(component.create());
        QVERIFY2(page, qPrintable(component.errorString()));
        auto* root = qobject_cast<QQuickItem*>(page.data());
        root->setParentItem(window.contentItem());
        root->setSize(window.size());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* button = findItem(root, "customizeToolbar");
        QVERIFY(button);
        auto* editor = root->findChild<QObject*>("toolbarEditor");
        QVERIFY(editor);
        QVERIFY(!editor->property("visible").toBool());
        // Capture can scroll at the minimum window size. Open through the
        // actual mouse and keyboard handlers, including consecutive reopens.
        root->setProperty("contentY", qMax(0.0, root->property("contentHeight").toReal() - root->height()));
        const auto clickPos = button->mapToScene(button->boundingRect().center()).toPoint();
        QVERIFY(window.contentItem()->boundingRect().contains(clickPos));
        const auto verifyEditor = [&](bool keyboard) {
            QTRY_VERIFY(editor->property("opened").toBool());
            auto* close = window.activeFocusItem();
            QVERIFY(close);
            QCOMPARE(close->objectName(), QStringLiteral("toolbarEditorClose"));
            auto* ring = findItem(close, "toolbarEditorCloseFocus");
            QVERIFY(ring);
            QCOMPARE(ring->property("showFocus").toBool(), keyboard);
            QTRY_COMPARE(ring->isVisible(), keyboard);
        };
        const auto dismissEditor = [&] {
            QTest::keyClick(&window, Qt::Key_Escape);
            QTRY_VERIFY(!editor->property("visible").toBool());
            QVERIFY(button->hasActiveFocus());
        };
        QTest::mouseClick(&window, Qt::LeftButton, {}, clickPos);
        verifyEditor(false);
        dismissEditor();
        for (auto key : {Qt::Key_Space, Qt::Key_Return}) {
            QTest::keyClick(&window, key);
            verifyEditor(true);
            dismissEditor();
        }
        QTest::mouseClick(&window, Qt::LeftButton, {}, clickPos);
        verifyEditor(false);
        auto* content = editor->property("contentItem").value<QQuickItem*>();
        QVERIFY(content);
        auto* fixed = findItem(content, "toolbarFixed");
        QVERIFY(fixed);
        const auto type = pin ? ToolbarType::PinWindow : ToolbarType::RegionSelector;
        const auto& registry = ToolRegistry::instance();
        const auto all = registry.getToolsForToolbar(type, true);
        QSet<QString> keys;
        for (auto id : all) {
            const auto key = registry.visibilityKey(id);
            QVERIFY(!key.isEmpty() && !keys.contains(key));
            keys.insert(key);
            auto* box = findItem(content, "toolbarTool" + key);
            const bool locked = id == ToolId::Pin || id == ToolId::Copy || id == ToolId::Save
                || id == ToolId::Undo || id == ToolId::Redo;
            if (locked) {
                QVERIFY(!box);
                QVERIFY(fixed->property("text").toString().contains(key));
                backend.setToolVisible(pin, key, false);
            } else {
                QVERIFY2(box, qPrintable(key));
                QVERIFY(box->property("checked").toBool());
                QVERIFY(QMetaObject::invokeMethod(box, "click"));
                QVERIFY(!box->property("checked").toBool());
            }
            QCOMPARE(registry.getToolsForToolbar(type).contains(id), locked);
        }
        QVERIFY(registry.hiddenTools(type).contains("SendToDevice"));
        QVERIFY(registry.hiddenTools(pin ? ToolbarType::RegionSelector : ToolbarType::PinWindow).isEmpty());
        QCOMPARE(registry.getToolsForToolbar(type, true), all);
        QVERIFY(registry.getToolsForToolbar(ToolbarType::ScreenCanvas).contains(ToolId::Eraser));
        auto* summary = findItem(root, "toolbarCount");
        QVERIFY(summary);
        QCOMPARE(summary->property("text").toString(), pin ? "4 tools shown" : "5 tools shown");
        QVERIFY(QMetaObject::invokeMethod(findItem(content, "resetToolbar"), "clicked"));
        QVERIFY(registry.hiddenTools(type).isEmpty());
        QCOMPARE(registry.getToolsForToolbar(type), all);
        auto* eraser = findItem(content, "toolbarToolEraser");
        QVERIFY(eraser->property("checked").toBool());
        const auto tileCenter = eraser->mapToScene(eraser->boundingRect().center()).toPoint();
        QSignalSpy toggles(eraser, SIGNAL(toggled()));
        QTest::mousePress(&window, Qt::LeftButton, {}, tileCenter);
        QTest::mouseRelease(&window, Qt::LeftButton, {}, tileCenter + QPoint(eraser->width(), 0));
        QVERIFY(toggles.isEmpty());
        QTest::mouseClick(&window, Qt::LeftButton, {}, tileCenter);
        QCOMPARE(toggles.size(), 1);
        QVERIFY(!registry.getToolsForToolbar(type).contains(ToolId::Eraser));
        QTest::mouseClick(&window, Qt::LeftButton, {}, tileCenter);
        QCOMPARE(toggles.size(), 2);
        QVERIFY(registry.getToolsForToolbar(type).contains(ToolId::Eraser));
        eraser->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(&window, Qt::Key_Space);
        QVERIFY(!registry.getToolsForToolbar(type).contains(ToolId::Eraser));
        QVERIFY(!findItem(root, "toolbarPreviewIconEraser"));
        QVERIFY(!findItem(content, "toolbarPreviewIconEraser"));
        dismissEditor();
        QTest::keyClick(&window, Qt::Key_Space);
        verifyEditor(true);
        QVERIFY(!eraser->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(findItem(content, "finishToolbar"), "clicked"));
        QTRY_VERIFY(!editor->property("visible").toBool());
    }
    void settingsWindowOpensPagesByKey();
    void toolbarPreviewTracksRuntimeAvailability_data() { toolbarSettings_data(); }
    void toolbarPreviewTracksRuntimeAvailability()
    {
        QFETCH(bool, pin);
        QQmlEngine engine;
        SnapTray::SettingsBackend backend;
        engine.rootContext()->setContextProperty("settingsBackend", &backend);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import SnapTrayQml
            Flickable {
                id: page
                width: 640
                height: 560
                property bool pinPage: true
                property bool hasOcr: false
                property bool syncOn: false
                ToolbarSettings {
                    viewport: page
                    pin: page.pinPage
                    backend: QtObject {
                        readonly property bool ocrSupported: page.hasOcr
                        readonly property var deviceSync: ({ enabled: page.syncOn })
                        readonly property var hiddenPinTools: []
                        readonly property var hiddenCaptureTools: []
                        function toolbarTools(pin) { return settingsBackend.toolbarTools(pin) }
                    }
                }
            }
        )", QUrl("qrc:/SnapTrayQml/settings/PreviewTest.qml"));
        QScopedPointer<QObject> page(component.create());
        QVERIFY2(page, qPrintable(component.errorString()));
        page->setProperty("pinPage", pin);
        auto* root = qobject_cast<QQuickItem*>(page.data());
        auto* summary = findItem(root, "toolbarCount");
        QVERIFY(summary);
        const auto& registry = ToolRegistry::instance();
        const auto all = registry.getToolsForToolbar(pin ? ToolbarType::PinWindow : ToolbarType::RegionSelector, true);
        const auto count = [&] { return summary->property("text").toString().section(' ', 0, 0).toInt(); };
        const int textTools = int(all.contains(ToolId::OCR)) + int(all.contains(ToolId::LiveText));
        QCOMPARE(count(), all.size() - textTools - 1);
        page->setProperty("hasOcr", true);
        QCOMPARE(count(), all.size() - 1);
        page->setProperty("syncOn", true);
        QCOMPARE(count(), all.size());
        auto* send = findItem(root, "toolbarPreviewIconSendToDevice");
        auto* copy = findItem(root, "toolbarPreviewIconCopy");
        auto* undo = findItem(root, "toolbarPreviewIconUndo");
        QVERIFY(send && copy && undo);
        QCOMPARE(send->property("color"), copy->property("color"));
        for (int index = 0; index < all.size(); ++index) {
            const auto id = all.at(index);
            const auto key = registry.visibilityKey(id);
            auto* icon = findItem(root, "toolbarPreviewIcon" + key);
            auto* separator = findItem(root, "toolbarPreviewSeparator" + key);
            QVERIFY2(icon && separator, qPrintable(key));
            QCOMPARE(icon->parentItem()->property("index").toInt(), index);
            QCOMPARE(icon->property("source").toUrl(), QUrl(registry.iconSource(id)));
            const bool showSeparator = id == ToolId::Undo || id == ToolId::OCR
                || id == ToolId::SendToDevice || (pin && id == ToolId::Beautify);
            QCOMPARE(separator->isVisible(), showSeparator);
        }
        QVERIFY(send->property("color") != undo->property("color"));
        if (pin) {
            auto* done = findItem(root, "toolbarPreviewIconDone");
            QVERIFY(done);
            QCOMPARE(done->property("color"), copy->property("color"));
        }
    }
    void toolbarEditorClosesWhenPageChanges()
    {
        SnapTray::SettingsBackend backend;
        QQuickView view;
        QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(860, 560)));
        auto* root = view.rootObject();
        QVERIFY(QMetaObject::invokeMethod(root, "selectPage", Q_ARG(QVariant, "pins")));
        auto* editor = root->findChild<QObject*>("toolbarEditor");
        QVERIFY(editor && QMetaObject::invokeMethod(editor, "open"));
        QTRY_VERIFY(editor->property("opened").toBool());
        // QmlSettingsWindow::showPage can navigate while the popup is open.
        QVERIFY(QMetaObject::invokeMethod(root, "selectPage", Q_ARG(QVariant, "saving")));
        auto* saving = root->findChild<QQuickItem*>("settingsPageLoader_saving");
        QTRY_VERIFY(saving && saving->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!editor->property("visible").toBool(), 500);
    }
    void deviceSyncPageFollowsRegistration();
    void deviceSyncPairingFlow();
    void deviceSyncToolbarIcon();
    void sidebarArrowKeysCrossTheDivider();
    void sidebarPagesArePageTabsForScreenReaders();
    void settingsControlsHaveDistinctNames();
    void settingsButtonParticipatesInTabNavigation();
    void resetSettingRestoresManagerDefault();
    void resetButtonShowsOnlyWhenChanged();
    void searchFindsSettingsSectionsAndHotkeys();
    void searchFindsInputDeviceBeforeRecordingLoads();
    void searchResultRevealsTheRow();
    void savingPreviewAndCollapsedSearch_data();
    void savingPreviewAndCollapsedSearch();
    void pinSampleAndStepLimits();
    void searchRespectsCompositionAndFocus();
    void accessibleSearchKeepsSelectionInSync();
    void longLabelWordWidensTheLabelColumn();
    void populatedHotkeysFitPage();
    void filesPageShowsRememberLastFolderOnAllPlatforms();
    void recordingModeFollowsTheSetup();
    void recordingSegmentsFollowBackendAndFocus();
    void recordingRateFollowsExternalChanges();
    void customUpdateInterval();
    void recordingAudioFollowsTheSetup();

private:
    QHash<QString, SettingSnapshot> m_settingSnapshots;
};

void tst_SettingsWindowFeatureGating::initTestCase()
{
    auto settings = SnapTray::getSettings();
    const QStringList keys = {
        QStringLiteral("files/filenameTemplate"),
        QStringLiteral("files/useLastScreenshotSaveLocation"),
    };

    for (const QString& key : keys) {
        m_settingSnapshots.insert(key, {settings.contains(key), settings.value(key)});
    }
}

void tst_SettingsWindowFeatureGating::cleanupTestCase()
{
    auto settings = SnapTray::getSettings();
    for (auto it = m_settingSnapshots.cbegin(); it != m_settingSnapshots.cend(); ++it) {
        if (it.value().existed) {
            settings.setValue(it.key(), it.value().value);
        } else {
            settings.remove(it.key());
        }
    }
    settings.sync();
}

void tst_SettingsWindowFeatureGating::init()
{
    auto settings = SnapTray::getSettings();
    settings.remove(QStringLiteral("files/filenameTemplate"));
    settings.remove(QStringLiteral("files/useLastScreenshotSaveLocation"));
    settings.sync();
}

void tst_SettingsWindowFeatureGating::cleanup()
{
    init();
}

void tst_SettingsWindowFeatureGating::sidebarModelHidesUnsupportedPages()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsSidebar"));
    QVERIFY(root);

    const QVariant pages = root->property("pages");
    QVERIFY(pages.isValid());
    const QVariantList pageList = pages.toList();

    QStringList keys;
    for (const QVariant& item : pageList) {
        keys.append(item.toMap().value(QStringLiteral("key")).toString());
    }

    QCOMPARE(keys.contains(QStringLiteral("ocr")), backend.ocrSettingsVisible());
    QCOMPARE(keys.contains(QStringLiteral("recording")), backend.recordingSupported());
}

void tst_SettingsWindowFeatureGating::sidebarGroupsPagesByTask()
{
    // #227: task pages first, then Updates and About after a divider. The
    // former Advanced, Files and Watermark pages are gone.
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsSidebar"));
    QVERIFY(root);

    QStringList expected = {QStringLiteral("general"), QStringLiteral("capture"), QStringLiteral("pins")};
    if (backend.recordingSupported()) expected << QStringLiteral("recording");
    expected << QStringLiteral("saving");
    if (backend.ocrSettingsVisible()) expected << QStringLiteral("ocr");
    expected << QStringLiteral("hotkeys") << QStringLiteral("updates") << QStringLiteral("about");

    QStringList keys;
    QStringList labels;
    QList<int> groups;
    for (const QVariant& item : root->property("pages").toList()) {
        const QVariantMap page = item.toMap();
        keys << page.value(QStringLiteral("key")).toString();
        labels << page.value(QStringLiteral("label")).toString();
        groups << page.value(QStringLiteral("group")).toInt();
    }
    QCOMPARE(keys, expected);
    for (int i = 0; i < keys.size(); ++i) {
        const bool appGroup = keys.at(i) == QStringLiteral("updates") || keys.at(i) == QStringLiteral("about");
        QCOMPARE(groups.at(i), appGroup ? 1 : 0);
    }
    if (backend.ocrSettingsVisible()) {
        QCOMPARE(labels.at(keys.indexOf(QStringLiteral("ocr"))), QStringLiteral("Text Recognition"));
    }
    QCOMPARE(labels.at(keys.indexOf(QStringLiteral("pins"))), QStringLiteral("Pin Windows"));
}

void tst_SettingsWindowFeatureGating::taskPagesHoldTheFormerSettings_data()
{
    QTest::addColumn<QString>("page");
    QTest::addColumn<QStringList>("controls");
    QTest::newRow("capture") << QStringLiteral("CaptureSettings")
                             << QStringList{QStringLiteral("fullScreenCaptureActionCombo"),
                                            QStringLiteral("cursorCompanionCombo"),
                                            QStringLiteral("shortcutHintsToggle")};
    QTest::newRow("pins") << QStringLiteral("PinWindowSettings")
                          << QStringList{QStringLiteral("pinDefaultOpacitySlider"),
                                         QStringLiteral("pinHoverControlsToggle"),
                                         QStringLiteral("pinOpacityStepSlider"),
                                         QStringLiteral("pinZoomStepSlider")};
    QTest::newRow("saving") << QStringLiteral("SavingSettings")
                            << QStringList{QStringLiteral("screenshotPathPicker"),
                                           QStringLiteral("rememberLastFolderToggle"),
                                           QStringLiteral("watermarkImagesToggle"),
                                           QStringLiteral("libraryMaxScreenshotsSlider")};
}

void tst_SettingsWindowFeatureGating::taskPagesHoldTheFormerSettings()
{
    QFETCH(QString, page);
    QFETCH(QStringList, controls);
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, page);
    QVERIFY(root);
    auto* title = root->findChild<QObject*>(QStringLiteral("settingsPageTitle"));
    QVERIFY2(title && !title->property("text").toString().isEmpty(), "every task page starts with a title");
    if (page == "SavingSettings") {
        auto* toggle = root->findChild<QObject*>("savingLocations");
        QVERIFY(toggle);
        QVERIFY(!toggle->property("expanded").toBool());
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
    }
    for (const QString& name : controls) {
        auto* control = root->findChild<QQuickItem*>(name);
        QVERIFY2(control != nullptr, qPrintable(name));
        QVERIFY2(control->isVisible(), qPrintable(name));
    }
}

void tst_SettingsWindowFeatureGating::libraryLimitStepperFollowsTheBackend()
{
    // "Max history entries" moved from Advanced to Saving > Library as
    // "Screenshots kept in Library": the same PinWindowSettingsManager value.
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const int saved = backend.pinMaxCacheFiles();
    auto restore = qScopeGuard([&backend, saved] { backend.setPinMaxCacheFiles(saved); });
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SavingSettings"));
    QVERIFY(root);
    auto* row = root->findChild<QObject*>(QStringLiteral("libraryMaxScreenshotsSlider"));
    QVERIFY(row);
    QCOMPARE(row->property("label").toString(), QStringLiteral("Screenshots kept in Library"));
    QCOMPARE(row->property("value").toInt(), saved);
    auto* stepper = row->findChild<QObject*>(QStringLiteral("settingsStepperInput"));
    QVERIFY(stepper);
    const int moved = saved == 42 ? 43 : 42;
    stepper->setProperty("value", moved);
    QVERIFY(QMetaObject::invokeMethod(stepper, "valueModified", Qt::DirectConnection));
    QCOMPARE(backend.pinMaxCacheFiles(), moved);
}

void tst_SettingsWindowFeatureGating::settingsWindowOpensPagesByKey()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsWindow"));
    QVERIFY(root);

    const auto loader = [&root](const QString& key) {
        return root->findChild<QObject*>(QStringLiteral("settingsPageLoader_") + key);
    };
    QVERIFY(loader(QStringLiteral("general")));
    QVERIFY(loader(QStringLiteral("general"))->property("active").toBool());
    QVERIFY(!loader(QStringLiteral("saving"))->property("active").toBool()); // loaded on first selection

    // The stack must show the selected page's loader, not just load it:
    // stackIndexForKey depends on the loaders following pageKeys.
    const QStringList allKeys = root->property("pageKeys").toStringList();
    QCOMPARE(allKeys.size(), 10);
    const auto onlyVisible = [&loader, &allKeys](const QString& key) {
        for (const QString& other : allKeys) {
            if (loader(other)->property("visible").toBool() != (other == key))
                return false;
        }
        return true;
    };
    QStringList offered = {QStringLiteral("general"), QStringLiteral("capture"), QStringLiteral("pins"),
                           QStringLiteral("saving"), QStringLiteral("hotkeys"), QStringLiteral("updates"),
                           QStringLiteral("about")};
    if (backend.recordingSupported())
        offered << QStringLiteral("recording");
    if (backend.ocrSettingsVisible())
        offered << QStringLiteral("ocr");
    for (const QString& key : offered) {
        QVERIFY2(selectPage(root.get(), key) == true, qPrintable(key));
        QTRY_VERIFY2(loader(key)->property("item").value<QObject*>() != nullptr, qPrintable(key));
        QTRY_VERIFY2(onlyVisible(key), qPrintable(key));
    }

    for (const QString& removed : {QStringLiteral("advanced"), QStringLiteral("files"), QStringLiteral("watermark")}) {
        QVERIFY2(selectPage(root.get(), removed) == false, qPrintable(removed));
    }

    QVERIFY(selectPage(root.get(), QStringLiteral("recording")) == backend.recordingSupported());
    QCOMPARE(loader(QStringLiteral("recording"))->property("active").toBool(), backend.recordingSupported());

    // Text Recognition is hidden on Linux beta; it must not load there either.
    QVERIFY(selectPage(root.get(), QStringLiteral("ocr")) == backend.ocrSettingsVisible());
    QCOMPARE(loader(QStringLiteral("ocr"))->property("active").toBool(), backend.ocrSettingsVisible());
}

void tst_SettingsWindowFeatureGating::deviceSyncToolbarIcon()
{
    auto& settings = SnapTray::DeviceSyncSettingsManager::instance();
    const bool enabled = settings.isEnabled();
    const auto restore = qScopeGuard([&] { settings.setEnabled(enabled); });
    settings.setEnabled(true);
    for (const auto& buttons : {PinToolbarViewModel().buttons(), RegionToolbarViewModel().buttons()}) {
        QUrl source;
        for (const auto& button : buttons) {
            const auto entry = button.toMap();
            if (entry.value("id").toInt() == static_cast<int>(ToolId::SendToDevice))
                source = entry.value("iconSource").toUrl();
        }
        QCOMPARE(source, QUrl("qrc:/icons/icons/send-to-device.png"));
        SvgIconItem icon;
        icon.setSource(source);
        icon.setSize(QSizeF(20, 20));
        for (const QColor tint : {QColor(Qt::white), QColor(Qt::black)}) {
            icon.setColor(tint);
            QImage image(20, 20, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            icon.paint(&painter);
            painter.end();
            int ink = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (pixel.alpha() > 128) {
                        QCOMPARE(pixel.rgb(), tint.rgb());
                        ++ink;
                    }
                }
            }
            QVERIFY(ink > 35 && ink < 200);
        }
    }
}

void tst_SettingsWindowFeatureGating::deviceSyncPairingFlow()
{
    const auto& controller = SnapTray::DeviceSyncController::instance();
    QVERIFY(controller.isPairingAddressValid(" 192.168.1.20 "));
    for (const auto* invalid : {"", "invalid", "0.0.0.0", "224.0.0.1", "255.255.255.255", "::1"})
        QVERIFY2(!controller.isPairingAddressValid(QString::fromLatin1(invalid)), invalid);
    // A running fake keeps this UI test off the network and out of the OS keychain.
    QQuickView view;
    QQmlComponent fake(view.engine());
    fake.setData(R"(
        import QtQuick
        QtObject {
            property QtObject deviceSync: this
            property bool enabled: true
            property bool running: true
            property bool discoveryAvailable: false
            property bool hasOtherDevices: false
            property string deviceName: "Laptop"
            property string fingerprint: "ABCD"
            property var devices: [{name: deviceName, fingerprint: fingerprint, online: true, isSelf: true, id: "1"}]
            property bool networkStartFailed: false
            property string startErrorMessage: ""
            property string lastSendError: ""
            property string joiningCode: ""
            property int joiningSecondsRemaining: 120
            property bool adding: false
            property bool canCancelAdding: true
            property string pairingMessage: ""
            property bool pairingMessageIsError: false
            property bool autoCopyToClipboard: false
            property var receiveMinuteChoices: [10, 20, 30]
            property int receiveMinutes: 0
            property int receiveSecondsRemaining: 0
            property string receivedFolder: ""
            property int connectAnswerTimeoutMs: 100
            property string removedId: ""
            function removeDevice(id) {
                removedId = id
                devices = devices.filter(device => device.id !== id)
                hasOtherDevices = devices.length > 1
            }
            property string submission: ""
            property int attempts: 0
            function refresh() { discoveryAvailable = true }
            function startJoining() { joiningCode = "123 456" }
            function cancelJoining() { joiningCode = "" }
            function cancelAdding() { adding = false; return true }
            function isPairingAddressValid(address) { return address === "192.168.1.20" }
            function addDevice(code, address) {
                canCancelAdding = true
                attempts++
                submission = code + "@" + address
                adding = true
                pairingMessage = "Looking"
            }
        }
    )", QUrl());
    std::unique_ptr<QObject> backend(fake.create());
    QVERIFY2(backend, qPrintable(fake.errorString()));
    view.rootContext()->setContextProperty(QStringLiteral("settingsBackend"), backend.get());
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(560, 540);
    view.setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/settings/DeviceSyncSettings.qml")));
    QCOMPARE(view.status(), QQuickView::Ready);
    auto* page = view.rootObject();
    auto* sendError = page->findChild<QQuickItem*>("deviceSyncLastSendError");
    QVERIFY(sendError && !sendError->isVisible());
    const QString details = QStringLiteral("Sent to 1 of 2 devices\nLaptop is busy.");
    backend->setProperty("lastSendError", details);
    QVERIFY(sendError->isVisible());
    QCOMPARE(sendError->property("text").toString(), details);
    backend->setProperty("lastSendError", "");
    QVERIFY(!sendError->isVisible());
    QVERIFY(page->property("limited").toBool());
    QVERIFY(QMetaObject::invokeMethod(page, "recheck"));
    QVERIFY(!page->property("limited").toBool());
    view.show();
    auto* popup = page->findChild<QObject*>("deviceSyncPairingDialog");
    QVERIFY(popup);
    QVERIFY(QMetaObject::invokeMethod(popup, "begin"));
    QCOMPARE(backend->property("joiningCode").toString(), QStringLiteral("123 456"));
    QVERIFY(QMetaObject::invokeMethod(popup, "dismiss"));
    QVERIFY(backend->property("joiningCode").toString().isEmpty());
    backend->setProperty("hasOtherDevices", true);
    QVERIFY(QMetaObject::invokeMethod(popup, "begin"));
    QVERIFY(popup->property("entering").toBool());
    auto* field = popup->findChild<QObject*>("deviceSyncCodeField");
    auto* address = popup->findChild<QObject*>("deviceSyncPairAddress");
    QVERIFY(field && address);
    popup->setProperty("useAddress", true);
    field->setProperty("text", "123 456");
    QVERIFY(QMetaObject::invokeMethod(popup, "submit"));
    QCOMPARE(backend->property("attempts").toInt(), 0);
    address->setProperty("text", "invalid");
    QVERIFY(QMetaObject::invokeMethod(popup, "submit"));
    QCOMPARE(backend->property("attempts").toInt(), 0);
    QCOMPARE(field->property("text").toString(), QStringLiteral("123 456"));
    QVERIFY(!popup->property("validAddress").toBool());
    address->setProperty("text", "192.168.1.20");
    QVERIFY(QMetaObject::invokeMethod(popup, "submit"));
    QVERIFY(QMetaObject::invokeMethod(popup, "submit"));
    QCOMPARE(backend->property("attempts").toInt(), 1);
    QCOMPARE(backend->property("submission").toString(), QStringLiteral("123456@192.168.1.20"));
    backend->setProperty("canCancelAdding", false);
    QVERIFY(!popup->property("canDismiss").toBool());
    QVERIFY(QMetaObject::invokeMethod(popup, "dismiss"));
    QVERIFY(popup->property("visible").toBool());
    QVERIFY(backend->property("adding").toBool());
    backend->setProperty("adding", false);
    backend->setProperty("pairingMessage", "Paired");
    QTRY_VERIFY(!popup->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(popup, "begin"));
    auto* input = field->property("input").value<QQuickItem*>();
    QVERIFY(input);
    QTRY_VERIFY(popup->property("opened").toBool());
    input->forceActiveFocus();
    QTRY_VERIFY(input->hasActiveFocus());
    for (int key = Qt::Key_1; key <= Qt::Key_6; ++key)
        QTest::keyClick(&view, static_cast<Qt::Key>(key));
    QCOMPARE(field->property("text").toString(), QStringLiteral("123456"));
    QTRY_COMPARE(backend->property("submission").toString(), QStringLiteral("123456@"));
    QCOMPARE(backend->property("attempts").toInt(), 2);
    QVERIFY(QMetaObject::invokeMethod(popup, "dismiss"));
    QVERIFY(!backend->property("adding").toBool());

    const QVariantMap laptop = {{"id", "1"}, {"name", "Laptop"}, {"fingerprint", "ABCD"},
                                {"isSelf", true}, {"online", true}};
    const QVariantMap desktop = {{"id", "2"}, {"name", "Desktop"}, {"fingerprint", "EFGH"},
                                 {"isSelf", false}, {"online", false}};
    backend->setProperty("devices", QVariantList{laptop, desktop});
    auto* remove = findItem(page, "deviceSyncRemove_2");
    QVERIFY(remove && remove->isVisible());
    QCOMPARE(remove->property("text").toString(), QStringLiteral("Remove"));
    auto* removal = page->findChild<QObject*>("deviceSyncRemovalDialog");
    QVERIFY(removal);
    auto* target = removal->findChild<QObject*>("deviceSyncRemovalTarget");
    auto* confirm = removal->findChild<QObject*>("deviceSyncConfirmRemoval");
    QVERIFY(target && confirm);
    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
    QTRY_VERIFY(removal->property("opened").toBool());
    QVERIFY(target->property("text").toString().contains("Desktop"));
    QVERIFY(target->property("text").toString().contains("EFGH"));
    QTest::keyClick(&view, Qt::Key_Escape);
    QTRY_VERIFY(!removal->property("visible").toBool());
    QVERIFY(backend->property("removedId").toString().isEmpty());

    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
    QTRY_VERIFY(removal->property("opened").toBool());
    backend->setProperty("devices", QVariantList{laptop});
    QTRY_VERIFY(!removal->property("visible").toBool());
    QVERIFY(backend->property("removedId").toString().isEmpty());

    backend->setProperty("devices", QVariantList{laptop, desktop});
    remove = findItem(page, "deviceSyncRemove_2");
    QVERIFY(remove);
    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
    QTRY_VERIFY(removal->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
    QCOMPARE(backend->property("removedId").toString(), QStringLiteral("2"));
    QTRY_VERIFY(!findItem(page, "deviceSyncRemove_2"));
    view.setSource(QUrl());
}

void tst_SettingsWindowFeatureGating::deviceSyncPageFollowsRegistration()
{
    // The page appears only when the app registers its controller, and it
    // must load (and stay closed) while the feature is off.
    QVERIFY(!SnapTray::DeviceSyncSettingsManager::instance().isEnabled());
    QQmlEngine engine;
    SnapTray::SettingsBackend::registerDeviceSync(nullptr);
    {
        SnapTray::SettingsBackend backend;
        const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsWindow"));
        QVERIFY(root);
        QVERIFY(selectPage(root.get(), QStringLiteral("devicesync")) == false);
    }

    auto& controller = SnapTray::DeviceSyncController::instance();
    SnapTray::SettingsBackend::registerDeviceSync(&controller);
    const auto unregister = qScopeGuard([] { SnapTray::SettingsBackend::registerDeviceSync(nullptr); });
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsWindow"));
    QVERIFY(root);
    QVERIFY(selectPage(root.get(), QStringLiteral("devicesync")) == true);
    QObject* loader = root->findChild<QObject*>(QStringLiteral("settingsPageLoader_devicesync"));
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject*>() != nullptr);
    auto* page = loader->property("item").value<QObject*>();
    QObject* toggle = page->findChild<QObject*>(QStringLiteral("deviceSyncEnabledToggle"));
    QVERIFY(toggle);
    QCOMPARE(toggle->property("checked").toBool(), false);
    // Everything else waits until the feature runs.
    QObject* addButton = page->findChild<QObject*>(QStringLiteral("deviceSyncAddButton"));
    QVERIFY(addButton);
    QVERIFY(!addButton->property("visible").toBool());
    QVERIFY(!controller.isRunning());
}

void tst_SettingsWindowFeatureGating::resetSettingRestoresManagerDefault()
{
    // #227: every key in the reset table names a writable, notifying property,
    // and resetting writes the manager default through that property.
    SnapTray::SettingsBackend backend;
    const int savedZoom = backend.pinZoomStep();
    const bool savedHints = backend.shortcutHintsEnabled();
    const int savedCleanup = backend.recordingProjectCleanupDays();
    auto restore = qScopeGuard([&] {
        backend.setPinZoomStep(savedZoom);
        backend.setShortcutHintsEnabled(savedHints);
        backend.setRecordingProjectCleanupDays(savedCleanup);
    });

    for (const QString& key : {QStringLiteral("pinZoomStep"), QStringLiteral("shortcutHintsEnabled"),
                               QStringLiteral("recordingProjectCleanupDays"), QStringLiteral("filenameTemplate"),
                               QStringLiteral("watermarkOpacity"), QStringLiteral("checkFrequencyHours")}) {
        QVERIFY2(backend.canResetSetting(key), qPrintable(key));
    }
    QVERIFY(!backend.canResetSetting(QStringLiteral("language"))); // applies after restart: no reset
    QVERIFY(!backend.canResetSetting(QStringLiteral("noSuchSetting")));

    QSignalSpy changed(&backend, &SnapTray::SettingsBackend::changedSettingsChanged);
    backend.setPinZoomStep(PinWindowSettingsManager::kDefaultZoomStep * 100 + 7);
    QVERIFY(backend.changedSettings().contains(QStringLiteral("pinZoomStep")));
    QVERIFY(changed.count() >= 1);
    backend.resetSetting(QStringLiteral("pinZoomStep"));
    QCOMPARE(backend.pinZoomStep(), qRound(PinWindowSettingsManager::kDefaultZoomStep * 100));
    QVERIFY(!backend.changedSettings().contains(QStringLiteral("pinZoomStep")));
    QCOMPARE(qRound(PinWindowSettingsManager::instance().loadZoomStep() * 100), backend.pinZoomStep());

    backend.setShortcutHintsEnabled(!RegionCaptureSettingsManager::kDefaultShortcutHintsEnabled);
    QVERIFY(backend.changedSettings().contains(QStringLiteral("shortcutHintsEnabled")));
    backend.resetSetting(QStringLiteral("shortcutHintsEnabled"));
    QCOMPARE(backend.shortcutHintsEnabled(), RegionCaptureSettingsManager::kDefaultShortcutHintsEnabled);

    backend.setRecordingProjectCleanupDays(30);
    backend.resetSetting(QStringLiteral("recordingProjectCleanupDays"));
    QCOMPARE(backend.recordingProjectCleanupDays(), RecordingSettingsManager::kDefaultProjectCleanupDays);
}

void tst_SettingsWindowFeatureGating::resetButtonShowsOnlyWhenChanged()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const int saved = backend.pinOpacityStep();
    auto restore = qScopeGuard([&backend, saved] { backend.setPinOpacityStep(saved); });
    backend.resetSetting(QStringLiteral("pinOpacityStep"));
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("PinWindowSettings"));
    QVERIFY(root);
    auto* row = root->findChild<QQuickItem*>(QStringLiteral("pinOpacityStepSlider"));
    QVERIFY(row);
    auto* reset = findItem(row, QStringLiteral("settingsResetButton"));
    QVERIFY(reset);
    QVERIFY(!reset->isVisible());
    QCOMPARE(reset->size(), QSizeF(24, 24));

    backend.setPinOpacityStep(17);
    QTRY_VERIFY(reset->isVisible());
    QVERIFY(QMetaObject::invokeMethod(reset, [reset] {
        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(reset);
        QVERIFY(iface && iface->actionInterface());
        iface->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    }));
    QTRY_COMPARE(backend.pinOpacityStep(), qRound(PinWindowSettingsManager::kDefaultOpacityStep * 100));
    QTRY_VERIFY(!reset->isVisible());
}

void tst_SettingsWindowFeatureGating::searchFindsSettingsSectionsAndHotkeys()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SettingsSidebar"));
    QVERIFY(root);
    auto* input = root->findChild<QObject*>(QStringLiteral("settingsSearchInput"));
    QVERIFY(input);

    const auto results = [&](const QString& query) {
        input->setProperty("text", query);
        QList<QVariantMap> out;
        // Read the var property in its QML context; QObject::property() gives
        // an engine-less copy of the JS array.
        QQmlExpression expression(engine.contextForObject(root.get()), root.get(), QStringLiteral("searchResults"));
        const QVariantList list = expression.evaluate().value<QJSValue>().toVariant().toList();
        for (const QVariant& v : list)
            out << v.toMap();
        return out;
    };
    const auto hasTarget = [](const QList<QVariantMap>& list, const QString& page, const QString& target) {
        for (const auto& r : list) {
            if (r.value(QStringLiteral("page")) == page && r.value(QStringLiteral("target")) == target)
                return true;
        }
        return false;
    };

    // By label, any case. The first query after an empty field must already
    // give results (the "searching" binding can lag behind onQueryChanged).
    QVERIFY(hasTarget(results(QStringLiteral("zoom STEP")), QStringLiteral("pins"), QStringLiteral("pinZoomStep")));
    QVERIFY(hasTarget(results(QStringLiteral("shortcut HINTS")), QStringLiteral("capture"), QStringLiteral("shortcutHintsEnabled")));
    // By section: every watermark setting, under Saving.
    const auto watermark = results(QStringLiteral("watermark"));
    QVERIFY(hasTarget(watermark, QStringLiteral("saving"), QStringLiteral("watermarkEnabled")));
    QVERIFY(hasTarget(watermark, QStringLiteral("saving"), QStringLiteral("watermarkPosition")));
    // A moved setting by its new name, and pages by name.
    QVERIFY(hasTarget(results(QStringLiteral("kept in library")), QStringLiteral("saving"), QStringLiteral("pinMaxCacheFiles")));
    QVERIFY(hasTarget(results(QStringLiteral("pin windows")), QStringLiteral("pins"), QString()));
    // Hotkeys by action name (HotkeyManager is not initialised in this test
    // unless another suite did; the app always has them).
    const QVariantList captureHotkeys = backend.hotkeysForCategory(0);
    if (!captureHotkeys.isEmpty()) {
        const QVariantMap first = captureHotkeys.first().toMap();
        const QString name = first.value(QStringLiteral("name")).toString();
        // The result reveals the hotkey's own row, not the top of the page.
        QVERIFY(hasTarget(results(name), QStringLiteral("hotkeys"),
                          QStringLiteral("hotkeyRow_%1").arg(first.value(QStringLiteral("action")).toInt())));
    }
    // Unsupported pages never appear.
    if (!backend.recordingSupported())
        QVERIFY(!hasTarget(results(QStringLiteral("frame rate")), QStringLiteral("recording"), QStringLiteral("recordingFrameRate")));
    // Nothing matches: empty list and a message.
    QVERIFY(results(QStringLiteral("zzzz no such thing")).isEmpty());
    auto* empty = findItem(qobject_cast<QQuickItem*>(root.get()), QStringLiteral("settingsSearchEmpty"));
    QVERIFY(empty && empty->isVisible());

    // Opening a result asks for the page and row.
    QSignalSpy requested(root.get(), SIGNAL(settingRequested(QString,QString)));
    results(QStringLiteral("cursor companion"));
    QVERIFY(QMetaObject::invokeMethod(root.get(), "openResult", Q_ARG(QVariant, 0)));
    QCOMPARE(requested.count(), 1);
    QCOMPARE(requested.at(0).at(0).toString(), QStringLiteral("capture"));
    QCOMPARE(requested.at(0).at(1).toString(), QStringLiteral("cursorCompanionStyle"));
    QCOMPARE(root->property("currentKey").toString(), QStringLiteral("capture"));
}

void tst_SettingsWindowFeatureGating::searchFindsInputDeviceBeforeRecordingLoads()
{
    SnapTray::SettingsBackend backend;
    if (!backend.recordingSupported() || backend.recordingDirectMp4Only())
        QSKIP("No recording input devices on this platform");
    const int source = backend.recordingAudioSource();
    const bool preview = backend.recordingShowPreview();
    const auto restore = qScopeGuard([&] {
        backend.setRecordingAudioSource(source);
        backend.setRecordingShowPreview(preview);
    });
    backend.setRecordingShowPreview(true);
    backend.setRecordingAudioSource(1); // system audio only
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    auto* root = view.rootObject();
    auto* input = root->findChild<QQuickItem*>("settingsSearchInput");
    auto* results = root->findChild<QQuickItem*>("settingsSearchResults");
    auto* loader = root->findChild<QObject*>("settingsPageLoader_recording");
    QVERIFY(input && results && loader);
    input->setProperty("text", "Input device");
    QCOMPARE(results->property("count").toInt(), 0);
    backend.setRecordingAudioSource(0); // microphone
    input->setProperty("text", "input device");
    QCOMPARE(results->property("count").toInt(), 1);
    QVERIFY(!loader->property("active").toBool());
    QVERIFY(!backend.recordingAudioDevicesLoading());
    QVERIFY(!backend.recordingAudioDevicesLoaded());

    QQmlExpression open(view.engine()->contextForObject(root), root, "sidebar.openResult(0)");
    open.evaluate();
    QVERIFY2(!open.hasError(), qPrintable(open.error().toString()));
    QTRY_VERIFY(backend.recordingAudioDevicesLoaded());
    auto* row = loader->findChild<QQuickItem*>("settingsInputDevice");
    QVERIFY(row);
    QTRY_VERIFY(row->isVisible() && row->property("searchHighlight").toBool());
    const qreal y = row->mapToScene(QPointF()).y();
    QVERIFY(y >= 0 && y + row->height() <= view.height());
}

void tst_SettingsWindowFeatureGating::accessibleSearchKeepsSelectionInSync()
{
    SnapTray::SettingsBackend backend;
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    auto* root = view.rootObject();
    auto* input = root->findChild<QQuickItem*>("settingsSearchInput");
    auto* results = root->findChild<QQuickItem*>("settingsSearchResults");
    QVERIFY(input && results);
    input->forceActiveFocus();
    input->setProperty("text", "watermark");
    QQuickItem* result = nullptr;
    const auto findOpacity = [&]() -> QQuickItem* {
        const auto* content = results->property("contentItem").value<QQuickItem*>();
        if (!content) return nullptr;
        for (auto* child : content->childItems()) {
            const auto* iface = QAccessible::queryAccessibleInterface(child);
            if (iface && iface->role() == QAccessible::ListItem && iface->text(QAccessible::Name) == "Opacity")
                return child;
        }
        return nullptr;
    };
    QTRY_VERIFY((result = findOpacity()));
    const int index = result->property("index").toInt();
    QVERIFY(index > 0);
    QCOMPARE(results->property("currentIndex").toInt(), 0);
    auto* iface = QAccessible::queryAccessibleInterface(result);
    QVERIFY(iface && iface->actionInterface());
    iface->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QCOMPARE(results->property("currentIndex").toInt(), index);
    QVERIFY(iface->state().selected);
    QTRY_VERIFY(view.activeFocusItem() && view.activeFocusItem()->objectName() == "settingsSliderInput");
    QCOMPARE(input->property("text").toString(), QStringLiteral("watermark"));
}

void tst_SettingsWindowFeatureGating::searchRespectsCompositionAndFocus()
{
    SnapTray::SettingsBackend backend;
    const bool saved = backend.shortcutHintsEnabled();
    const auto restore = qScopeGuard([&] { backend.setShortcutHintsEnabled(saved); });
    backend.setShortcutHintsEnabled(!RegionCaptureSettingsManager::kDefaultShortcutHintsEnabled);
    const bool before = backend.shortcutHintsEnabled();
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    auto* root = view.rootObject();
    auto* input = root->findChild<QQuickItem*>("settingsSearchInput");
    auto* loader = root->findChild<QQuickItem*>("settingsPageLoader_capture");
    QVERIFY(input && loader);
    input->forceActiveFocus();
    input->setProperty("text", "shortcut hints");
    QInputMethodEvent composing(QStringLiteral("注音"), {});
    QCoreApplication::sendEvent(input, &composing);
    QVERIFY(input->property("inputMethodComposing").toBool());
    QTest::keyClick(&view, Qt::Key_Return);
    QVERIFY(!loader->isVisible());
    QInputMethodEvent finish;
    QCoreApplication::sendEvent(input, &finish);
    QVERIFY(!input->property("inputMethodComposing").toBool());

    QTest::keyClick(&view, Qt::Key_Enter);
    QTRY_VERIFY(loader->isVisible());
    QTRY_VERIFY(view.activeFocusItem() && loader->isAncestorOf(view.activeFocusItem()));
    auto* focus = QAccessible::queryAccessibleInterface(view.activeFocusItem());
    QVERIFY(focus);
    QCOMPARE(focus->role(), QAccessible::CheckBox);
    QCOMPARE(backend.shortcutHintsEnabled(), before);
    QTest::keyClick(&view, Qt::Key_Space);
    QCOMPARE(backend.shortcutHintsEnabled(), !before);
    QCOMPARE(input->property("text").toString(), QStringLiteral("shortcut hints"));

    QTest::keyClick(&view, Qt::Key_Escape);
    QTRY_VERIFY(input->hasActiveFocus());
    QVERIFY(input->property("text").toString().isEmpty());
    input->setProperty("text", "kept in Library");
    // Deliver both operations in one turn. A full keyClick may process the
    // deferred reveal between press and release on a slow desktop.
    QKeyEvent selectResult(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(&view, &selectResult);
    QVERIFY(!root->property("pendingReveal").isNull());
    input->setProperty("text", "theme");
    QVERIFY(root->property("pendingReveal").isNull());
    QVERIFY(input->hasActiveFocus());
    auto* clear = root->findChild<QQuickItem*>("settingsSearchClear");
    QVERIFY(clear && clear->activeFocusOnTab());
    QCOMPARE(clear->size(), QSizeF(24, 24));
    clear->forceActiveFocus();
    QTest::keyClick(&view, Qt::Key_Space);
    QVERIFY(input->hasActiveFocus());
    QVERIFY(input->property("text").toString().isEmpty());
    input->setProperty("text", "theme");
    QTest::keyClick(&view, Qt::Key_Return);
    QTRY_VERIFY(view.activeFocusItem() && root->findChild<QQuickItem*>("appThemeCombo")
                    && root->findChild<QQuickItem*>("appThemeCombo")->isAncestorOf(view.activeFocusItem()));

    if (backend.ocrSettingsVisible()) {
        input->forceActiveFocus();
        input->setProperty("text", "After OCR Recognition");
        QTest::keyClick(&view, Qt::Key_Return);
        QTRY_VERIFY(view.activeFocusItem() && root->findChild<QQuickItem*>("ocrBehaviorGroup")
                        && root->findChild<QQuickItem*>("ocrBehaviorGroup")->isAncestorOf(view.activeFocusItem()));
        auto* option = QAccessible::queryAccessibleInterface(view.activeFocusItem());
        QVERIFY(option && option->state().checked);
    }
}

void tst_SettingsWindowFeatureGating::savingPreviewAndCollapsedSearch_data()
{
    QTest::addColumn<Qt::TabFocusBehavior>("tabPolicy");
    QTest::newRow("all controls") << Qt::TabFocusAllControls;
    QTest::newRow("text controls only") << Qt::TabFocusTextControls;
}

void tst_SettingsWindowFeatureGating::savingPreviewAndCollapsedSearch()
{
    QFETCH(Qt::TabFocusBehavior, tabPolicy);
    auto* hints = QGuiApplication::styleHints();
    const auto previous = hints->tabFocusBehavior();
    const auto restorePolicy = qScopeGuard([=] { hints->setTabFocusBehavior(previous); });
    hints->setTabFocusBehavior(tabPolicy);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("mark.png");
    QImage mark(128, 64, QImage::Format_ARGB32);
    mark.fill(Qt::red);
    QVERIFY(mark.save(path));
    SnapTray::SettingsBackend backend;
    const auto oldTemplate = backend.filenameTemplate();
    const auto oldPath = backend.watermarkImagePath();
    const int oldScale = backend.watermarkScale();
    const int oldMargin = backend.watermarkMargin();
    const int oldPosition = backend.watermarkPosition();
    const auto restore = qScopeGuard([&] {
        backend.setFilenameTemplate(oldTemplate);
        backend.setWatermarkImagePath(oldPath);
        backend.setWatermarkScale(oldScale);
        backend.setWatermarkMargin(oldMargin);
        backend.setWatermarkPosition(oldPosition);
    });
    backend.setWatermarkImagePath(path);
    backend.setWatermarkScale(50);
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(1000, 680)));
    auto* root = view.rootObject();
    const auto reveal = [root](const QString& target) {
        return QMetaObject::invokeMethod(root, "revealSetting", Q_ARG(QVariant, QStringLiteral("saving")),
                                         Q_ARG(QVariant, target));
    };
    QVERIFY(reveal("filenameTemplate"));
    QTRY_VERIFY(root->findChild<QObject*>("savingLocations"));
    QTRY_VERIFY(root->findChild<QObject*>("savingLocations")->property("expanded").toBool());
    auto* fallback = root->findChild<QQuickItem*>("filenameFallbackNotice");
    QVERIFY(fallback);
    backend.setFilenameTemplate("oops_{unknown}");
    QTRY_VERIFY(fallback->isVisible());
    QVERIFY(!backend.filenamePreview().contains("{unknown}"));
    backend.setFilenameTemplate("Snap_{w}x{h}");
    QTRY_VERIFY(!fallback->isVisible());
    QCOMPARE(backend.filenamePreview(), QStringLiteral("Snap_1920x1080.png"));
    auto* disclosure = root->findChild<QQuickItem*>("watermarkDisclosure");
    QVERIFY(disclosure);
    disclosure->setProperty("expanded", false);
    QVERIFY(reveal("watermarkMargin"));
    QTRY_VERIFY(disclosure->property("expanded").toBool());
    auto* margin = root->findChild<QQuickItem*>("watermarkMarginSlider");
    QVERIFY(margin);
    QTRY_COMPARE(view.activeFocusItem(), margin->findChild<QQuickItem*>("settingsSliderInput"));
    auto* sample = root->findChild<QQuickItem*>("watermarkSample");
    QVERIFY(sample);
    QTRY_VERIFY(sample->isVisible() && sample->width() > 0);
    auto* canvas = sample->parentItem();
    const qreal ratio = canvas->width() / 1280;
    QCOMPARE(sample->width(), 64 * ratio);
    QCOMPARE(sample->height(), 32 * ratio);
    QPixmap capture(1280, 720);
    capture.fill(Qt::transparent);
    for (int position = 0; position < 4; ++position) {
        backend.setWatermarkPosition(position);
        for (int inset : {0, 12, 100, 20}) {
            backend.setWatermarkMargin(inset);
            const qreal x = position % 2 ? canvas->width() - sample->width() - sample->x() : sample->x();
            const qreal y = position >= 2 ? canvas->height() - sample->height() - sample->y() : sample->y();
            QVERIFY(qAbs(x - inset * ratio) < 0.01);
            QVERIFY(qAbs(y - inset * ratio) < 0.01);

            auto settings = WatermarkSettingsManager::instance().load();
            settings.enabled = true;
            const auto output = WatermarkRenderer::applyToPixmap(capture, settings).toImage();
            const QPoint origin(qRound(sample->x() / ratio), qRound(sample->y() / ratio));
            QCOMPARE(output.pixelColor(origin).red(), 255);
            QVERIFY(qAbs(output.pixelColor(origin).alphaF() - sample->opacity()) < 0.005);
            if (origin.x() > 0) QCOMPARE(output.pixelColor(origin - QPoint(1, 0)).alpha(), 0);
            if (origin.y() > 0) QCOMPARE(output.pixelColor(origin - QPoint(0, 1)).alpha(), 0);
        }
    }
    auto* reset = findItem(margin, "settingsResetButton");
    QVERIFY(reset && reset->isVisible());
    const auto oldOrigin = sample->position();
    reset->forceActiveFocus();
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(backend.watermarkMargin(), 12);
    QTRY_VERIFY(!reset->isVisible());
    QTRY_COMPARE(view.activeFocusItem(), margin->findChild<QQuickItem*>("settingsSliderInput"));
    QVERIFY(qAbs(sample->x() - oldOrigin.x() - 8 * ratio) < 0.01);
    QVERIFY(qAbs(sample->y() - oldOrigin.y() - 8 * ratio) < 0.01);
}

void tst_SettingsWindowFeatureGating::pinSampleAndStepLimits()
{
    SnapTray::SettingsBackend backend;
    const int opacity = backend.pinDefaultOpacity();
    const int step = backend.pinOpacityStep();
    const bool hover = backend.pinShowHoverControls();
    const auto restore = qScopeGuard([&] {
        backend.setPinDefaultOpacity(opacity);
        backend.setPinOpacityStep(step);
        backend.setPinShowHoverControls(hover);
    });
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("PinWindowSettings"), QSize(640, 560)));
    auto* sample = view.rootObject()->findChild<QQuickItem*>("pinSample");
    auto* row = view.rootObject()->findChild<QQuickItem*>("pinOpacityStepSlider");
    QVERIFY(sample && row);
    backend.setPinDefaultOpacity(80);
    QCOMPARE(sample->opacity(), 0.8);
    auto* toolbar = view.rootObject()->findChild<QQuickItem*>("pinSampleToolbar");
    QVERIFY(toolbar);
    backend.setPinShowHoverControls(true);
    // Windows can deliver a native pointer update after the first exposure.
    // Retry the entry at the current layout position, not just the visibility check.
    const QPoint outside(1, 1);
    const auto enterSample = [&] {
        QTest::mouseMove(&view, outside);
        QTest::mouseMove(&view, sample->mapToScene(sample->boundingRect().center()).toPoint());
        return toolbar->isVisible();
    };
    QVERIFY(QTest::qWaitFor(enterSample));
    auto* zoom = toolbar->findChild<QQuickItem*>("pinHoverZoom");
    auto* opacityButton = toolbar->findChild<QQuickItem*>("pinHoverOpacity");
    auto* more = toolbar->findChild<QQuickItem*>("pinHoverMore");
    QVERIFY(zoom && opacityButton && more);
    QVERIFY(zoom->isVisible() && opacityButton->isVisible() && more->isVisible());
    QVERIFY(!toolbar->isEnabled());
    QVERIFY(zoom->property("label").toString().contains("100%"));
    QVERIFY(opacityButton->property("label").toString().contains("80%"));
    backend.setPinDefaultOpacity(65);
    QTRY_VERIFY(opacityButton->property("label").toString().contains("65%"));
    const qreal originalWidth = toolbar->width();
    QVERIFY(zoom->setProperty("label", QStringLiteral("Vergrößerung 100%")));
    QTRY_VERIFY(toolbar->width() > originalWidth);
    QTRY_VERIFY(sample->boundingRect().contains(toolbar->mapRectToItem(sample, toolbar->boundingRect())));
    QTest::mouseMove(&view, outside);
    QTRY_VERIFY(!toolbar->isVisible());
    QVERIFY(QTest::qWaitFor(enterSample));
    backend.setPinShowHoverControls(false);
    QTRY_VERIFY(!toolbar->isVisible());
    auto* stepper = row->findChild<QQuickItem*>("settingsStepperInput");
    QVERIFY(stepper);
    stepper->forceActiveFocus();
    backend.setPinOpacityStep(19);
    QTest::keyClick(&view, Qt::Key_Up);
    QTest::keyClick(&view, Qt::Key_Up);
    QCOMPARE(backend.pinOpacityStep(), 20);
    // Read with its unit, like the slider it replaced.
    auto* named = QAccessible::queryAccessibleInterface(stepper);
    QVERIFY(named);
    QTRY_COMPARE(named->text(QAccessible::Name), QStringLiteral("Opacity step, 20%"));
    backend.setPinOpacityStep(2);
    QTest::keyClick(&view, Qt::Key_Left);
    QTest::keyClick(&view, Qt::Key_Left);
    QCOMPARE(backend.pinOpacityStep(), 1);
}

void tst_SettingsWindowFeatureGating::searchResultRevealsTheRow()
{
    SnapTray::SettingsBackend backend;
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    QObject* root = view.rootObject();

    QVariant ok;
    QVERIFY(QMetaObject::invokeMethod(root, "revealSetting", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, QStringLiteral("saving")),
                                      Q_ARG(QVariant, QStringLiteral("pinMaxCacheFiles"))));
    QVERIFY(ok.toBool());
    auto* loader = root->findChild<QObject*>(QStringLiteral("settingsPageLoader_saving"));
    QVERIFY(loader);
    QObject* flick = nullptr;
    QTRY_VERIFY((flick = loader->property("item").value<QObject*>()) != nullptr);
    QTRY_VERIFY(flick->property("contentY").toReal() > 0); // the Library row is far down
    auto* row = flick->findChild<QQuickItem*>(QStringLiteral("libraryMaxScreenshotsSlider"));
    QVERIFY(row);
    QTRY_VERIFY(row->property("searchHighlight").toBool());
    QTRY_COMPARE(view.activeFocusItem(), row->findChild<QQuickItem*>("settingsStepperInput"));
    QTRY_VERIFY_WITH_TIMEOUT(!row->property("searchHighlight").toBool(), 4000);
    // The row is inside the visible part of the page.
    const qreal y = row->mapToItem(qobject_cast<QQuickItem*>(flick), QPointF(0, 0)).y();
    QVERIFY(y >= 0 && y + row->height() <= flick->property("height").toReal());

    QVERIFY(QMetaObject::invokeMethod(root, "revealSetting", Q_RETURN_ARG(QVariant, ok),
                                      Q_ARG(QVariant, QStringLiteral("advanced")), Q_ARG(QVariant, QString())));
    QVERIFY(!ok.toBool());
}

void tst_SettingsWindowFeatureGating::populatedHotkeysFitPage()
{
    QQmlEngine engine;
    QQmlComponent fake(&engine);
    fake.setData(R"(
        import QtQuick
        QtObject {
            signal hotkeysChanged()
            function checkWindowsPrintScreenSnippingConflict() {}
            function hotkeyCategories() { return [{name: "Capture", category: 0}] }
            function hotkeysForCategory(category) {
                return [{name: "Bildschirmbereich aufnehmen", action: 42,
                         keySequence: "Ctrl+Shift+F12", status: 1}]
            }
        }
    )", QUrl());
    std::unique_ptr<QObject> backend(fake.create());
    QVERIFY2(backend, qPrintable(fake.errorString()));
    engine.rootContext()->setContextProperty("settingsBackend", backend.get());
    QQuickView view(&engine, nullptr);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(640, 520);
    view.setSource(QUrl("qrc:/SnapTrayQml/settings/HotkeySettings.qml"));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    auto* row = findItem(view.rootObject(), "hotkeyRow_42");
    QVERIFY(row);
    for (int width : {640, 960}) {
        view.resize(width, 520);
        QTRY_COMPARE(view.rootObject()->width(), width);
        QTRY_VERIFY(!row->childItems().isEmpty());
        QTRY_VERIFY(row->isVisible());
        QVERIFY(row->width() > 0 && row->width() <= width);
        for (auto* child : row->childItems())
            QVERIFY(child->x() + child->width() <= row->width() + 1);
    }
}

void tst_SettingsWindowFeatureGating::longLabelWordWidensTheLabelColumn()
{
    // #227: a single long word (German compounds) widens the label column
    // instead of breaking mid-word, up to a share of the row.
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import SnapTrayQml
        Column {
            width: 700
            property alias shortRow: shortRow
            property alias longRow: longRow
            property alias hugeRow: hugeRow
            SettingsRow { id: shortRow; label: "Zoom step" }
            SettingsRow { id: longRow; label: "Weichzeichnungsintensität" }
            SettingsRow { id: hugeRow; label: "Donaudampfschifffahrtsgesellschaftskapitänswitwenrentenversicherung" }
        }
    )", QUrl(QStringLiteral("qrc:/SnapTrayQml/controls/LabelWidthTest.qml")));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root != nullptr, qPrintable(component.errorString()));
    auto* shortRow = root->property("shortRow").value<QObject*>();
    auto* longRow = root->property("longRow").value<QObject*>();
    auto* hugeRow = root->property("hugeRow").value<QObject*>();
    QCOMPARE(shortRow->property("effectiveLabelWidth").toInt(), 220);
    QVERIFY(longRow->property("effectiveLabelWidth").toInt() > 140);
    QVERIFY(longRow->property("effectiveLabelWidth").toInt() < 700 * 0.45);
    QCOMPARE(hugeRow->property("effectiveLabelWidth").toInt(), int(700 * 0.45)); // capped; then it wraps
    root->setProperty("width", 480);
    QCOMPARE(shortRow->property("effectiveLabelWidth").toInt(), 153);
    QVERIFY(hugeRow->property("effectiveLabelWidth").toInt() <= 480 - 260);
}

void tst_SettingsWindowFeatureGating::filesPageShowsRememberLastFolderOnAllPlatforms()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    backend.setUseLastScreenshotSaveLocation(true);
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("SavingSettings"));
    QVERIFY(root);

    auto* toggle = root->findChild<QQuickItem*>(QStringLiteral("rememberLastFolderToggle"));
    QVERIFY(toggle != nullptr);
    QVERIFY(toggle->property("visible").toBool());
    QCOMPARE(toggle->property("label").toString(), QStringLiteral("Remember last folder"));

    const QString expectedDescription = QStringLiteral(
        "When saving an image manually, the dialog opens in the folder of the last successful save. "
        "Auto-save still uses the Screenshots folder above.");
    QCOMPARE(toggle->property("description").toString(), expectedDescription);
    QVERIFY(toggle->property("checked").toBool());

    backend.setUseLastScreenshotSaveLocation(false);
    QTRY_VERIFY(!toggle->property("checked").toBool());

    QAccessibleInterface* accessibleToggle = nullptr;
    const auto descendants = toggle->findChildren<QQuickItem*>();
    for (QQuickItem* item : descendants) {
        QAccessibleInterface* accessibleInterface = QAccessible::queryAccessibleInterface(item);
        if (!accessibleInterface || accessibleInterface->role() != QAccessible::CheckBox
            || accessibleInterface->text(QAccessible::Name) != QStringLiteral("Remember last folder")) {
            continue;
        }

        QCOMPARE(accessibleInterface->text(QAccessible::Description), expectedDescription);
        accessibleToggle = accessibleInterface;
        break;
    }
    QVERIFY(accessibleToggle != nullptr);

    QAccessibleActionInterface* actionInterface = accessibleToggle->actionInterface();
    QVERIFY(actionInterface != nullptr);
    QVERIFY(actionInterface->actionNames().contains(QAccessibleActionInterface::pressAction()));
    QVERIFY(actionInterface->actionNames().contains(QAccessibleActionInterface::toggleAction()));
    auto* accessibleItem = qobject_cast<QQuickItem*>(accessibleToggle->object());
    QVERIFY(accessibleItem != nullptr);
    QVERIFY(accessibleItem->activeFocusOnTab());

    QSignalSpy changedSpy(&backend, &SnapTray::SettingsBackend::useLastScreenshotSaveLocationChanged);
    actionInterface->doAction(QAccessibleActionInterface::toggleAction());
    QTRY_VERIFY(backend.useLastScreenshotSaveLocation());
    QTRY_VERIFY(toggle->property("checked").toBool());
    QTRY_COMPARE(changedSpy.count(), 1);
    QVERIFY(accessibleToggle->state().checked);

    actionInterface->doAction(QAccessibleActionInterface::pressAction());
    QTRY_VERIFY(!backend.useLastScreenshotSaveLocation());
    QTRY_VERIFY(!toggle->property("checked").toBool());
    QTRY_COMPARE(changedSpy.count(), 2);
    QVERIFY(!accessibleToggle->state().checked);

    actionInterface->doAction(QAccessibleActionInterface::toggleAction());
    QTRY_VERIFY(backend.useLastScreenshotSaveLocation());
    QTRY_VERIFY(toggle->property("checked").toBool());
    QTRY_COMPARE(changedSpy.count(), 3);

    backend.setUseLastScreenshotSaveLocation(false);
    QTRY_VERIFY(!toggle->property("checked").toBool());
    backend.setUseLastScreenshotSaveLocation(true);
    QTRY_VERIFY(toggle->property("checked").toBool());
    QTRY_COMPARE(changedSpy.count(), 5);
    QCOMPARE(SnapTray::getSettings()
                 .value(QStringLiteral("files/useLastScreenshotSaveLocation"))
                 .toBool(),
             true);
}

void tst_SettingsWindowFeatureGating::customUpdateInterval()
{
    SnapTray::SettingsBackend backend;
    const int original = backend.checkFrequencyHours();
    const bool enabled = backend.autoCheckUpdates();
    const auto restore = qScopeGuard([&] {
        backend.setCheckFrequencyHours(original);
        backend.setAutoCheckUpdates(enabled);
    });
    backend.setAutoCheckUpdates(true);
    backend.setCheckFrequencyHours(12);
    QQmlEngine engine;
    engine.rootContext()->setContextProperty("settingsBackend", &backend);
    QQmlComponent component(&engine, QUrl("qrc:/SnapTrayQml/settings/UpdatesSettings.qml"));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QQuickItem* combo = nullptr;
    for (auto* row : root->findChildren<QQuickItem*>()) {
        if (row->property("resetKey").toString() == "checkFrequencyHours") combo = row;
    }
    QVERIFY(combo);
    QCOMPARE(combo->property("currentValue").toInt(), 12);
    auto* control = combo->findChild<QQuickItem*>("settingsComboControl");
    QVERIFY(control);
    const auto text = [&] { return control->property("displayText").toString(); };
    QVERIFY(text().contains("12"));
    backend.setCheckFrequencyHours(24);
    const auto daily = text();
    QVERIFY(!daily.contains("12"));
    backend.setCheckFrequencyHours(12);
    QTRY_VERIFY(text().contains("12"));
    if (control->isEnabled()) {
        for (auto key : {Qt::Key_Home, Qt::Key_Down, Qt::Key_Down}) {
            QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
            QCoreApplication::sendEvent(control, &press);
        }
        QCOMPARE(backend.checkFrequencyHours(), 168);
        QTRY_COMPARE(control->property("currentIndex").toInt(), 2);
        QVERIFY(text() != daily);
        QCOMPARE(text(), control->property("currentText").toString());
    }
    backend.setCheckFrequencyHours(72);
    QCOMPARE(combo->property("currentValue").toInt(), 72);
    QCOMPARE(control->property("currentIndex").toInt(), 1);
}

void tst_SettingsWindowFeatureGating::recordingRateFollowsExternalChanges()
{
    auto& recording = RecordingSettingsManager::instance();
    const int before = recording.frameRate();
    const auto restore = qScopeGuard([&] { recording.setFrameRate(before); });
    recording.setFrameRate(30);
    SnapTray::SettingsBackend backend;
    QQmlEngine engine;
    engine.rootContext()->setContextProperty("settingsBackend", &backend);
    QQmlComponent component(&engine, QUrl("qrc:/SnapTrayQml/settings/RecordingSettings.qml"));
    std::unique_ptr<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QQuickItem* rate = nullptr;
    for (auto* row : root->findChildren<QQuickItem*>()) {
        if (row->property("resetKey").toString() == "recordingFrameRate") {
            rate = row;
            break;
        }
    }
    QVERIFY(rate);
    QCOMPARE(rate->property("currentValue").toInt(), 30);
    auto* control = rate->findChild<QQuickItem*>("settingsComboControl");
    QVERIFY(control);
    const int original = rate->property("currentIndex").toInt();
    recording.setFrameRate(60);
    backend.refreshSettings();
    QCOMPARE(rate->property("currentValue").toInt(), 60);
    QVERIFY(control->property("displayText").toString().contains("60"));
    recording.setFrameRate(24);
    backend.refreshSettings();
    QCOMPARE(rate->property("currentValue").toInt(), 24);
    QVERIFY(control->property("displayText").toString().contains("24"));
    QVERIFY(QMetaObject::invokeMethod(rate, "activated", Q_ARG(int, original)));
    QCOMPARE(recording.frameRate(), 30);
}

void tst_SettingsWindowFeatureGating::recordingModeFollowsTheSetup()
{
    // #193: the recording setup can switch the mode while the (kept)
    // settings window is closed; showing it again re-reads it.
    auto& recording = RecordingSettingsManager::instance();
    const bool before = recording.showPreview();
    auto restore = qScopeGuard([&recording, before] { recording.setShowPreview(before); });
    recording.setShowPreview(true);
    SnapTray::SettingsBackend backend;
    if (backend.recordingDirectMp4Only()) QSKIP("This platform records direct MP4 only");
    QVERIFY(backend.recordingShowPreview());
    QSignalSpy changed(&backend, &SnapTray::SettingsBackend::recordingShowPreviewChanged);
    recording.setShowPreview(false); // what the setup does
    backend.refreshRecordingMode();
    QCOMPARE(changed.count(), 1);
    QVERIFY(!backend.recordingShowPreview());
    backend.refreshRecordingMode(); // unchanged: no signal
    QCOMPARE(changed.count(), 1);
}

void tst_SettingsWindowFeatureGating::recordingSegmentsFollowBackendAndFocus()
{
    SnapTray::SettingsBackend backend;
    if (!backend.recordingSupported() || backend.recordingDirectMp4Only())
        QSKIP("Recording mode cannot be changed on this platform");
    const bool preview = backend.recordingShowPreview();
    const int format = backend.recordingOutputFormat();
    const auto restore = qScopeGuard([&] {
        backend.setRecordingShowPreview(preview);
        backend.setRecordingOutputFormat(format);
    });
    backend.setRecordingShowPreview(true);
    backend.setRecordingOutputFormat(0);
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(860, 560)));
    auto* root = view.rootObject();
    QVERIFY(QMetaObject::invokeMethod(root, "revealSetting", Q_ARG(QVariant, "recording"),
                                      Q_ARG(QVariant, "recordingShowPreview")));
    QQuickItem* edit = nullptr;
    QTRY_VERIFY((edit = findItem(root, "settingsRecordingModeOption0")));
    auto* quick = findItem(root, "settingsRecordingModeOption1");
    auto* mode = findItem(root, "settingsRecordingMode");
    auto* webp = findItem(root, "settingsRecordingFormatOption2");
    QVERIFY(quick && mode && webp);
    QTRY_VERIFY(edit->hasActiveFocus());
    auto* accessible = QAccessible::queryAccessibleInterface(edit);
    QVERIFY(accessible);
    QCOMPARE(accessible->role(), QAccessible::RadioButton);
    QVERIFY(accessible->state().checked);
    QSignalSpy changed(&backend, &SnapTray::SettingsBackend::recordingShowPreviewChanged);
    QTest::keyClick(&view, Qt::Key_Right);
    QTRY_VERIFY(quick->hasActiveFocus());
    QCOMPARE(changed.count(), 1);
    QVERIFY(!backend.recordingShowPreview());
    QVERIFY(!accessible->state().checked);
    QTest::keyClick(&view, Qt::Key_Return);
    QCOMPARE(changed.count(), 1);
    auto* reset = findItem(mode, "settingsResetButton");
    QVERIFY(reset && reset->isVisible());
    reset->forceActiveFocus();
    QTest::keyClick(&view, Qt::Key_Space);
    QTRY_VERIFY(edit->hasActiveFocus());
    QVERIFY(!reset->isVisible());
    QCOMPARE(changed.count(), 2);
    QVERIFY(backend.recordingShowPreview());
    RecordingSettingsManager::instance().setShowPreview(false);
    backend.refreshRecordingMode();
    QTRY_VERIFY(quick->property("selected").toBool());
    QTRY_VERIFY(quick->hasActiveFocus());
    QVERIFY(!edit->activeFocusOnTab());
    QCOMPARE(changed.count(), 3);
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                      webp->mapToScene(webp->boundingRect().center()).toPoint());
    QTRY_COMPARE(backend.recordingOutputFormat(), 2);
    QVERIFY(!backend.recordingShowPreview());
}

void tst_SettingsWindowFeatureGating::sidebarArrowKeysCrossTheDivider()
{
    // Down from Hotkeys opens Updates past the divider; Up comes back.
    const auto restorePrompt = suppressPrintScreenPrompt();
    SnapTray::SettingsBackend backend;
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    view.requestActivate();
    QTest::qWaitForWindowActive(&view);
    QQuickItem* root = view.rootObject();

    const auto pageShown = [root](const QString& key) {
        auto* loader = root->findChild<QObject*>(QStringLiteral("settingsPageLoader_") + key);
        return loader && loader->property("visible").toBool();
    };
    QVERIFY(selectPage(root, QStringLiteral("hotkeys")) == true);
    QQuickItem* hotkeys = nullptr;
    QTRY_VERIFY((hotkeys = findItem(root, QStringLiteral("settingsSidebarItem_hotkeys"))) != nullptr);
    hotkeys->forceActiveFocus();
    QTRY_VERIFY(hotkeys->hasActiveFocus());

    QTest::keyClick(&view, Qt::Key_Down);
    QTRY_VERIFY(pageShown(QStringLiteral("updates")));
    QQuickItem* updates = findItem(root, QStringLiteral("settingsSidebarItem_updates"));
    QVERIFY(updates);
    QTRY_VERIFY(updates->hasActiveFocus());

    QTest::keyClick(&view, Qt::Key_Up);
    QTRY_VERIFY(pageShown(QStringLiteral("hotkeys")));
    QTRY_VERIFY(hotkeys->hasActiveFocus());
}

void tst_SettingsWindowFeatureGating::settingsButtonParticipatesInTabNavigation()
{
    // Buttons participate when the platform allows Tab to visit all controls.
    auto* hints = QGuiApplication::styleHints();
    const auto previous = hints->tabFocusBehavior();
    const auto restore = qScopeGuard([hints, previous] { hints->setTabFocusBehavior(previous); });
    hints->setTabFocusBehavior(Qt::TabFocusAllControls);
    QQuickView view;
    view.engine()->addImportPath("qrc:/");
    QQmlComponent component(view.engine(), QUrl("qrc:/SnapTrayQml/controls/SettingsButton.qml"));
    QQuickItem first(view.contentItem());
    first.setActiveFocusOnTab(true);
    std::unique_ptr<QObject> object(component.create());
    auto* button = qobject_cast<QQuickItem*>(object.get());
    QVERIFY2(button, qPrintable(component.errorString()));
    button->setParentItem(view.contentItem());
    QQuickItem last(view.contentItem());
    last.setActiveFocusOnTab(true);
    QCOMPARE(first.nextItemInFocusChain(), button);
    QCOMPARE(last.nextItemInFocusChain(false), button);
    button->setEnabled(false);
    QCOMPARE(first.nextItemInFocusChain(), &last);
}

// #238: VoiceOver read the sidebar entries as menu items without a state, and
// its press action did nothing, so pages could not be switched. They are page
// tabs now: the open page reads as checked and press opens the page.
void tst_SettingsWindowFeatureGating::sidebarPagesArePageTabsForScreenReaders()
{
    SnapTray::SettingsBackend backend;
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    QQuickItem* root = view.rootObject();
    const auto pageShown = [root](const QString& key) {
        auto* loader = root->findChild<QObject*>(QStringLiteral("settingsPageLoader_") + key);
        return loader && loader->property("visible").toBool();
    };
    QVERIFY(selectPage(root, QStringLiteral("general")).has_value());
    QQuickItem* general = nullptr;
    QQuickItem* capture = nullptr;
    QTRY_VERIFY((general = findItem(root, QStringLiteral("settingsSidebarItem_general"))) != nullptr);
    QTRY_VERIFY((capture = findItem(root, QStringLiteral("settingsSidebarItem_capture"))) != nullptr);
    QAccessibleInterface* generalTab = QAccessible::queryAccessibleInterface(general);
    QAccessibleInterface* captureTab = QAccessible::queryAccessibleInterface(capture);
    QVERIFY(generalTab && captureTab);
    QCOMPARE(generalTab->role(), QAccessible::PageTab);
    QVERIFY(!generalTab->text(QAccessible::Name).isEmpty());
    QVERIFY(generalTab->state().checkable);
    QTRY_VERIFY(generalTab->state().checked);
    QVERIFY(!captureTab->state().checked);

    QVERIFY(captureTab->actionInterface());
    captureTab->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
    QTRY_VERIFY(pageShown(QStringLiteral("capture")));
    QTRY_VERIFY(captureTab->state().checked);
    QVERIFY(!generalTab->state().checked);
}

// #238: VoiceOver could not tell repeated buttons apart: two "Open Settings"
// (General), two "Browse..." (Saving), and Edit/Clear/Reset on every hotkey
// row. On every page, each button and drop-down has its own name. (HotkeyManager
// is not initialised here, so the hotkey rows are checked in the AX audit.)
void tst_SettingsWindowFeatureGating::settingsControlsHaveDistinctNames()
{
    const auto restorePrompt = suppressPrintScreenPrompt();
    SnapTray::SettingsBackend backend;
    QQuickView view;
    QVERIFY(showPage(view, backend, QStringLiteral("SettingsWindow"), QSize(900, 560)));
    QQuickItem* root = view.rootObject();

    QStringList duplicates;
    for (const QString& key : {QStringLiteral("general"), QStringLiteral("capture"),
                               QStringLiteral("pins"), QStringLiteral("recording"),
                               QStringLiteral("saving"), QStringLiteral("ocr"),
                               QStringLiteral("hotkeys"), QStringLiteral("updates")}) {
        const auto opened = selectPage(root, key);
        QVERIFY(opened.has_value());
        if (!*opened) continue; // a page this platform does not show
        auto* loader = root->findChild<QQuickItem*>(QStringLiteral("settingsPageLoader_") + key);
        QVERIFY(loader);
        QTRY_VERIFY(loader->isVisible() && !loader->childItems().isEmpty());
        QTest::qWait(50);
        QHash<QString, int> seen;
        QList<QQuickItem*> pending{loader};
        while (!pending.isEmpty()) {
            QQuickItem* node = pending.takeLast();
            if (!node->isVisible()) continue;
            pending.append(node->childItems());
            QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(node);
            if (!accessible) continue;
            const QAccessible::Role role = accessible->role();
            if (role != QAccessible::Button && role != QAccessible::ComboBox) continue;
            const QString name = accessible->text(QAccessible::Name);
            if (++seen[name] == 2) duplicates << key + QStringLiteral(": ") + name;
        }
    }
    QVERIFY2(duplicates.isEmpty(), qPrintable(duplicates.join(QLatin1String("\n"))));
}

QTEST_MAIN(tst_SettingsWindowFeatureGating)
#include "tst_SettingsWindowFeatureGating.moc"

void tst_SettingsWindowFeatureGating::cliOperationCompletionRestoresControls()
{
    QQmlEngine engine;
    SnapTray::SettingsBackend backend;
    const std::unique_ptr<QObject> root = createPage(engine, backend, QStringLiteral("GeneralSettings"));
    QVERIFY(root);
    auto* row = root->findChild<QObject*>(QStringLiteral("cliInstallationRow"));
    auto* error = root->findChild<QObject*>(QStringLiteral("cliInstallationError"));
    QVERIFY(row && error);
    QVERIFY(row->setProperty("busy", true));
    emit backend.cliOperationFinished(false, QStringLiteral("Permission denied"));
    QVERIFY(!row->property("busy").toBool());
    QCOMPARE(error->property("text").toString(), QStringLiteral("Permission denied"));
    QVERIFY(row->setProperty("busy", true));
    emit backend.cliOperationFinished(true, QString());
    QVERIFY(!row->property("busy").toBool());
    QVERIFY(error->property("text").toString().isEmpty());
}

void tst_SettingsWindowFeatureGating::recordingAudioFollowsTheSetup()
{
    auto& recording = RecordingSettingsManager::instance();
    recording.setAudioEnabled(false);
    recording.setAudioSource(1);
    recording.setAudioDevice(QString());
    recording.setShowSetupBeforeRecording(true);
    SnapTray::SettingsBackend backend;
    if (backend.recordingDirectMp4Only()) QSKIP("No audio setup on this platform");
    SnapTray::ScreenPickerViewModel setup;
    setup.setMicrophoneEnabled(true);
    setup.setSelectedDevice(QStringLiteral("test-device"));
    setup.setShowSetupBeforeRecording(false);
    QSignalSpy enabled(&backend, &SnapTray::SettingsBackend::recordingAudioEnabledChanged);
    QSignalSpy source(&backend, &SnapTray::SettingsBackend::recordingAudioSourceChanged);
    QSignalSpy device(&backend, &SnapTray::SettingsBackend::recordingAudioDeviceChanged);
    QSignalSpy showSetup(&backend, &SnapTray::SettingsBackend::recordingShowSetupChanged);
    backend.refreshRecordingMode();
    QVERIFY(backend.recordingAudioEnabled());
    QCOMPARE(backend.recordingAudioSource(), 0);
    QCOMPARE(backend.recordingAudioDevice(), QStringLiteral("test-device"));
    QVERIFY(!backend.recordingShowSetup());
    backend.refreshRecordingMode();
    QCOMPARE(enabled.count(), 1);
    QCOMPARE(source.count(), 1);
    QCOMPARE(device.count(), 1);
    QCOMPARE(showSetup.count(), 1);
    backend.setRecordingAudioEnabled(false);
    QVERIFY(!recording.audioEnabled());
}
