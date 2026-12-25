#pragma once

#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif

#include <QGuiApplication>
#include <QtTest/qtestcase.h>

// The Windows and macOS native APIs can reach the desktop clipboard even if
// the Qt platform plugin is offscreen. Only opt in on a disposable desktop.
inline bool hasDisposableClipboard()
{
#ifdef Q_OS_LINUX
    return qEnvironmentVariable("SNAPTRAY_TEST_X11_CLIPBOARD") == "1"
        && QGuiApplication::platformName() == QStringLiteral("xcb");
#else
    return qEnvironmentVariable("SNAPTRAY_TEST_NATIVE_CLIPBOARD") == "1";
#endif
}

#define REQUIRE_DISPOSABLE_CLIPBOARD() \
    do { if (!hasDisposableClipboard()) QSKIP("Requires a disposable native clipboard"); } while (false)

#define REQUIRE_ISOLATED_QT_CLIPBOARD() \
    do { if (QGuiApplication::platformName() != QStringLiteral("offscreen")) \
        REQUIRE_DISPOSABLE_CLIPBOARD(); } while (false)
