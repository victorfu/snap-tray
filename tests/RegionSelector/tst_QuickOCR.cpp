#include "../ClipboardTestIsolation.h"
#include <QtTest/QtTest>

#include <QAccessible>
#include <QClipboard>
#include <QQuickItem>
#include <QQuickWindow>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QtQml/qqmlextensionplugin.h>
#include "RegionSelector.h"
#include "OCRManager.h"
#include "qml/QmlToast.h"
#include "RegionSelectorTestAccess.h"
#include "detection/OCRTypes.h"
#include "region/RegionInputHandler.h"
#include "region/SelectionStateManager.h"
#include "settings/OCRSettingsManager.h"
#include "settings/RegionCaptureSettingsManager.h"
#include "qml/RegionToolbarViewModel.h"

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

namespace {

enum class Entry { Drag, FullScreenClick, WindowClick };

const QRect kSeededWindow(30, 30, 200, 120);
const QPoint kPressPos(40, 40);
const QPoint kDragEndPos(180, 150);

QStringList g_announcements;

void recordAnnouncement(QAccessibleEvent* event)
{
    if (event->type() == QAccessible::Announcement) {
        auto* item = qobject_cast<QQuickItem*>(event->object());
        QVERIFY(item && item->window() && item->window()->isVisible());
        QVERIFY(event->accessibleInterface());
        QCOMPARE(event->accessibleInterface()->role(), QAccessible::AlertMessage);
        QCOMPARE(static_cast<QAccessibleAnnouncementEvent*>(event)->politeness(),
                 QAccessible::AnnouncementPoliteness::Assertive);
        g_announcements << static_cast<QAccessibleAnnouncementEvent*>(event)->message();
    }
}

} // namespace

Q_DECLARE_METATYPE(Entry)

class tst_RegionSelectorQuickOCR : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void testReleaseRunsOCROnce_data();
    void testReleaseRunsOCROnce();
    void testIncompleteSelectionEndsSession();
    void testHintSuppressedByGesture();
    void testHintTextFollowsBehavior();
    void testAnnouncesStatusNotText();
    void profileQuickOCR();

private:
    static void initializeSelector(RegionSelector& selector, QPixmap* background = nullptr);
    static void gesture(RegionSelector& selector, Entry entry);

    OCRBehavior m_previousBehavior = OCRBehavior::DirectCopy;
};

void tst_RegionSelectorQuickOCR::init()
{
    m_previousBehavior = OCRSettingsManager::instance().behavior();
    OCRSettingsManager::instance().setBehavior(OCRBehavior::DirectCopy);
}

void tst_RegionSelectorQuickOCR::cleanup()
{
    OCRSettingsManager::instance().setBehavior(m_previousBehavior);
}

void tst_RegionSelectorQuickOCR::initializeSelector(RegionSelector& selector, QPixmap* background)
{
    selector.setAttribute(Qt::WA_DeleteOnClose, false);
    selector.setQuickOCRMode();
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    QPixmap pixels(screen->size());
    pixels.fill(Qt::white);
    selector.initializeForScreen(screen, pixels);
    if (background) *background = pixels;
}

