#include <QtTest>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QLayout>
#include <QPushButton>
#include "colorwidgets/ColorDialog.h"
#include "colorwidgets/ColorWheel.h"
#include "colorwidgets/StyledColorDialog.h"
#include "colorwidgets/GradientSlider.h"
#include "colorwidgets/ColorPreview.h"

using snaptray::colorwidgets::ColorDialog;
using snaptray::colorwidgets::GradientSlider;

class TestColorDialog : public QObject
{
    Q_OBJECT
private slots:
    void dragStyledTitleBar()
    {
        snaptray::colorwidgets::StyledColorDialog dialog;
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* bar = dialog.layout()->itemAt(0)->widget();
        QVERIFY(bar);
        const QPoint delta(12, 8);
        const QPoint start = dialog.pos();
        const QPoint lowerHalf(bar->width() / 2, bar->height() * 3 / 4);
        QTest::mousePress(bar, Qt::LeftButton, {}, lowerHalf);
        QTest::mouseMove(bar, lowerHalf + delta);
        QTest::mouseRelease(bar, Qt::LeftButton, {}, lowerHalf);
        QCOMPARE(dialog.pos(), start + delta);

        const QPoint margin(bar->x() + lowerHalf.x(), bar->y() / 2);
        QTest::mousePress(&dialog, Qt::LeftButton, {}, margin);
        QTest::mouseMove(&dialog, margin + delta);
        QTest::mouseRelease(&dialog, Qt::LeftButton, {}, margin + delta);
        QCOMPARE(dialog.pos(), start + delta);
        auto* close = bar->findChild<QPushButton*>();
        QVERIFY(close);
        QTest::mouseClick(close, Qt::LeftButton);
        QVERIFY(!dialog.isVisible());
    }

    void wheelHueSurvivesNeutralColor_data()
    {
        QTest::addColumn<int>("level");
        QTest::newRow("white") << 255;
        QTest::newRow("gray") << 128;
        QTest::newRow("black") << 0;
    }

    void wheelHueSurvivesNeutralColor()
    {
        QFETCH(int, level);
        const QColor initial(level, level, level, 128);
        ColorDialog dialog(initial);
        auto* wheel = dialog.findChild<snaptray::colorwidgets::ColorWheel*>();
        auto* hue = dialog.findChild<GradientSlider*>("hueSlider");
        auto* saturation = dialog.findChild<GradientSlider*>("saturationSlider");
        auto* value = dialog.findChild<GradientSlider*>("valueSlider");
        QVERIFY(wheel && hue && saturation && value);
        wheel->setHue(120);
        QCOMPARE(dialog.color().toRgb(), initial);
        QCOMPARE(hue->value(), 120);
        saturation->setValue(255);
        value->setValue(255);
        QCOMPARE(dialog.color().toRgb(), QColor(0, 255, 0, initial.alpha()));
    }

    void droppingOnPreviewChangesSelectedColor()
    {
        ColorDialog dialog(Qt::red);
        auto* preview = dialog.findChild<snaptray::colorwidgets::ColorPreview*>();
        auto* ok = dialog.findChild<QPushButton*>("okButton");
        auto* green = dialog.findChild<GradientSlider*>("greenSlider");
        QVERIFY(preview && ok && green);
        QSignalSpy changed(&dialog, &ColorDialog::colorChanged);
        QSignalSpy selected(&dialog, &ColorDialog::colorSelected);
        const QColor dropped(0, 212, 15, 128);
        QMimeData mime;
        mime.setColorData(dropped);
        QDragEnterEvent enter(QPoint(1, 1), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(1, 1), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(preview, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(dialog.color(), dropped);
        QCOMPARE(green->value(), dropped.green());
        QCOMPARE(changed.count(), 1);
        ok->click();
        QCOMPARE(selected.count(), 1);
        QCOMPARE(selected.first().first().value<QColor>(), dropped);
    }

    void hsvThenRgbPreservesColor()
    {
        ColorDialog dialog(Qt::red);
        auto* hue = dialog.findChild<GradientSlider*>("hueSlider");
        auto* red = dialog.findChild<GradientSlider*>("redSlider");
        auto* green = dialog.findChild<GradientSlider*>("greenSlider");
        auto* blue = dialog.findChild<GradientSlider*>("blueSlider");
        QVERIFY(hue && red && green && blue);
        QSignalSpy changed(&dialog, &ColorDialog::colorChanged);
        hue->setValue(120);
        QCOMPARE(dialog.color().toRgb(), QColor(Qt::green));
        QCOMPARE(red->value(), 0);
        QCOMPARE(green->value(), 255);
        blue->setValue(1);
        QCOMPARE(dialog.color(), QColor(0, 255, 1));
        QCOMPARE(changed.count(), 2);
    }

    void rgbThenHsvPreservesColor()
    {
        ColorDialog dialog(Qt::blue);
        auto* red = dialog.findChild<GradientSlider*>("redSlider");
        auto* hue = dialog.findChild<GradientSlider*>("hueSlider");
        auto* saturation = dialog.findChild<GradientSlider*>("saturationSlider");
        QVERIFY(red && hue && saturation);
        QSignalSpy changed(&dialog, &ColorDialog::colorChanged);
        red->setValue(255);
        QCOMPARE(dialog.color(), QColor(Qt::magenta));
        QCOMPARE(hue->value(), 300);
        saturation->setValue(254);
        QCOMPARE(dialog.color(), QColor::fromHsv(300, 254, 255));
        QCOMPARE(changed.count(), 2);
    }
};

QTEST_MAIN(TestColorDialog)
#include "tst_ColorDialog.moc"
