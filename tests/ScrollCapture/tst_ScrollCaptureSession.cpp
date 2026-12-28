#include "scrollcapture/ScrollCaptureSession.h"

#include <QtTest>
#include <thread>

using Session = snaptray::scrollcapture::ScrollCaptureSession;
using State = Session::State;

class tst_ScrollCaptureSession : public QObject
{
    Q_OBJECT
private slots:
    void cancelAndReopen();
    void recheckUsesNoAdditionalInput();
    void restartRequiresStableTopAndSharesLimit();
    void rejectsTimeoutOrChangedTarget();
    void cannotRestartWithoutBudget();
    void cancelAndCommitAreExclusive();
    void destructionInvalidatesWorker();
};

void tst_ScrollCaptureSession::recheckUsesNoAdditionalInput()
{
    Session session;
    constexpr int limit = 128;
    const auto attempt = session.start(limit, 1, false);
    QVERIFY(!session.beginRecheck(attempt));
    for (int n = 1; n <= limit; ++n) {
        const auto step = session.beginStep(attempt);
        QVERIFY(step);
        QVERIFY(!session.beginRecheck(attempt));
        QVERIFY(session.completeStep(*step));
        const auto retry = session.beginRecheck(attempt);
        QVERIFY(retry);
        QVERIFY(!session.completeStep(*step));
        QVERIFY(!session.beginStep(attempt));
        QVERIFY(!session.beginFinalization(attempt));
        QVERIFY(session.completeStep(*retry));
        QVERIFY(!session.beginRecheck(attempt));
        QCOMPARE(session.remaining(), limit - n);
    }
    QVERIFY(!session.beginStep(attempt));
    QVERIFY(session.beginFinalization(attempt));
}

void tst_ScrollCaptureSession::cancelAndReopen()
{
    Session session;
    QCOMPARE(session.start(0, 1, false).state(), State::Idle);
    auto first = session.start(2, 1, true);
    QCOMPARE(session.start(3, 1, false).state(), State::Idle);
    auto late = session.beginStep(first);
    QVERIFY(late);
    QVERIFY(!session.beginStep(first));
    QVERIFY(!session.beginFinalization(first));
    std::thread worker([first] { first.cancel(); });
    worker.join();
    QCOMPARE(session.state(), State::Cancelled);
    const auto second = session.start(2, 1, false);
    auto next = session.beginStep(second);
    QVERIFY(next);
    QVERIFY(!session.completeStep(*late));
    QVERIFY(!session.finish(first, false));
    QVERIFY(!first.beginCommit());
    QVERIFY(session.completeStep(*next));
    auto last = session.beginStep(second);
    QVERIFY(last);
    QVERIFY(!session.completeStep(*next));
    QVERIFY(session.completeStep(*last));
    QVERIFY(!session.beginStep(second));
    QVERIFY(session.beginFinalization(second));
    QVERIFY(!session.waitForTop(second));
    QVERIFY(!session.finish(second, true));
    QVERIFY(second.beginCommit());
    QVERIFY(!second.cancel());
    QVERIFY(session.finish(second, true));
    QCOMPARE(session.state(), State::Completed);
    QVERIFY(!second.beginCommit());
}

void tst_ScrollCaptureSession::restartRequiresStableTopAndSharesLimit()
{
    Session session;
    const auto first = session.start(3, 3, true);
    auto step = session.beginStep(first);
    QVERIFY(step && session.completeStep(*step));
    QVERIFY(session.beginFinalization(first));
    QVERIFY(session.waitForTop(first));
    QVERIFY(!first.beginCommit());
    QImage frame(32, 48, QImage::Format_ARGB32);
    frame.fill(Qt::black);
    QVERIFY(!session.observeTop(first, true, true, frame, 0));
    QVERIFY(!session.observeTop(first, true, false, {}, 300));
    QVERIFY(!session.observeTop(first, true, true, frame, 400));
    frame.fill(Qt::white);
    QVERIFY(!session.observeTop(first, true, true, frame, 500));
    QVERIFY(!session.observeTop(first, true, true, frame, 700));
    QVERIFY(!session.observeTop(first, true, true, frame, 800));
    auto retry = session.observeTop(first, true, true, frame, 900);
    QVERIFY(retry);
    QCOMPARE(session.remaining(), 2);
    QCOMPARE(first.state(), State::Retired);
    QVERIFY(!first.cancel());
    QVERIFY(!session.completeStep(*step));
    QCOMPARE(session.verifiedTop(*retry), frame);
    QVERIFY(session.verifiedTop(first).isNull());
    auto next = session.beginStep(*retry);
    QVERIFY(next && session.completeStep(*next));
    QVERIFY(session.verifiedTop(*retry).isNull());
    QVERIFY(session.beginFinalization(*retry));
    QVERIFY(!session.waitForTop(*retry));
    QVERIFY(session.finish(*retry, false));
    QCOMPARE(session.state(), State::Rejected);
}

void tst_ScrollCaptureSession::rejectsTimeoutOrChangedTarget()
{
    Session session;
    for (int mode = 0; mode < 4; ++mode) {
        auto ticket = session.start(4, 1, true);
        QVERIFY(session.beginFinalization(ticket));
        QVERIFY(session.waitForTop(ticket));
        if (mode == 0) {
            QVERIFY(ticket.cancel());
            QVERIFY(!session.observeTop(ticket, true, true, {}, 500));
            QCOMPARE(session.state(), State::Cancelled);
        } else {
            QVERIFY(!session.observeTop(ticket, mode != 1, mode == 2, {},
                                        mode == 3 ? Session::returnTimeoutMs : 500));
            QCOMPARE(session.state(), State::Rejected);
        }
    }
}

void tst_ScrollCaptureSession::cannotRestartWithoutBudget()
{
    Session session;
    auto first = session.start(1, 1, true);
    auto step = session.beginStep(first);
    QVERIFY(step && session.completeStep(*step));
    QVERIFY(session.beginFinalization(first));
    QVERIFY(!session.waitForTop(first));
    QVERIFY(first.cancel());
    QVERIFY(!first.beginCommit());
}

void tst_ScrollCaptureSession::cancelAndCommitAreExclusive()
{
    Session session;
    for (int i = 0; i < 64; ++i) {
        auto attempt = session.start(1, 1, false);
        QVERIFY(session.beginFinalization(attempt));
        bool cancelled = false;
        std::thread worker([&] { cancelled = attempt.cancel(); });
        const bool committing = attempt.beginCommit();
        worker.join();
        QVERIFY(cancelled != committing);
        if (committing) {
            QVERIFY(session.finish(attempt, false));
            QCOMPARE(session.state(), State::Rejected);
        } else {
            QCOMPARE(session.state(), State::Cancelled);
        }
    }
}

void tst_ScrollCaptureSession::destructionInvalidatesWorker()
{
    Session::Attempt worker;
    {
        Session session;
        worker = session.start(1, 1, false);
        QVERIFY(session.beginFinalization(worker));
    }
    QVERIFY(worker.cancelled());
    QVERIFY(!worker.beginCommit());
}

QTEST_GUILESS_MAIN(tst_ScrollCaptureSession)
#include "tst_ScrollCaptureSession.moc"
