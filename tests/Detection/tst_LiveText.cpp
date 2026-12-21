#include <QtTest>
#include <QClipboard>
#include <QPaintEvent>
#include <algorithm>
#include "detection/LiveTextOverlay.h"
#include "detection/RecognitionSession.h"
#include "qml/PinToolbarViewModel.h"
#include "qml/RegionToolbarViewModel.h"
#include <QQuickItem>
#include <QQuickView>

namespace {
class PaintProbe : public QObject
{
public:
    QRegion dirty;
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint)
            dirty += static_cast<QPaintEvent*>(event)->region();
        return false;
    }
};

OCRResult sample()
{
    return {true, QStringLiteral("單價 42\nNext item"), {}, {
        {QStringLiteral("Next item"), {0.1, 0.6, 0.8, 0.2}, 1,
            {{0, 4, {0.1, 0.6, 0.3, 0.2}}, {5, 4, {0.5, 0.6, 0.4, 0.2}}}},
        {QStringLiteral("42"), {0.6, 0.11, 0.2, 0.2}},
        {QStringLiteral("價"), {0.3, 0.1, 0.2, 0.2}},
        {QStringLiteral("單"), {0.1, 0.1, 0.2, 0.2}}
    }};
}

bool toastVisibleWithTitle(const QString& title)
{
    const auto windows = QGuiApplication::topLevelWindows();
    return std::any_of(windows.begin(), windows.end(), [&](QWindow* window) {
        auto* view = qobject_cast<QQuickView*>(window);
        return view && view->isVisible() && view->rootObject() &&
            view->rootObject()->property("title").toString() == title;
    });
}

// A host, a toolbar and a session whose OCR requests the test answers.
struct LiveTextFixture
{
    QWidget host;
    PinToolbarViewModel toolbar;
    QList<OCRCallback> requests;
    RecognitionSession session{&host, [] { return RecognitionSession::Key{}; },
        [] { return QPixmap(400, 200); },
        [this](const QPixmap&, const OCRCallback& done) { requests.append(done); }, {}};

    LiveTextFixture()
    {
        host.resize(400, 200);
        host.show();
        toolbar.setOCRAvailable(true);
        toolbar.setActiveTool(int(ToolId::Arrow));
        session.attach(&toolbar, [] { return true; });
    }

    LiveTextOverlay* start()
    {
        session.startLiveText();
        return host.findChild<LiveTextOverlay*>();
    }
};
}

class TestLiveText : public QObject
{
    Q_OBJECT
private slots:
    void nativeRangesAndOrder();
    void incompleteRangesFallBack();
    void rightToLeftRowKeepsReadingOrder();
    void mixedDirectionKeepsNativeOrder();
    void sessionAndOverlay();
    void clearsPaintedHighlights();
    void disabledToolbar();
    void denseDrag();
    void ocrFailureIsReported();
    void noTextIsNotAFailure();
    void copyWithoutSelectionHints();
    void copyConfirmsCharacterCount();
};

void TestLiveText::nativeRangesAndOrder()
{
    const LiveTextSelection selection(sample().blocks);
    QCOMPARE(selection.count(), 5);
    QCOMPARE(selection.hit({0.2, 0.2}), 0);
    QCOMPARE(selection.hit({0.7, 0.7}), 4);
    QCOMPARE(selection.hit({0.5, 0.5}), -1);
    QCOMPARE(selection.hit({1.1, 0.7}, true), 4);
    QCOMPARE(selection.hit({1.1, 0.3}, true), 2);
    QCOMPARE(selection.text(4, 0), sample().text);
    QCOMPARE(selection.text(2, 3), QStringLiteral("42\nNext"));
    QCOMPARE(selection.text(4, 4), QStringLiteral("item"));
    QCOMPARE(selection.text(-1, 1), QString());
    for (const auto scale : {1.0, 1.25, 1.5, 2.0}) {
        const auto viewport = QSize(400, 200) * scale;
        const auto region = selection.region(3, 2, viewport);
        QVERIFY(region.contains(QPoint(280, 40) * scale));
        QVERIFY(region.contains(QPoint(80, 140) * scale));
        QVERIFY(!region.contains(QPoint(280, 140) * scale));
    }
}

