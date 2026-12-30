#include "RegionalReplay.h"
#include "scrollcapture/ScrollContentAssembler.h"
#include "scrollcapture/FrameRowHashes.h"
#include "scrollcapture/RowHashShiftEstimator.h"

#include <QImage>
#include <QtTest>

#include <algorithm>
#include <cstring>
#include <limits>

using namespace snaptray::scrollcapture;

namespace {

constexpr int kWidth = 64;
constexpr int kViewportHeight = 200;
constexpr int kDocumentHeight = 1200;

QRgb rowColor(int row, int salt)
{
    const quint32 seed = static_cast<quint32>(row) * 2654435761U + static_cast<quint32>(salt) * 40503U;
    return qRgb(seed & 0xFF, (seed >> 8) & 0xFF, (seed >> 16) & 0xFF);
}

// A document whose every row has its own colour plus a column marker, so each
// row is unique.
QImage makeDocument(int height = kDocumentHeight, int salt = 1, int width = kWidth)
{
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            line[x] = x == (y % width) ? qRgb(0, 0, 0) : rowColor(y, salt);
        }
    }
    return image;
}

QImage viewportAt(const QImage& document, int offset, int height = kViewportHeight)
{
    return document.copy(0, offset, document.width(), height);
}

void paintRows(QImage& image, int top, int rows, const QImage& source, int sourceTop)
{
    for (int y = 0; y < rows; ++y) {
        std::memcpy(image.scanLine(top + y), source.constScanLine(sourceTop + y),
                    static_cast<size_t>(image.bytesPerLine()));
    }
}

} // namespace

class tst_RowHashShiftEstimator : public QObject
{
    Q_OBJECT

private slots:
    void rowHashesIgnoreScanlinePadding();
    void rowHashesConvertNon32BitFormats();
    void fixedViewportBorderDoesNotInvalidateInteriorShift();
    void rowHashInsetRejectsEmptyInterior();
    void findsScrollTowardBottom();
    void findsScrollTowardTop();
    void identicalFramesAreNoMotion();
    void expectedShiftLimitsSearch();
    void expectedShiftOutsideWindowIsNotFound();
    void stickyHeaderDoesNotPinShiftToZero();
    void blankContentLacksDetail();
    void repeatingContentLacksDetail();
    void twoPanesMovingDifferentlyAreAmbiguous();
    void unrelatedFramesAreNotFound();
    void mismatchedHeightsAreInvalid();
    void bandConsensus_data();
    void bandConsensus();
    void bandsDoNotPromoteBlankOrMinorityEvidence();
    void blankMarginsBesideMajorityAreUniform();
    void bandsReportInsufficientDetailForSparseContent();
    void unresolvedBandRejectsAlignment();
    void bandsHonorHorizontalInset();
    void regionalComparison_data();
    void regionalComparison();
    void informativeRows_data();
    void informativeRows();
    void regionalSeam_data();
    void regionalSeam();
    void stationaryOverlay_data();
    void stationaryOverlay();
    void stationaryOverlayRejectsUnrelatedChanges();
    void duplicateVotesOutsideOverlayStep();
    void coveredEdgeRecovery_data();
    void coveredEdgeRecovery();
    void articleColumn_data();
    void articleColumn();
    void prefixBeforeReflow();
    void regionalReplay();
};

void tst_RowHashShiftEstimator::rowHashesIgnoreScanlinePadding()
{
    // 3-pixel RGB888 rows are padded to 12 bytes; conversion drops padding,
    // and two images with the same pixels must hash the same.
    QImage first(3, 2, QImage::Format_RGB888);
    first.fill(Qt::red);
    QImage second = first.copy();
    QCOMPARE(computeRowHashes(first), computeRowHashes(second));
    QCOMPARE(computeRowHashes(first).size(), 2);
}

void tst_RowHashShiftEstimator::rowHashesConvertNon32BitFormats()
{
    const QImage rgb32 = makeDocument(40);
    const QImage rgb888 = rgb32.convertToFormat(QImage::Format_RGB888);
    QCOMPARE(computeRowHashes(rgb888), computeRowHashes(rgb32));
    QVERIFY(computeRowHashes(QImage()).isEmpty());
}

void tst_RowHashShiftEstimator::fixedViewportBorderDoesNotInvalidateInteriorShift()
{
    const QImage document = makeDocument();
    QImage before = viewportAt(document, 100);
    QImage after = viewportAt(document, 137);
    constexpr int borderWidth = 2;
    // A fixed vertical window-frame gradient remains at viewport coordinates.
    // Full-row hashes cannot match it at a nonzero displacement, even though
    // every interior pixel scrolled exactly as expected.
    for (int y = 0; y < before.height(); ++y) {
        for (int x = 0; x < borderWidth; ++x) {
            const QRgb border = rowColor(y, 7);
            before.setPixel(x, y, border);
            after.setPixel(x, y, border);
            before.setPixel(before.width() - 1 - x, y, border);
            after.setPixel(after.width() - 1 - x, y, border);
        }
    }
    QCOMPARE(estimateVerticalShift(computeRowHashes(before), computeRowHashes(after)).status,
             ShiftEstimate::Status::NotFound);
    ShiftEstimatorOptions options;
    options.expectedShift = 37;
    options.searchRadius = 8;
    const auto result = estimateVerticalShift(computeRowHashes(before, borderWidth),
                                              computeRowHashes(after, borderWidth), options);
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, 37);
    QCOMPARE(result.matchedRows, result.overlapRows);
    QCOMPARE(computeRowHashes(before, borderWidth),
             computeRowHashes(before.copy(borderWidth, 0, before.width() - 2 * borderWidth, before.height())));

    // Border exclusion must not turn detail-free interiors into usable motion.
    QImage blank = before;
    blank.fill(Qt::white);
    QImage changed = blank;
    changed.fill(Qt::black);
    QCOMPARE(estimateVerticalShift(computeRowHashes(blank, borderWidth),
                                  computeRowHashes(changed, borderWidth)).status,
             ShiftEstimate::Status::InsufficientDetail);
}

void tst_RowHashShiftEstimator::rowHashInsetRejectsEmptyInterior()
{
    const QImage frame = makeDocument();
    QVERIFY(computeRowHashes(frame, -1).isEmpty());
    QVERIFY(computeRowHashes(frame, frame.width() / 2).isEmpty());
    QVERIFY(computeRowHashes(frame, std::numeric_limits<int>::max()).isEmpty());
    QVERIFY(computeRowHashes(QImage(), 2).isEmpty());
}

void tst_RowHashShiftEstimator::findsScrollTowardBottom()
{
    const QImage document = makeDocument();
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(document, 100)),
                                              computeRowHashes(viewportAt(document, 137)));
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, 37);
    QCOMPARE(result.matchedRows, result.overlapRows);
    QCOMPARE(result.overlapRows, kViewportHeight - 37);
    // Unique rows agree on one shift only, and the whole range was searched.
    QVERIFY(!result.runnerUpShift.has_value());
    QCOMPARE(result.searchLow, -(kViewportHeight - 16));
    QCOMPARE(result.searchHigh, kViewportHeight - 16);
}

void tst_RowHashShiftEstimator::findsScrollTowardTop()
{
    const QImage document = makeDocument();
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(document, 300)),
                                              computeRowHashes(viewportAt(document, 280)));
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, -20);
}

