#include <QtTest/QtTest>

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QMenu>
#include <QPixmap>
#include <QPointer>
#include <QQuickItem>
#include <QQuickView>
#include <QScreen>
#include <QSignalSpy>
#include <QtMath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "../RegionSelector/RegionSelectorTestAccess.h"
#include "qml/RegionToolbarViewModel.h"
#include "region/RegionSettingsHelper.h"
#include "tools/ToolId.h"
#include "CaptureManager.h"
#include "RegionSelector.h"
#include "WindowDetector.h"
#include "capture/OwnWindowCaptureHider.h"
#include "qml/QmlDelayedCaptureIndicator.h"
#include "settings/RegionCaptureSettingsManager.h"

namespace {

// Countdown ticks are one second in production; tests shorten them.
constexpr int kTestTickMs = 20;
constexpr int kIndicatorRenderSettleMs = 100;
constexpr int kIndicatorSurfaceCatchUpMs = 2000;

QPixmap solidSnapshot(QScreen* screen)
{
    const qreal dpr = screen->devicePixelRatio();
    QPixmap pixmap(screen->geometry().size() * dpr);
    pixmap.fill(Qt::darkCyan);
    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

QList<int> countdownValues(const QSignalSpy& spy)
{
    QList<int> values;
    for (const QList<QVariant>& arguments : spy) {
        values.append(arguments.at(0).toInt());
    }
    return values;
}

} // namespace

class tst_DelayedCapture : public QObject
{
    Q_OBJECT

private slots:
    void testCaptureStartCollectsTopLevelTargetsBeforeReveal();
    void captureOverModal_ignoresEventsFromClosingIt();
    void selectorTakesClicksAsSoonAsItIsShown();
    void profileRegionStartup();
    void cleanup();
    void toolbar_recapturesOriginalSelection();
    void hotkeyReportsReturnToCapture_data()
    {
        QTest::addColumn<bool>("otherScreen");
        QTest::addColumn<QString>("obstacle");
        QTest::addColumn<bool>("resumes");
#ifdef Q_OS_MACOS
        QTest::newRow("same screen") << false << QString() << true;
#endif
        QTest::newRow("same screen, exporting") << false << "export" << false;
        QTest::newRow("same screen, menu open") << false << "menu" << false;
        QTest::newRow("other screen") << true << QString() << true;
        QTest::newRow("other screen, exporting") << true << "export" << false;
        QTest::newRow("other screen, menu open") << true << "menu" << false;
        QTest::newRow("other screen, cursor only") << true << "cursor" << false;
    }
    // #532: the hotkey ends an earlier visit to the Library or a pin, but only
    // when it really brings the user back to the capture.
    void hotkeyReportsReturnToCapture()
    {
        QFETCH(bool, otherScreen);
        QFETCH(QString, obstacle);
        QFETCH(bool, resumes);
        const auto screens = QGuiApplication::screens();
        if (QGuiApplication::platformName() != QStringLiteral("offscreen") || screens.size() < 2) {
            QSKIP("Requires two virtual screens");
        }
        auto* first = screens.first();
        auto* target = otherScreen ? screens.at(1) : first;
        QCursor::setPos(first->geometry().center());
        CaptureManager manager(nullptr);
        manager.m_snapshotOverride = solidSnapshot;
        // Without a selection, no toolbar appears. It needs native windows on macOS.
        manager.startRegionCapture(false);
        QPointer<RegionSelector> selector = manager.m_regionSelector;
        QVERIFY(selector && selector->isVisible());
        auto cleanup = qScopeGuard([&] {
            RegionSelectorTestAccess::setExportInProgress(*selector, false);
            closeSelector(manager);
        });
        selector->deferScreenSwitchUntilCursorReturns(); // Only the hotkey may switch screens here.
        QCoreApplication::processEvents();
        QSignalSpy resumed(selector, &RegionSelector::captureResumed);
        QCursor::setPos(target->geometry().center());
        QCOMPARE(QGuiApplication::screenAt(QCursor::pos()), target);
        if (obstacle == "export") RegionSelectorTestAccess::setExportInProgress(*selector, true);
        QMenu menu;
        menu.addAction("Item");
        if (obstacle == "menu") {
            menu.popup(target->geometry().center());
            QCOMPARE(QApplication::activePopupWidget(), &menu);
        }
        if (obstacle == "cursor") {
            QVERIFY(selector->switchToScreen(target, true));
        } else {
            manager.cycleOrSwitchCaptureScreenByCursor();
        }
        if (resumes) QCOMPARE(selector->geometry(), target->geometry());
        QCOMPARE(resumed.count(), resumes ? 1 : 0);
    }
    void hiddenSaveKeepsCaptureActive()
    {
        CaptureManager manager(nullptr);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        manager.startPresetRegionCapture(screen, QRect(screen->geometry().topLeft(), QSize(140, 90)),
                                         solidSnapshot(screen));
        QPointer<RegionSelector> selector = manager.m_regionSelector;
        QVERIFY(selector);
        auto cleanup = qScopeGuard([&] { closeSelector(manager); });
        RegionSelectorTestAccess::setExportInProgress(*selector, true);
        selector->hide();
        QVERIFY(manager.isActive());
        QSignalSpy started(&manager, &CaptureManager::captureStarted);
        manager.startRegionCapture();
        QVERIFY(!manager.startHistoryReplay(QStringLiteral("missing")));
        QVERIFY(started.isEmpty());
        QCOMPARE(manager.m_regionSelector, selector);
        QVERIFY(!selector->isVisible());
        RegionSelectorTestAccess::setExportInProgress(*selector, false);
        QVERIFY(!manager.isActive());
    }
    void cutoutLocksDelayAndLibrary()
    {
        CaptureManager manager(nullptr);
        auto* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen);
        const QRect region(16, 20, 140, 90);
        manager.startPresetRegionCapture(screen, region.translated(screen->geometry().topLeft()), solidSnapshot(screen));
        QPointer<RegionSelector> selector = manager.m_regionSelector;
        QVERIFY(selector);
        auto* vm = selector->findChild<RegionToolbarViewModel*>();
        auto* helper = selector->findChild<RegionSettingsHelper*>();
        QTRY_VERIFY(vm && helper && vm->canDelayCapture());
        auto gate = std::make_shared<QSemaphore>();
        auto release = qScopeGuard([&] { gate->release(); closeSelector(manager); });
        RegionSelectorTestAccess::setCutoutProvider(*selector, [gate](const QImage& source) {
            gate->acquire();
            QImage mask(source.size(), QImage::Format_Grayscale8);
            mask.fill(255);
            mask.scanLine(0)[0] = 0;
            return SnapTray::ForegroundCutout::MaskResult{mask, SnapTray::ForegroundCutout::Status::Success};
        });
        QTemporaryDir history;
        QVERIFY(history.isValid());
        const auto oldPath = qgetenv("SNAPTRAY_HISTORY_DIR");
        qputenv("SNAPTRAY_HISTORY_DIR", history.path().toUtf8());
        auto restore = qScopeGuard([&] {
            if (oldPath.isNull()) qunsetenv("SNAPTRAY_HISTORY_DIR");
            else qputenv("SNAPTRAY_HISTORY_DIR", oldPath);
        });
        auto request = RegionSelectorTestAccess::currentHistoryRequest(*selector);
        QVERIFY(request);
        request->resultImage = request->canvasImage.copy(0, 0, 10, 10);
        auto entry = SnapTray::HistoryStore::writeCaptureSession(*request);
        QVERIFY(entry);
        const auto key = selector->backgroundPixmap().cacheKey();
        QSignalSpy delay(selector, &RegionSelector::delayedCaptureRequested);
        vm->handleButtonClicked(int(ToolId::RemoveBackground));
        QVERIFY(vm->cutoutBusy());
        for (bool ready : {false, true}) {
            if (ready) {
                gate->release();
                QTRY_VERIFY(RegionSelectorTestAccess::cutoutReady(*selector));
            }
            QVERIFY(!vm->canDelayCapture());
            vm->handleButtonClicked(int(ToolId::DelayedCapture));
            emit helper->captureDelaySelected(3);
            QCoreApplication::sendPostedEvents(selector, QEvent::MetaCall);
            QVERIFY(!manager.startHistoryReplay(entry->id));
            QCOMPARE(selector->backgroundPixmap().cacheKey(), key);
            QCOMPARE(RegionSelectorTestAccess::selectionRect(*selector), region);
            QVERIFY(vm->cutoutActive());
            QVERIFY(!manager.isDelayedCapturePending());
            QVERIFY(delay.isEmpty());
        }
        vm->handleButtonClicked(int(ToolId::RemoveBackground));
        QVERIFY(vm->canDelayCapture());
        QVERIFY(manager.startHistoryReplay(entry->id));
        QVERIFY(!vm->cutoutAllowed());
    }

