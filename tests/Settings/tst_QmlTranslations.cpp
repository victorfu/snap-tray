#include <QtTest/QtTest>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QStringList>
#include <QTranslator>
#include <QXmlStreamReader>
#include "../../include/hotkey/HotkeyTypes.h"

#include <functional>

#include "hotkey/HotkeyTypes.h"

namespace {

QString translationFilePath()
{
    return QDir(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR))
        .filePath(QStringLiteral("snaptray_zh_TW.qm"));
}

using Messages = QList<QPair<QByteArray, QByteArray>>;

enum class SameAsEnglish { Rejected, Allowed };

QStringList placeholders(const QString& text)
{
    // Match %n and %1 through %99, including localized forms. Turkish %100 is a percentage.
    static const QRegularExpression token(QStringLiteral("%L?(?:n|[1-9][0-9]?(?![0-9]))"));
    QStringList result;
    auto matches = token.globalMatch(text);
    while (matches.hasNext()) result.append(matches.next().captured());
    result.sort(); // Translations can reorder arguments but must keep each occurrence.
    return result;
}

// Checks every locale's catalog directly: each message is present, translated
// and keeps its placeholders. Some languages spell a word as English does, so
// those lists pass SameAsEnglish::Allowed and only a missing entry fails.
void verifyTranslatedInAllLocales(const Messages& messages, SameAsEnglish same = SameAsEnglish::Rejected,
                                  const std::function<void(const QTranslator&, const QString&)>& verifyMore = {})
{
    const QDir directory(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    const auto files = directory.entryList({QStringLiteral("snaptray_*.qm")}, QDir::Files, QDir::Name);
    QCOMPARE(files.size(), 24);
    for (const auto& file : files) {
        QTranslator translator;
        QVERIFY2(translator.load(directory.filePath(file)), qPrintable(file));
        for (const auto& [context, source] : messages) {
            const auto original = QString::fromUtf8(source);
            const auto translated = translator.translate(context.constData(), source.constData());
            const auto label = QStringLiteral("%1: %2 / ").arg(file, QString::fromUtf8(context)) + original;
            QVERIFY2(!translated.isEmpty(), qPrintable(label));
            QVERIFY2(same == SameAsEnglish::Allowed || translated != original, qPrintable(label));
            QVERIFY2(placeholders(translated) == placeholders(original),
                     qPrintable(label + QStringLiteral(" -> ") + translated));
        }
        if (verifyMore) {
            verifyMore(translator, file);
            if (QTest::currentTestFailed()) return;
        }
    }
}

} // namespace

class tst_QmlTranslations : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void testQmlSettingsContexts();
    void testRecordingControlBarContext();
    void testPhase4PanelContexts();
    void testMainApplicationTrayContext();
    void testScrollingCaptureInChinese();
    void testScrollingCaptureTranslatedForAllLocales_data();
    void testScrollingCaptureTranslatedForAllLocales();
    void testHotkeyConflictGuidanceTranslatedForAllLocales();
    void testRememberLastFolderTranslatedForAllLocales();
    void testTaskSettingsAndBeautifyTranslatedForAllLocales();
    void testStyleStripNamesTranslatedForAllLocales();
    void testCropDraftControlsTranslatedForAllLocales();
    void testImageExportTranslatedForAllLocales();
    void testSharedFrameStylesTranslatedForAllLocales();
    void testRecordingPreviewAudioNoticeTranslatedForAllLocales();
    void testRecordingPreviewCropTranslatedForAllLocales();
    void testRecordingWarningTitleTranslatedForAllLocales();
    void testRecordingAudioWarningsTranslatedForAllLocales();
    void testRecoveryDiscardTranslatedForAllLocales();
    void testDeviceSyncTranslatedForAllLocales();
    void testBorrowedQmlTextsTranslatedForAllLocales();
    void testHotkeyCategoryNamesTranslatedForAllLocales();
    void testHotkeyNamesTranslatedForAllLocales();
    void uniqueHotkeyMessages();
    void testMacKeyRecordingHintTranslatedForAllLocales();

private:
    QTranslator m_translator;
};

void tst_QmlTranslations::initTestCase()
{
    QVERIFY2(m_translator.load(translationFilePath()),
             qPrintable(QStringLiteral("Failed to load translation file: %1")
                            .arg(translationFilePath())));
    QVERIFY(QCoreApplication::installTranslator(&m_translator));
}

