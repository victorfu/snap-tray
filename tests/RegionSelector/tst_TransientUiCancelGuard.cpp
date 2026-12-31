#include "../ClipboardTestIsolation.h"
#include <QtTest/QtTest>

#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPixmap>
#include <QScreen>
#include <QSignalSpy>
#include <QtQml/qqmlextensionplugin.h>

#include "RegionSelector.h"
#include "RegionSelectorTestAccess.h"
#include "colorwidgets/ColorPickerDialogCompat.h"
#include "detection/OCRTypes.h"
#include "qml/OCRResultViewModel.h"
#include <QScopeGuard>
#include "settings/OCRSettingsManager.h"
#include "qml/QmlDialog.h"
#include "qml/QmlEmojiPickerPopup.h"
#include "qml/QRCodeResultViewModel.h"
#include "../HeadlessEmojiPickerPopup.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

QScreen* primaryOrSkip()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    if (!screen) {
        return nullptr;
    }
    return screen;
}

QPixmap makePreCapture(const QSize& size, const QColor& color)
{
    QPixmap pixmap(size);
    pixmap.fill(color);
    return pixmap;
}

OCRTextBlock makeOcrBlock(const QString& text, qreal x, qreal y, qreal width = 0.08, qreal height = 0.03)
{
    OCRTextBlock block;
    block.text = text;
    block.boundingRect = QRectF(x, y, width, height);
    block.confidence = 0.9f;
    return block;
}

OCRResult makeDetectedTextResult()
{
    OCRResult result;
    result.success = true;
    result.text = QStringLiteral("Detected text");
    return result;
}

class HeadlessQmlDialog final : public SnapTray::QmlDialog
{
public:
    enum class ShowMode {
        None,
        Absolute,
        CenteredOnScreen
    };

    HeadlessQmlDialog(const QUrl& qmlSource,
                      QObject* viewModel,
                      const QString& contextPropertyName,
                      QObject* parent = nullptr)
        : QmlDialog(qmlSource, viewModel, contextPropertyName, parent)
        , m_qmlSource(qmlSource)
    {
    }

    bool prepare() override { return m_prepareSucceeds; }
    bool m_prepareSucceeds = true;

    void showAt(const QPoint& pos = QPoint()) override
    {
        m_showMode = ShowMode::Absolute;
        m_lastPos = pos;
        m_lastScreen = nullptr;
        m_visible = true;
    }

    void showCenteredOnScreen(QScreen* screen) override
    {
        m_showMode = ShowMode::CenteredOnScreen;
        m_lastScreen = screen;
        m_lastPos = {};
        m_visible = true;
    }

    void close() override
    {
        if (!m_visible) {
            return;
        }

        m_visible = false;
        emit closed();
        deleteLater();
    }

    ShowMode showMode() const
    {
        return m_showMode;
    }

    QUrl qmlSource() const
    {
        return m_qmlSource;
    }

    QScreen* lastScreen() const
    {
        return m_lastScreen;
    }

private:
    bool m_visible = false;
    ShowMode m_showMode = ShowMode::None;
    QUrl m_qmlSource;
    QPoint m_lastPos;
    QScreen* m_lastScreen = nullptr;
};

class HeadlessColorPickerDialog final
    : public snaptray::colorwidgets::ColorPickerDialogCompat
{
public:
    HeadlessColorPickerDialog()
    {
        setAttribute(Qt::WA_DontShowOnScreen, true);
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        Q_UNUSED(event);
    }

    void hideEvent(QHideEvent* event) override
    {
        Q_UNUSED(event);
    }
};

class HeadlessRegionSelector final : public RegionSelector
{
public:
    using RegionSelector::RegionSelector;

protected:
    void closeEvent(QCloseEvent* event) override
    {
        event->ignore();
    }
};

} // namespace