    void countdown_ticksHidesIndicatorThenOpensRegionSelector();
    void cancel_stopsCountdownWithoutGrabbing();
    void cancel_duringSettleDelayDoesNotGrab();
    void cancelCapture_alsoCancelsCountdown();
    void secondStart_whilePendingIsIgnored();
    void otherEntryPoints_rejectedWhilePending();
    void invalidDelay_fallsBackToDefault();
    void indicator_fitsContentAcrossScreens_data();
    void indicator_fitsContentAcrossScreens();

private:
    void closeSelector(CaptureManager& manager);
};

void tst_DelayedCapture::closeSelector(CaptureManager& manager)
{
    if (manager.m_regionSelector) {
        QPointer<RegionSelector> selector = manager.m_regionSelector;
        selector->close();
        QTRY_VERIFY(!selector);
    }
}

void tst_DelayedCapture::cleanup()
{
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void tst_DelayedCapture::countdown_ticksHidesIndicatorThenOpensRegionSelector()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs;

    int grabs = 0;
    bool indicatorVisibleAtGrab = true;
    bool pendingAtGrab = true;
    manager.m_snapshotOverride = [&](QScreen* screen) {
        ++grabs;
        indicatorVisibleAtGrab = manager.m_delayedCaptureIndicator
            && manager.m_delayedCaptureIndicator->isVisible();
        pendingAtGrab = manager.isDelayedCapturePending();
        return solidSnapshot(screen);
    };
    QSignalSpy started(&manager, &CaptureManager::captureStarted);
    QSignalSpy cancelled(&manager, &CaptureManager::captureCancelled);
    QSignalSpy state(&manager, &CaptureManager::delayedCaptureStateChanged);
    QSignalSpy countdown(&manager, &CaptureManager::delayedCaptureCountdownChanged);

    manager.startDelayedRegionCapture(3, false);

    // Counting down: the capture owns the screen but nothing is grabbed yet.
    QVERIFY(manager.isDelayedCapturePending());
    QVERIFY(manager.isActive());
    QCOMPARE(manager.delayedCaptureRemainingSeconds(), 3);
    QCOMPARE(grabs, 0);
    QCOMPARE(started.count(), 0);
    QVERIFY(manager.m_delayedCaptureIndicator);
    QVERIFY(manager.m_delayedCaptureIndicator->isVisible());
    QVERIFY(manager.m_delayedCaptureIndicator->window());
    // The indicator must never take input away from the UI being captured.
    QVERIFY(manager.m_delayedCaptureIndicator->window()->flags().testFlag(
        Qt::WindowTransparentForInput));
    QVERIFY(manager.m_delayedCaptureIndicator->window()->flags().testFlag(
        Qt::WindowDoesNotAcceptFocus));

    QTRY_COMPARE(grabs, 1);
    QVERIFY(!indicatorVisibleAtGrab);
    QVERIFY(!pendingAtGrab);
    QVERIFY(!manager.m_delayedCaptureIndicator->isVisible());
    QCOMPARE(countdownValues(countdown), (QList<int>{3, 2, 1, 0}));
    QCOMPARE(state.count(), 2);
    QCOMPARE(state.at(0).at(0).toBool(), true);
    QCOMPARE(state.at(1).at(0).toBool(), false);

    // The countdown hands over to an ordinary region capture.
    QCOMPARE(started.count(), 1);
    QCOMPARE(cancelled.count(), 0);
    QTRY_VERIFY(manager.m_regionSelector && manager.m_regionSelector->isVisible());
    QVERIFY(manager.isActive());
    QVERIFY(!manager.isDelayedCapturePending());

    closeSelector(manager);
}

