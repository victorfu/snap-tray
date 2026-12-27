#include <QtTest>

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QPixmap>
#include <QScreen>
#include <QTemporaryDir>
#include <utility>
#include <QDir>
#include <QProcess>
#include <QImageWriter>
#include <QScopeGuard>
#include <condition_variable>
#include <future>
#include <mutex>
#ifndef Q_OS_WIN
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "utils/ImageSaveUtils.h"
#include "ImageSaveUtilsTestAccess.h"

class tst_ImageSaveUtils : public QObject
{
    Q_OBJECT

private slots:
    void testSavePngSuccess();
    void testSaveWithoutExtensionDefaultsToPng();
    void testUnsupportedExtensionFails();
    void testOpenFailureReportsError();
    void testOverwriteExistingFile();
    void testJpegQualityReachesEncoder();
    void testQualityLeavesPngLossless();
    void testJpegComposesTransparencyOntoWhite();
    void testJpegFlatteningKeepsMetadata();
    void testUniqueSaveHonorsQuality();
    void testSaveEncodedWritesExactBytes();
    void testSaveEncodedFailureKeepsExistingFile();
    void testReadOnlyDirectoryPreservesOriginal();
    void testSaveImageWithColorSpacePreservesProfile();
    void testUniqueConcurrentThreads();
    void testUniqueConcurrentProcesses();
    void testUniqueCounterAndUuidCollisions();
    void testUniquePreservesSymlink();
    void testUniqueFailureCleansTemporaryFile();
    void testUniqueEncodingFailure();
    void testUniquePreservesOutputPermissions_data();
    void testUniquePreservesOutputPermissions();
#ifdef Q_OS_MACOS
    void testPixmapRoundTripPreservesTaggedColorSpace();
    void testSavePixmapPreservesTaggedColorSpace();
    void testSavePixmapAppliesScreenColorSpaceWhenMissing();
#endif
};

namespace {
QImage solidImage(Qt::GlobalColor color)
{
    QImage image(24, 24, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
void writeSentinel(const QString& path)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    QCOMPARE(file.write("sentinel"), qint64(8));
}
}

void tst_ImageSaveUtils::testUniqueConcurrentThreads()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ImageSaveUtils::UniqueSaveSpec spec{dir.path(), "same.png", {}};
    std::mutex mutex;
    std::condition_variable ready;
    int arrived = 0;
    auto worker = [&](Qt::GlobalColor color) {
        bool first = true;
        return ImageSaveUtilsTestAccess::save(solidImage(color), spec,
            [&](const QString& source, const QString& destination) {
                if (first) {
                    first = false;
                    std::unique_lock<std::mutex> lock(mutex);
                    ++arrived;
                    ready.notify_all();
                    if (!ready.wait_for(lock, std::chrono::seconds(10), [&] { return arrived == 2; }))
                        return SnapTray::FilePublishResult{SnapTray::FilePublishStatus::Failed, "barrier timeout"};
                }
                return SnapTray::publishFileNoReplace(source, destination);
            });
    };
    auto first = std::async(std::launch::async, worker, Qt::red);
    auto second = std::async(std::launch::async, worker, Qt::blue);
    const auto a = first.get();
    const auto b = second.get();
    QVERIFY2(a.success, qPrintable(a.error.message));
    QVERIFY2(b.success, qPrintable(b.error.message));
    QVERIFY(a.filePath != b.filePath);
    QCOMPARE(QImage(a.filePath), solidImage(Qt::red));
    QCOMPARE(QImage(b.filePath), solidImage(Qt::blue));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
}