void tst_RowHashShiftEstimator::identicalFramesAreNoMotion()
{
    const auto hashes = computeRowHashes(viewportAt(makeDocument(), 50));
    const auto result = estimateVerticalShift(hashes, hashes);
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, 0);
    QCOMPARE(result.staticRows, kViewportHeight);
}

void tst_RowHashShiftEstimator::expectedShiftLimitsSearch()
{
    const QImage document = makeDocument();
    ShiftEstimatorOptions options;
    options.expectedShift = 40;
    options.searchRadius = 8;
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(document, 0)),
                                              computeRowHashes(viewportAt(document, 37)), options);
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, 37);
    QCOMPARE(result.searchLow, 32);
    QCOMPARE(result.searchHigh, 48);
}

void tst_RowHashShiftEstimator::expectedShiftOutsideWindowIsNotFound()
{
    const QImage document = makeDocument();
    ShiftEstimatorOptions options;
    options.expectedShift = 100;
    options.searchRadius = 8;
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(document, 0)),
                                              computeRowHashes(viewportAt(document, 37)), options);
    QCOMPARE(result.status, ShiftEstimate::Status::NotFound);
    QCOMPARE(result.searchLow, 92);
    QCOMPARE(result.searchHigh, 108);
    QCOMPARE(result.distinctMatches, 0);
}

void tst_RowHashShiftEstimator::stickyHeaderDoesNotPinShiftToZero()
{
    // A 120-row sticky header stays put while 80 rows below it scroll by 30.
    // The header outvotes nothing because static rows do not vote.
    constexpr int kHeaderRows = 120;
    const QImage header = makeDocument(kHeaderRows, 7);
    const QImage document = makeDocument();
    QImage before(kWidth, kViewportHeight, QImage::Format_RGB32);
    QImage after(kWidth, kViewportHeight, QImage::Format_RGB32);
    paintRows(before, 0, kHeaderRows, header, 0);
    paintRows(after, 0, kHeaderRows, header, 0);
    paintRows(before, kHeaderRows, kViewportHeight - kHeaderRows, document, 400);
    paintRows(after, kHeaderRows, kViewportHeight - kHeaderRows, document, 430);

    const auto result = estimateVerticalShift(computeRowHashes(before), computeRowHashes(after));
    QCOMPARE(result.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.shift, 30);
    QCOMPARE(result.staticRows, kHeaderRows);
}

void tst_RowHashShiftEstimator::blankContentLacksDetail()
{
    QImage blank(kWidth, kViewportHeight, QImage::Format_RGB32);
    blank.fill(Qt::white);
    QImage withLine = blank.copy();
    withLine.setPixel(3, 10, qRgb(0, 0, 0));
    const auto result = estimateVerticalShift(computeRowHashes(blank), computeRowHashes(withLine));
    QCOMPARE(result.status, ShiftEstimate::Status::InsufficientDetail);
}

void tst_RowHashShiftEstimator::repeatingContentLacksDetail()
{
    // Stripes with a 10-row period match at every multiple of 10.
    QImage stripes(kWidth, kViewportHeight + 10, QImage::Format_RGB32);
    for (int y = 0; y < stripes.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(stripes.scanLine(y));
        std::fill(line, line + kWidth, rowColor(y % 10, 3));
    }
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(stripes, 0)),
                                              computeRowHashes(viewportAt(stripes, 3)));
    QCOMPARE(result.status, ShiftEstimate::Status::InsufficientDetail);
}

void tst_RowHashShiftEstimator::twoPanesMovingDifferentlyAreAmbiguous()
{
    // The top half scrolled down by 10 while the bottom half scrolled up by
    // 40, so both shifts get the same number of votes.
    const QImage document = makeDocument();
    constexpr int kHalf = kViewportHeight / 2;
    const QImage before = viewportAt(document, 300);
    QImage after(kWidth, kViewportHeight, QImage::Format_RGB32);
    paintRows(after, 0, kHalf, document, 300 + 10);
    paintRows(after, kHalf, kHalf, document, 300 + kHalf - 40);

    ShiftEstimatorOptions options;
    options.minMatchRatio = 0.3;
    const auto result = estimateVerticalShift(computeRowHashes(before), computeRowHashes(after), options);
    QCOMPARE(result.status, ShiftEstimate::Status::Ambiguous);
    QVERIFY(result.candidates.contains(10));
    QVERIFY(result.candidates.contains(-40));
    // The runner-up is the other pane, with as many votes as the winner.
    QVERIFY(result.runnerUpShift.has_value());
    QCOMPARE(QSet<int>({result.shift, *result.runnerUpShift}), QSet<int>({10, -40}));
    QCOMPARE(result.runnerUpVotes, result.distinctMatches);
    const auto insetResult = estimateVerticalShift(computeRowHashes(before, 2),
                                                   computeRowHashes(after, 2), options);
    QCOMPARE(insetResult.status, ShiftEstimate::Status::Ambiguous);
    QVERIFY(insetResult.candidates.contains(10));
    QVERIFY(insetResult.candidates.contains(-40));
}

void tst_RowHashShiftEstimator::unrelatedFramesAreNotFound()
{
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(makeDocument(kDocumentHeight, 1), 0)),
                                              computeRowHashes(viewportAt(makeDocument(kDocumentHeight, 2), 0)));
    QCOMPARE(result.status, ShiftEstimate::Status::NotFound);
}

void tst_RowHashShiftEstimator::mismatchedHeightsAreInvalid()
{
    const QImage document = makeDocument();
    const auto result = estimateVerticalShift(computeRowHashes(viewportAt(document, 0, 100)),
                                              computeRowHashes(viewportAt(document, 0, 120)));
    QCOMPARE(result.status, ShiftEstimate::Status::InvalidInput);
    QCOMPARE(estimateVerticalShift({}, {}).status, ShiftEstimate::Status::InvalidInput);
}

void tst_RowHashShiftEstimator::bandConsensus_data()
{
    QTest::addColumn<int>("mainBands");
    QTest::addColumn<int>("sidebarShift");
    QTest::addColumn<int>("expectedStatus");
    QTest::newRow("uniform") << 8 << 37 << int(ShiftEstimate::Status::Found);
    QTest::newRow("sticky-sidebar") << 6 << 0 << int(ShiftEstimate::Status::Found);
    QTest::newRow("different-sidebar") << 5 << 29 << int(ShiftEstimate::Status::Found);
    QTest::newRow("sidebar-reaching-sticky-limit") << 5 << 12 << int(ShiftEstimate::Status::Found);
    QTest::newRow("equal-panes") << 4 << 29 << int(ShiftEstimate::Status::Ambiguous);
}

