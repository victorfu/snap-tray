#include "ManualScrollReplay.h"

#include <QColorSpace>
#include <QDir>
#include <QPainter>
#include <QTest>

#include <algorithm>
#include <limits>

using namespace snaptray::scrollcapture;

namespace {
constexpr int kPageHeight = 400;
constexpr int kChatHeight = 539;
constexpr int kHeaderHeight = 80;
constexpr int kHeaderGray = 181;
enum class RepaintRisk { NoOffset, Reflow, Seam, Blank, WrongOffset, Gap };
enum class Surface { Page, Header, Chat };

ScrollPosition measured(double offset)
{
    ScrollPosition sample;
    sample.offset = offset;
    return sample;
}

QImage numberedPage()
{
    QImage page(640, 1400, QImage::Format_RGB32);
    for (int y = 0; y < page.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(page.scanLine(y));
        std::fill_n(line, page.width(), qRgb(y & 255, y >> 8, 0));
    }
    return page;
}

QImage viewport(const QImage& source, int top, int height, int header)
{
    auto frame = source.copy(0, top, source.width(), height);
    for (int y = 0; y < header; ++y) {
        auto* line = reinterpret_cast<QRgb*>(frame.scanLine(y));
        std::fill_n(line, frame.width(), qRgb(kHeaderGray, kHeaderGray, kHeaderGray));
    }
    return frame;
}
}

class tst_ManualReplay : public QObject
{
    Q_OBJECT
private slots:
    void replay_data();
    void replay();
    void crossesGapWithoutExactStop();
    void rejectsChangedOverlap();
    void dynamicContent_data();
    void dynamicContent();
    void roundedBrowser_data();
    void roundedBrowser();
    void browserColorSpace();
    void browserOverlay();
    void browserPlayingMedia();
    void browserCrossingCards();
    void browserCompositorTiles();
    void manualHome();
    void fixedBandBudget();
    void sidebarPaint();
    void stickyRailTransition();
    void browserFrozenCardEdge();
    void browserColumnAgreement();
    void browserComposer();
    void browserLateThumbnail();
    void streamingUpdates();
    void unsafeRepaint_data();
    void unsafeRepaint();
    void sparseRepaintKeepsOriginalAnchor();
    void latePaintNeedsIndependentConfirmation_data();
    void latePaintNeedsIndependentConfirmation();
    void rejectsRepeatedRows();
    void blankTail_data();
    void blankTail();
    void blankInterior();
    void repeatedParagraphs();
    void measuredGapRequiresCorrectPosition();
    void rejectsInvalidMeasurement();
    void growingDocumentStopsAtBudget();
    void fixedSidebar_data();
    void fixedSidebar();
    void fixedBands_data();
    void fixedBands();
    void plainMarginRemainsInDocument();
    void manualThumbnail();
    void preservesPrefixAtLimit();
    void missedFrameBudget();
    void sweep();
};

void tst_ManualReplay::replay_data()
{
    QTest::addColumn<int>("scale");
    QTest::addColumn<Surface>("surface");
    QTest::addColumn<QList<int>>("positions");
    QTest::addColumn<QList<int>>("misses");
    QTest::addColumn<int>("lastVerified");
    QTest::addColumn<bool>("gap");
    for (int scale : {1, 2}) {
        const auto add = [scale](const char* name, Surface surface, QList<int> positions,
                                 QList<int> misses, int lastVerified, bool gap) {
            QTest::addRow("%s-%dx", name, scale)
                << scale << surface << positions << misses << lastVerified << gap;
        };
        // Eight cases with undetected wrong rows at both scales in the original experiment.
        add("past341", Surface::Page, {0, 341, 682}, {}, 682, false);
        add("gap-stop", Surface::Page, {0, 80, 560, 640}, {2, 3}, 80, true);
        add("gap-return", Surface::Page, {0, 80, 560, 160, 240, 320, 400, 480, 560}, {2}, 560, false);
        add("gap-short-return", Surface::Page, {0, 80, 560, 520, 480}, {2, 3, 4}, 80, true);
        add("gap-resume-short", Surface::Page, {0, 80, 560, 160, 240}, {2}, 240, true);
        add("gap-return-same", Surface::Page, {0, 80, 560, 80}, {2}, 80, true);
        add("pinned-fast", Surface::Header, {0, 320, 640, 960}, {1, 2, 3}, 0, true);
        add("pinned-skip", Surface::Header, {0, 330, 660, 990}, {1, 2, 3}, 0, true);

        add("near-half", Surface::Page, {0, 199, 400, 603, 816}, {}, 816, false);
        add("limit340", Surface::Page, {0, 340, 680}, {}, 680, false);
        add("mixed", Surface::Page, {0, 7, 55, 163, 334, 512, 490, 405, 550, 812}, {}, 812, false);
        add("pinned-normal", Surface::Header, {0, 80, 160, 240, 320, 400}, {}, 400, false);
        add("back-and-forth", Surface::Page, {0, 240, 480, 240, 0, 240, 480, 720}, {}, 720, false);
        add("chat-gap", Surface::Chat, {0, 639}, {1}, 0, true);
        add("chat-return", Surface::Chat, {0, 639, 160, 320, 480, 639}, {1}, 639, false);
    }
}

void tst_ManualReplay::replay()
{
    QFETCH(int, scale);
    QFETCH(Surface, surface);
    QFETCH(QList<int>, positions);
    QFETCH(QList<int>, misses);
    QFETCH(int, lastVerified);
    QFETCH(bool, gap);
    const QDir fixtures(QFINDTESTDATA("fixtures/scrollsnap"));
    const QString file = surface == Surface::Chat ? "conversation-normal-%1x-expected.png" : "document-%1x.png";
    const auto source = QImage(fixtures.filePath(file.arg(scale))).convertToFormat(QImage::Format_RGB32);
    QVERIFY(!source.isNull());
    const int height = (surface == Surface::Chat ? kChatHeight : kPageHeight) * scale;
    const int header = surface == Surface::Header ? kHeaderHeight * scale : 0;
    ManualScrollReplay replay;
    int anchor = 0;
    int extent = 0;
    int furthestSeen = 0;
    using Result = ManualScrollReplay::Result;
    for (int i = 0; i < positions.size(); ++i) {
        const int top = positions[i] * scale;
        const auto frame = viewport(source, top, height, header);
        const auto actual = replay.observe(frame);
        QVERIFY(replay.fixedSidebar().isEmpty());
        const auto expected = !i ? Result::Started
            : misses.contains(i) ? Result::NeedOverlap
            : top == anchor ? Result::Unchanged
            : top > extent ? Result::Advanced : Result::Revisited;
        QCOMPARE(actual, expected);
        if (!misses.contains(i)) {
            anchor = top;
            extent = qMax(extent, top);
        }
        furthestSeen = qMax(furthestSeen, top);
        QCOMPARE(replay.hasGap(), extent < furthestSeen);
        QCOMPARE(replay.position(), anchor);
        QCOMPARE(replay.height(), height + extent);
        QCOMPARE(replay.prefix(), viewport(source, 0, height + extent, header));
    }
    QCOMPARE(replay.hasGap(), gap);
    QCOMPARE(replay.height(), height + lastVerified * scale);
}

void tst_ManualReplay::crossesGapWithoutExactStop()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    using Result = ManualScrollReplay::Result;
    ManualScrollReplay replay;
    const auto feed = [&](int top) { return replay.observe(viewport(page, top, kPageHeight, 0)); };
    QCOMPARE(feed(0), Result::Started);
    QCOMPARE(feed(600), Result::NeedOverlap);
    QCOMPARE(feed(700), Result::NeedOverlap);
    QCOMPARE(feed(200), Result::Advanced);
    QCOMPARE(feed(400), Result::Advanced);
    QCOMPARE(feed(650), Result::Advanced);
    QVERIFY(replay.hasGap());
    QCOMPARE(feed(720), Result::Advanced);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.prefix(), viewport(page, 0, 720 + kPageHeight, 0).convertToFormat(QImage::Format_RGB32));
}

