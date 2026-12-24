#include <QtTest/QtTest>

#include <QApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickView>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include "platform/QtQuickBackendPolicy.h"
#include "qml/OverlayViewPool.h"

using SnapTray::OverlayViewPool;

namespace {
const QUrl kToolbarSource(QStringLiteral("qrc:/SnapTrayQml/toolbar/FloatingToolbar.qml"));
const QVariantMap kToolbarProperties{
    {QStringLiteral("viewModel"), QVariant::fromValue<QObject*>(nullptr)}};
}

// Runs in declaration order: pooling cannot be switched off again.
class tst_OverlayViewPool : public QObject
{
    Q_OBJECT

private slots:
    void testNothingIsKeptBeforePrewarm();
    void testPrewarmLeavesOneHiddenEmptyView();
    void testReusedViewSurvivesItsOwner();
    void testOnlyOneViewIsKept();
    void testOtherDisplayScaleStartsOver();

private:
    static bool poolingExpected();
    static qreal scale() { return QGuiApplication::primaryScreen()->devicePixelRatio(); }
    static void loadAndShow(QQuickView* view);
};

bool tst_OverlayViewPool::poolingExpected()
{
    return QGuiApplication::platformName() == QStringLiteral("windows")
        && SnapTray::currentQtQuickGraphicsBackendPolicy()
            == SnapTray::QtQuickGraphicsBackendPolicy::PlatformDefault;
}

void tst_OverlayViewPool::loadAndShow(QQuickView* view)
{
    view->setInitialProperties(kToolbarProperties);
    view->setSource(kToolbarSource);
    view->setPosition(QGuiApplication::primaryScreen()->geometry().center());
    view->show();
}

void tst_OverlayViewPool::testNothingIsKeptBeforePrewarm()
{
    auto& pool = OverlayViewPool::instance();
    QPointer<QQuickView> view = pool.acquire(scale());
    QVERIFY(view);
    loadAndShow(view);
    pool.release(view);
    QVERIFY(!view);
    QVERIFY(!pool.hasIdleView());
}

void tst_OverlayViewPool::testPrewarmLeavesOneHiddenEmptyView()
{
    if (!poolingExpected())
        QSKIP("This platform or graphics policy disables pooling.");
    auto& pool = OverlayViewPool::instance();
    pool.prewarm(kToolbarSource, kToolbarProperties);
    QTRY_VERIFY(pool.hasIdleView());
    QQuickView* view = pool.acquire(scale());
    QVERIFY(!view->isVisible());
    QVERIFY(!view->rootObject());
    QVERIFY(view->isSceneGraphInitialized());
    pool.release(view);
}

void tst_OverlayViewPool::testReusedViewSurvivesItsOwner()
{
    if (!poolingExpected())
        QSKIP("This platform or graphics policy disables pooling.");
    auto& pool = OverlayViewPool::instance();
    pool.prewarm(kToolbarSource, kToolbarProperties);
    QTRY_VERIFY(pool.hasIdleView());
    QQuickView* view = pool.acquire(scale());
    const WId nativeWindow = view->winId();

    auto host = std::make_unique<QWidget>(nullptr, Qt::Tool | Qt::FramelessWindowHint);
    host->setGeometry(100, 100, 200, 200);
    host->show();
    view->setTransientParent(host->windowHandle());
    loadAndShow(view);
    QVERIFY(QTest::qWaitForWindowExposed(view));
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(nativeWindow);
    QCOMPARE(GetWindow(hwnd, GW_OWNER), reinterpret_cast<HWND>(host->winId()));
#endif

    // The order a closing selector uses: the toolbar first, then its host.
    pool.release(view);
    host.reset();
#ifdef Q_OS_WIN
    QVERIFY(IsWindow(hwnd));
    QCOMPARE(GetWindow(hwnd, GW_OWNER), HWND(nullptr));
#endif
    QTRY_VERIFY(pool.hasIdleView());

    QCOMPARE(pool.acquire(scale()), view);
    QCOMPARE(view->winId(), nativeWindow);
    QVERIFY(!view->isVisible());
    QVERIFY(!view->rootObject());

    QSignalSpy frames(view, &QQuickWindow::frameSwapped);
    loadAndShow(view);
    QTRY_VERIFY(!frames.isEmpty());
    QVERIFY(view->rootObject());
    pool.release(view);
}

void tst_OverlayViewPool::testOnlyOneViewIsKept()
{
    if (!poolingExpected())
        QSKIP("This platform or graphics policy disables pooling.");
    auto& pool = OverlayViewPool::instance();
    pool.prewarm(kToolbarSource, kToolbarProperties);
    QTRY_VERIFY(pool.hasIdleView());
    QPointer<QQuickView> first = pool.acquire(scale());
    QPointer<QQuickView> second = pool.acquire(scale());
    QVERIFY(first != second);
    loadAndShow(second);
    pool.release(first);
    pool.release(second);
    QVERIFY(first);
    QVERIFY(!second);
    QTRY_VERIFY(pool.hasIdleView());
}

void tst_OverlayViewPool::testOtherDisplayScaleStartsOver()
{
    if (!poolingExpected())
        QSKIP("This platform or graphics policy disables pooling.");
    auto& pool = OverlayViewPool::instance();
    pool.prewarm(kToolbarSource, kToolbarProperties);
    QTRY_VERIFY(pool.hasIdleView());
    QPointer<QQuickView> idle = pool.acquire(scale());
    pool.release(idle);
    QTRY_VERIFY(pool.hasIdleView());

    QQuickView* view = pool.acquire(scale() + 0.5);
    QVERIFY(!idle);
    QVERIFY(!pool.hasIdleView());
    loadAndShow(view);
    pool.release(view);
    // Leave the view idle, so that exiting with one is covered as well.
    QTRY_VERIFY(pool.hasIdleView());
}

QTEST_MAIN(tst_OverlayViewPool)
#include "tst_OverlayViewPool.moc"
