#include <QtTest/QtTest>

#include <QPainter>
#include <QScreen>
#include <QWidget>

#include "capture/ScreenSnapshot.h"

using snaptray::capture::PendingScreenSnapshot;
using snaptray::capture::captureScreenSnapshot;

class tst_PendingScreenSnapshot : public QObject
{
    Q_OBJECT

private slots:
    void testMatchesTheSynchronousSnapshot();
    void testReadySnapshotIsReturnedUnchanged();
    void testMissingScreenGivesNoSnapshot();
};

namespace {
class Pattern : public QWidget
{
public:
    Pattern() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {}

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(12, 200, 90));
        painter.fillRect(QRect(0, 0, width() / 2, height() / 2), QColor(240, 17, 33));
        painter.fillRect(QRect(width() / 2, height() / 2, width(), height()), QColor(1, 2, 254));
    }
};
}

void tst_PendingScreenSnapshot::testMatchesTheSynchronousSnapshot()
{
    QScreen* screen = QGuiApplication::primaryScreen();
    Pattern pattern;
    pattern.setGeometry(QRect(screen->geometry().center() - QPoint(100, 60), QSize(200, 120)));
    pattern.show();
    QVERIFY(QTest::qWaitForWindowExposed(&pattern));
    QTest::qWait(200); // Let the compositor present it.

    const QPixmap expected = captureScreenSnapshot(screen);
    if (expected.isNull()) {
        QSKIP("This platform cannot grab the screen.");
    }
    // The frozen background outlives both the copy worker and the request.
    QPixmap actual;
    {
        PendingScreenSnapshot pending(screen);
        actual = pending.take();
        QVERIFY(pending.isReady());
    }

    QCOMPARE(actual.size(), expected.size());
    QCOMPARE(actual.devicePixelRatio(), expected.devicePixelRatio());
    QCOMPARE(actual.hasAlphaChannel(), expected.hasAlphaChannel());

    // Only the test's own pixels are stable on a live desktop.
    const qreal dpr = expected.devicePixelRatio();
    const QRect local = pattern.geometry().translated(-screen->geometry().topLeft());
    const QRect area(QPoint(qCeil(local.x() * dpr), qCeil(local.y() * dpr)),
                     QSize(qFloor(local.width() * dpr) - 1, qFloor(local.height() * dpr) - 1));
    const QImage actualArea = actual.copy(area).toImage().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(actualArea, expected.copy(area).toImage().convertToFormat(QImage::Format_ARGB32));
    QCOMPARE(qAlpha(actualArea.pixel(actualArea.rect().center())), 255);
}

void tst_PendingScreenSnapshot::testReadySnapshotIsReturnedUnchanged()
{
    QPixmap source(20, 10);
    source.fill(Qt::magenta);
    source.setDevicePixelRatio(1.5);
    PendingScreenSnapshot pending(source);
    QVERIFY(pending.isReady());
    QCOMPARE(pending.take().cacheKey(), source.cacheKey());
}

void tst_PendingScreenSnapshot::testMissingScreenGivesNoSnapshot()
{
    PendingScreenSnapshot pending(static_cast<QScreen*>(nullptr));
    QVERIFY(pending.take().isNull());
}

QTEST_MAIN(tst_PendingScreenSnapshot)
#include "tst_PendingScreenSnapshot.moc"