void tst_DelayedCapture::toolbar_recapturesOriginalSelection()
{
    QVERIFY(QFile::exists(QStringLiteral(":/icons/icons/timer.svg")));
    CaptureManager manager(nullptr);
    auto* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect localRegion(16, 20, 140, 90);
    const QRect globalRegion = localRegion.translated(screen->geometry().topLeft());
    auto original = solidSnapshot(screen);
    original.fill(Qt::red);
    manager.startPresetRegionCapture(screen, globalRegion, original);
    QPointer<RegionSelector> first = manager.m_regionSelector;
    auto* toolbar = first->findChild<RegionToolbarViewModel*>();
    auto* helper = first->findChild<RegionSettingsHelper*>();
    QVERIFY(toolbar && helper);
    QTRY_VERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(*first));
    QTRY_VERIFY(toolbar->canDelayCapture());

    QDialog modal;
    bool modalVisibleAtGrab = false;
    int grabs = 0;
    QScreen* grabbedScreen = nullptr;
    manager.m_snapshotOverride = [&](QScreen* target) {
        ++grabs;
        grabbedScreen = target;
        modalVisibleAtGrab = modal.isVisible();
        return solidSnapshot(target);
    };
    QList<int> presets;
    // Present the menu without a native popup: macOS closes popups when the app's
    // activation changes, which on CI can end QMenu::exec() before the test acts.
    bool menuPresented = false;
    helper->m_menuPresenter = [&](QMenu* menu, const QPoint&) {
        menuPresented = true;
        const auto actions = menu->actions();
        for (auto* action : actions)
            presets << action->data().toInt();
        if (!actions.isEmpty()) actions.first()->trigger();
        return true;
    };
    toolbar->handleButtonClicked(int(ToolId::DelayedCapture));
    QVERIFY(menuPresented);
    QCOMPARE(presets, QList<int>({3, 5, 10}));
    QTRY_VERIFY(manager.isDelayedCapturePending());
    QVERIFY(!first || !first->isVisible());
    QCOMPARE(grabs, 0);
    QCOMPARE(manager.delayedCaptureRemainingSeconds(), 3);
    modal.open();
    QCOMPARE(QApplication::activeModalWidget(), &modal);
    for (int i = 0; i < 3; ++i)
        manager.tickDelayedCapture();
    QTRY_COMPARE(grabs, 1);
    QVERIFY(modalVisibleAtGrab);
    QVERIFY(!modal.isVisible());
    QVERIFY(!QApplication::activeModalWidget());
    QCOMPARE(grabbedScreen, screen);
    QVERIFY(manager.hasCompleteSelection());
    QCOMPARE(RegionSelectorTestAccess::selectionRect(*manager.m_regionSelector), localRegion);
    QCOMPARE(manager.m_regionSelector->backgroundPixmap().toImage().pixelColor(0, 0),
             QColor(Qt::darkCyan));
    // Repeating from the restored toolbar can be cancelled without another grab.
    auto* restored = manager.m_regionSelector.data();
    emit restored->delayedCaptureRequested(5, screen, localRegion);
    QVERIFY(manager.isDelayedCapturePending());
    manager.cancelDelayedCapture();
    QVERIFY(!manager.isActive());
    QVERIFY(manager.m_delayedLocalRegion.isEmpty());
    QVERIFY(!manager.m_delayedRegionScreen);
    QCOMPARE(grabs, 1);
}

