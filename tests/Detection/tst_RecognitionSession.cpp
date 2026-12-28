#include <QtTest>
#include "settings/RegionCaptureSettingsManager.h"
#include <QWidget>
#include <QClipboard>
#include <QMenu>
#include "detection/RecognitionSession.h"
#include "qml/RegionToolbarViewModel.h"
#include "qml/OCRResultViewModel.h"
#include "qml/QRCodeResultViewModel.h"

struct Fixture {
    QWidget host;
    RegionToolbarViewModel toolbar{nullptr, true};
    RecognitionSession::Key key{1, 1, QRect(0, 0, 50, 50), {"en-US"}};
    int snapshots = 0;
    QList<OCRCallback> text;
    QList<QRDecodeCallback> codes;
    RecognitionSession session{&host, [this] { return key; },
        [this] { ++snapshots; return QPixmap(key.nativeRect.size()); },
        [this](const auto&, const auto& done) { text.append(done); },
        [this](const auto&, const auto& done) { codes.append(done); }};
    Fixture() { session.attach(&toolbar, [] { return true; }); }
};

class TestRecognitionSession : public QObject
{
    Q_OBJECT
private slots:
    void sharedJobs();
    void openEditorsFollowCurrentPixels()
    {
        Fixture f;
        f.host.show();
        OCRResultViewModel text;
        QRCodeResultViewModel code;
        text.setOCRResult({true, "old"});
        text.setVerticalRetrySource(QPixmap(8, 8), [](const auto&, const auto&) {});
        code.setResult("old", "QR");
        f.session.followResult(&text);
        f.session.followResult(&code);
        ++f.key.revision;
        f.session.invalidate();
        QVERIFY(text.text().isEmpty() && code.text().isEmpty());
        QTRY_COMPARE(f.text.size(), 1);
        QTRY_COMPARE(f.codes.size(), 1);
        ++f.key.revision;
        f.session.invalidate();
        auto oldText = f.text.first();
        auto oldCode = f.codes.first();
        oldText({true, "obsolete"});
        oldCode({true, "obsolete"});
        QVERIFY(text.text().isEmpty() && code.text().isEmpty());
        QTRY_COMPARE(f.text.size(), 2);
        QTRY_COMPARE(f.codes.size(), 2);
        f.text.last()({true, "new text"});
        f.codes.last()({true, "new code"});
        QCOMPARE(text.text(), QString("new text"));
        QCOMPARE(code.text(), QString("new code"));
        QVERIFY(text.verticalRetryAvailable());
        QCOMPARE(f.snapshots, 2);

        text.setText("draft");
        const auto count = text.characterCountText();
        ++f.key.revision;
        f.session.invalidate();
        QCOMPARE(text.text(), QString("draft"));
        QVERIFY(text.characterCountText() != count);
        QTRY_COMPARE(f.codes.size(), 3);
        code.setText("edited during scan");
        f.codes.last()({true, "replacement"});
        QCOMPARE(code.text(), QString("edited during scan"));
        QCOMPARE(f.text.size(), 2);
    }
    void toolbarVisibility()
    {
        auto& settings = RegionCaptureSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        Fixture f;
        auto hide = [&](QStringList keys) {
            settings.setHiddenToolbarTools(keys);
            f.toolbar.refreshButtons();
        };
        hide({"OCR", "QRCode", "LiveText"});
        QVERIFY(QMetaObject::invokeMethod(&f.session.m_settle, "timeout"));
        QVERIFY(f.text.isEmpty());
        QVERIFY(f.codes.isEmpty());
        hide({"OCR", "QRCode"});
        QVERIFY(QMetaObject::invokeMethod(&f.session.m_settle, "timeout"));
        QCOMPARE(f.text.size(), 1);
        QVERIFY(f.codes.isEmpty());
        f.text.first()({true, "text"});
        QVERIFY(f.toolbar.suggestedTools().isEmpty());
        hide({"OCR"});
        QVERIFY(QMetaObject::invokeMethod(&f.session.m_settle, "timeout"));
        QCOMPARE(f.codes.size(), 1);
        f.codes.first()({true, "code"});
        f.session.m_tsv = "a\tb";
        QCOMPARE(f.toolbar.suggestedTools(), QVariantList{int(ToolId::QRCode)});
        QCOMPARE(f.session.suggestions().size(), 1);
        QCOMPARE(f.session.suggestions().first().value, QString("code"));
        emit f.toolbar.suggestionsRequested();
        QVERIFY(f.session.m_menu);
        QCOMPARE(f.session.m_menu->actions().size(), 1);
        hide({"QRCode"});
        QVERIFY(!f.session.m_menu);
        QCOMPARE(f.toolbar.suggestedTools(), QVariantList{int(ToolId::OCR)});
        QCOMPARE(f.session.suggestions().size(), 2);
        hide({"QRCode", "OCR"});
        QVERIFY(f.toolbar.suggestedTools().isEmpty());
        QVERIFY(f.session.suggestions().isEmpty());
        hide({});
        QCOMPARE(f.toolbar.suggestedTools().size(), 2);
        QCOMPARE(f.session.suggestions().size(), 3);
        QCOMPARE(f.snapshots, 1);
    }
    void queuedScansRespectVisibility()
    {
        auto& settings = RegionCaptureSettingsManager::instance();
        auto reset = qScopeGuard([&] { settings.setHiddenToolbarTools({}); });
        Fixture f;
        f.session.requestText({});
        f.session.requestCode({});
        auto oldText = f.text.first();
        auto oldCode = f.codes.first();
        ++f.key.revision;
        f.session.invalidate();
        int delivered = 0;
        f.session.requestText([&](const auto&, const auto&) { ++delivered; });
        f.session.requestCode({});
        settings.setHiddenToolbarTools({"OCR", "LiveText", "QRCode"});
        f.toolbar.refreshButtons();
        oldCode({true, "old"});
        oldText({true, "old"});
        QCOMPARE(f.codes.size(), 1);
        QCOMPARE(f.text.size(), 2);
        f.text.last()({true, "new"});
        QCOMPARE(delivered, 1);
        QVERIFY(f.toolbar.suggestedTools().isEmpty());
    }
    void sharedAnalysis();
    void staleResults();
    void actions();
    void explicitCopyOnly();
    void timeoutAndRetry();
    void ocrDeadlineAndLateResult();
};

