// Screenshots of the task-grouped Settings window and the Beautify panel
// (#227), for docs/developer/ui-design-guidelines.md. Runs only when its
// variables are set:
//   SNAPTRAY_SETTINGS_DESIGN_DIR    screenshots
//   SNAPTRAY_SETTINGS_SAVING_PINS_ONLY   omit Capture and toolbar customization screenshots
//   SNAPTRAY_BEAUTIFY_MATRIX       wide, compact, image and saved style states only
//   SNAPTRAY_SETTINGS_MATRIX        all supported pages at minimum and enlarged sizes
//   SNAPTRAY_SETTINGS_TRANSLATION   a .qm to load (language added to the names)
#include <QtTest>
#include <QFileInfo>
#include <QPainter>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQmlEngine>
#include <QQmlPropertyMap>
#include <QQuickItem>
#include <QQuickView>
#include <QScopeGuard>
#include <QTranslator>
#include <QtQml/qqmlextensionplugin.h>

#include "ToolbarStyle.h"
#include "qml/BeautifyPanelBackend.h"
#include "qml/QmlBeautifyPanel.h"
#include "qml/QmlOverlayManager.h"
#include "qml/SettingsBackend.h"
#include "settings/Settings.h"
#include "sync/DeviceSyncController.h"
#include "ui/DesignSystem.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

QPixmap demoScreenshot()
{
    QImage image(QSize(960, 600), QImage::Format_ARGB32_Premultiplied);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(image.rect(), QColor("#fbfbfd"));
    p.fillRect(QRect(0, 0, image.width(), 48), QColor("#5b6cff"));
    p.setPen(Qt::white);
    QFont font = p.font();
    font.setPixelSize(22);
    font.setBold(true);
    p.setFont(font);
    p.drawText(QRect(24, 0, image.width(), 48), Qt::AlignVCenter, QStringLiteral("Release checklist"));
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 9; ++i) {
        p.setBrush(QColor("#d1d4dc"));
        p.drawRoundedRect(QRectF(24, 80 + i * 52, image.width() * (0.4 + 0.07 * (i % 4)), 18), 9, 9);
    }
    p.setBrush(QColor("#c7cdfd"));
    p.drawRoundedRect(QRectF(600, 96, 320, 260), 14, 14);
    return QPixmap::fromImage(image);
}

void setTheme(bool dark)
{
    ToolbarStyleConfig::saveStyle(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light);
    DesignSystem::instance().refreshTheme();
}

} // namespace

class tst_SettingsEvidence : public QObject
{
    Q_OBJECT

private slots:
    void screenshots_data();
    void screenshots();
};