void tst_ImageSaveUtils::testUniqueConcurrentProcesses()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString program = QCoreApplication::applicationDirPath() + "/Utils_UniqueImageSaveProcess";
    QProcess first, second;
    first.start(program, {dir.path(), "red"});
    second.start(program, {dir.path(), "blue"});
    for (QProcess* process : {&first, &second}) {
        QVERIFY(process->waitForStarted());
        QTRY_VERIFY_WITH_TIMEOUT(process->canReadLine(), 10000);
        QCOMPARE(process->readLine().trimmed(), QByteArray("ready"));
    }
    for (QProcess* process : {&first, &second})
        QCOMPARE(process->write("go\n"), qint64(3));
    for (QProcess* process : {&first, &second}) {
        QVERIFY(process->waitForFinished(10000));
        QCOMPARE(process->exitStatus(), QProcess::NormalExit);
        QCOMPARE(process->exitCode(), 0);
    }
    const QString a = QString::fromUtf8(first.readAllStandardOutput()).trimmed();
    const QString b = QString::fromUtf8(second.readAllStandardOutput()).trimmed();
    QVERIFY(a != b);
    QCOMPARE(QImage(a), solidImage(Qt::red));
    QCOMPARE(QImage(b), solidImage(Qt::blue));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
}

void tst_ImageSaveUtils::testUniqueCounterAndUuidCollisions()
{
    for (const QString& templ : {QString("same.png"), QString("same_{#}.png")}) {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ImageSaveUtils::UniqueSaveSpec spec{dir.path(), templ, {}};
        spec.context.outputDir = dir.path();
        const QString initial = FilenameTemplateEngine::renderFilename(templ, spec.context).filename;
        for (int i = 0; i <= 100; ++i)
            writeSentinel(dir.filePath(FilenameTemplateEngine::collisionFilename(templ, spec.context, initial, i)));
        int attempts = 0;
        QString temporaryPath;
        auto publish = [&](const QString& source, const QString& destination) {
            if (temporaryPath.isEmpty()) temporaryPath = source;
            if (source != temporaryPath || QImage(source) != solidImage(Qt::red))
                return SnapTray::FilePublishResult{SnapTray::FilePublishStatus::Failed, "incomplete or re-encoded source"};
            ++attempts;
            return SnapTray::publishFileNoReplace(source, destination);
        };
        auto saved = ImageSaveUtilsTestAccess::save(solidImage(Qt::red), spec, publish, "fixed");
        QVERIFY2(saved.success, qPrintable(saved.error.message));
        QCOMPARE(attempts, 102);
        QVERIFY(saved.filePath.endsWith("same_fixed.png"));
        QVERIFY(!QFile::exists(temporaryPath));
        saved = ImageSaveUtilsTestAccess::save(solidImage(Qt::red), spec, {}, "fixed");
        QVERIFY(!saved.success);
        QCOMPARE(saved.error.stage, QString("commit"));
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 102);
        QFile sentinel(dir.filePath(initial));
        QVERIFY(sentinel.open(QIODevice::ReadOnly));
        QCOMPARE(sentinel.readAll(), QByteArray("sentinel"));
    }
}

void tst_ImageSaveUtils::testUniquePreservesSymlink()
{
#ifdef Q_OS_WIN
    QSKIP("Native Windows symlink creation requires developer mode or elevated privileges");
#else
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString target = dir.filePath("missing-target");
    const QString link = dir.filePath("same.png");
    QCOMPARE(::symlink(QFile::encodeName(target).constData(), QFile::encodeName(link).constData()), 0);
    const auto saved = ImageSaveUtils::saveImageUnique(solidImage(Qt::red), {dir.path(), "same.png", {}});
    QVERIFY(saved.success);
    QVERIFY(saved.filePath.endsWith("same_1.png"));
    QVERIFY(QFileInfo(link).isSymLink());
    QVERIFY(!QFile::exists(target));
#endif
}

void tst_ImageSaveUtils::testUniqueFailureCleansTemporaryFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    writeSentinel(dir.filePath("existing.png"));
    const auto saved = ImageSaveUtilsTestAccess::save(solidImage(Qt::red), {dir.path(), "new.png", {}},
        [](const QString&, const QString&) {
            return SnapTray::FilePublishResult{SnapTray::FilePublishStatus::Failed, "unsupported publication"};
        });
    QVERIFY(!saved.success);
    QCOMPARE(saved.error.stage, QString("commit"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{"existing.png"});
}

