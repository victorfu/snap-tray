#include "scrollcapture/WinScrollGeometry.h"
#include "scrollcapture/WinScrollTarget.h"

#include <QtTest>

using namespace snaptray::scrollcapture;

class tst_WinScrollGeometry : public QObject
{
    Q_OBJECT

private slots:
    void logicalBounds_data();
    void logicalBounds();
    void roundedDocument_data();
    void roundedDocument();
    void fractionalFullscreen()
    {
        const QRect monitor(-1366, 0, 1366, 768);
        const QRect screen(-1366, 0, 1093, 614);
        const auto logical = [&](QRect area, QSize verified) {
            return logicalScrollBounds(area, screen.topLeft(), 1.25, screen, verified);
        };
        QCOMPARE(logical(monitor, monitor.size()), screen);
        QCOMPARE(logical(monitor, {}).height(), 615);
        QVERIFY(!screen.contains(logical(monitor.adjusted(0, 0, 0, 1), monitor.size())));
    }
    void fullscreenDocument()
    {
        for (const auto monitor : {QRect(0, 0, 2560, 1440), QRect(-1920, 250, 1920, 1080)}) {
            const QRect renderer = monitor.adjusted(0, 0, monitor.width() == 2560 ? 1 : 0, 0);
            QCOMPARE(fullscreenDocumentPixels(renderer, renderer, monitor, monitor), monitor);
            QVERIFY(fullscreenDocumentPixels(renderer.translated(0, 1), renderer, monitor, monitor).isEmpty());
            QVERIFY(fullscreenDocumentPixels(renderer, renderer, monitor.adjusted(1, 0, 0, 0), monitor).isEmpty());
            const QRect shortView = renderer.adjusted(0, 0, 0, -1);
            QVERIFY(fullscreenDocumentPixels(shortView, shortView, monitor, monitor).isEmpty());
        }
    }
    void fullscreenPane()
    {
        const QRect monitor(0, 0, 2560, 1440);
        const QRect renderer(0, 0, 2561, 1440);
        const QRect pane(451, 84, 2111, 1356);
        const auto visible = [&](QRect document) {
            return fullscreenPanePixels(document, renderer, monitor, monitor, renderer);
        };
        QCOMPARE(visible(pane), QRect(451, 84, 2109, 1356));
        QVERIFY(fullscreenPanePixels(pane, renderer, monitor, monitor, {}).isEmpty());
        const QRect edge(0, 61, 2561, 1380);
        QCOMPARE(visible(edge), QRect(0, 62, 2560, 1378));
        QCOMPARE(clippedDocumentEdges(edge, visible(edge)), Qt::TopEdge | Qt::BottomEdge);
        QVERIFY(visible(edge.adjusted(0, 0, 0, 1)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, 0, 1, 0)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, 0, 0, 1)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, 0, 0, -1)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, -84, 0, 0)).isEmpty());
    }
    void maximizedPane()
    {
        const QRect work(312, 1440, 1920, 1020);
        const QRect renderer(312, 1548, 1920, 912);
        const QRect enclosing(312, 1549, 1920, 913);
        const QRect pane(688, 1619, 1544, 843);
        const auto visible = [&](QRect content) {
            return maximizedPanePixels(content, renderer, work, enclosing);
        };
        QCOMPARE(visible(pane), QRect(688, 1619, 1544, 841));
        QCOMPARE(clippedDocumentEdges(pane, visible(pane)), Qt::Edges(Qt::BottomEdge));
        QVERIFY(visible(pane.adjusted(0, 0, 0, -1)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, 0, 2, 0)).isEmpty());
        QVERIFY(visible(pane.adjusted(-376, 0, 0, 0)).isEmpty());
        QVERIFY(visible(pane.adjusted(0, -70, 0, 0)).isEmpty());
        QVERIFY(maximizedPanePixels(pane, renderer, work, {}).isEmpty());
        QVERIFY(maximizedPanePixels(pane, renderer, work, enclosing.translated(0, 1)).isEmpty());
        QVERIFY(maximizedPanePixels(pane, renderer, work.adjusted(0, 0, 0, -1), enclosing).isEmpty());
    }
    void paneScrollMetrics()
    {
        // Measured in the six-page Chromium PDF viewer, at 125% and 150%.
        QCOMPARE(paneContentPixels(843, 842.0 / 9594, 500.0 / 8752).value_or(0), 9594.0);
        QCOMPARE(paneContentPixels(1154, 1154.0 / 11514, 150.0 / 10360).value_or(0), 11514.0);
        QCOMPARE(paneContentPixels(865, 864.0 / 9605, 125.0 / 8741).value_or(0), 9605.0);
        QCOMPARE(paneContentPixels(1113, 1111.0 / 11525, 150.0 / 10414).value_or(0), 11525.0);
        QCOMPARE(paneContentPixels(843, 0.1, 500.0 / 7578).value_or(0), 8420.0);
        QVERIFY(!paneContentPixels(843, 0.1, 0)); // Ambiguous even at the top.
        QVERIFY(!paneContentPixels(843, 842.0 / 9594, 500.5 / 8752));
        QVERIFY(!paneContentPixels(845, 842.0 / 9594, 0));
        QVERIFY(!paneContentPixels(843, 0, 0));
        QVERIFY(!paneContentPixels(843, 0.5, 1.01));
    }
    void nestedDocumentColumn()
    {
        const QRect pane(317, 1591, 1910, 865);
        const QRect paper(673, 1596, 1173, 9592);
        const auto select = [&](QRect doc) { return documentColumn(pane, doc, pane.center(), 9605, 1.25); };
        QCOMPARE(select(paper), QRect(673, 1591, 1173, 865));
        QVERIFY(select(paper.translated(0, 11)).isEmpty());
        QVERIFY(select(paper.adjusted(0, 0, 0, -11)).isEmpty());
        QVERIFY(select(paper.adjusted(-356, 0, 0, 0)).isEmpty());
        QVERIFY(documentColumn(pane, paper, pane.topLeft(), 9605, 1.25).isEmpty());
    }
    void documentClipping()
    {
        const QRect edge(6, 120, 2549, 1242);
        const auto crop = [&](qreal scale) {
            return chromiumContentPixels(edge, {}, scale, ChromiumFrame::InsetEdge);
        };
        QCOMPARE(clippedDocumentEdges(edge, crop(1)), Qt::Edges{});
        QCOMPARE(clippedDocumentEdges(edge, crop(1.5)), Qt::Edges(Qt::TopEdge));
        QCOMPARE(clippedDocumentEdges(edge, crop(1.25)), Qt::TopEdge | Qt::BottomEdge);
        const QRect chrome(0, 131, 2561, 1238);
        QCOMPARE(clippedDocumentEdges(chrome, QRect(0, 131, 2538, 1237)), Qt::Edges(Qt::BottomEdge));
    }
    void percentSteps();
    void articleBottom125_data()
    {
        QTest::addColumn<QRect>("pixels");
        QTest::addColumn<QRect>("article");
        QTest::addColumn<int>("inset");
        QTest::newRow("chrome") << QRect(250,109,1125,1031) << QRect(250,109,1125,2400) << 1;
        QTest::newRow("edge") << QRect(255,103,1125,1031) << QRect(255,100,1125,2400) << 4;
        QTest::newRow("already-aligned") << QRect(255,103,1125,1027) << QRect(255,100,1125,2400) << 0;
    }
    void articleBottom125()
    {
        QFETCH(QRect, pixels);
        QFETCH(QRect, article);
        QFETCH(int, inset);
        const auto align = [&](QRect body, QPoint hit, double travel) {
            return alignedArticlePixels125(pixels, body, hit, travel);
        };
        const auto aligned = align(article, pixels.center(), 1370);
        QVERIFY(aligned);
        QCOMPARE(*aligned, pixels.adjusted(0, 0, 0, -inset));
        const int room = article.bottom() - aligned->bottom();
        QCOMPARE(room, 1370);
        QVERIFY(coversReadingColumn(*aligned, article.translated(0, -room), std::nullopt));
        QVERIFY(!coversReadingColumn(*aligned, article.translated(0, -room - 1), std::nullopt));
        QVERIFY(!align(article, pixels.center(), 1369));
        QVERIFY(!align(article.adjusted(0, 0, 1, 0), pixels.center(), 1370));
        QVERIFY(!align(pixels.adjusted(0, 0, 0, 4), pixels.center(), 1370));
        if (inset) QVERIFY(!align(article, pixels.bottomRight(), 1370));
    }
    void boundedFinalStep()
    {
        // 1000 physical pixels of travel, in 5-pixel increments at 125%.
        for (bool up : {false, true}) {
            const auto request = [up](int budget, std::optional<int> article = {}) {
                return nextScrollPercent(0.5, 0.5, 1000, up, 900, 1.25, false, article, 10, budget);
            };
            QVERIFY(!request(4));
            QCOMPARE(request(5).value(), up ? 49.5 : 50.5);
            QCOMPARE(request(18).value(), up ? 49.0 : 51.0);
            QCOMPARE(request(18, 7).value(), up ? 49.5 : 50.5);
            QCOMPARE(request(7, 18).value(), up ? 49.5 : 50.5);
        }
    }
    void coveredEdgeBudget()
    {
        constexpr int travel = 480;
        for (bool up : {false, true}) {
            const auto request = [up](int room, std::optional<int> article = {}, double scale = 1) {
                const double fraction = double(up ? room : travel - room) / travel;
                return nextScrollPercent(fraction, 0.5, travel, up, travel, scale, false,
                                         article, 0, 80, 22);
            };
            const auto left = [up](double percent) {
                return qRound((up ? percent : 100 - percent) * travel / 100);
            };
            QCOMPARE(left(request(55).value()), 33);
            QCOMPARE(left(request(200, 55).value()), 178);
            QVERIFY(!request(10));
            QVERIFY(!request(200, 10));
            QVERIFY(!request(25, {}, 1.25));
            QCOMPARE(left(request(30, {}, 1.25).value()), 5);
            QCOMPARE(left(request(200).value()), 120);
        }
    }
    void notepadSteps();
    void browserOverlayHit()
    {
        QVERIFY(hasBrowserOverlayHit({"Image", "Button", "Group", "Document"}));
        QVERIFY(hasBrowserOverlayHit({"Text", "ToolTip", "Document"}));
        QVERIFY(hasBrowserOverlayHit({"Text", "Menu", "Group", "Document"}));
        QVERIFY(hasBrowserOverlayHit({"ScrollBar", "Group", "Document"}));
        QVERIFY(!hasBrowserOverlayHit({"Text", "Group", "Document"}));
        QVERIFY(!hasBrowserOverlayHit({"Text", "Hyperlink", "Document"}));
    }
    void documentPixels()
    {
        const QRect work(0,0,1920,1128);
        const QRect render(0,130,1920,998);
        QCOMPARE(verifiedDocumentPixels(render, render, work), render);
        QCOMPARE(verifiedDocumentPixels(render.translated(0,1), render, work), QRect(0,131,1920,997));
        const QRect fractional(0,130,2561,1238);
        const QRect screen(0,0,2560,1368);
        QCOMPARE(verifiedDocumentPixels(fractional.translated(0,1), fractional, screen),
                 QRect(0,131,2560,1237));
        QCOMPARE(verifiedContentPixels(QRect(0,131,2560,1237), fractional.width(), {}, 1.5),
                 QRect(0,131,2538,1237));
        const QRect tooWide = fractional.adjusted(0,0,1,0);
        QVERIFY(verifiedDocumentPixels(tooWide, tooWide, screen).isEmpty());
        QVERIFY(verifiedDocumentPixels(render.translated(0,2), render, work).isEmpty());
        QVERIFY(verifiedDocumentPixels(render.translated(1,0), render, work).isEmpty());
        QVERIFY(verifiedDocumentPixels(render, render, work.adjusted(0,0,0,-1)).isEmpty());
        QVERIFY(verifiedDocumentPixels(render, render.adjusted(4,0,-4,0), work).isEmpty());
    }
    void insetEdge()
    {
        const QRect nativeWork(0,0,2560,1392);
        const QRect native(4,80,2552,1308);
        QCOMPARE(insetEdgePixels(native, native, nativeWork, 1), native);
        const QRect shadow(5,100,2550,1275);
        const QRect work125(0,0,2560,1380);
        QCOMPARE(insetEdgePixels(shadow, shadow, work125, 1.25), shadow);
        QVERIFY(insetEdgePixels(shadow, shadow, work125, 1.5).isEmpty());
        QVERIFY(insetEdgePixels(shadow.translated(0,1), shadow, work125, 1.25).isEmpty());
        QVERIFY(insetEdgePixels(native, native, nativeWork, 1.5).isEmpty());
        QVERIFY(insetEdgePixels(native, native, nativeWork, 2).isEmpty());
        const QRect doubled(8,160,2544,1176);
        QCOMPARE(insetEdgePixels(doubled, doubled, QRect(0,0,2560,1344), 2), doubled);
        QVERIFY(insetEdgePixels(doubled, doubled, QRect(0,0,2560,1345), 2).isEmpty());
        const QRect work(0,0,2560,1368);
        const QRect render(6,120,2549,1242);
        QCOMPARE(insetEdgePixels(render, render, work, 1.5), render);
        const QRect even = render.adjusted(0,0,-1,0);
        QCOMPARE(insetEdgePixels(even, even, work, 1.5), even);
        QVERIFY(verifiedDocumentPixels(render, render, work).isEmpty());
        QVERIFY(insetEdgePixels(render.translated(0,1), render, work, 1.5).isEmpty());
        QVERIFY(insetEdgePixels(render, render, work.adjusted(0,0,0,-1), 1.5).isEmpty());
        QVERIFY(insetEdgePixels(render, render, work.adjusted(1,0,0,0), 1.5).isEmpty());
        QVERIFY(insetEdgePixels(render, render, work.adjusted(0,0,-1,0), 1.5).isEmpty());
    }
    void restoredChrome()
    {
        const QRect window(40,24,1120,700);
        const QRect chrome(48,111,1104,605);
        const QRect edge(52,104,1096,608);
        QCOMPARE(restoredDocumentPixels100(chrome, chrome, window), chrome);
        QCOMPARE(restoredDocumentPixels100(edge, edge, window), edge);
        QVERIFY(restoredDocumentPixels100(edge, edge.translated(0,1), window).isEmpty());
        QVERIFY(restoredDocumentPixels100(chrome, chrome, window.adjusted(0,0,0,-1)).isEmpty());
        const QRect uia(71,167,1659,909);
        const QRect renderer(71,166,1659,910);
        const QRect client(71,36,1658,1039);
        const QRect visible = restoredChromePixels150(uia, renderer, client);
        QCOMPARE(visible, QRect(71,167,1658,908));
        QCOMPARE(verifiedContentPixels(visible, uia.width(), {}, 1.5), QRect(71,167,1636,908));
        // The last UIA row can be visible or two rows past the page.
        QCOMPARE(restoredChromePixels150({74,168,1661,911}, {73,168,1661,911}, {73,38,1660,1041}),
                 QRect(73,169,1660,910));
        QCOMPARE(restoredChromePixels150({72,168,1659,911}, {72,167,1659,911}, {72,37,1659,1040}),
                 QRect(72,168,1659,909));
        QVERIFY(restoredChromePixels150(uia.translated(2,0), renderer, client).isEmpty());
        QVERIFY(restoredChromePixels150(uia.translated(0,1), renderer, client).isEmpty());
        QVERIFY(restoredChromePixels150(uia, renderer, client.adjusted(0,0,0,-1)).isEmpty());
        QVERIFY(restoredChromePixels150(uia, renderer, client.adjusted(1,0,0,0)).isEmpty());
        QVERIFY(restoredChromePixels150(uia, renderer.adjusted(0,0,-1,0), client).isEmpty());
        QVERIFY(restoredChromePixels150(uia, renderer, client.adjusted(0,0,0,1)).isEmpty());
    }
    void restoredChromeCapture()
    {
        // Replay the client clip and the rounded-frame crop in sequence.
        const QRect uia(71,167,1659,909);
        const QRect renderer(71,166,1659,910);
        const QRect client(71,36,1658,1039);
        for (const auto origin : {QPoint(), QPoint(-2560,-120)}) {
            const QRect visible = restoredChromePixels150(uia.translated(origin),
                renderer.translated(origin), client.translated(origin));
            QCOMPARE(roundedDocumentContentPixels(visible, origin, 1.5, false, uia.width()),
                     QRect(71,167,1636,908));
        }
        // With no confirmed native bounds, keep the conservative border.
        QCOMPARE(roundedDocumentContentPixels(uia, {}, 1.5, false, std::nullopt),
                 QRect(71,167,1636,908));
        const QRect edge(5,100,2550,1275);
        QCOMPARE(roundedDocumentContentPixels(edge, {}, 1.25, true, edge.width()),
                 QRect(8,103,2528,1271));
        QCOMPARE(roundedDocumentContentPixels(edge, {}, 1.25, true, std::nullopt),
                 QRect(8,103,2528,1271));
        // Restored Edge at 125% blends the first three rows and columns.
        // Keep the crop relative to the selected display.
        const QPoint origin(-1920, 0);
        const QRect restored(64,130,1373,762);
        QCOMPARE(roundedDocumentContentPixels(restored.translated(origin), origin, 1.25, true, std::nullopt),
                 QRect(67,133,1351,758));
    }
    void articleBounds()
    {
        const QRect doc(59,139,1383,758);
        const QRect main(419,375,1004,21583);
        const QRect left(59,375,320,636);
        const QRect right(1103,375,320,636);
        const QPoint hit(755,549);
        const auto column = articleColumn(doc, main, left, right, hit);
        QCOMPARE(column, QRect(419,375,684,522));
        QVERIFY(articleColumn(doc, main.translated(0,-663), left.translated(0,-114),
                              right.translated(0,-114), hit).contains(column));
        QVERIFY(articleColumn(doc, main, left, right, left.center()).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right, right.center()).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right.translated(0,1), hit).isEmpty());
        QVERIFY(articleColumn(doc, main, left, right.adjusted(0,0,0,-200), hit).isEmpty());
        QVERIFY(articleColumn(doc, main, {}, right, hit).isEmpty());
        QVERIFY(articleColumn(doc, main, left, {}, hit).isEmpty());
    }
    void readingColumnBounds()
    {
        using Role = LandmarkRole;
        const QRect viewport(0, 100, 1800, 900);
        const QPoint hit(650, 470);
        const Landmark main{Role::Main, {350, 200, 1400, 5000}};
        const Landmark left{Role::Sidebar, {10, 250, 320, 900}};
        const Landmark toc{Role::Sidebar, {1420, 300, 300, 320}};
        const Landmark article{Role::Article, {385, 320, 980, 4500}};
        const Landmark book{Role::Sidebar, {10, 100, 1780, 900}};
        const auto select = [&](std::vector<Landmark> nodes) {
            return readingColumn(viewport, hit, nodes);
        };
        QCOMPARE(select({main, left}).pixels, QRect(350, 200, 1400, 800));
        const Landmark shared{Role::Sidebar, {10, 200, 341, 900}};
        const auto bordered = select({main, shared});
        QCOMPARE(bordered.sharedLeft, 1);
        QCOMPARE(bordered.pixels, select({main, left}).pixels);
        QCOMPARE(bordered.capturePixels(), QRect(351, 200, 1399, 800));
        QVERIFY(select({main, shared, shared}).pixels.isEmpty());
        QVERIFY(select({main, {Role::Sidebar, shared.bounds.adjusted(0, 0, 1, 0)}}).pixels.isEmpty());
        QVERIFY(select({main, {Role::Sidebar, shared.bounds.translated(0, 1)}}).pixels.isEmpty());
        QCOMPARE(select({main, book}).pixels, QRect(350, 200, 1400, 800));
        const auto shortToc = select({main, left, toc});
        QCOMPARE(shortToc.right, 2);
        QCOMPARE(shortToc.pixels, QRect(350, 200, 1070, 800));
        QVERIFY(coversReadingColumn(shortToc.pixels, main.bounds.translated(0, -300), toc.bounds));
        QVERIFY(!coversReadingColumn(shortToc.pixels, main.bounds, toc.bounds.translated(-1, 0)));
        QVERIFY(!coversReadingColumn(shortToc.pixels, main.bounds, QRect{}));
        QVERIFY(!coversReadingColumn(shortToc.pixels, main.bounds, toc.bounds.translated(0, -500)));
        const auto relative = toc.bounds.translated(-main.bounds.topLeft());
        const auto moved = main.bounds.translated(0, -500);
        const auto above = toc.bounds.translated(0, -500);
        QVERIFY(coversReadingColumn(shortToc.pixels, moved, above, relative));
        QVERIFY(!coversReadingColumn(shortToc.pixels, main.bounds, above, relative));
        QVERIFY(!coversReadingColumn(shortToc.pixels, moved, above.translated(0, 1), relative));
        QVERIFY(!coversReadingColumn(shortToc.pixels, moved, above.adjusted(0, 0, 1, 0), relative));
        const auto nested = select({main, article, left, toc});
        QCOMPARE(nested.body, 1);
        QCOMPARE(nested.right, -1);
        QCOMPARE(nested.pixels, QRect(385, 320, 980, 680));
        QVERIFY(coversReadingColumn(nested.pixels, article.bounds.translated(0, -300), std::nullopt));
        QVERIFY(!coversReadingColumn(nested.pixels, article.bounds.translated(0, -3900), std::nullopt));
        QVERIFY(!coversReadingColumn(nested.pixels, article.bounds.translated(1, 0), std::nullopt));
        QCOMPARE(select({article, left}).pixels, nested.pixels);
        const Landmark scrolled{Role::Article, article.bounds.translated(0, -1200)};
        const Landmark banner{Role::Banner, {0, 100, 1800, 96}};
        const Landmark rail{Role::Sidebar, {1420, 280, 300, 1000}};
        const auto resumed = select({scrolled, left, banner, rail});
        QCOMPARE(resumed.pixels, QRect(385, 280, 980, 720));
        QCOMPARE(resumed.banner, 2);
        QCOMPARE(resumed.rail, 3);
        QCOMPARE(select({article, left, banner, rail}).pixels, nested.pixels);
        QCOMPARE(select({scrolled, left, rail}).pixels.top(), viewport.top());
        QCOMPARE(select({scrolled, left, banner, toc}).pixels.top(), viewport.top());
        QVERIFY(select({scrolled, left, banner, rail, rail}).pixels.isEmpty());
        QVERIFY(select({main}).pixels.isEmpty());
        QVERIFY(select({main, article, article, toc}).pixels.isEmpty());
        QVERIFY(select({main, left, toc, toc}).pixels.isEmpty());
        QVERIFY(select({left, toc}).pixels.isEmpty());
        QVERIFY(select({main, left, {Role::Article, {385, 320, 980, 640}}}).pixels.isEmpty());
        QVERIFY(select({main, left, {Role::Article, {280, 320, 980, 4500}}}).pixels.isEmpty());
        QVERIFY(select({main, article, {Role::Sidebar, {1200, 300, 400, 350}}}).pixels.isEmpty());
        QVERIFY(select({main, {Role::Sidebar, {500, 300, 400, 350}}}).pixels.isEmpty());
        QVERIFY(readingColumn(viewport, toc.bounds.center(), {main, toc}).pixels.isEmpty());
    }
    void splitGroupBounds()
    {
        const QRect view(0, 200, 1800, 800);
        const QRect group(300, 200, 1200, 5000);
        const QRect rail(300, 200, 300, 950);
        const QRect body(630, 200, 870, 5000);
        const QPoint gap(610, 500);
        const QRect expected(600, 200, 900, 800);
        QCOMPARE(splitGroupColumn(view, gap, group, rail, body), expected);
        QCOMPARE(splitGroupColumn(view, gap, group.translated(0, -300), rail.translated(0, -100),
                                  body.translated(0, -300)), expected);
        QVERIFY(splitGroupColumn(view, rail.center(), group, rail, body).isEmpty());
        QVERIFY(splitGroupColumn(view, gap, group, rail, body.adjusted(-40, 0, 0, 0)).isEmpty());
        QVERIFY(splitGroupColumn(view, gap, group, rail, body.adjusted(0, 0, 0, -1)).isEmpty());
        QVERIFY(splitGroupColumn(view, gap, group, rail.translated(0, -700), body).isEmpty());
    }
    void headingBounds()
    {
        const QRect view(0, 100, 1800, 900);
        const QRect nav(0, 100, 1800, 90);
        const QRect main(0, 189, 1800, 5000);
        const QRect section(100, 189, 1600, 520);
        const QRect heading(150, 280, 1500, 120);
        const QRect text(150, 250, 900, 150);
        const QPoint hit(620, 510);
        QCOMPARE(headedColumn(view, hit, nav, main, section, heading, text), QRect(0, 250, 1800, 750));
        QVERIFY(headedColumn(view, hit, nav, main, section, heading, {}).isEmpty());
        QVERIFY(headedColumn(view, hit, nav.adjusted(0, 0, -1, 0), main, section, heading, text).isEmpty());
        QVERIFY(headedColumn(view, hit, nav, main, section, heading, text.translated(0,-80)).isEmpty());
        QVERIFY(headedColumn(view, {620, 225}, nav, main, section, heading, text).isEmpty());
        const QRect moved = main.translated(0, -405);
        QVERIFY(tracksDocument(main, moved, 405.0));
        QVERIFY(!tracksDocument(main, moved, 404.0));
        QVERIFY(!tracksDocument(main, moved.translated(1, 0), 405.0));
        QVERIFY(!tracksDocument(main, moved.adjusted(0, 0, 0, 1), 405.0));
        const auto grown = moved.adjusted(0, 0, 0, 12);
        QVERIFY(tracksGrowingArticle(main, grown, 405.0, 12.0));
        QVERIFY(!tracksGrowingArticle(main, grown, 404.0, 12.0));
        QVERIFY(!tracksGrowingArticle(main, grown, 405.0, 11.0));
        QVERIFY(!tracksGrowingArticle(main, grown.translated(1, 0), 405.0, 12.0));
        QVERIFY(!tracksGrowingArticle(main, moved.adjusted(0, 0, 0, -12), 405.0, -12.0));
    }
    void retainedArticleMotion()
    {
        const QRect article(385, -600, 980, 4500);
        const QRect crop(385, 200, 980, 900);
        for (const int delta : {-325, 325}) {
            const QRect moved = article.translated(0, -delta);
            QVERIFY(tracksReadingArticle(article, moved, {}, {}, delta, 0, 1.25));
            // All of these still cover the selected pixels, but no longer
            // prove the selected article's motion or remaining room.
            for (const QRect wrong : {article, moved.translated(0, 1),
                                     moved.adjusted(0, 0, 0, 1), moved.adjusted(0, 0, 0, -1)}) {
                QVERIFY(coversReadingColumn(crop, wrong, std::nullopt));
                QVERIFY(!tracksReadingArticle(article, wrong, {}, {}, delta, 0, 1.25));
            }
            QVERIFY(!tracksReadingArticle(article, moved, {}, {}, delta, -1, 1.25));
        }
    }
    void roundedGrowth()
    {
        const QRect article(685, 330, 1171, 14044);
        const QRect main(0, 300, 2541, 14249);
        const auto moved = article.translated(0, -9620).adjusted(0, 0, 0, 100);
        const auto parent = main.translated(0, -9620).adjusted(0, 0, 0, 100);
        const double reported = (11926.4 - 11845.6) * 1.25;
        QVERIFY(tracksReadingArticle(article, moved, {}, {}, 9620, 100, 1.25));
        QVERIFY(tracksReadingArticle(article, moved, main, parent, 9620, reported, 1.25));
        QVERIFY(!tracksReadingArticle(article, moved, {}, {}, 9620, reported, 1.25));
        QVERIFY(confirmsRoundedGrowth(article, moved, main, parent, 9620, reported, 1.25));
        QVERIFY(!confirmsRoundedGrowth(article, moved, main, parent, 9620, reported, 1));
        QVERIFY(!confirmsRoundedGrowth(article, moved, main, parent, 9620, 102, 1.25));
        QVERIFY(!confirmsRoundedGrowth(article, moved, main, parent, 9619, reported, 1.25));
        QVERIFY(!confirmsRoundedGrowth(article, moved, {}, {}, 9620, reported, 1.25));
        QVERIFY(!confirmsRoundedGrowth(article, moved, main, parent.adjusted(0, 0, 0, 1),
                                       9620, reported, 1.25));
        QVERIFY(!confirmsRoundedGrowth(article, moved.translated(1, 0), main, parent,
                                       9620, reported, 1.25));
    }
    void contentPixels()
    {
        QCOMPARE(chromiumContentPixels({188,163,760,420}, {}, 1), QRect(188,163,745,420));
        QCOMPARE(chromiumContentPixels({281,245,1140,630}, {}, 1.5), QRect(281,245,1117,630));
        QCOMPARE(chromiumContentPixels({-1801,85,960,525}, {-1920,0}, 1.25), QRect(119,85,941,525));
        QVERIFY(chromiumContentPixels({0,0,15,420}, {}, 1).isEmpty());
        QCOMPARE(nativeContentPixels({69,148,1602,1019}, {}, 26, 3, 3),
                 QRect(72,151,1570,1013));
        QCOMPARE(nativeContentPixels({-1800,100,1000,900}, {-1920,50}, 21, 10, 3),
                 QRect(130,53,959,894));
        QVERIFY(nativeContentPixels({0,0,15,420}, {}, 15, 2, 2).isEmpty());
    }
};

