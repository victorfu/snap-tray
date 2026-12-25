#include <QtTest>

#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QWindow>

#include "PreviewKeyboard.h"
#include "qml/RecordingPreviewBackend.h"

// User-facing discard paths (trash button, Esc, title-bar close) must ask
// before deleting the recording; Esc on the question keeps it.
class tst_RecordingPreviewDiscard : public QObject
{
    Q_OBJECT

private slots:
    void requestDiscardWaitsForConfirmation();
    void programmaticCloseStillDiscards();
    void titleBarCloseAsksInsteadOfDiscarding();
    void keyboardFlow();
    void applicationQuitCloseIsNotBlocked_data();
    void applicationQuitCloseIsNotBlocked();
    void saveAppliesATypedTrimTime_data();
    void saveAppliesATypedTrimTime();
    void undoRefreshesAConfirmedTrimTime();
    void shortcutHintsNameThePlatformModifier_data();
    void shortcutHintsNameThePlatformModifier();

private:
    static QQuickView* findPreviewWindow();

};

QQuickView* tst_RecordingPreviewDiscard::findPreviewWindow()
{
    for (QWindow* window : QGuiApplication::topLevelWindows()) {
        if (window->isVisible() && window->title() == RecordingPreviewBackend::tr("Recording Preview")) {
            return qobject_cast<QQuickView*>(window);
        }
    }
    return nullptr;
}

void tst_RecordingPreviewDiscard::requestDiscardWaitsForConfirmation()
{
    RecordingPreviewBackend backend(QStringLiteral("temporary.mp4"));
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
    QSignalSpy pendingChanged(&backend, &RecordingPreviewBackend::discardConfirmationChanged);

    backend.requestDiscard();
    QVERIFY(backend.discardConfirmationPending());
    QCOMPARE(pendingChanged.count(), 1);
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);

    // A repeated request (double click, key repeat) is one question.
    backend.requestDiscard();
    QCOMPARE(pendingChanged.count(), 1);

    backend.cancelDiscard();
    QVERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);

    backend.requestDiscard();
    backend.discard();
    QVERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 1);
    QCOMPARE(closed.count(), 1);
    QCOMPARE(closed.first().first().toBool(), false);

    // After closing, nothing reopens the question.
    backend.requestDiscard();
    QVERIFY(!backend.discardConfirmationPending());
}

void tst_RecordingPreviewDiscard::programmaticCloseStillDiscards()
{
    // SnapTray's own close (e.g. teardown) keeps the existing contract.
    RecordingPreviewBackend backend(QStringLiteral("temporary.mp4"));
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    backend.close();
    QCOMPARE(discarded.count(), 1);
}

void tst_RecordingPreviewDiscard::titleBarCloseAsksInsteadOfDiscarding()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));

    // QWindow::close() goes through the platform window like the title-bar button.
    QVERIFY(!view->close());
    QVERIFY(view->isVisible());
    QVERIFY(backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);
    QCOMPARE(closed.count(), 0);

    auto* overlay = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("discardConfirmation"));
    QVERIFY(overlay);
    QVERIFY(overlay->isVisible());

    backend.cancelDiscard();
    QVERIFY(!overlay->isVisible());
    QVERIFY(view->isVisible());

    // A confirmed discard closes the window once.
    backend.requestDiscard();
    backend.discard();
    QCOMPARE(discarded.count(), 1);
    QCOMPARE(closed.count(), 1);
}

void tst_RecordingPreviewDiscard::keyboardFlow()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    QVERIFY(SnapTray::Test::activatePreviewForKeys(view));

    // Esc asks; Esc again keeps the recording.
    QTest::keyClick(view, Qt::Key_Escape);
    QVERIFY(backend.discardConfirmationPending());
    QTest::keyClick(view, Qt::Key_Escape);
    QVERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);

    // Enter on the default button keeps the recording.
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::keyClick(view, Qt::Key_Return);
    QVERIFY(!backend.discardConfirmationPending());
    QCOMPARE(discarded.count(), 0);

    // Tab moves to Discard; Enter confirms.
    QTest::keyClick(view, Qt::Key_Escape);
    QTest::keyClick(view, Qt::Key_Tab);
    QTest::keyClick(view, Qt::Key_Return);
    QCOMPARE(discarded.count(), 1);
}

void tst_RecordingPreviewDiscard::applicationQuitCloseIsNotBlocked_data()
{
    QTest::addColumn<bool>("importing");
    QTest::newRow("idle") << false;
    QTest::newRow("importing audio") << true;
}

void tst_RecordingPreviewDiscard::applicationQuitCloseIsNotBlocked()
{
    // QCoreApplication::quit() closes every window and stops if one refuses;
    // the preview must not cancel Exit. Deliver the app's Quit event to the
    // backend's filter without actually ending the test's event loop.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    QSignalSpy closed(&backend, &RecordingPreviewBackend::closed);
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));

    QSignalSpy discarded(&backend, &RecordingPreviewBackend::discardRequested);
    QFETCH(bool, importing);
    backend.m_importingAudio = importing;
    QEvent quit(QEvent::Quit);
    backend.eventFilter(qApp, &quit);
    QVERIFY(backend.m_audioImportCancelToken->load());
    QVERIFY(view->close());
    QVERIFY(!backend.discardConfirmationPending());
    QCOMPARE(closed.count(), 1);
    // Quitting is not discarding: the recording stays for recovery (#157).
    QCOMPARE(discarded.count(), 0);
}

