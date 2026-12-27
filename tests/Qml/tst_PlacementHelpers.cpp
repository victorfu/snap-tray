#include <QtTest/QtTest>

#include "colorwidgets/ColorPickerDialogCompat.h"
#include "qml/QmlDialog.h"
#include "qml/QmlToast.h"
#include "sync/DeviceSyncController.h"

#include <QGuiApplication>
#include <QWidget>
#include <QQuickItem>
#include <QQuickView>

namespace {
QQuickView* findToastViewWithTitle(const QString& title)
{
    const auto windows = QGuiApplication::topLevelWindows();
    for (QWindow* window : windows) {
        auto* view = qobject_cast<QQuickView*>(window);
        if (!view || !view->rootObject()) {
            continue;
        }

        if (view->rootObject()->property("title").toString() == title) {
            return view;
        }
    }

    return nullptr;
}
}

class tst_PlacementHelpers : public QObject
{
    Q_OBJECT

private slots:
    void testQmlDialog_centeredTopLeftForBounds();
    void testQmlDialog_keptInsideBounds();
    void testColorPicker_preferredPlacementBounds();
    void testColorPicker_centeredTopLeftForBounds();
    void testQmlToast_preferredScreenGeometryForScreenToast();
    void testQmlToast_screenTopRightPositionForGeometry();
    void automaticToastDurations();
    void deviceSyncReportsPartialSuccess();
    void unsavedPicturesWaitForSuccessfulCopy();
    void testQmlToast_screenToastDoesNotAcceptInputOrFocus();
    void testQmlToast_hidesNativeWindowAfterDisplayDuration();
    void testQmlToast_keptOutOfCapture_data();
    void testQmlToast_keptOutOfCapture();
    void testQmlToast_captureDoesNotWaitWithoutToast();
    void testQmlToast_narrowParent()
    {
        // Avoid the platform minimum size imposed by native title bars.
        QWidget parent(nullptr, Qt::FramelessWindowHint);
        parent.resize(48, 30);
        parent.move(100, 100);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));
        SnapTray::QmlToast toast(&parent);
        const QString title = QStringLiteral("Narrow parent");
        toast.showNearRect(SnapTray::QmlToast::Level::Info, title, parent.rect());
        QQuickView* view = nullptr;
        QTRY_VERIFY((view = findToastViewWithTitle(title)) && view->isVisible());
        QVERIFY(view->width() > parent.width());
        const QPoint offset = parent.mapFromGlobal(view->position());
        QVERIFY(qAbs(offset.x() - 4) <= 1);
        QVERIFY(qAbs(offset.y() - 4) <= 1);
    }
    void testQmlToast_screenToastCleanupForShutdown();
};

void tst_PlacementHelpers::testQmlDialog_centeredTopLeftForBounds()
{
    const QPoint topLeft = SnapTray::QmlDialog::centeredTopLeftForBounds(
        QRect(100, 200, 800, 600),
        QSize(200, 100));

    QCOMPARE(topLeft, QPoint(399, 449));
}

void tst_PlacementHelpers::testQmlDialog_keptInsideBounds()
{
    using SnapTray::QmlDialog;
    const QRect bounds(0, 33, 1470, 923); // a 14-inch MacBook below its menu bar
    // Inside: unchanged.
    QCOMPARE(QmlDialog::keptInsideBounds(QPoint(100, 100), QSize(420, 600), bounds), QPoint(100, 100));
    // Past the bottom/right: moved up/left just enough.
    QCOMPARE(QmlDialog::keptInsideBounds(QPoint(524, 399), QSize(420, 719), bounds), QPoint(524, 237));
    QCOMPARE(QmlDialog::keptInsideBounds(QPoint(1400, 100), QSize(420, 100), bounds), QPoint(1050, 100));
    // Past the top/left (under the menu bar).
    QCOMPARE(QmlDialog::keptInsideBounds(QPoint(-20, 0), QSize(420, 100), bounds), QPoint(0, 33));
    // Larger than the screen: the top-left stays reachable.
    QCOMPARE(QmlDialog::keptInsideBounds(QPoint(10, 500), QSize(420, 2000), bounds), QPoint(10, 33));
}