void tst_ImageSaveUtils::testUniqueEncodingFailure()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    if (!QImageWriter::supportedImageFormats().contains("jpeg"))
        QSKIP("JPEG writer unavailable");
    QImage tooWide(65536, 1, QImage::Format_RGB32);
    tooWide.fill(Qt::red);
    const auto saved = ImageSaveUtils::saveImageUnique(tooWide, {dir.path(), "new.jpg", {}}, "JPEG");
    QVERIFY(!saved.success);
    QCOMPARE(saved.error.stage, QString("write"));
    QVERIFY(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).isEmpty());
}

void tst_ImageSaveUtils::testUniquePreservesOutputPermissions_data()
{
    QTest::addColumn<int>("creationMask");
#ifdef Q_OS_WIN
    QTest::newRow("native-permissions") << 0;
#else
    QTest::newRow("shared-read") << 0022;
    QTest::newRow("group-write") << 0002;
    QTest::newRow("private") << 0077;
#endif
}

void tst_ImageSaveUtils::testUniquePreservesOutputPermissions()
{
    QFETCH(int, creationMask);
#ifdef Q_OS_WIN
    Q_UNUSED(creationMask);
#else
    const mode_t previousMask = ::umask(static_cast<mode_t>(creationMask));
    const auto restoreMask = qScopeGuard([previousMask] { ::umask(previousMask); });
#endif
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto image = solidImage(Qt::red);
    const QString explicitPath = dir.filePath("explicit.png");
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, explicitPath));
    const auto saved = ImageSaveUtils::saveImageUnique(image, {dir.path(), "unique.png", {}});
    QVERIFY2(saved.success, qPrintable(saved.error.message));
    QCOMPARE(QFileInfo(saved.filePath).permissions(), QFileInfo(explicitPath).permissions());
    QCOMPARE(QImage(saved.filePath), image);
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).size(), 2);
}

void tst_ImageSaveUtils::testSavePngSuccess()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage image(24, 24, QImage::Format_ARGB32);
    image.fill(QColor(255, 0, 0, 255));

    const QString filePath = tempDir.filePath("capture.png");
    ImageSaveUtils::Error error;
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, filePath, QByteArrayLiteral("PNG"), &error));

    QVERIFY(QFile::exists(filePath));
    QImage loaded(filePath);
    QVERIFY(!loaded.isNull());
    QCOMPARE(loaded.pixelColor(0, 0), QColor(255, 0, 0, 255));
}

void tst_ImageSaveUtils::testSaveWithoutExtensionDefaultsToPng()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(QColor(0, 255, 0, 255));

    const QString filePath = tempDir.filePath("capture_no_ext");
    ImageSaveUtils::Error error;
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, filePath, QByteArray(), &error));

    QVERIFY(QFile::exists(filePath));
    QImageReader reader(filePath);
    QVERIFY(reader.canRead());
    QCOMPARE(reader.format().toLower(), QByteArrayLiteral("png"));
}

void tst_ImageSaveUtils::testUnsupportedExtensionFails()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::blue);

    const QString filePath = tempDir.filePath("capture.unsupported_ext");
    ImageSaveUtils::Error error;
    QVERIFY(!ImageSaveUtils::saveImageAtomically(image, filePath, QByteArray(), &error));
    QCOMPARE(error.stage, QStringLiteral("format"));
    QVERIFY(error.message.contains("Unsupported image format"));
    QVERIFY(!QFile::exists(filePath));
}

void tst_ImageSaveUtils::testOpenFailureReportsError()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::yellow);

    // Writing to an existing directory path should fail at open stage.
    ImageSaveUtils::Error error;
    QVERIFY(!ImageSaveUtils::saveImageAtomically(image, tempDir.path(), QByteArrayLiteral("PNG"), &error));
    QCOMPARE(error.stage, QStringLiteral("open"));
    QVERIFY(!error.message.isEmpty());
}