void tst_RowHashShiftEstimator::bandConsensus()
{
    QFETCH(int, mainBands);
    QFETCH(int, sidebarShift);
    QFETCH(int, expectedStatus);
    const auto document = makeDocument();
    const auto before = viewportAt(document, 100);
    auto after = viewportAt(document, 137);
    for (int y = 0; y < after.height(); ++y) {
        for (int x = mainBands * kWidth / 8; x < kWidth; ++x) {
            after.setPixel(x, y, document.pixel(x, 100 + sidebarShift + y));
        }
    }
    const auto result = estimateVerticalShiftByBands(before, after);
    QCOMPARE(int(result.estimate.status), expectedStatus);
    QCOMPARE(result.nonUniformMotion, mainBands != 8);
    QCOMPARE(result.alignmentEstimate.status, mainBands == 8
        ? ShiftEstimate::Status::Found : (mainBands >= 5
            ? ShiftEstimate::Status::NonUniformMotion : ShiftEstimate::Status::Ambiguous));
    // A narrow prior must not hide a sidebar's independently measured motion.
    ShiftEstimatorOptions narrowPrior;
    narrowPrior.expectedShift = 37;
    narrowPrior.searchRadius = 1;
    const auto narrow = estimateVerticalShiftByBands(before, after, narrowPrior);
    if (mainBands >= 5 && mainBands < 8) {
        QCOMPARE(narrow.alignmentEstimate.status, ShiftEstimate::Status::NonUniformMotion);
        QVERIFY(!narrow.conflictingBands.isEmpty());
        QCOMPARE(narrow.observedBands.size(), 8);
        for (int index : narrow.conflictingBands) {
            QCOMPARE(narrow.observedBands[index].status, ShiftEstimate::Status::Found);
            QCOMPARE(narrow.observedBands[index].shift, sidebarShift);
        }
        QCOMPARE(QString::fromLatin1(shiftEstimateStatusName(narrow.alignmentEstimate.status)),
                 QStringLiteral("non_uniform_motion"));
    }
    if (result.estimate.status == ShiftEstimate::Status::Found) {
        QCOMPARE(result.estimate.shift, 37);
        QCOMPARE(result.supportingBands, mainBands);
    }
    ShiftEstimatorOptions wrongPrior;
    wrongPrior.expectedShift = 100;
    wrongPrior.searchRadius = 8;
    QVERIFY(estimateVerticalShiftByBands(before, after, wrongPrior).estimate.status != ShiftEstimate::Status::Found);
    QCOMPARE(estimateVerticalShiftByBands({}, after).estimate.status, ShiftEstimate::Status::InvalidInput);
    QCOMPARE(estimateVerticalShiftByBands(before, after, {}, kWidth / 2).estimate.status,
             ShiftEstimate::Status::InvalidInput);
}

void tst_RowHashShiftEstimator::bandsDoNotPromoteBlankOrMinorityEvidence()
{
    const auto document = makeDocument();
    auto before = viewportAt(document, 100);
    auto after = viewportAt(document, 137);
    // Only three textured bands move; five blank bands cannot claim zero or
    // lower the majority threshold to three out of three informative bands.
    for (int y = 0; y < before.height(); ++y) {
        for (int x = 3 * kWidth / 8; x < kWidth; ++x) {
            before.setPixel(x, y, qRgb(255, 255, 255));
            after.setPixel(x, y, qRgb(255, 255, 255));
        }
    }
    const auto minority = estimateVerticalShiftByBands(before, after);
    // Blank margins are not a second displacement: one region moved, without
    // a majority. That is neither ambiguous nor non-uniform motion.
    QCOMPARE(minority.estimate.status, ShiftEstimate::Status::NotFound);
    QCOMPARE(minority.alignmentEstimate.status, ShiftEstimate::Status::NotFound);
    QVERIFY(minority.estimate.candidates.isEmpty());
    QVERIFY(!minority.nonUniformMotion);
    const auto content = estimateContentShift(minority);
    QCOMPARE(content.status, ShiftEstimate::Status::Found);
    QCOMPARE(content.shift, 37);
    auto conflicting = minority;
    conflicting.observedBands[4] = content;
    conflicting.observedBands[4].shift = 21;
    QCOMPARE(estimateContentShift(conflicting).shift, 37);
    conflicting.observedBands[0].shift = 21;
    QCOMPARE(estimateContentShift(conflicting).status, ShiftEstimate::Status::NotFound);
    const auto unchanged = estimateVerticalShiftByBands(before, before);
    QCOMPARE(unchanged.estimate.status, ShiftEstimate::Status::Found);
    QCOMPARE(unchanged.estimate.shift, 0);
    const auto unrelated = estimateVerticalShiftByBands(viewportAt(document, 100),
                                                       viewportAt(makeDocument(kDocumentHeight, 7), 100));
    QVERIFY(unrelated.estimate.status != ShiftEstimate::Status::Found);
}

void tst_RowHashShiftEstimator::blankMarginsBesideMajorityAreUniform()
{
    const auto document = makeDocument();
    auto before = viewportAt(document, 100);
    auto after = viewportAt(document, 137);
    // Six textured bands move together; two blank margin bands are unchanged.
    for (int y = 0; y < before.height(); ++y) {
        for (int x = 6 * kWidth / 8; x < kWidth; ++x) {
            before.setPixel(x, y, qRgb(255, 255, 255));
            after.setPixel(x, y, qRgb(255, 255, 255));
        }
    }
    const auto result = estimateVerticalShiftByBands(before, after);
    QCOMPARE(result.estimate.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.estimate.shift, 37);
    QCOMPARE(result.supportingBands, 6);
    QCOMPARE(result.alignmentEstimate.status, ShiftEstimate::Status::Found);
    QVERIFY(result.conflictingBands.isEmpty());
    QVERIFY(result.unresolvedBands.isEmpty());
    QVERIFY(!result.nonUniformMotion);
}

void tst_RowHashShiftEstimator::bandsReportInsufficientDetailForSparseContent()
{
    // A blank page with three moving rules: every band sees motion but has too
    // few unique rows to measure it. That is missing detail, not a mismatch.
    QImage before(kWidth, kViewportHeight, QImage::Format_RGB32);
    before.fill(Qt::white);
    QImage after = before;
    for (int rule = 0; rule < 3; ++rule) {
        for (int x = 0; x < kWidth; ++x) {
            before.setPixel(x, 100 + rule * 10, rowColor(rule, 3));
            after.setPixel(x, 63 + rule * 10, rowColor(rule, 3));
        }
    }
    const auto result = estimateVerticalShiftByBands(before, after);
    QCOMPARE(result.estimate.status, ShiftEstimate::Status::InsufficientDetail);
    QCOMPARE(result.alignmentEstimate.status, ShiftEstimate::Status::InsufficientDetail);
    QVERIFY(!result.nonUniformMotion);
}

void tst_RowHashShiftEstimator::unresolvedBandRejectsAlignment()
{
    const auto document = makeDocument();
    const auto before = viewportAt(document, 100);
    auto after = viewportAt(document, 137);
    const auto other = makeDocument(kDocumentHeight, 7);
    for (int y = 0; y < kViewportHeight; ++y) {
        for (int x = 7 * kWidth / 8; x < kWidth; ++x) after.setPixel(x, y, other.pixel(x, y));
    }
    const auto result = estimateVerticalShiftByBands(before, after);
    QCOMPARE(result.estimate.status, ShiftEstimate::Status::Found);
    QCOMPARE(result.estimate.shift, 37);
    QCOMPARE(result.alignmentEstimate.status, ShiftEstimate::Status::NotFound);
    QCOMPARE(result.unresolvedBands, QVector<int>{7});
    QVERIFY(result.conflictingBands.isEmpty());
    QVERIFY(!result.nonUniformMotion);
}