void tst_WinScrollGeometry::roundedDocument_data()
{
    QTest::addColumn<QRect>("document");
    QTest::addColumn<qreal>("scale");
    QTest::addColumn<ChromiumFrame>("frame");
    QTest::addColumn<QRect>("expected");

    QTest::newRow("edge-restored-150") << QRect(77, 156, 1647, 914) << qreal(1.5)
        << ChromiumFrame::RoundedEdge << QRect(78, 157, 1623, 913);
    QTest::newRow("edge-maximized-150") << QRect(6, 120, 2549, 1242) << qreal(1.5)
        << ChromiumFrame::RoundedEdge << QRect(7, 121, 2525, 1241);
    QTest::newRow("edge-restored-100") << QRect(52, 104, 1096, 608) << qreal(1)
        << ChromiumFrame::RoundedEdge << QRect(52, 104, 1081, 607);
    QTest::newRow("edge-restored-125") << QRect(94, 140, 1323, 877) << qreal(1.25)
        << ChromiumFrame::RoundedEdge << QRect(97, 143, 1301, 873);
    QTest::newRow("edge-inset-100") << QRect(4, 80, 2552, 1308) << qreal(1)
        << ChromiumFrame::InsetEdge << QRect(4, 80, 2537, 1308);
    QTest::newRow("edge-inset-125") << QRect(5, 100, 2550, 1275) << qreal(1.25)
        << ChromiumFrame::InsetEdge << QRect(8, 103, 2528, 1271);
    QTest::newRow("edge-inset-150") << QRect(6, 120, 2549, 1242) << qreal(1.5)
        << ChromiumFrame::InsetEdge << QRect(7, 121, 2525, 1241);
    QTest::newRow("edge-inset-200") << QRect(8, 160, 2544, 1176) << qreal(2)
        << ChromiumFrame::InsetEdge << QRect(8, 160, 2514, 1176);
    QTest::newRow("chrome-restored-150") << QRect(71, 167, 1659, 909) << qreal(1.5)
        << ChromiumFrame::RoundedChrome << QRect(71, 167, 1636, 908);
}