void tst_PlacementHelpers::testColorPicker_preferredPlacementBounds()
{
    const QRect parentBounds(10, 20, 300, 200);
    const QRect anchorBounds(1000, 2000, 500, 400);
    const QRect primaryBounds(50, 60, 700, 500);

    QCOMPARE(
        snaptray::colorwidgets::ColorPickerDialogCompat::preferredPlacementBounds(
            parentBounds, anchorBounds, primaryBounds),
        parentBounds);
    QCOMPARE(
        snaptray::colorwidgets::ColorPickerDialogCompat::preferredPlacementBounds(
            QRect(), anchorBounds, primaryBounds),
        anchorBounds);
    QCOMPARE(
        snaptray::colorwidgets::ColorPickerDialogCompat::preferredPlacementBounds(
            QRect(), QRect(), primaryBounds),
        primaryBounds);
}

void tst_PlacementHelpers::testColorPicker_centeredTopLeftForBounds()
{
    const QPoint topLeft =
        snaptray::colorwidgets::ColorPickerDialogCompat::centeredTopLeftForBounds(
            QRect(0, 0, 600, 400),
            QSize(120, 80));

    QCOMPARE(topLeft, QPoint(240, 160));
}

void tst_PlacementHelpers::testQmlToast_preferredScreenGeometryForScreenToast()
{
    const QRect activeGeometry(0, 0, 100, 100);
    const QRect cursorGeometry(100, 100, 200, 200);
    const QRect primaryGeometry(200, 200, 300, 300);

    QCOMPARE(
        SnapTray::QmlToast::preferredScreenGeometryForScreenToast(
            activeGeometry, cursorGeometry, primaryGeometry),
        activeGeometry);
    QCOMPARE(
        SnapTray::QmlToast::preferredScreenGeometryForScreenToast(
            QRect(), cursorGeometry, primaryGeometry),
        cursorGeometry);
    QCOMPARE(
        SnapTray::QmlToast::preferredScreenGeometryForScreenToast(
            QRect(), QRect(), primaryGeometry),
        primaryGeometry);
}

void tst_PlacementHelpers::testQmlToast_screenTopRightPositionForGeometry()
{
    const QPoint topLeft = SnapTray::QmlToast::screenTopRightPositionForGeometry(
        QRect(100, 200, 800, 600),
        QSize(200, 60),
        20);

    QCOMPARE(topLeft, QPoint(679, 220));
}

void tst_PlacementHelpers::automaticToastDurations()
{
    using Toast = SnapTray::QmlToast;
    auto& toast = Toast::screenToast();
    const QString title = QStringLiteral("Feedback");
    toast.showToast(Toast::Level::Success, title);
    auto* view = findToastViewWithTitle(title);
    QVERIFY(view);
    const auto duration = [&] { return view->rootObject()->property("displayDuration").toInt(); };
    const int success = duration();
    toast.showToast(Toast::Level::Info, title);
    QCOMPARE(duration(), Toast::kDefaultDurationMs);
    QVERIFY(success < duration());
    toast.showToast(Toast::Level::Warning, title);
    const int warning = duration();
    QVERIFY(warning > Toast::kDefaultDurationMs);
    toast.showToast(Toast::Level::Error, title);
    const int error = duration();
    QVERIFY(error > warning);
    toast.showToast(Toast::Level::Error, title, QString(300, 'a'));
    QVERIFY(duration() > error);
    const int capped = duration();
    toast.showToast(Toast::Level::Error, title, QString(500, 'a'));
    QCOMPARE(duration(), capped);
    toast.showToast(Toast::Level::Error, title, {}, 1234);
    QCOMPARE(duration(), 1234);
}

void tst_PlacementHelpers::unsavedPicturesWaitForSuccessfulCopy()
{
    using namespace SnapTray;
    DeviceSyncController sync;
    std::function<void()> complete;
    QImage copied;
    sync.m_copyReceived = [&](const QImage& image, std::function<void()> done) {
        copied = image;
        complete = std::move(done);
    };
    QImage first(8, 8, QImage::Format_RGB32);
    first.fill(Qt::red);
    QImage second = first;
    second.fill(Qt::blue);
    sync.showReceivedCard(first, "First", {}, false);
    auto dialog = sync.m_receivedCard;
    QVERIFY(dialog);
    auto* card = dialog->findChild<DeviceSyncCardViewModel*>();
    QVERIFY(card);
    sync.showReceivedCard(second, "Second", {}, false);
    QCOMPARE(sync.m_receivedCard, dialog);
    card->trigger("copy");
    QCOMPARE(copied, first);
    complete = {}; // Clipboard failure never invokes the success callback.
    QCOMPARE(sync.m_receivedCard, dialog);
    card->trigger("pin"); // No pin manager.
    QCOMPARE(sync.m_receivedCard, dialog);
    card->trigger("copy");
    QVERIFY(complete);
    complete();
    QVERIFY(sync.m_receivedCard && sync.m_receivedCard != dialog);
    card = sync.m_receivedCard->findChild<DeviceSyncCardViewModel*>();
    QVERIFY(card);
    card->trigger("copy");
    QCOMPARE(copied, second);
    card->trigger("dismiss");
    QVERIFY(!sync.m_receivedCard);
    complete(); // A late success must not resurrect or close another card.
    QVERIFY(!sync.m_receivedCard);
}