class tst_RegionSelectorTransientUiCancelGuard : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void testDeviceSettingsPauseKeepsCapture();
    void testAppEscapeIgnoredWhenDropdownOpen();
    void testAppEscapeIgnoredWhileExportInProgress();
    void testApplicationDeactivateIgnoredWhenBlockingDialogOpen();
    void testApplicationDeactivateIgnoredWhileExportInProgress();
    void testDetachedWindowDeactivateGuardIgnoresSyntheticDeactivate();
    void testApplicationDeactivateCancelsWithoutGuard();
    void testApplicationDeactivateDuringPaintCancelsAfterwards();
    void testWidgetEscapeIgnoredWhenBlockingUiOpen();
    void testEmojiPickerIsNotBlockingTransientUi();
    void testOCRResultCloseKeepsCaptureSession();
    void testOCRResultCopyTextClosesViewModel();
    void testOCRNoTextOpensEditorWithVerticalRetry();
    void testOCRNoTextOpensEditorWithVerticalRetry_data();
    void testQuickOCREditorCloseEndsSession();
    void testQuickOCREditorLoadFailureEndsSession();
    void testOCRResultCopyAsTsvClosesViewModel();
    void testQRCodeResultCloseKeepsCaptureSession();
    void testWidgetEscapeCancelsWithoutBlockingUi();
    void testAppEscapeCancelsWithoutBlockingUi();

private:
    static void installHeadlessTransientUi(RegionSelector& selector);
    static HeadlessQmlDialog* findHeadlessDialog(const RegionSelector& selector, const QString& suffix);

    struct FilteredEvent {
        bool handled;
        int cancelledCount;
    };
    static FilteredEvent filterAppEvent(RegionSelector& selector, QEvent&& event)
    {
        QSignalSpy cancelledSpy(&selector, &RegionSelector::selectionCancelled);
        const bool handled = selector.eventFilter(qApp, &event);
        return {handled, int(cancelledSpy.count())};
    }

    static void completeQuickOcr(RegionSelector& selector, const OCRResult& result)
    {
        selector.setQuickOCRMode();
        QPixmap source(120, 40);
        source.fill(Qt::white);
        selector.onOCRComplete(result, source);
        QCoreApplication::processEvents();
    }

    template <typename ViewModel>
    static void verifyDialogCloseKeepsCapture(RegionSelector& selector,
                                              const QSignalSpy& cancelledSpy,
                                              const QString& dialogSuffix)
    {
        auto* vm = selector.findChild<ViewModel*>();
        QVERIFY(vm);
        auto* dialog = findHeadlessDialog(selector, dialogSuffix);
        QVERIFY(dialog);
        QCOMPARE(dialog->showMode(), HeadlessQmlDialog::ShowMode::CenteredOnScreen);
        QVERIFY(selector.m_openBlockingDialogCount > 0);

        vm->close();
        QCoreApplication::processEvents();

        QCOMPARE(cancelledSpy.count(), 0);
        QCOMPARE(selector.m_openBlockingDialogCount, 0);
    }
};

void tst_RegionSelectorTransientUiCancelGuard::initTestCase()
{
}

void tst_RegionSelectorTransientUiCancelGuard::installHeadlessTransientUi(RegionSelector& selector)
{
    selector.m_dialogFactory =
        [](const QUrl& qmlSource, QObject* viewModel, const QString& contextPropertyName, QObject* parent) {
            return new HeadlessQmlDialog(qmlSource, viewModel, contextPropertyName, parent);
        };
    selector.m_emojiPickerFactory =
        [](QObject* parent) { return new HeadlessEmojiPickerPopup(parent); };
    selector.m_colorPickerDialogFactory =
        []() { return std::make_unique<HeadlessColorPickerDialog>(); };
    selector.m_restoreAfterDialogCancelledHook = []() {};
}

HeadlessQmlDialog* tst_RegionSelectorTransientUiCancelGuard::findHeadlessDialog(
    const RegionSelector& selector,
    const QString& suffix)
{
    const auto dialogs = selector.findChildren<SnapTray::QmlDialog*>();
    for (auto it = dialogs.crbegin(); it != dialogs.crend(); ++it) {
        if (auto* dialog = dynamic_cast<HeadlessQmlDialog*>(*it);
            dialog && dialog->qmlSource().toString().endsWith(suffix)) {
            return dialog;
        }
    }
    return nullptr;
}

void tst_RegionSelectorTransientUiCancelGuard::testDeviceSettingsPauseKeepsCapture()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;
    int restored = 0;
    selector.m_restoreAfterDialogCancelledHook = [&restored] { ++restored; };
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);
    QSignalSpy resumed(&selector, &RegionSelector::captureResumed);
    selector.setPausedForSettings(true);
    QVERIFY(selector.hasBlockingTransientUiOpen());
    QEvent deactivate(QEvent::ApplicationDeactivate);
    selector.eventFilter(qApp, &deactivate);
    QCOMPARE(cancelled.count(), 0);
    QCOMPARE(resumed.count(), 0);
    selector.setPausedForSettings(false);
    selector.setPausedForSettings(false);
    QCOMPARE(restored, 1);
    QCOMPARE(resumed.count(), 1);
    QVERIFY(!selector.hasBlockingTransientUiOpen());
}