void tst_RowHashShiftEstimator::bandsHonorHorizontalInset()
{
    const auto document = makeDocument();
    auto before = viewportAt(document, 100);
    auto after = viewportAt(document, 137);
    constexpr int inset = 2;
    for (int y = 0; y < kViewportHeight; ++y) {
        for (int x : {0, 1, kWidth - 2, kWidth - 1}) {
            before.setPixel(x, y, rowColor(y, 7));
            after.setPixel(x, y, rowColor(y, 7));
        }
    }
    QCOMPARE(estimateVerticalShiftByBands(before, after).alignmentEstimate.status, ShiftEstimate::Status::NotFound);
    const auto result = estimateVerticalShiftByBands(before, after, {}, inset);
    QCOMPARE(result.estimate.shift, 37);
    QCOMPARE(result.supportingBands, 8);
    QCOMPARE(result.alignmentEstimate.status, ShiftEstimate::Status::Found);
    QVERIFY(result.unresolvedBands.isEmpty());
}

namespace {

using Motion = regional::RegionalMotion;
using Decision = Motion::Status;

constexpr int kShift = 60;
constexpr int kIntermediate = 23; // Deliberately asymmetric for upward replay.

template<typename Function>
auto measureMatcher(const char* name, Function run)
{
    auto result = run();
    if (!qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_TIMING")) return result;
    constexpr int kSamples = 15;
    QVector<qint64> samples;
    for (int i = 0; i < kSamples; ++i) {
        QElapsedTimer timer;
        timer.start();
        result = run();
        samples.append(timer.nsecsElapsed());
    }
    std::sort(samples.begin(), samples.end());
    qInfo() << name << "median ns" << samples[kSamples / 2];
    return result;
}

struct Comparison {
    ShiftEstimate full;
    BandShiftEstimate bands;
    Motion regional;
};

Comparison compareMotion(const QImage& before, const QImage& after, std::optional<int> position = {})
{
    // Match the strict row estimator in WindowScrollCapture::append. The
    // controller's crop, overlay repair, retries and assembly are separate.
    auto full = measureMatcher("rows", [&] {
        ShiftEstimatorOptions options;
        options.minMatchRatio = 1.0;
        return estimateVerticalShift(computeRowHashes(before), computeRowHashes(after), options);
    });
    auto bands = measureMatcher("bands", [&] { return estimateVerticalShiftByBands(before, after); });
    auto regional = measureMatcher("grid", [&] {
        return regional::estimateRegionalMotion(before, after, position);
    });
    const auto describe = [](const ShiftEstimate& estimate) {
        return estimate.status == ShiftEstimate::Status::Found
            ? QString::number(estimate.shift) : QString::fromLatin1(shiftEstimateStatusName(estimate.status));
    };
    const auto decision = [](Decision status) {
        switch (status) {
        case Decision::Invalid: return "invalid";
        case Decision::Insufficient: return "insufficient";
        case Decision::Conflict: return "conflict";
        case Decision::PositionMismatch: return "position_mismatch";
        case Decision::Candidate: return "candidate";
        }
        Q_UNREACHABLE();
    };
    qInfo().noquote() << "rows" << describe(full) << "bands" << describe(estimateContentShift(bands))
                      << "alignment" << describe(bands.alignmentEstimate)
                      << "grid" << decision(regional.status) << "shifts" << regional.support.keys();
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_BEFORE"))
        qInfo() << "support" << regional.support;
    return {full, bands, regional};
}

} // namespace

void tst_RowHashShiftEstimator::regionalComparison_data()
{
    QTest::addColumn<QImage>("first");
    QTest::addColumn<QImage>("second");
    QTest::addColumn<int>("distance");
    QTest::addColumn<Decision>("decision");
    QTest::addColumn<bool>("strictFound");
    QTest::addColumn<bool>("bandsFound");
    QTest::addColumn<bool>("alignmentFound");
    QTest::addColumn<QString>("seamError");

    const auto document = makeDocument();
    const auto before = viewportAt(document, 0);
    const auto after = viewportAt(document, kShift);
    enum class Baseline { Neither, BandsOnly, BandsConflict, Both };
    const auto add = [](const char* name, QImage a, QImage b, Decision expected,
                         Baseline baseline, int shift = kShift,
                         QString seamError = {}) {
        if (expected != Decision::Candidate) seamError = QStringLiteral("unverified_motion");
        QTest::newRow(name) << a << b << shift << expected
                            << (baseline == Baseline::Both) << (baseline != Baseline::Neither)
                            << (baseline == Baseline::Both || baseline == Baseline::BandsOnly)
                            << seamError;
    };
    add("down", before, after, Decision::Candidate, Baseline::Both);
    add("up", after, before, Decision::Candidate, Baseline::Both, -kShift);
    add("position-disagrees", before, after, Decision::PositionMismatch, Baseline::Both);
    auto edited = after;
    edited.setPixel(10, 42, qRgb(255, 0, 0));
    add("one-pixel", before, edited, Decision::Candidate, Baseline::BandsOnly);

    auto header = after;
    paintRows(header, 0, 24, before, 0);
    // Full-width chrome remains the responsibility of the existing assembler.
    add("sticky-header", before, header, Decision::Candidate, Baseline::Both, kShift,
        QStringLiteral("difference_limit"));

    // Each full-width row changes. A different pair of columns survives
    // in each vertical section, so no complete band has 50% agreement.
    auto scattered = after;
    for (int y = 0; y < kViewportHeight - kShift; ++y) {
        for (int x = 0; x < kWidth; x += 8) {
            if (x / 16 != y / 50) scattered.setPixel(x, y, qRgb(255, 0, 0));
        }
    }
    add("scattered-edits", before, scattered, Decision::Candidate, Baseline::Neither, kShift,
        QStringLiteral("difference_limit"));

    auto pane = after;
    for (int y = 0; y < kViewportHeight; ++y)
        for (int x = 0; x < 8; ++x)
            pane.setPixel(x, y, document.pixel(x, y + 20));
    add("independent-pane", before, pane, Decision::Conflict, Baseline::BandsConflict);
    auto reflow = after;
    paintRows(reflow, 80, 16, document, 80 + kShift + 1);
    add("local-reflow", before, reflow, Decision::Conflict, Baseline::BandsOnly);

    auto split = after;
    paintRows(split, 46, 8, document, 46 + kShift + 1);
    add("boundary-reflow", before, split, Decision::Conflict, Baseline::BandsOnly);

    auto sparse = after;
    sparse.fill(Qt::white);
    add("blank", sparse, sparse, Decision::Insufficient, Baseline::Neither);
    paintRows(sparse, 0, 25, after, 0);
    add("single-height", before, sparse, Decision::Insufficient, Baseline::Neither);
    sparse.fill(Qt::white);
    paintRows(sparse, 0, 8, after, 0);
    paintRows(sparse, 50, 8, after, 50);
    add("sparse-patches", before, sparse, Decision::Insufficient, Baseline::Neither);
    auto repeating = document;
    for (int y = 0; y < repeating.height(); ++y)
        paintRows(repeating, y, 1, document, y % 16);
    add("periodic", viewportAt(repeating, 0), viewportAt(repeating, kShift),
        Decision::Insufficient, Baseline::Neither);
    add("unrelated", before, viewportAt(makeDocument(kDocumentHeight, 2), 0),
        Decision::Insufficient, Baseline::Neither);
}

void tst_RowHashShiftEstimator::regionalComparison()
{
    QFETCH(QImage, first);
    QFETCH(QImage, second);
    QFETCH(int, distance);
    QFETCH(Decision, decision);
    QFETCH(bool, strictFound);
    QFETCH(bool, bandsFound);
    QFETCH(bool, alignmentFound);
    QFETCH(QString, seamError);
    const int measured = decision == Decision::PositionMismatch ? distance + 1 : distance;
    const auto result = compareMotion(first, second, measured);
    const auto moving = [](const ShiftEstimate& estimate) {
        return estimate.status == ShiftEstimate::Status::Found && estimate.shift != 0;
    };
    QCOMPARE(moving(result.full), strictFound);
    QCOMPARE(moving(estimateContentShift(result.bands)), bandsFound);
    QCOMPARE(moving(result.bands.alignmentEstimate), alignmentFound);
    QCOMPARE(result.regional.status, decision);
    const auto reference = makeDocument(kViewportHeight + qAbs(distance));
    const auto middle = viewportAt(reference, qAbs(distance) / 2);
    const auto seam = regional::verifyRegionalSeam(first, second, measured,
        regional::SeamObservation{middle, distance / 2});
    QCOMPARE(seam.error, seamError);
    if (seamError.isEmpty()) QCOMPARE(seam.image, reference);
    else QVERIFY(seam.image.isNull());
    if (strictFound) QCOMPARE(result.full.shift, distance);
    if (bandsFound) QCOMPARE(estimateContentShift(result.bands).shift, distance);
    if (decision == Decision::Candidate) {
        QCOMPARE(result.regional.support.keys(), QList<int>{distance});
        // The same candidate must be discoverable without a platform prior.
        QCOMPARE(regional::estimateRegionalMotion(first, second).status, decision);
        // Compare the unchanged assembler with the same displacement.
        const int candidate = result.regional.support.firstKey();
        const auto assembled = candidate > 0
            ? assembleScrollContent({{first, second, candidate}})
            : assembleScrollContent({{second, first, -candidate}});
        qInfo() << "assembly" << assembled.error << assembled.contentRect << "seam" << seam.error;
        if (assembled.ok()) {
            QCOMPARE(assembled.image.convertToFormat(reference.format()), reference);
        } else {
            QVERIFY(!strictFound);
        }
    }
    if (decision == Decision::Conflict) {
        QVERIFY(result.regional.support.contains(distance));
        QCOMPARE(result.regional.support.size(), 2);
    }
}

void tst_RowHashShiftEstimator::informativeRows_data()
{
    QTest::addColumn<int>("matches");
    QTest::addColumn<int>("lost");
    QTest::addColumn<int>("added");
    QTest::addColumn<Decision>("expected");

    QTest::newRow("short-text-on-repeated-background") << 8 << 0 << 0 << Decision::Candidate;
    QTest::newRow("below-minimum-even-at-perfect-ratio") << 7 << 0 << 0 << Decision::Insufficient;
    QTest::newRow("half-informative-rows-match") << 8 << 4 << 4 << Decision::Candidate;
    QTest::newRow("disjoint-edits-below-half") << 8 << 4 << 5 << Decision::Insufficient;
    QTest::newRow("text-erased") << 8 << 9 << 0 << Decision::Insufficient;
}

void tst_RowHashShiftEstimator::informativeRows()
{
    QFETCH(int, matches);
    QFETCH(int, lost);
    QFETCH(int, added);
    QFETCH(Decision, expected);

    constexpr int kStep = 60;
    const auto content = makeDocument();
    auto document = content;
    document.fill(Qt::white);
    // Two short lines with blank rows and a repeating stripe between them.
    // Both heights must support the shift, even in reverse.
    constexpr int kPeriod = 10;
    for (int y = 0; y < document.height(); y += kPeriod)
        paintRows(document, y, 1, content, 0);
    auto before = viewportAt(document, 0);
    auto after = viewportAt(document, kStep);
    for (int y : {5, 55}) {
        paintRows(before, y + kStep, matches + lost, content, y + kStep);
        paintRows(after, y, matches, content, y + kStep);
        paintRows(after, y + matches + lost, added, content, y + kStep + matches + lost);
    }
    for (bool reverse : {false, true}) {
        const auto motion = regional::estimateRegionalMotion(reverse ? after : before,
                                                               reverse ? before : after);
        QCOMPARE(motion.status, expected);
        if (expected == Decision::Candidate)
            QCOMPARE(motion.support.firstKey(), reverse ? -kStep : kStep);
    }
    // Candidate scoring alone must never authorize changes to text.
    const auto seam = regional::verifyRegionalSeam(before, after, kStep);
    if (expected == Decision::Candidate && !lost && !added) {
        auto reference = viewportAt(document, 0, kViewportHeight + kStep);
        for (int y : {5, 55}) paintRows(reference, y + kStep, matches, content, y + kStep);
        QCOMPARE(seam.image, reference);
    } else {
        QVERIFY(seam.image.isNull());
    }
}

void tst_RowHashShiftEstimator::regionalSeam_data()
{
    QTest::addColumn<QImage>("upper");
    QTest::addColumn<QImage>("lower");
    QTest::addColumn<QImage>("middle");
    QTest::addColumn<int>("offset");
    QTest::addColumn<bool>("bent");
    QTest::addColumn<QString>("error");

    constexpr int kStep = 60;
    const auto doc = makeDocument();
    const auto first = viewportAt(doc, 0);
    const auto second = viewportAt(doc, kStep);
    const auto witness = viewportAt(doc, kIntermediate);
    const auto add = [](const char* name, QImage a, QImage b, QImage probe, const char* reason,
                        int delta = kIntermediate, bool bent = false) {
        QTest::newRow(name) << a << b << probe << delta << bent << QString::fromLatin1(reason);
    };
    auto cover = [](QImage image, QRect rect) {
        for (int y = rect.top(); y <= rect.bottom(); ++y)
            for (int x = rect.left(); x <= rect.right(); ++x)
                image.setPixel(x, y, qRgb(255, 0, 0));
        return image;
    };

    // In overlap coordinates the left cut must precede row 60 while the
    // right cut must follow row 85. No horizontal seam can do both.
    const auto a = cover(first, QRect(4, kStep + 60, 4, 8));
    const auto b = cover(second, QRect(54, 78, 4, 8));
    add("bent", a, b, witness, "", kIntermediate, true);
    // Four bounded changes disturb 76 of 140 rows in every band. The
    // top and bottom of the overlap still give independent grid votes.
    auto blocks = second;
    for (int x : {6, 39})
        for (int y : {25, 80})
            blocks = cover(blocks, QRect(x, y, 19, 38));
    add("four-blocks", first, blocks, witness, "");
    add("missing", a, b, {}, "missing_observation");
    add("wrong-offset", a, b, witness, "observation_motion", kIntermediate + 1);
    add("same-position", a, b, first, "observation_motion", 0);
    add("contradictory", a, b, cover(witness, QRect(12, 12, 1, 1)), "observation_mismatch");
    add("third-phase", a, b, cover(witness, QRect(4, kStep + 60 - kIntermediate, 1, 1)),
        "no_verified_cut");
    add("no-path", a, cover(second, QRect(4, 90, 4, 8)), witness, "no_verified_cut");
    add("too-steep", a, cover(second, QRect(25, 90, 4, 8)), witness, "no_verified_cut");
    add("oversized", first, cover(second, QRect(4, 70, 45, 1)), witness, "difference_limit");
    add("different-format", first, second.convertToFormat(QImage::Format_ARGB32), witness, "invalid_frame");
    add("different-size", first, second, witness.copy(0, 0, kWidth - 1, kViewportHeight), "invalid_frame");
    auto masked = first.convertToFormat(QImage::Format_ARGB32);
    masked.setPixel(0, 0, 0);
    add("transparent-end", masked, second.convertToFormat(QImage::Format_ARGB32), {}, "masked_pixels");
}

void tst_RowHashShiftEstimator::regionalSeam()
{
    QFETCH(QImage, upper);
    QFETCH(QImage, lower);
    QFETCH(QImage, middle);
    QFETCH(int, offset);
    QFETCH(bool, bent);
    QFETCH(QString, error);
    constexpr int kStep = 60;
    for (bool reverse : {false, true}) {
        std::optional<regional::SeamObservation> observation = std::nullopt;
        if (!middle.isNull()) observation = {middle, reverse ? offset - kStep : offset};
        const auto result = regional::verifyRegionalSeam(reverse ? lower : upper, reverse ? upper : lower,
                                                         reverse ? -kStep : kStep, observation);
        QCOMPARE(result.error, error);
        if (!error.isEmpty()) {
            QVERIFY(result.image.isNull());
            QVERIFY(result.cut.isEmpty());
            continue;
        }
        const auto baseline = assembleScrollContent({{upper, lower, kStep}});
        const auto twoSteps = assembleScrollContent({{upper, middle, offset},
                                                     {middle, lower, kStep - offset}});
        qInfo() << "baseline" << baseline.error << "two-step" << twoSteps.error;
        QVERIFY(!baseline.ok());
        QVERIFY(!twoSteps.ok());
        QCOMPARE(result.image, makeDocument(kViewportHeight + kStep));
        QCOMPARE(result.cut.size(), kWidth);
        if (bent) {
            QVERIFY(result.cut[4] <= kStep + 60);
            QVERIFY(result.cut[54] > kStep + 85);
        } else {
            const auto estimates = compareMotion(upper, lower, kStep);
            QVERIFY(estimates.full.status != ShiftEstimate::Status::Found);
            QVERIFY(estimateContentShift(estimates.bands).status != ShiftEstimate::Status::Found);
        }
        for (int x = 1; x < kWidth; ++x)
            QVERIFY(qAbs(result.cut[x] - result.cut[x - 1]) <= 1);
    }
}

void tst_RowHashShiftEstimator::stationaryOverlay_data()
{
    QTest::addColumn<QRect>("control");
    QTest::addColumn<int>("trimTop");
    QTest::addColumn<int>("trimBottom");
    QTest::newRow("lower-right") << QRect(58, 188, 6, 12) << 0 << 14;
    QTest::newRow("upper-left") << QRect(0, 0, 6, 12) << 14 << 0;
    QTest::newRow("interior") << QRect(29, 94, 6, 12) << 0 << 0;
}

namespace {

QImage withControl(QImage frame, const QRect& rect, QRgb color = qRgb(8, 110, 72))
{
    for (int y = rect.top(); y <= rect.bottom(); ++y)
        for (int x = rect.left(); x <= rect.right(); ++x)
            frame.setPixel(x, y, color);
    return frame;
}

} // namespace

void tst_RowHashShiftEstimator::stationaryOverlay()
{
    QFETCH(QRect, control);
    QFETCH(int, trimTop);
    QFETCH(int, trimBottom);
    constexpr int kStep = 60;
    constexpr int kMiddle = 23;
    const auto doc = makeDocument();
    const auto a = withControl(viewportAt(doc, 0), control);
    const auto p = withControl(viewportAt(doc, kMiddle), control);
    const auto b = withControl(viewportAt(doc, kStep), control);
    QVERIFY(regional::verifyRegionalSeam(a, b, kStep).image.isNull());
    for (bool reverse : {false, true}) {
        const regional::SeamObservation probe{p, reverse ? kMiddle - kStep : kMiddle};
        const auto result = regional::verifyRegionalSeam(reverse ? b : a, reverse ? a : b,
                                                         reverse ? -kStep : kStep, probe);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.overlays.size(), 1);
        QVERIFY(result.overlays.first().contains(control));
        const int start = trimTop && reverse ? trimTop + kMiddle : trimTop;
        const int end = trimBottom && !reverse ? trimBottom + kStep - kMiddle : trimBottom;
        QCOMPARE(result.trimTop, start);
        QCOMPARE(result.trimBottom, end);
        QCOMPARE(result.revealRows, reverse ? trimTop : trimBottom);
        QCOMPARE(result.partial(), trimTop + trimBottom > 0);
        QCOMPARE(result.image, viewportAt(doc, start, kViewportHeight + kStep - start - end));
    }
}

