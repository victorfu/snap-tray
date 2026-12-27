#include <QtTest/QtTest>

#include "history/HistoryRecorder.h"
#include "history/HistoryStore.h"

#include <QImage>
#include <QScopeGuard>
#include <QTemporaryDir>

namespace {

constexpr auto kHistoryDir = "SNAPTRAY_HISTORY_DIR";
// CTest bounds the entire executable to 60 seconds, including all queued writes.
constexpr int kWaitForAllWrites = -1;

auto drainAndRestoreHistoryOnExit()
{
    return qScopeGuard([previous = qgetenv(kHistoryDir)] {
        // Even after an early return, keep the directory and its
        // override alive until the writer exits. CTest bounds teardown.
        SnapTray::HistoryRecorder::instance().waitForIdleForTests(kWaitForAllWrites);
        if (previous.isNull()) qunsetenv(kHistoryDir);
        else qputenv(kHistoryDir, previous);
    });
}

QImage makeImage(const QSize& size, const QColor& color)
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(color);
    return image;
}

SnapTray::CaptureSessionWriteRequest makeRequest(int index, int maxEntries = 20)
{
    SnapTray::CaptureSessionWriteRequest request;
    request.canvasImage = makeImage(QSize(400, 240), QColor(10 + index, 20 + index, 30 + index));
    request.resultImage = makeImage(QSize(160, 100), QColor(40 + index, 50 + index, 60 + index));
    request.selectionRect = QRect(0, 0, 160, 100);
    request.annotationsJson = QByteArrayLiteral("{\"items\":[]}");
    request.canvasLogicalSize = QSize(400, 240);
    request.maxEntries = maxEntries;
    request.createdAt = QDateTime(QDate(2026, 1, 1), QTime(12, 0, index, 0));
    return request;
}

} // namespace

class tst_HistoryRecorder : public QObject
{
    Q_OBJECT

private slots:
    void testSubmitCaptureSession();
    void testSerializedRetention();
    void earlyExitDrainsWriter();
};

void tst_HistoryRecorder::testSubmitCaptureSession()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const auto cleanup = drainAndRestoreHistoryOnExit();
    QVERIFY(qputenv(kHistoryDir, tempDir.path().toLocal8Bit()));

    SnapTray::HistoryRecorder::instance().submitCaptureSession(makeRequest(0));
    QVERIFY(SnapTray::HistoryRecorder::instance().waitForIdleForTests(kWaitForAllWrites));

    const QList<SnapTray::HistoryEntry> entries = SnapTray::HistoryStore::loadEntries();
    QCOMPARE(entries.size(), 1);
    QVERIFY(entries.first().replayAvailable);
}

void tst_HistoryRecorder::testSerializedRetention()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const auto cleanup = drainAndRestoreHistoryOnExit();
    QVERIFY(qputenv(kHistoryDir, tempDir.path().toLocal8Bit()));

    constexpr int kWrites = 3;
    for (int i = 0; i < kWrites; ++i) {
        SnapTray::HistoryRecorder::instance().submitCaptureSession(makeRequest(i, 2));
    }
    // The single worker writes all three sessions sequentially.
    QVERIFY(SnapTray::HistoryRecorder::instance().waitForIdleForTests(kWaitForAllWrites));

    const QList<SnapTray::HistoryEntry> entries = SnapTray::HistoryStore::loadEntries();
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.at(0).createdAt, QDateTime(QDate(2026, 1, 1), QTime(12, 0, 2, 0)));
    QCOMPARE(entries.at(1).createdAt, QDateTime(QDate(2026, 1, 1), QTime(12, 0, 1, 0)));
}

void tst_HistoryRecorder::earlyExitDrainsWriter()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const auto previous = qgetenv(kHistoryDir);
    auto& recorder = SnapTray::HistoryRecorder::instance();
    QSignalSpy written(&recorder, &SnapTray::HistoryRecorder::captureSessionWritten);
    {
        const auto cleanup = drainAndRestoreHistoryOnExit();
        QVERIFY(qputenv(kHistoryDir, tempDir.path().toLocal8Bit()));
        recorder.submitCaptureSession(makeRequest(0));
        // Leave without the normal wait, as a failed assertion would.
    }
    QVERIFY(recorder.waitForIdleForTests(0));
    QCOMPARE(written.count(), 1);
    QVERIFY(written.first().at(1).toBool());
    QCOMPARE(qgetenv(kHistoryDir), previous);
    QCOMPARE(qEnvironmentVariableIsSet(kHistoryDir), !previous.isNull());
}

QTEST_MAIN(tst_HistoryRecorder)
#include "tst_HistoryRecorder.moc"