void tst_ManualReplay::rejectsChangedOverlap()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    using Result = ManualScrollReplay::Result;
    ManualScrollReplay replay;
    const auto first = viewport(page, 0, kPageHeight, 0);
    QCOMPARE(replay.observe(first), Result::Started);
    QCOMPARE(replay.observe(viewport(page, 100, kPageHeight, 0)), Result::Advanced);
    const auto saved = replay.prefix();
    QCOMPARE(replay.observe(first), Result::Revisited);
    auto changed = viewport(page, 200, kPageHeight, 0);
    // Outside the current anchor's overlap, but already in the committed prefix.
    changed.setPixel(0, 250, qRgb(255, 0, 0));
    QCOMPARE(replay.observe(changed), Result::NeedOverlap);
    QCOMPARE(replay.position(), 0);
    QCOMPARE(replay.prefix(), saved);
    QCOMPARE(replay.observe(viewport(page, 200, kPageHeight, 0)), Result::Advanced);
    QVERIFY(replay.hasGap());
}

void tst_ManualReplay::dynamicContent_data()
{
    QTest::addColumn<QRect>("area");
    QTest::addColumn<bool>("refresh");
    QTest::addRow("gif-starts-during-scroll") << QRect(85, 130, 180, 80) << false;
    QTest::addRow("video") << QRect(50, 130, 230, 100) << true;
    QTest::addRow("caret") << QRect(130, 130, 1, 16) << true;
    QTest::addRow("carousel") << QRect(20, 130, 350, 60) << true;
}

void tst_ManualReplay::dynamicContent()
{
    QFETCH(QRect, area);
    QFETCH(bool, refresh);
    using Result = ManualScrollReplay::Result;
    ManualScrollReplay replay;
    QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    page = page.convertToFormat(QImage::Format_RGB32);
    const auto sample = [&](int top, QColor color) {
        QPainter(&page).fillRect(area, color);
        return replay.observe(viewport(page, top, kPageHeight, 0), measured(top));
    };
    QCOMPARE(sample(0, Qt::black), Result::Started);
    if (refresh) QCOMPARE(sample(0, Qt::red), Result::Refreshed);
    const auto reference = page;
    QCOMPARE(sample(60, Qt::green), Result::Advanced);
    QCOMPARE(sample(140, Qt::blue), Result::Advanced);
    // A partial view must not repaint just the bottom of the object.
    QCOMPARE(sample(140, Qt::yellow), Result::Unchanged);
    QCOMPARE(sample(250, Qt::white), Result::Advanced);
    QCOMPARE(replay.prefix(), viewport(reference, 0, 250 + kPageHeight, 0));
    QVERIFY(replay.hasDynamicContent());
    QVERIFY(!replay.hasGap());
}

void tst_ManualReplay::roundedBrowser_data()
{
    QTest::addColumn<qreal>("scale");
    QTest::newRow("125") << 1.25;
    QTest::newRow("150") << 1.5;
}

void tst_ManualReplay::roundedBrowser()
{
    QFETCH(qreal, scale);
    using Result = ManualScrollReplay::Result;
    auto page = numberedPage().convertToFormat(QImage::Format_ARGB32);
    page.setDevicePixelRatio(scale);
    const int radius = qRound(8 * scale);
    const auto mask = [radius](QImage& image) {
        for (int y = 0; y < radius; ++y) {
            for (int x = 0; x < radius; ++x) {
                image.setPixel(x, y, 0);
                image.setPixel(x, image.height() - y - 1, 0);
            }
        }
    };
    const auto sample = [&](ManualScrollReplay& replay, int y, bool changed = false) {
        auto frame = page.copy(0, y, page.width(), kPageHeight);
        mask(frame);
        if (changed) frame.setPixel(0, radius, qRgb(255, 255, 255));
        return replay.observeRoundedBrowser(frame.copy(radius, 0, page.width() - radius, kPageHeight),
            measured(y / scale), frame.copy(0, 0, radius, kPageHeight), radius, radius);
    };
    ManualScrollReplay replay;
    QCOMPARE(sample(replay, 0), Result::Started);
    QCOMPARE(sample(replay, 200), Result::Advanced);
    const auto before = replay.prefix();
    QCOMPARE(sample(replay, 900), Result::NeedOverlap);
    QCOMPARE(sample(replay, 100), Result::Revisited);
    QCOMPARE(replay.prefix(), before);
    for (int y : {300, 500, 700, 900, 1000})
        QCOMPARE(sample(replay, y), Result::Advanced);
    auto expected = page.copy();
    mask(expected);
    QCOMPARE(replay.prefix(), expected);

    // No guessed columns after a single conflicting pixel or a budget hit.
    for (bool conflict : {true, false}) {
        ManualScrollReplay fallback(qint64(page.width() - (conflict ? 0 : radius)) * 600);
        QCOMPARE(sample(fallback, 0), Result::Started);
        QCOMPARE(sample(fallback, 200, conflict), Result::Advanced);
        QCOMPARE(fallback.prefix(), page.copy(radius, 0, page.width() - radius, 600)
                                        .convertToFormat(QImage::Format_RGB32));
    }
}

void tst_ManualReplay::browserColorSpace()
{
    using Result = ManualScrollReplay::Result;
    QImage seed(100, kPageHeight, QImage::Format_RGB32);
    seed.fill(Qt::white);
    seed.setColorSpace(QColorSpace::SRgb);
    auto playback = seed.convertedToColorSpace(QColorSpace::DisplayP3);
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(seed), Result::Started);
    QCOMPARE(replay.observeLive(playback), Result::InvalidFrame);
    QCOMPARE(replay.observeBrowser(playback), Result::Unchanged);
    QCOMPARE(replay.prefix().colorSpace(), seed.colorSpace());
    playback.setColorSpace({});
    QCOMPARE(replay.observeBrowser(playback), Result::InvalidFrame);
}

void tst_ManualReplay::browserOverlay()
{
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                          .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    const auto view = [&](int top) { return page.copy(0, top, page.width(), kPageHeight); };
    auto hovered = view(100);
    QPainter(&hovered).fillRect(20, 42, 160, 40, Qt::red);
    ManualScrollReplay strict;
    QCOMPARE(strict.observeLive(view(0)), Result::Started);
    QCOMPARE(strict.observeLive(hovered), Result::NeedOverlap);

    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0), measured(0)), Result::Started);
    QCOMPARE(replay.observeBrowser(hovered, measured(85)), Result::NeedOverlap);
    auto torn = hovered;
    torn.setPixelColor(10, kPageHeight - 101, Qt::red);
    QCOMPARE(replay.observeBrowser(torn), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), view(0));
    QCOMPARE(replay.observeBrowser(hovered), Result::Advanced);
    QVERIFY(replay.hasDynamicContent());
    QCOMPARE(replay.observeBrowser(view(100)), Result::Unchanged);
    QCOMPARE(replay.observeBrowser(view(900)), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(view(0)), Result::Revisited);
    QCOMPARE(replay.observeBrowser(view(180)), Result::Advanced);
    QCOMPARE(replay.prefix(), page.copy(0, 0, page.width(), kPageHeight + 180));
}

