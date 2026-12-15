#include "ReviewImage.h"
#include "ui/DesignSystem.h"

#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QQmlEngine>
#include <QtQuickTest/quicktest.h>
#include <QtQml/qqmlextensionplugin.h>
#include <QtTest>

Q_IMPORT_QML_PLUGIN(SnapTrayQmlPlugin)

using SnapTray::ReviewModel;

namespace {
// Deterministic row evidence, independent of any untracked local fixture.
QImage rows()
{
    QImage image(960, 2600, QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y)
        std::fill_n(reinterpret_cast<QRgb*>(image.scanLine(y)), image.width(),
                    qRgb(y & 255, (y >> 8) & 255, 120));
    return image;
}

QQuickItem* item(QQuickItem* root, const QString& name)
{
    if (root->objectName() == name) return root;
    for (auto* child : root->childItems())
        if (auto* result = item(child, name)) return result;
    return nullptr;
}

void click(QQuickView& view, const QString& name)
{
    QTest::qWait(50);
    // Visibility changes move buttons only after the next polish; on a busy
    // runner a fixed wait can leave stale geometry and the click misses.
    QVERIFY(QQuickTest::qWaitForPolish(&view));
    auto* button = item(view.rootObject(), name);
    QVERIFY2(button && button->isEnabled() && button->isVisible(), qPrintable(name));
    const auto center = button->mapToScene(button->boundingRect().center()).toPoint();
    QVERIFY2(QRect(QPoint(), view.size()).contains(center), qPrintable(name));
    QTest::mouseClick(&view, Qt::LeftButton, {}, center);
}

void open(QQuickView& view, ReviewModel& model)
{
    view.engine()->addImportPath(QStringLiteral("qrc:/"));
    view.setInitialProperties({{"review", QVariant::fromValue(&model)}});
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.setSource(QUrl(QStringLiteral("qrc:/review/ScrollReview.qml")));
    QCOMPARE(view.status(), QQuickView::Ready);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    // Window-context Shortcuts (Escape, Home, End) only fire for the focus window.
    view.requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(&view));
    QTest::qWait(40);
}

void evidence(QQuickView& view, const QString& name)
{
    const auto dir = qEnvironmentVariable("SNAPTRAY_SCROLL_REVIEW_EVIDENCE");
    if (dir.isEmpty()) return;
    QTest::qWait(250);
    const auto image = view.grabWindow();
    QVERIFY(!image.isNull());
    QVERIFY(image.save(QDir(dir).filePath(name + ".png")));
}
}