void TestRecognitionSession::sharedJobs()
{
    for (bool qrFirst : {true, false}) {
        Fixture f;
        const auto original = f.toolbar.buttons();
        QSignalSpy changed(&f.toolbar, &ToolbarViewModelBase::buttonsChanged);
        int delivered = 0;
        auto done = [&](const OCRResult& result, const QPixmap& pixels) {
            QCOMPARE(result.text, QStringLiteral("hello"));
            QCOMPARE(pixels.size(), QSize(50, 50));
            ++delivered;
        };
        f.session.requestText({});
        f.session.requestText(done);
        f.session.requestCode({});
        f.session.requestCode({});
        QCOMPARE(f.text.size(), 1);
        QCOMPARE(f.codes.size(), 1);
        QCOMPARE(f.snapshots, 1);
        auto text = f.text.first();
        auto code = f.codes.first();
        if (qrFirst) code({true, "https://example.org"});
        text({true, "hello"});
        if (!qrFirst) code({true, "https://example.org"});
        f.session.requestText(done);
        QCOMPARE(delivered, 2);
        QCOMPARE(f.text.size(), 1);
        QCOMPARE(f.toolbar.buttons(), original);
        QVERIFY(changed.isEmpty());
        QCOMPARE(f.toolbar.suggestedTools().size(), 2);
        QCOMPARE(f.session.suggestions().first().action, RecognitionSession::Action::CopyLink);
    }
}

void TestRecognitionSession::sharedAnalysis()
{
    Fixture f;
    OCRResult input{true, "A B\nC D"};
    input.blocks = {{"A", QRectF(0.1, 0.1, 0.08, 0.03)}, {"B", QRectF(0.5, 0.1, 0.08, 0.03)},
                    {"C", QRectF(0.1, 0.2, 0.08, 0.03)}, {"D", QRectF(0.5, 0.2, 0.08, 0.03)}};
    f.session.requestText({});
    f.text.first()(input);
    QFuture<TableDetectionResult> shared;
    f.session.requestText([&](const auto& result, const auto&) {
        shared = f.session.analysisFor(result);
    });
    QVERIFY(shared.isValid());
    QTRY_VERIFY(shared.isFinished());
    QCOMPARE(shared.result().tsv, QStringLiteral("A\tB\nC\tD"));
    QTRY_COMPARE(f.session.suggestions().first().action, RecognitionSession::Action::CopyTable);
    QCOMPARE(f.text.size(), 1);
    auto replacement = input;
    replacement.blocks[0].text = "new";
    QVERIFY(!f.session.analysisFor(replacement).isValid());
    f.session.invalidate();
    QVERIFY(!f.session.analysisFor(input).isValid());
}