void tst_ImageSaveUtils::testOverwriteExistingFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString filePath = tempDir.filePath("overwrite.png");

    QImage red(12, 12, QImage::Format_ARGB32);
    red.fill(QColor(255, 0, 0, 255));
    ImageSaveUtils::Error firstError;
    QVERIFY(ImageSaveUtils::saveImageAtomically(red, filePath, QByteArray(), &firstError));

    QImage green(12, 12, QImage::Format_ARGB32);
    green.fill(QColor(0, 255, 0, 255));
    ImageSaveUtils::Error secondError;
    QVERIFY(ImageSaveUtils::saveImageAtomically(green, filePath, QByteArray(), &secondError));

    QImage loaded(filePath);
    QVERIFY(!loaded.isNull());
    QCOMPARE(loaded.pixelColor(0, 0), QColor(0, 255, 0, 255));
}

namespace {

QImage detailedImage()
{
    QImage image(320, 240, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            image.setPixelColor(x, y, QColor((x * 7) % 256, (y * 5) % 256, ((x ^ y) * 3) % 256));
        }
    }
    return image;
}

} // namespace

// #357: the quality a caller asks for is the quality the JPEG is written with.
void tst_ImageSaveUtils::testJpegQualityReachesEncoder()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QImage image = detailedImage();

    qint64 previous = 0;
    for (const int quality : {10, 60, 100}) {
        const QString filePath = tempDir.filePath(QStringLiteral("q%1.jpg").arg(quality));
        ImageSaveUtils::Error error;
        QVERIFY2(ImageSaveUtils::saveImageAtomically(image, filePath, QByteArray(), &error, {quality}),
                 qPrintable(error.message));
        QCOMPARE(QImageReader(filePath).format(), QByteArray("jpeg"));
        const qint64 size = QFileInfo(filePath).size();
        QVERIFY2(size > previous, qPrintable(QStringLiteral("quality %1: %2 bytes").arg(quality).arg(size)));
        previous = size;
    }

    // Without options the encoder default is used, as before.
    const QString defaultPath = tempDir.filePath("default.jpg");
    const QString explicitDefaultPath = tempDir.filePath("explicit-default.jpg");
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, defaultPath));
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, explicitDefaultPath, QByteArray(), nullptr, {-1}));
    QCOMPARE(QFileInfo(defaultPath).size(), QFileInfo(explicitDefaultPath).size());
}

void tst_ImageSaveUtils::testJpegComposesTransparencyOntoWhite()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    // A cut-out (#363): opaque subject on the left, nothing on the right.
    // Premultiplied transparent pixels are black; unpremultiplied ones keep a
    // hidden colour. Neither may reach a JPEG.
    for (const QImage::Format format : {QImage::Format_ARGB32_Premultiplied, QImage::Format_ARGB32}) {
        QImage image(32, 16, format);
        image.fill(Qt::transparent);
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 32; ++x) {
                image.setPixel(x, y, x < 16 ? qRgba(200, 30, 30, 255) : qRgba(0, 0, 255, 0));
            }
        }
        const QString exactPath = tempDir.filePath(QStringLiteral("exact-%1.jpg").arg(int(format)));
        QVERIFY(ImageSaveUtils::saveImageAtomically(image, exactPath));

        ImageSaveUtils::UniqueSaveSpec spec;
        spec.outputDir = tempDir.path();
        spec.filenameTemplate = QStringLiteral("unique-%1.{ext}").arg(int(format));
        spec.context.ext = QStringLiteral("jpg");
        const auto unique = ImageSaveUtils::saveImageUnique(image, spec);
        QVERIFY2(unique.success, qPrintable(unique.error.message));

        for (const QString& path : {exactPath, unique.filePath}) {
            const QImage written(path);
            QVERIFY(!written.isNull());
            const QColor background = written.pixelColor(28, 8);
            QVERIFY2(background.red() > 240 && background.green() > 240 && background.blue() > 240,
                     qPrintable(background.name()));
            const QColor subject = written.pixelColor(4, 8);
            QVERIFY2(subject.red() > 170 && subject.green() < 70, qPrintable(subject.name()));
        }
    }

    // PNG keeps the transparency.
    QImage transparent(8, 8, QImage::Format_ARGB32);
    transparent.fill(Qt::transparent);
    for (const auto& suffix : {"bmp", "ppm", "pbm", "jfif"}) {
        if (!QImageWriter::supportedImageFormats().contains(suffix)) continue;
        const QString path = tempDir.filePath(QStringLiteral("opaque.") + QLatin1String(suffix));
        QVERIFY(ImageSaveUtils::saveImageAtomically(transparent, path));
        QCOMPARE(QImage(path).pixelColor(4, 4), QColor(Qt::white));
    }
    const QString pngPath = tempDir.filePath("transparent.png");
    QVERIFY(ImageSaveUtils::saveImageAtomically(transparent, pngPath));
    QCOMPARE(qAlpha(QImage(pngPath).pixel(4, 4)), 0);
}