void tst_RegionSelectorTransientUiCancelGuard::testAppEscapeIgnoredWhenDropdownOpen()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_dropdownOpen = true;

    const FilteredEvent outcome = filterAppEvent(
        selector, QKeyEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier));

    QVERIFY(!outcome.handled);
    QCOMPARE(outcome.cancelledCount, 0);
}

void tst_RegionSelectorTransientUiCancelGuard::testAppEscapeIgnoredWhileExportInProgress()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_exportInProgress = true;

    const FilteredEvent outcome = filterAppEvent(
        selector, QKeyEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier));

    QVERIFY(outcome.handled);
    QCOMPARE(outcome.cancelledCount, 0);
}

void tst_RegionSelectorTransientUiCancelGuard::testApplicationDeactivateIgnoredWhenBlockingDialogOpen()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;
    selector.m_openBlockingDialogCount = 1;

    const FilteredEvent outcome = filterAppEvent(selector, QEvent(QEvent::ApplicationDeactivate));

    QVERIFY(!outcome.handled);
    QCOMPARE(outcome.cancelledCount, 0);
}

void tst_RegionSelectorTransientUiCancelGuard::testApplicationDeactivateIgnoredWhileExportInProgress()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;
    selector.m_exportInProgress = true;

    const FilteredEvent outcome = filterAppEvent(selector, QEvent(QEvent::ApplicationDeactivate));

    QVERIFY(!outcome.handled);
    QCOMPARE(outcome.cancelledCount, 0);
}

void tst_RegionSelectorTransientUiCancelGuard::testDetachedWindowDeactivateGuardIgnoresSyntheticDeactivate()
{
#ifndef Q_OS_WIN
    QSKIP("Detached capture deactivation guard is Windows-specific.");
#else
    HeadlessRegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;
    selector.armDetachedWindowDeactivateGuard();

    const FilteredEvent outcome = filterAppEvent(selector, QEvent(QEvent::ApplicationDeactivate));

    QVERIFY(!outcome.handled);
    QCOMPARE(outcome.cancelledCount, 0);
    QVERIFY(!selector.m_detachedWindowDeactivateGuardPending);
#endif
}

void tst_RegionSelectorTransientUiCancelGuard::testApplicationDeactivateCancelsWithoutGuard()
{
    HeadlessRegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;

    const FilteredEvent outcome = filterAppEvent(selector, QEvent(QEvent::ApplicationDeactivate));

    QVERIFY(!outcome.handled);
    QCOMPARE(outcome.cancelledCount, 1);
}

void tst_RegionSelectorTransientUiCancelGuard::testApplicationDeactivateDuringPaintCancelsAfterwards()
{
    // Showing the toolbar while painting can deliver a pending deactivation.
    // Closing at once would destroy the window that is being painted.
    HeadlessRegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_activationCount = 1;
    QSignalSpy cancelled(&selector, &RegionSelector::selectionCancelled);

    selector.setAttribute(Qt::WA_WState_InPaintEvent, true);
    QEvent deactivate(QEvent::ApplicationDeactivate);
    selector.eventFilter(qApp, &deactivate);
    selector.setAttribute(Qt::WA_WState_InPaintEvent, false);
    QCOMPARE(cancelled.count(), 0);

    QTRY_COMPARE(cancelled.count(), 1);
}

void tst_RegionSelectorTransientUiCancelGuard::testWidgetEscapeIgnoredWhenBlockingUiOpen()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_openBlockingDialogCount = 1;

    QSignalSpy cancelledSpy(&selector, &RegionSelector::selectionCancelled);
    QKeyEvent event(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);

    selector.keyPressEvent(&event);

    QCOMPARE(cancelledSpy.count(), 0);
    QVERIFY(!event.isAccepted());
}

void tst_RegionSelectorTransientUiCancelGuard::testEmojiPickerIsNotBlockingTransientUi()
{
    auto* selector = new HeadlessRegionSelector;
    selector->setAttribute(Qt::WA_DeleteOnClose, false);
    installHeadlessTransientUi(*selector);

    selector->m_emojiPickerPopup = new HeadlessEmojiPickerPopup();
    selector->m_emojiPickerPopup->showAt(QRect(QPoint(10, 10), QSize(1, 1)));

    QVERIFY(selector->m_emojiPickerPopup);
    QVERIFY(selector->m_emojiPickerPopup->isVisible());
    QVERIFY(!selector->hasBlockingTransientUiOpen());
}