void tst_ManualReplay::browserCrossingCards()
{
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                          .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    constexpr int step = 80;
    const auto seed = page.copy(0, 0, page.width(), kPageHeight);
    auto cards = page.copy(0, step, page.width(), kPageHeight);
    const int column = cards.width() / 8;
    QPainter paint(&cards);
    paint.fillRect(0, 25, 4 * column, 220, Qt::blue);
    paint.fillRect(5 * column, 50, cards.width() - 5 * column, 195, Qt::green);
    paint.end();

    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(seed), Result::Started);
    auto torn = cards;
    torn.setPixelColor(10, kPageHeight - step - 1, Qt::red);
    QCOMPARE(replay.observeBrowser(torn), Result::NeedOverlap);
    auto blocked = cards;
    QPainter(&blocked).fillRect(4 * column, 100, column, 130, Qt::red);
    QCOMPARE(replay.observeBrowser(blocked), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), seed);
    QCOMPARE(replay.observeBrowser(cards), Result::Advanced);
    QCOMPARE(replay.prefix(), page.copy(0, 0, page.width(), kPageHeight + step));
    QCOMPARE(replay.observeBrowser(page.copy(0, 900, page.width(), kPageHeight)), Result::NeedOverlap);

    // The first card is frozen in the canvas but still present in the
    // raw viewport when the next card starts playing across the seam.
    ManualScrollReplay crossing;
    QCOMPARE(crossing.observeBrowser(seed), Result::Started);
    auto first = page.copy(0, step, page.width(), kPageHeight);
    const auto preview = page.copy(0, 800, 3 * column, 160);
    QPainter(&first).drawImage(0, 60, preview);
    QCOMPARE(crossing.observeBrowser(first), Result::Advanced);
    auto second = page.copy(0, step + 60, page.width(), kPageHeight);
    QPainter(&second).drawImage(0, 0, preview);
    QPainter(&second).fillRect(0, 180, 3 * column, 220, Qt::blue);
    auto damaged = second;
    damaged.setPixelColor(5, 166, Qt::red);
    QCOMPARE(crossing.observeBrowser(damaged), Result::NeedOverlap);
    QCOMPARE(crossing.observeBrowser(second), Result::Advanced);
    auto expected = page.copy(0, 0, page.width(), kPageHeight + step + 60);
    QPainter(&expected).fillRect(0, step + 60 + 180, 3 * column, 220, Qt::blue);
    QCOMPARE(crossing.prefix(), expected);
}

void tst_ManualReplay::manualHome()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    ManualScrollReplay replay;
    for (int top : {0, 200, 400, 600})
        QCOMPARE(replay.observeLive(viewport(page, top, kPageHeight, kHeaderHeight), measured(top)),
                 top ? Result::Advanced : Result::Started);
    const auto saved = replay.prefix();
    auto home = viewport(page, 0, kPageHeight, kHeaderHeight);
    auto changed = home;
    changed.setPixelColor(10, 220, Qt::red);
    QCOMPARE(replay.observeLive(changed, measured(0)), Result::NeedOverlap);
    QCOMPARE(replay.observeLive(home, measured(0)), Result::Revisited);
    QCOMPARE(replay.position(), 0);
    QCOMPARE(replay.prefix(), saved);
}

void tst_ManualReplay::fixedBandBudget()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    ManualScrollReplay replay(page.width() * 600);
    const auto sample = [&](int y) {
        return replay.observeLive(viewport(page, y, kPageHeight, kHeaderHeight), measured(y));
    };
    QCOMPARE(sample(0), Result::Started);
    QCOMPARE(sample(100), Result::Advanced);
    QCOMPARE(sample(400), Result::NeedOverlap);
    QCOMPARE(sample(200), Result::Advanced);
    QCOMPARE(replay.height(), 600);
}

void tst_ManualReplay::stickyRailTransition()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    constexpr int cut = 460;
    const auto view = [&](int top) {
        auto image = viewport(page, top, kPageHeight, 0);
        QPainter p(&image);
        p.fillRect(cut, 0, 180, kPageHeight, Qt::white);
        // The rail reaches its sticky threshold halfway through the second step.
        for (int y = 130; y < 365; ++y)
            p.fillRect(cut + 20, y - qMin(top, 90), 120, 1, QColor(20, y % 256, 60));
        if (top >= 180) p.fillRect(0, 0, image.width(), 24, Qt::darkBlue);
        p.end();
        return image;
    };
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0), measured(0)), Result::Started);
    QCOMPARE(replay.observeBrowser(view(60), measured(60)), Result::Advanced);
    auto broken = view(120);
    broken.setPixelColor(100, 330, Qt::red);
    QCOMPARE(replay.observeBrowser(broken, measured(120)), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(view(120), measured(120)), Result::Advanced);
    QCOMPARE(replay.observeBrowser(view(180), measured(180)), Result::Advanced);
    QCOMPARE(replay.observeBrowser(view(240), measured(240)), Result::Advanced);
    const auto saved = replay.prefix();
    QCOMPARE(saved.copy(0, 0, cut, saved.height()), page.copy(0, 0, cut, 640));
    QCOMPARE(saved.copy(cut, 0, 180, kPageHeight), view(0).copy(cut, 0, 180, kPageHeight));
    QCOMPARE(replay.observeBrowser(view(180), measured(180)), Result::Revisited);
    QCOMPARE(replay.observeBrowser(view(120), measured(120)), Result::Revisited);
    QCOMPARE(replay.prefix(), saved);
}

void tst_ManualReplay::sidebarPaint()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    auto seed = viewport(page, 0, kPageHeight, 0);
    QPainter(&seed).fillRect(550, 0, 90, kPageHeight, Qt::blue);
    for (int y = 5; y < kPageHeight; y += 10)
        QPainter(&seed).fillRect(570, y, 30, 4, Qt::yellow);
    auto paint = seed;
    QPainter(&paint).fillRect(40, 100, 100, 80, Qt::red);
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(seed), Result::Started);
    QCOMPARE(replay.observeBrowser(paint), Result::Refreshed);
    QCOMPARE(replay.prefix(), paint);
    QVERIFY(replay.fixedSidebar().isEmpty());
}

void tst_ManualReplay::browserCompositorTiles()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    constexpr int step = 80;
    const auto view = [&](int y) { return page.copy(0, y, page.width(), kPageHeight); };
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0), measured(0)), Result::Started);
    auto mixed = view(step);
    QPainter(&mixed).drawImage(0, 300, view(0), 0, 300, page.width(), 100);
    auto first = replay;
    for (int i = 0; i < 2; ++i) {
        QCOMPARE(first.observeBrowser(mixed, measured(step)), Result::NeedOverlap);
        QCOMPARE(first.prefix(), view(0));
    }
    QCOMPARE(first.observeBrowser(view(step), measured(step)), Result::Advanced);
    QCOMPARE(first.prefix(), page.copy(0, 0, page.width(), kPageHeight + step));

    auto fixed = replay;
    QCOMPARE(fixed.observeBrowser(mixed), Result::NeedOverlap);
    QVERIFY(fixed.awaitingBrowserRepaint());
    auto confirmed = view(2 * step);
    QPainter(&confirmed).drawImage(0, 300, view(0), 0, 300, page.width(), 100);
    QCOMPARE(fixed.observeBrowser(confirmed), Result::Advanced);
    QCOMPARE(fixed.fixedFooterHeight(), 100);
    auto expected = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&expected).drawImage(0, 300 + 2 * step, view(0), 0, 300, page.width(), 100);
    QCOMPARE(fixed.prefix(), expected);
    QVERIFY(!fixed.awaitingBrowserRepaint());

    auto hovered = view(step);
    QPainter(&hovered).fillRect(20, 20, 100, 30, Qt::blue);
    QCOMPARE(replay.observeBrowser(hovered), Result::Advanced);
    const auto prefix = replay.prefix();

    // The compositor presents the old upper tile above a scrolled lower
    // tile. The lower seam alone would advance to a mixed anchor.
    auto tiles = replay;
    auto partial = view(2 * step);
    QPainter(&partial).drawImage(0, 0, hovered, 0, 0, page.width(), 184);
    QCOMPARE(tiles.observeBrowser(partial), Result::NeedOverlap);
    QCOMPARE(tiles.observeBrowser(partial), Result::NeedOverlap);
    QCOMPARE(tiles.prefix(), prefix);
    QCOMPARE(tiles.position(), step);
    QCOMPARE(tiles.observeBrowser(view(2 * step)), Result::Advanced);
    QCOMPARE(tiles.prefix(), page.copy(0, 0, page.width(), kPageHeight + 2 * step));

    // A narrow animated strip reaches the seam. The document still
    // moves together on both sides. One damaged row is not an animation.
    auto animation = replay;
    auto edgeFrame = view(2 * step);
    constexpr int boundary = kPageHeight - step;
    QPainter(&edgeFrame).fillRect(420, boundary - 1, 180, 25, Qt::green);
    QCOMPARE(animation.observeBrowser(edgeFrame), Result::NeedOverlap);
    QCOMPARE(animation.prefix(), prefix);
    QPainter(&edgeFrame).fillRect(420, boundary - 2, 180, 1, Qt::green);
    QCOMPARE(animation.observeBrowser(edgeFrame), Result::Advanced);
    auto edgePage = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&edgePage).fillRect(420, 2 * step + boundary - 2, 180, 26, Qt::green);
    QCOMPARE(animation.prefix(), edgePage);
}

