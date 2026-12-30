#include <QtTest>
#include <QCoreApplication>
#include "update/InstallSourceDetector.h"

/**
 * @brief Unit tests for InstallSourceDetector class.
 *
 * Tests installation source detection including:
 * - Source display names
 * - Store detection
 * - Store names
 * - Development build detection
 *
 * Note: The actual detect() method is platform-specific and
 * depends on runtime environment, so we test the helper methods.
 */
class tst_InstallSourceDetector : public QObject
{
    Q_OBJECT

private slots:
    // Display name tests
    void testGetSourceDisplayName_MicrosoftStore();
    void testGetSourceDisplayName_MacAppStore();
    void testGetSourceDisplayName_DirectDownload();
    void testGetSourceDisplayName_Homebrew();
    void testGetSourceDisplayName_AppImage();
    void testGetSourceDisplayName_Development();
    void testGetSourceDisplayName_Unknown();

    // Store detection helper tests
    void testGetStoreName_MicrosoftStore();
    void testGetStoreName_MacAppStore();

    // isStoreInstall tests (depends on current detection)
    void testIsStoreInstall_ReturnsConsistentResult();
    void testAppImageIsNotStoreInstallWhenForced();

    // Development build detection
    void testIsDevelopmentBuild_ReturnsExpectedForBuildType();

};

// ============================================================================
// Display name tests
// ============================================================================

void tst_InstallSourceDetector::testGetSourceDisplayName_MicrosoftStore()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::MicrosoftStore);
    QCOMPARE(name, QStringLiteral("Microsoft Store"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_MacAppStore()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::MacAppStore);
    QCOMPARE(name, QStringLiteral("Mac App Store"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_DirectDownload()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::DirectDownload);
    QCOMPARE(name, QStringLiteral("Direct Download"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_Homebrew()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::Homebrew);
    QCOMPARE(name, QStringLiteral("Homebrew"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_AppImage()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::AppImage);
    QCOMPARE(name, QStringLiteral("AppImage"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_Development()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::Development);
    QCOMPARE(name, QStringLiteral("Development Build"));
}

void tst_InstallSourceDetector::testGetSourceDisplayName_Unknown()
{
    QString name = InstallSourceDetector::getSourceDisplayName(InstallSource::Unknown);
    QCOMPARE(name, QStringLiteral("Unknown"));
}

// ============================================================================
// Store name tests
// ============================================================================

void tst_InstallSourceDetector::testGetStoreName_MicrosoftStore()
{
    // Note: This depends on the actual detection result
    // We're testing that the method returns valid results for known sources
    InstallSource source = InstallSourceDetector::detect();
    QString storeName = InstallSourceDetector::getStoreName();

    if (source == InstallSource::MicrosoftStore) {
        QCOMPARE(storeName, QStringLiteral("Microsoft Store"));
    } else if (source == InstallSource::MacAppStore) {
        QCOMPARE(storeName, QStringLiteral("Mac App Store"));
    } else {
        QVERIFY(storeName.isEmpty());
    }
}

void tst_InstallSourceDetector::testGetStoreName_MacAppStore()
{
    // Same as above - testing consistency
    QString storeName = InstallSourceDetector::getStoreName();
    bool isStore = InstallSourceDetector::isStoreInstall();

    // If it's a store install, name should not be empty
    // If it's not a store install, name should be empty
    QCOMPARE(!storeName.isEmpty(), isStore);
}

// ============================================================================
// isStoreInstall tests
// ============================================================================

void tst_InstallSourceDetector::testIsStoreInstall_ReturnsConsistentResult()
{
    InstallSource source = InstallSourceDetector::detect();
    bool isStore = InstallSourceDetector::isStoreInstall();

    bool expectedStore = (source == InstallSource::MicrosoftStore ||
                          source == InstallSource::MacAppStore);
    QCOMPARE(isStore, expectedStore);
}

void tst_InstallSourceDetector::testAppImageIsNotStoreInstallWhenForced()
{
    InstallSourceDetector::setDetectedSourceForTests(InstallSource::AppImage);
    QVERIFY(!InstallSourceDetector::isStoreInstall());
    QVERIFY(InstallSourceDetector::getStoreName().isEmpty());
    InstallSourceDetector::clearDetectedSourceForTests();
}

// ============================================================================
// Development build detection
// ============================================================================

void tst_InstallSourceDetector::testIsDevelopmentBuild_ReturnsExpectedForBuildType()
{
    bool isDev = InstallSourceDetector::isDevelopmentBuild();

#ifdef QT_DEBUG
    QVERIFY(isDev);
#else
    QVERIFY(!isDev);
#endif
}

// ============================================================================
// detect() consistency tests
// ============================================================================

QTEST_MAIN(tst_InstallSourceDetector)
#include "tst_InstallSourceDetector.moc"