void tst_ImageSaveUtils::testJpegFlatteningKeepsMetadata()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    constexpr int k300Dpi = 11811; // dots per meter
    for (const bool transparent : {false, true}) {
        QImage image(16, 16, QImage::Format_ARGB32);
        image.fill(transparent ? QColor(10, 20, 30, 0) : QColor(10, 20, 30));
        image.setDotsPerMeterX(k300Dpi);
        image.setDotsPerMeterY(k300Dpi);
        image.setText(QStringLiteral("Description"), QStringLiteral("caption"));
        const QString path =
            tempDir.filePath(transparent ? QStringLiteral("t.jpg") : QStringLiteral("o.jpg"));
        QVERIFY(ImageSaveUtils::saveImageAtomically(image, path));
        // Flattening a transparent image keeps what an opaque one keeps.
        const QImage written(path);
        QVERIFY(qAbs(written.dotsPerMeterX() - k300Dpi) <= 40);
        QVERIFY(qAbs(written.dotsPerMeterY() - k300Dpi) <= 40);
        QCOMPARE(written.text(QStringLiteral("Description")), QStringLiteral("caption"));
    }
}

void tst_ImageSaveUtils::testQualityLeavesPngLossless()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QImage image = detailedImage();
    const QString lowPath = tempDir.filePath("low.png");
    const QString plainPath = tempDir.filePath("plain.png");
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, lowPath, QByteArray(), nullptr, {5}));
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, plainPath));

    QCOMPARE(QImage(lowPath).convertToFormat(QImage::Format_RGB32), image);
    QFile low(lowPath);
    QFile plain(plainPath);
    QVERIFY(low.open(QIODevice::ReadOnly) && plain.open(QIODevice::ReadOnly));
    QCOMPARE(low.readAll(), plain.readAll());
}

void tst_ImageSaveUtils::testUniqueSaveHonorsQuality()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QImage image = detailedImage();
    ImageSaveUtils::UniqueSaveSpec spec;
    spec.outputDir = tempDir.path();
    spec.filenameTemplate = QStringLiteral("shot.{ext}");
    spec.context.ext = QStringLiteral("jpg");

    const auto low = ImageSaveUtils::saveImageUnique(image, spec, {}, {10});
    const auto high = ImageSaveUtils::saveImageUnique(image, spec, {}, {95});
    QVERIFY2(low.success, qPrintable(low.error.message));
    QVERIFY2(high.success, qPrintable(high.error.message));
    QVERIFY(low.filePath != high.filePath);   // still never replaces
    QVERIFY(QFileInfo(low.filePath).size() < QFileInfo(high.filePath).size());
}

void tst_ImageSaveUtils::testSaveEncodedWritesExactBytes()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString filePath = tempDir.filePath("encoded.png");
    const QByteArray first("first file contents");
    const QByteArray second("replacement");

    ImageSaveUtils::Error error;
    QVERIFY2(ImageSaveUtils::saveEncodedAtomically(first, filePath, &error), qPrintable(error.message));
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), first);
    file.close();

    QVERIFY(ImageSaveUtils::saveEncodedAtomically(second, filePath, &error));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), second);
    file.close();

    // No temporary file is left next to the result.
    QCOMPARE(QDir(tempDir.path()).entryList(QDir::Files | QDir::Hidden), QStringList{QStringLiteral("encoded.png")});
}

