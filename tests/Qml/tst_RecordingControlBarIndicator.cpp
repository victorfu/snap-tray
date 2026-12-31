#include <QtTest>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QHoverEvent>
#include <QSignalSpy>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

// The recording control bar sits on the recorded screen. Anything animating
// there makes the compositor present every refresh, so a still screen is
// never still for the capture and every frame is encoded (#417).
class TestRecordingControlBarIndicator : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void recordingIndicatorIsStillBetweenDurationTicks();
    void recordingIndicatorAdvancesOncePerDurationChange();
    void pausedIndicatorDoesNotAdvance();
    void preparingIndicatorStillAnimates();
    void pausingUnderThePointerRefreshesTooltip();
    void reducedMotionKeepsStatusWithoutMovement();
    void reducedMotionCountdownStillFinishes();

private:
    qreal angle() const { return m_indicator->property("gradientAngle").toReal(); }

    QQmlEngine* m_engine = nullptr;
    QQuickItem* m_bar = nullptr;
    QObject* m_indicator = nullptr;
};

void TestRecordingControlBarIndicator::init()
{
    m_engine = new QQmlEngine;
    m_engine->addImportPath(QStringLiteral("qrc:/"));
    QQmlComponent component(m_engine, QUrl(QStringLiteral("qrc:/SnapTrayQml/recording/RecordingControlBar.qml")));
    m_bar = qobject_cast<QQuickItem*>(component.create());
    QVERIFY2(m_bar, qPrintable(component.errorString()));
    m_indicator = m_bar->findChild<QObject*>(QStringLiteral("recordingIndicator"));
    QVERIFY(m_indicator);
    QVERIFY(m_bar->setProperty("reducedMotion", false));
    QVERIFY(!m_bar->property("isPreparing").toBool());
    QVERIFY(!m_bar->property("isPaused").toBool());
}

void TestRecordingControlBarIndicator::cleanup()
{
    delete m_bar;
    m_bar = nullptr;
    m_indicator = nullptr;
    delete m_engine;
    m_engine = nullptr;
}

void TestRecordingControlBarIndicator::recordingIndicatorIsStillBetweenDurationTicks()
{
    const qreal before = angle();
    QTest::qWait(500);
    QCOMPARE(angle(), before);
}

void TestRecordingControlBarIndicator::recordingIndicatorAdvancesOncePerDurationChange()
{
    const qreal step = m_indicator->property("recordingStep").toReal();
    QVERIFY(step > 0 && step < 1);
    const qreal before = angle();
    m_bar->setProperty("duration", QStringLiteral("00:00:01"));
    QVERIFY(qFuzzyCompare(1 + angle(), 1 + before + step));
    // The same text again (several updates within one second) is no change.
    m_bar->setProperty("duration", QStringLiteral("00:00:01"));
    QVERIFY(qFuzzyCompare(1 + angle(), 1 + before + step));
    QTest::qWait(300);
    QVERIFY(qFuzzyCompare(1 + angle(), 1 + before + step));
}

void TestRecordingControlBarIndicator::pausedIndicatorDoesNotAdvance()
{
    m_bar->setProperty("isPaused", true);
    const qreal before = angle();
    m_bar->setProperty("duration", QStringLiteral("00:00:02"));
    QTest::qWait(300);
    QCOMPARE(angle(), before);
}

void TestRecordingControlBarIndicator::preparingIndicatorStillAnimates()
{
    m_bar->setProperty("isPreparing", true);
    const qreal before = angle();
    QTRY_VERIFY_WITH_TIMEOUT(angle() != before, 2000);
}

void TestRecordingControlBarIndicator::pausingUnderThePointerRefreshesTooltip()
{
    auto* button = m_bar->findChild<QQuickItem*>(QStringLiteral("pauseResumeButton"));
    QVERIFY(button);
    QSignalSpy hovered(m_bar, SIGNAL(buttonHovered(int,double,double,double,double)));
    QVERIFY(hovered.isValid());

    // Not hovered: a state change must not open a tooltip.
    QVERIFY(m_bar->setProperty("isPaused", true));
    QVERIFY(m_bar->setProperty("isPaused", false));
    QCOMPARE(hovered.count(), 0);

    // Keep the pointer on the button without native cursor events clearing the hover.
    const QPointF center = button->boundingRect().center();
    auto* mouseArea = button->childAt(center.x(), center.y());
    QVERIFY(mouseArea && mouseArea->acceptHoverEvents());
    QHoverEvent enter(QEvent::HoverEnter, center, mouseArea->mapToGlobal(center), QPointF(-1, -1));
    QCoreApplication::sendEvent(mouseArea, &enter);
    QCOMPARE(hovered.count(), 1);
    QCOMPARE(hovered.last().first().toInt(), button->property("buttonId").toInt());
    QVERIFY(m_bar->setProperty("isPaused", true));
    QCOMPARE(hovered.count(), 2);
    QCOMPARE(hovered.last().first().toInt(), button->property("buttonId").toInt());
}

void TestRecordingControlBarIndicator::reducedMotionKeepsStatusWithoutMovement()
{
    QVERIFY(m_bar->setProperty("reducedMotion", true));
    m_bar->setProperty("isPreparing", true);
    const qreal before = angle();
    QTest::qWait(150);
    QCOMPARE(angle(), before);
    m_bar->setProperty("isPreparing", false);
    m_bar->setProperty("duration", "00:00:01");
    QCOMPARE(angle(), before);
    QVERIFY(m_indicator->property("visible").toBool());
}

void TestRecordingControlBarIndicator::reducedMotionCountdownStillFinishes()
{
    QQmlComponent component(m_engine, QUrl("qrc:/SnapTrayQml/components/Countdown.qml"));
    std::unique_ptr<QObject> countdown(component.create());
    QVERIFY2(countdown, qPrintable(component.errorString()));
    QVERIFY(countdown->setProperty("countdownSeconds", 1));
    QVERIFY(countdown->setProperty("reducedMotion", true));
    QSignalSpy finished(countdown.get(), SIGNAL(finished()));
    QVERIFY(QMetaObject::invokeMethod(countdown.get(), "start"));
    QCOMPARE(countdown->property("currentSecond").toInt(), 1);
    QCOMPARE(countdown->property("numberScale").toReal(), 1.0);
    QCOMPARE(countdown->property("numberOpacity").toReal(), 1.0);
    QVERIFY(finished.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 2500);
    QVERIFY(!countdown->property("running").toBool());
}

QTEST_MAIN(TestRecordingControlBarIndicator)
#include "tst_RecordingControlBarIndicator.moc"