void tst_DelayedCapture::cancel_stopsCountdownWithoutGrabbing()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs;
    int grabs = 0;
    manager.m_snapshotOverride = [&](QScreen* screen) {
        ++grabs;
        return solidSnapshot(screen);
    };
    QSignalSpy started(&manager, &CaptureManager::captureStarted);
    QSignalSpy cancelled(&manager, &CaptureManager::captureCancelled);
    QSignalSpy state(&manager, &CaptureManager::delayedCaptureStateChanged);

    manager.startDelayedRegionCapture(10);
    QVERIFY(manager.isDelayedCapturePending());
    QVERIFY(manager.m_delayedCaptureIndicator->isVisible());

    manager.cancelDelayedCapture();
    QVERIFY(!manager.isDelayedCapturePending());
    QVERIFY(!manager.isActive());
    QCOMPARE(manager.delayedCaptureRemainingSeconds(), 0);
    QVERIFY(!manager.m_delayedCaptureIndicator->isVisible());
    QCOMPARE(cancelled.count(), 1);
    QCOMPARE(state.count(), 2);
    QCOMPARE(state.at(1).at(0).toBool(), false);

    // A second cancel is a no-op.
    manager.cancelDelayedCapture();
    QCOMPARE(cancelled.count(), 1);

    // Nothing fires later: the stopped countdown never grabs or opens the selector.
    QTest::qWait(kTestTickMs * 12 + snaptray::capture::OwnWindowCaptureHider::kSettleDelayMs);
    QCOMPARE(grabs, 0);
    QCOMPARE(started.count(), 0);
    QVERIFY(!manager.m_regionSelector);
}