void TestLiveText::incompleteRangesFallBack()
{
    auto block = sample().blocks.first();
    block.text = QStringLiteral("e\u0301 中");
    block.textRanges = {{0, 2, {0.1, 0.6, 0.3, 0.2}}, {3, 1, {0.5, 0.6, 0.4, 0.2}}};
    QCOMPARE(LiveTextSelection({block}).text(0, 0), QStringLiteral("e\u0301"));
    block.textRanges[0].length = 1;
    block.textRanges[1].start = 1;
    block.textRanges[1].length = 3;
    QCOMPARE(LiveTextSelection({block}).text(0, 0), block.text);
    block.textRanges.removeLast();
    QCOMPARE(LiveTextSelection({block}).text(0, 0), block.text);
    block.textRanges.clear();
    QCOMPARE(LiveTextSelection({block}).text(0, 0), block.text);
    block.boundingRect = {};
    QCOMPARE(LiveTextSelection({block}).count(), 0);
}

void TestLiveText::rightToLeftRowKeepsReadingOrder()
{
    // Windows reports one block per word in reading order. A Hebrew row
    // reads from the right, so its first word is the rightmost box.
    const QString shalom = QStringLiteral("\u05E9\u05DC\u05D5\u05DD");
    const QString olam = QStringLiteral("\u05E2\u05D5\u05DC\u05DD");
    const QString price = QStringLiteral("\u05DE\u05D7\u05D9\u05E8");
    const LiveTextSelection selection({
        {shalom, {0.6, 0.1, 0.3, 0.2}},
        {olam, {0.1, 0.1, 0.3, 0.2}},
        {price, {0.6, 0.5, 0.3, 0.2}},
        {QStringLiteral("42"), {0.1, 0.5, 0.2, 0.2}},
        {QStringLiteral("Next"), {0.1, 0.8, 0.3, 0.1}},
        {QStringLiteral("item"), {0.5, 0.8, 0.3, 0.1}},
    });
    QCOMPARE(selection.count(), 6);
    QCOMPARE(selection.hit({0.75, 0.2}), 0);
    QCOMPARE(selection.text(0, 1), shalom + QLatin1Char(' ') + olam);
    // A number has no direction of its own; the row's Hebrew decides.
    QCOMPARE(selection.text(2, 3), price + QStringLiteral(" 42"));
    QCOMPARE(selection.text(0, selection.count() - 1),
        shalom + QLatin1Char(' ') + olam + QLatin1Char('\n') + price +
        QStringLiteral(" 42\nNext item"));
}

void TestLiveText::mixedDirectionKeepsNativeOrder()
{
    // Native OCR order, with small baseline differences and an embedded LTR run.
    const LiveTextSelection selection({
        {QStringLiteral("هذا"), {0.85, 0.11, 0.1, 0.1}},
        {QStringLiteral("هو"), {0.74, 0.10, 0.1, 0.1}},
        {QStringLiteral("Visual"), {0.30, 0.12, 0.1, 0.1}},
        {QStringLiteral("Studio"), {0.42, 0.10, 0.1, 0.1}},
        {QStringLiteral("Code"), {0.54, 0.11, 0.1, 0.1}},
        {QStringLiteral("على"), {0.17, 0.10, 0.1, 0.1}},
        {QStringLiteral("جهازي"), {0.05, 0.11, 0.1, 0.1}}
    });
    QCOMPARE(selection.text(0, 6), QStringLiteral("هذا هو Visual Studio Code على جهازي"));
    QCOMPARE(selection.text(selection.hit({0.59, 0.15}), selection.hit({0.35, 0.15})),
             QStringLiteral("Visual Studio Code"));
}

