#include <QtTest/QtTest>

#include "ImageColorSpaceHelper.h"
#include "region/RegionExportManager.h"
#include "region/SelectionDimensionLabel.h"
#include "utils/CoordinateHelper.h"
#include "settings/Settings.h"
#include "region/SelectionStateManager.h"
#include "annotations/AnnotationLayer.h"
#include "annotations/PolylineAnnotation.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QTemporaryDir>

namespace {

QPixmap makeHighDpiPixmap()
{
    QImage image(QSize(8, 8), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            image.setPixelColor(x, y, QColor(10 + x * 20, 15 + y * 17, 30 + (x + y) * 9));
        }
    }

    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(2.0);
    return pixmap;
}

RegionExportManager::PreparedExport makePreparedExport()
{
    RegionExportManager::PreparedExport prepared;
    prepared.image = QImage(QSize(8, 8), QImage::Format_ARGB32_Premultiplied);
    prepared.image.fill(QColor(40, 80, 120));
    prepared.pixmap = QPixmap::fromImage(prepared.image);
    return prepared;
}

constexpr auto kLastSaveDirectoryKey = "files/lastScreenshotSaveDirectory";

void configureSaveSettings(const QString& screenshotPath,
                           bool autoSave,
                           bool useLastSaveLocation,
                           const QString& rememberedDirectory)
{
    auto settings = SnapTray::getSettings();
    settings.setValue(QStringLiteral("files/autoSaveScreenshots"), autoSave);
    settings.setValue(QStringLiteral("files/filenameTemplate"),
                      QStringLiteral("capture.{ext}"));
    settings.setValue(QStringLiteral("files/screenshotPath"), screenshotPath);
    settings.setValue(QStringLiteral("files/useLastScreenshotSaveLocation"),
                      useLastSaveLocation);
    settings.setValue(QString::fromLatin1(kLastSaveDirectoryKey), rememberedDirectory);
    settings.sync();
}

struct SettingSnapshot
{
    bool existed = false;
    QVariant value;
};

} // namespace

class tst_RegionExportManager : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void testPrepareExport_NormalizesHighDpiCrop();
    void fractionalCropAcrossScreenMidpoint()
    {
        constexpr qreal dpr = 1.5;
        QImage source(2560, 1440, QImage::Format_RGB32);
        for (int y = 0; y < source.height(); ++y) {
            auto* line = reinterpret_cast<QRgb*>(source.scanLine(y));
            for (int x = 0; x < source.width(); ++x)
                line[x] = qRgb(x & 255, x >> 8, y & 255);
        }
        QPixmap background = QPixmap::fromImage(source);
        background.setDevicePixelRatio(dpr);
        RegionExportManager exporter;
        exporter.setBackgroundPixmap(background);
        exporter.setDevicePixelRatio(dpr);
        // Logical [851, 1707) covers [1276.5, 2560.5) before clipping.
        const auto result = exporter.prepareExport(QRect(851, 1, 856, 959), 0);
        QVERIFY(result.isValid());
        // QImage equality includes the display profile added on macOS.
        // Tag the independent crop without converting its pixel values.
        const auto expected = tagImageWithScreenColorSpace(source.copy(1276, 1, 1284, 1439), nullptr);
        QCOMPARE(result.image.devicePixelRatio(), 1.0);
        QCOMPARE(result.image.convertToFormat(source.format()), expected);
    }
    void invalidCutout_data()
    {
        QTest::addColumn<QString>("reason");
        for (auto reason : {"source key", "crop", "mask size", "mask format", "foreground size"})
            QTest::newRow(reason) << QString::fromLatin1(reason);
    }

    void invalidCutout()
    {
        QFETCH(QString, reason);
        const auto source = makeHighDpiPixmap();
        RegionExportManager exporter;
        exporter.setBackgroundPixmap(source);
        exporter.setDevicePixelRatio(2);
        const QRect area(1, 1, 2, 2);
        const QRect pixels(2, 2, 4, 4);
        QImage mask(pixels.size(), QImage::Format_Grayscale8);
        mask.fill(255);
        RegionExportManager::Cutout cutout{source.cacheKey(), pixels, mask, source.copy(pixels)};
        QVERIFY(exporter.prepareExport(area, 0, &cutout).isValid());
        if (reason == "source key") {
            QPixmap replacement(source.size());
            replacement.fill(Qt::green);
            exporter.setBackgroundPixmap(replacement);
        } else if (reason == "crop") cutout.pixels.translate(1, 0);
        else if (reason == "mask size") cutout.mask = mask.copy(0, 0, 3, 4);
        else if (reason == "mask format") cutout.mask = mask.convertToFormat(QImage::Format_RGB32);
        else if (reason == "foreground size") cutout.foreground = source;

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
            QStringLiteral("^RegionExportManager: cutout %1 mismatch").arg(reason)));
        const auto rejected = exporter.prepareExport(area, 0, &cutout);
        QVERIFY(rejected.image.isNull() && rejected.pixmap.isNull());
        QVERIFY(exporter.prepareExport(area).isValid());
    }

    void fractionalSelectionUsesActualPixels()
    {
        QPixmap source(200, 200);
        source.fill(Qt::blue);
        RegionExportManager exporter;
        exporter.setBackgroundPixmap(source);
        exporter.setDevicePixelRatio(1.25);
        const auto image = exporter.prepareExport(QRect(3, 3, 100, 100), 8).image;
        QCOMPARE(image.size(), QSize(126, 126));
        QCOMPARE(image.pixelColor(125, 60).alpha(), 255);
        QCOMPARE(image.pixelColor(60, 125).alpha(), 255);
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);

        const QSize pixels(2560, 1440);
        const QRect full(0, 0, 1707, 960);
        QCOMPARE(CoordinateHelper::selectionPixels(full, 1.5, pixels).size(), pixels);
