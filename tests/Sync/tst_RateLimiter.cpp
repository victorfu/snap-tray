#include "sync/RateLimiter.h"

#include <QtTest>

using namespace SnapTray::Sync;

class tst_RateLimiter : public QObject
{
    Q_OBJECT

private slots:
    void limitsEventsPerWindow();
    void fullTableRefusesNewKeysUntilTheyExpire();
    void limitersDoNotShareCapacity();
};

void tst_RateLimiter::limitsEventsPerWindow()
{
    RateLimiter limiter(2, 1000, 16);
    QVERIFY(limiter.consume(QStringLiteral("a"), 0));
    QVERIFY(limiter.consume(QStringLiteral("a"), 10));
    QVERIFY(!limiter.consume(QStringLiteral("a"), 20));
    QVERIFY(limiter.consume(QStringLiteral("b"), 20));  // per key
    QVERIFY(limiter.consume(QStringLiteral("a"), 1011));  // the first event has aged out
}

void tst_RateLimiter::fullTableRefusesNewKeysUntilTheyExpire()
{
    RateLimiter limiter(4, 2000, 3);
    for (int i = 0; i < 3; ++i) {
        QVERIFY(limiter.consume(QString::number(i), 0));
    }
    // Live keys are never dropped to make room.
    QVERIFY(!limiter.consume(QStringLiteral("new"), 1000));
    QVERIFY(limiter.consume(QStringLiteral("0"), 1000));
    // A key is forgotten as soon as this limiter's own window has passed.
    QVERIFY(limiter.consume(QStringLiteral("new"), 2001));
    QCOMPARE(limiter.keyCount(), 2);  // "0" (seen at 1000) and "new"
}

void tst_RateLimiter::limitersDoNotShareCapacity()
{
    // A flood of spoofed probe sources fills the probe table only.
    RateLimiter probes(4, 2000, 8);
    RateLimiter connections(30, 60000, 8);
    for (int i = 0; i < 100; ++i) {
        probes.consume(QStringLiteral("10.0.%1.%2").arg(i / 256).arg(i % 256), 0);
    }
    QVERIFY(!probes.consume(QStringLiteral("192.168.1.5"), 1));
    QVERIFY(connections.consume(QStringLiteral("192.168.1.5"), 1));
}

QTEST_GUILESS_MAIN(tst_RateLimiter)
#include "tst_RateLimiter.moc"
