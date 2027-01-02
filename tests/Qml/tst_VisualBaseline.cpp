#include "VisualContrast.h"
#include "../ClipboardTestIsolation.h"
#include <QtTest>
#include <QApplication>
#include <QClipboard>
#include "qml/OCRResultViewModel.h"
#include "qml/QRCodeResultViewModel.h"
#include "detection/OCRTypes.h"
#include <QQuickView>
#include <QQuickItem>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QTextLayout>
#include <QtQml/qqmlextensionplugin.h>
#include "qml/QmlOverlayManager.h"
#include "qml/PinHoverBarViewModel.h"
#include "settings/Settings.h"
#include "ToolbarStyle.h"
#include "ui/DesignSystem.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

class VisualBaseline : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        if (qEnvironmentVariableIntValue("SNAPTRAY_STRICT_GLYPHS"))
            QTest::failOnWarning(QRegularExpression("Missing baseline font"));
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == "offscreen") {
            const QDir fonts(qEnvironmentVariable("WINDIR") + "/Fonts");
            for (const QString file : {"segoeui.ttf", "seguisym.ttf", "msjh.ttc"}) {
                if (QFontDatabase::addApplicationFont(fonts.filePath(file)) < 0)
                    qWarning() << "Missing baseline font" << file;
            }
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Common, "Segoe UI Symbol");
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Han, "Segoe UI Symbol");
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Han, "Microsoft JhengHei");
            QApplication::setFont(QFont("Segoe UI"));
        }