void tst_RegionSelectorTransientUiCancelGuard::testOCRResultCloseKeepsCaptureSession()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    installHeadlessTransientUi(selector);

    const OCRResult result = makeDetectedTextResult();

    QSignalSpy cancelledSpy(&selector, &RegionSelector::selectionCancelled);

    selector.showOCRResultDialog(result);
    QCoreApplication::processEvents();

    verifyDialogCloseKeepsCapture<OCRResultViewModel>(selector, cancelledSpy, QStringLiteral("OCRResultDialog.qml"));
}

void tst_RegionSelectorTransientUiCancelGuard::testOCRNoTextOpensEditorWithVerticalRetry_data()
{
    QTest::addColumn<bool>("quick");
    QTest::newRow("toolbar") << false;
    QTest::newRow("quick") << true;
}

void tst_RegionSelectorTransientUiCancelGuard::testOCRNoTextOpensEditorWithVerticalRetry()
{
    QFETCH(bool, quick);
    auto& settings = OCRSettingsManager::instance();
    const OCRBehavior previous = settings.behavior();
    settings.setBehavior(OCRBehavior::ShowEditor);
    auto restore = qScopeGuard([&]() { settings.setBehavior(previous); });

    OCRResult noText;
    noText.error = ocrNoTextDetectedError();

    {
        // Without the source image there is nothing to retry: keep the toast.
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        installHeadlessTransientUi(selector);
        selector.onOCRComplete(noText);
        QCoreApplication::processEvents();
        QVERIFY(!findHeadlessDialog(selector, QStringLiteral("OCRResultDialog.qml")));
    }

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    installHeadlessTransientUi(selector);
    if (quick) selector.setQuickOCRMode();
    QPixmap source(40, 120);
    source.fill(Qt::white);
    selector.onOCRComplete(noText, source);
    QCoreApplication::processEvents();

    QVERIFY(findHeadlessDialog(selector, QStringLiteral("OCRResultDialog.qml")));
    auto* vm = selector.findChild<OCRResultViewModel*>();
    QVERIFY(vm);
    QVERIFY(vm->text().isEmpty());
    QVERIFY(vm->verticalRetryAvailable());
    vm->close();
    QCoreApplication::processEvents();
    QCOMPARE(selector.m_isClosing, quick);
}

void tst_RegionSelectorTransientUiCancelGuard::testQuickOCREditorCloseEndsSession()
{
    auto& settings = OCRSettingsManager::instance();
    const OCRBehavior previous = settings.behavior();
    settings.setBehavior(OCRBehavior::ShowEditor);
    auto restore = qScopeGuard([&]() { settings.setBehavior(previous); });

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    installHeadlessTransientUi(selector);
    const OCRResult result = makeDetectedTextResult();
    completeQuickOcr(selector, result);

    // Recognized text opens the editor and the session waits for it.
    QVERIFY(findHeadlessDialog(selector, QStringLiteral("OCRResultDialog.qml")));
    QVERIFY(!selector.m_isClosing);
    auto* vm = selector.findChild<OCRResultViewModel*>();
    QVERIFY(vm);
    QCOMPARE(vm->text(), result.text);
    QSignalSpy copiedSpy(vm, &OCRResultViewModel::textCopied);

    vm->close();
    QCoreApplication::processEvents();

    QCOMPARE(copiedSpy.count(), 0);
    QVERIFY(selector.m_isClosing);
}

void tst_RegionSelectorTransientUiCancelGuard::testQuickOCREditorLoadFailureEndsSession()
{
    auto& settings = OCRSettingsManager::instance();
    const OCRBehavior previous = settings.behavior();
    settings.setBehavior(OCRBehavior::ShowEditor);
    auto restore = qScopeGuard([&]() { settings.setBehavior(previous); });

    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.m_dialogFactory =
        [](const QUrl& qmlSource, QObject* viewModel, const QString& contextPropertyName, QObject* parent) {
            auto* dialog = new HeadlessQmlDialog(qmlSource, viewModel, contextPropertyName, parent);
            dialog->m_prepareSucceeds = false;
            return dialog;
        };
    completeQuickOcr(selector, makeDetectedTextResult());

    // An editor that cannot load is an error, not a quiet close.
    auto* dialog = findHeadlessDialog(selector, QStringLiteral("OCRResultDialog.qml"));
    QVERIFY(!dialog || dialog->showMode() == HeadlessQmlDialog::ShowMode::None);
    QVERIFY(selector.m_isClosing);
}