class tst_Review : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle("Basic");
        SnapTray::registerReviewTypes();
    }

    void init()
    {
        QTest::failOnWarning(QRegularExpression(".*(ReferenceError|TypeError|qrc:/review/|Binding loop).*"));
    }

    void untrustedInput()
    {
        ReviewModel model;
        QTemporaryFile file;
        QVERIFY(file.open());
        QVERIFY(rows().save(&file, "PNG"));
        file.close();
        QVERIFY(!model.load(file.fileName()));
        QVERIFY(model.image().isNull());
        QVERIFY(!model.error().isEmpty());
        model.start({0, 0, 300, 300});
        QCOMPARE(model.phase(), ReviewModel::Selecting);
    }

    void session()
    {
        const auto input = rows();
        ReviewModel model(input);
        const QRect region(55, 130, 480, 350);
        model.start(region);
        model.finish();
        QCOMPARE(model.phase(), ReviewModel::Capturing);
        model.moveTo(210);
        QVERIFY(!model.canFinish());
        QTRY_VERIFY(model.canFinish());
        model.moveTo(320);
        QTRY_VERIFY(model.canFinish());
        QCOMPARE(model.accepted(), QRect(55, 130, 480, 540));
        model.finish();
        QCOMPARE(model.phase(), ReviewModel::Checking);
        QTRY_COMPARE(model.phase(), ReviewModel::Reviewing);
        QVERIFY(model.segment());
        QCOMPARE(model.image(), input.copy(model.accepted()));
        model.reset();
        QCOMPARE(model.image(), input);
        QVERIFY(!model.segment());
    }

    void rejectsUnsafeMotion()
    {
        ReviewModel model(rows());
        const QRect region(0, 200, 480, 400);
        for (int badTop : {199, 400, 2700}) {
            model.reset();
            model.start(region);
            model.moveTo(badTop);
            QTRY_COMPARE(model.phase(), ReviewModel::Rejected);
            QVERIFY(!model.segment());
            QVERIFY(!model.canFinish());
            QVERIFY(model.accepted().isEmpty());
        }
        model.reset();
        model.start({30, 0, 20, 10});
        QCOMPARE(model.phase(), ReviewModel::Rejected);
        QImage blank(320, 720, QImage::Format_ARGB32);
        blank.fill(Qt::white);
        ReviewModel weak(blank);
        weak.start({0, 0, 320, 300});
        weak.moveTo(50);
        QTRY_COMPARE(weak.phase(), ReviewModel::Rejected);
    }

    void cancelAndRestart()
    {
        ReviewModel model(rows());
        model.start({0, 0, 600, 480});
        model.moveTo(80);
        QTRY_VERIFY(model.canFinish());
        model.finish();
        model.cancel();
        QCOMPARE(model.phase(), ReviewModel::Cancelled);
        model.reset();
        model.start({15, 300, 320, 400});
        model.moveTo(360);
        QTRY_VERIFY(model.canFinish());
        QCOMPARE(model.accepted(), QRect(15, 300, 320, 460));
        model.cancel();
        QVERIFY(!model.segment());
        QVERIFY(!model.busy());
    }

    void controls()
    {
        ReviewModel model(rows());
        QQuickView view;
        open(view, model);
        auto* viewport = item(view.rootObject(), "viewport");
        QVERIFY(viewport);
        click(view, "draw");
        const auto origin = viewport->mapToScene(QPointF(50, 40)).toPoint();
        const auto end = origin + QPoint(420, 300);
        QTest::mousePress(&view, Qt::LeftButton, {}, origin);
        QTest::mouseMove(&view, end);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, end);
        click(view, "start");
        QCOMPARE(model.phase(), ReviewModel::Capturing);
        QVERIFY(model.accepted().x() > 0 && model.accepted().width() < model.size().width());
        QTRY_VERIFY(!item(view.rootObject(), "finish")->isEnabled());
        click(view, "advance");
        QTRY_VERIFY(model.canFinish());
        const auto first = model.accepted();
        click(view, "advance");
        QTRY_VERIFY(model.canFinish());
        QVERIFY(model.accepted().height() > first.height());
        click(view, "finish");
        QTRY_COMPARE(model.phase(), ReviewModel::Reviewing);
        QVERIFY(model.segment());
        QTest::qWait(80);
        click(view, "back");
        QCOMPARE(model.phase(), ReviewModel::Selecting);
        click(view, "start");
        QCOMPARE(model.phase(), ReviewModel::Capturing);
        QTest::keyClick(&view, Qt::Key_Escape);
        QTRY_COMPARE(model.phase(), ReviewModel::Cancelled);
        click(view, "back");
        click(view, "start");
        QCOMPARE(model.phase(), ReviewModel::Capturing);
        view.resize(760, 550);
        QTRY_COMPARE(model.phase(), ReviewModel::Cancelled);
    }

    void preview()
    {
        ReviewModel model(rows());
        QQuickView view;
        open(view, model);
        click(view, "inspect");
        QCOMPARE(model.phase(), ReviewModel::Reviewing);
        QTest::qWait(50);
        click(view, "zoomIn");
        click(view, "bottom");
        auto* viewport = item(view.rootObject(), "viewport");
        QVERIFY(viewport);
        const auto bottom = viewport->property("contentY").toReal();
        QVERIFY(bottom > 0);
        const auto original = model.image();
        for (int mode : {1, 2, 0}) {
            click(view, "theme" + QString::number(mode));
            QCOMPARE(model.appearance(), mode);
            if (mode) QCOMPARE(DesignSystem::instance().isDarkMode(), mode == 2);
            QCOMPARE(viewport->property("contentY").toReal(), bottom);
            QCOMPARE(view.rootObject()->property("zoom").toReal(), 1.25);
            QCOMPARE(model.image(), original);
        }
        click(view, "overview");
        QVERIFY(viewport->property("contentY").toReal() < bottom);
    }

    void verifiedFiles()
    {
        const auto dir = qEnvironmentVariable("SNAPTRAY_SCROLL_REVIEW_FIXTURES");
        if (dir.isEmpty()) QSKIP("Set SNAPTRAY_SCROLL_REVIEW_FIXTURES to review local measured PNGs");
        ReviewModel model;
        QQuickView view;
        open(view, model);
        for (const auto* file : {"article", "debian", "rfc", "w3"}) {
            QVERIFY(model.load(QDir(dir).filePath(QString::fromLatin1(file) + ".png")));
            QCOMPARE(model.size().width(), 1920);
            const auto original = model.image();
            QTest::qWait(80);
            if (QString::fromLatin1(file) == "w3") {
                model.setAppearance(1);
                evidence(view, "selection");
            }
            click(view, "start");
            click(view, "advance");
            QTRY_VERIFY_WITH_TIMEOUT(model.canFinish() || !model.error().isEmpty(), 3500);
            QVERIFY2(model.canFinish(), qPrintable(model.error()));
            if (QString::fromLatin1(file) == "w3") evidence(view, "capture");
            click(view, "finish");
            QTRY_COMPARE(model.phase(), ReviewModel::Reviewing);
            QCOMPARE(model.image(), original.copy(model.accepted()));
            model.reset();
            model.inspect();
        }
        model.setAppearance(2);
        evidence(view, "preview-dark");
        model.setAppearance(1);
        evidence(view, "preview-light");
        model.reset();
        QTest::qWait(80);
        click(view, "draw");
        auto* viewport = item(view.rootObject(), "viewport");
        const auto from = viewport->mapToScene(QPointF(30, 35)).toPoint();
        const auto to = from + QPoint(670, 380);
        QTest::mousePress(&view, Qt::LeftButton, {}, from);
        QTest::mouseMove(&view, to);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, to);
        evidence(view, "selection-box");
    }
};

QTEST_MAIN(tst_Review)
#include "tst_Review.moc"