void tst_RowHashShiftEstimator::stationaryOverlayRejectsUnrelatedChanges()
{
    constexpr int kStep = 60;
    constexpr int kMiddle = 23;
    const QRect control(58, 188, 6, 12);
    const auto doc = makeDocument();
    const auto a = withControl(viewportAt(doc, 0), control);
    const auto b = withControl(viewportAt(doc, kStep), control);
    const auto p = withControl(viewportAt(doc, kMiddle), control);
    const auto verify = [&](const QImage& middle, const QImage& last) {
        return regional::verifyRegionalSeam(a, last, kStep, regional::SeamObservation{middle, kMiddle});
    };
    auto changed = p;
    // A difference in the padding has no stationary evidence.
    changed.setPixel(control.left() - 1, control.top(), qRgb(252, 0, 0));
    QCOMPARE(verify(changed, b).error, QStringLiteral("observation_mismatch"));
    changed = p;
    changed.setPixel(12, 14, qRgb(255, 0, 0));
    QCOMPARE(verify(changed, b).error, QStringLiteral("observation_mismatch"));
    QVERIFY(verify(p, viewportAt(doc, kStep)).image.isNull());
    QVERIFY(verify(withControl(p, control, qRgb(0, 0, 255)), b).image.isNull());

    // A separate redraw prevents a single overlay solution. An ordinary
    // cut must not silently discard the stationary evidence at the edge.
    const auto sameBackground = withControl(doc, control.translated(0, kMiddle));
    const auto first = withControl(viewportAt(sameBackground, 0), control);
    const auto witness = viewportAt(sameBackground, kMiddle);
    auto last = withControl(viewportAt(sameBackground, kStep), control);
    last.setPixel(5, 40, last.pixel(5, 40) ^ 1);
    QVERIFY(regional::verifyRegionalSeam(first, last, kStep,
                                          regional::SeamObservation{witness, kMiddle}).image.isNull());
}