void tst_RegionSelectorQuickOCR::gesture(RegionSelector& selector, Entry entry)
{
    if (entry == Entry::WindowClick) {
        RegionSelectorTestAccess::seedDetectedWindowHighlight(selector, kSeededWindow);
    }
    RegionSelectorTestAccess::dispatchMousePress(selector, kPressPos);
    if (entry != Entry::Drag) {
        RegionSelectorTestAccess::dispatchMouseRelease(selector, kPressPos);
        return;
    }
    QMouseEvent move(QEvent::MouseMove, QPointF(kDragEndPos), QPointF(kDragEndPos),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    selector.m_inputHandler->handleMouseMove(&move);
    RegionSelectorTestAccess::dispatchMouseRelease(selector, kDragEndPos);
}

void tst_RegionSelectorQuickOCR::testReleaseRunsOCROnce_data()
{
    QTest::addColumn<Entry>("entry");
    QTest::addColumn<bool>("cancel");
    QTest::addColumn<bool>("success");
    QTest::addColumn<QString>("text");
    QTest::addColumn<QString>("error");
    const QString none;
    QTest::newRow("drag") << Entry::Drag << false << true << QStringLiteral("Hello 世界") << none;
    QTest::newRow("fullscreen") << Entry::FullScreenClick << false << true
                                << QStringLiteral("Full screen") << none;
    QTest::newRow("window-click") << Entry::WindowClick << false << true
                                  << QStringLiteral("Window") << none;
    QTest::newRow("cancel-while-busy") << Entry::Drag << true << true
                                       << QStringLiteral("Late result") << none;
    QTest::newRow("failure") << Entry::Drag << false << false << none << none;
    QTest::newRow("engine-error") << Entry::Drag << false << false << none
                                  << QStringLiteral("engine failed");
    QTest::newRow("no-text") << Entry::Drag << false << false << none << ocrNoTextDetectedError();
    QTest::newRow("blank") << Entry::Drag << false << true << QStringLiteral("  ") << none;
}

void tst_RegionSelectorQuickOCR::testReleaseRunsOCROnce()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QFETCH(Entry, entry);
    QFETCH(bool, cancel);
    QFETCH(bool, success);
    QFETCH(QString, text);
    QFETCH(QString, error);
    auto* clipboard = QGuiApplication::clipboard();
    clipboard->setText(QStringLiteral("keep"));

    RegionSelector quick;
    QPixmap background;
    initializeSelector(quick, &background);
    QSignalSpy quickPinned(&quick, &RegionSelector::regionSelected);
    QSignalSpy quickCopied(&quick, &RegionSelector::copyRequested);
    RegionSelector::OCRCompletion complete;
    QPixmap recognized;
    int requests = 0;
    quick.m_ocrRunnerOverride = [&](const QPixmap& pixels, const auto& callback) {
        ++requests;
        complete = callback;
        recognized = pixels;
    };
    gesture(quick, entry);

    // The release itself starts recognition, exactly once.
    QCOMPARE(requests, 1);
    auto& settings = RegionCaptureSettingsManager::instance();
    QSignalSpy rebuilds(quick.m_toolbarViewModel, &ToolbarViewModelBase::buttonsChanged);
    settings.setHiddenToolbarTools({"OCR", "LiveText"});
    settings.setHiddenToolbarTools({});
    QCOMPARE(rebuilds.size(), 0);
    quick.performOCR();
    QCOMPARE(requests, 1);
    QVERIFY(!RegionSelectorTestAccess::toolbarVisible(quick));

    // The crop is the selection at native resolution.
    QVERIFY(!recognized.isNull());
    const QRect selection = quick.m_selectionManager->selectionRect().normalized();
    const QRect expected = entry == Entry::WindowClick ? kSeededWindow
        : entry == Entry::FullScreenClick ? quick.rect() : selection;
    QCOMPARE(selection, expected);
    QCOMPARE(recognized.size(), (QSizeF(expected.size()) * quick.m_devicePixelRatio).toSize());
    if (entry == Entry::Drag) QVERIFY(recognized.width() < background.width());

    // While recognition runs, capture shortcuts and clicks do nothing.
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    quick.keyPressEvent(&enter);
    QKeyEvent copyKey(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
    quick.keyPressEvent(&copyKey);
    QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(kPressPos), QPointF(kPressPos),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    quick.mouseDoubleClickEvent(&doubleClick);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(kPressPos), QPointF(kPressPos),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    quick.mousePressEvent(&press);
    QVERIFY(!quick.m_isClosing);
    QCOMPARE(requests, 1);
    QCOMPARE(quick.m_selectionManager->selectionRect().normalized(), expected);

    if (cancel) {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        quick.keyPressEvent(&escape);
        QVERIFY(quick.m_isClosing);
    }
    OCRResult result;
    result.success = success;
    result.text = text;
    result.error = error;
    complete(result);

    QVERIFY(quick.m_isClosing);
    QCOMPARE(quickPinned.count(), 0);
    QCOMPARE(quickCopied.count(), 0);
    const bool copies = success && !cancel && !text.trimmed().isEmpty();
    QCOMPARE(clipboard->text(), copies ? text : QStringLiteral("keep"));
}

void tst_RegionSelectorQuickOCR::testIncompleteSelectionEndsSession()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QGuiApplication::clipboard()->setText(QStringLiteral("keep"));
    RegionSelector selector;
    initializeSelector(selector);
    int requests = 0;
    selector.m_ocrRunnerOverride = [&](const QPixmap&, const auto&) { ++requests; };

    // No selection to recognize: the overlay must not stay open and idle.
    selector.performOCR();

    QCOMPARE(requests, 0);
    QVERIFY(selector.m_isClosing);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("keep"));
}

