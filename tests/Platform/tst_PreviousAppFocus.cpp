#include "platform/PreviousAppFocus.h"

#include <QtTest>

class tst_PreviousAppFocus : public QObject
{
    Q_OBJECT

private slots:
    void mayGiveBack_data();
    void mayGiveBack();
};

void tst_PreviousAppFocus::mayGiveBack_data()
{
    QTest::addColumn<bool>("appActive");
    QTest::addColumn<qint64>("keyWindow");
    QTest::addColumn<bool>("userChoseWindow");
    QTest::addColumn<bool>("expected");
    QTest::newRow("no-window-left") << true << SnapTray::PreviousAppFocus::kNoWindow << false << true;
    QTest::newRow("existing-pin-became-key") << true << qint64(7) << false << true;
    QTest::newRow("user-returned-to-library") << true << qint64(7) << true << false;
    QTest::newRow("user-returned-to-selector") << true << SnapTray::PreviousAppFocus::kNoWindow << true << true;
    QTest::newRow("new-window-has-focus") << true << qint64(9) << false << false;
    QTest::newRow("user-switched-app") << false << SnapTray::PreviousAppFocus::kNoWindow << false << false;
}

void tst_PreviousAppFocus::mayGiveBack()
{
    QFETCH(bool, appActive);
    QFETCH(qint64, keyWindow);
    QFETCH(bool, userChoseWindow);
    QFETCH(bool, expected);
    QCOMPARE(SnapTray::PreviousAppFocus::mayGiveBack(appActive, keyWindow, {5, 7}, userChoseWindow),
             expected);
}

QTEST_APPLESS_MAIN(tst_PreviousAppFocus)
#include "tst_PreviousAppFocus.moc"