void TestRecognitionSession::staleResults()
{
    Fixture f;
    int accepted = 0;
    auto ready = [&](const auto&, const auto&) { ++accepted; };
    f.session.requestText(ready);
    auto first = f.text.first();
    for (int i = 0; i < 10; ++i) {
        ++f.key.revision;
        f.session.invalidate();
        f.session.requestText(ready);
    }
    QCOMPARE(f.text.size(), 1);
    first({true, "hidden"});
    QCOMPARE(f.text.size(), 2);
    QCOMPARE(accepted, 0);
    QVERIFY(f.session.suggestions().isEmpty());
    f.text.last()({true, "shown"});
    QCOMPARE(accepted, 1);
    f.key.languages = {"ja-JP"};
    f.session.requestCode(ready);
    QVERIFY(f.toolbar.suggestedTools().isEmpty());
    f.key.nativeRect.translate(1, 0);
    f.codes.first()({true, "stale"});
    QCOMPARE(accepted, 1);
    QVERIFY(f.session.suggestions().isEmpty());
    OCRCallback late;
    {
        Fixture other;
        other.session.requestText(ready);
        late = other.text.first();
    }
    late({true, "closed"});
    QCOMPARE(accepted, 1);
}

void TestRecognitionSession::actions()
{
    using Action = RecognitionSession::Action;
    const QString link = "https://example.org/path";
    const auto items = RecognitionSession::classify(link, {}, link);
    QCOMPARE(items.size(), 2);
    QCOMPARE(items.at(0).action, Action::CopyLink);
    QCOMPARE(items.at(1).action, Action::OpenLink);
    QCOMPARE(RecognitionSession::classify("a@example.org", {}, {}).first().action, Action::CopyEmail);
    QCOMPARE(RecognitionSession::classify("abc", "a\tb", {}).first().action, Action::CopyTable);
    QCOMPARE(RecognitionSession::classify({}, {}, "file:///example").first().action, Action::CopyQR);
    QCOMPARE(RecognitionSession::classify("https://u@example.org", {}, {}).size(), 1);
    QVERIFY(RecognitionSession::classify({}, {}, {}).isEmpty());
    Fixture f;
    f.toolbar.setOCRAvailable(false);
    f.session.m_settle.start(0);
    QTRY_COMPARE(f.codes.size(), 1);
    QVERIFY(f.text.isEmpty());
}

void TestRecognitionSession::explicitCopyOnly()
{
    if (QGuiApplication::platformName() != "offscreen") QSKIP("Requires isolated clipboard");
    Fixture f;
    auto* clipboard = QApplication::clipboard();
    clipboard->setText("unchanged");
    f.session.requestCode({});
    f.codes.first()({true, "https://example.org/path"});
    emit f.toolbar.suggestionsRequested();
    QVERIFY(f.session.m_menu);
    QCOMPARE(clipboard->text(), QStringLiteral("unchanged"));
    auto* copy = f.session.m_menu->actions().first();
    copy->trigger();
    QCOMPARE(clipboard->text(), QStringLiteral("https://example.org/path"));
    clipboard->setText("new");
    ++f.key.revision;
    copy->trigger();
    QCOMPARE(clipboard->text(), QStringLiteral("new"));
}

void TestRecognitionSession::timeoutAndRetry()
{
    Fixture f;
    int failed = 0;
    f.session.requestCode([&](const QRDecodeResult& result, const QPixmap&) {
        QVERIFY(!result.success);
        ++failed;
    });
    f.session.m_code.timeout.start(1);
    QTRY_COMPARE(failed, 1);
    f.session.requestCode({});
    QCOMPARE(f.codes.size(), 2);
    f.codes.first()({true, "late"});
    QVERIFY(f.session.suggestions().isEmpty());
    f.codes.last()({false, {}, {}, "engine failure"});
    f.session.requestCode({});
    QCOMPARE(f.codes.size(), 3);
}

void TestRecognitionSession::ocrDeadlineAndLateResult()
{
    Fixture f;
    QStringList delivered;
    auto ready = [&](const OCRResult& result, const QPixmap&) {
        delivered << (result.success ? result.text : result.error);
    };
    f.session.requestText(ready);
    f.session.requestCode({});
    QCOMPARE(f.session.m_code.timeout.interval(), 15000);
#ifdef Q_OS_MACOS
    // This process only uses fake runners. Vision has not completed a scan.
    QCOMPARE(f.session.m_text.timeout.interval(), 60000);
#else
    QCOMPARE(f.session.m_text.timeout.interval(), 15000);
#endif
    const auto late = f.text.first();
    f.session.m_text.timeout.start(1);
    QTRY_COMPARE(delivered, QStringList{RecognitionSession::tr("Recognition timed out")});

    f.session.requestText(ready);
    QCOMPARE(f.text.size(), 2);
    late({true, "obsolete"});
    QVERIFY(f.session.m_text.timeout.isActive());
    QVERIFY(f.session.suggestions().isEmpty());
    QCOMPARE(delivered.size(), 1);
    f.text.last()({true, "retry"});
    QCOMPARE(delivered.size(), 2);
    QCOMPARE(delivered.last(), QStringLiteral("retry"));
    QVERIFY(!f.session.m_text.timeout.isActive());
}

QTEST_MAIN(TestRecognitionSession)
#include "tst_RecognitionSession.moc"
