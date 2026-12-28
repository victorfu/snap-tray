#include "scrollcapture/ScrollContentAssembler.h"
#include <QtTest>
#include <QColorSpace>
#include <algorithm>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#endif

using namespace snaptray::scrollcapture;

namespace {
constexpr int kWidth = 120;
constexpr int kHeight = 180;
constexpr int kHeader = 20;
constexpr int kContentWidth = 90;

QImage document()
{
    QImage image(kWidth, 800, QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const quint32 value = quint32(y * 2654435761U + x * 40503U);
            image.setPixel(x, y, qRgb(value & 255, (value >> 8) & 255, (value >> 16) & 255));
        }
    }
    return image;
}

QImage viewport(const QImage& doc, int offset, int contentLeft = 0, int footer = 0)
{
    QImage image(kWidth, kHeight, QImage::Format_ARGB32);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            const bool contentColumn = x >= contentLeft && x < contentLeft + kContentWidth;
            const int row = y < kHeader || y >= kHeight - footer ? 600 + y
                : y - kHeader + (contentColumn ? offset : std::min(offset, 38));
            image.setPixel(x, y, doc.pixel(x, row));
        }
    }
    return image;
}
}

class tst_ScrollContentAssembler : public QObject
{
    Q_OBJECT
private slots:
    void incrementalBoundedReplay();
    void preservesAndChecksColorSpace();
    void exportsExactContentAcrossStickyTransition();
    void variableShiftsPreserveEveryRow();
    void rejectsDiscontinuousSession();
    void excludesScrollbarThatChangesBetweenPairs();
    void rejectsCroppingScrollingTextAroundAnOcclusion();
    void widensOverlapWithoutMovingSeam();
    void raisedSeamRequiresExactEndpoints();
    void mandatorySpanCanUseAnotherRectangle();
    void bottomMarginRequiresExclusiveRows();
    void rejectsDroppedRepeatingIcons();
    void rejectsInvalidOrBlankInput();
    void rejectsRepeatingContentWithoutUniqueEvidence();
    void rejectsMinorityContent();
    void respectsPixelBudget();
    void repeatedLongPage();
    void geometryVariants_data();
    void geometryVariants();
    void rejectsOffByOneShift();
    void defaultResultIsNotSuccess();
};

void tst_ScrollContentAssembler::exportsExactContentAcrossStickyTransition()
{
    const auto doc = document();
    QVector<ScrollContentPair> pairs;
    for (int offset = 0; offset < 120; offset += 30) {
        pairs.append({viewport(doc, offset), viewport(doc, offset + 30), 30});
    }
    const auto result = assembleScrollContent(pairs);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.contentRect, QRect(0, kHeader, kContentWidth, kHeight - kHeader));
    QCOMPARE(result.image.size(), QSize(kWidth, kHeight + 120));
    QCOMPARE(result.image.copy(0, 0, kWidth, kHeight), pairs.first().before);
    QCOMPARE(result.image.copy(0, kHeader, kContentWidth, kHeight - kHeader + 120),
             doc.copy(0, 0, kContentWidth, kHeight - kHeader + 120));
    // Sidebar is preserved once, never repeated or replaced with invented pixels.
    for (int y = kHeight; y < result.image.height(); ++y) {
        for (int x = kContentWidth; x < kWidth; ++x) QCOMPARE(result.image.pixel(x, y), QRgb(0));
    }
}

void tst_ScrollContentAssembler::variableShiftsPreserveEveryRow()
{
    const auto doc = document();
    QVector<ScrollContentPair> pairs;
    int offset = 0;
    for (int shift : {30, 31, 29, 30}) {
        pairs.append({viewport(doc, offset), viewport(doc, offset + shift), shift});
        offset += shift;
    }
    const auto result = assembleScrollContent(pairs);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.contentRect, QRect(0, kHeader, kContentWidth, kHeight - kHeader));
    QCOMPARE(result.image.size(), QSize(kWidth, kHeight + offset));
    QCOMPARE(result.image.copy(result.contentRect.x(), result.contentRect.y(),
                               result.contentRect.width(), result.contentRect.height() + offset),
             doc.copy(result.contentRect.x(), result.contentRect.y() - kHeader,
                      result.contentRect.width(), result.contentRect.height() + offset));
    QCOMPARE(result.image.copy(0, 0, kWidth, result.contentRect.bottom() + 1),
             pairs.first().before.copy(0, 0, kWidth, result.contentRect.bottom() + 1));
}

