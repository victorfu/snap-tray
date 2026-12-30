#include "scrollcapture/AnimatedSpots.h"
#include <QtTest>

using namespace snaptray::scrollcapture;

namespace {
constexpr qreal kScale = 2;

QImage page(int width, int height)
{
    QImage image(width, height, QImage::Format_ARGB32);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            image.setPixel(x, y, qRgb(y % 256, y / 256, x % 256));
    return image;
}

QImage dotted(QImage image, const QRect& rect, QRgb colour = qRgb(200, 30, 30))
{
    for (int y = rect.top(); y <= rect.bottom(); ++y)
        for (int x = rect.left(); x <= rect.right(); ++x)
            image.setPixel(x, y, colour);
    return image;
}
} // namespace

class tst_AnimatedSpots : public QObject
{
    Q_OBJECT

private slots:
    void identicalFramesHaveNoSpots();
    void oneDotIsOneSpot();
    void sizeLimit_data();
    void sizeLimit();
    void nearbyDifferencesMerge();
    void tooManySpots();
    void knownSpotsAreIgnoredAndCounted();
    void grownSpotNeedsNoRoom();
    void overfullListStillMatches();
    void absorbGrowsAndCounts();
    void absorbRefusesBeyondLimits();
    void spreadDifferenceIsNotASpot();
    void sizeMismatch();
    void cleanScrollNeedsNothing();
    void movingDotIsUnknownThenKnown();
    void dotInFixedHeader();
    void dotOnlyInNewRows();
    void tooLargeIsRejected();
    void noShiftIsRejected();
    void freezeCopiesTheEarlierState();
    void freezeInPlace();
    void freezeOnlyOverlappingBodyRows();
    void freezeSkipsMaskedSource();
    void absorbRefusesOversizedNewSpot();
    void changeWhereMovingSpotWasIsUnknown();
    void adjacentChangeNeedsEvidence();
    void floatingSpotCannotTravel_data();
    void floatingSpotCannotTravel();
    void probedFloatingSpotCannotTravel();
    void partiallyVisibleSpotKeepsNewPixels();
    void dotThatBlinksOffIsFound_data();
    void dotThatBlinksOffIsFound();
    void changingBandIsNotExamined();
    void expectedPlacesOfCarriedSpots();
    void carryMovesBodySpotsAndKeepsBandSpots();
};

void tst_AnimatedSpots::identicalFramesHaveNoSpots()
{
    const auto frame = page(400, 300);
    const auto spots = spotDifference(frame, frame, {}, {}, kScale);
    QVERIFY(spots);
    QVERIFY(spots->isEmpty());
}

void tst_AnimatedSpots::oneDotIsOneSpot()
{
    const auto frame = page(400, 300);
    const auto spots = spotDifference(frame, dotted(frame, QRect(100, 60, 20, 20)), {}, {}, kScale);
    QVERIFY(spots);
    QCOMPARE(*spots, QVector<QRect>{QRect(98, 58, 24, 24)});
}

void tst_AnimatedSpots::sizeLimit_data()
{
    QTest::addColumn<int>("side");
    QTest::addColumn<bool>("accepted");
    // 48 pt at scale 2 is 96 px, including 2 px of padding on each side.
    QTest::newRow("at the limit") << 92 << true;
    QTest::newRow("one over") << 93 << false;
}

void tst_AnimatedSpots::sizeLimit()
{
    QFETCH(int, side);
    QFETCH(bool, accepted);
    const auto frame = page(400, 300);
    for (const QSize& size : {QSize(side, 10), QSize(10, side)}) {
        const auto spots = spotDifference(frame, dotted(frame, QRect(QPoint(50, 50), size)), {}, {}, kScale);
        QCOMPARE(spots.has_value(), accepted);
    }
}

void tst_AnimatedSpots::nearbyDifferencesMerge()
{
    const auto frame = page(400, 300);
    // The merge gap is 8 pt, 16 px here.
    const auto near = spotDifference(frame, dotted(dotted(frame, QRect(100, 60, 10, 10)), QRect(120, 60, 10, 10)),
                                     {}, {}, kScale);
    QVERIFY(near);
    QCOMPARE(*near, QVector<QRect>{QRect(98, 58, 34, 14)});
    const auto apart = spotDifference(frame, dotted(dotted(frame, QRect(100, 60, 10, 10)), QRect(150, 60, 10, 10)),
                                      {}, {}, kScale);
    QVERIFY(apart);
    QCOMPARE(apart->size(), 2);
}