void tst_WinScrollGeometry::roundedDocument()
{
    QFETCH(QRect, document);
    QFETCH(qreal, scale);
    QFETCH(ChromiumFrame, frame);
    QFETCH(QRect, expected);
    QCOMPARE(chromiumContentPixels(document, {}, scale, frame), expected);
}

void tst_WinScrollGeometry::percentSteps()
{
    // 125% display, 873 physical rows, 699 outward-rounded logical rows.
    constexpr double ratio = 873.0 / 2400;
    const auto next = [](double fraction, double view, double height, bool up) {
        return nextScrollPercent(fraction, view, height, up, height, 1.25, false);
    };
    QCOMPARE(*next(0, ratio, 873, false), 32500.0 / 1527);
    QCOMPARE(*next(1, ratio, 873, true), 100 - 32500.0 / 1527);
    QCOMPARE(*next(0.99, ratio, 873, false), 100.0);
    QCOMPARE(*next(0.01, ratio, 873, true), 0.0);
    QCOMPARE(*next(0, 0.5, 320, false), 37.5);
    QVERIFY(!next(1, ratio, 873, false));
    QVERIFY(!next(0, ratio, 873, true));
    QVERIFY(!next(-1, ratio, 873, true));
    QVERIFY(!next(0, 1, 873, false));
    QVERIFY(!next(0, 0, 873, false));
    QVERIFY(!next(0, ratio, 0, false));
    QVERIFY(!next(qQNaN(), ratio, 873, false));
    // Inner pane at 150% and a narrower cropped body.
    QCOMPARE(*nextScrollPercent(0, 0.5, 630, false, 630, 1.5, false) * 6.3, 234.0);
    QCOMPARE(*nextScrollPercent(0, 0.5, 630, false, 320, 1.5, false) * 6.3, 120.0);
    // The last input must stay inside the retained article even when
    // there is still room to scroll the surrounding document.
    QCOMPARE(scrollQuantum(1.5), 3.0);
    // Maximized Edge at 150%. A 1241-row viewport has two 12-row
    // corner bands. Keep the terminal request independent of that grid.
    const auto rounded = [](double offset, bool up, double body, std::optional<int> room = {}) {
        constexpr double travel = 6262;
        const auto percent = nextScrollPercent(offset / travel, 1242.0 / (1242 + travel),
                                               1242, up, body, 1.5, false, room, 12);
        return percent.value_or(-1) * travel / 100;
    };
    QCOMPARE(rounded(0, false, 1217 * 2.0 / 3), 300.0);
    QCOMPARE(rounded(300, false, 1217), 756.0);
    QCOMPARE(rounded(756, false, 1217), 1212.0);
    QCOMPARE(rounded(1212, true, 1217), 756.0);
    QCOMPARE(rounded(6261, false, 1217), 6262.0);
    QCOMPARE(rounded(300, false, 1217, 5), 303.0);
    QCOMPARE(*nextScrollPercent(0, 0.5, 1200, false, 1000, 1.5, false, 37), 3.0);
    QCOMPARE(*nextScrollPercent(0.5, 0.5, 1200, true, 1000, 1.5, false, 37), 47.0);
    QVERIFY(!nextScrollPercent(0, 0.5, 1200, false, 1000, 1.5, false, 2));
}