void tst_ScrollContentAssembler::rejectsDiscontinuousSession()
{
    const auto doc = document();
    const auto result = assembleScrollContent({{viewport(doc, 0), viewport(doc, 30), 30},
                                              {viewport(doc, 31), viewport(doc, 61), 30}});
    QCOMPARE(result.error, QStringLiteral("discontinuous_capture"));
    QVERIFY(result.image.isNull());
}

void tst_ScrollContentAssembler::excludesScrollbarThatChangesBetweenPairs()
{
    const auto doc = document();
    auto first = doc.copy(0, 0, kWidth, kHeight);
    auto settled = doc.copy(0, 30, kWidth, kHeight);
    auto next = settled;
    auto last = doc.copy(0, 60, kWidth, kHeight);
    constexpr int scrollbar = kWidth - 1;
    for (int y = 0; y < kHeight; ++y) {
        // A changing strip happens to overlap within each pair, but not
        // between the two captures at the same scroll position.
        first.setPixel(scrollbar, y, qRgb(24, 24, 24));
        settled.setPixel(scrollbar, y, qRgb(24, 24, 24));
        next.setPixel(scrollbar, y, qRgb(200, 200, 200));
        last.setPixel(scrollbar, y, qRgb(200, 200, 200));
    }
    const auto result = assembleScrollContent({{first, settled, 30}, {next, last, 30}});
    QVERIFY2(result.ok(), qPrintable(result.error));
    ScrollContentStream stream;
    QCOMPARE(stream.add({first, settled, 30}), QString());
    QCOMPARE(stream.add({next, last, 30}), QString());
    const auto replay = stream.finish();
    QCOMPARE(replay.contentRect, result.contentRect);
    QCOMPARE(replay.image, result.image);
    QCOMPARE(stream.finish().image, result.image);
    QCOMPARE(result.contentRect, QRect(0, 0, scrollbar, kHeight));
    QCOMPARE(result.image.copy(0, 0, scrollbar, kHeight + 60), doc.copy(0, 0, scrollbar, kHeight + 60));
}

void tst_ScrollContentAssembler::rejectsCroppingScrollingTextAroundAnOcclusion()
{
    const auto doc = document();
    auto frame0 = doc.copy(0, 0, kWidth, kHeight);
    auto frame1 = doc.copy(0, 30, kWidth, kHeight);
    auto frame2 = doc.copy(0, 60, kWidth, kHeight);
    auto frame3 = doc.copy(0, 90, kWidth, kHeight);
    // A temporary overlay crosses the right-hand portion of the document.
    // A rectangle that drops this column can still have perfect overlaps.
    for (int y = 40; y < 115; ++y) {
        for (int x = kContentWidth; x < kWidth; ++x) {
            frame0.setPixel(x, y, qRgb(255, 255, 255));
        }
    }
    const auto result = assembleScrollContent({{frame0, frame1, 30}, {frame1, frame2, 30}, {frame2, frame3, 30}});
    QCOMPARE(result.error, QStringLiteral("moving_content_outside_crop"));
    QVERIFY(result.image.isNull());
}

void tst_ScrollContentAssembler::widensOverlapWithoutMovingSeam()
{
    const auto doc = document();
    auto first = doc.copy(0, 0, kWidth, kHeight);
    // A one-column difference near the page edge. The largest rectangle
    // would discard 20 moving columns. A shorter exact overlap preserves all.
    auto fourth = doc.copy(0, 90, kWidth, kHeight);
    fourth.setPixel(19, 45, qRgb(255, 255, 255));
    const auto second = doc.copy(0, 30, kWidth, kHeight);
    const auto third = doc.copy(0, 60, kWidth, kHeight);
    const auto result = assembleScrollContent({{first, second, 30}, {second, third, 30},
                                               {third, fourth, 30}});
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.contentRect, QRect(0, 46, kWidth, kHeight - 46));
    QCOMPARE(result.image, doc.copy(0, 0, kWidth, kHeight + 90));
}