void tst_DelayedCapture::cancel_duringSettleDelayDoesNotGrab()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs;
    int grabs = 0;
    manager.m_snapshotOverride = [&](QScreen* screen) {
        ++grabs;
        return solidSnapshot(screen);
    };
    QSignalSpy countdown(&manager, &CaptureManager::delayedCaptureCountdownChanged);
    QSignalSpy cancelled(&manager, &CaptureManager::captureCancelled);

    manager.startDelayedRegionCapture(1);
    // Wait for the final tick: indicator hidden, grab scheduled after the settle delay.
    QTRY_COMPARE(countdownValues(countdown), (QList<int>{1, 0}));
    QVERIFY(manager.isDelayedCapturePending());
    QVERIFY(!manager.m_delayedCaptureIndicator->isVisible());

    manager.cancelDelayedCapture();
    QVERIFY(!manager.isDelayedCapturePending());
    QCOMPARE(cancelled.count(), 1);

    QTest::qWait(snaptray::capture::OwnWindowCaptureHider::kSettleDelayMs * 2);
    QCOMPARE(grabs, 0);
    QVERIFY(!manager.m_regionSelector);
}

void tst_DelayedCapture::cancelCapture_alsoCancelsCountdown()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs;
    QSignalSpy cancelled(&manager, &CaptureManager::captureCancelled);

    manager.startDelayedRegionCapture(10);
    QVERIFY(manager.isActive());

    // The CLI preempts active captures through cancelCapture().
    manager.cancelCapture();
    QVERIFY(!manager.isDelayedCapturePending());
    QVERIFY(!manager.isActive());
    QCOMPARE(cancelled.count(), 1);
}

void tst_DelayedCapture::secondStart_whilePendingIsIgnored()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs * 50;
    QSignalSpy state(&manager, &CaptureManager::delayedCaptureStateChanged);

    manager.startDelayedRegionCapture(3);
    QCOMPARE(manager.delayedCaptureRemainingSeconds(), 3);

    manager.startDelayedRegionCapture(10);
    QCOMPARE(manager.delayedCaptureRemainingSeconds(), 3);
    QCOMPARE(state.count(), 1);

    manager.cancelDelayedCapture();
    QVERIFY(!manager.isDelayedCapturePending());
}

void tst_DelayedCapture::otherEntryPoints_rejectedWhilePending()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs * 50;
    int grabs = 0;
    manager.m_snapshotOverride = [&](QScreen* screen) {
        ++grabs;
        return solidSnapshot(screen);
    };
    QSignalSpy started(&manager, &CaptureManager::captureStarted);

    manager.startDelayedRegionCapture(10);
    QVERIFY(manager.isDelayedCapturePending());

    manager.startRegionCapture(true);
    manager.startQuickPinCapture();
    manager.startFullScreenCapture();
    manager.startRegionCaptureWithPreset(QRect(0, 0, 10, 10), QGuiApplication::primaryScreen());

    QCOMPARE(started.count(), 0);
    QCOMPARE(grabs, 0);
    QVERIFY(!manager.isFullScreenCaptureInProgress());
    QVERIFY(!manager.m_regionSelector);
    QVERIFY(manager.isDelayedCapturePending());

    manager.cancelDelayedCapture();
}