void tst_AnimatedSpots::tooManySpots()
{
    const auto frame = page(400, 300);
    auto changed = frame;
    for (int i = 0; i < 4; ++i) changed = dotted(changed, QRect(20 + i * 80, 100, 10, 10));
    const auto four = spotDifference(frame, changed, {}, {}, kScale);
    QVERIFY(four);
    QCOMPARE(four->size(), 4);
    QVERIFY(!spotDifference(frame, dotted(changed, QRect(20, 200, 10, 10)), {}, {}, kScale));
}

void tst_AnimatedSpots::knownSpotsAreIgnoredAndCounted()
{
    const auto frame = page(400, 300);
    const QRect known(98, 58, 24, 24);
    const auto inside = spotDifference(frame, dotted(frame, QRect(100, 60, 20, 20)), {known}, {}, kScale);
    QVERIFY(inside);
    QVERIFY(inside->isEmpty());
    const QVector<QRect> full{known, QRect(0, 0, 4, 4), QRect(300, 0, 4, 4), QRect(0, 200, 4, 4)};
    QVERIFY(!spotDifference(frame, dotted(frame, QRect(200, 200, 10, 10)), full, {}, kScale));
}

// A pulse that is larger in one state than its known rectangle is the same
// spot, also when the list is full.
void tst_AnimatedSpots::grownSpotNeedsNoRoom()
{
    const auto frame = page(400, 300);
    const QRect known(98, 58, 24, 24);
    const QVector<QRect> full{known, QRect(0, 0, 4, 4), QRect(300, 0, 4, 4), QRect(0, 200, 4, 4)};
    const auto grown = spotDifference(frame, dotted(frame, QRect(94, 54, 32, 32)), full, {}, kScale);
    QVERIFY(grown);
    QVERIFY(!grown->isEmpty());
    for (const auto& rect : *grown) QVERIFY(rect.adjusted(-16, -16, 16, 16).intersects(known));
}

void tst_AnimatedSpots::overfullListStillMatches()
{
    const auto frame = page(400, 300);
    const QRect known(98, 58, 24, 24);
    const QVector<QRect> five{known, QRect(0, 0, 4, 4), QRect(300, 0, 4, 4), QRect(0, 200, 4, 4),
                              QRect(300, 200, 4, 4)};
    const auto inside = spotDifference(frame, dotted(frame, QRect(100, 60, 20, 20)), five, {}, kScale);
    QVERIFY(inside);
    QVERIFY(inside->isEmpty());
}

void tst_AnimatedSpots::absorbGrowsAndCounts()
{
    QVector<QRect> spots{QRect(98, 58, 24, 24)};
    QCOMPARE(absorbSpots(spots, {QRect(92, 52, 8, 36)}, {}, kScale), std::optional<int>(0));
    QCOMPARE(spots, QVector<QRect>{QRect(92, 52, 30, 36)});
    QCOMPARE(absorbSpots(spots, {QRect(300, 200, 10, 10)}, {}, kScale), std::optional<int>(1));
    QCOMPARE(spots.size(), 2);
}

void tst_AnimatedSpots::absorbRefusesBeyondLimits()
{
    const QVector<QRect> four{QRect(0, 0, 4, 4), QRect(300, 0, 4, 4), QRect(0, 200, 4, 4), QRect(300, 200, 4, 4)};
    auto spots = four;
    QVERIFY(!absorbSpots(spots, {QRect(150, 100, 10, 10)}, {}, kScale));
    QCOMPARE(spots, four);
    // 48 pt at this scale is the longest side a spot may reach by growing.
    QVector<QRect> wide{QRect(100, 100, 90, 20)};
    QVERIFY(!absorbSpots(wide, {QRect(188, 100, 20, 20)}, {}, kScale));
    QCOMPARE(wide, QVector<QRect>{QRect(100, 100, 90, 20)});
}