void tst_WinScrollGeometry::notepadSteps()
{
    // At 150% the measured provider reported a 378 px shift as
    // 378/545 of a range which the view size implied was 546 px.
    for (bool up : {false, true}) {
        const auto percent = nextScrollPercent(up ? 1 : 0, 1019.0 / 1565, 1019, up, 1013, 1.5, true);
        QVERIFY(percent);
        const double step = std::abs(*percent / 100 - (up ? 1 : 0)) * 546;
        QCOMPARE(step, 216.0);
        QVERIFY(std::abs(step / 545 * 546 - step) < 0.5);
    }
    // W14. Replay the measured provider independently of the request
    // planner. UIA echoes a continuous value even when the pixels snap.
    constexpr double ratio = 679.0 / 982;
    constexpr double travel = 849 * (1 - ratio) / ratio;
    for (bool up : {false, true}) {
        const auto percent = nextScrollPercent(up ? 1 : 0, ratio, 849, up, 845, 1.25, true);
        QVERIFY(percent);
        const double fraction = *percent / 100;
        const int visible = qRound(1.25 * std::floor(fraction * 303));
        QVERIFY(visible > 0 && visible < 378);
        QVERIFY(std::abs(fraction * travel - visible) <= 0.5);
        QVERIFY(std::abs((1 - fraction) * travel - (378 - visible)) <= 0.5);
        QCOMPARE(*nextScrollPercent(fraction, ratio, 849, up, 845, 1.25, true), up ? 0.0 : 100.0);
    }
}

