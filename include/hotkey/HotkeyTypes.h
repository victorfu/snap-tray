/**
 * @file HotkeyTypes.h
 * @brief Hotkey system type definitions
 *
 * Defines all hotkey-related enums, structs, and compile-time metadata.
 * Uses category-based numbering for extensibility.
 */

#pragma once

#include <QString>
#include <QObject>

namespace SnapTray {

/**
 * @brief Hotkey action identifiers with category-based numbering.
 *
 * Categories:
 * - Capture: 100-199
 * - Canvas: 200-299
 * - Clipboard: 300-399
 * - Pin: 400-499
 * - Recording: 500-599
 * - Tools: 600-699 (reserved for future)
 * - App: 900-999 (reserved for future)
 */
enum class HotkeyAction {
    None = 0,

    // Capture actions (100-199)
    RegionCapture = 100,
    CaptureFullScreen = 101,
    DelayedRegionCapture = 102,
#if defined(SNAPTRAY_WINDOWS_SCROLL_CANDIDATE) || ((defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && defined(QT_DEBUG))
    ScrollCapture = 103,
#endif
    QuickOCR = 104,

    // Canvas actions (200-299)
    ScreenCanvas = 200,

    // Clipboard actions (300-399)
    PasteFromClipboard = 300,
    SendToDevice = 301,
    PasteFromDevice = 302,

    // Pin actions (400-499)
    QuickPin = 400,
    PinFromImage = 401,
    HistoryWindow = 402,
    TogglePinsVisibility = 403,

    // Recording actions (500-599)
    RecordFullScreen = 500,
    PauseResumeRecording = 501,
    ShowRecordingControls = 502,
};

/**
 * @brief Hotkey category for UI grouping.
 */
enum class HotkeyCategory {
    Capture,
    Canvas,
    Clipboard,
    Pin,
    Recording,
};

/**
 * @brief Hotkey registration status.
 */
enum class HotkeyStatus {
    Unset,      ///< No hotkey configured (empty key sequence)
    Registered, ///< Successfully registered with the OS
    Failed,     ///< Registration failed (conflict with OS or other app)
    Disabled,   ///< User explicitly disabled this hotkey
};

/**
 * @brief Runtime configuration for a single hotkey.
 */
struct HotkeyConfig {
    HotkeyAction action = HotkeyAction::None;
    HotkeyCategory category = HotkeyCategory::Capture;
    QString keySequence;        ///< Current key sequence (e.g., "F2", "Ctrl+F2", "Native:0x2C")
    QString displayName;        ///< User-visible name (e.g., "Region Capture")
    QString description;        ///< Tooltip/help text
    QString settingsKey;        ///< QSettings key for persistence
    QString defaultKeySequence; ///< Default value for reset
    bool enabled = true;        ///< Whether the hotkey is active
    HotkeyStatus status = HotkeyStatus::Unset;

    bool isOptional() const { return defaultKeySequence.isEmpty(); }
};

/**
 * @brief Compile-time metadata for hotkey definitions.
 */
struct HotkeyMetadata {
    HotkeyAction action;
    HotkeyCategory category;
    const char* displayName;
    const char* description;
    const char* settingsKey;
    const char* defaultKeySequence;
};

/**
 * @brief Default hotkey definitions mapping to existing Settings.h keys.
 *
 * This array defines all supported hotkeys with their metadata.
 * The settingsKey values match existing keys in Settings.h for backward compatibility.
 */
inline constexpr HotkeyMetadata kDefaultHotkeys[] = {
    {
        HotkeyAction::RegionCapture,
        HotkeyCategory::Capture,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Region Capture"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Capture a selected region of the screen"),
        "hotkey",  // kSettingsKeyHotkey
        "F2"       // kDefaultHotkey
    },
    {
        HotkeyAction::CaptureFullScreen,
        HotkeyCategory::Capture,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Full Screen Capture"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Capture the screen under the cursor"),
        "captureFullScreenHotkey",
        ""  // Optional, no default
    },
    {
        HotkeyAction::DelayedRegionCapture,
        HotkeyCategory::Capture,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Delayed Capture"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Start a countdown, then capture a region"),
        "delayedRegionCaptureHotkey",
        ""  // Optional, no default
    },
#if defined(SNAPTRAY_WINDOWS_SCROLL_CANDIDATE) || ((defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && defined(QT_DEBUG))
    {
        HotkeyAction::ScrollCapture,
        HotkeyCategory::Capture,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Scrolling Capture"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Select a window and scroll its content automatically"),
        "scrollCaptureHotkey",
        ""
    },
#endif
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    {
        HotkeyAction::QuickOCR,
        HotkeyCategory::Capture,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Quick OCR"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Select an area to copy or edit its text"),
        "quickOCRHotkey",
        ""
    },
