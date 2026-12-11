#include <QtTest>
#include "annotations/MosaicBlurType.h"
#include "detection/AutoBlurManager.h"
#include "settings/AutoBlurSettingsManager.h"
#include "settings/Settings.h"
#include <QSettings>

/**
 * @brief Test class for AutoBlurManager.
 *
 * Tests the Auto Blur options, the intensity mapping and their persistence.
 */
class tst_AutoBlurManager : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    // Options tests
    void testDefaultOptions();
    void testSetOptions();
    void testOptionsBlurIntensityClamp();
    void testIntensityToBlockSizeMapping();

    // Settings persistence tests
    void testSaveAndLoadSettings();
    void testSettingsDefaults();
    void testRemovedFaceSettingIsIgnored();

private:
    AutoBlurManager* m_manager;

    // Clear test settings
    void clearTestSettings();
};

void tst_AutoBlurManager::initTestCase()
{
    // Clear any existing test settings
    clearTestSettings();
}

void tst_AutoBlurManager::cleanupTestCase()
{
    // Clean up settings after all tests
    clearTestSettings();
}

void tst_AutoBlurManager::init()
{
    m_manager = new AutoBlurManager();
}

void tst_AutoBlurManager::cleanup()
{
    delete m_manager;
    m_manager = nullptr;
}

void tst_AutoBlurManager::clearTestSettings()
{
    QSettings settings = SnapTray::getSettings();
    settings.remove("detection/autoBlurEnabled");
    settings.remove("detection/detectFaces");
    settings.remove("detection/blurIntensity");
    settings.remove("detection/blurType");
}

void tst_AutoBlurManager::testDefaultOptions()
{
    AutoBlurManager::Options opts = m_manager->options();

    QVERIFY(opts.enabled);
    QCOMPARE(opts.blurIntensity, 50);
    QCOMPARE(opts.blurType, MosaicBlurType::Pixelate);
}

void tst_AutoBlurManager::testSetOptions()
{
    AutoBlurManager::Options newOpts;
    newOpts.enabled = false;
    newOpts.blurIntensity = 75;
    newOpts.blurType = MosaicBlurType::Gaussian;

    m_manager->setOptions(newOpts);

    AutoBlurManager::Options retrieved = m_manager->options();
    QVERIFY(!retrieved.enabled);
    QCOMPARE(retrieved.blurIntensity, 75);
    QCOMPARE(retrieved.blurType, MosaicBlurType::Gaussian);
}

void tst_AutoBlurManager::testOptionsBlurIntensityClamp()
{
    AutoBlurManager::Options opts;

    // Test that values outside valid range are stored as-is
    // (clamping happens at usage time, not storage time)
    opts.blurIntensity = -10;
    m_manager->setOptions(opts);
    QCOMPARE(m_manager->options().blurIntensity, -10);

    opts.blurIntensity = 200;
    m_manager->setOptions(opts);
    QCOMPARE(m_manager->options().blurIntensity, 200);

    // Test valid value
    opts.blurIntensity = 50;
    m_manager->setOptions(opts);
    QCOMPARE(m_manager->options().blurIntensity, 50);
}

void tst_AutoBlurManager::testIntensityToBlockSizeMapping()
{
    QCOMPARE(AutoBlurManager::intensityToBlockSize(1), 4);
    QCOMPARE(AutoBlurManager::intensityToBlockSize(25), 9);
    QCOMPARE(AutoBlurManager::intensityToBlockSize(50), 14);
    QCOMPARE(AutoBlurManager::intensityToBlockSize(75), 19);
    QCOMPARE(AutoBlurManager::intensityToBlockSize(100), 24);

    // Clamp out-of-range values.
    QCOMPARE(AutoBlurManager::intensityToBlockSize(0), 4);
    QCOMPARE(AutoBlurManager::intensityToBlockSize(101), 24);
}

void tst_AutoBlurManager::testSaveAndLoadSettings()
{
    clearTestSettings();

    AutoBlurSettingsManager::Options opts;
    opts.enabled = true;
    opts.blurIntensity = 80;
    opts.blurType = MosaicBlurType::Gaussian;

    AutoBlurSettingsManager::instance().save(opts);

    // Load settings from storage
    AutoBlurSettingsManager::Options loaded = AutoBlurSettingsManager::instance().load();
    QVERIFY(loaded.enabled);
    QCOMPARE(loaded.blurIntensity, 80);
    QCOMPARE(loaded.blurType, MosaicBlurType::Gaussian);
}

void tst_AutoBlurManager::testSettingsDefaults()
{
    clearTestSettings();

    // Load settings when none exist - should use defaults
    AutoBlurSettingsManager::Options opts = AutoBlurSettingsManager::instance().load();
    QVERIFY(opts.enabled);
    QCOMPARE(opts.blurIntensity, 50);
    QCOMPARE(opts.blurType, MosaicBlurType::Pixelate);
}

void tst_AutoBlurManager::testRemovedFaceSettingIsIgnored()
{
    clearTestSettings();

    // Settings saved by versions with face detection still load.
    QSettings settings = SnapTray::getSettings();
    settings.setValue("detection/detectFaces", false);
    settings.setValue("detection/blurIntensity", 30);

    const AutoBlurSettingsManager::Options opts = AutoBlurSettingsManager::instance().load();
    QVERIFY(opts.enabled);
    QCOMPARE(opts.blurIntensity, 30);
    QCOMPARE(opts.blurType, MosaicBlurType::Pixelate);
}

QTEST_MAIN(tst_AutoBlurManager)
#include "tst_AutoBlurManager.moc"