void tst_SettingsEvidence::screenshots_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void tst_SettingsEvidence::screenshots()
{
    const QString out = qEnvironmentVariable("SNAPTRAY_SETTINGS_DESIGN_DIR");
    if (out.isEmpty()) QSKIP("Set SNAPTRAY_SETTINGS_DESIGN_DIR to capture Settings and Beautify screenshots");
    QFETCH(bool, dark);
    QString suffix = dark ? QStringLiteral("dark") : QStringLiteral("light");
    QTranslator translator;
    const QString qm = qEnvironmentVariable("SNAPTRAY_SETTINGS_TRANSLATION");
    if (!qm.isEmpty()) {
        QVERIFY2(translator.load(qm), qPrintable(qm));
        QCoreApplication::installTranslator(&translator);
        suffix += QLatin1Char('-') + QFileInfo(qm).completeBaseName().section(QLatin1Char('_'), 1);
    }
    auto removeTranslator = qScopeGuard([&translator] { QCoreApplication::removeTranslator(&translator); });
    const auto savedStyle = ToolbarStyleConfig::loadStyle();
    auto restoreStyle = qScopeGuard([savedStyle] {
        ToolbarStyleConfig::saveStyle(savedStyle);
        DesignSystem::instance().refreshTheme();
    });
    setTheme(dark);
    const auto save = [&](QWindow* window, const QString& name) {
        auto* view = qobject_cast<QQuickView*>(window);
        QVERIFY(view);
        // Keep the real pointer off the sidebar so no item looks hovered.
        QTest::mouseMove(view, QPoint(view->width() - 4, view->height() - 4));
        QTest::qWait(700); // sidebar and switch animations settle
        const QImage image = view->grabWindow();
        QVERIFY(!image.isNull());
        QVERIFY(image.save(QDir(out).filePath(name + QLatin1Char('-') + suffix + QStringLiteral(".png"))));
    };

    if (qEnvironmentVariableIsSet("SNAPTRAY_BEAUTIFY_MATRIX")) {
        SnapTray::QmlBeautifyPanel panel;
        const QString path = QFINDTESTDATA("../../src/qml/settings/PreviewLake.jpg");
        QPixmap source(path);
        QVERIFY(!source.isNull());
        panel.setSettings(BeautifySettings{});
        panel.setSourcePixmap(source);
        panel.showNear(QRect(80, 80, 300, 200));
        QVERIFY(QTest::qWaitForWindowExposed(panel.window()));
        auto* view = qobject_cast<QQuickView*>(panel.window());
        auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
        QVERIFY(view && view->rootObject() && backend);
        auto* root = view->rootObject();
        auto* scroll = root->findChild<QQuickItem*>("beautifyPanelScroller");
        QVERIFY(scroll);
        const auto layout = [&](int width, int height) {
            root->setProperty("maxWidth", width);
            root->setProperty("maxHeight", height);
            QTRY_COMPARE(view->size(), root->size().toSize());
        };
        const auto end = [&] {
            QTest::qWait(150);
            scroll->setProperty("contentY", scroll->property("contentHeight").toReal() - scroll->height());
        };
        layout(1120, 740);
        backend->applyPreset(2);
        save(view, "01-standard");
        backend->setBorderEnabled(true);
        backend->setAspectRatio(int(BeautifyAspectRatio::Wide_4_3));
        backend->setAlignment(8);
        root->setProperty("customizeExpanded", true);
        end();
        save(view, "02-alignment");
        backend->setPadding(48);
        backend->setCornerRadius(16);
        backend->setBackgroundType(int(BeautifyBackgroundType::RadialGradient));
        save(view, "03-radial");
        root->setProperty("customizeExpanded", false);
        layout(360, 760);
        save(view, "04-compact");
        layout(360, 560);
        root->setProperty("customizeExpanded", true);
        end();
        save(view, "05-short");
        layout(1120, 740);
        root->setProperty("customizeExpanded", false);
        backend->setBackgroundType(int(BeautifyBackgroundType::Transparent));
        save(view, "06-transparent");
        auto look = backend->settings();
        look.backgroundType = BeautifyBackgroundType::Image;
        look.backgroundImagePath = QStringLiteral("missing.png");
        panel.setSourcePixmap(demoScreenshot());
        panel.setSettings(look);
        save(view, "07-missing");
        QFile asset(path);
        QVERIFY(asset.open(QIODevice::ReadOnly));
        look.historyBackgroundPath = QStringLiteral("history.image");
        look.backgroundImageData = asset.readAll();
        panel.setSettings(look);
        QTRY_VERIFY(backend->imageReady());
        save(view, "08-snapshot");
        look.backgroundImagePath = path;
        backend->previewFile(look);
        QTRY_VERIFY(backend->imageReady());
        save(view, "09-replace");
        backend->finishReplacement(true);
        panel.setSettings(BeautifySettings{});
        panel.setSourcePixmap(source);
        backend->applyPreset(2);
        for (int i = 0; i < 8; ++i) {
            backend->setPadding(28 + i * 4);
            QVERIFY(backend->saveCustomStyle(QStringLiteral("Studio %1").arg(i + 1)));
        }
        const auto clearStyles = qScopeGuard([backend] {
            for (int i = 7; i >= 0; --i) backend->deleteCustomStyle(i);
        });
        save(view, "10-saved");
        const auto update = [root] {
            QVERIFY(QMetaObject::invokeMethod(root, "requestUpdate",
                Q_ARG(QVariant, QStringLiteral("Studio 2")), Q_ARG(QVariant, 1)));
        };
        update();
        save(view, "11-confirm");
        QVERIFY(backend->renameCustomStyle(0, "Travel"));
        QVERIFY(QMetaObject::invokeMethod(root, "applyUpdate"));
        QVERIFY(root->property("stale").toBool());
        save(view, "12-stale");
        return;
    }

    // Settings: the same view setup as QmlSettingsWindow, without its window chrome.
    {
        // Include the send icon without starting a network service.
        QQmlPropertyMap sync;
        sync.insert("enabled", true);
        sync.insert("running", false);
        sync.insert("startErrorMessage", QString());
        sync.insert("autoCopyToClipboard", false);
        sync.insert("receiveMinuteChoices", SnapTray::DeviceSyncController::receiveMinuteChoices());
        sync.insert("receivedFolder", QStringLiteral("/Demo/Received"));
        sync.insert("connectAnswerTimeoutMs", SnapTray::DeviceSyncController::connectAnswerTimeoutMs());
        SnapTray::SettingsBackend::registerDeviceSync(&sync);
        const auto unregister = qScopeGuard([] { SnapTray::SettingsBackend::registerDeviceSync(nullptr); });
        SnapTray::SettingsBackend backend;
        // Keep local account names out of the generated screenshots.
        backend.setScreenshotPath(QStringLiteral("/Demo/Projects/Release checklist/Design review/Screenshots"));
        backend.setRecordingPath(QStringLiteral("/Demo/Projects/Release checklist/Design review/Recordings"));
        QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        view.rootContext()->setContextProperty(QStringLiteral("settingsBackend"), &backend);
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.setSource(QUrl(QStringLiteral("qrc:/SnapTrayQml/settings/SettingsWindow.qml")));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.resize(1000, 680);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QObject* root = view.rootObject();
        const auto page = [&](const QString& key, QSize size, const QString& name, bool toEnd = false) {
            QVariant opened;
            QVERIFY(QMetaObject::invokeMethod(root, "selectPage", Q_RETURN_ARG(QVariant, opened),
                                              Q_ARG(QVariant, key)));
            QVERIFY(opened.toBool());
            view.resize(size);
            QTRY_COMPARE(view.size(), size);
            if (toEnd) {
                auto* loader = root->findChild<QObject*>(QStringLiteral("settingsPageLoader_") + key);
                QVERIFY(loader);
                QObject* flickable = nullptr;
                QTRY_VERIFY((flickable = loader->property("item").value<QObject*>()) != nullptr);
                QTRY_VERIFY(flickable->property("contentHeight").toReal() > flickable->property("height").toReal());
                QTest::qWait(400); // the page finishes laying out before scrolling to its end
                flickable->setProperty("contentY", flickable->property("contentHeight").toReal()
                                                       - flickable->property("height").toReal());
            }
            save(&view, name);
        };
        if (qEnvironmentVariableIsSet("SNAPTRAY_SETTINGS_MATRIX")) {
            // No native Print Screen conflict prompt in the isolated test profile.
            SnapTray::getSettings().setValue("hotkeys/ignorePrintScreenSnippingPrompt", true);
            for (const auto& key : root->property("pageKeys").toStringList()) {
                QVariant opened;
                QVERIFY(QMetaObject::invokeMethod(root, "selectPage", Q_RETURN_ARG(QVariant, opened),
                                                  Q_ARG(QVariant, key)));
                if (!opened.toBool()) continue;
                auto* loader = root->findChild<QQuickItem*>("settingsPageLoader_" + key);
                QVERIFY(loader);
                QTRY_VERIFY(loader->isVisible() && !loader->childItems().isEmpty());
                for (QSize size : {QSize(860, 560), QSize(1100, 720)}) {
                    view.resize(size);
                    QTRY_COMPARE(view.size(), size);
                    QTRY_VERIFY(loader->width() > 0 && loader->width() <= size.width());
                    save(&view, key + "-" + QString::number(size.width()));
                    const auto* pageItem = loader->childItems().first();
                    if (pageItem->property("contentWidth").isValid())
                        QVERIFY(pageItem->property("contentWidth").toReal() <= loader->width() + 1);
                }
            }
            return;
        }
        const bool savingAndPinsOnly = qEnvironmentVariableIsSet("SNAPTRAY_SETTINGS_SAVING_PINS_ONLY");
        if (!savingAndPinsOnly)
            page(QStringLiteral("capture"), QSize(1000, 680), QStringLiteral("01-settings-capture"));
        QTemporaryDir sampleDir;
        QVERIFY(sampleDir.isValid());
        const auto logo = sampleDir.filePath("SnapTray.png");
        QVERIFY(QImage(":/icons/icons/snaptray.png").scaledToWidth(160, Qt::SmoothTransformation).save(logo));
        backend.setWatermarkImagePath(logo);
        backend.setWatermarkEnabled(true);
        backend.setWatermarkOpacity(70);
        page(QStringLiteral("saving"), QSize(1000, 740), QStringLiteral("02-settings-saving"));
        backend.setPinDefaultOpacity(80);
        page(QStringLiteral("pins"), QSize(860, 560), QStringLiteral("03-settings-pins-minimum"));

        if (!savingAndPinsOnly) {
            auto* pinPage = root->findChild<QObject*>("settingsPageLoader_pins");
            QVERIFY(pinPage);
            auto* editor = pinPage->findChild<QObject*>("toolbarEditor");
            QVERIFY(editor);
            for (const auto* key : {"Eraser", "StepBadge", "EmojiSticker", "CutOut", "Measure", "LiveText",
                                    "QRCode", "SendToDevice", "Done"})
                backend.setToolVisible(true, QString::fromLatin1(key), false);
            if (auto* flick = pinPage->property("item").value<QObject*>())
                flick->setProperty("contentY", flick->property("contentHeight").toReal() - view.height());
            save(&view, "toolbar-pins");
            QVERIFY(QMetaObject::invokeMethod(editor, "open"));
            QTRY_VERIFY(editor->property("opened").toBool());
            save(&view, "customizer-minimum");
            view.resize(1000, 760);
            save(&view, "customizer");
            QVERIFY(QMetaObject::invokeMethod(editor, "close"));
            QTRY_VERIFY(!editor->property("visible").toBool());
            backend.resetToolbar(true);
            page(QStringLiteral("capture"), QSize(860, 560), QStringLiteral("toolbar-capture"), true);
            auto* capturePage = root->findChild<QObject*>("settingsPageLoader_capture");
            QVERIFY(capturePage);
            auto* captureEditor = capturePage->findChild<QObject*>("toolbarEditor");
            QVERIFY(captureEditor && QMetaObject::invokeMethod(captureEditor, "open"));
            QTRY_VERIFY(captureEditor->property("opened").toBool());
            save(&view, "customizer-capture");
            QVERIFY(QMetaObject::invokeMethod(captureEditor, "close"));
            QTRY_VERIFY(!captureEditor->property("visible").toBool());
        }

        // Search: "watermark", the Opacity result opened, changed from its default.
        const int savedOpacity = backend.watermarkOpacity();
        auto restoreOpacity = qScopeGuard([&backend, savedOpacity] { backend.setWatermarkOpacity(savedOpacity); });
        backend.setWatermarkOpacity(70);
        view.resize(1000, 680);
        QTRY_COMPARE(view.size(), QSize(1000, 680));
        auto* input = root->findChild<QQuickItem*>("settingsSearchInput");
        auto* results = root->findChild<QQuickItem*>("settingsSearchResults");
        QVERIFY(input && results);
        input->forceActiveFocus();
        input->setProperty("text", QStringLiteral("watermark"));
        QQmlExpression opacityIndex(QQmlEngine::contextForObject(root), root,
            QStringLiteral("sidebar.searchResults.findIndex(r => r.target === 'watermarkOpacity')"));
        const int index = opacityIndex.evaluate().toInt();
        QVERIFY2(!opacityIndex.hasError(), qPrintable(opacityIndex.error().toString()));
        QVERIFY(index > 0);
        for (int i = 0; i < index; ++i)
            QTest::keyClick(&view, Qt::Key_Down);
        QTest::keyClick(&view, Qt::Key_Return);
        QCOMPARE(results->property("currentIndex").toInt(), index);
        QTRY_VERIFY(view.activeFocusItem() && view.activeFocusItem()->objectName() == "settingsSliderInput");
        QTest::qWait(250); // scrolled, highlight still on
        auto* viewPtr = &view;
        QTest::mouseMove(viewPtr, QPoint(view.width() - 4, view.height() - 4));
        const QImage searchShot = view.grabWindow();
        QVERIFY(searchShot.save(QDir(out).filePath(QStringLiteral("06-settings-search-") + suffix + QStringLiteral(".png"))));
        input->setProperty("text", QString());
    }

    // Beautify: collapsed, then with Customize open.
    {
        SnapTray::QmlBeautifyPanel panel;
        panel.setSettings(BeautifySettings{});
        panel.setSourcePixmap(demoScreenshot());
        panel.showNear(QRect(80, 80, 300, 200));
        QVERIFY(QTest::qWaitForWindowExposed(panel.window()));
        auto* view = qobject_cast<QQuickView*>(panel.window());
        QVERIFY(view && view->rootObject());
        save(view, QStringLiteral("04-beautify-styles"));

        auto* backend = panel.findChild<SnapTray::BeautifyPanelBackend*>();
        QVERIFY(backend);
        backend->applyStyle(2);
        backend->applyPreset(2);
        view->rootObject()->setProperty("customizeExpanded", true);
        QTRY_COMPARE(qreal(view->height()), view->rootObject()->height());
        save(view, QStringLiteral("05-beautify-customize"));
        view->rootObject()->setProperty("customizeExpanded", false);

        // Saved styles (kept only for the screenshot).
        auto settings = SnapTray::getSettings();
        const QVariant savedStyles = settings.value(QStringLiteral("beautify/customStyles"));
        auto restoreStyles = qScopeGuard([savedStyles] {
            auto s = SnapTray::getSettings();
            if (savedStyles.isValid())
                s.setValue(QStringLiteral("beautify/customStyles"), savedStyles);
            else
                s.remove(QStringLiteral("beautify/customStyles"));
        });
        backend->applyPreset(4);
        backend->applyStyle(0);
        QVERIFY(backend->saveCustomStyle(QStringLiteral("Release notes")));
        backend->applyPreset(1);
        backend->applyStyle(3);
        backend->setAspectRatio(static_cast<int>(BeautifyAspectRatio::Wide_16_9));
        QVERIFY(backend->saveCustomStyle(QStringLiteral("Slides")));
        backend->applyPreset(0);
        backend->applyStyle(1);
        save(view, QStringLiteral("07-beautify-saved"));
        backend->deleteCustomStyle(1);
        backend->deleteCustomStyle(0);
    }
}

QTEST_MAIN(tst_SettingsEvidence)
#include "tst_SettingsEvidence.moc"