void tst_RegionSelectorTransientUiCancelGuard::testOCRResultCopyTextClosesViewModel()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    const OCRResult result = makeDetectedTextResult();

    OCRResultViewModel vm;
    vm.setOCRResult(result);

    QSignalSpy copiedSpy(&vm, &OCRResultViewModel::textCopied);
    QSignalSpy closedSpy(&vm, &OCRResultViewModel::dialogClosed);

    vm.copyText();

    QCOMPARE(copiedSpy.count(), 1);
    QCOMPARE(copiedSpy.takeFirst().at(0).toString(), QStringLiteral("Detected text"));
    QCOMPARE(closedSpy.count(), 1);
}

void tst_RegionSelectorTransientUiCancelGuard::testOCRResultCopyAsTsvClosesViewModel()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    OCRResult result;
    result.success = true;
    result.text = QStringLiteral("Name Score Rank\nAlice 95 1\nBob 88 2");
    result.blocks = {
        makeOcrBlock(QStringLiteral("Name"), 0.10, 0.10),
        makeOcrBlock(QStringLiteral("Score"), 0.315, 0.102),
        makeOcrBlock(QStringLiteral("Rank"), 0.57, 0.099),
        makeOcrBlock(QStringLiteral("Alice"), 0.102, 0.145),
        makeOcrBlock(QStringLiteral("95"), 0.318, 0.147),
        makeOcrBlock(QStringLiteral("1"), 0.572, 0.143),
        makeOcrBlock(QStringLiteral("Bob"), 0.098, 0.19),
        makeOcrBlock(QStringLiteral("88"), 0.314, 0.191),
        makeOcrBlock(QStringLiteral("2"), 0.568, 0.189),
    };

    OCRResultViewModel vm;
    vm.setOCRResult(result);
    // Table detection completes asynchronously after the text is available.
    QTRY_VERIFY(vm.hasTsv());

    QSignalSpy copiedSpy(&vm, &OCRResultViewModel::textCopied);
    QSignalSpy closedSpy(&vm, &OCRResultViewModel::dialogClosed);

    vm.copyAsTsv();

    QCOMPARE(copiedSpy.count(), 1);
    QCOMPARE(copiedSpy.takeFirst().at(0).toString(),
             QStringLiteral("Name\tScore\tRank\nAlice\t95\t1\nBob\t88\t2"));
    QCOMPARE(closedSpy.count(), 1);
}

void tst_RegionSelectorTransientUiCancelGuard::testQRCodeResultCloseKeepsCaptureSession()
{
    RegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    installHeadlessTransientUi(selector);

    QSignalSpy cancelledSpy(&selector, &RegionSelector::selectionCancelled);

    selector.onQRCodeComplete(true,
                              QStringLiteral("https://example.com"),
                              QStringLiteral("QR_CODE"),
                              QString(),
                              QPixmap());
    QCoreApplication::processEvents();

    verifyDialogCloseKeepsCapture<QRCodeResultViewModel>(selector, cancelledSpy, QStringLiteral("QRCodeResultDialog.qml"));
}

void tst_RegionSelectorTransientUiCancelGuard::testWidgetEscapeCancelsWithoutBlockingUi()
{
    HeadlessRegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);

    QSignalSpy cancelledSpy(&selector, &RegionSelector::selectionCancelled);
    QKeyEvent event(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);

    selector.keyPressEvent(&event);

    QCOMPARE(cancelledSpy.count(), 1);
}

void tst_RegionSelectorTransientUiCancelGuard::testAppEscapeCancelsWithoutBlockingUi()
{
    HeadlessRegionSelector selector;
    selector.setAttribute(Qt::WA_DeleteOnClose, false);

    const FilteredEvent outcome = filterAppEvent(
        selector, QKeyEvent(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier));

    QVERIFY(outcome.handled);
    QCOMPARE(outcome.cancelledCount, 1);
}

QTEST_MAIN(tst_RegionSelectorTransientUiCancelGuard)
#include "tst_TransientUiCancelGuard.moc"