void TestLiveText::sessionAndOverlay()
{
    QWidget host;
    host.resize(400, 200);
    host.show();
    PinToolbarViewModel toolbar;
    toolbar.setOCRAvailable(true);
    toolbar.setActiveTool(int(ToolId::Arrow));
    QList<OCRCallback> requests;
    int snapshots = 0;
    RecognitionSession session(&host, [] { return RecognitionSession::Key{}; },
        [&] { ++snapshots; return QPixmap(400, 200); },
        [&](const QPixmap&, const OCRCallback& done) { requests.append(done); }, {});
    session.attach(&toolbar, [] { return true; });
    connect(&toolbar, &ToolbarViewModelBase::liveTextRequested, &session, [&] { session.startLiveText(); });
    session.requestText({});
    toolbar.handleButtonClicked(int(ToolId::LiveText));
    auto* overlay = host.findChild<LiveTextOverlay*>();
    QVERIFY(overlay && overlay->isVisible());
    QCOMPARE(overlay->cursor().shape(), Qt::BusyCursor);
    QCOMPARE(requests.size(), 1);
    requests.first()(sample());
    QCOMPARE(overlay->cursor().shape(), Qt::IBeamCursor);
    QTest::mousePress(overlay, Qt::LeftButton, {}, {280, 140});
    QTest::mouseMove(overlay, {80, 40});
    QTest::mouseRelease(overlay, Qt::LeftButton, {}, {80, 40});
    QCOMPARE(overlay->selectedText(), sample().text);
    for (int i = 1; i <= 10; ++i) host.resize(400 + i * 40, 200 + i * 20);
    QCOMPARE(overlay->size(), host.size());
    QTest::mouseClick(overlay, Qt::LeftButton, {}, {560, 80});
    QCOMPARE(overlay->selectedText(), QStringLiteral("42"));
    if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        toolbar.handleButtonClicked(int(ToolId::Copy));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("42"));
        QTest::keySequence(overlay, QKeySequence::SelectAll);
        QTest::keySequence(overlay, QKeySequence::Copy);
        QCOMPARE(QApplication::clipboard()->text(), sample().text);
    }
    QTest::keyClick(overlay, Qt::Key_Escape);
    QVERIFY(!overlay->isVisible());
    QCOMPARE(host.cursor().shape(), Qt::ArrowCursor);
    QCOMPARE(toolbar.activeTool(), int(ToolId::Arrow));
    session.startLiveText();
    QCOMPARE(requests.size(), 1);
    QCOMPARE(snapshots, 1);
    session.invalidate();
    session.startLiveText();
    QCOMPARE(requests.size(), 2);
    session.invalidate();
    requests.last()(sample());
    for (auto* child : host.findChildren<LiveTextOverlay*>()) QVERIFY(!child->isVisible());
    QCOMPARE(toolbar.activeTool(), int(ToolId::Arrow));
}

void TestLiveText::clearsPaintedHighlights()
{
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        QSKIP("Reads the isolated offscreen backing store");
    QWidget host;
    host.resize(401, 201);
    host.show();
    const auto frame = [&] {
        QCoreApplication::processEvents();
        return host.screen()->grabWindow(host.winId()).toImage();
    };
    const auto initial = frame();
    QVERIFY(!initial.isNull());
    PinToolbarViewModel toolbar;
    toolbar.setOCRAvailable(true);
    RecognitionSession session(&host, [] { return RecognitionSession::Key{}; },
        [&] { return QPixmap(host.size()); },
        [](const QPixmap&, const OCRCallback& done) { done(sample()); }, {});
    session.attach(&toolbar, [] { return true; });
    session.startLiveText();
    auto* overlay = host.findChild<LiveTextOverlay*>();
    QVERIFY(overlay);
    QTest::mousePress(overlay, Qt::LeftButton, {}, {280, 140});
    const auto oneWord = frame();
    QVERIFY(oneWord != initial);
    QTest::mouseMove(overlay, {80, 40});
    QVERIFY(frame() != oneWord);
    QTest::mouseMove(overlay, {280, 140});
    QCOMPARE(frame(), oneWord);
    QTest::mouseRelease(overlay, Qt::LeftButton, {}, {280, 140});
    toolbar.handleButtonClicked(int(ToolId::LiveText));
    QCOMPARE(frame(), initial);
}

void TestLiveText::disabledToolbar()
{
    RegionToolbarViewModel toolbar(nullptr, false);
    QSignalSpy live(&toolbar, &ToolbarViewModelBase::liveTextRequested);
    toolbar.handleButtonClicked(int(ToolId::LiveText));
    QVERIFY(live.isEmpty());
    for (const auto& button : toolbar.buttons())
        QVERIFY(button.toMap().value("id").toInt() != int(ToolId::LiveText));
}

void TestLiveText::denseDrag()
{
    QVector<OCRTextBlock> blocks;
    constexpr int rows = 100;
    constexpr int columns = 30;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
            blocks.append({QStringLiteral("abc"), {double(x)/columns, double(y)/rows, 0.8/columns, 0.8/rows}});
    const QSize viewport(3840, 2160);
    QWidget host;
    host.resize(viewport);
    host.show();
    PinToolbarViewModel toolbar;
    toolbar.setOCRAvailable(true);
    int scans = 0;
    RecognitionSession session(&host, [] { return RecognitionSession::Key{}; },
        [&] { return QPixmap(viewport); },
        [&](const QPixmap&, const OCRCallback& done) {
            ++scans;
            done({true, "abc", {}, blocks});
        }, {});
    session.attach(&toolbar, [] { return true; });
    session.startLiveText();
    auto* overlay = host.findChild<LiveTextOverlay*>();
    QVERIFY(overlay);
    QTest::mousePress(overlay, Qt::LeftButton, {}, {20, 8});
    QCoreApplication::processEvents();
    PaintProbe probe;
    overlay->installEventFilter(&probe);
    QList<qint64> samples;
    qint64 dirtyPixels = 0;
    for (int i = 1; i < rows * 2 - 1; ++i) {
        const int row = i < rows ? i : 2 * (rows - 1) - i;
        probe.dirty = {};
        QElapsedTimer timer;
        timer.start();
        QTest::mouseMove(overlay, {20, qRound((row + 0.4) * viewport.height() / rows)});
        QCoreApplication::processEvents();
        samples.append(timer.nsecsElapsed());
        QVERIFY(!probe.dirty.isEmpty());
        for (const auto& rect : probe.dirty) dirtyPixels += rect.width() * rect.height();
    }
    QTest::mouseRelease(overlay, Qt::LeftButton, {}, {20, 8});
    QCOMPARE(overlay->selectedText(), QStringLiteral("abc"));
    QCOMPARE(scans, 1);
    QVERIFY(dirtyPixels < 2 * viewport.width() * viewport.height());
#ifndef QT_DEBUG
    std::sort(samples.begin(), samples.end());
    qInfo() << "4K drag through paint, p50/p95/max ns"
            << samples[samples.size()/2] << samples[samples.size()*95/100] << samples.last()
            << "mean dirty pixels" << dirtyPixels / samples.size();
#endif
}