void tst_AnimatedSpots::spreadDifferenceIsNotASpot()
{
    const auto frame = page(400, 300);
    auto changed = frame;
    for (int y = 40; y < 240; ++y) changed.setPixel(200, y, qRgb(1, 2, 3));
    QVERIFY(!spotDifference(frame, changed, {}, {}, kScale));
}

void tst_AnimatedSpots::sizeMismatch()
{
    QVERIFY(!spotDifference(page(400, 300), page(400, 301), {}, {}, kScale));
}

namespace {
constexpr int kViewWidth = 400;
constexpr int kViewHeight = 480;
constexpr int kStep = 100;
constexpr QRgb kPhase[] = {qRgb(200, 30, 30), qRgb(30, 30, 200)};

// Unique rows, as a page of text has.
QImage tallPage()
{
    QImage image(kViewWidth, 2000, QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const quint32 value = quint32(y * 2654435761U + x * 40503U);
            image.setPixel(x, y, qRgb(value & 255, (value >> 8) & 255, (value >> 16) & 255));
        }
    }
    return image;
}

QImage view(const QImage& doc, int offset) { return doc.copy(0, offset, kViewWidth, kViewHeight); }
} // namespace

void tst_AnimatedSpots::cleanScrollNeedsNothing()
{
    const auto doc = tallPage();
    const auto found = examineJoin(view(doc, 0), view(doc, kStep), {}, {}, {}, kScale);
    QVERIFY(found);
    QCOMPARE(found->shift, kStep);
    QVERIFY(found->spots.isEmpty());
}

void tst_AnimatedSpots::movingDotIsUnknownThenKnown()
{
    const QRect dot(300, 300, 20, 20);
    const auto before = view(dotted(tallPage(), dot, kPhase[0]), 0);
    const auto after = view(dotted(tallPage(), dot, kPhase[1]), kStep);
    const QRect inAfter = dot.translated(0, -kStep).adjusted(-2, -2, 2, 2);
    const auto unknown = examineJoin(before, after, {}, {}, {}, kScale);
    QVERIFY(unknown);
    QCOMPARE(unknown->shift, kStep);
    QCOMPARE(unknown->spots.size(), 1);
    QCOMPARE(unknown->spots.first().rect, inAfter);
    QVERIFY(!unknown->spots.first().known);

    const auto carried = examineJoin(before, after, {dot.adjusted(-2, -2, 2, 2)}, {}, {}, kScale);
    QVERIFY(carried);
    QVERIFY(carried->spots.first().known);
    const auto onFrame = examineJoin(before, after, {}, {inAfter}, {}, kScale);
    QVERIFY(onFrame);
    QVERIFY(onFrame->spots.first().known);
}

void tst_AnimatedSpots::dotInFixedHeader()
{
    const auto doc = tallPage();
    const QRect header(0, 0, kViewWidth, 40);
    const QRect dot(50, 10, 16, 16);
    const auto bar = page(kViewWidth, 40);
    const auto frameAt = [&](int offset, int phase) {
        auto frame = view(doc, offset);
        for (int y = 0; y < header.height(); ++y)
            for (int x = 0; x < header.width(); ++x) frame.setPixel(x, y, bar.pixel(x, y));
        return dotted(frame, dot, kPhase[phase]);
    };
    const QRect padded = dot.adjusted(-2, -2, 2, 2);
    const auto found = examineJoin(frameAt(0, 0), frameAt(kStep, 1), {padded}, {}, {}, kScale);
    QVERIFY(found);
    QCOMPARE(found->shift, kStep);
    QCOMPARE(found->spots.size(), 1);
    QCOMPARE(found->spots.first().rect, padded);
    QVERIFY(found->spots.first().known);
}

void tst_AnimatedSpots::dotOnlyInNewRows()
{
    // Below the first viewport: the second frame's new rows have no earlier copy.
    const QRect dot(300, kViewHeight + 50, 20, 20);
    const auto found = examineJoin(view(tallPage(), 0), view(dotted(tallPage(), dot), kStep), {}, {}, {}, kScale);
    QVERIFY(found);
    QVERIFY(found->spots.isEmpty());
}

void tst_AnimatedSpots::tooLargeIsRejected()
{
    const QRect block(100, 250, 100, 100);
    QVERIFY(!examineJoin(view(tallPage(), 0), view(dotted(tallPage(), block), kStep), {}, {}, {}, 1));
}