void tst_ScrollContentAssembler::bottomMarginRequiresExclusiveRows()
{
    auto doc = document();
    auto before = doc.copy(0, 0, kWidth, kHeight);
    auto after = doc.copy(0, 30, kWidth, kHeight);
    for (int x = 0; x < kWidth; ++x) before.setPixel(x, kHeight - 1, qRgb(255, 255, 255));
    ScrollContentStream stream;
    QVERIFY(stream.add({before, after, 30}).isEmpty());
    QCOMPARE(stream.finish().image.height(), kHeight + 29);
    const auto extended = stream.finish({}, QRect(10, 0, 100, 1));
    QVERIFY(extended.ok());
    QCOMPARE(extended.endpointRows, QRect(10, kHeight - 1, 100, 1));
    QCOMPARE(extended.image.height(), kHeight + 30);
    QCOMPARE(extended.image.pixel(10, kHeight + 29), after.pixel(10, kHeight - 1));
    QCOMPARE(extended.image.pixel(9, kHeight + 29), QRgb(0));
    QVERIFY(!stream.finish({}, QRect(0, 0, 60, 1)).ok());
    QVERIFY(!stream.finish({}, QRect(-1, 0, 100, 1)).ok());
}

void tst_ScrollContentAssembler::mandatorySpanCanUseAnotherRectangle()
{
    const auto doc = document();
    ScrollContentStream stream;
    auto before = doc.copy(0, 0, kWidth, kHeight);
    auto after = doc.copy(0, 30, kWidth, kHeight);
    // The area winner omits x=19, but a shorter full-width match exists.
    after.setPixel(19, 48, qRgb(255, 255, 255));
    QCOMPARE(stream.add({before, after, 30}), QString());
    QVERIFY(stream.mayCoverColumns(0, kWidth - 1));
    QVERIFY(!stream.mayCoverColumns(-1, kWidth - 1));
    QVERIFY(!stream.mayCoverColumns(0, kWidth));
    auto last = doc.copy(0, 60, kWidth, kHeight);
    for (int y = 0; y < kHeight; ++y) last.setPixel(19, y, qRgb(255, 255, 255));
    QCOMPARE(stream.add({after, last, 30}), QString());
    QVERIFY(!stream.mayCoverColumns(1, kWidth - 2));
    QVERIFY(stream.mayCoverColumns(20, kWidth - 1));
}

void tst_ScrollContentAssembler::raisedSeamRequiresExactEndpoints()
{
    const auto doc = document();
    const auto run = [&](int changedIndex) {
        ScrollContentStream stream;
        auto before = doc.copy(0, 0, kWidth, kHeight);
        for (int i = 1; i <= 10; ++i) {
            auto after = doc.copy(0, i * 30, kWidth, kHeight);
            if (i == changedIndex) after.setPixel(19, 140, qRgb(255, 255, 255));
            const auto error = stream.add({before, after, 30});
            if (!error.isEmpty()) return ScrollContentResult{error, {}, {}};
            before = after;
        }
        return stream.finish();
    };
    // A transient edge change well outside the two endpoint views can
    // be avoided by moving the seam up. Check every pixel including the tail.
    const auto result = run(4);
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.contentRect, QRect(0, 0, kWidth, 140));
    QCOMPARE(result.image, doc.copy(0, 0, kWidth, kHeight + 300));
    const auto nearEnd = run(9);
    QCOMPARE(nearEnd.error, QStringLiteral("endpoint_overlap_changed"));
    QVERIFY(nearEnd.image.isNull());
    QVERIFY(!run(1).ok());
}