void tst_ManualReplay::browserFrozenCardEdge()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    constexpr int step = 80;
    const auto view = [&](int y) { return page.copy(0, y, page.width(), kPageHeight); };

    // The saved preview ends 12 rows before the next card. The raw
    // viewport proves the rest of the seam with the first card intact.
    ManualScrollReplay cards;
    QCOMPARE(cards.observeBrowser(view(0)), Result::Started);
    auto upper = view(step);
    QPainter(&upper).fillRect(0, step, 300, 140, Qt::red);
    QCOMPARE(cards.observeBrowser(upper), Result::Advanced);
    auto lower = view(2 * step);
    QPainter(&lower).fillRect(0, 0, 300, 140, Qt::red);
    QPainter(&lower).fillRect(0, 152, 300, 248, Qt::blue);
    auto brokenEdge = lower;
    brokenEdge.setPixelColor(10, 138, Qt::green);
    QCOMPARE(cards.observeBrowser(brokenEdge), Result::NeedOverlap);
    QCOMPARE(cards.observeBrowser(lower), Result::Advanced);
    auto joined = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&joined).fillRect(0, 2 * step + 152, 300, 248, Qt::blue);
    QCOMPARE(cards.prefix(), joined);
}

void tst_ManualReplay::browserColumnAgreement()
{
    using Result = ManualScrollReplay::Result;
    const auto page = numberedPage();
    constexpr int step = 80;
    const auto view = [&](int y) { return page.copy(0, y, page.width(), kPageHeight); };
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0), measured(0)), Result::Started);
    auto hovered = view(step);
    QPainter(&hovered).fillRect(20, 20, 100, 30, Qt::blue);
    QCOMPARE(replay.observeBrowser(hovered), Result::Advanced);
    const auto prefix = replay.prefix();

    // A progress line and a playing card change while the viewport rests.
    auto stationary = hovered;
    QPainter(&stationary).fillRect(0, 60, page.width(), 3, Qt::white);
    QPainter(&stationary).fillRect(5, 80, 300, 170, Qt::blue);
    QCOMPARE(replay.observeBrowser(stationary), Result::Unchanged);
    QCOMPARE(replay.prefix(), prefix);

    // Hover playback changes most rows, leaving three complete columns
    // stationary. A scrolling pane beside those columns must still veto.
    auto playback = hovered;
    QPainter(&playback).fillRect(0, 70, 400, 250, Qt::black);
    QCOMPARE(replay.observeBrowser(playback), Result::Unchanged);
    QCOMPARE(replay.observeBrowser(playback, measured(2 * step)), Result::NeedOverlap);
    auto split = hovered;
    QPainter(&split).drawImage(0, 0, view(2 * step), 0, 0, 400, kPageHeight);
    QCOMPARE(replay.observeBrowser(split), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), prefix);

    auto late = view(2 * step);
    QPainter(&late).fillRect(0, 0, page.width() / 2, 220, Qt::black);
    // A channel rounding difference near the seam keeps the existing
    // pixels, while an actual damaged pixel still vetoes the append.
    auto rounded = replay;
    auto noisy = late;
    constexpr int edge = kPageHeight - step - 12;
    noisy.setPixel(10, edge, late.pixel(10, edge) ^ 2u);
    QCOMPARE(rounded.observeBrowser(noisy), Result::NeedOverlap);
    QCOMPARE(rounded.prefix(), prefix);
    noisy.setPixel(10, edge, late.pixel(10, edge) ^ 1u);
    QCOMPARE(rounded.observeBrowser(noisy), Result::Advanced);
    QCOMPARE(rounded.prefix(), page.copy(0, 0, page.width(), kPageHeight + 2 * step));

    // An independent late thumbnail touches the old end of the image.
    // A different replacement on the next sample must restart confirmation.
    auto loading = replay;
    QPainter(&late).fillRect(0, 290, page.width(), 30, Qt::green);
    QCOMPARE(loading.observeBrowser(late), Result::NeedOverlap);
    QPainter(&late).fillRect(0, 290, page.width(), 30, Qt::red);
    QCOMPARE(loading.observeBrowser(late), Result::NeedOverlap);
    QCOMPARE(loading.prefix(), prefix);
    QCOMPARE(loading.observeBrowser(late), Result::Advanced);
    auto loaded = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&loaded).fillRect(0, 2 * step + 290, page.width(), 30, Qt::red);
    QCOMPARE(loading.prefix(), loaded);

    // Two cards change together. Only a narrow gap remains between them.
    auto crossing = view(2 * step);
    const int half = page.width() / 2;
    // Two cards in the same column leave the opposite side intact.
    auto aligned = replay;
    auto stacked = crossing;
    QPainter(&stacked).fillRect(half, 0, half, 140, Qt::red);
    QPainter(&stacked).fillRect(half, 160, half, 240, Qt::blue);
    QCOMPARE(aligned.observeBrowser(stacked), Result::Advanced);
    auto stackedPage = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&stackedPage).fillRect(half, 2 * step + 160, half, 240, Qt::blue);
    QCOMPARE(aligned.prefix(), stackedPage);

    QPainter(&crossing).fillRect(0, 0, half, 140, Qt::red);
    QPainter(&crossing).fillRect(half, 160, half, 240, Qt::blue);
    QCOMPARE(replay.observeBrowser(crossing, measured(step + 5)), Result::NeedOverlap);
    auto torn = crossing;
    QPainter(&torn).fillRect(0, 149, page.width(), 2, Qt::black);
    QCOMPARE(replay.observeBrowser(torn), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), prefix);
    QCOMPARE(replay.observeBrowser(crossing), Result::NeedOverlap);
    QVERIFY(replay.awaitingBrowserRepaint());
    QCOMPARE(replay.prefix(), prefix);
    // A wheel burst moves another step before confirmation. The two
    // samples must agree on displacement and on the intervening pixels.
    auto burst = replay;
    auto next = view(3 * step);
    QPainter(&next).drawImage(0, 0, crossing, 0, step, page.width(), kPageHeight - step);
    auto broken = burst;
    QCOMPARE(broken.observeBrowser(next, measured(3 * step + 1)), Result::NeedOverlap);
    QCOMPARE(broken.prefix(), prefix);
    QCOMPARE(burst.observeBrowser(next), Result::Advanced);
    QCOMPARE(burst.position(), 3 * step);
    auto continuous = page.copy(0, 0, page.width(), kPageHeight + 3 * step);
    QPainter(&continuous).fillRect(half, 2 * step + 160, half, 240, Qt::blue);
    QCOMPARE(burst.prefix(), continuous);

    QCOMPARE(replay.observeBrowser(crossing), Result::Advanced);
    QCOMPARE(replay.position(), 2 * step);
    auto expected = page.copy(0, 0, page.width(), kPageHeight + 2 * step);
    QPainter(&expected).fillRect(half, 2 * step + 160, half, 240, Qt::blue);
    QCOMPARE(replay.prefix(), expected);
    QCOMPARE(replay.observeBrowser(view(1000)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), expected);
}