void tst_ImageSaveUtils::testSaveEncodedFailureKeepsExistingFile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString filePath = tempDir.filePath("keep.png");
    QVERIFY(ImageSaveUtils::saveEncodedAtomically(QByteArray("keep me"), filePath));

    ImageSaveUtils::Error emptyError;
    QVERIFY(!ImageSaveUtils::saveEncodedAtomically(QByteArray(), filePath, &emptyError));
    QCOMPARE(emptyError.stage, QStringLiteral("write"));

    ImageSaveUtils::Error openError;
    QVERIFY(!ImageSaveUtils::saveEncodedAtomically(
        QByteArray("x"), tempDir.filePath("missing-dir/out.png"), &openError));
    QCOMPARE(openError.stage, QStringLiteral("open"));
    QVERIFY(!openError.message.isEmpty());

    QFile file(filePath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("keep me"));
}

void tst_ImageSaveUtils::testReadOnlyDirectoryPreservesOriginal()
{
#ifndef Q_OS_UNIX
    QSKIP("Permission-based overwrite scenario is Unix-only");
#else
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString dirPath = tempDir.path();
    const QString filePath = tempDir.filePath("overwrite_readonly_dir.png");

    QImage base(10, 10, QImage::Format_ARGB32);
    base.fill(QColor(255, 0, 0, 255));
    ImageSaveUtils::Error baseError;
    QVERIFY(ImageSaveUtils::saveImageAtomically(base, filePath, QByteArrayLiteral("PNG"), &baseError));

    const QFileDevice::Permissions originalDirPerms = QFileInfo(dirPath).permissions();
    struct DirPermsGuard {
        QString path;
        QFileDevice::Permissions perms;
        ~DirPermsGuard() { QFile::setPermissions(path, perms); }
    } guard{dirPath, originalDirPerms};

    QFileDevice::Permissions readOnlyDirPerms = originalDirPerms;
    readOnlyDirPerms &= ~(QFileDevice::WriteOwner | QFileDevice::WriteUser
                          | QFileDevice::WriteGroup | QFileDevice::WriteOther);
    if (!QFile::setPermissions(dirPath, readOnlyDirPerms)) {
        QSKIP("Unable to adjust directory permissions for overwrite test");
    }

    QImage updated(10, 10, QImage::Format_ARGB32);
    updated.fill(QColor(0, 0, 255, 255));
    ImageSaveUtils::Error saveError;
    QFile probe(tempDir.filePath("probe"));
    if (probe.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        QSKIP("Process can still create siblings in the read-only directory");
    QFile original(filePath);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const auto bytes = original.readAll();
    original.close();
    QVERIFY(!ImageSaveUtils::saveImageAtomically(updated, filePath, "PNG", &saveError));
    QCOMPARE(saveError.stage, QStringLiteral("open"));
    QVERIFY(!ImageSaveUtils::saveEncodedAtomically("replacement", filePath, &saveError));
    QCOMPARE(saveError.stage, QStringLiteral("open"));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), bytes);
#endif
}

void tst_ImageSaveUtils::testSaveImageWithColorSpacePreservesProfile()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage image(20, 20, QImage::Format_ARGB32);
    image.fill(QColor(64, 128, 255, 255));

    QColorSpace sourceColorSpace = QColorSpace(QColorSpace::DisplayP3);
    if (!sourceColorSpace.isValid()) {
        sourceColorSpace = QColorSpace(QColorSpace::SRgb);
    }
    QVERIFY(sourceColorSpace.isValid());
    image.setColorSpace(sourceColorSpace);

    const QString filePath = tempDir.filePath("profile_preserve.png");
    ImageSaveUtils::Error error;
    QVERIFY(ImageSaveUtils::saveImageAtomically(image, filePath, QByteArrayLiteral("PNG"), &error));

    QImage loaded(filePath);
    QVERIFY(!loaded.isNull());
    QVERIFY(loaded.colorSpace().isValid());

    const QByteArray sourceIcc = sourceColorSpace.iccProfile();
    if (!sourceIcc.isEmpty()) {
        QCOMPARE(loaded.colorSpace().iccProfile(), sourceIcc);
    } else {
        QCOMPARE(loaded.colorSpace(), sourceColorSpace);
    }
}