void tst_ScrollContentAssembler::rejectsDroppedRepeatingIcons()
{
    auto doc = document();
    // The left strip has no unique rows. A narrow obstruction separates
    // these scrolling icons from the rest of the list.
    constexpr int strip = 32;
    for (int y = 0; y < doc.height(); ++y) {
        for (int x = 0; x < strip; ++x) doc.setPixel(x, y, doc.pixel(60, y % 20));
    }
    const auto frame = [&](int offset) {
        auto image = doc.copy(0, offset, kWidth, kHeight);
        for (int y = 0; y < kHeight; ++y) image.setPixel(strip, y, doc.pixel(70, y));
        return image;
    };
    const auto result = assembleScrollContent({{frame(0), frame(30), 30}, {frame(30), frame(60), 30}});
    QCOMPARE(result.error, QStringLiteral("moving_content_outside_crop"));
    QVERIFY(result.image.isNull());
    const auto periodic = assembleScrollContent({{frame(0), frame(40), 40},
                                                 {frame(40), frame(80), 40},
                                                 {frame(80), frame(90), 10}});
    QCOMPARE(periodic.error, QStringLiteral("moving_content_outside_crop"));
    QVERIFY(periodic.image.isNull());
}

void tst_ScrollContentAssembler::rejectsInvalidOrBlankInput()
{
    const auto checkFailure = [](const ScrollContentResult& result, const char* reason) {
        QCOMPARE(result.error, QLatin1String(reason));
        QVERIFY(!result.ok());
        QVERIFY(result.image.isNull());
    };
    checkFailure(assembleScrollContent({}), "invalid_input");
    const auto frame = viewport(document(), 0);
    for (int shift : {-30, 0}) {
        checkFailure(assembleScrollContent({{frame, frame, shift}}), "non_positive_shift");
    }
    for (int shift : {kHeight / 2, kHeight}) {
        checkFailure(assembleScrollContent({{frame, frame, shift}}), "shift_too_large");
    }
    checkFailure(assembleScrollContent({{frame, frame.copy(0, 0, 20, 20), 30}}), "invalid_geometry");
    QImage blank(kWidth, kHeight, QImage::Format_ARGB32);
    blank.fill(Qt::white);
    checkFailure(assembleScrollContent({{blank, blank, 30}}), "insufficient_content_evidence");
}

void tst_ScrollContentAssembler::rejectsRepeatingContentWithoutUniqueEvidence()
{
    // Content repeats every 10 rows and really scrolled by 5. A supplied shift
    // of 15 also overlaps pixel-exactly, so only the unique-row evidence check
    // can refuse to append 10 rows per pair that were never revealed.
    constexpr int kPeriod = 10;
    const auto doc = document();
    const auto periodic = [&](int offset) {
        QImage image(kWidth, kHeight, QImage::Format_ARGB32);
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const int row = y < kHeader ? 600 + y : (y - kHeader + offset) % kPeriod;
                image.setPixel(x, y, doc.pixel(x, row));
            }
        }
        return image;
    };
    for (int shift : {15, 5}) {
        const auto result = assembleScrollContent({{periodic(0), periodic(5), shift}});
        QCOMPARE(result.error, QStringLiteral("insufficient_content_evidence"));
        QVERIFY(result.image.isNull());
    }
}

void tst_ScrollContentAssembler::rejectsMinorityContent()
{
    const auto doc = document();
    auto before = viewport(doc, 100);
    auto after = viewport(doc, 130);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = kWidth / 3; x < kWidth; ++x) after.setPixel(x, y, before.pixel(x, y));
    }
    const auto result = assembleScrollContent({{before, after, 30}});
    QCOMPARE(result.error, QStringLiteral("no_common_content_region"));
    QVERIFY(result.image.isNull());
}

void tst_ScrollContentAssembler::respectsPixelBudget()
{
    const auto doc = document();
    const QVector<ScrollContentPair> pairs{{viewport(doc, 0), viewport(doc, 30), 30},
                                         {viewport(doc, 30), viewport(doc, 60), 30},
                                         {viewport(doc, 60), viewport(doc, 90), 30}};
    constexpr qint64 exactBudget = kWidth * (kHeight + 90);
    const auto exact = assembleScrollContent(pairs, exactBudget);
    QVERIFY2(exact.ok(), qPrintable(exact.error));
    QCOMPARE(exact.image.size(), QSize(kWidth, kHeight + 90));
    for (qint64 budget : {qint64(1), qint64(kWidth * kHeight), exactBudget - 1}) {
        const auto rejected = assembleScrollContent(pairs, budget);
        QCOMPARE(rejected.error, QStringLiteral("pixel_budget_exceeded"));
        QVERIFY(rejected.image.isNull());
    }
}