void tst_PlacementHelpers::deviceSyncReportsPartialSuccess()
{
    using namespace SnapTray;
    auto& sync = DeviceSyncController::instance();
    const auto complete = [&](QList<Sync::SendResult> results) {
        return QMetaObject::invokeMethod(&sync, "onSendCompleted", Qt::DirectConnection,
                                        Q_ARG(QList<SnapTray::Sync::SendResult>, results));
    };
    QVERIFY(complete({{"Laptop", Sync::SendError::Busy}, {"Tablet", Sync::SendError::ConnectionFailed},
                      {"Desk", Sync::SendError::None}}));
    auto* view = findToastViewWithTitle(QStringLiteral("Sent to 1 of 3 devices"));
    QVERIFY(view);
    QTRY_VERIFY(view->isVisible());
    QCOMPARE(view->rootObject()->property("level").toInt(), int(QmlToast::Level::Warning));
    QVERIFY(view->rootObject()->property("message").toString().contains("Laptop"));
    QVERIFY(sync.lastSendError().contains("Laptop"));
    QVERIFY(sync.lastSendError().contains("Tablet"));
    QVERIFY(!sync.lastSendError().contains("Desk"));
    const auto evidence = qEnvironmentVariable("SNAPTRAY_TEST_ARTIFACT_DIR");
    if (!evidence.isEmpty()) {
        QVERIFY(QDir().mkpath(evidence));
        QTRY_COMPARE(view->rootObject()->opacity(), 1.0);
        QVERIFY(view->grabWindow().save(QDir(evidence).filePath("partial-transfer.png")));
    }
    QVERIFY(complete({{"Tablet", Sync::SendError::Failed}}));
    QCOMPARE(view->rootObject()->property("title").toString(), QStringLiteral("Not sent"));
    QCOMPARE(view->rootObject()->property("level").toInt(), int(QmlToast::Level::Error));
    QVERIFY(complete({{"Laptop", Sync::SendError::None}, {"Tablet", Sync::SendError::None}}));
    QCOMPARE(view->rootObject()->property("title").toString(), QStringLiteral("Sent to 2 of 2 devices"));
    QVERIFY(sync.lastSendError().isEmpty());
    QVERIFY(complete({{"Desk", Sync::SendError::None}}));
    QCOMPARE(view->rootObject()->property("title").toString(), QStringLiteral("Sent to Desk"));
}

void tst_PlacementHelpers::testQmlToast_screenToastDoesNotAcceptInputOrFocus()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("QQuickView flag checks require a real screen");
    }

    const QString title = QStringLiteral("Native input transparency regression");
    auto& toast = SnapTray::QmlToast::screenToast();

    toast.showToast(SnapTray::QmlToast::Level::Info,
                    title,
                    QStringLiteral("Input-transparent toast"),
                    100);

    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findToastViewWithTitle(title)) != nullptr, 1000);
    QVERIFY(view->flags().testFlag(Qt::WindowTransparentForInput));
    QVERIFY(view->flags().testFlag(Qt::WindowDoesNotAcceptFocus));
}

void tst_PlacementHelpers::testQmlToast_hidesNativeWindowAfterDisplayDuration()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("QQuickView visibility checks require a real screen");
    }

    const QString title = QStringLiteral("Native window hide regression");
    auto& toast = SnapTray::QmlToast::screenToast();

    toast.showToast(SnapTray::QmlToast::Level::Info,
                    title,
                    QStringLiteral("Short-lived toast"),
                    100);

    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findToastViewWithTitle(title)) != nullptr, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible(), 1000);
    toast.showToast(SnapTray::QmlToast::Level::Warning, title, QString(160, 'W'), 2000);
    QTRY_VERIFY(view->height() > 60);
    QTest::qWait(350);
    QVERIFY(view->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!view->isVisible(), 3000);
}