void tst_AnimatedSpots::noShiftIsRejected()
{
    QVERIFY(!examineJoin(view(tallPage(), 0), page(kViewWidth, kViewHeight), {}, {}, {}, kScale));
}

void tst_AnimatedSpots::freezeCopiesTheEarlierState()
{
    const QRect dot(300, 300, 20, 20);
    const auto before = view(dotted(tallPage(), dot, kPhase[0]), 0);
    const auto after = view(dotted(tallPage(), dot, kPhase[1]), kStep);
    const QRect rect = dot.translated(0, -kStep).adjusted(-2, -2, 2, 2);
    const auto frozen = freezeSpots(before, after, {rect}, {false}, kStep, after.rect());
    QCOMPARE(frozen.copy(rect), before.copy(rect.translated(0, kStep)));
    // Nothing else changes, so the frozen frame is the clean scroll of the earlier one.
    QCOMPARE(frozen, view(dotted(tallPage(), dot, kPhase[0]), kStep));
}

void tst_AnimatedSpots::freezeInPlace()
{
    const QRect rect(48, 8, 20, 20);
    const auto before = dotted(view(tallPage(), 0), rect, kPhase[0]);
    const auto after = dotted(view(tallPage(), kStep), rect, kPhase[1]);
    const auto frozen = freezeSpots(before, after, {rect}, {true}, kStep, after.rect());
    QCOMPARE(frozen.copy(rect), before.copy(rect));
    QCOMPARE(frozen, dotted(view(tallPage(), kStep), rect, kPhase[0]));
}

void tst_AnimatedSpots::freezeOnlyOverlappingBodyRows()
{
    constexpr int bar = 40;
    const auto before = view(tallPage(), 0);
    const auto after = view(tallPage(), kStep);
    const auto body = after.rect().adjusted(0, bar, 0, -bar);
    const QRect overlap = body & body.translated(0, -kStep);
    const QRect padded(100, overlap.bottom() - 1, 16, 4);
    const auto changed = dotted(after, padded);
    const auto frozen = freezeSpots(before, changed, {padded}, {false}, kStep, body);
    QCOMPARE(frozen, dotted(after, padded.adjusted(0, 2, 0, 0)));
}

void tst_AnimatedSpots::carryMovesBodySpotsAndKeepsBandSpots()
{
    const QSize frame(kViewWidth, kViewHeight);
    const QRect inHeader(50, 10, 20, 20);
    const QRect inBody(300, 300, 24, 24);
    const QRect leaving(300, 50, 24, 24);
    constexpr int header = 40;
    const QRect behindHeader(100, kStep, 24, 24);
    const QRect halfLeaving(100, kStep + header - 10, 24, 24);
    const auto carried = carrySpots({inHeader, inBody, leaving, behindHeader, halfLeaving},
                                    kStep, header, kViewHeight, frame);
    QCOMPARE(carried, (QVector<QRect>{inHeader, inBody.translated(0, -kStep), QRect(100, header, 24, 14)}));
    QCOMPARE(carrySpots(carried, kStep, header, kViewHeight, frame),
             (QVector<QRect>{inHeader, inBody.translated(0, -2 * kStep)}));
}

void tst_AnimatedSpots::freezeSkipsMaskedSource()
{
    // The previous frame's bottom corner is masked, as a rounded window has it.
    const QRect corner(0, kViewHeight - 20, 20, 20);
    auto before = view(tallPage(), 0);
    for (int y = corner.top(); y <= corner.bottom(); ++y)
        for (int x = corner.left(); x <= corner.right(); ++x) before.setPixel(x, y, qRgba(0, 0, 0, 0));
    const auto after = view(tallPage(), kStep);
    const QRect rect = QRect(4, kViewHeight - 30, 24, 24).translated(0, -kStep);
    const auto frozen = freezeSpots(before, after, {rect}, {false}, kStep, after.rect());
    QCOMPARE(frozen, after);
}

void tst_AnimatedSpots::absorbRefusesOversizedNewSpot()
{
    QVector<QRect> spots;
    QVERIFY(!absorbSpots(spots, {QRect(10, 10, 97, 20)}, {}, kScale));
    QVERIFY(spots.isEmpty());
    QCOMPARE(absorbSpots(spots, {QRect(10, 10, 96, 20)}, {}, kScale), std::optional<int>(1));
}

