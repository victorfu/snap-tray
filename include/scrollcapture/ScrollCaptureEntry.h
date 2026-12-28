#pragma once

#include "platform/PlatformCapabilities.h"

namespace SnapTray {

enum class ScrollCaptureEntry { Hidden, Developer, Beta, Product };

// Linking the controller in a candidate must never grant platform approval.
constexpr ScrollCaptureEntry scrollCaptureEntry(bool supported, bool developerBuild)
{
    if (supported) return ScrollCaptureEntry::Product;
    return developerBuild ? ScrollCaptureEntry::Developer : ScrollCaptureEntry::Hidden;
}

inline ScrollCaptureEntry scrollCaptureEntry(const PlatformCapabilities& capabilities)
{
#if defined(QT_DEBUG) && (defined(Q_OS_WIN) || defined(Q_OS_MACOS))
    constexpr bool developerBuild = true;
#else
    constexpr bool developerBuild = false;
#endif
    const auto entry = scrollCaptureEntry(capabilities.supportsScrollCapture, developerBuild);
#if defined(Q_OS_WIN) && defined(SNAPTRAY_WINDOWS_LONGSHOT_BETA)
    if (entry == ScrollCaptureEntry::Hidden && capabilities.isRuntimeSupported
        && capabilities.supportsWindowDetection && capabilities.supportsCaptureExclusion)
        return ScrollCaptureEntry::Beta;
#endif
    return entry;
}

} // namespace SnapTray