#ifndef Q_OS_MACOS
        QCOMPARE(SelectionDimensionLabel::widgetLabel(full, 1.5, pixels),
                 SelectionDimensionLabel::widgetLabel(pixels, 1.5));
#endif
    }
    void testBoundedSelectionMatchesExportAndAnnotationCoordinates();
    void testCreateSaveRequest_ManualUsesRememberedDirectory();
    void testCreateSaveRequest_ManualUsesScreenshotDirectoryWhenDisabled();
    void testCreateSaveRequest_CancelPreservesRememberedDirectory();
    void testCreateSaveRequest_AutoSaveUsesScreenshotDirectoryAndSkipsDialog();
    void testSavePreparedExportAsync_RemembersDirectoryAfterSuccess();
    void testAutoSaveCollisionUsesSnapshotAndReportsFinalPath();
    void testSavePreparedExportAsync_DoesNotRememberWhenRequestDisablesIt();
    void testSavePreparedExportAsync_DoesNotRememberAfterFailure();

private:
    QHash<QString, SettingSnapshot> m_settingSnapshots;
};

void tst_RegionExportManager::init()
{
    auto settings = SnapTray::getSettings();
    const QStringList keys = {
        QStringLiteral("files/autoSaveScreenshots"),
        QStringLiteral("files/filenameTemplate"),
        QStringLiteral("files/lastScreenshotSaveDirectory"),
        QStringLiteral("files/screenshotPath"),
        QStringLiteral("files/useLastScreenshotSaveLocation"),
    };

    m_settingSnapshots.clear();
    for (const QString& key : keys) {
        m_settingSnapshots.insert(key, {settings.contains(key), settings.value(key)});
        settings.remove(key);
    }
    settings.sync();
}

void tst_RegionExportManager::cleanup()
{
    auto settings = SnapTray::getSettings();
    for (auto it = m_settingSnapshots.cbegin(); it != m_settingSnapshots.cend(); ++it) {
        if (it.value().existed) {
            settings.setValue(it.key(), it.value().value);
        } else {
            settings.remove(it.key());
        }
    }
    settings.sync();
    m_settingSnapshots.clear();
}

void tst_RegionExportManager::testPrepareExport_NormalizesHighDpiCrop()
{
    const QPixmap background = makeHighDpiPixmap();
    const QImage sourceImage = background.toImage();

    RegionExportManager manager;
    manager.setBackgroundPixmap(background);
    manager.setDevicePixelRatio(2.0);

    const RegionExportManager::PreparedExport prepared = manager.prepareExport(QRect(1, 1, 2, 2), 0);
    QVERIFY(prepared.isValid());
    QCOMPARE(prepared.pixmap.devicePixelRatio(), 2.0);
    QCOMPARE(prepared.image.devicePixelRatio(), 1.0);
    QCOMPARE(prepared.image.size(), QSize(4, 4));

    for (int y = 0; y < prepared.image.height(); ++y) {
        for (int x = 0; x < prepared.image.width(); ++x) {
            QCOMPARE(prepared.image.pixelColor(x, y), sourceImage.pixelColor(x + 2, y + 2));
        }
    }
}