void tst_DelayedCapture::invalidDelay_fallsBackToDefault()
{
    CaptureManager manager(nullptr);
    manager.m_delayedCaptureTickIntervalMs = kTestTickMs * 50;

    manager.startDelayedRegionCapture(0);
    QVERIFY(manager.isDelayedCapturePending());
    QCOMPARE(manager.delayedCaptureRemainingSeconds(),
             RegionCaptureSettingsManager::kDefaultDelayedCaptureSeconds);
    manager.cancelDelayedCapture();

    manager.startDelayedRegionCapture(RegionCaptureSettingsManager::kMaxDelayedCaptureSeconds + 1);
    QVERIFY(manager.isDelayedCapturePending());
    QCOMPARE(manager.delayedCaptureRemainingSeconds(),
             RegionCaptureSettingsManager::kDefaultDelayedCaptureSeconds);
    manager.cancelDelayedCapture();
}

void tst_DelayedCapture::indicator_fitsContentAcrossScreens_data()
{
    QTest::addColumn<int>("firstScreen");
    const auto screens = QGuiApplication::screens();
    for (int index = 0; index < screens.size(); ++index) {
        const QString name = QStringLiteral("%1-%2").arg(index).arg(screens.at(index)->name());
        QTest::newRow(qPrintable(name)) << index;
    }
}

void tst_DelayedCapture::indicator_fitsContentAcrossScreens()
{
    QFETCH(int, firstScreen);
    SnapTray::QmlDelayedCaptureIndicator indicator;
    auto screens = QGuiApplication::screens();
    QVERIFY(!screens.isEmpty());
    screens.move(firstScreen, 0);
    // Reuse the same native window in both directions across mixed-DPI screens.
    screens.append(screens.first());
    for (QScreen* screen : screens) {
        indicator.show(screen, 5);
        auto* view = qobject_cast<QQuickView*>(indicator.window());
        QVERIFY(view);
        QVERIFY(QTest::qWaitForWindowExposed(view));
        QCOMPARE(view->screen(), screen);
        auto* root = view->rootObject();
        QVERIFY(root);

        // Single-digit ticks keep the implicit size unchanged: this used to leave
        // the native window at the previous screen's pixel size. Also cover 10 -> 9.
        for (int seconds : {5, 4, 10, 9}) {
            indicator.setRemainingSeconds(seconds);
            QTest::qWait(kIndicatorRenderSettleMs);

            // A native surface smaller than the QML pill clips its right/bottom edges.
            QVERIFY(view->width() >= qFloor(root->implicitWidth()));
            QVERIFY(view->height() >= qFloor(root->implicitHeight()));
            QVERIFY(view->width() <= qCeil(root->implicitWidth()));
            QVERIFY(view->height() <= qCeil(root->implicitHeight()));
            // The rendered surface must follow the window to its new pixel
            // size. A virtual display (CI's) can hand back the previous frame
            // for a moment after a resize, so wait for it to catch up; one
            // that stays at the old size still fails.
            const qreal dpr = view->devicePixelRatio();
            const QSize expected(qFloor(view->width() * dpr), qFloor(view->height() * dpr));
            QImage image;
            QTRY_VERIFY2_WITH_TIMEOUT((image = view->grabWindow(),
                                       image.width() >= expected.width() && image.height() >= expected.height()),
                                      qPrintable(QStringLiteral("grabbed %1x%2, window needs %3x%4")
                                                     .arg(image.width()).arg(image.height())
                                                     .arg(expected.width()).arg(expected.height())),
                                      kIndicatorSurfaceCatchUpMs);
            const QString artifactDir = qEnvironmentVariable("SNAPTRAY_TEST_ARTIFACT_DIR");
            if (!artifactDir.isEmpty()) {
                QVERIFY(QDir().mkpath(artifactDir));
                QVERIFY(image.save(QDir(artifactDir).filePath(
                    QStringLiteral("indicator-%1-%2-%3.png")
                        .arg(firstScreen).arg(QGuiApplication::screens().indexOf(screen)).arg(seconds))));
            }
        }
        indicator.hide();
    }
}