void tst_RowHashShiftEstimator::duplicateVotesOutsideOverlayStep()
{
    constexpr int kStep = 60;
    constexpr int kRows = 12;
    const auto doc = makeDocument();
    const auto a = viewportAt(doc, 0);
    auto b = viewportAt(doc, kStep);
    // A label already matched at row 40 reappears in newly exposed rows.
    paintRows(b, 170, kRows, a, 100);
    const auto check = regional::DuplicatePolicy::CheckExposedCopies;
    QCOMPARE(regional::estimateRegionalMotion(a, b, kStep).status, Decision::Conflict);
    QCOMPARE(regional::estimateRegionalMotion(a, b, kStep, check).status, Decision::Candidate);
    paintRows(b, 40, 1, doc, 400);
    QCOMPARE(regional::estimateRegionalMotion(a, b, kStep, check).status, Decision::Conflict);
    b = viewportAt(doc, kStep);
    paintRows(b, 90, kRows, a, 100);
    QCOMPARE(regional::estimateRegionalMotion(a, b, kStep, check).status, Decision::Conflict);
}

void tst_RowHashShiftEstimator::coveredEdgeRecovery_data()
{
    QTest::addColumn<bool>("up");
    QTest::newRow("down") << false;
    QTest::newRow("up") << true;
}