void tst_RegionExportManager::testCreateSaveRequest_ManualUsesRememberedDirectory()
{
    QTemporaryDir screenshotDirectory;
    QTemporaryDir rememberedDirectory;
    QTemporaryDir chosenDirectory;
    QVERIFY(screenshotDirectory.isValid());
    QVERIFY(rememberedDirectory.isValid());
    QVERIFY(chosenDirectory.isValid());

    configureSaveSettings(
        screenshotDirectory.path(), false, true, rememberedDirectory.path());

    SnapTray::getSettings().setValue(QStringLiteral("files/filenameTemplate"),
                                     QStringLiteral("{windowTitle}.{ext}"));
    const QString chosenPath = chosenDirectory.filePath(QStringLiteral("chosen.png"));
    QString observedDefaultPath;
    bool dialogCalled = false;
    RegionExportManager manager;
    manager.m_windowTitle = QString(251, 'a');
    manager.m_saveFileDialog = [&](QWidget*, const QString&, const QString& defaultPath,
                                   const QString&) {
        dialogCalled = true;
        observedDefaultPath = defaultPath;
        return chosenPath;
    };

    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));

    QVERIFY(dialogCalled);
    QCOMPARE(QFileInfo(observedDefaultPath).absolutePath(), rememberedDirectory.path());
    const QString suggested = QFileInfo(observedDefaultPath).fileName();
    QVERIFY(suggested.startsWith("aaa"));
    QVERIFY(suggested.endsWith(".png"));
    QVERIFY(suggested.size() <= 248);
    QCOMPARE(request.filePath, chosenPath);
    QVERIFY(!request.autoSave);
    QVERIFY(request.rememberDirectoryOnSuccess);
    QVERIFY(!request.cancelled);
    QVERIFY(request.isValid());
}

void tst_RegionExportManager::testCreateSaveRequest_ManualUsesScreenshotDirectoryWhenDisabled()
{
    QTemporaryDir screenshotDirectory;
    QTemporaryDir rememberedDirectory;
    QTemporaryDir chosenDirectory;
    QVERIFY(screenshotDirectory.isValid());
    QVERIFY(rememberedDirectory.isValid());
    QVERIFY(chosenDirectory.isValid());

    configureSaveSettings(
        screenshotDirectory.path(), false, false, rememberedDirectory.path());

    const QString chosenPath = chosenDirectory.filePath(QStringLiteral("chosen.png"));
    QString observedDefaultPath;
    RegionExportManager manager;
    manager.m_saveFileDialog = [&](QWidget*, const QString&, const QString& defaultPath,
                                   const QString&) {
        observedDefaultPath = defaultPath;
        return chosenPath;
    };

    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));

    QCOMPARE(QFileInfo(observedDefaultPath).absolutePath(), screenshotDirectory.path());
    QCOMPARE(request.filePath, chosenPath);
    QVERIFY(!request.autoSave);
    QVERIFY(!request.rememberDirectoryOnSuccess);
    QVERIFY(!request.cancelled);
    QVERIFY(request.isValid());
}

void tst_RegionExportManager::testCreateSaveRequest_CancelPreservesRememberedDirectory()
{
    QTemporaryDir screenshotDirectory;
    QTemporaryDir rememberedDirectory;
    QVERIFY(screenshotDirectory.isValid());
    QVERIFY(rememberedDirectory.isValid());

    configureSaveSettings(
        screenshotDirectory.path(), false, true, rememberedDirectory.path());

    QString observedDefaultPath;
    RegionExportManager manager;
    manager.m_saveFileDialog = [&](QWidget*, const QString&, const QString& defaultPath,
                                   const QString&) {
        observedDefaultPath = defaultPath;
        return QString();
    };

    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));

    QCOMPARE(QFileInfo(observedDefaultPath).absolutePath(), rememberedDirectory.path());
    QVERIFY(request.filePath.isEmpty());
    QVERIFY(!request.autoSave);
    QVERIFY(request.rememberDirectoryOnSuccess);
    QVERIFY(request.cancelled);
    QVERIFY(!request.isValid());
    QCOMPARE(SnapTray::getSettings().value(kLastSaveDirectoryKey).toString(),
             rememberedDirectory.path());
}