void tst_ManualReplay::browserPlayingMedia()
{
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                          .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    const auto view = [&](int top) { return page.copy(0, top, page.width(), kPageHeight); };
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0), measured(0)), Result::Started);
    auto damaged = view(100);
    damaged.setPixelColor(10, 40, Qt::red);
    QCOMPARE(replay.observeBrowser(damaged), Result::NeedOverlap);
    auto playing = view(100);
    QPainter(&playing).fillRect(20, 210, 200, 180, Qt::blue);
    auto reflow = playing;
    QPainter(&reflow).fillRect(0, 250, page.width(), 20, Qt::red);
    QCOMPARE(replay.observeBrowser(reflow), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(playing, measured(90)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), view(0));
    QCOMPARE(replay.observeBrowser(playing), Result::Advanced);
    auto expected = page.copy(0, 0, page.width(), kPageHeight + 100);
    QPainter(&expected).fillRect(20, 310, 200, 180, Qt::blue);
    QCOMPARE(replay.prefix(), expected);
    QVERIFY(replay.hasDynamicContent());
    QCOMPARE(replay.observeBrowser(view(900)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), expected);
}

void tst_ManualReplay::browserLateThumbnail()
{
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                          .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    const auto view = [&](int top) { return page.copy(0, top, page.width(), kPageHeight); };
    ManualScrollReplay replay;
    auto loading = view(100);
    QPainter(&loading).fillRect(40, kPageHeight - 36, 300, 36, Qt::darkGray);
    QCOMPARE(replay.observeBrowser(view(0)), Result::Started);
    QCOMPARE(replay.observeBrowser(loading), Result::Advanced);
    const auto withPanel = [&](QImage image) {
        const int x = image.width() - 90;
        QPainter p(&image);
        p.fillRect(x, 0, 90, image.height(), Qt::blue);
        for (int y = 5; y < kPageHeight; y += 10)
            p.fillRect(x + 20, y, 30, 4, Qt::yellow);
        p.end();
        return image;
    };
    ManualScrollReplay panel;
    QCOMPARE(panel.observeBrowser(withPanel(view(0))), Result::Started);
    QCOMPARE(panel.observeBrowser(withPanel(loading)), Result::Advanced);
    QVERIFY(!panel.fixedSidebar().isEmpty());
    QCOMPARE(panel.observeBrowser(withPanel(view(100))), Result::NeedOverlap);
    QCOMPARE(panel.observeBrowser(withPanel(view(100))), Result::Refreshed);
    QCOMPARE(panel.prefix().copy(0, 0, page.width() - 90, kPageHeight + 100),
             page.copy(0, 0, page.width() - 90, kPageHeight + 100));

    // A fast jump may interrupt the second paint. The old anchor is
    // replaced during rewind. Only a confirmed return can repair the tail.
    auto past = replay;
    QCOMPARE(past.observeBrowser(view(0)), Result::Revisited);
    QCOMPARE(past.observeBrowser(view(140)), Result::NeedOverlap);
    QVERIFY(past.awaitingBrowserRepaint());
    QCOMPARE(past.prefix(), replay.prefix());
    QCOMPARE(past.observeBrowser(view(140)), Result::Advanced);
    QVERIFY(!past.awaitingBrowserRepaint());
    QCOMPARE(past.prefix(), page.copy(0, 0, page.width(), kPageHeight + 140));

    auto rewind = replay;
    QCOMPARE(rewind.observeBrowser(view(100)), Result::NeedOverlap);
    QCOMPARE(rewind.observeBrowser(view(900)), Result::NeedOverlap);
    QCOMPARE(rewind.observeBrowser(view(0)), Result::Revisited);
    QCOMPARE(rewind.observeBrowser(view(100)), Result::NeedOverlap);
    QCOMPARE(rewind.prefix(), replay.prefix());
    QCOMPARE(rewind.observeBrowser(view(100)), Result::Refreshed);
    QCOMPARE(rewind.prefix(), page.copy(0, 0, page.width(), kPageHeight + 100));
    QCOMPARE(rewind.observeBrowser(view(200)), Result::Advanced);

    const auto prefix = replay.prefix();
    QCOMPARE(replay.observeBrowser(view(100)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), prefix);
    QCOMPARE(replay.observeBrowser(view(900)), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(view(100)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), prefix);
    QCOMPARE(replay.observeBrowser(view(100)), Result::Refreshed);
    QCOMPARE(replay.prefix(), page.copy(0, 0, page.width(), kPageHeight + 100));
    QCOMPARE(replay.observeBrowser(view(200)), Result::Advanced);
    QCOMPARE(replay.prefix(), page.copy(0, 0, page.width(), kPageHeight + 200));

    // A card starts playing just as two thumbnails load at the bottom.
    // Preserve the earlier card and replace only the last append.
    auto next = view(300);
    QPainter(&next).fillRect(5, kPageHeight - 36, page.width() - 10, 36, Qt::darkGray);
    QCOMPARE(replay.observeBrowser(next), Result::Advanced);
    auto playing = view(300);
    QPainter(&playing).fillRect(20, 160, 170, 155, Qt::blue);
    QCOMPARE(replay.observeBrowser(playing), Result::NeedOverlap);
    QPainter(&playing).fillRect(20, 160, 170, 155, Qt::green);
    QCOMPARE(replay.observeBrowser(playing), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(playing), Result::Refreshed);
    QCOMPARE(replay.prefix(), page.copy(0, 0, page.width(), kPageHeight + 300));
}

void tst_ManualReplay::browserComposer()
{
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                          .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    constexpr int side = 84;
    constexpr int footer = 70;
    const auto view = [&](int top, int rows = kPageHeight) {
        auto image = page.copy(0, top, page.width(), rows);
        QPainter p(&image);
        p.fillRect(0, 0, side, rows, Qt::white);
        p.fillRect(0, 0, side, kPageHeight, Qt::darkBlue);
        for (int y = 10; y < kPageHeight; y += 30)
            p.fillRect(10, y, 40, 6, Qt::white);
        p.fillRect(side, rows - footer - 12, image.width() - side, 12, QColor(30, 40, 90, 100));
        for (int y = 0; y < footer; ++y)
            p.fillRect(side, rows - footer + y, image.width() - side, 1, QColor(y, 80, 90));
        p.end();
        return image;
    };
    ManualScrollReplay replay;
    QCOMPARE(replay.observeBrowser(view(0)), Result::Started);
    auto changed = view(100);
    changed.setPixelColor(side + 1, kPageHeight - 1, Qt::red);
    QCOMPARE(replay.observeBrowser(changed), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), view(0));
    QVERIFY(replay.fixedSidebar().isEmpty());
    QCOMPARE(replay.observeBrowser(view(100)), Result::Advanced);
    QCOMPARE(replay.fixedSidebar().width(), side);
    QVERIFY(replay.hasDynamicContent());
    QCOMPARE(replay.observeBrowser(view(800)), Result::NeedOverlap);
    QCOMPARE(replay.observeBrowser(view(0)), Result::Revisited);
    QCOMPARE(replay.observeBrowser(view(160)), Result::Advanced);
    QCOMPARE(replay.prefix(), view(0, kPageHeight + 160));
    for (int words : {1, 2, 3}) {
        auto streaming = view(160);
        QPainter(&streaming).fillRect(side + 20, 260, words * 40, 16, Qt::darkCyan);
        QCOMPARE(replay.observeBrowser(streaming), Result::Refreshed);
        auto expected = view(0, kPageHeight + 160);
        QPainter(&expected).fillRect(side + 20, 420, words * 40, 16, Qt::darkCyan);
        QCOMPARE(replay.prefix(), expected);
    }
}

void tst_ManualReplay::streamingUpdates()
{
    using Result = ManualScrollReplay::Result;
    ManualScrollReplay replay;
    QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    page = page.convertToFormat(QImage::Format_RGB32);
    const auto sample = [&](int top) {
        return replay.observe(viewport(page, top, kPageHeight, 0), measured(top));
    };
    const auto loaded = page;
    const QRect image(50, 90, 190, 80);
    QPainter(&page).fillRect(image, Qt::gray);
    QCOMPARE(sample(0), Result::Started);
    page = loaded;
    QCOMPARE(sample(0), Result::Refreshed);
    QCOMPARE(replay.prefix(), viewport(loaded, 0, kPageHeight, 0));
    for (int top : {60, 120, 180, 240}) {
        // New answer lines arrive during auto-follow, then settle in place.
        QPainter(&page).fillRect(80, top + 200, 180, 15, Qt::blue);
        QCOMPARE(sample(top), Result::Advanced);
        QCOMPARE(sample(top), Result::Refreshed);
        QCOMPARE(replay.prefix(), viewport(page, 0, kPageHeight + top, 0));
    }
    QVERIFY(!replay.hasGap());
}