void tst_QmlTranslations::testScrollingCaptureInChinese()
{
    const QDir dir(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    for (const auto* locale : {"zh_TW", "zh_HK", "zh_CN"}) {
        QTranslator translator;
        QVERIFY(translator.load(dir.filePath(QStringLiteral("snaptray_%1.qm").arg(locale))));
        const bool simplified = QString::fromLatin1(locale) == QStringLiteral("zh_CN");
        QCOMPARE(translator.translate("MainApplication", "Scrolling Capture (Debug)"),
                 simplified ? QStringLiteral("长截图（Debug）") : QStringLiteral("長截圖（Debug）"));
        QCOMPARE(translator.translate("Select", "Open System Settings"),
                 simplified ? QStringLiteral("打开系统设置") : QStringLiteral("開啟系統設定"));
        QCOMPARE(translator.translate("Controls", "Scrolling down · %1 px"),
                 simplified ? QStringLiteral("向下截图 · %1 px") : QStringLiteral("向下擷取 · %1 px"));
        QCOMPARE(translator.translate("Preview", "Copy segment"),
                 simplified ? QStringLiteral("复制片段") : QStringLiteral("複製片段"));
        QCOMPARE(translator.translate("SnapTray::WindowScrollCapture", "Saved to %1"),
                 simplified ? QStringLiteral("已保存至 %1") : QStringLiteral("已儲存至 %1"));
        QCOMPARE(translator.translate("SnapTray::WindowScrollCapture", "Bottom edge clipped."),
                 QStringLiteral("底部已裁切。"));
        QCOMPARE(translator.translate("SnapTray::WindowScrollCapture",
                                      "Stopped early. The bottom edge is the last verified frame. %1"),
                 simplified ? QStringLiteral("已提前停止，片段底部是最后通过检查的画面。%1")
                            : QStringLiteral("已提前停止，片段底端是最後核對通過的畫面。%1"));
        QCOMPARE(translator.translate("SnapTray::WindowScrollCapture",
                                      "The view changed after the last verified frame. Check the top edge."),
                 simplified ? QStringLiteral("最后一帧检查后画面又有变化，请检查片段顶部。")
                            : QStringLiteral("最後一幀核對後畫面又有變動，請檢查片段頂端。"));
        QCOMPARE(translator.translate("SnapTray::WindowScrollCapture",
                                      "Contains %n animated area(s) that were not verified.", nullptr, 2),
                 simplified ? QStringLiteral("包含 %n 处未验证的动画区。") : QStringLiteral("包含 %n 處未驗證的動畫區。"));
    }
}

void tst_QmlTranslations::testScrollingCaptureTranslatedForAllLocales_data()
{
    QTest::addColumn<QString>("catalog");
    const QDir directory(QString::fromUtf8(SNAPTRAY_TEST_TRANSLATION_DIR));
    const auto files = directory.entryList({QStringLiteral("snaptray_*.qm")}, QDir::Files);
    QCOMPARE(files.size(), 24);
    for (const auto& file : files)
        QTest::newRow(qPrintable(file)) << directory.filePath(file);
}

void tst_QmlTranslations::testScrollingCaptureTranslatedForAllLocales()
{
    QFETCH(QString, catalog);
    QTranslator translator;
    QVERIFY(translator.load(catalog));
    QVERIFY(QCoreApplication::installTranslator(&translator));
    Messages messages = {
        {"MainApplication", "Cancel Scrolling Capture"},
        {"SnapTray::HotkeyManager", "Select a window and scroll its content automatically"},
    };
    for (const auto* title : {"Scrolling Capture", "Scrolling Capture (Debug)", "Scrolling Capture (Beta)"}) {
        messages.emplaceBack("MainApplication", title);
        messages.emplaceBack("SnapTray::HotkeyManager", title);
    }

    // Include both native backends even when the test runs on Linux.
    const QDir sourceDir(QString::fromUtf8(SNAPTRAY_QML_SOURCE_DIR) + QStringLiteral("/../scrollcapture/debug"));
    const QRegularExpression call(QStringLiteral(
        "(?:\\btr\\(|qsTr\\(|translate\\(\"SnapTray::WindowScrollCapture\",\\s*)\"([^\"\\\\]+)\""));
    for (const auto* name : {"Controls.qml", "Preview.qml", "Select.qml", "WindowScrollCapture.cpp",
                             "WindowScrollBackend_mac.mm", "WindowScrollBackend_win.cpp"}) {
        QFile file(sourceDir.filePath(QString::fromLatin1(name)));
        QVERIFY2(file.open(QIODevice::ReadOnly), name);
        const auto context = file.fileName().endsWith(QStringLiteral(".qml"))
            ? QFileInfo(file).baseName().toUtf8() : QByteArray("SnapTray::WindowScrollCapture");
        const auto source = QString::fromUtf8(file.readAll());
        auto matches = call.globalMatch(source);
        QVERIFY2(matches.hasNext(), name);
        while (matches.hasNext())
            messages.emplaceBack(context, matches.next().captured(1).toUtf8());
    }

    for (const auto& [context, source] : messages) {
        const auto original = QString::fromUtf8(source);
        const auto label = QString::fromUtf8(context) + QStringLiteral(" / ") + original;
        const auto expectedTokens = placeholders(original);
        // Cover all six Qt Arabic forms and the Slavic plural boundaries.
        const auto counts = source.contains("%n") ? QList<int>{0, 1, 2, 3, 5, 11, 21, 100} : QList<int>{-1};
        for (int n : counts) {
            // Check the catalog directly so the installed Chinese translator cannot mask a missing entry.
            const auto text = translator.translate(context.constData(), source.constData(), nullptr, n);
            QVERIFY2(!text.trimmed().isEmpty(), qPrintable(label));
            QVERIFY2(original == QStringLiteral("%1 × %2 px") || text != original, qPrintable(label));
            QVERIFY2(placeholders(text) == expectedTokens, qPrintable(label));
            if (n >= 0) {
                const auto rendered = QCoreApplication::translate(context.constData(), source.constData(), nullptr, n);
                QCOMPARE(rendered, QString(text).replace(QStringLiteral("%n"), QString::number(n)));
            }
        }
    }
    QVERIFY(QCoreApplication::removeTranslator(&translator));
}

void tst_QmlTranslations::testQmlSettingsContexts()
{
    QCOMPARE(QCoreApplication::translate("SnapTray::QmlSettingsWindow", "Settings"),
             QString::fromUtf8("設定"));
    QCOMPARE(QCoreApplication::translate("GeneralSettings", "Start on login"),
             QString::fromUtf8("登入時啟動"));
    QCOMPARE(QCoreApplication::translate("CaptureSettings", "Cursor companion"),
             QString::fromUtf8("游標旁輔助視覺"));
    QCOMPARE(QCoreApplication::translate("CaptureSettings", "Beaver"),
             QString::fromUtf8("海狸"));
    QCOMPARE(QCoreApplication::translate("SettingsSidebar", "General"),
             QString::fromUtf8("一般"));
    QCOMPARE(QCoreApplication::translate("SettingsPermissionRow", "Granted"),
             QString::fromUtf8("已授權"));
    QCOMPARE(QCoreApplication::translate("SavingSettings", "Remember last folder"),
             QString::fromUtf8("記住上次使用的資料夾"));
    QCOMPARE(
        QCoreApplication::translate(
            "SavingSettings",
            "When saving an image manually, the dialog opens in the folder of the last "
            "successful save. Auto-save still uses the Screenshots folder above."),
        QString::fromUtf8(
            "手動儲存圖片時，對話框會以上次成功儲存的資料夾開啟。"
            "自動儲存仍會使用上方的「螢幕截圖」資料夾。"));
    QCOMPARE(QCoreApplication::translate("SnapTray::QmlSettingsWindow",
                                         "Settings saved. Language change will apply after restart."),
             QString::fromUtf8("設定已儲存。語言變更將在重新啟動後生效。"));
}

void tst_QmlTranslations::testRecordingControlBarContext()
{
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "-- fps"),
             QString::fromUtf8("-- 幀/秒"));
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "%1 fps").arg(30),
             QString::fromUtf8("30 幀/秒"));
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "Pause Recording"),
             QString::fromUtf8("暫停錄製"));
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "Resume Recording"),
             QString::fromUtf8("繼續錄製"));
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "Stop Recording"),
             QString::fromUtf8("停止錄製"));
    QCOMPARE(QCoreApplication::translate("RecordingControlBar", "Cancel Recording"),
             QString::fromUtf8("取消錄製"));
}