void tst_RecordingPreviewDiscard::saveAppliesATypedTrimTime_data()
{
    QTest::addColumn<QString>("typed");
    QTest::addColumn<qint64>("trimStart");
    QTest::addColumn<bool>("saved");
    QTest::newRow("valid") << QStringLiteral("0:02.500") << qint64(2500) << true;
    QTest::newRow("invalid") << QStringLiteral("nonsense") << qint64(1000) << false;
}

void tst_RecordingPreviewDiscard::saveAppliesATypedTrimTime()
{
    // PR #167 review: a time typed without Enter or Tab was ignored by Save,
    // which exported the old range.
    QFETCH(QString, typed);
    QFETCH(qint64, trimStart);
    QFETCH(bool, saved);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.updateDuration(10000);
    backend.setTrimStart(1000);
    backend.setTrimEnd(5000);
    QVERIFY(backend.hasTrim());
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    auto* field = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewTrimStartField"));
    QVERIFY(field);
    QTRY_VERIFY(field->isVisible());
    field->setProperty("text", typed); // typed, not confirmed
    field->setProperty("edited", true);
    QSignalSpy processing(&backend, &RecordingPreviewBackend::processingChanged);
    QSignalSpy errors(&backend, &RecordingPreviewBackend::errorMessageChanged);
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "saveWithCrop"));
    QCOMPARE(backend.trimStart(), trimStart);
    // Save went ahead (it then fails on the missing file) only with a valid time.
    QCOMPARE(processing.count() > 0 || errors.count() > 0, saved);
    if (!saved) QVERIFY(field->property("invalid").toBool());
    backend.requestDiscard();
}

void tst_RecordingPreviewDiscard::undoRefreshesAConfirmedTrimTime()
{
    // PR #167 review: after a time confirmed with Enter, Undo left the
    // focused field showing it, and Save then applied it again.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.updateDuration(10000);
    backend.setTrimStart(1000);
    backend.setTrimEnd(5000);
    backend.commitTrimEdit();
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    QVERIFY(QTest::qWaitForWindowExposed(view));
    auto* field = view->rootObject()->findChild<QQuickItem*>(QStringLiteral("previewTrimStartField"));
    QVERIFY(field);
    QTRY_VERIFY(field->isVisible());
    // The case only exists while the field keeps keyboard focus.
    view->requestActivate();
    field->forceActiveFocus();
    if (!QTest::qWaitFor([field] { return field->hasActiveFocus(); }, 2000))
        QSKIP("The preview window cannot take keyboard focus in this session");
    // Typed and confirmed (Enter): applied, focus stays in the field.
    field->setProperty("text", QStringLiteral("0:02.000"));
    field->setProperty("edited", true);
    QVERIFY(QMetaObject::invokeMethod(field, "commitText"));
    QCOMPARE(backend.trimStart(), qint64(2000));
    // Undo while the field still has focus: it shows the restored time.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "undoEdit"));
    QCOMPARE(backend.trimStart(), qint64(1000));
    QCOMPARE(field->property("text").toString(), backend.formatPreciseTime(1000));
    // Save must not bring the undone time back.
    QVERIFY(QMetaObject::invokeMethod(view->rootObject(), "saveWithCrop"));
    QCOMPARE(backend.trimStart(), qint64(1000));
    backend.requestDiscard();
}

void tst_RecordingPreviewDiscard::shortcutHintsNameThePlatformModifier_data()
{
    QTest::addColumn<QString>("button");
    QTest::addColumn<QString>("key");
    QTest::newRow("undo") << QStringLiteral("previewUndoButton") << QStringLiteral("Z");
    QTest::newRow("redo") << QStringLiteral("previewRedoButton") << QStringLiteral("Shift+Z");
    QTest::newRow("export") << QStringLiteral("previewExportOptions") << QStringLiteral("S");
}

// The tooltips must name the key that works: the preview's key handlers test
// ControlModifier, which is the Command key on macOS.
void tst_RecordingPreviewDiscard::shortcutHintsNameThePlatformModifier()
{
    QFETCH(QString, button);
    QFETCH(QString, key);
#ifdef Q_OS_MACOS
    const QString modifier = QStringLiteral("Cmd+");
    const QString other = QStringLiteral("Ctrl+");
#else
    const QString modifier = QStringLiteral("Ctrl+");
    const QString other = QStringLiteral("Cmd+");
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    RecordingPreviewBackend backend(dir.filePath(QStringLiteral("missing.mp4")));
    backend.show();
    QQuickView* view = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((view = findPreviewWindow()) != nullptr, 5000);
    auto* item = view->rootObject()->findChild<QQuickItem*>(button);
    QVERIFY(item);
    const QString hint = item->property("tooltipText").toString();
    QVERIFY2(hint.contains(modifier + key), qPrintable(hint));
    QVERIFY2(!hint.contains(other), qPrintable(hint));
    backend.requestDiscard();
}

QTEST_MAIN(tst_RecordingPreviewDiscard)
#include "tst_RecordingPreviewDiscard.moc"