void tst_RegionSelectorQuickOCR::testHintSuppressedByGesture()
{
    {
        RegionSelector idle;
        initializeSelector(idle);
        QVERIFY(!idle.quickOCRHintSuppressed());
    }
    {
        // A press over a detected window starts no selection yet.
        RegionSelector pendingClick;
        initializeSelector(pendingClick);
        RegionSelectorTestAccess::seedDetectedWindowHighlight(pendingClick, kSeededWindow);
        RegionSelectorTestAccess::dispatchMousePress(pendingClick, kPressPos);
        QVERIFY(!pendingClick.m_selectionManager->hasActiveSelection());
        QVERIFY(pendingClick.quickOCRHintSuppressed());
    }
    {
        RegionSelector dragging;
        initializeSelector(dragging);
        RegionSelectorTestAccess::dispatchMousePress(dragging, kPressPos);
        QMouseEvent move(QEvent::MouseMove, QPointF(kDragEndPos), QPointF(kDragEndPos),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        dragging.m_inputHandler->handleMouseMove(&move);
        QVERIFY(dragging.quickOCRHintSuppressed());
    }
    {
        RegionSelector cancelled;
        initializeSelector(cancelled);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        cancelled.keyPressEvent(&escape);
        QVERIFY(cancelled.quickOCRHintSuppressed());
    }
}

void tst_RegionSelectorQuickOCR::testHintTextFollowsBehavior()
{
    RegionSelector selector;
    initializeSelector(selector);
    const QString copyHint = selector.quickOCRHintText();
    OCRSettingsManager::instance().setBehavior(OCRBehavior::ShowEditor);
    const QString editHint = selector.quickOCRHintText();

    QVERIFY(copyHint.contains(QStringLiteral("copy")));
    QVERIFY(editHint.contains(QStringLiteral("edit")));
    QVERIFY(copyHint != editHint);
}

void tst_RegionSelectorQuickOCR::testAnnouncesStatusNotText()
{
    REQUIRE_ISOLATED_QT_CLIPBOARD();
    QAccessible::setActive(true);
    if (!QAccessible::isActive()) {
        QSKIP("This platform plugin has no accessibility backend to activate");
    }
    g_announcements.clear();
    const auto previousHandler = QAccessible::installUpdateHandler(recordAnnouncement);
    auto restore = qScopeGuard([&] {
        QAccessible::installUpdateHandler(previousHandler);
        QAccessible::setActive(false);
    });

    // Both shows are queued for the same event-loop turn. Only the newest
    // generation may announce, even though both callbacks share one view.
    using Toast = SnapTray::QmlToast;
    auto& toast = Toast::screenToast();
    toast.showToast(Toast::Level::Error, QStringLiteral("Superseded"));
    toast.showToast(Toast::Level::Error, QStringLiteral("Replacement"));
    QTRY_COMPARE(g_announcements, QStringList{QStringLiteral("Replacement")});
    g_announcements.clear();

    const QString secret = QStringLiteral("Private recognized words");
    for (const bool success : {true, false}) {
        RegionSelector selector;
        initializeSelector(selector);
        RegionSelector::OCRCompletion complete;
        selector.m_ocrRunnerOverride = [&](const QPixmap&, const auto& callback) {
            complete = callback;
        };
        gesture(selector, Entry::Drag);
        QVERIFY(complete);
        OCRResult result;
        result.success = success;
        result.text = success ? secret : QString();
        if (!success) result.error = secret;
        complete(result);
        QTRY_COMPARE(g_announcements.size(), success ? 1 : 2);
    }

    RegionSelector regular;
    OCRResult failure;
    failure.error = secret;
    regular.onOCRComplete(failure, QPixmap());
    QTRY_COMPARE(g_announcements.size(), 3);
    QVERIFY(g_announcements.at(0).contains(QString::number(secret.length())));
    for (const QString& message : std::as_const(g_announcements)) {
        QVERIFY(!message.isEmpty());
        QVERIFY(!message.contains(secret));
    }
}

void tst_RegionSelectorQuickOCR::profileQuickOCR()
{
    if (!qEnvironmentVariableIsSet("SNAPTRAY_PROFILE_QUICK_OCR") ||
        QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        QSKIP("Opt-in native OCR benchmark: set SNAPTRAY_PROFILE_QUICK_OCR (4K for the large "
              "image) and run with -platform offscreen for an isolated clipboard");
    }
    const bool large = qgetenv("SNAPTRAY_PROFILE_QUICK_OCR") == "4K";
    const QSize size = large ? QSize(3840, 2160) : QSize(320, 96);
    QPixmap image(size);
    image.fill(Qt::white);
    QPainter paint(&image);
    QFont font;
    font.setPixelSize(36);
    paint.setFont(font);
    paint.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("SnapTray 2026"));
    paint.end();

    auto& settings = OCRSettingsManager::instance();
    const auto previous = settings.behavior();
    auto restore = qScopeGuard([&] { settings.setBehavior(previous); });
    settings.setBehavior(OCRBehavior::DirectCopy);
    auto* clipboard = QGuiApplication::clipboard();
    constexpr int warmSamples = 30;
    for (int i = 0; i <= warmSamples; ++i) {
        clipboard->clear();
        RegionSelector selector;
        selector.setAttribute(Qt::WA_DeleteOnClose, false);
        selector.setQuickOCRMode();
        selector.m_backgroundPixmap = image;
        selector.m_devicePixelRatio = 1.0;
        selector.m_selectionManager->setBounds(image.rect());
        selector.m_selectionManager->setFromDetectedWindow(image.rect());
        QElapsedTimer timer;
        qint64 elapsed = -1;
        connect(clipboard, &QClipboard::dataChanged, &selector, [&] {
            if (elapsed < 0) elapsed = timer.nsecsElapsed();
        });
        timer.start();
        selector.performOCR();
        // Allow the session's cold Vision deadline to expire before the test's.
        QTRY_VERIFY_WITH_TIMEOUT(selector.m_isClosing, 65000);
        QVERIFY(clipboard->text().contains(QStringLiteral("2026")));
        QVERIFY(!OCRManager::needsModelWarmup(settings.languages()));
        QVERIFY(elapsed > 0);
        qInfo().noquote() << QStringLiteral("CapturePerf QuickOCR.%1.%2 elapsedMs=%3")
            .arg(large ? "4K" : "small", i == 0 ? "cold" : "warm")
            .arg(elapsed / 1'000'000.0, 0, 'f', 3);
    }
}


QTEST_MAIN(tst_RegionSelectorQuickOCR)
#include "tst_QuickOCR.moc"