void tst_QmlTranslations::testPhase4PanelContexts()
{
    QCOMPARE(QCoreApplication::translate("BeautifyPanel", "Linear Gradient"),
             QString::fromUtf8("線性漸層"));
    QCOMPARE(QCoreApplication::translate("BeautifyPanel", "Select Color"),
             QString::fromUtf8("選擇顏色"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Open History Folder"),
             QString::fromUtf8("開啟歷程資料夾"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "All Captures"),
             QString::fromUtf8("所有擷取"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Delete this editable project? Its full recording and edits are removed. The file you saved from it stays."),
             QString::fromUtf8("要刪除這個可編輯專案嗎？完整錄影和編輯內容都會移除，你從中儲存的檔案會保留。"));
    QCOMPARE(QCoreApplication::translate("SnapTray::LibraryModel", "Editable project"),
             QString::fromUtf8("可編輯專案"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Smart Folders"),
             QString::fromUtf8("智慧資料夾"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Last 7 Days"),
             QString::fromUtf8("最近 7 天"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Large Files"),
             QString::fromUtf8("大型檔案"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Replayable"),
             QString::fromUtf8("可重播"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Newest First"),
             QString::fromUtf8("最新優先"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Oldest First"),
             QString::fromUtf8("最舊優先"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Largest First"),
             QString::fromUtf8("最大檔案優先"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "No results"),
             QString::fromUtf8("沒有結果"));
    QCOMPARE(QCoreApplication::translate("HistoryWindow", "Try a different section or smart folder."),
             QString::fromUtf8("試試其他分類或智慧資料夾。"));
}

void tst_QmlTranslations::testMainApplicationTrayContext()
{
    QCOMPARE(QCoreApplication::translate("MainApplication", "Paste"),
             QString::fromUtf8("貼上"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Library"),
             QString::fromUtf8("素材庫"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Record Screen"),
             QString::fromUtf8("錄製全螢幕"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Region Capture hotkey"),
             QString::fromUtf8("區域擷取快捷鍵"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Paste hotkey"),
             QString::fromUtf8("貼上快捷鍵"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Screen Canvas hotkey"),
             QString::fromUtf8("螢幕畫布快捷鍵"));
    QCOMPARE(QCoreApplication::translate("MainApplication", "Not set"),
             QString::fromUtf8("未設定"));
}

void tst_QmlTranslations::testHotkeyConflictGuidanceTranslatedForAllLocales()
{
    const Messages messages = {
        {"SnapTray::SettingsBackend", "Disable Windows Print Screen Shortcut?"},
        {"SnapTray::SettingsBackend",
            "Windows is using the Print Screen key to open its Snipping Tool, "
            "which stops SnapTray from using Print Screen as a shortcut. "
            "Turn this off so SnapTray can use the Print Screen key?"},
        {"SnapTray::SettingsBackend",
            "After this, restart SnapTray. If Windows still opens the Snipping "
            "Tool, sign out of Windows (or restart) and try again."},
        {"SnapTray::SettingsBackend", "No, don't ask again"},
        {"SnapTray::SettingsBackend", "Windows Print Screen Shortcut Disabled"},
        {"SnapTray::SettingsBackend",
            "Restart SnapTray to use Print Screen. If it still opens the "
            "Snipping Tool, sign out of Windows and back in."},
        {"SnapTray::SettingsBackend", "Windows Setting Not Changed"},
        {"SnapTray::SettingsBackend", "SnapTray could not change the Windows Print Screen setting."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testRememberLastFolderTranslatedForAllLocales()
{
    const Messages messages = {
        {"SavingSettings", "Remember last folder"},
        {"SavingSettings",
            "When saving an image manually, the dialog opens in the folder of the last "
            "successful save. Auto-save still uses the Screenshots folder above."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testTaskSettingsAndBeautifyTranslatedForAllLocales()
{
    // #227: settings moved to task pages keep their translations under the new
    // contexts, and the new page names and Beautify strings are translated.
    const Messages messages = {
        {"CaptureSettings", "Cursor companion"},
        {"CaptureSettings", "Rulers"},
        {"CaptureSettings", "Smart Focus"},
        {"CaptureSettings", "After full screen capture"},
        {"PinWindowSettings", "Default opacity"},
        {"PinWindowSettings", "Show controls on hover"},
        {"PinWindowSettings", "Pin Windows"},
        {"SavingSettings", "Apply to images"},
        {"ToolRegistry", "Select Text in Image"},
        {"RegionSelector", "Finish editing before removing the background."},
        {"RegionSelector", "Wait for recognition to finish before removing the background."},
        {"PinWindow", "The image changed, so its background was not removed"},
        {"ToolbarSettings", "Toolbar"},
        {"ToolbarSettings", "Always shown"},
        {"ToolbarSettings", "%1 tools shown"},
        {"ToolbarSettings", "Customize…"},
        {"ToolbarSettings", "Customize Toolbar"},
        {"ToolbarSettings", "Click a tool to show or hide it."},
        {"ToolbarSettings", "Drawing"},
        {"ToolbarSettings", "Image tools"},
        {"ToolbarSettings", "Recognition & actions"},
        {"ToolbarSettings", "Live Text"},
        {"ToolbarSettings", "Send to Device"},
        {"SavingSettings", "Filename Format"},
        {"SavingSettings", "Screenshots kept in Library"},
        {"SettingsSidebar", "Capture"},
        {"SettingsSidebar", "Pin Windows"},
        {"SettingsSidebar", "Saving"},
        {"SettingsSidebar", "Text Recognition"},
        {"BeautifyPanel", "Customize"},
        {"BeautifyPanel", "Standard"},
        {"BeautifyPanel", "Style: %1"},
        {"BeautifyPanel", "Shadow blur"},
        {"BeautifyPanel", "Save style…"},
        {"BeautifyPanel", "My style %1"},
        {"BeautifyPanel", "Rename style %1"},
        {"BeautifyPanel", "Another saved style already has this name."},
        {"SettingsSidebar", "Search settings"},
        {"SettingsSidebar", "No settings match “%1”"},
        {"SettingsRow", "Reset to default"},
        {"SettingsRow", "Reset %1 to default"},
    };

    // German keeps "Standard" and French keeps "Capture".
    verifyTranslatedInAllLocales(messages, SameAsEnglish::Allowed);
}

// #248: the names screen readers hear for the style strip, the pin window and
// the arrow/line style menus (which were English-only before) are translated.
void tst_QmlTranslations::testStyleStripNamesTranslatedForAllLocales()
{
    const Messages messages = {
        {"PinToolOptionsViewModel", "Red"},
        {"PinToolOptionsViewModel", "Yellow"},
        {"PinToolOptionsViewModel", "Green"},
        {"PinToolOptionsViewModel", "Purple"},
        {"PinToolOptionsViewModel", "Black"},
        {"PinToolOptionsViewModel", "White"},
        {"ColorPaletteSection", "Custom color"},
        {"ColorPaletteSection", "Pick color from screen"},
        {"ColorPaletteSection", "Shortcut: I"},
        {"ColorPickOverlay", "Pick color from screen"},
        {"ColorPickOverlay", "Click or Enter: Use color"},
        {"ColorPickOverlay", "Arrow keys: 1 px, Esc: Cancel"},
        {"ColorPickOverlay", "Color set to %1"},
        {"WidthSection", "Width"},
        {"ArrowStyleSection", "Arrow style"},
        {"LineStyleSection", "Line style"},
        {"ShapeSection", "Filled"},
        {"ToolOptionsStrip", "Scroll left"},
        {"ToolOptionsStrip", "Scroll right"},
        {"ToolOptionsStrip", "Snap to text"},
        {"ToolOptionsStrip", "Snap to text: marker strokes align to detected text lines"},
        {"TextFormattingSection", "Bold"},
        {"TextFormattingSection", "Font size"},
        {"AnnotationStyleLabels", "Both Ends Outline"},
        {"AnnotationStyleLabels", "Dashed"},
        {"PinWindow", "Pinned image"},
        // #370: a multi-object selection in the strip.
        {"PinToolOptionsViewModel", "Selected objects: %1"},
        {"PinToolOptionsViewModel", "Selected objects: %1 · Mixed: %2"},
        // "Color" is left out: it is the same word in Spanish.
        {"PinToolOptionsViewModel", "Width"},
        {"PinToolOptionsViewModel", "Line ends"},
        {"PinToolOptionsViewModel", "Line style"},
        {"PinToolOptionsViewModel", "Fill"},
        {"PinToolOptionsViewModel", "Font"},
    };

    verifyTranslatedInAllLocales(messages);
}

// #358: the crop strip (aspect presets, Apply, Cancel) is translated.
void tst_QmlTranslations::testCropDraftControlsTranslatedForAllLocales()
{
    const Messages messages = {
        {"PinToolOptionsViewModel", "Crop"},
        {"PinToolOptionsViewModel", "Free"},
        {"PinToolOptionsViewModel", "Free aspect ratio"},
        {"PinToolOptionsViewModel", "Original aspect ratio"},
        {"PinToolOptionsViewModel", "Aspect ratio %1"},
        {"CropSection", "Cancel"},
        {"CropSection", "Cancel crop"},
        {"CropSection", "Apply"},
        {"CropSection", "Apply crop"},
        // #371: the cut-out tool.
        {"ToolRegistry", "Cut Out"},
        {"PinToolOptionsViewModel", "Cut Out"},
        {"PinToolOptionsViewModel", "Remove"},
        {"PinToolOptionsViewModel", "Remove the strip and join the rest"},
        {"PinToolOptionsViewModel", "Insert"},
        {"PinToolOptionsViewModel", "Insert a transparent strip"},
        {"PinToolOptionsViewModel", "Horizontal strip"},
        {"PinToolOptionsViewModel", "Vertical strip"},
        {"CutOutSection", "Cancel cut out"},
        {"CutOutSection", "Apply cut out"},
        {"PinWindow", "Stop Live Update before cutting out a strip"},
        {"PinWindow", "This strip cannot be applied"},
        {"PinWindow", "Annotations cross this strip. Move or delete them first."},
        {"PinWindow", "Live Update stopped. A mosaic in the image or its history crosses a strip boundary."},
        {"PinWindow", "Cannot change proportions. Mosaics in the image or its history would move."},
        {"PinWindow", "Cannot export because a mosaic could not be rendered. Try zooming out."},
        {"PinWindow", "The image would become too large"},
        {"PinWindow", "Reset zoom to 100% to cut out a strip"},
        {"PinToolOptionsViewModel", "Reset zoom to 100% to cut out a strip"},
        // #348: the Measure tool's modes.
        {"PinToolOptionsViewModel", "Measure"},
        {"PinToolOptionsViewModel", "Measure by dragging a line"},
        {"PinToolOptionsViewModel", "Estimate the spans around the pointer from the image"},
        {"MeasureSection", "Hover to measure. Values are image estimates."},
        {"MeasureSection", "Hold %1 when you start dragging to measure a box."},
        {"PinWindow", "Unable to crop this selection"},
        {"PinWindow", "Pause Live Update to crop"},
    };

    verifyTranslatedInAllLocales(messages);
    // Several languages spell these as English does; they only have to exist (#348).
    verifyTranslatedInAllLocales({{"PinToolOptionsViewModel", "Original"},
                                  {"PinToolOptionsViewModel", "Manual"},
                                  {"PinToolOptionsViewModel", "Auto"}},
                                 SameAsEnglish::Allowed);
}

// #357: the still-image Export dialog and its three entry points.
void tst_QmlTranslations::testImageExportTranslatedForAllLocales()
{
    const Messages messages = {
        {"ImageExportDialog", "Export Image"},
        {"ImageExportDialog", "Save a smaller copy. The original stays as it is."},
        {"ImageExportDialog", "Size"},
        {"ImageExportDialog", "Original size"},
        {"ImageExportDialog", "Scale by percent"},
        {"ImageExportDialog", "Limit long edge"},
        {"ImageExportDialog", "PNG (lossless)"},
        {"ImageExportDialog", "JPEG (lossy)"},
        {"ImageExportDialog", "JPEG quality"},
        {"ImageExportDialog", "File size: %1"},
        {"ImageExportDialog", "Export..."},
        {"SnapTray::ImageExportViewModel", "Calculating..."},
        {"SnapTray::ImageExportViewModel",
         "JPEG is lossy: text and thin lines lose detail, and a smaller file is not the same image."},
        {"SnapTray::ImageExportViewModel", "This image has transparent areas, which JPEG cannot keep."},
        {"SnapTray::ImageExportViewModel", "Transparent areas are filled with white."},
        {"SnapTray::ImageExportViewModel", "Could not encode: %1"},
        {"SnapTray::ImageExportDialogController", "Export Image"},
        {"SnapTray::ImageExportDialogController", "Failed to export image: %1"},
        {"SnapTray::ImageExportDialogController", "%1 already exists. Choose a name ending in .%2."},
        {"BeautifyPanel", "Export..."},
        {"HistoryWindow", "Export..."},
        {"PinWindow", "Export As..."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testSharedFrameStylesTranslatedForAllLocales()
{
    // #269: saved styles in the recording editor, and the Beautify border.
    const Messages messages = {
        {"BeautifyPanel", "Border"},
        {"RecordingPreview", "Saved styles"},
        {"RecordingPreview", "Styles you save here or in Beautify appear in both places."},
        {"RecordingPreview", "Save style…"},
        {"RecordingPreview", "Save this frame as a style for recordings and screenshots"},
        {"RecordingPreview", "You can keep up to %1 saved styles. Delete one to save another."},
        {"RecordingPreview", "Saved style: %1"},
        {"RecordingPreview", "Rename"},
        {"RecordingPreview", "Rename style %1"},
        {"RecordingPreview", "Delete style %1"},
        {"RecordingPreview", "Style name"},
        {"RecordingPreview", "Save"},
        {"RecordingPreview", "Another saved style already has this name."},
        {"RecordingPreview", "Background: Custom gradient"},
        {"RecordingPreview", "Custom"},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testRecordingPreviewAudioNoticeTranslatedForAllLocales()
{
    verifyTranslatedInAllLocales({{"RecordingPreview", "Audio playback is unavailable in this preview."}});
}

void tst_QmlTranslations::testRecordingPreviewCropTranslatedForAllLocales()
{
    const Messages messages = {
        {"RecordingPreview", "Crop Recording"},
        {"RecordingPreview", "Edit Crop"},
        {"RecordingPreview", "Apply Crop (Enter)"},
        {"RecordingPreview", "Clear Crop"},
        {"RecordingPreview", "Click a window to crop to it, or drag to draw"},
        {"RecordingPreview", "Cancel"},
        {"RecordingPreviewBackend", "Exporting video..."},
        {"RecordingPreviewBackend", "Video export is not supported on this platform"},
        {"RecordingPreviewBackend", "Export failed: %1"},
        {"RecordingPreviewBackend", "Export failed; the original recording was kept."},
        {"RecordingPreviewBackend", "Cancelling..."},
        {"RecordingSettings", "Quality of the saved video. With preview on, recordings are captured at high quality and converted to this quality when you save."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testRecordingWarningTitleTranslatedForAllLocales()
{
    verifyTranslatedInAllLocales({{"MainApplication", "Recording Warning"}});
}

void tst_QmlTranslations::testRecordingAudioWarningsTranslatedForAllLocales()
{
    const Messages messages = {
        {"RecordingManager",
            "Audio capture encountered a problem. This recording may contain missing audio."},
        {"RecordingManager", "Audio disconnected. Recording continues without sound from this point."},
        {"RecordingManager",
            "System audio is unavailable. Recording microphone only. "
            "Check Screen Recording permission in System Settings."},
        {"RecordingManager",
            "System audio is unavailable. Recording microphone only. "
            "Check the default playback device."},
        {"RecordingManager",
            "Microphone is unavailable. Recording system audio only. "
            "Check microphone permission and the selected input device."},
        {"RecordingManager",
            "Audio is unavailable. This recording will be silent. "
            "Check system permissions and the selected audio device."},
        {"RecordingManager",
            "Not enough free disk space for high-quality recording. "
            "Recording at the selected quality instead."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testRecoveryDiscardTranslatedForAllLocales()
{
    const Messages messages = {
        {"MainApplication", "Recording Sessions Found"},
        {"MainApplication", "SnapTray found %1 recording session(s) needing attention; %2 can be recovered from the tray menu."},
        {"MainApplication", "Recording Unavailable"},
        {"MainApplication", "The recording may be in use or no longer recoverable. Reopen Recover Recordings to refresh the list."},
        {"SnapTray::RecordingRecoveryViewModel", "Discard is incomplete. Choose Discard to retry cleanup."},
        {"SnapTray::RecordingRecoveryViewModel", "Discard failed. Check file permissions and choose Discard to retry."},
        {"SnapTray::RecordingRecoveryViewModel", "Cannot access this recording. Check file permissions and try again."},
    };

    verifyTranslatedInAllLocales(messages);
}

void tst_QmlTranslations::testDeviceSyncTranslatedForAllLocales()
{
    const Messages messages = {
        {"SettingsSidebar", "Device Sync"},
        {"DeviceSyncSettings", "Turn on Device Sync"},
        {"DeviceSyncSettings", "Pair device"},
        {"DeviceSyncSettings", "Enter code"},
        {"DeviceSyncSettings", "Show code"},
        {"DeviceSyncSettings", "Pair using IP address"},
        {"DeviceSyncSettings", "Network settings"},
        {"DeviceSyncSettings", "Receive from Others"},
        {"DeviceSyncSettings", "Receiving for %1 more. Others see you as \u201c%2 \u00b7 %3\u201d."},
        {"DeviceSyncSettings", "Put pictures from my devices on the clipboard"},
        {"SnapTray::DeviceSyncController", "%1 \u00b7 %2 wants to send you a picture"},
        {"SnapTray::DeviceSyncController",
         "The key that protects SnapTray's device keys in the system keychain is damaged. Delete the \"SnapTray "
         "Device Sync\" item from your keychain, then try again. You will need to pair this device again."},
        {"DeviceSyncSettings",
         "None of your devices answered at that address. Check the address, and that SnapTray is running there with "
         "Device Sync on."},
        {"SnapTray::DeviceSyncController",
         "SnapTray could not reach the system keychain that protects its device keys. Unlock your keychain "
         "(on Linux, make sure a keyring such as GNOME Keyring or KWallet is running), then try again."},
        {"SnapTray::DeviceSyncController", "The code did not match. Check it and try again."},
        {"SnapTray::DeviceSyncController", "Too many wrong codes. Show a new code to try again."},
        {"SnapTray::DeviceSyncController", "Send Clipboard Image to My Online Devices"},
        {"SnapTray::DeviceSyncController", "Copy Last Image Received from My Devices"},
        {"SnapTray::DeviceSyncController", "Device Sync Settings…"},
        {"SnapTray::DeviceSyncController", "Receive Images from Nearby Devices"},
        {"SnapTray::DeviceSyncController", "Paired Devices"},
        {"SnapTray::DeviceSyncController", "Send to All My Online Devices"},
        {"SnapTray::DeviceSyncController", "Sent to %1 of %2 devices"},
        {"SnapTray::DeviceSyncController", "Nearby Devices"},
        {"SnapTray::DeviceSyncController", "No nearby devices are accepting images"},
        {"SnapTray::DeviceSyncController", "Decline"},
        {"SnapTray::DeviceSyncController", "Picture not received"},
        {"SnapTray::DeviceSyncController", "Could not verify %1. If it was reset or reinstalled, pair it again."},
        {"DeviceSyncSettings", "Try Again"},
        {"DeviceSyncSettings", "Leave? This device will need to pair again."},
        {"DeviceSyncSettings", "Remove? It will need to pair again."},
        {"ToolRegistry", "Send Image to Device"},
        {"SnapTray::HotkeyManager", "Send to My Devices"},
        {"SnapTray::HotkeyManager", "Copy from My Devices"},
    };

    verifyTranslatedInAllLocales(messages, SameAsEnglish::Rejected, [](const QTranslator& translator, const QString& file) {
        // Plural forms come through for every count.
        for (const int n : {1, 2, 5, 21}) {
            const auto minutes = translator.translate("SnapTray::DeviceSyncController",
                                                      "Receiving, %n minute(s) left", nullptr, n);
            QVERIFY2(!minutes.isEmpty(), qPrintable(file));
        }
    });
}

// A QML file that borrows a text from another context with qsTranslate()
// gets no entry of its own, so a wrong context name leaves the text in
// English in every language (the Library, Saving and Pin Windows "Preview").
void tst_QmlTranslations::testBorrowedQmlTextsTranslatedForAllLocales()
{
    const QRegularExpression call(QStringLiteral(R"re(qsTranslate\(\s*"([^"]+)"\s*,\s*"([^"\\]+)"\s*\))re"));
    Messages messages;
    QDirIterator sources(QString::fromUtf8(SNAPTRAY_QML_SOURCE_DIR), {QStringLiteral("*.qml")}, QDir::Files,
                         QDirIterator::Subdirectories);
    while (sources.hasNext()) {
        QFile file(sources.next());
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
        auto match = call.globalMatch(QString::fromUtf8(file.readAll()));
        while (match.hasNext()) {
            const auto found = match.next();
            messages.append({found.captured(1).toUtf8(), found.captured(2).toUtf8()});
        }
    }
    QVERIFY(messages.contains({"SnapTray::DeviceSyncController", "Preview"}));

    verifyTranslatedInAllLocales(messages, SameAsEnglish::Allowed);
}

void tst_QmlTranslations::uniqueHotkeyMessages()
{
    const QDir dir(QString::fromUtf8(SNAPTRAY_QML_SOURCE_DIR) + "/../../translations");
    const auto files = dir.entryList({"snaptray_*.ts"}, QDir::Files);
    QVERIFY(!files.isEmpty());
    for (const auto& name : files) {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QXmlStreamReader xml(&file);
        QSet<QPair<QString, QString>> keys;
        QString context;
        while (!xml.atEnd()) {
            xml.readNext();
            if (!xml.isStartElement()) continue;
            if (xml.name() == u"name") context = xml.readElementText();
            if (xml.name() != u"message" || context != "SnapTray::HotkeyManager") continue;
            QString source, comment;
            while (xml.readNextStartElement()) {
                if (xml.name() == u"source") source = xml.readElementText();
                else if (xml.name() == u"comment") comment = xml.readElementText();
                else xml.skipCurrentElement();
            }
            const auto key = qMakePair(source, comment);
            QVERIFY2(!keys.contains(key), qPrintable(name + " / " + source));
            keys.insert(key);
        }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        QVERIFY2(!keys.isEmpty(), qPrintable(name));
    }
}

// The Hotkeys page headers come from getCategoryDisplayName(), which
// translates in the QObject context.
void tst_QmlTranslations::testHotkeyNamesTranslatedForAllLocales()
{
    // The shortcut page lists every action by this name.
    Messages names;
    for (const auto& hotkey : SnapTray::kDefaultHotkeys)
        names.append(qMakePair(QByteArray("SnapTray::HotkeyManager"), QByteArray(hotkey.displayName)));
    verifyTranslatedInAllLocales(names, SameAsEnglish::Allowed);
}

void tst_QmlTranslations::testHotkeyCategoryNamesTranslatedForAllLocales()
{
    Messages messages = {{"QObject", "Capture"}, {"QObject", "Canvas"}, {"QObject", "Clipboard"},
                         {"QObject", "Pin"}, {"QObject", "Recording"}};
    for (const auto& hotkey : SnapTray::kDefaultHotkeys) {
        messages.emplaceBack("SnapTray::HotkeyManager", hotkey.displayName);
        messages.emplaceBack("SnapTray::HotkeyManager", hotkey.description);
    }
    verifyTranslatedInAllLocales(messages, SameAsEnglish::Allowed);
}

// The macOS wording of the recording setup's key hint.
void tst_QmlTranslations::testMacKeyRecordingHintTranslatedForAllLocales()
{
    const QByteArray source = "For shortcut hints in the preview: keys held with Control, Option or "
                              "Command, and keys like Enter or Esc.";
    verifyTranslatedInAllLocales({{"ScreenPickerDialog", source}}, SameAsEnglish::Rejected,
                                 [&](const QTranslator& translator, const QString& file) {
        const auto translated = translator.translate("ScreenPickerDialog", source.constData());
        for (const char* key : {"Control", "Option", "Command"})
            QVERIFY2(translated.contains(QLatin1String(key)), qPrintable(file + ": " + translated));
    });
}

QTEST_MAIN(tst_QmlTranslations)
#include "tst_QmlTranslations.moc"