void tst_RegionExportManager::testCreateSaveRequest_AutoSaveUsesScreenshotDirectoryAndSkipsDialog()
{
    QTemporaryDir screenshotDirectory;
    QTemporaryDir rememberedDirectory;
    QVERIFY(screenshotDirectory.isValid());
    QVERIFY(rememberedDirectory.isValid());

    configureSaveSettings(
        screenshotDirectory.path(), true, true, rememberedDirectory.path());

    bool dialogCalled = false;
    RegionExportManager manager;
    manager.m_saveFileDialog = [&](QWidget*, const QString&, const QString&, const QString&) {
        dialogCalled = true;
        return QString();
    };

    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));

    QVERIFY(!dialogCalled);
    QCOMPARE(QFileInfo(request.filePath).absolutePath(), screenshotDirectory.path());
    const auto retry = manager.createManualSaveRequest(QRect(0, 0, 320, 180));
    QVERIFY(dialogCalled);
    QVERIFY(retry.cancelled);
    QVERIFY(!retry.autoSave);
    QVERIFY(manager.createSaveRequest(QRect(0, 0, 320, 180)).autoSave);
    QVERIFY(request.autoSave);
    QVERIFY(!request.rememberDirectoryOnSuccess);
    QVERIFY(!request.cancelled);
    QVERIFY(request.isValid());
    QCOMPARE(SnapTray::getSettings().value(kLastSaveDirectoryKey).toString(),
             rememberedDirectory.path());
}

void tst_RegionExportManager::testBoundedSelectionMatchesExportAndAnnotationCoordinates()
{
    QPixmap source(128, 96);
    source.fill(Qt::blue);
    source.setDevicePixelRatio(2);
    SelectionStateManager selection;
    selection.setBounds(QRect(0, 0, 64, 48));
    selection.startSelection(QPoint(20, 20));
    selection.updateSelection(QPoint(200, 200));
    selection.finishSelection();
    QCOMPARE(selection.selectionRect(), QRect(20, 20, 44, 28));
    AnnotationLayer layer;
    layer.addItem(std::make_unique<PolylineAnnotation>(
        QVector<QPoint>{{28, 24}, {40, 24}}, Qt::red, 3, LineEndStyle::None));
    RegionExportManager exporter;
    exporter.setBackgroundPixmap(source);
    exporter.setDevicePixelRatio(2);
    exporter.setAnnotationLayer(&layer);
    const auto prepared = exporter.prepareExport(selection.selectionRect(), 0);
    QVERIFY(prepared.isValid());
    QCOMPARE(prepared.image.size(), QSize(88, 56));
    QCOMPARE(prepared.image.pixelColor(0, 0), QColor(Qt::blue));
    QCOMPARE(prepared.image.pixelColor(20, 8), QColor(Qt::red));

    const auto full = exporter.getSelectedRegion(QRect(0, 0, 64, 48));
    QCOMPARE(full.toImage().pixelColor(60, 48), QColor(Qt::red));
    QCOMPARE(source.toImage().pixelColor(60, 48), QColor(Qt::blue));
}

