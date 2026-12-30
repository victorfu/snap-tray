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

    // Development build detection
    void testIsDevelopmentBuild_ReturnsExpectedForBuildType();
    void testDetect_RepeatsFirstResult();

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

// The first call detects and the next ones read the cache; both must agree,
// because the result picks the update service.
void tst_InstallSourceDetector::testDetect_RepeatsFirstResult()
{
    InstallSourceDetector::clearDetectedSourceForTests();
    const InstallSource first = InstallSourceDetector::detect();
    QCOMPARE(InstallSourceDetector::detect(), first);
    QCOMPARE(InstallSourceDetector::detect(), first);
    InstallSourceDetector::clearDetectedSourceForTests();
}

QTEST_MAIN(tst_InstallSourceDetector)
#include "tst_InstallSourceDetector.moc"