void tst_DelayedCapture::profileRegionStartup()
{
#ifdef QT_DEBUG
    QSKIP("Use a Release build for timing");
#endif
    if (!qEnvironmentVariableIntValue("SNAPTRAY_PROFILE_REGION_STARTUP"))
        QSKIP("Opt-in synthetic capture");

    CaptureManager manager(nullptr);
    manager.m_snapshotOverride = solidSnapshot;
    QElapsedTimer timer;
    timer.start();
    manager.startRegionCapture(true);
    const auto ns = timer.nsecsElapsed();
    QVERIFY(manager.m_regionSelector);
    QVERIFY(manager.m_regionSelector->isVisible());
    QVERIFY(RegionSelectorTestAccess::initialRevealStateIsRevealed(*manager.m_regionSelector));
    qInfo().noquote() << QStringLiteral("CapturePerf Synthetic.startReturned elapsedMs=%1")
                            .arg(ns / 1'000'000.0, 0, 'f', 3);
    QCoreApplication::processEvents();
    closeSelector(manager);
}

void tst_DelayedCapture::testCaptureStartCollectsTopLevelTargetsBeforeReveal()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    CaptureManager manager(nullptr);
    if (!manager.m_windowDetector) {
        QSKIP("No window detector on this platform");
    }
    // Menus close when the selector activates, so the targets must already
    // be cached when the refresh returns, not after a worker finishes.
    manager.refreshWindowDetectorForCapture(QGuiApplication::primaryScreen());
    QVERIFY(manager.m_windowDetector->isRefreshComplete());
    QVERIFY(manager.m_windowDetector->isWindowCacheReady(WindowDetector::QueryMode::TopLevelOnly));
#else
    QSKIP("Checked on Windows and macOS only. Linux also collects targets synchronously");
#endif
}

void tst_DelayedCapture::captureOverModal_ignoresEventsFromClosingIt()
{
    // Closing the window in the frame moves the focus. The selector exists by
    // then, but must not take that for losing the focus itself.
    class FocusMovingModal : public QWidget
    {
    public:
        bool closed = false;

    protected:
        void hideEvent(QHideEvent* event) override
        {
            QWidget::hideEvent(event);
            closed = true;
            QEvent activate(QEvent::WindowActivate);
            QCoreApplication::sendEvent(this, &activate);
            QEvent deactivate(QEvent::ApplicationDeactivate);
            QCoreApplication::sendEvent(qApp, &deactivate);
        }
    };

    FocusMovingModal modal;
    modal.setWindowModality(Qt::ApplicationModal);
    modal.resize(120, 80);
    modal.show();
    QVERIFY(QTest::qWaitForWindowExposed(&modal));
    QCOMPARE(QApplication::activeModalWidget(), &modal);

    CaptureManager manager(nullptr);
    bool visibleInFrame = false;
    manager.m_snapshotOverride = [&](QScreen* screen) {
        visibleInFrame = modal.isVisible();
        return solidSnapshot(screen);
    };
    QSignalSpy cancelled(&manager, &CaptureManager::captureCancelled);
    manager.startRegionCapture(false);

    QVERIFY(visibleInFrame);
    QVERIFY(modal.closed);
    // A selector that closed itself is only deleted by the event loop.
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(cancelled.count(), 0);
    QVERIFY(manager.m_regionSelector && manager.m_regionSelector->isVisible());
    QVERIFY(manager.isActive());

    closeSelector(manager);
}

void tst_DelayedCapture::selectorTakesClicksAsSoonAsItIsShown()
{
#ifdef Q_OS_WIN
    // Checked before the event loop runs again: clicks pass through a
    // translucent window that has not painted yet.
    CaptureManager manager(nullptr);
    manager.m_snapshotOverride = solidSnapshot;
    manager.startRegionCapture(false);
    QVERIFY(manager.m_regionSelector && manager.m_regionSelector->isVisible());

    RECT bounds;
    const HWND selector = reinterpret_cast<HWND>(manager.m_regionSelector->winId());
    QVERIFY(GetWindowRect(selector, &bounds));
    const POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
    QCOMPARE(WindowFromPoint(center), selector);

    closeSelector(manager);
#else
    QSKIP("Only Windows lets clicks through unpainted translucent windows");
#endif
}

QTEST_MAIN(tst_DelayedCapture)
#include "tst_DelayedCapture.moc"