// A toast still on screen must not end up in the frame Region Capture copies.
// Where the platform cannot exclude the window, it is closed and the caller
// waits for the compositor; elsewhere it stays up and nothing waits.
void tst_PlacementHelpers::testQmlToast_keptOutOfCapture_data()
{
    QTest::addColumn<bool>("platformExcludesToast");
    QTest::newRow("no-exclusion-closes-and-waits") << false;
    QTest::newRow("exclusion-leaves-toast-up") << true;
}

void tst_PlacementHelpers::testQmlToast_keptOutOfCapture()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("QQuickView visibility checks require a real screen");
    }
    QFETCH(bool, platformExcludesToast);

    const QString title = QStringLiteral("Capture toast ") + QString::fromLatin1(QTest::currentDataTag());
    auto& toast = SnapTray::QmlToast::screenToast();
    toast.showToast(SnapTray::QmlToast::Level::Success, title, QString(), 5000);

    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findToastViewWithTitle(title)) != nullptr, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible(), 1000);

    // Stands for a queued capture hotkey or CLI request. Dispatching it here
    // would start a second capture inside the one that is still starting.
    bool queuedRequestRan = false;
    QMetaObject::invokeMethod(this, [&queuedRequestRan]() { queuedRequestRan = true; },
                              Qt::QueuedConnection);

    QElapsedTimer timer;
    timer.start();
    SnapTray::QmlToast::keepScreenToastOutOfCapture(platformExcludesToast);
    const qint64 elapsedMs = timer.elapsed();

    // Checked without running the event loop: the caller copies the screen next.
    QVERIFY(!queuedRequestRan);
    QCOMPARE(view->isVisible(), platformExcludesToast);
    if (platformExcludesToast) {
        QVERIFY2(elapsedMs < SnapTray::QmlToast::kCaptureSettleDelayMs, qPrintable(QString::number(elapsedMs)));
    } else {
        QVERIFY2(elapsedMs >= SnapTray::QmlToast::kCaptureSettleDelayMs, qPrintable(QString::number(elapsedMs)));
    }

    // The next toast still shows after one was closed for a capture.
    toast.showToast(SnapTray::QmlToast::Level::Info, title, QString(), 100);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isVisible(), 3000);
}

void tst_PlacementHelpers::testQmlToast_captureDoesNotWaitWithoutToast()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("QQuickView visibility checks require a real screen");
    }
    const QString title = QStringLiteral("Capture toast already gone");
    auto& toast = SnapTray::QmlToast::screenToast();
    toast.showToast(SnapTray::QmlToast::Level::Info, title, QString(), 100);
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findToastViewWithTitle(title)) != nullptr, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(!view->isVisible(), 3000);

    QElapsedTimer timer;
    timer.start();
    SnapTray::QmlToast::keepScreenToastOutOfCapture(false);
    QVERIFY2(timer.elapsed() < SnapTray::QmlToast::kCaptureSettleDelayMs, qPrintable(QString::number(timer.elapsed())));
}

void tst_PlacementHelpers::testQmlToast_screenToastCleanupForShutdown()
{
    if (QGuiApplication::screens().isEmpty()) {
        QSKIP("QQuickView shutdown cleanup requires a real screen");
    }

    auto& toast = SnapTray::QmlToast::screenToast();

    toast.showToast(SnapTray::QmlToast::Level::Info,
                    QStringLiteral("Test title"),
                    QStringLiteral("Test message"),
                    100);
    QCoreApplication::processEvents();

    QVERIFY(QMetaObject::invokeMethod(&toast, "cleanupForShutdown", Qt::DirectConnection));
    QVERIFY(QMetaObject::invokeMethod(&toast, "cleanupForShutdown", Qt::DirectConnection));

    toast.showToast(SnapTray::QmlToast::Level::Success,
                    QStringLiteral("Shown again"),
                    QStringLiteral("Recreated after cleanup"),
                    100);
    QCoreApplication::processEvents();

    QVERIFY(QMetaObject::invokeMethod(&toast, "cleanupForShutdown", Qt::DirectConnection));
}

QTEST_MAIN(tst_PlacementHelpers)
#include "tst_PlacementHelpers.moc"