void tst_RowHashShiftEstimator::coveredEdgeRecovery()
{
    QFETCH(bool, up);
    using namespace regional;
    constexpr int kStart = 250;
    const int step = up ? -60 : 60;
    const int direction = up ? -1 : 1;
    const QRect control(58, up ? 0 : 188, 6, 12);
    const auto doc = makeDocument();
    const auto frame = [&](int delta) {
        return withControl(viewportAt(doc, kStart + delta), control);
    };
    const auto a = frame(0), b = frame(step);
    const SeamObservation middle{frame(step / 2), step / 2};
    const int nearOffset = step + direction * 30;
    const int farOffset = step + direction * 60;
    const EdgeEvidence clean{{frame(nearOffset), nearOffset}, {frame(farOffset), farOffset}};
    const auto partial = replaySegment(a, b, step, middle);
    QVERIFY(partial.partial());
    const auto result = replaySegment(a, b, step, middle, clean);
    QVERIFY(result.extended);
    QVERIFY(!result.partial());
    QCOMPARE(result.segment.image, viewportAt(doc, kStart + (std::min)(step, 0), kViewportHeight + qAbs(step)));

    const auto mustPreserve = [&](const EdgeEvidence& extra) {
        auto attempt = replaySegment(a, b, step, middle, extra);
        QVERIFY(!attempt.extended);
        QVERIFY(attempt.partial());
        QCOMPARE(attempt.segment.image, partial.segment.image);
    };
    auto bad = clean;
    bad.confirmation.shiftFromFirst += direction;
    mustPreserve(bad);
    bad = clean;
    bad.confirmation.frame.setPixel(5, up ? 120 : 79, qRgb(253, 0, 0));
    mustPreserve(bad);
    bad = clean;
    // Last newly visible row in the confirmation.
    bad.confirmation.frame.setPixel(5, up ? 60 : 139, qRgb(253, 0, 0));
    mustPreserve(bad);
    bad = clean;
    bad.donor = {frame(step + direction), step + direction};
    mustPreserve(bad);
    bad = clean;
    bad.confirmation = bad.donor;
    mustPreserve(bad);
}

void tst_RowHashShiftEstimator::articleColumn_data()
{
    QTest::addColumn<bool>("right");
    QTest::newRow("left-rail") << false;
    QTest::newRow("right-rail") << true;
}

void tst_RowHashShiftEstimator::articleColumn()
{
    QFETCH(bool, right);
    using namespace regional;
    constexpr int kRail = 48, kGap = 24, kWidthPx = 240, kStep = 60, kAdvance = 30;
    const auto doc = makeDocument(kDocumentHeight, 1, kWidthPx);
    const auto frame = [&](int pos) {
        auto image = viewportAt(doc, pos);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < kRail + kGap; ++x) {
                const int col = right ? image.width() - 1 - x : x;
                image.setPixel(col, y, x < kRail ? rowColor(y, 3) : qRgb(255, 255, 255));
            }
        }
        return image;
    };
    const auto a = frame(0), b = frame(kStep);
    const SeamObservation next{frame(kStep + kAdvance), kStep + kAdvance};
    const auto target = a.rect().center();
    const auto result = replayArticle(a, b, kStep, target, next);
    QVERIFY(result.partial());
    QVERIFY(result.columnOnly);
    const int removed = kRail + kGap / 2;
    QCOMPARE(result.viewport, QRect(right ? 0 : removed, 0, kWidthPx - removed, kViewportHeight));
    QCOMPARE(result.segment.image.height(), kViewportHeight + kStep);
    const int left = right ? 0 : kRail + kGap;
    const QRect content(left, 0, kWidthPx - kRail - kGap, result.segment.image.height());
    QCOMPARE(result.segment.image.copy(content.translated(-result.viewport.x(), 0)), doc.copy(content));
    QVERIFY(replaySegment(a, b, kStep).segment.image.isNull());
    const auto previous = frame(kStep / 2);
    const auto reflow = frame(kStep + 1);
    const auto moved = frame(kStep + kAdvance + 1);
    const auto stopped = replayArticle(a, reflow, kStep, target, {moved, kStep + kAdvance},
                                        SeamObservation{previous, kStep / 2});
    QVERIFY(stopped.columnOnly);
    QCOMPARE(stopped.segment.trimBottom, kStep / 2);
    QCOMPARE(stopped.segment.image, result.segment.image.copy(0, 0, result.viewport.width(),
                                                               kViewportHeight + kStep / 2));
    const QPoint sidebar(right ? kWidthPx - 4 : 4, 40);
    QVERIFY(replayArticle(a, b, kStep, sidebar, next).segment.image.isNull());
    auto moving = a;
    moving.setPixel(sidebar, qRgb(8, 2, 5));
    QVERIFY(replayArticle(moving, b, kStep, target, next).segment.image.isNull());
    auto edited = next;
    edited.frame.setPixel(sidebar, qRgb(123, 0, 0));
    QVERIFY(replayArticle(a, b, kStep, target, edited).segment.image.isNull());
    auto obstructed = a;
    for (int i = kRail; i < kRail + kGap; ++i) {
        obstructed.setPixel(right ? kWidthPx - 1 - i : i, 0, rowColor(i, 2));
    }
    QVERIFY(replayArticle(obstructed, b, kStep, target, next).segment.image.isNull());
    const auto sparse = [&](QImage image) {
        const int leftEdge = right ? kWidthPx - kRail : 0;
        return withControl(image, QRect(leftEdge, 18, kRail, kViewportHeight - 18), qRgb(255, 255, 255));
    };
    QVERIFY(replayArticle(sparse(a), sparse(b), kStep, target,
                          {sparse(next.frame), next.shiftFromFirst}).segment.image.isNull());
    QVERIFY(replayArticle(a, b, kStep, target, {b, next.shiftFromFirst}).segment.image.isNull());
    QVERIFY(replayArticle(a, b, kStep, target, {next.frame, next.shiftFromFirst + 1}).segment.image.isNull());
}