void tst_WinScrollGeometry::logicalBounds_data()
{
    QTest::addColumn<QRectF>("physicalBounds");
    QTest::addColumn<QPoint>("screenOrigin");
    QTest::addColumn<qreal>("devicePixelRatio");
    QTest::addColumn<QRect>("expected");

    // #427: the right edge is 14 physical pixels beyond a 1920 px screen.
    QTest::newRow("chrome-right-overhang") << QRectF(356, 167, 1578, 975) << QPoint()
                                          << qreal(1.5) << QRect(237, 111, 1053, 651);
    QTest::newRow("maximized-150-percent") << QRectF(0, 131, 1920, 998) << QPoint()
                                           << qreal(1.5) << QRect(0, 87, 1280, 666);
    QTest::newRow("negative-origin-and-overhang") << QRectF(-1662, -210, 1200, 900)
        << QPoint(-1600, -192) << qreal(1.25) << QRect(-1650, -207, 961, 721);
    QTest::newRow("negative-origin-175") << QRectF(-1917, 141, 1600, 999)
                                         << QPoint(-1920, 0) << qreal(1.75) << QRect(-1919, 80, 915, 572);
    QTest::newRow("secondary-200") << QRectF(1921, 163, 1899, 997)
                                   << QPoint(1920, 0) << qreal(2) << QRect(1920, 81, 950, 499);
    QTest::newRow("unscaled") << QRectF(4, 80, 1912, 1068) << QPoint() << qreal(1)
                              << QRect(4, 80, 1912, 1068);
}

void tst_WinScrollGeometry::logicalBounds()
{
    QFETCH(QRectF, physicalBounds);
    QFETCH(QPoint, screenOrigin);
    QFETCH(qreal, devicePixelRatio);
    QFETCH(QRect, expected);

    QCOMPARE(logicalScrollBounds(physicalBounds, screenOrigin, devicePixelRatio), expected);
}

QTEST_APPLESS_MAIN(tst_WinScrollGeometry)
#include "tst_WinScrollGeometry.moc"