void tst_ScrollContentAssembler::repeatedLongPage()
{
    if (!qEnvironmentVariableIsSet("SNAPTRAY_SCROLL_STRESS"))
        QSKIP("Opt in to repeated 256 MiB exports with SNAPTRAY_SCROLL_STRESS");

    constexpr int width = 1024;
    constexpr int height = 1024;
    constexpr int steps = 128;
    constexpr int cycles = 3;
    constexpr int shift = (kDefaultMaxScrollContentPixels / width - height) / steps;
    static_assert(qint64(width) * (height + steps * shift) == kDefaultMaxScrollContentPixels);
    const auto sample = [](int cycle, const char* phase) {
#ifdef Q_OS_WIN
        PROCESS_MEMORY_COUNTERS_EX usage{};
        QVERIFY(K32GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&usage), sizeof(usage)));
        qInfo() << "SCROLL_MEMORY" << cycle << phase << usage.WorkingSetSize
                << usage.PeakWorkingSetSize << usage.PrivateUsage;
#else
        Q_UNUSED(cycle);
        Q_UNUSED(phase);
#endif
    };
    const auto color = [](int y) { return qRgb(y & 255, (y >> 8) & 255, 127); };
    const auto frame = [&](int offset) {
        QImage image(width, height, QImage::Format_ARGB32);
        for (int y = 0; y < height; ++y)
            std::fill_n(reinterpret_cast<QRgb*>(image.scanLine(y)), width, color(offset + y));
        return image;
    };
    for (int cycle = 1; cycle <= cycles; ++cycle) {
        sample(cycle, "before");
        {
            ScrollContentStream stream;
            auto previous = frame(0);
            for (int step = 1; step <= steps; ++step) {
                auto next = frame(step * shift);
                QCOMPARE(stream.add({previous, next, shift}), QString());
                previous = next;
            }
            QCOMPARE(stream.count(), steps);
            QVERIFY(stream.retainedBytes() <= kDefaultMaxScrollContentPixels * sizeof(QRgb));
            sample(cycle, "retained");
            const auto result = stream.finish();
            QVERIFY2(result.ok(), qPrintable(result.error));
            QCOMPARE(result.image.size(), QSize(width, height + steps * shift));
            sample(cycle, "export");
            for (int y = 0; y < result.image.height(); ++y) {
                const auto* row = reinterpret_cast<const QRgb*>(result.image.constScanLine(y));
                QVERIFY(std::all_of(row, row + width, [&](QRgb pixel) { return pixel == color(y); }));
            }
            QCOMPARE(stream.add({previous, frame(steps * shift + 1), 1}), QString());
            QCOMPARE(stream.finish().error, QStringLiteral("pixel_budget_exceeded"));
        }
        sample(cycle, "released");
    }
}

void tst_ScrollContentAssembler::geometryVariants_data()
{
    QTest::addColumn<int>("left");
    QTest::addColumn<int>("footer");
    QTest::addColumn<int>("format");
    QTest::newRow("short-final-scroll") << 0 << 0 << int(QImage::Format_ARGB32);
    QTest::newRow("left-sidebar") << kWidth - kContentWidth << 0 << int(QImage::Format_ARGB32);
    QTest::newRow("sticky-footer") << 0 << 20 << int(QImage::Format_ARGB32);
    QTest::newRow("left-footer-rgb888") << kWidth - kContentWidth << 20 << int(QImage::Format_RGB888);
}

void tst_ScrollContentAssembler::geometryVariants()
{
    QFETCH(int, left);
    QFETCH(int, footer);
    QFETCH(int, format);
    const auto doc = document();
    QVector<ScrollContentPair> pairs;
    int offset = 0;
    for (int shift : {80, 80, 10}) {
        pairs.append({viewport(doc, offset, left, footer).convertToFormat(QImage::Format(format)),
                      viewport(doc, offset + shift, left, footer).convertToFormat(QImage::Format(format)), shift});
        offset += shift;
    }
    const auto result = assembleScrollContent(pairs);
    QVERIFY2(result.ok(), qPrintable(result.error));
    const QRect expected(left, kHeader, kContentWidth, kHeight - kHeader - footer);
    QCOMPARE(result.contentRect, expected);
    QCOMPARE(result.image.size(), QSize(kWidth, kHeight - footer + offset));
    QCOMPARE(result.image.copy(left, kHeader, kContentWidth, expected.height() + offset),
             doc.copy(left, 0, kContentWidth, expected.height() + offset));
    QCOMPARE(result.image.copy(0, 0, kWidth, kHeight - footer),
             pairs.first().before.copy(0, 0, kWidth, kHeight - footer).convertToFormat(QImage::Format_ARGB32));
    for (int y = kHeight - footer; y < result.image.height(); ++y) {
        for (int x = 0; x < kWidth; ++x) {
            if (x < left || x >= left + kContentWidth) QCOMPARE(result.image.pixel(x, y), QRgb(0));
        }
    }
}