void tst_ManualReplay::unsafeRepaint_data()
{
    QTest::addColumn<RepaintRisk>("risk");
    QTest::addRow("no-offset") << RepaintRisk::NoOffset;
    QTest::addRow("reflow") << RepaintRisk::Reflow;
    QTest::addRow("seam") << RepaintRisk::Seam;
    QTest::addRow("blank") << RepaintRisk::Blank;
    QTest::addRow("wrong-offset") << RepaintRisk::WrongOffset;
    QTest::addRow("gap") << RepaintRisk::Gap;
}

void tst_ManualReplay::unsafeRepaint()
{
    QFETCH(RepaintRisk, risk);
    using Result = ManualScrollReplay::Result;
    QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    if (risk == RepaintRisk::Blank) page.fill(Qt::white);
    ManualScrollReplay replay;
    const auto origin = risk == RepaintRisk::NoOffset ? ScrollPosition{} : measured(0);
    QCOMPARE(replay.observe(viewport(page, 0, kPageHeight, 0), origin), Result::Started);
    if (risk == RepaintRisk::Gap)
        QCOMPARE(replay.observe(viewport(page, 600, kPageHeight, 0), measured(600)), Result::NeedOverlap);
    const auto saved = replay.prefix();
    const int top = risk == RepaintRisk::Seam || risk == RepaintRisk::WrongOffset ? 80 : 0;
    auto next = viewport(page, top, kPageHeight, 0);
    if (risk == RepaintRisk::Reflow)
        QPainter(&next).drawImage(0, 150, page.copy(0, 100, page.width(), 250));
    else
        QPainter(&next).fillRect(80, risk == RepaintRisk::Seam ? 300 : 100, 100, 50, Qt::red);
    QCOMPARE(replay.observe(next, risk == RepaintRisk::Seam ? measured(top) : origin), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), saved);
    QVERIFY(!replay.hasDynamicContent());
    QVERIFY(replay.hasGap());
}

void tst_ManualReplay::sparseRepaintKeepsOriginalAnchor()
{
    using Result = ManualScrollReplay::Result;
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    const auto initial = viewport(page, 0, kPageHeight, 0).convertToFormat(QImage::Format_RGB32);
    QVERIFY(!initial.isNull());
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(initial), Result::Started);
    auto rounding = initial.copy();
    for (int y = 0; y < rounding.height(); ++y)
        rounding.setPixel(0, y, initial.pixel(0, y) ^ 1u);
    QCOMPARE(replay.observe(rounding), Result::Unchanged);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.prefix(), initial);
    auto changed = rounding;
    changed.setPixel(0, 0, initial.pixel(0, 0) ^ 2u);
    QCOMPARE(replay.observe(changed), Result::NeedOverlap);
    QCOMPARE(replay.observe(rounding), Result::Unchanged);
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.observe(viewport(page, 0, kPageHeight, 0)), Result::Unchanged);
    QCOMPARE(replay.observe(viewport(page, 100, kPageHeight, 0)), Result::Advanced);
    QCOMPARE(replay.position(), 100);
}

void tst_ManualReplay::latePaintNeedsIndependentConfirmation_data()
{
    QTest::addColumn<int>("footer");
    QTest::newRow("page") << 0;
    QTest::newRow("above-footer") << 36;
}

void tst_ManualReplay::latePaintNeedsIndependentConfirmation()
{
    QFETCH(int, footer);
    using Result = ManualScrollReplay::Result;
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    QVERIFY(!page.isNull());
    const auto view = [&](int top, int height = kPageHeight) {
        auto image = page.copy(0, top, page.width(), height).convertToFormat(QImage::Format_RGB32);
        QPainter painter(&image);
        painter.fillRect(0, height - footer, image.width(), footer, QColor(32, 74, 99));
        painter.end();
        return image;
    };
    const auto first = view(0);
    const auto settled = view(200);
    auto torn = settled;
    constexpr int lateRows = 14;
    const int bottom = kPageHeight - footer;
    for (int y = bottom - lateRows; y < bottom; ++y)
        std::fill_n(reinterpret_cast<QRgb*>(torn.scanLine(y)), torn.width(), qRgb(150, 150, 150));
    const auto next = view(300);

    ManualScrollReplay replay;
    QCOMPARE(replay.observe(first), Result::Started);
    QCOMPARE(replay.observe(torn), Result::Advanced);
    const auto saved = replay.prefix();
    QCOMPARE(replay.observe(settled), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), saved);
    QVERIFY(replay.hasGap());
    ManualScrollReplay conflict = replay;
    auto inconsistent = next;
    inconsistent.setPixel(0, bottom - 101, qRgb(255, 0, 0));
    QCOMPARE(conflict.observe(inconsistent), Result::NeedOverlap);
    QCOMPARE(conflict.prefix(), saved);
    QVERIFY(conflict.hasGap());

    QCOMPARE(replay.observe(next), Result::Advanced);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.prefix(), view(0, 700));
}

void tst_ManualReplay::rejectsRepeatedRows()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    auto repeated = viewport(page, 0, kPageHeight, 0).convertToFormat(QImage::Format_RGB32);
    constexpr int period = 40;
    for (int y = period; y < repeated.height(); ++y)
        std::copy_n(repeated.constScanLine(y % period), repeated.bytesPerLine(), repeated.scanLine(y));
    ManualScrollReplay replay;
    using Result = ManualScrollReplay::Result;
    const int height = kPageHeight - period;
    QCOMPARE(replay.observe(viewport(repeated, 0, height, 0)), Result::Started);
    QCOMPARE(replay.observe(viewport(repeated, period / 2, height, 0)), Result::NeedOverlap);
    QCOMPARE(replay.height(), height);
}

void tst_ManualReplay::blankTail_data()
{
    QTest::addColumn<double>("scale");
    QTest::addColumn<int>("remaining");
    QTest::newRow("fractional") << 1.25 << 293;
    QTest::newRow("retina-glide") << 2.0 << 588;
    QTest::newRow("retina-recovery") << 2.0 << 600;
}

void tst_ManualReplay::blankTail()
{
    QFETCH(double, scale);
    QFETCH(int, remaining);
    using Result = ManualScrollReplay::Result;
    constexpr int height = 800;
    constexpr int origin = 125;
    constexpr int firstStep = 200;
    constexpr int lastInk = firstStep + 32;
    QImage page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                      .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    QPainter painter(&page);
    painter.fillRect(0, lastInk, page.width(), page.height() - lastInk, Qt::white);
    painter.end();
    page.setDevicePixelRatio(scale);
    const int last = firstStep + remaining;
    const auto blank = viewport(page, last, height, 0);
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(viewport(page, 0, height, 0), measured(origin)), Result::Started);
    QCOMPARE(replay.observe(viewport(page, firstStep, height, 0)), Result::Advanced);
    ScrollPosition bottomOnly;
    bottomOnly.atBottom = true;
    bottomOnly.fraction = 1.0;
    QCOMPARE(replay.observe(blank, bottomOnly), Result::NeedOverlap);
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.height(), height + firstStep);
    const auto end = measured(origin + last / scale);
    QCOMPARE(replay.observe(blank, end), Result::Advanced);
    QCOMPARE(replay.observe(blank, end), Result::Unchanged);
    QCOMPARE(replay.position(), last);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.prefix(), viewport(page, 0, height + last, 0));
}