void tst_RowHashShiftEstimator::prefixBeforeReflow()
{
    using namespace regional;
    constexpr int kFirstStep = 30, kStep = 60;
    const auto doc = makeDocument();
    const auto a = viewportAt(doc, 0), b = viewportAt(doc, kStep + 1);
    const auto observed = viewportAt(doc, kFirstStep);
    const auto saved = replaySegment(a, b, kStep, SeamObservation{observed, kFirstStep});
    QVERIFY(saved.partial());
    QCOMPARE(saved.stopReason, QStringLiteral("unverified_motion"));
    QCOMPARE(saved.segment.trimBottom, kStep - kFirstStep);
    QCOMPARE(saved.segment.image, viewportAt(doc, 0, kViewportHeight + kFirstStep));
    QVERIFY(replaySegment(a, b, kStep, SeamObservation{observed, kFirstStep + 1}).segment.image.isNull());
    QVERIFY(replaySegment(a, b, kStep, SeamObservation{observed, -kFirstStep}).segment.image.isNull());
    QVERIFY(replaySegment(a, b, kViewportHeight, SeamObservation{observed, kFirstStep}).segment.image.isNull());
}

// Replay lossless BEFORE/AFTER frames of one viewport. SHIFT and MIDDLE_SHIFT
// are signed physical offsets from BEFORE. REFERENCE is a separate image of
// the whole segment in reading order, used only after both algorithms run.
// Optional DONOR and CONFIRMATION, each with its own _SHIFT, can recover
// a covered edge. COLUMN and COLUMN_SHIFT specify a later calibration frame
// for an article selected at the centre of the viewport. All variables have
// the SNAPTRAY_REGIONAL_ prefix.
void tst_RowHashShiftEstimator::regionalReplay()
{
    if (!qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_BEFORE")) {
        // Default to the physical viewport dimensions of the Retina matrix.
        constexpr int kRetinaWidth = 1852;
        constexpr int kRetinaHeight = 1262;
        constexpr int kStep = 420;
        const auto document = makeDocument(kRetinaHeight + kStep, 1, kRetinaWidth);
        const auto first = viewportAt(document, 0, kRetinaHeight);
        const auto second = viewportAt(document, kStep, kRetinaHeight);
        const auto result = compareMotion(first, second);
        QCOMPARE(result.full.status, ShiftEstimate::Status::Found);
        QCOMPARE(result.bands.alignmentEstimate.status, ShiftEstimate::Status::Found);
        QCOMPARE(result.full.shift, kStep);
        QCOMPARE(result.bands.alignmentEstimate.shift, kStep);
        QCOMPARE(result.regional.status, Decision::Candidate);
        QCOMPARE(result.regional.support.firstKey(), kStep);
        const auto exact = measureMatcher("exact grid and seam", [&] {
            return regional::verifyRegionalSeam(first, second, kStep);
        });
        QCOMPARE(exact.image, document);

        auto changed = second;
        changed.setPixel(kRetinaWidth / 2, (kRetinaHeight - kStep) / 2, qRgb(255, 0, 0));
        const regional::SeamObservation probe{viewportAt(document, kStep / 2, kRetinaHeight), kStep / 2};
        const auto verified = measureMatcher("three-frame grid and seam", [&] {
            return regional::verifyRegionalSeam(first, changed, kStep, probe);
        });
        QVERIFY2(verified.error.isEmpty(), qPrintable(verified.error));
        QCOMPARE(verified.image, document);
        return;
    }
    const auto load = [](const char* variable) {
        return QImage(qEnvironmentVariable(variable)).convertToFormat(QImage::Format_ARGB32);
    };
    const auto before = load("SNAPTRAY_REGIONAL_BEFORE");
    const auto after = load("SNAPTRAY_REGIONAL_AFTER");
    QVERIFY(!before.isNull());
    QCOMPARE(after.size(), before.size());
    std::optional<int> position = std::nullopt;
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_SHIFT")) {
        bool valid = false;
        position = qEnvironmentVariableIntValue("SNAPTRAY_REGIONAL_SHIFT", &valid);
        QVERIFY(valid);
    }
    std::optional<regional::SeamObservation> probe = std::nullopt;
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_MIDDLE")) {
        bool valid = false;
        const int offset = qEnvironmentVariableIntValue("SNAPTRAY_REGIONAL_MIDDLE_SHIFT", &valid);
        QVERIFY(valid);
        probe = regional::SeamObservation{load("SNAPTRAY_REGIONAL_MIDDLE"), offset};
        QCOMPARE(probe->frame.size(), before.size());
    }
    const auto result = compareMotion(before, after, position);
    const auto evidence = [&](const char* frameName, const char* stepName) {
        bool valid = false;
        const int shift = qEnvironmentVariableIntValue(stepName, &valid);
        return regional::SeamObservation{load(frameName), valid ? shift : 0};
    };
    std::optional<regional::EdgeEvidence> extra = std::nullopt;
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_DONOR")
        || qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_CONFIRMATION")) {
        QVERIFY(position && probe);
        extra = regional::EdgeEvidence{
            evidence("SNAPTRAY_REGIONAL_DONOR", "SNAPTRAY_REGIONAL_DONOR_SHIFT"),
            evidence("SNAPTRAY_REGIONAL_CONFIRMATION", "SNAPTRAY_REGIONAL_CONFIRMATION_SHIFT")};
        for (const auto* view : {&extra->donor, &extra->confirmation}) {
            QVERIFY(view->shiftFromFirst != 0);
            QCOMPARE(view->frame.size(), before.size());
        }
    }
    std::optional<regional::SeamObservation> calibration = std::nullopt;
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_COLUMN")) {
        QVERIFY(position && !extra);
        calibration = evidence("SNAPTRAY_REGIONAL_COLUMN", "SNAPTRAY_REGIONAL_COLUMN_SHIFT");
        QVERIFY(calibration->shiftFromFirst != 0);
        QCOMPARE(calibration->frame.size(), before.size());
    }
    const auto replay = measureMatcher("regional replay", [&] {
        if (calibration)
            return regional::replayArticle(before, after, *position, before.rect().center(), *calibration, probe);
        if (position) return regional::replaySegment(before, after, *position, probe, extra);
        regional::ReplayResult observed;
        observed.segment = regional::verifyRegionalSeam(before, after, position, probe);
        observed.viewport = before.rect();
        return observed;
    });
    const auto& seam = replay.segment;
    qInfo() << "seam" << seam.error << seam.image.size() << "overlays" << seam.overlays
            << "partial" << replay.partial() << "trimmed rows" << seam.trimTop << seam.trimBottom
            << "viewport" << replay.viewport << "extended" << replay.extended << "stop" << replay.stopReason;
    if (position) QVERIFY2(!seam.image.isNull(), qPrintable(seam.error));
    if (result.regional.status == Decision::Candidate) {
        const int shift = result.regional.support.firstKey();
        const auto baseline = shift > 0 ? assembleScrollContent({{before, after, shift}})
                                        : assembleScrollContent({{after, before, -shift}});
        qInfo() << "assembly" << baseline.error << baseline.contentRect << baseline.image.size();
    }
    if (qEnvironmentVariableIsSet("SNAPTRAY_REGIONAL_REFERENCE")) {
        const auto reference = load("SNAPTRAY_REGIONAL_REFERENCE");
        QVERIFY(!reference.isNull());
        QVERIFY2(seam.error.isEmpty(), qPrintable(seam.error));
        QCOMPARE(seam.image, reference);
    }
}

QTEST_GUILESS_MAIN(tst_RowHashShiftEstimator)
#include "tst_RowHashShiftEstimator.moc"
