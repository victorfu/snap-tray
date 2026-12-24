#include <QtTest/QtTest>
#include <QSignalSpy>

#include "RecordingManager.h"

class TestRecordingManagerStateMachine : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void testInitialState();
    void testStateEnumValues();
    void testStateChangedSignalOnTransition();

    // Pause/resume state tests (without actual recording)
    void testPauseRequiresRecordingState();
    void testResumeRequiresPausedState();
    void testTogglePauseInIdle();

    // Cancel tests
    void testCancelRecordingInIdleState();

private:
    RecordingManager* m_manager = nullptr;
};

void TestRecordingManagerStateMachine::init()
{
    m_manager = new RecordingManager();
}

void TestRecordingManagerStateMachine::cleanup()
{
    delete m_manager;
    m_manager = nullptr;
}

// ============================================================================
// Initial State Tests
// ============================================================================

void TestRecordingManagerStateMachine::testInitialState()
{
    QCOMPARE(m_manager->state(), RecordingManager::State::Idle);
    QVERIFY(!m_manager->isActive());
    QVERIFY(!m_manager->isRecording());
    QVERIFY(!m_manager->isPaused());
}

// ============================================================================
// State Enum Tests
// ============================================================================

void TestRecordingManagerStateMachine::testStateEnumValues()
{
    QCOMPARE(QMetaEnum::fromType<RecordingManager::State>().keyCount(), 7);
    // Order: Idle, Preparing, Countdown, Recording, Paused, Encoding, Previewing
    QCOMPARE(static_cast<int>(RecordingManager::State::Idle), 0);
    QCOMPARE(static_cast<int>(RecordingManager::State::Preparing), 1);
    QCOMPARE(static_cast<int>(RecordingManager::State::Countdown), 2);
    QCOMPARE(static_cast<int>(RecordingManager::State::Recording), 3);
    QCOMPARE(static_cast<int>(RecordingManager::State::Paused), 4);
    QCOMPARE(static_cast<int>(RecordingManager::State::Encoding), 5);
    QCOMPARE(static_cast<int>(RecordingManager::State::Previewing), 6);
}

void TestRecordingManagerStateMachine::testStateChangedSignalOnTransition()
{
    using State = RecordingManager::State;
    QSignalSpy stateSpy(m_manager, &RecordingManager::stateChanged);
    QVERIFY(stateSpy.isValid());

    for (const auto next : {State::Preparing, State::Countdown, State::Recording,
                            State::Paused, State::Recording, State::Encoding,
                            State::Previewing, State::Idle}) {
        m_manager->setState(next);
        QCOMPARE(m_manager->state(), next);
        QCOMPARE(stateSpy.count(), 1);
        QCOMPARE(stateSpy.takeFirst().at(0).value<State>(), next);
        QCOMPARE(m_manager->isRecording(), next == State::Recording);
        QCOMPARE(m_manager->isPaused(), next == State::Paused);

        m_manager->setState(next);
        QVERIFY(stateSpy.isEmpty());
    }
}

// ============================================================================
// Pause/Resume Tests
// ============================================================================

void TestRecordingManagerStateMachine::testPauseRequiresRecordingState()
{
    QSignalSpy pausedSpy(m_manager, &RecordingManager::recordingPaused);

    // Try to pause in idle state - should do nothing
    m_manager->pauseRecording();

    QCOMPARE(pausedSpy.count(), 0);
    QVERIFY(!m_manager->isPaused());
}

void TestRecordingManagerStateMachine::testResumeRequiresPausedState()
{
    QSignalSpy resumedSpy(m_manager, &RecordingManager::recordingResumed);

    // Try to resume in idle state - should do nothing
    m_manager->resumeRecording();

    QCOMPARE(resumedSpy.count(), 0);
    QVERIFY(!m_manager->isRecording());
}

void TestRecordingManagerStateMachine::testTogglePauseInIdle()
{
    QSignalSpy pausedSpy(m_manager, &RecordingManager::recordingPaused);
    QSignalSpy resumedSpy(m_manager, &RecordingManager::recordingResumed);

    // Toggle pause in idle - should do nothing
    m_manager->togglePause();

    QCOMPARE(pausedSpy.count(), 0);
    QCOMPARE(resumedSpy.count(), 0);
}

// ============================================================================
// Cancel Tests
// ============================================================================

void TestRecordingManagerStateMachine::testCancelRecordingInIdleState()
{
    QSignalSpy cancelledSpy(m_manager, &RecordingManager::recordingCancelled);

    // Try to cancel in idle state
    m_manager->cancelRecording();

    // Should not emit cancelled when already idle
    // (based on code review - cancelRecording checks state)
    QCOMPARE(cancelledSpy.count(), 0);
}

QTEST_MAIN(TestRecordingManagerStateMachine)
#include "tst_StateMachine.moc"