void tst_AnimatedSpots::changeWhereMovingSpotWasIsUnknown()
{
    // A dot that travels with the page, and a real change of the page at
    // the place the dot has left.
    const QRect dot(300, 300, 20, 20);
    const QRect padded = dot.adjusted(-2, -2, 2, 2);
    const auto before = view(dotted(tallPage(), dot, kPhase[0]), 0);
    const auto after = dotted(view(dotted(tallPage(), dot, kPhase[1]), kStep), QRect(304, 304, 8, 8), qRgb(0, 255, 0));
    const auto found = examineJoin(before, after, {padded}, {}, {}, kScale, JoinBands{});
    QVERIFY(found);
    QCOMPARE(found->spots.size(), 2);
    QCOMPARE(found->spots[0].rect, padded.translated(0, -kStep));
    QVERIFY(found->spots[0].known);
    QCOMPARE(found->spots[1].rect, QRect(302, 302, 12, 12));
    QVERIFY(!found->spots[1].known);
    // The same evidence cannot explain both positions on the first join.
    const auto first = examineJoin(before, after, {padded}, {}, {}, kScale);
    QVERIFY(first);
    QCOMPARE(first->spots.size(), 2);
    QVERIFY(first->spots[0].known);
    QVERIFY(!first->spots[1].known);
}

void tst_AnimatedSpots::adjacentChangeNeedsEvidence()
{
    const auto doc = tallPage();
    const QRect dot(100, 230, 16, 16);
    const QRect number(120, 130, 8, 12);
    const auto before = dotted(view(doc, 0), dot, kPhase[0]);
    const auto after = dotted(dotted(view(doc, kStep), dot.translated(0, -kStep), kPhase[1]), number);
    const auto found = examineJoin(before, after, {dot.adjusted(-2, -2, 2, 2)}, {}, {}, kScale, JoinBands{});
    QVERIFY(found);
    QCOMPARE(found->spots.size(), 2);
    QVERIFY(found->spots[0].known);
    QVERIFY(!found->spots[0].rect.intersects(number));
    QVERIFY(!found->spots[1].known);
    QVERIFY(found->spots[1].rect.contains(number));
}

void tst_AnimatedSpots::floatingSpotCannotTravel_data()
{
    QTest::addColumn<int>("row");
    QTest::newRow("new-rows") << 430;
    QTest::newRow("overlap") << 200;
}

void tst_AnimatedSpots::floatingSpotCannotTravel()
{
    QFETCH(int, row);
    const auto doc = tallPage();
    const QRect button(100, row, 20, 20);
    const auto before = dotted(view(doc, 0), button);
    const auto after = dotted(view(doc, kStep), button);
    const auto found = examineJoin(before, after, {button.adjusted(-2, -2, 2, 2)}, {}, {}, kScale, JoinBands{});
    QVERIFY(found && found->floating && found->spots.isEmpty());
}

void tst_AnimatedSpots::probedFloatingSpotCannotTravel()
{
    const auto doc = tallPage();
    const QRect button(100, 200, 20, 20);
    const QRect padded = button.adjusted(-2, -2, 2, 2);
    const auto before = dotted(view(doc, 0), button, kPhase[0]);
    const auto after = dotted(view(doc, kStep), button, kPhase[1]);
    // A pulse at the old position alone cannot verify the shifted copy.
    const auto found = examineJoin(before, after, {padded}, {padded}, {}, kScale, JoinBands{});
    QVERIFY(found && found->floating && found->spots.isEmpty());
}

void tst_AnimatedSpots::partiallyVisibleSpotKeepsNewPixels()
{
    const auto doc = tallPage();
    const QRect dot(100, kViewHeight - 10, 20, 20);
    const auto before = view(dotted(doc, dot, kPhase[0]), 0);
    const auto after = view(dotted(doc, dot, kPhase[1]), kStep);
    const auto moved = dot.translated(0, -kStep);
    const auto frozen = freezeSpots(before, after, {moved}, {false}, kStep, after.rect());
    QCOMPARE(frozen, dotted(after, moved.intersected(after.rect().translated(0, -kStep)), kPhase[0]));
}