void TestLiveText::ocrFailureIsReported()
{
    LiveTextFixture fixture;
    QPointer<LiveTextOverlay> overlay = fixture.start();
    QVERIFY(overlay && overlay->isVisible());
    QCOMPARE(fixture.requests.size(), 1);
    OCRResult timedOut;
    timedOut.error = QStringLiteral("Recognition timed out");
    // The engine's error text can quote recognized content, so it stays out
    // of the log.
    QTest::ignoreMessage(QtWarningMsg, "LiveTextOverlay: OCR engine failure");
    fixture.requests.first()(timedOut);
    QVERIFY(!overlay || !overlay->isVisible());
    QCOMPARE(fixture.toolbar.activeTool(), int(ToolId::Arrow));
    QTRY_VERIFY(toastVisibleWithTitle(
        QCoreApplication::translate("RegionSelector", "Failed to process selected region")));
}

void TestLiveText::noTextIsNotAFailure()
{
    LiveTextFixture fixture;
    QPointer<LiveTextOverlay> overlay = fixture.start();
    QVERIFY(overlay && overlay->isVisible());
    OCRResult empty;
    empty.error = ocrNoTextDetectedError();
    QTest::failOnWarning(QRegularExpression(QStringLiteral("LiveTextOverlay")));
    fixture.requests.first()(empty);
    QVERIFY(!overlay || !overlay->isVisible());
    QTRY_VERIFY(toastVisibleWithTitle(QStringLiteral("No selectable text found")));
}

void TestLiveText::copyWithoutSelectionHints()
{
    LiveTextFixture fixture;
    QPointer<LiveTextOverlay> overlay = fixture.start();
    QVERIFY(overlay && overlay->isVisible());
    fixture.requests.first()(sample());
    QVERIFY(overlay->selectedText().isEmpty());
    const QString hint = QStringLiteral("Select text to copy");
    QVERIFY(!toastVisibleWithTitle(hint));
    const bool ownsClipboard = QGuiApplication::platformName() == QStringLiteral("offscreen");
    if (ownsClipboard) QApplication::clipboard()->setText(QStringLiteral("before"));

    // Nothing selected: Copy keeps the capture and the clipboard, and says why.
    fixture.toolbar.handleButtonClicked(int(ToolId::Copy));
    QTRY_VERIFY(toastVisibleWithTitle(hint));
    QVERIFY(overlay && overlay->isVisible());
    if (ownsClipboard) QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("before"));
}

void TestLiveText::copyConfirmsCharacterCount()
{
    LiveTextFixture fixture;
    QPointer<LiveTextOverlay> overlay = fixture.start();
    QVERIFY(overlay && overlay->isVisible());
    fixture.requests.first()(sample());
    QTest::keySequence(overlay, QKeySequence::SelectAll);
    const QString text = overlay->selectedText();
    QCOMPARE(text, sample().text);
    const QString confirmation =
        QCoreApplication::translate("RegionSelector", "Copied %1 characters").arg(text.length());
    QVERIFY(!toastVisibleWithTitle(confirmation));

    // Like every other copy path, a successful copy says what was copied.
    fixture.toolbar.handleButtonClicked(int(ToolId::Copy));
    QTRY_VERIFY(toastVisibleWithTitle(confirmation));
    QVERIFY(overlay && overlay->isVisible());
    if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
        QCOMPARE(QApplication::clipboard()->text(), text);
}

QTEST_MAIN(TestLiveText)
#include "tst_LiveText.moc"