void tst_ScrollContentAssembler::rejectsOffByOneShift()
{
    const auto doc = document();
    const auto result = assembleScrollContent({{viewport(doc, 0), viewport(doc, 31), 30}});
    QCOMPARE(result.error, QStringLiteral("no_common_content_region"));
    QVERIFY(result.image.isNull());
}

void tst_ScrollContentAssembler::defaultResultIsNotSuccess()
{
    QVERIFY(!ScrollContentResult{}.ok());
}

void tst_ScrollContentAssembler::incrementalBoundedReplay()
{
    // Many more uncompressed pairs than fit in the retained-frame budget.
    auto doc = document();
    for (int y = 0; y < doc.height(); ++y) {
        for (int x = 1; x < kWidth; ++x) doc.setPixel(x, y, doc.pixel(0, y));
    }
    constexpr qint64 budget = 8 * kWidth * kHeight;
    ScrollContentStream stream(budget);
    QVector<ScrollContentPair> pairs;
    for (int offset = 0; offset < 600; offset += 30) {
        pairs.append({doc.copy(0, offset, kWidth, kHeight), doc.copy(0, offset + 30, kWidth, kHeight), 30});
        QCOMPARE(stream.add(pairs.last()), QString());
        QVERIFY(stream.retainedBytes() <= 4 * budget);
    }
    QCOMPARE(stream.count(), 20);
    const auto result = stream.finish();
    QVERIFY2(result.ok(), qPrintable(result.error));
    QCOMPARE(result.image, assembleScrollContent(pairs).image);
    QCOMPARE(result.image, doc.copy(0, 0, kWidth, kHeight + 600));
    int reads = 0;
    const auto cancelled = stream.finish([&] { return ++reads == 3; });
    QCOMPARE(cancelled.error, QStringLiteral("interrupted"));
    QVERIFY(cancelled.image.isNull());

    ScrollContentStream limited(2 * kWidth * kHeight);
    QCOMPARE(limited.add(pairs.first()), QStringLiteral("capture_budget_exceeded"));
    QVERIFY(!limited.finish().ok());
    ScrollContentStream broken;
    QCOMPARE(broken.add(pairs.first()), QString());
    QCOMPARE(broken.add(pairs.last()), QStringLiteral("no_common_content_region"));
    QVERIFY(!broken.finish().ok());
}

void tst_ScrollContentAssembler::preservesAndChecksColorSpace()
{
    auto doc = document();
    doc.setColorSpace(QColorSpace::DisplayP3);
    auto first = doc.copy(0, 0, kWidth, kHeight);
    auto next = doc.copy(0, 30, kWidth, kHeight);
    const ScrollContentPair pair{first, next, 30};
    ScrollContentStream stream;
    QCOMPARE(stream.add(pair), QString());
    const auto expected = doc.copy(0, 0, kWidth, kHeight + 30);
    QCOMPARE(stream.finish().image, expected);
    QCOMPARE(assembleScrollContent({pair}).image, expected);
    next.setColorSpace(QColorSpace::SRgb);
    QCOMPARE(stream.add({next, next, 30}), QStringLiteral("color_space_changed"));
    QVERIFY(!stream.finish().ok());
    QCOMPARE(assembleScrollContent({{first, next, 30}}).error, QStringLiteral("color_space_changed"));
}

QTEST_GUILESS_MAIN(tst_ScrollContentAssembler)
#include "tst_ScrollContentAssembler.moc"