void tst_AnimatedSpots::dotThatBlinksOffIsFound_data()
{
    QTest::addColumn<int>("row");
    QTest::newRow("overlap") << 300;
    QTest::newRow("new-rows") << 430;
}

void tst_AnimatedSpots::dotThatBlinksOffIsFound()
{
    QFETCH(int, row);
    // A blank margin: the place the dot moves to showed the same blank before.
    auto doc = tallPage();
    for (int y = 0; y < doc.height(); ++y)
        for (int x = 280; x < 340; ++x) doc.setPixel(x, y, qRgb(255, 255, 255));
    const QRect dot(300, row, 20, 20);
    const QRect padded = dot.adjusted(-2, -2, 2, 2);
    const auto before = view(dotted(doc, dot), 0);
    const auto after = view(doc, kStep);
    for (const bool joined : {false, true}) {
        const auto found = examineJoin(before, after, {padded}, {}, {}, kScale,
                                       joined ? std::make_optional(JoinBands{}) : std::nullopt);
        QVERIFY(found);
        QCOMPARE(found->spots.size(), 1);
        QCOMPARE(found->spots.first().rect, padded.translated(0, -kStep));
        QVERIFY(found->spots.first().known);
    }
    // A pre-scroll sample of the off phase also matches the exposed
    // background. The old location agrees with the travelling page.
    const auto off = examineJoin(before, after, {padded}, {}, {}, kScale, JoinBands{},
                                 {{padded, after.copy(padded)}});
    QVERIFY(off && !off->floating);
    QCOMPARE(off->spots.size(), 1);
    QVERIFY(off->spots.first().known);

    // Nothing is known about it: the blank is then explained as fixed.
    const auto unknown = examineJoin(before, after, {}, {}, {}, kScale, JoinBands{});
    QVERIFY(unknown);
    QVERIFY(unknown->spots.isEmpty());
}

void tst_AnimatedSpots::changingBandIsNotExamined()
{
    const auto doc = tallPage();
    constexpr int bar = 40;
    constexpr int shade = 4;
    const QRect dot(300, 300, 20, 20);
    const auto frameAt = [&](int offset, int phase) {
        auto frame = view(dotted(doc, dot, kPhase[phase]), offset);
        // The bar shows another label in every frame and shades the rows below.
        for (int y = 0; y < bar + shade; ++y)
            for (int x = 0; x < kViewWidth; ++x) frame.setPixel(x, y, qRgb(offset % 256, x % 256, y));
        return frame;
    };
    const QVector<QRect> known{dot.adjusted(-2, -2, 2, 2)};
    QVERIFY(!examineJoin(frameAt(0, 0), frameAt(kStep, 1), known, {}, {}, kScale));
    JoinBands bands;
    bands.leading = bar;
    bands.leadingShade = shade;
    bands.changing = true;
    const auto found = examineJoin(frameAt(0, 0), frameAt(kStep, 1), known, {}, {}, kScale, bands);
    QVERIFY(found);
    QCOMPARE(found->spots.size(), 1);
    QVERIFY(found->spots.first().known);
    // A band that must stay as it is still counts.
    bands.changing = false;
    QVERIFY(!examineJoin(frameAt(0, 0), frameAt(kStep, 1), known, {}, {}, kScale, bands));
}

void tst_AnimatedSpots::expectedPlacesOfCarriedSpots()
{
    const QRect inHeader(50, 10, 20, 20);
    const QRect inBody(300, 300, 24, 24);
    const auto before = view(tallPage(), 0);
    const auto after = view(tallPage(), kStep);
    const auto first = examineJoin(before, after, {inHeader, inBody}, {}, {}, kScale);
    QVERIFY(first);
    QCOMPARE(first->expected, (QVector<QRect>{inBody.translated(0, -kStep)}));
    JoinBands bands;
    bands.leading = 40;
    bands.changing = true;
    const auto later = examineJoin(before, after, {inHeader, inBody}, {}, {}, kScale, bands);
    QVERIFY(later);
    QCOMPARE(later->expected, (QVector<QRect>{inHeader, inBody.translated(0, -kStep)}));
}

QTEST_GUILESS_MAIN(tst_AnimatedSpots)
#include "tst_AnimatedSpots.moc"