void tst_ManualReplay::blankInterior()
{
    using Result = ManualScrollReplay::Result;
    auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
                    .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    QPainter painter(&page);
    painter.fillRect(0, 300, page.width(), 1400, Qt::white);
    painter.end();
    ManualScrollReplay replay;
    for (int top = 0; top <= 2000; top += 200) {
        QCOMPARE(replay.observe(viewport(page, top, kPageHeight, 0), measured(top)),
                 top ? Result::Advanced : Result::Started);
        QCOMPARE(replay.prefix(), viewport(page, 0, top + kPageHeight, 0));
        QVERIFY(!replay.hasGap());
    }
}

void tst_ManualReplay::repeatedParagraphs()
{
    using Result = ManualScrollReplay::Result;
    const QImage source(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    QVERIFY(!source.isNull());
    constexpr int period = 80;
    const auto paragraph = viewport(source, 0, period, 0);
    QImage page(source.width(), 4 * kPageHeight, QImage::Format_RGB32);
    QPainter painter(&page);
    for (int y = 0; y < page.height(); y += period) painter.drawImage(0, y, paragraph);
    painter.end();
    ManualScrollReplay replay;
    const auto first = viewport(page, 0, kPageHeight, 0);
    QCOMPARE(replay.observe(first, measured(0)), Result::Started);
    QCOMPARE(replay.observe(first), Result::Unchanged);
    QCOMPARE(replay.height(), kPageHeight);
    for (const int top : {80, 240, 280, 120, 360, 520}) {
        const auto result = replay.observe(viewport(page, top, kPageHeight, 0), measured(top));
        QCOMPARE(result, top == 120 ? Result::Revisited : Result::Advanced);
        QCOMPARE(replay.position(), top);
    }
    QCOMPARE(replay.prefix(), viewport(page, 0, kPageHeight + 520, 0));
    QVERIFY(!replay.hasGap());
}

void tst_ManualReplay::measuredGapRequiresCorrectPosition()
{
    using Result = ManualScrollReplay::Result;
    QImage blank(120, kPageHeight, QImage::Format_RGB32);
    blank.fill(Qt::white);
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(blank, measured(0)), Result::Started);
    QCOMPARE(replay.observe(blank, measured(700)), Result::NeedOverlap);
    for (int top : {200, 400, 600}) {
        QCOMPARE(replay.observe(blank, measured(top)), Result::Advanced);
        QVERIFY(replay.hasGap());
    }
    QCOMPARE(replay.observe(blank, measured(800)), Result::Advanced);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.height(), kPageHeight + 800);
}

void tst_ManualReplay::rejectsInvalidMeasurement()
{
    using Result = ManualScrollReplay::Result;
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    const auto seed = viewport(page, 0, kPageHeight, 0);
    const auto next = viewport(page, 120, kPageHeight, 0);
    ManualScrollReplay replay;
    ManualScrollReplay unanchored;
    QCOMPARE(unanchored.observe(seed), Result::Started);
    QCOMPARE(unanchored.observe(next, measured(120)), Result::InvalidFrame);
    QCOMPARE(replay.observe(seed, measured(10)), Result::Started);
    const auto saved = replay.prefix();
    for (double offset : {-1., 5., std::numeric_limits<double>::infinity(),
                          std::numeric_limits<double>::quiet_NaN()})
        QCOMPARE(replay.observe(next, measured(offset)), Result::InvalidFrame);
    auto stale = measured(130);
    stale.contentHeight = kPageHeight;
    QCOMPARE(replay.observe(next, stale), Result::InvalidFrame);
    QCOMPARE(replay.observe(next, measured(110)), Result::NeedOverlap);
    auto changed = next;
    changed.setPixel(0, 100, qRgb(255, 0, 0));
    QCOMPARE(replay.observe(changed, measured(130)), Result::NeedOverlap);
    QCOMPARE(replay.prefix(), saved);
    QCOMPARE(replay.position(), 0);
}

void tst_ManualReplay::growingDocumentStopsAtBudget()
{
    using Result = ManualScrollReplay::Result;
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    constexpr int step = 20;
    constexpr int count = 90;
    constexpr int maxHeight = kPageHeight + count * step;
    ManualScrollReplay replay(page.width() * maxHeight);
    ManualScrollReplay live(page.width() * maxHeight);
    // Infinite feeds can report the current bottom before appending another batch.
    for (int i = 0; i <= count + 1; ++i) {
        const int top = i * step;
        auto sample = measured(top);
        sample.contentHeight = top + kPageHeight;
        sample.atBottom = true;
        const auto frame = viewport(page, top, kPageHeight, 0);
        const auto expected = !i ? Result::Started : i > count ? Result::Limit : Result::Advanced;
        QCOMPARE(replay.observe(frame, sample), expected);
        QCOMPARE(live.observeLive(frame, sample), expected);
    }
    QCOMPARE(replay.height(), maxHeight);
    QCOMPARE(live.prefix(), replay.prefix());
    QCOMPARE(replay.prefix(), viewport(page, 0, maxHeight, 0).convertToFormat(QImage::Format_RGB32));
}

void tst_ManualReplay::fixedSidebar_data()
{
    QTest::addColumn<bool>("right");
    QTest::addColumn<int>("width");
    QTest::newRow("left") << false << 73;
    QTest::newRow("right") << true << 117;
}

void tst_ManualReplay::fixedSidebar()
{
    QFETCH(bool, right);
    QFETCH(int, width);
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
        .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    const QRect panel(right ? page.width() - width : 0, 0, width, kPageHeight);
    auto view = [&](int top, int rows = kPageHeight) {
        QImage image = page.copy(0, top, page.width(), rows);
        QPainter painter(&image);
        painter.fillRect(panel.x(), 0, panel.width(), rows, Qt::white);
        painter.fillRect(panel, QColor(16, 32, 48));
        for (int y = 20; y < panel.height(); y += 40)
            painter.fillRect(panel.x() + 10, y, width / 2, 8, Qt::white);
        painter.end();
        return image;
    };
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(view(0)), Result::Started);
    QCOMPARE(replay.observe(view(600)), Result::NeedOverlap);
    QVERIFY(replay.fixedSidebar().isEmpty());
    QCOMPARE(replay.observe(view(200)), Result::Advanced);
    QCOMPARE(replay.fixedSidebar(), panel);
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.observe(view(400)), Result::Advanced);
    QCOMPARE(replay.observe(view(600)), Result::Advanced);
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.observe(view(400)), Result::Revisited);
    QCOMPARE(replay.observe(view(500)), Result::Revisited);
    const auto expected = view(0, kPageHeight + 600);
    QCOMPARE(replay.prefix(), expected);

    auto resized = view(700);
    QPainter painter(&resized);
    painter.fillRect(right ? panel.left() : panel.right(), 0, 1, panel.height(), Qt::white);
    painter.end();
    QCOMPARE(replay.observe(resized), Result::NeedOverlap);
    QCOMPARE(replay.fixedSidebar(), panel);
    QCOMPARE(replay.position(), 500);
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.prefix(), expected);
}

void tst_ManualReplay::fixedBands_data()
{
    QTest::addColumn<int>("header");
    QTest::addColumn<int>("footer");
    QTest::addColumn<int>("side");
    QTest::addColumn<bool>("fullWidth");
    QTest::addColumn<bool>("bothSides");
    QTest::newRow("header") << 47 << 0 << 0 << true << false;
    QTest::newRow("footer") << 0 << 39 << 0 << true << false;
    QTest::newRow("both") << 61 << 51 << 0 << true << false;
    QTest::newRow("two-panels-between-bars") << 61 << 51 << -83 << true << true;
    QTest::newRow("left-panel-between-bars") << 61 << 51 << -83 << true << false;
    QTest::newRow("right-panel-between-bars") << 57 << 64 << 112 << true << false;
    QTest::newRow("full-height-panel") << 51 << 43 << 90 << false << false;
}

