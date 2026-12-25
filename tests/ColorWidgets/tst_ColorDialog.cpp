#include <QtTest>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPushButton>
#include "colorwidgets/ColorDialog.h"
#include "colorwidgets/GradientSlider.h"
#include "colorwidgets/ColorPreview.h"

using snaptray::colorwidgets::ColorDialog;
using snaptray::colorwidgets::GradientSlider;

class TestColorDialog : public QObject
{
    Q_OBJECT
private slots:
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
