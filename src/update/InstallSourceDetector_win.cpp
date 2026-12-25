#include "update/InstallSourceDetector.h"
#include <QDebug>

#ifdef Q_OS_WIN
#include <Windows.h>
#include <appmodel.h>

InstallSource InstallSourceDetector::detect()
{
    // Return cached result if already detected
    if (s_detected) {
        return s_cachedSource;
    }

    s_detected = true;

    // Check for debug build first
    if (isDevelopmentBuild()) {
        s_cachedSource = InstallSource::Development;
        qDebug() << "InstallSourceDetector: Development build detected";
        return s_cachedSource;
    }

    // Check if running as MSIX package (Microsoft Store or sideloaded)
    UINT32 length = 0;
    const LONG result = GetCurrentPackageFullName(&length, nullptr);
    if (result == ERROR_INSUFFICIENT_BUFFER) {
        qDebug() << "InstallSourceDetector: MSIX package identity detected";
        s_cachedSource = InstallSource::MicrosoftStore;
        return s_cachedSource;
    }
    if (result != APPMODEL_ERROR_NO_PACKAGE) {
        qWarning() << "InstallSourceDetector: package identity query failed:" << result;
    }

    // Not a packaged app - direct download
    qDebug() << "InstallSourceDetector: Direct download detected";
    s_cachedSource = InstallSource::DirectDownload;
    return s_cachedSource;
}

#endif // Q_OS_WIN