#ifdef Q_OS_MACOS
void tst_ImageSaveUtils::testPixmapRoundTripPreservesTaggedColorSpace()
{
    QColorSpace sourceColorSpace = QColorSpace(QColorSpace::DisplayP3);
    if (!sourceColorSpace.isValid()) {
        sourceColorSpace = QColorSpace(QColorSpace::SRgb);
    }
    QVERIFY(sourceColorSpace.isValid());

    QImage taggedImage(18, 18, QImage::Format_ARGB32);
    taggedImage.fill(QColor(80, 160, 255, 255));
    taggedImage.setColorSpace(sourceColorSpace);

    const QPixmap pixmap = QPixmap::fromImage(
        std::move(taggedImage), Qt::NoOpaqueDetection);
    QVERIFY(!pixmap.isNull());

    const QImage roundTrip = pixmap.toImage();
    QVERIFY(roundTrip.colorSpace().isValid());
    QCOMPARE(roundTrip.pixelColor(0, 0), QColor(80, 160, 255, 255));

    const QByteArray sourceIcc = sourceColorSpace.iccProfile();
    if (!sourceIcc.isEmpty()) {
        QCOMPARE(roundTrip.colorSpace().iccProfile(), sourceIcc);
    } else {
        QCOMPARE(roundTrip.colorSpace(), sourceColorSpace);
    }
}

void tst_ImageSaveUtils::testSavePixmapPreservesTaggedColorSpace()
{
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QColorSpace sourceColorSpace = QColorSpace(QColorSpace::DisplayP3);
    if (!sourceColorSpace.isValid()) {
        sourceColorSpace = QColorSpace(QColorSpace::SRgb);
    }
    QVERIFY(sourceColorSpace.isValid());

    QImage taggedImage(20, 20, QImage::Format_ARGB32);
    taggedImage.fill(QColor(255, 120, 80, 255));
    taggedImage.setColorSpace(sourceColorSpace);

    const QPixmap pixmap = QPixmap::fromImage(taggedImage);
    QVERIFY(!pixmap.isNull());

    const QString filePath = tempDir.filePath("tagged_pixmap.png");
    ImageSaveUtils::Error error;
    QVERIFY(ImageSaveUtils::savePixmapAtomically(pixmap, filePath, QByteArrayLiteral("PNG"), &error));

    QImage loaded(filePath);
    QVERIFY(!loaded.isNull());
    QVERIFY(loaded.colorSpace().isValid());

    const QByteArray sourceIcc = sourceColorSpace.iccProfile();
    if (!sourceIcc.isEmpty()) {
        QCOMPARE(loaded.colorSpace().iccProfile(), sourceIcc);
    } else {
        QCOMPARE(loaded.colorSpace(), sourceColorSpace);
    }
}

void tst_ImageSaveUtils::testSavePixmapAppliesScreenColorSpaceWhenMissing()
{
    QScreen* sourceScreen = QGuiApplication::primaryScreen();
    if (!sourceScreen) {
        QSKIP("No primary screen available");
    }

    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    QImage untaggedImage(20, 20, QImage::Format_ARGB32);
    untaggedImage.fill(QColor(255, 80, 40, 255));
    untaggedImage.setColorSpace(QColorSpace());
    QVERIFY(!untaggedImage.colorSpace().isValid());

    const QPixmap pixmap = QPixmap::fromImage(untaggedImage);
    QVERIFY(!pixmap.isNull());

    const QString filePath = tempDir.filePath("screen_tagged.png");
    ImageSaveUtils::Error error;
    QVERIFY(ImageSaveUtils::savePixmapAtomically(
        pixmap, filePath, QByteArrayLiteral("PNG"), &error, sourceScreen));

    QImage loaded(filePath);
    QVERIFY(!loaded.isNull());
    QVERIFY(loaded.colorSpace().isValid());
}
#endif

QTEST_MAIN(tst_ImageSaveUtils)
#include "tst_ImageSaveUtils.moc"