#endif
    }

    void keyboardActivation()
    {
        for (bool stop : {false, true}) {
            QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
            view.setSource(QUrl(stop ? "qrc:/SnapTrayQml/recording/RecordingControlBar.qml"
                                     : "qrc:/SnapTrayQml/components/ToolbarButton.qml"));
            QCOMPARE(view.status(), QQuickView::Ready);
            auto* root = view.rootObject();
            auto* control = stop ? root->findChild<QQuickItem*>("stopButton") : root;
            QVERIFY(control);
            QSignalSpy activated(root, stop ? SIGNAL(stopRequested()) : SIGNAL(clicked(int)));
            QVERIFY(activated.isValid());
            view.show();
            if (stop) {
                auto* label = root->findChild<QQuickItem*>("durationLabel");
                QVERIFY(label);
                root->setProperty("preparingStatus", QString(100, 'W'));
                root->setProperty("isPreparing", true);
                QTRY_VERIFY(label->property("truncated").toBool());
                QSignalSpy hovered(root, SIGNAL(buttonHovered(int,double,double,double,double)));
                QTest::mouseMove(&view, label->mapToScene(label->boundingRect().center()).toPoint());
                QTRY_VERIFY(!hovered.isEmpty());
                QCOMPARE(hovered.first().first(), root->property("preparingLabelId"));
            }
            for (bool disabled : {true, false}) {
                QVERIFY(root->setProperty(stop ? "isPreparing" : "isDisabled", disabled));
                QCOMPARE(control->isEnabled(), !disabled);
                control->forceActiveFocus();
                for (auto key : {Qt::Key_Space, Qt::Key_Return, Qt::Key_Enter}) {
                    QKeyEvent repeated(QEvent::KeyPress, key, Qt::NoModifier, {}, true);
                    QCoreApplication::sendEvent(&view, &repeated);
                    QCOMPARE(activated.size(), 0);
                    QTest::keyClick(&view, key);
                    QCOMPARE(activated.size(), disabled ? 0 : 1);
                    activated.clear();
                }
            }
        }
    }

    void qrPreservesRawText()
    {
        REQUIRE_ISOLATED_QT_CLIPBOARD();
        QRCodeResultViewModel model;
        const QString payload = QStringLiteral("BEGIN:VCARD\r\nFN:Snap\u00a0Tray\r\nEND:VCARD");
        model.setResult(payload, "QR_CODE");
        QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        view.setInitialProperties({{"viewModel", QVariant::fromValue(&model)}});
        view.setSource(QUrl("qrc:/SnapTrayQml/dialogs/QRCodeResultDialog.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QCOMPARE(model.text(), payload);
        QVERIFY(!model.isEdited());
        QSignalSpy copied(&model, &QRCodeResultViewModel::textCopied);
        auto* copy = view.rootObject()->findChild<QQuickItem*>("qrCopy");
        QVERIFY(copy && QMetaObject::invokeMethod(copy, "clicked"));
        QCOMPARE(copied.size(), 1);
        QCOMPARE(copied.first().first().toString(), payload);

        model.setResult(QStringLiteral("A\r\nB"), "QR_CODE");
        QVERIFY(!model.isEdited());
        view.requestActivate();
        QTRY_VERIFY(view.isActive());
        QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&view, Qt::Key_X);
        QCOMPARE(model.text(), QStringLiteral("x"));
        QVERIFY(model.isEdited());

        auto* editor = view.activeFocusItem();
        QVERIFY(editor);
        const QString url = QStringLiteral("https://new.example");
        QGuiApplication::clipboard()->setText(url);
        QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
        QVERIFY(QMetaObject::invokeMethod(editor, "paste"));
        QCOMPARE(editor->property("text").toString(), url);
        QCOMPARE(model.text(), url);
        QVERIFY(QMetaObject::invokeMethod(editor, "undo"));
        QCOMPARE(model.text(), QStringLiteral("x"));
        QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
        QVERIFY(QMetaObject::invokeMethod(editor, "cut"));
        QVERIFY(model.text().isEmpty());
    }

    void qrPreview()
    {
        QRCodeResultViewModel model;
        model.setResult("https://example.invalid", "QR_CODE");
        QQuickView view(SnapTray::QmlOverlayManager::instance().engine(), nullptr);
        view.setInitialProperties({{"viewModel", QVariant::fromValue(&model)}});
        view.setSource(QUrl("qrc:/SnapTrayQml/dialogs/QRCodeResultDialog.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        auto* preview = view.rootObject()->findChild<QQuickItem*>("qrPreview");
        auto* copy = view.rootObject()->findChild<QQuickItem*>("qrCopy");
        QVERIFY(preview && copy);
        QVERIFY(!preview->isVisible());
        QCOMPARE(copy->property("style").toString(), QStringLiteral("primary"));
        model.generateQR();
        QTRY_VERIFY(preview->isVisible());
        model.setText("");
        QVERIFY(!preview->isVisible());
        QVERIFY(!copy->isEnabled());
    }

    void render_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("chinese");
        QTest::newRow("en-light") << false << false;
        QTest::newRow("en-dark") << true << false;
        QTest::newRow("zh_TW-light") << false << true;
        QTest::newRow("zh_TW-dark") << true << true;
    }

    void render()
    {
        QFETCH(bool, dark);
        if (qEnvironmentVariableIntValue("SNAPTRAY_STRICT_GLYPHS"))
            QTest::failOnWarning(QRegularExpression("Missing glyph|No glyph runs"));
        QFETCH(bool, chinese);
        QTranslator translator;
        if (chinese) {
            QVERIFY(translator.load("snaptray_zh_TW", BASELINE_BUILD));
            qApp->installTranslator(&translator);
        }
        const QString font = qEnvironmentVariable("SNAPTRAY_TEST_FONT", QApplication::font().family());
        QApplication::setFont(QFont(font));
        const QString sample = chinese ? QStringLiteral("文件 辨識結果 暫停") : QStringLiteral("Document OCR Paused");
        const QString glyphProbe = sample + QStringLiteral(" ▾ ⋯ ✓ ×");
        QTextLayout layout(glyphProbe, QApplication::font());
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        if (layout.glyphRuns().isEmpty())
            qWarning() << "No glyph runs for" << glyphProbe;
        for (const auto& run : layout.glyphRuns(0, -1, QTextLayout::RetrieveGlyphIndexes
                                                        | QTextLayout::RetrieveStringIndexes)) {
            const auto glyphs = run.glyphIndexes();
            const auto indices = run.stringIndexes();
            for (qsizetype i = 0; i < glyphs.size(); ++i) {
                if (glyphs[i] == 0)
                    qWarning() << "Missing glyph in" << run.rawFont().familyName()
                               << QStringLiteral("U+%1").arg(int(glyphProbe.at(indices.at(i)).unicode()),
                                                           4, 16, QChar('0'));
            }
        }

        SnapTray::getSettings().setValue("appearance/toolbarStyle",
            int(dark ? ToolbarStyleType::Dark : ToolbarStyleType::Light));
        DesignSystem::instance().refreshTheme();
        QCOMPARE(DesignSystem::instance().isDarkMode(), dark);
        const auto& theme = DesignSystem::instance();
        constexpr double minimumTextContrast = 4.5;
        for (const auto& background : {theme.backgroundPrimary(), theme.backgroundElevated()}) {
            for (const auto& text : {theme.textSecondary(), theme.textTertiary(), theme.textSuccess(),
                                     theme.textWarning(), theme.textError()}) {
                QVERIFY2(visualContrast(text, background) >= minimumTextContrast,
                         qPrintable(text.name() + " on " + background.name()));
            }
        }
        QVERIFY(visualContrast(theme.infoPanelText(), theme.infoPanelBg()) >= 4.5);
        QVERIFY(visualContrast(theme.toggleTrackOff(), theme.backgroundPrimary()) >= 3);
        QVERIFY(visualContrast(theme.toggleKnob(), theme.toggleTrackOff()) >= 3);

        auto engine = SnapTray::QmlOverlayManager::instance().engine();
        engine->retranslate();
        const QString output = qEnvironmentVariable("SNAPTRAY_BASELINE_DIR");
        if (!output.isEmpty())
            QVERIFY(QDir().mkpath(output));

        // Use the actual controls on the same opaque card used by Settings.
        {
            QQuickView view(engine, nullptr);
            QQmlComponent component(engine);
            component.setData(R"(
                import QtQuick
                import SnapTrayQml
                Rectangle {
                    width: 540
                    height: 156
                    color: ComponentTokens.settingsCard
                    Column {
                        anchors.fill: parent
                        padding: 12
                        SettingsToggle { label: "Notifications"; checked: true; objectName: "onRow" }
                        SettingsToggle { label: "Auto save"; checked: false; objectName: "offRow" }
                        SettingsSlider { label: "Volume"; value: 50 }
                    }
                }
            )", QUrl("qrc:/SnapTrayQml/SettingsContrast.qml"));
            QVERIFY2(component.isReady(), qPrintable(component.errorString()));
            view.setContent(component.url(), &component, component.create());
            QCOMPARE(view.status(), QQuickView::Ready);
            view.show();
            QVERIFY(QTest::qWaitForWindowExposed(&view));
            auto* sliderFill = view.rootObject()->findChild<QQuickItem*>("settingsSliderFill");
            QVERIFY(sliderFill && sliderFill->parentItem());
            auto* groove = sliderFill->parentItem();
            QTRY_VERIFY(groove->width() > 0 && qAbs(sliderFill->width() - groove->width() / 2) < 1);
            const QImage image = view.grabWindow();
            QVERIFY(!image.isNull());
            if (!output.isEmpty())
                QVERIFY(image.save(QDir(output).filePath(QStringLiteral("%1-controls.png").arg(QTest::currentDataTag()))));

            const auto sampleAt = [&](QQuickItem* item, qreal fraction) {
                const auto pos = item->mapToScene({item->width() * fraction, item->height() / 2});
                const auto point = (pos * image.devicePixelRatio()).toPoint();
                const auto color = image.pixelColor(point);
                qInfo() << "Settings sample" << point << color.name();
                return color;
            };
            constexpr double minimumControlContrast = 3.0;
            const QColor surface = image.pixelColor(2, 2);
            for (const auto* name : {"onRow", "offRow"}) {
                auto* row = view.rootObject()->findChild<QQuickItem*>(name);
                QVERIFY(row);
                auto* track = row->findChild<QQuickItem*>("settingsToggleTrack");
                auto* knob = row->findChild<QQuickItem*>("settingsToggleKnob");
                QVERIFY(track && knob);
                const QColor fill = sampleAt(track, row->property("checked").toBool() ? 0.25 : 0.75);
                QVERIFY(visualContrast(fill, surface) >= minimumControlContrast);
                QVERIFY(visualContrast(sampleAt(knob, 0.5), fill) >= minimumControlContrast);
            }
            const auto fill = sampleAt(groove, 0.25);
            const auto remaining = sampleAt(groove, 0.75);
            QVERIFY(visualContrast(fill, remaining) >= minimumControlContrast);
            QVERIFY(visualContrast(fill, surface) >= minimumControlContrast);
        }

        // Check the rendered copy action, including both sides of its feedback state.
        {
            QRCodeResultViewModel model;
            model.setResult("SnapTray", "QR_CODE");
            QQuickView view(engine, nullptr);
            view.setInitialProperties({{"viewModel", QVariant::fromValue(&model)}});
            view.setSource(QUrl("qrc:/SnapTrayQml/dialogs/QRCodeResultDialog.qml"));
            QCOMPARE(view.status(), QQuickView::Ready);
            view.show();
            QVERIFY(QTest::qWaitForWindowExposed(&view));
            auto* copy = view.rootObject()->findChild<QQuickItem*>("qrCopy");
            QVERIFY(copy);
            auto* label = copy->findChild<QQuickItem*>("dialogButtonLabel");
            QVERIFY(label);
            const auto labelContrast = [&] {
                return visualContrast(label->property("color").value<QColor>(), copy->property("color").value<QColor>());
            };
            QVERIFY(labelContrast() >= minimumTextContrast);
            QVERIFY(QMetaObject::invokeMethod(copy, "showFeedback"));
            QCOMPARE(copy->property("color").value<QColor>(), theme.statusSuccess());
            QVERIFY(labelContrast() >= minimumTextContrast);
            if (!output.isEmpty())
                QVERIFY(view.grabWindow().save(QDir(output).filePath(QStringLiteral("%1-copy.png").arg(QTest::currentDataTag()))));
            QVERIFY(copy->setProperty("feedbackActive", false));
            QVERIFY(labelContrast() >= minimumTextContrast);
        }

        for (const QString scene : {"pin", "recording", "ocr"}) {
            const bool pin = scene == "pin";
            const bool ocr = scene == "ocr";
            QVariantList reference;
            for (int pass = 0; pass < 2; ++pass) {
                PinHoverBarViewModel vm;
                vm.setStatus(PinHoverBarViewModel::Paused);
                OCRResultViewModel recognition;
                OCRResult result;
                result.success = true;
                result.text = sample + QStringLiteral("\nA 42\nB 17");
                recognition.setOCRResult(result);
                QQuickView view(engine, nullptr);
                if (pin)
                    view.setInitialProperties({{"viewModel", QVariant::fromValue(&vm)}});
                else if (ocr)
                    view.setInitialProperties({{"viewModel", QVariant::fromValue(&recognition)}});
                else
                    view.setInitialProperties({{"isPaused", true}, {"duration", "01:02:03"}});
                view.setSource(QUrl(pin ? "qrc:/SnapTrayQml/pin/PinHoverBar.qml"
                                        : ocr ? "qrc:/SnapTrayQml/dialogs/OCRResultDialog.qml"
                                        : "qrc:/SnapTrayQml/recording/RecordingControlBar.qml"));
                QCOMPARE(view.status(), QQuickView::Ready);
                view.show();
                QVERIFY(QTest::qWaitForWindowExposed(&view));
                auto button = view.rootObject()->findChild<QQuickItem*>(pin ? "pinHoverMore" : ocr ? "ocrCopyFormat" : "stopButton");
                QVERIFY(button);
                QTRY_VERIFY(button->isVisible() && button->width() > 0);
                if (scene == "recording") {
                    const auto center = [button] {
                        return button->mapToGlobal(button->boundingRect().center());
                    };
                    const QPointF initial = center();
                    for (const QString phase : {"preparing", "recording", "paused", "resumed"}) {
                        view.rootObject()->setProperty("preparingStatus", QString(100, 'W'));
                        view.rootObject()->setProperty("isPreparing", phase == "preparing");
                        view.rootObject()->setProperty("isPaused", phase == "paused");
                        view.rootObject()->setProperty("duration", phase == "paused" ? "123:45:06" : "00:00:01");
                        QCoreApplication::processEvents();
                        QCOMPARE(button->isEnabled(), phase != "preparing");
                        QVERIFY(QLineF(initial, center()).length() <= 1);
                    }
                    view.rootObject()->setProperty("isPaused", true);
                    view.rootObject()->setProperty("duration", "01:02:03");
                }
                const QImage image = view.grabWindow();
                QVERIFY(!image.isNull());
                bool hasContent = false;
                for (int y = 0; y < image.height() && !hasContent; ++y)
                    for (int x = 0; x < image.width(); ++x)
                        if (image.pixel(x, y) != image.pixel(0, 0)) {
                            hasContent = true;
                            break;
                        }
                QVERIFY(hasContent);
                const QVariantList state{view.size(), button->mapRectToScene(button->boundingRect()),
                                         button->isEnabled(), button->isVisible()};
                if (pass)
                    QCOMPARE(state, reference);
                else
                    reference = state;
                const QString name = QString("%1-%2-%3").arg(QTest::currentDataTag())
                    .arg(scene).arg(pass);
                qInfo() << name << qVersion() << QFontInfo(QApplication::font()).family()
                        << view.devicePixelRatio() << QGuiApplication::platformName()
                        << QQuickWindow::sceneGraphBackend() << qEnvironmentVariable("SNAPTRAY_REVISION") << state;
                if (!output.isEmpty())
                    QVERIFY(image.save(QDir(output).filePath(name + ".png")));
            }
        }
    }
};

QTEST_MAIN(VisualBaseline)
#include "tst_VisualBaseline.moc"