#endif
    {
        HotkeyAction::ScreenCanvas,
        HotkeyCategory::Canvas,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Screen Canvas"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Annotate directly on the screen"),
        "screenCanvasHotkey",  // kSettingsKeyScreenCanvasHotkey
        "Ctrl+F2"              // kDefaultScreenCanvasHotkey
    },
    {
        HotkeyAction::PasteFromClipboard,
        HotkeyCategory::Clipboard,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Paste"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Pin content from clipboard"),
        "pasteHotkey",  // kSettingsKeyPasteHotkey
        "F3"            // kDefaultPasteHotkey
    },
    {
        HotkeyAction::SendToDevice,
        HotkeyCategory::Clipboard,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Send to My Devices"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Send the picture on the clipboard to your other devices"),
        "sendToDeviceHotkey",  // kSettingsKeySendToDeviceHotkey
        ""                      // Optional, no default
    },
    {
        HotkeyAction::PasteFromDevice,
        HotkeyCategory::Clipboard,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Copy from My Devices"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Put the last picture from your other devices on the clipboard"),
        "pasteFromDeviceHotkey",  // kSettingsKeyPasteFromDeviceHotkey
        ""                         // Optional, no default
    },
    {
        HotkeyAction::QuickPin,
        HotkeyCategory::Pin,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Quick Pin"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Select and pin a region directly"),
        "quickPinHotkey",  // kSettingsKeyQuickPinHotkey
        "Shift+F2"         // kDefaultQuickPinHotkey
    },
    {
        HotkeyAction::PinFromImage,
        HotkeyCategory::Pin,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Pin from Image"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Pin an image from file"),
        "pinFromImageHotkey",  // kSettingsKeyPinFromImageHotkey
        ""                     // Optional, no default
    },
    {
        HotkeyAction::HistoryWindow,
        HotkeyCategory::Pin,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Library"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Open the Library of screenshots and recordings"),
        "historyWindowHotkey",  // kSettingsKeyHistoryWindowHotkey
        ""                   // Optional, no default
    },
    {
        HotkeyAction::TogglePinsVisibility,
        HotkeyCategory::Pin,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Toggle Hide/Show All Pins"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Toggle visibility of all pinned windows"),
        "togglePinsVisibilityHotkey",  // kSettingsKeyTogglePinsVisibilityHotkey
        ""                             // Optional, no default
    },
    {
        HotkeyAction::RecordFullScreen,
        HotkeyCategory::Recording,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Record Screen"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Start screen recording"),
        "recordFullScreenHotkey",  // kSettingsKeyRecordFullScreenHotkey
        ""                         // Optional, no default
    },
    {
        HotkeyAction::PauseResumeRecording,
        HotkeyCategory::Recording,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Pause/Resume Recording"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Pause or resume the current screen recording"),
        "pauseResumeRecordingHotkey",  // kSettingsKeyPauseResumeRecordingHotkey
        ""                             // Optional, no default
    },
    {
        HotkeyAction::ShowRecordingControls,
        HotkeyCategory::Recording,
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Show Recording Controls"),
        QT_TRANSLATE_NOOP("SnapTray::HotkeyManager", "Bring the recording control bar back into view"),
        "showRecordingControlsHotkey",  // kSettingsKeyShowRecordingControlsHotkey
        ""                              // Optional, no default
    },
};

inline constexpr size_t kDefaultHotkeyCount = sizeof(kDefaultHotkeys) / sizeof(kDefaultHotkeys[0]);

/**
 * @brief Get the display name for a category.
 */
inline QString getCategoryDisplayName(HotkeyCategory category)
{
    switch (category) {
    case HotkeyCategory::Capture:   return QObject::tr("Capture");
    case HotkeyCategory::Canvas:    return QObject::tr("Canvas");
    case HotkeyCategory::Clipboard: return QObject::tr("Clipboard");
    case HotkeyCategory::Pin:       return QObject::tr("Pin");
    case HotkeyCategory::Recording: return QObject::tr("Recording");
    default: return QString();
    }
}

/**
 * @brief Get the icon/emoji for a category (for UI display).
 */
inline QString getCategoryIcon(HotkeyCategory category)
{
    switch (category) {
    case HotkeyCategory::Capture:   return QString::fromUtf8("\xF0\x9F\x93\xB8");  // Camera
    case HotkeyCategory::Canvas:    return QString::fromUtf8("\xF0\x9F\x8E\xA8");  // Palette
    case HotkeyCategory::Clipboard: return QString::fromUtf8("\xF0\x9F\x93\x8B");  // Clipboard
    case HotkeyCategory::Pin:       return QString::fromUtf8("\xF0\x9F\x93\x8C");  // Pushpin
    case HotkeyCategory::Recording: return QString::fromUtf8("\xF0\x9F\x8E\xAC");  // Clapper
    default: return QString();
    }
}

}  // namespace SnapTray