void tst_ManualReplay::fixedBands()
{
    QFETCH(int, header);
    QFETCH(int, footer);
    QFETCH(int, side);
    QFETCH(bool, fullWidth);
    QFETCH(bool, bothSides);
    using Result = ManualScrollReplay::Result;
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
        .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    const int width = page.width();
    const int panelX = side < 0 ? 0 : width - side;
    const int panelWidth = qAbs(side);
    const int barX = !fullWidth && side < 0 ? panelWidth : 0;
    const int barWidth = fullWidth ? width : width - panelWidth;
    const auto view = [&](int top, int rows = kPageHeight) {
        auto image = page.copy(0, top, width, rows);
        QPainter p(&image);
        if (side) {
            const int panelEnd = kPageHeight - (fullWidth ? footer : 0);
            const auto paintPanel = [&](int x) {
                p.fillRect(x, 0, panelWidth, rows, Qt::white);
                p.fillRect(x, 0, panelWidth, panelEnd, QColor(42, 50, 72));
                for (int y = 10; y < panelEnd - 8; y += 30)
                    p.fillRect(x + 6, y, panelWidth / 2, 8, Qt::white);
            };
            paintPanel(panelX);
            if (bothSides) paintPanel(width - panelWidth);
        }
        p.fillRect(barX, 0, barWidth, header, QColor(32, 74, 99));
        p.fillRect(barX, rows - footer, barWidth, footer, QColor(70, 36, 89));
        p.end();
        return image;
    };
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(view(0)), Result::Started);
    QCOMPARE(replay.observe(view(100)), Result::Advanced);
    QCOMPARE(replay.fixedHeaderHeight(), header);
    QCOMPARE(replay.fixedFooterHeight(), footer);
    QCOMPARE(replay.fixedSidebar().width(), panelWidth);
    QCOMPARE(replay.prefix(), view(0, kPageHeight + 100));
    QCOMPARE(replay.thumbnail(replay.prefix().size()), replay.prefix());
    if (side) {
        const auto thumb = replay.thumbnail(replay.prefix().size() / 2);
        const int center = (panelX + panelWidth / 2) / 2;
        QCOMPARE(thumb.pixel(center, 2), replay.prefix().pixel(center * 2, 4));
        QCOMPARE(thumb.pixel(center, thumb.height() - 2),
                 replay.prefix().pixel(center * 2, replay.height() - 4));
    }
    QCOMPARE(replay.observe(view(600)), Result::NeedOverlap);
    QVERIFY(replay.hasGap());
    for (int top : {250, 400, 550, 700}) {
        QCOMPARE(replay.observe(view(top)), Result::Advanced);
        QCOMPARE(replay.prefix(), view(0, kPageHeight + top));
    }
    QVERIFY(!replay.hasGap());
    QCOMPARE(replay.observe(view(550)), Result::Revisited);
    QCOMPARE(replay.observe(view(650)), Result::Revisited);
    QCOMPARE(replay.observe(view(800)), Result::Advanced);
    const auto expected = view(0, kPageHeight + 800);
    QCOMPARE(replay.prefix(), expected);

    if (bothSides) {
        // A change in either masked panel must invalidate a live join.
        for (int x : {panelWidth / 2, width - panelWidth / 2}) {
            auto next = view(900);
            next.setPixel(x, kPageHeight / 2, qRgb(255, 0, 0));
            QCOMPARE(replay.observeBrowser(next), Result::NeedOverlap);
            QCOMPARE(replay.prefix(), expected);
        }
    }
    auto changed = view(900);
    changed.setPixel(width / 2, footer ? kPageHeight - 1 : 0, qRgb(250, 20, 30));
    QCOMPARE(replay.observe(changed), Result::NeedOverlap);
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.position(), 800);
    QCOMPARE(replay.prefix(), expected);
}

void tst_ManualReplay::plainMarginRemainsInDocument()
{
    using Result = ManualScrollReplay::Result;
    auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
        .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    QPainter painter(&page);
    painter.fillRect(0, 0, 100, page.height(), QColor(24, 36, 48));
    painter.end();
    ManualScrollReplay replay;
    QCOMPARE(replay.observe(viewport(page, 0, kPageHeight, 0)), Result::Started);
    QCOMPARE(replay.observe(viewport(page, 600, kPageHeight, 0)), Result::NeedOverlap);
    QCOMPARE(replay.observe(viewport(page, 200, kPageHeight, 0)), Result::Advanced);
    QVERIFY(replay.fixedSidebar().isEmpty());
    QCOMPARE(replay.prefix(), viewport(page, 0, kPageHeight + 200, 0));
}

void tst_ManualReplay::manualThumbnail()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    ManualScrollReplay replay;
    const auto first = viewport(page, 0, kPageHeight, 0);
    QCOMPARE(replay.observeLive(first), ManualScrollReplay::Result::Started);
    const QSize bounds = first.size() / 2;
    const auto expected = replay.prefix().scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const auto preview = replay.thumbnail(bounds);
    QCOMPARE(preview, expected);
    QCOMPARE(replay.observeLive(viewport(page, 100, kPageHeight, 0)), ManualScrollReplay::Result::Advanced);
    QCOMPARE(preview, expected);
    QCOMPARE(replay.thumbnail(bounds), replay.prefix().scaled(bounds, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void tst_ManualReplay::preservesPrefixAtLimit()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    using Result = ManualScrollReplay::Result;
    constexpr int step = 100;
    ManualScrollReplay replay(page.width() * (kPageHeight + step));
    QCOMPARE(replay.observe(viewport(page, 0, kPageHeight, 0)), Result::Started);
    QCOMPARE(replay.observe(viewport(page, step, kPageHeight, 0)), Result::Advanced);
    const auto saved = replay.prefix();
    QCOMPARE(replay.observe(viewport(page, step + 1, kPageHeight, 0)), Result::Limit);
    QCOMPARE(replay.observe(viewport(page, step, kPageHeight - 1, 0)), Result::InvalidFrame);
    QCOMPARE(replay.prefix(), saved);
    QCOMPARE(replay.position(), step);
}

void tst_ManualReplay::missedFrameBudget()
{
    const QImage page(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"));
    using Result = ManualScrollReplay::Result;
    ManualScrollReplay replay;
    const auto feed = [&](int top) { return replay.observe(viewport(page, top, kPageHeight, 0)); };
    QCOMPARE(feed(0), Result::Started);
    for (int top : {500, 600, 700, 800}) QCOMPARE(feed(top), Result::NeedOverlap);
    for (int top : {200, 400, 600, 800}) QCOMPARE(feed(top), Result::Advanced);
    // The fourth unresolved frame exhausted the evidence budget.
    QVERIFY(replay.hasGap());
    QCOMPARE(replay.prefix(), viewport(page, 0, 800 + kPageHeight, 0).convertToFormat(QImage::Format_RGB32));
}

void tst_ManualReplay::sweep()
{
    const auto page = QImage(QFINDTESTDATA("fixtures/scrollsnap/document-1x.png"))
        .convertToFormat(QImage::Format_RGB32);
    QVERIFY(!page.isNull());
    using Result = ManualScrollReplay::Result;
    for (int header : {0, kHeaderHeight}) {
        const auto start = viewport(page, 0, kPageHeight, header);
        int accepted = 0;
        for (int step = 1; step <= 2 * kPageHeight; ++step) {
            ManualScrollReplay replay;
            QCOMPARE(replay.observe(start), Result::Started);
            const auto result = replay.observe(viewport(page, step, kPageHeight, header));
            if (result == Result::NeedOverlap) {
                QCOMPARE(replay.height(), kPageHeight);
                continue;
            }
            QCOMPARE(result, Result::Advanced);
            QVERIFY(step < kPageHeight - header);
            QCOMPARE(replay.position(), step);
            QCOMPARE(replay.prefix(), viewport(page, 0, kPageHeight + step, header));
            ++accepted;
        }
        qInfo() << "Header" << header << "accepted steps" << accepted;
        // All offsets leaving at least 50 physical rows of this numbered
        // body are unambiguous. A blanket refusal must not pass the sweep.
        constexpr int minOverlap = 50;
        QCOMPARE(accepted, kPageHeight - header - minOverlap);
    }
}

QTEST_GUILESS_MAIN(tst_ManualReplay)
#include "tst_ManualReplay.moc"