void tst_RegionExportManager::testAutoSaveCollisionUsesSnapshotAndReportsFinalPath()
{
    QTemporaryDir directory;
    QTemporaryDir changedDirectory;
    QVERIFY(directory.isValid());
    QVERIFY(changedDirectory.isValid());
    configureSaveSettings(directory.path(), true, false, {});
    RegionExportManager first, second;
    const auto a = first.createSaveRequest(QRect(0, 0, 320, 180));
    const auto b = second.createSaveRequest(QRect(0, 0, 320, 180));
    QCOMPARE(a.filePath, b.filePath);
    QVERIFY(a.uniqueSave.has_value());
    // Later settings changes must not redirect an already prepared save.
    configureSaveSettings(changedDirectory.path(), true, false, {});
    auto red = makePreparedExport();
    red.image.fill(Qt::red);
    auto blue = makePreparedExport();
    blue.image.fill(Qt::blue);
    QSignalSpy firstDone(&first, &RegionExportManager::saveCompleted);
    QSignalSpy secondDone(&second, &RegionExportManager::saveCompleted);
    first.savePreparedExportAsync(red, a);
    QTRY_COMPARE_WITH_TIMEOUT(firstDone.count(), 1, 5000);
    second.savePreparedExportAsync(blue, b);
    QTRY_COMPARE_WITH_TIMEOUT(secondDone.count(), 1, 5000);
    const QString firstPath = firstDone.first().at(2).toString();
    const QString secondPath = secondDone.first().at(2).toString();
    QVERIFY(firstPath != secondPath);
    QCOMPARE(QFileInfo(firstPath).absolutePath(), directory.path());
    QCOMPARE(QFileInfo(secondPath).absolutePath(), directory.path());
    QCOMPARE(QImage(firstPath).pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(QImage(secondPath).pixelColor(0, 0), QColor(Qt::blue));
    QVERIFY(QDir(changedDirectory.path()).entryList(QDir::Files).isEmpty());
}

void tst_RegionExportManager::testSavePreparedExportAsync_RemembersDirectoryAfterSuccess()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString outputDirectory = tempDir.filePath(QStringLiteral("chosen"));
    QVERIFY(QDir().mkpath(outputDirectory));
    const QString filePath = outputDirectory + QStringLiteral("/screenshot.png");
    const QString previousDirectory = tempDir.filePath(QStringLiteral("previous"));
    QVERIFY(QDir().mkpath(previousDirectory));

    configureSaveSettings(tempDir.path(), false, true, previousDirectory);

    RegionExportManager manager;
    manager.m_saveFileDialog = [filePath](QWidget*, const QString&, const QString&, const QString&) {
        return filePath;
    };
    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));
    QCOMPARE(request.filePath, filePath);
    QVERIFY(request.rememberDirectoryOnSuccess);

    QSignalSpy completedSpy(&manager, &RegionExportManager::saveCompleted);
    QSignalSpy failedSpy(&manager, &RegionExportManager::saveFailed);

    manager.savePreparedExportAsync(makePreparedExport(), request);

    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 5000);
    QCOMPARE(failedSpy.count(), 0);
    QVERIFY(QFileInfo::exists(filePath));
    QCOMPARE(SnapTray::getSettings().value(kLastSaveDirectoryKey).toString(),
             QFileInfo(filePath).absolutePath());
}

void tst_RegionExportManager::testSavePreparedExportAsync_DoesNotRememberWhenRequestDisablesIt()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString filePath = tempDir.filePath(QStringLiteral("screenshot.png"));
    const QString previousDirectory = tempDir.filePath(QStringLiteral("previous"));
    QVERIFY(QDir().mkpath(previousDirectory));

    configureSaveSettings(tempDir.path(), false, false, previousDirectory);

    RegionExportManager manager;
    manager.m_saveFileDialog = [filePath](QWidget*, const QString&, const QString&, const QString&) {
        return filePath;
    };
    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));
    QCOMPARE(request.filePath, filePath);
    QVERIFY(!request.rememberDirectoryOnSuccess);

    QSignalSpy completedSpy(&manager, &RegionExportManager::saveCompleted);
    QSignalSpy failedSpy(&manager, &RegionExportManager::saveFailed);

    manager.savePreparedExportAsync(makePreparedExport(), request);

    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 5000);
    QCOMPARE(failedSpy.count(), 0);
    QVERIFY(QFileInfo::exists(filePath));
    QCOMPARE(SnapTray::getSettings().value(kLastSaveDirectoryKey).toString(), previousDirectory);
}

void tst_RegionExportManager::testSavePreparedExportAsync_DoesNotRememberAfterFailure()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString previousDirectory = tempDir.filePath(QStringLiteral("previous"));
    QVERIFY(QDir().mkpath(previousDirectory));
    const QString filePath = tempDir.filePath(QStringLiteral("screenshot.png"));
    QVERIFY(QDir().mkpath(filePath));
    QVERIFY(QFileInfo(filePath).isDir());
    QVERIFY(QFileInfo(filePath).absoluteDir().exists());

    configureSaveSettings(tempDir.path(), false, true, previousDirectory);

    RegionExportManager manager;
    manager.m_saveFileDialog = [filePath](QWidget*, const QString&, const QString&, const QString&) {
        return filePath;
    };
    const auto request = manager.createSaveRequest(QRect(0, 0, 320, 180));
    QCOMPARE(request.filePath, filePath);
    QVERIFY(request.rememberDirectoryOnSuccess);

    QSignalSpy completedSpy(&manager, &RegionExportManager::saveCompleted);
    QSignalSpy failedSpy(&manager, &RegionExportManager::saveFailed);

    manager.savePreparedExportAsync(makePreparedExport(), request);

    QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
    QCOMPARE(completedSpy.count(), 0);
    QVERIFY(QFileInfo(filePath).isDir());
    QCOMPARE(SnapTray::getSettings().value(kLastSaveDirectoryKey).toString(), previousDirectory);
}

QTEST_MAIN(tst_RegionExportManager)
#include "tst_RegionExportManager.moc"
