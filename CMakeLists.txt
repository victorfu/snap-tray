cmake_minimum_required(VERSION 3.16...3.31)

# macOS deployment target - MUST be set before project() for proper compiler detection
# Support macOS 14.0+ (matches Homebrew Qt minimum)
if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS deployment target" FORCE)
endif()

project(SnapTray VERSION 1.0.76 LANGUAGES CXX)

# Standard BUILD_TESTING option
include(CTest)

# ============================================================================
# Version Configuration
# ============================================================================
if(WIN32)
    option(SNAPTRAY_WINDOWS_LONGSHOT_BETA "Enable Longshot in an internal Windows beta build" OFF)
endif()
# Keep the beta's single instance and user data separate from ordinary installs.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(APP_DISPLAY_NAME "SnapTray-Debug")
    set(APP_BUNDLE_ID "com.victorfu.snaptray.debug")
elseif(WIN32 AND SNAPTRAY_WINDOWS_LONGSHOT_BETA)
    set(APP_DISPLAY_NAME "SnapTray-Longshot-Beta")
    set(APP_BUNDLE_ID "com.victorfu.snaptray.longshot.beta")
else()
    set(APP_DISPLAY_NAME "SnapTray")
    set(APP_BUNDLE_ID "com.victorfu.snaptray")
endif()

# Generate version header for C++ code
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/version.h.in"
    "${CMAKE_BINARY_DIR}/generated/version.h"
    @ONLY
)

set(SNAPTRAY_SPARKLE_FEED_URL "$ENV{SNAPTRAY_SPARKLE_FEED_URL}" CACHE STRING
    "Sparkle appcast feed URL for macOS direct-download builds")
set(SNAPTRAY_SPARKLE_PUBLIC_KEY "$ENV{SNAPTRAY_SPARKLE_PUBLIC_KEY}" CACHE STRING
    "Sparkle EdDSA public key for macOS direct-download builds")
set(SNAPTRAY_WINSPARKLE_APPCAST_URL "$ENV{SNAPTRAY_WINSPARKLE_APPCAST_URL}" CACHE STRING
    "WinSparkle appcast feed URL for Windows direct-download builds")
set(SNAPTRAY_WINSPARKLE_PUBLIC_KEY "$ENV{SNAPTRAY_WINSPARKLE_PUBLIC_KEY}" CACHE STRING
    "WinSparkle EdDSA public key for Windows direct-download builds")

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/update_config.h.in"
    "${CMAKE_BINARY_DIR}/generated/update_config.h"
    @ONLY
)

# Platform-specific version file generation
if(APPLE)
    # Set variables for Info.plist.in template
    # Must match the target's OUTPUT_NAME (SnapTray-Debug in Debug builds);
    # this template is expanded before CMake's own Info.plist pass, so the
    # CFBundleExecutable placeholder is already gone by then.
    set(MACOSX_BUNDLE_EXECUTABLE_NAME "${APP_DISPLAY_NAME}")
    set(MACOSX_BUNDLE_BUNDLE_NAME "${APP_DISPLAY_NAME}")
    set(MACOSX_BUNDLE_GUI_IDENTIFIER "${APP_BUNDLE_ID}")
    set(MACOSX_BUNDLE_ICON_FILE "snaptray.icns")

    # Generate Info.plist from template
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/Info.plist.in"
        "${CMAKE_BINARY_DIR}/Info.plist"
        @ONLY
    )
elseif(WIN32)
    # Generate Windows resource file from template
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/snaptray.rc.in"
        "${CMAKE_BINARY_DIR}/snaptray.rc"
        @ONLY
    )
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ============================================================================
# MSVC sccache Compatibility: Use /Z7 instead of /Zi for cacheable debug info
# ============================================================================
if(MSVC)
    # Replace /Zi with /Z7 to embed debug info in object files
    # This allows sccache to cache compilations (PDB files are not cacheable)
    string(REPLACE "/Zi" "/Z7" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
    string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/Zi" "/Z7" CMAKE_C_FLAGS_RELWITHDEBINFO "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "/Zi" "/Z7" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Gui Svg Concurrent Network LinguistTools Quick QuickControls2 QuickWidgets)

# ============================================================================
# Compiler Cache (ccache/sccache) for faster incremental builds
# ============================================================================
if(NOT DEFINED CMAKE_CXX_COMPILER_LAUNCHER)
    # Try ccache first (macOS/Linux), then sccache (Windows/cross-platform)
    find_program(CCACHE_PROGRAM ccache)
    find_program(SCCACHE_PROGRAM sccache)
    if(CCACHE_PROGRAM)
        set(_snaptray_ccache_dir "$ENV{CCACHE_DIR}")
        if(NOT _snaptray_ccache_dir)
            set(_snaptray_ccache_dir "${CMAKE_SOURCE_DIR}/.cache/ccache")
        endif()
        set(_snaptray_ccache_launcher
            "${CMAKE_COMMAND}" -E env "CCACHE_DIR=${_snaptray_ccache_dir}")
        if(APPLE)
            # Cached depfiles can reference a removed SDK or Qt installation even
            # when the preprocessed source is identical after an upgrade.
            list(APPEND _snaptray_ccache_launcher
                "CCACHE_NAMESPACE=$ENV{CCACHE_NAMESPACE}:snaptray:${CMAKE_OSX_SYSROOT}:${Qt6_DIR}:${Qt6_VERSION}")
        endif()
        list(APPEND _snaptray_ccache_launcher "${CCACHE_PROGRAM}")
        set(CMAKE_CXX_COMPILER_LAUNCHER "${_snaptray_ccache_launcher}")
        set(CMAKE_C_COMPILER_LAUNCHER "${_snaptray_ccache_launcher}")
        message(STATUS "Using ccache: ${CCACHE_PROGRAM} (${_snaptray_ccache_dir})")
    elseif(SCCACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${SCCACHE_PROGRAM}")
        set(CMAKE_C_COMPILER_LAUNCHER "${SCCACHE_PROGRAM}")
        message(STATUS "Using sccache: ${SCCACHE_PROGRAM}")
    endif()
endif()

# Generate extra qmldir files for QML subdirectories used by this module.
qt_policy(SET QTP0004 NEW)

# Enable AUTOMOC for Qt targets (will be disabled for non-Qt dependencies)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Fetch QHotkey for global hotkey support (needs AUTOMOC)
include(FetchContent)
FetchContent_Declare(
    QHotkey
    GIT_REPOSITORY https://github.com/Skycoder42/QHotkey.git
    GIT_TAG        master
)
set(QHOTKEY_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(QHotkey)
if(UNIX AND NOT APPLE)
    include("${CMAKE_SOURCE_DIR}/cmake/PatchQHotkeyX11.cmake")
    snaptray_patch_qhotkey_x11("${qhotkey_SOURCE_DIR}")
endif()

# ============================================================================
# ZXing-CPP for QR Code / Barcode processing
# ============================================================================
FetchContent_Declare(
    ZXing
    GIT_REPOSITORY https://github.com/zxing-cpp/zxing-cpp.git
    GIT_TAG        v2.2.1
    GIT_SHALLOW    TRUE
)

# Minimal build options for ZXing
set(ZXING_READERS ON CACHE BOOL "" FORCE)   # Enable decoding
set(ZXING_WRITERS ON CACHE BOOL "" FORCE)   # Enable encoding
set(ZXING_USE_BUNDLED_ZINT OFF CACHE BOOL "" FORCE)
set(ZXING_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(ZXING_BLACKBOX_TESTS OFF CACHE BOOL "" FORCE)
set(ZXING_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZXING_BUILD_PYTHON_MODULE OFF CACHE BOOL "" FORCE)
# v2.2.1 names this option BUILD_EXAMPLES and defaults it to ON. Its
# OpenCV example then breaks the build wherever OpenCV 5 is installed.
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(ZXing)

# Fix MSVC UTF-8 encoding issues for ZXing
if(MSVC)
    target_compile_options(ZXing PRIVATE /utf-8)
endif()

# Disable AUTOMOC/AUTOUIC/AUTORCC while fetching libspng and libwebp so the
# third-party targets do not get Qt code generation.
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTORCC OFF)
set(CMAKE_AUTOUIC OFF)

# ============================================================================
# libspng for streaming PNG thumbnails (PngThumbnail)
# ============================================================================
# Qt's PNG reader scales only after allocating the full image, so wallpaper
# thumbnails decode through libspng. Only spng.c is built; SOURCE_SUBDIR points
# at a folder that does not exist so libspng's own CMake project is not used.
enable_language(C)
FetchContent_Declare(
    libspng
    GIT_REPOSITORY https://github.com/randy408/libspng.git
    GIT_TAG        v0.7.4
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  snaptray-no-cmake
)
FetchContent_MakeAvailable(libspng)

add_library(libspng STATIC ${libspng_SOURCE_DIR}/spng/spng.c)
target_include_directories(libspng PUBLIC ${libspng_SOURCE_DIR}/spng)
target_compile_definitions(libspng PUBLIC SPNG_STATIC)
if(MSVC)
    target_compile_definitions(libspng PRIVATE _CRT_SECURE_NO_DEPRECATE)
endif()
if(WIN32)
    # Qt Core exports its bundled zlib (with the z_ prefix) on Windows.
    find_package(Qt6 REQUIRED COMPONENTS ZlibPrivate)
    target_link_libraries(libspng PUBLIC Qt6::ZlibPrivate Qt6::Core)
else()
    find_package(ZLIB REQUIRED)
    target_link_libraries(libspng PUBLIC ZLIB::ZLIB)
endif()
set(SPNG_LICENSE_DIR ${libspng_SOURCE_DIR})

# ============================================================================
# Monocypher for device sync cryptography (X25519, ChaCha20-Poly1305, BLAKE2b,
# Elligator 2). A single C file, dual-licensed BSD-2-Clause / CC0.
# ============================================================================
FetchContent_Declare(
    monocypher
    GIT_REPOSITORY https://github.com/LoupVaillant/Monocypher.git
    GIT_TAG        4.0.2
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  snaptray-no-cmake
)
FetchContent_MakeAvailable(monocypher)

add_library(monocypher STATIC ${monocypher_SOURCE_DIR}/src/monocypher.c)
target_include_directories(monocypher PUBLIC ${monocypher_SOURCE_DIR}/src)
set_target_properties(monocypher PROPERTIES POSITION_INDEPENDENT_CODE ON)
set(MONOCYPHER_LICENSE_DIR ${monocypher_SOURCE_DIR})

# ============================================================================
# libwebp for WebP animation encoding
# ============================================================================
FetchContent_Declare(
    libwebp
    GIT_REPOSITORY https://github.com/webmproject/libwebp.git
    GIT_TAG        v1.3.2
    GIT_SHALLOW    TRUE
)
# Link libwebp statically like the other fetched dependencies.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
# Disable building command-line tools and extras, but keep libwebpmux for animation
set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_LIBWEBPMUX ON CACHE BOOL "" FORCE)  # Required for animation encoding
FetchContent_MakeAvailable(libwebp)

# Re-enable AUTOMOC/AUTOUIC/AUTORCC for the main project
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# ============================================================================
# Library Targets for Modular Build
# ============================================================================
# Dependency graph:
#   snaptray_app -> snaptray_ui, snaptray_platform, snaptray_algorithms
#   snaptray_ui -> snaptray_core, snaptray_algorithms, snaptray_platform, snaptray_qml
#   snaptray_qml -> snaptray_core, snaptray_platform, snaptray_algorithms
#   snaptray_cli -> snaptray_core, snaptray_platform
#   snaptray_platform -> snaptray_core
#   snaptray_algorithms -> snaptray_core
#   snaptray_core -> Qt6 only
# ============================================================================

# ----------------------------------------------------------------------------
# snaptray_core: Foundation layer (annotations, settings, utilities)
# ----------------------------------------------------------------------------
add_library(snaptray_core STATIC
    src/annotations/AnnotationItem.cpp
    src/annotations/PencilStroke.cpp
    src/annotations/MarkerStroke.cpp
    src/annotations/LineAnnotationGeometry.cpp
    src/annotations/ArrowAnnotation.cpp
    src/annotations/AnnotationStyleLabels.cpp
    src/annotations/AnnotationZOrderCommands.cpp
    src/annotations/PolylineAnnotation.cpp
    src/annotations/ShapeAnnotation.cpp
    src/annotations/ShapeParameters.cpp
    src/annotations/AnnotationStyle.cpp
    src/annotations/AnnotationGeometry.cpp
    src/annotation/AnnotationSnapEngine.cpp
    src/annotations/StepBadgeAnnotation.cpp
    src/annotations/EmojiStickerAnnotation.cpp
    src/annotations/TextBoxAnnotation.cpp
    src/settings/AnnotationSettingsManager.cpp
    src/settings/AutoLaunchSyncPolicy.cpp
    src/settings/AutoLaunchSettingsManager.cpp
    src/settings/FileSettingsManager.cpp
    src/settings/OCRSettingsManager.cpp
    src/settings/PinWindowSettingsManager.cpp
    src/settings/RecordingSettingsManager.cpp
    src/settings/RegionCaptureSettingsManager.cpp
    src/settings/ScreenCanvasSettingsManager.cpp
    src/settings/WatermarkSettingsManager.cpp
    src/settings/BeautifySettingsManager.cpp
    src/settings/WindowsPrintScreenSettingsManager.cpp
    src/settings/LanguageManager.cpp
    src/beautify/PngThumbnail.cpp
    src/beautify/BeautifyBackgroundImage.cpp
    src/beautify/BeautifyRenderer.cpp
    src/beautify/BeautifySettingsJson.cpp
    src/beautify/FrameStyle.cpp
    src/beautify/FrameStyleLibrary.cpp
    src/update/UpdateSettingsManager.cpp
    src/platform/PlatformCapabilities.cpp
    # Scroll capture core (#265): frame alignment and settle detection
    src/scrollcapture/FrameRowHashes.cpp
    src/scrollcapture/RowHashShiftEstimator.cpp
    src/scrollcapture/ScrollContentAssembler.cpp
    src/scrollcapture/AnimatedSpots.cpp
    src/scrollcapture/ScrollCaptureSession.cpp
    src/scrollcapture/FrameSettleDetector.cpp
    src/platform/MacCLIInstaller.cpp
    src/platform/CaptureExclusionPolicy.cpp
    src/platform/AtomicFilePublish.cpp
    src/tools/ToolRegistry.cpp
    src/tools/ToolSectionConfig.cpp
    src/tools/CropDraftModel.cpp
    src/tools/StripDraftModel.cpp
    src/tools/MeasureEdgeScanner.cpp
    src/pinwindow/ImageStripTransform.cpp
    src/pinwindow/ForegroundCutout.cpp
    src/tools/ToolWidthSlot.cpp
    src/cursor/CursorAuthority.cpp
    src/cursor/CursorPlatformApplier.cpp
    src/cursor/CursorStyleCatalog.cpp
    src/utils/CoordinateHelper.cpp
    src/utils/DialogThemeUtils.cpp
    src/utils/FilenameTemplateEngine.cpp
    src/utils/ImageSaveUtils.cpp
    src/utils/ImageExportOptions.cpp
    src/utils/NativeFileDialogUtils.cpp
    src/utils/ScreenCaptureRegionUtils.cpp
    src/utils/VideoCropGeometry.cpp
    src/recording/WindowTimeline.cpp
    src/recording/WindowTimelineSidecar.cpp
    src/recording/RecordingAudioStatus.cpp
    src/recording/SessionClock.cpp
    src/recording/FramePacer.cpp
    src/recording/RecordingHealth.cpp
    src/recording/DiskSpaceGuard.cpp
    src/recording/RecordingSession.cpp
    src/recording/RecordingInterruption.cpp
    src/recording/CursorTimeline.cpp
    src/recording/WindowsCursorSupport.cpp
    src/recording/CursorEffects.cpp
    src/recording/CrispCursor.cpp
    src/recording/ZoomTrack.cpp
    src/recording/RedactionTrack.cpp
    src/recording/Mp4ExportOptions.cpp
    src/video/Mp4VideoSamples.cpp
    src/recording/RecordingAppearance.cpp
    src/recording/TimelineEdit.cpp
    src/recording/KeyTimeline.cpp
    src/recording/KeyOverlay.cpp
    src/recording/OverlayTrack.cpp
    src/recording/AudioTracks.cpp
    src/recording/AudioClipTrack.cpp
    src/recording/ShapeTrack.cpp
    src/video/AudioFileDecoder.cpp
    src/recording/AudioTimeStretch.cpp
    src/recording/AudioSegmentReader.cpp
    src/recording/RecordingDraft.cpp
    src/recording/RecordingProject.cpp
    include/recording/RecordingProject.h
    src/recording/RecordingFrameFilter.cpp
    src/recording/RecordingArea.cpp
    src/utils/OCRImageUtils.cpp
    src/utils/VerticalCJKNormalizer.cpp
    src/utils/OCRTextUtils.cpp
    src/utils/TextLayoutUtils.cpp
    src/sync/SyncCrypto.cpp
    src/sync/NoiseHandshake.cpp
    src/sync/CPacePairing.cpp
    src/sync/DeviceGroup.cpp
    src/sync/SyncProtocol.cpp
    src/sync/SyncImageCodec.cpp
    src/sync/SyncStore.cpp
    src/sync/SyncSession.cpp
    src/sync/SyncDiscovery.cpp
    src/sync/SyncService.cpp
    src/sync/SyncFileNames.cpp
    src/sync/RateLimiter.cpp
    src/settings/DeviceSyncSettingsManager.cpp
    # Headers with Q_OBJECT for MOC processing
    include/sync/SyncSession.h
    include/sync/SyncDiscovery.h
    include/sync/SyncService.h
    include/settings/RecordingSettingsManager.h
    include/settings/AnnotationSettingsManager.h
    include/settings/AutoLaunchSyncPolicy.h
    include/settings/AutoLaunchSettingsManager.h
    include/settings/FileSettingsManager.h
    include/settings/PinWindowSettingsManager.h
    include/settings/RegionCaptureSettingsManager.h
    include/settings/ScreenCanvasSettingsManager.h
    include/settings/WindowsPrintScreenSettingsManager.h
    include/settings/SettingsTheme.h
    include/beautify/FrameStyleLibrary.h
    include/cursor/CursorAuthority.h
    include/cursor/CursorPlatformApplier.h
    include/cursor/CursorStyleCatalog.h
    include/cursor/CursorSurfaceSupport.h
    include/cursor/CursorTypes.h
    include/platform/PlatformCapabilities.h
    include/tools/ToolRegistry.h
    include/tools/ToolSectionConfig.h
    include/utils/FilenameTemplateEngine.h
    include/utils/ImageSaveUtils.h
    include/utils/NativeFileDialogUtils.h
    resources/cursor_resources.qrc
)

target_include_directories(snaptray_core
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/generated
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_core
    PRIVATE libspng monocypher
    PUBLIC
        Qt6::Svg
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Concurrent
        Qt6::Network
)

qt_add_resources(snaptray_core "spng_license"
    PREFIX "/licenses/spng"
    BASE "${SPNG_LICENSE_DIR}"
    FILES "${SPNG_LICENSE_DIR}/LICENSE")

qt_add_resources(snaptray_core "monocypher_license"
    PREFIX "/licenses/monocypher"
    BASE "${MONOCYPHER_LICENSE_DIR}"
    FILES "${MONOCYPHER_LICENSE_DIR}/LICENCE.md")

# Disable qDebug() output in Release builds for core library
target_compile_definitions(snaptray_core PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# ----------------------------------------------------------------------------
# snaptray_colorwidgets: Color picker widgets library
# ----------------------------------------------------------------------------
add_library(snaptray_colorwidgets STATIC
    src/colorwidgets/ColorUtils.cpp
    src/colorwidgets/ColorWheel.cpp
    src/colorwidgets/GradientSlider.cpp
    src/colorwidgets/ColorPreview.cpp
    src/colorwidgets/ColorLineEdit.cpp
    src/colorwidgets/ColorDialog.cpp
    src/colorwidgets/StyledColorDialog.cpp
    src/colorwidgets/ColorPickerDialogCompat.cpp
    # Headers with Q_OBJECT for MOC processing
    include/colorwidgets/ColorWheel.h
    include/colorwidgets/GradientSlider.h
    include/colorwidgets/ColorPreview.h
    include/colorwidgets/ColorLineEdit.h
    include/colorwidgets/ColorDialog.h
    include/colorwidgets/StyledColorDialog.h
    include/colorwidgets/ColorPickerDialogCompat.h
)

target_include_directories(snaptray_colorwidgets
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_colorwidgets
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
    PRIVATE
        snaptray_platform
)

target_compile_definitions(snaptray_colorwidgets PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# ----------------------------------------------------------------------------
# snaptray_algorithms: Detection and image-processing algorithms
# ----------------------------------------------------------------------------
add_library(snaptray_algorithms STATIC
    # Gaussian blur for the mosaic tool
    src/utils/ImageBlur.cpp
    src/annotations/MosaicStroke.cpp
    src/annotations/MosaicRectAnnotation.cpp
    # Detection
    src/detection/BoundarySnapIndex.cpp
    src/detection/TextLineSnapper.cpp
    src/detection/TextLineGeometryCache.cpp
    src/detection/TableDetector.cpp
    # Headers with Q_OBJECT for MOC processing
    include/detection/TableDetector.h
)

target_include_directories(snaptray_algorithms
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_algorithms
    PUBLIC
        snaptray_core
)

target_compile_definitions(snaptray_algorithms PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# ----------------------------------------------------------------------------
# snaptray_platform: Platform-specific code (capture, encoding, OS APIs)
# ----------------------------------------------------------------------------
set(SNAPTRAY_LINUX_RECORDING_DEFAULT OFF)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(SNAPTRAY_LINUX_RECORDING_DEFAULT ON)
endif()
# Honor existing prototype build directories while migrating the option name.
if(DEFINED SNAPTRAY_ENABLE_FFMPEG_PROTOTYPE)
    set(SNAPTRAY_LINUX_RECORDING_DEFAULT ${SNAPTRAY_ENABLE_FFMPEG_PROTOTYPE})
    unset(SNAPTRAY_ENABLE_FFMPEG_PROTOTYPE CACHE)
endif()
option(SNAPTRAY_ENABLE_LINUX_RECORDING
    "Build Linux recording using system FFmpeg CLI and PulseAudio" ${SNAPTRAY_LINUX_RECORDING_DEFAULT})
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The FFmpeg recording backend is Linux-only")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LINUX_MEDIA REQUIRED IMPORTED_TARGET libpulse xcb xcb-shm xcb-randr)
endif()

add_library(snaptray_platform STATIC
    # Common sources
    src/capture/ICaptureEngine.cpp
    src/capture/IAudioCaptureEngine.cpp
    src/capture/AudioLevelMonitor.cpp
    include/capture/AudioLevelMonitor.h
    src/capture/TimestampedPcmMixer.cpp
    src/capture/ScreenSnapshot.cpp
    src/capture/OwnWindowCaptureHider.cpp
    src/capture/QtCaptureEngine.cpp
    src/encoding/EncoderFactory.cpp
    src/encoding/NativeGifEncoder.cpp
    src/encoding/WebPAnimEncoder.cpp
    src/recording/ScreenSourceService.cpp
    src/recording/WindowTimelineRecorder.cpp
    src/recording/CursorProbe.cpp
    src/recording/CursorTimelineRecorder.cpp
    src/recording/KeyProbe.cpp
    src/video/NativeEditExport.cpp
    src/recording/KeyTimelineRecorder.cpp
    src/video/IVideoFrameReader.cpp
    src/video/IVideoPlayer.cpp
    src/video/IVideoTranscoder.cpp
    src/VideoEncoderFactory.cpp
    src/QRCodeManager.cpp
    src/platform/QtQuickBackendPolicy.cpp
    src/platform/KeyboardModifiers.cpp
    src/platform/ClipboardImageFile.cpp
    src/platform/ClipboardImageCopy.cpp
    src/platform/ClipboardRequestOrder.cpp
    src/platform/SecretProtection.cpp
    # Scroll area detection and scroll injection (#265)
    src/scrollcapture/ScrollCaptureCommon.cpp
    $<$<NOT:$<PLATFORM_ID:Darwin,Windows>>:
        src/scrollcapture/ScrollCapturePlatform_stub.cpp
    >
    $<$<NOT:$<PLATFORM_ID:Darwin>>:
        src/ImageColorSpaceHelper.cpp
        src/platform/ForegroundSegmentation_stub.cpp
    >
    # Headers with Q_OBJECT for MOC processing
    include/IVideoEncoder.h
    include/encoding/NativeGifEncoder.h
    include/encoding/WebPAnimEncoder.h
    include/recording/ScreenSourceService.h
    include/capture/ICaptureEngine.h
    include/capture/CaptureDisplayResolver.h
    include/capture/IAudioCaptureEngine.h
    include/capture/TimestampedPcmMixer.h
    include/capture/ScreenSnapshot.h
    include/capture/QtCaptureEngine.h
    include/video/IVideoPlayer.h
    include/recording/WindowTimelineRecorder.h
    include/recording/CursorProbe.h
    include/recording/CursorTimelineRecorder.h
    include/recording/KeyProbe.h
    include/recording/KeyTimelineRecorder.h
    include/QRCodeManager.h
    include/ImageColorSpaceHelper.h
    include/platform/QtQuickBackendPolicy.h
    include/platform/WindowDragPolicy.h
    src/platform/LinuxClipboardOwner.cpp

    # macOS sources
    $<$<PLATFORM_ID:Darwin>:
        src/ImageColorSpaceHelper_mac.mm
        src/platform/WindowLevel_mac.mm
        src/platform/MacDockPresence_mac.mm
        src/platform/PreviousAppFocus_mac.mm
        src/platform/MacTrayActivationGuard_mac.mm
        src/platform/MacTrayAccessibility_mac.mm
        src/platform/PlatformFeatures_mac.mm
        src/platform/MacAXElement_mac.mm
        src/scrollcapture/ScrollCapturePlatform_mac.mm
        src/WindowDetector.mm
        src/OCRManager.mm
        src/platform/ForegroundSegmentation_mac.mm
        src/AutoLaunchManager_mac.mm
        src/capture/SCKCaptureEngine_mac.mm
        src/capture/CoreAudioCaptureEngine_mac.mm
        src/AVFoundationEncoder.mm
        src/video/AVFoundationFrameReader_mac.mm
        src/video/AVFoundationPlayer_mac.mm
        src/video/AVFoundationTranscoder_mac.mm
        src/recording/CursorProbe_mac.mm
        src/recording/KeyProbe_mac.mm
        src/video/NativeEditMedia_mac.mm
        src/video/PreviewPcmOutput_mac.mm
        src/video/RemixedAudioPreview.cpp
    >
    # macOS headers with Q_OBJECT
    $<$<PLATFORM_ID:Darwin>:
        include/AVFoundationEncoder.h
        include/capture/SCKCaptureEngine.h
        include/capture/CoreAudioCaptureEngine.h
    >

    # Cross-platform headers with Q_OBJECT (need MOC on all platforms)
    include/OCRManager.h
    include/WindowDetector.h

    # Windows sources
    $<$<PLATFORM_ID:Windows>:
        src/platform/WindowLevel_win.cpp
        src/platform/PathEnvUtils_win.cpp
        src/platform/PlatformFeatures_win.cpp
        src/scrollcapture/ScrollCapturePlatform_win.cpp
        src/WindowDetector_win.cpp
        src/OCRManager_win.cpp
        src/AutoLaunchManager_win.cpp
        src/capture/D3D11Frame_win.cpp
        src/capture/D3D11FrameComparer_win.cpp
        src/capture/DXGICaptureEngine_win.cpp
        src/capture/WGCCaptureEngine_win.cpp
        src/capture/WASAPIAudioCaptureEngine_win.cpp
        src/encoding/D3D11Nv12Converter_win.cpp
        src/encoding/MFSampleTimes_win.cpp
        src/MediaFoundationEncoder.cpp
        src/video/MediaFoundationPlayer_win.cpp
        src/recording/CursorProbe_win.cpp
        src/recording/KeyProbe_win.cpp
        src/video/PreviewPcmOutput_win.cpp
        src/video/RemixedAudioPreview.cpp
        src/video/MediaFoundationTranscoder_win.cpp
    >
    # Linux sources
    $<$<PLATFORM_ID:Linux>:
        src/platform/LinuxDesktopEnvironment_linux.cpp
        src/platform/LinuxQtQuickSmokeCheck.cpp
        src/platform/LinuxRecordingSmokeCheck.cpp
        src/platform/WindowLevel_linux.cpp
        src/platform/PlatformFeatures_linux.cpp
        src/WindowDetector_linux.cpp
        src/OCRManager_linux.cpp
        src/AutoLaunchManager_linux.cpp
    >
    # Windows headers with Q_OBJECT
    $<$<PLATFORM_ID:Windows>:
        include/MediaFoundationEncoder.h
        include/capture/DXGICaptureEngine.h
        include/capture/WGCCaptureEngine.h
        include/capture/WASAPIAudioCaptureEngine.h
    >
)

if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_compile_definitions(snaptray_core PRIVATE SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_sources(snaptray_platform PRIVATE
        src/encoding/FFmpegEncoder_linux.cpp
        src/encoding/FFmpegProcess_linux.cpp
        src/capture/X11CaptureEngine_linux.cpp
        src/capture/PulseAudioCaptureEngine_linux.cpp
        src/video/FFmpegMedia_linux.cpp
        src/video/FFmpegPlayer_linux.cpp
        src/video/FFmpegTranscoder_linux.cpp)
    target_link_libraries(snaptray_platform PRIVATE PkgConfig::LINUX_MEDIA)
    target_compile_definitions(snaptray_platform PRIVATE SNAPTRAY_ENABLE_LINUX_RECORDING)
endif()

# Device Sync uses owner-only files on macOS and DPAPI on Windows.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(SNAPTRAY_USE_LIBSECRET
        "Keep Device Sync's file key in the Secret Service (GNOME Keyring, KWallet) via libsecret" ON)
    if(SNAPTRAY_USE_LIBSECRET)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
        target_sources(snaptray_platform PRIVATE src/platform/SecretProtection_linux.cpp)
        target_link_libraries(snaptray_platform PRIVATE PkgConfig::LIBSECRET)
        target_compile_definitions(snaptray_platform PUBLIC SNAPTRAY_HAVE_LIBSECRET)
    endif()
endif()

# These Objective-C++ sources keep Cocoa/AVFoundation/ScreenCaptureKit objects
# in C++ storage or across asynchronous callbacks. Compile them with ARC so
# assigning nil and leaving a scope release the owned Objective-C/GCD objects.
set_source_files_properties(
    src/platform/WindowLevel_mac.mm
    src/OCRManager.mm
    src/platform/ForegroundSegmentation_mac.mm
    src/capture/SCKCaptureEngine_mac.mm
    src/capture/CoreAudioCaptureEngine_mac.mm
    src/AVFoundationEncoder.mm
    src/video/AVFoundationFrameReader_mac.mm
    src/video/AVFoundationPlayer_mac.mm
    src/video/AVFoundationTranscoder_mac.mm
    src/video/NativeEditMedia_mac.mm
    src/video/PreviewPcmOutput_mac.mm
    src/recording/CursorProbe_mac.mm
    src/recording/KeyProbe_mac.mm
    src/scrollcapture/ScrollCapturePlatform_mac.mm
    PROPERTIES COMPILE_FLAGS "-fobjc-arc"
)

target_include_directories(snaptray_platform
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
        ${CMAKE_BINARY_DIR}
        ${CMAKE_BINARY_DIR}/_deps/libwebp-src/src
        ${CMAKE_BINARY_DIR}/_deps/zxing-src/core/src
        ${CMAKE_BINARY_DIR}/_deps/zxing-build/core
)

target_link_libraries(snaptray_platform
    PUBLIC
        snaptray_core
        Qt6::Widgets
        Qt6::Gui
        Qt6::Quick
        Qt6::Concurrent
        webp
        libwebpmux
        ZXing::ZXing
)

if(APPLE)
    target_link_libraries(snaptray_platform
        PRIVATE
            "-framework CoreGraphics"
            "-framework ApplicationServices"
            "-framework Carbon"
            "-framework AppKit"
            "-framework QuartzCore"
            "-framework Vision"
            "-framework ServiceManagement"
            "-framework CoreMedia"
            "-framework CoreVideo"
            "-framework VideoToolbox"
            "-framework AVFoundation"
            "-framework CoreAudio"
            "-framework AudioToolbox"
            "-framework UniformTypeIdentifiers"
            "-weak_framework ScreenCaptureKit"
    )
elseif(WIN32)
    target_link_libraries(snaptray_platform
        PRIVATE
            dwmapi
            psapi
            windowsapp
            d3d11
            dxgi
            uiautomationcore
            imm32
            winmm
            avrt
            mfreadwrite
            mfplat
            mfuuid
            ole32
            propsys
            version
            crypt32
    )
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(X11 REQUIRED)
    target_link_libraries(snaptray_platform
        PRIVATE
            X11::X11
            X11::Xext
    )
    # Pointer shape (XFixes) and passive click events (XInput2) for the
    # recording cursor sidecar; without them only positions are recorded.
    if(X11_Xfixes_FOUND AND X11_Xi_FOUND)
        target_sources(snaptray_platform PRIVATE src/recording/X11CursorProbe_linux.cpp)
        target_link_libraries(snaptray_platform PRIVATE X11::Xfixes X11::Xi)
        target_compile_definitions(snaptray_platform PRIVATE SNAPTRAY_HAS_X11_CURSOR_PROBE)
        # Key presses for shortcut hints (#187), through XInput2 raw events.
        target_sources(snaptray_platform PRIVATE src/recording/X11KeyProbe_linux.cpp)
        target_compile_definitions(snaptray_platform PRIVATE SNAPTRAY_HAS_X11_KEY_PROBE)
    else()
        message(STATUS "libXfixes/libXi not found: recordings keep pointer positions only")
    endif()
endif()

target_compile_definitions(snaptray_platform PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# OCRManager_win.cpp consumes the WinRT OCR API via IAsyncOperation::get(), which
# pulls in <experimental/coroutine> under C++17. MSVC 14.51+ (VS 18) promotes its
# deprecation to a hard error (STL1011); silence it until a C++20 <coroutine> move.
if(WIN32)
    target_compile_definitions(snaptray_platform PRIVATE _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
endif()

# Suppress duplicate library warnings on macOS
if(APPLE)
    target_link_options(snaptray_platform PRIVATE "-Wl,-no_warn_duplicate_libraries")
endif()

# ----------------------------------------------------------------------------
# snaptray_cli: Command-line parsing and local CLI execution
# ----------------------------------------------------------------------------
add_library(snaptray_cli STATIC
    src/cli/CLIHandler.cpp
    src/cli/IPCProtocol.cpp
    src/cli/CaptureOutputHelper.cpp
    src/cli/commands/GuiCommand.cpp
    src/cli/commands/FullCommand.cpp
    src/cli/commands/ScreenCommand.cpp
    src/cli/commands/RegionCommand.cpp
    src/cli/commands/CanvasCommand.cpp
    src/cli/commands/PinCommand.cpp
    src/cli/commands/ConfigCommand.cpp
)

target_include_directories(snaptray_cli
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/generated
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_cli
    PUBLIC
        snaptray_core
        snaptray_platform
        Qt6::Core
        Qt6::Gui
        Qt6::Network
)

target_compile_definitions(snaptray_cli PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# ----------------------------------------------------------------------------
# snaptray_ui: UI components (widgets, tools, renderers)
# ----------------------------------------------------------------------------
add_library(snaptray_ui STATIC
    include/capture/PostCaptureCard.h
    src/capture/PostCaptureCard.cpp
    # Device sync UI bridge
    include/sync/DeviceSyncController.h
    src/sync/DeviceSyncController.cpp
    # Rendering
    src/GlassRenderer.cpp
    src/ToolbarStyle.cpp
    # Annotation UI
    src/AnnotationLayer.cpp
    src/annotation/ArrowBindings.cpp
    src/annotation/AnnotationMultiSelection.cpp
    src/annotation/AnnotationSelectionController.cpp
    src/InlineTextEditor.cpp
    src/TransformationGizmo.cpp
    src/annotation/AnnotationContext.cpp
    src/annotation/AnnotationSnapController.cpp
    src/annotation/AnnotationStyleEditor.cpp
    src/annotation/ColorPickOverlay.cpp
    src/annotation/AnnotationRenderHelper.cpp
    src/cursor/CursorManager.cpp

    # Tool system
    src/tools/ToolManager.cpp
    src/tools/handlers/PencilToolHandler.cpp
    src/tools/handlers/MarkerToolHandler.cpp
    src/tools/handlers/ArrowToolHandler.cpp
    src/tools/handlers/PolylineToolHandler.cpp
    src/tools/handlers/ShapeToolHandler.cpp
    src/tools/handlers/MosaicToolHandler.cpp
    src/tools/handlers/EraserToolHandler.cpp
    src/tools/handlers/StepBadgeToolHandler.cpp
    src/tools/handlers/EmojiStickerToolHandler.cpp
    src/tools/handlers/TextToolHandler.cpp
    src/tools/handlers/SelectionToolHandler.cpp
    src/tools/handlers/CropToolHandler.cpp
    src/tools/handlers/CutOutToolHandler.cpp
    src/tools/handlers/MeasureToolHandler.cpp

    # Hotkey management system
    src/hotkey/HotkeyManager.cpp
    src/widgets/TypeHotkeyDialog.cpp
    include/hotkey/HotkeyManager.h
    include/widgets/TypeHotkeyDialog.h

    # Region selection
    src/RegionSelector.cpp
    src/detection/RecognitionSession.cpp
    include/detection/RecognitionSession.h
    src/detection/LiveTextSelection.cpp
    include/detection/LiveTextSelection.h
    src/detection/LiveTextOverlay.cpp
    include/detection/LiveTextOverlay.h
    src/region/BoundarySnapController.cpp
    src/region/SelectionStateManager.cpp
    src/region/MagnifierPanel.cpp
    src/region/MagnifierOverlay.cpp
    src/region/SmartFocus.cpp
    src/region/CursorRulerPainter.cpp
    src/region/CapturePerfRecorder.cpp
    src/region/StaticCaptureBackgroundWindow.cpp
    src/region/CaptureChromeWindow.cpp
    src/region/SelectionDimmingOverlay.cpp
    src/region/SelectionDimensionLabel.cpp
    src/region/SelectionPreviewOverlay.cpp
    src/region/UpdateThrottler.cpp
    src/region/TextAnnotationEditor.cpp
    src/region/ShapeAnnotationEditor.cpp
    src/region/RegionPainter.cpp
    src/region/RegionInputHandler.cpp
    src/region/SelectionDirtyRegionPlanner.cpp
    src/region/RegionToolbarHandler.cpp
    src/region/RegionSettingsHelper.cpp
    src/region/SelectionResizeHelper.cpp
    src/region/RegionExportManager.cpp
    src/region/CaptureShortcutHintsOverlay.cpp
    src/history/AnnotationSerializer.cpp
    include/history/HistoryRecorder.h
    src/history/HistoryRecorder.cpp
    src/history/HistoryReplayDocument.cpp
    src/history/HistoryStore.cpp
    # PinWindow
    src/PinWindow.cpp
    src/PinWindowManager.cpp
    src/qml/HistoryModel.cpp
    src/qml/HistoryBackend.cpp
    src/qml/LibraryModel.cpp
    src/qml/QmlHistoryWindow.cpp
    src/pinwindow/PinWindowPlacement.cpp
    src/pinwindow/ResizeHandler.cpp
    src/pinwindow/UIIndicators.cpp
    src/pinwindow/PinHoverBar.cpp
    src/pinwindow/ClickThroughExitButton.cpp
    src/pinwindow/RegionLayoutManager.cpp
    src/pinwindow/RegionLayoutRenderer.cpp
    src/pinwindow/PinMergeHelper.cpp
    src/pinwindow/PinLayoutGeometry.cpp
    src/pinwindow/PinExportJob.cpp
    src/pinwindow/ForegroundCutoutRunner.cpp
    src/platform/ForegroundSegmentationWorker.cpp

    # Screen canvas
    include/ScreenCanvas.h
    include/ScreenCanvasManager.h
    include/ScreenCanvasSession.h
    src/ScreenCanvas.cpp
    src/ScreenCanvasSession.cpp
    src/ScreenCanvasManager.cpp

    # Renderers
    src/LaserPointerRenderer.cpp
    src/WatermarkRenderer.cpp
    src/LoadingSpinnerRenderer.cpp

    # Global UI components
    src/ui/DesignTokens.cpp
    src/ui/TrayTooltipFormatter.cpp
    src/ui/TrayRecordingIndicator.cpp
    include/ui/DesignTokens.h
    include/ui/TrayTooltipFormatter.h
    include/ui/TrayRecordingIndicator.h
    include/region/MagnifierOverlay.h

    # Update system
    src/update/InstallSourceDetector.cpp
    src/update/UpdateCoordinator.cpp
    include/update/IUpdateService.h
    include/update/InstallSourceDetector.h
    include/update/UpdateCoordinator.h
    include/update/UpdateSettingsManager.h

    # Platform-specific update sources
    $<$<PLATFORM_ID:Darwin>:
        src/update/InstallSourceDetector_mac.mm
        src/update/SparkleUpdateService_mac.mm
        include/update/SparkleReadyToInstallRaise.h
    >
    $<$<PLATFORM_ID:Windows>:
        src/update/InstallSourceDetector_win.cpp
        src/update/WinSparkleUpdateService_win.cpp
    >
    $<$<PLATFORM_ID:Linux>:
        src/update/InstallSourceDetector_linux.cpp
        src/update/UpdateServiceFactory_linux.cpp
        src/update/AppImageUpdateService_linux.cpp
        include/update/AppImageUpdateService.h
    >

    # macOS-only UI

    # Headers with Q_OBJECT for MOC processing
    include/annotations/AnnotationLayer.h
    include/annotation/AnnotationStyleEditor.h
    include/annotation/ColorPickOverlay.h
    include/cursor/CursorManager.h
    include/InlineTextEditor.h
    include/TransformationGizmo.h
    include/tools/ToolManager.h
    include/RegionSelector.h
    include/region/SelectionStateManager.h
    include/region/MagnifierPanel.h
    include/region/UpdateThrottler.h
    include/region/TextAnnotationEditor.h
    include/region/ShapeAnnotationEditor.h
    include/region/RegionPainter.h
    include/region/RegionInputHandler.h
    include/region/SelectionDirtyRegionPlanner.h
    include/region/RegionToolbarHandler.h
    include/region/RegionSettingsHelper.h
    include/region/RegionExportManager.h
    include/region/CaptureShortcutHintsOverlay.h
    include/region/CaptureChromeWindow.h
    include/history/HistoryStore.h
    include/PinWindow.h
    include/PinWindowManager.h
    include/qml/HistoryModel.h
    include/qml/LibraryModel.h
    include/qml/HistoryBackend.h
    include/qml/QmlHistoryWindow.h
    include/pinwindow/PinWindowPlacement.h
    include/pinwindow/ResizeHandler.h
    include/pinwindow/UIIndicators.h
    include/pinwindow/PinHoverBar.h
    include/pinwindow/ClickThroughExitButton.h
    include/pinwindow/RegionLayoutManager.h
    include/pinwindow/PinMergeHelper.h
    include/pinwindow/PinLayoutGeometry.h
    include/pinwindow/PinClosePrompt.h
    include/pinwindow/PinExportJob.h
    include/pinwindow/ForegroundCutoutRunner.h
    include/ScreenCanvas.h
    include/ScreenCanvasManager.h
    include/LaserPointerRenderer.h
    include/WatermarkRenderer.h
    include/LoadingSpinnerRenderer.h

    # Recording management (moved from APP_SOURCES for testability)
    src/RecordingManager.cpp
    src/RecordingInitTask.cpp
    src/RecordingRegionNormalizer.cpp
    src/recording/RecordingFileUtils.cpp
    src/encoding/EncodingWorker.cpp
    include/RecordingManager.h
    include/RecordingInitTask.h
    include/RecordingRegionNormalizer.h
    include/recording/RecordingFileUtils.h
    include/encoding/EncodingWorker.h
)

target_include_directories(snaptray_ui
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_ui
    PUBLIC
        snaptray_core
        snaptray_algorithms
        snaptray_platform
        snaptray_colorwidgets
        snaptray_qml
        Qt6::Widgets
        Qt6::Gui
        Qt6::Svg
        QHotkey::QHotkey
)

target_compile_definitions(snaptray_ui PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# ----------------------------------------------------------------------------
# snaptray_qml: QML/Qt Quick module (annotation canvas, QML UI)
# ----------------------------------------------------------------------------
# Token singletons: flatten into module root so they are accessible as
# PrimitiveTokens / SemanticTokens / ComponentTokens within SnapTrayQml.
# Token singletons
set_source_files_properties(
    src/qml/tokens/PrimitiveTokens.qml
    src/qml/tokens/SemanticTokens.qml
    src/qml/tokens/ComponentTokens.qml
    src/qml/tokens/CursorTokens.qml
    PROPERTIES
        QT_QML_SINGLETON_TYPE TRUE
)

# Flatten resource aliases so QML files are at e.g. :/SnapTrayQml/components/Toast.qml
# instead of :/SnapTrayQml/src/qml/components/Toast.qml
set_source_files_properties(src/qml/tokens/PrimitiveTokens.qml PROPERTIES QT_RESOURCE_ALIAS tokens/PrimitiveTokens.qml)
set_source_files_properties(src/qml/tokens/SemanticTokens.qml PROPERTIES QT_RESOURCE_ALIAS tokens/SemanticTokens.qml)
set_source_files_properties(src/qml/tokens/ComponentTokens.qml PROPERTIES QT_RESOURCE_ALIAS tokens/ComponentTokens.qml)
set_source_files_properties(src/qml/tokens/CursorTokens.qml PROPERTIES QT_RESOURCE_ALIAS tokens/CursorTokens.qml)
set_source_files_properties(src/qml/components/Toast.qml PROPERTIES QT_RESOURCE_ALIAS components/Toast.qml)
set_source_files_properties(src/qml/components/Badge.qml PROPERTIES QT_RESOURCE_ALIAS components/Badge.qml)
set_source_files_properties(src/qml/components/RecordingBoundary.qml PROPERTIES QT_RESOURCE_ALIAS components/RecordingBoundary.qml)
set_source_files_properties(src/qml/components/Countdown.qml PROPERTIES QT_RESOURCE_ALIAS components/Countdown.qml)
set_source_files_properties(src/qml/components/RecordingAreaSelector.qml PROPERTIES QT_RESOURCE_ALIAS components/RecordingAreaSelector.qml)
set_source_files_properties(src/qml/components/DelayedCaptureIndicator.qml PROPERTIES QT_RESOURCE_ALIAS components/DelayedCaptureIndicator.qml)
set_source_files_properties(src/qml/components/RecordingTooltip.qml PROPERTIES QT_RESOURCE_ALIAS components/RecordingTooltip.qml)
set_source_files_properties(src/qml/components/GlassSurface.qml PROPERTIES QT_RESOURCE_ALIAS components/GlassSurface.qml)
set_source_files_properties(src/qml/components/ToolbarButton.qml PROPERTIES QT_RESOURCE_ALIAS components/ToolbarButton.qml)
set_source_files_properties(src/qml/components/PanelSurface.qml PROPERTIES QT_RESOURCE_ALIAS components/PanelSurface.qml)
set_source_files_properties(src/qml/components/ContextActionMenu.qml PROPERTIES QT_RESOURCE_ALIAS components/ContextActionMenu.qml)
set_source_files_properties(src/qml/components/ThumbnailCard.qml PROPERTIES QT_RESOURCE_ALIAS components/ThumbnailCard.qml)

# Floating toolbar
set_source_files_properties(src/qml/toolbar/FloatingToolbar.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/FloatingToolbar.qml)
set_source_files_properties(src/qml/toolbar/ToolbarOverflowMenu.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ToolbarOverflowMenu.qml)
set_source_files_properties(src/qml/pin/PinHoverBar.qml PROPERTIES QT_RESOURCE_ALIAS pin/PinHoverBar.qml)
set_source_files_properties(src/qml/pin/PinValuePanel.qml PROPERTIES QT_RESOURCE_ALIAS pin/PinValuePanel.qml)
set_source_files_properties(src/qml/settings/PreviewLake.jpg PROPERTIES QT_RESOURCE_ALIAS settings/PreviewLake.jpg)
set_source_files_properties(src/qml/toolbar/ToolbarButtonState.js PROPERTIES QT_RESOURCE_ALIAS toolbar/ToolbarButtonState.js)
set_source_files_properties(src/qml/toolbar/ToolOptionsStrip.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ToolOptionsStrip.qml)
set_source_files_properties(src/qml/toolbar/ColorPaletteSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ColorPaletteSection.qml)
set_source_files_properties(src/qml/toolbar/WidthSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/WidthSection.qml)
set_source_files_properties(src/qml/toolbar/TextFormattingSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/TextFormattingSection.qml)
set_source_files_properties(src/qml/toolbar/ShapeSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ShapeSection.qml)
set_source_files_properties(src/qml/toolbar/CropSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/CropSection.qml)
set_source_files_properties(src/qml/toolbar/CutOutSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/CutOutSection.qml)
set_source_files_properties(src/qml/toolbar/MeasureSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/MeasureSection.qml)
set_source_files_properties(src/qml/toolbar/ArrowStyleSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ArrowStyleSection.qml)
set_source_files_properties(src/qml/toolbar/LineStyleSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/LineStyleSection.qml)
set_source_files_properties(src/qml/toolbar/SizeSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/SizeSection.qml)
set_source_files_properties(src/qml/toolbar/ArrangeSection.qml PROPERTIES QT_RESOURCE_ALIAS toolbar/ArrangeSection.qml)

# Settings controls
set_source_files_properties(src/qml/controls/SettingsSection.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsSection.qml)
set_source_files_properties(src/qml/controls/SettingsRow.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsRow.qml)
set_source_files_properties(src/qml/controls/SettingsPageHeader.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsPageHeader.qml)
set_source_files_properties(src/qml/controls/SettingsToggle.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsToggle.qml)
set_source_files_properties(src/qml/controls/SettingsSlider.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsSlider.qml)
set_source_files_properties(src/qml/controls/SettingsStepper.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsStepper.qml)
set_source_files_properties(src/qml/controls/SettingsCombo.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsCombo.qml)
set_source_files_properties(src/qml/controls/SettingsPathPicker.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsPathPicker.qml)
set_source_files_properties(src/qml/controls/SettingsButton.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsButton.qml)
set_source_files_properties(src/qml/controls/SettingsPermissionRow.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsPermissionRow.qml)
set_source_files_properties(src/qml/controls/Spacer.qml PROPERTIES QT_RESOURCE_ALIAS controls/Spacer.qml)
set_source_files_properties(src/qml/controls/FocusFrame.qml PROPERTIES QT_RESOURCE_ALIAS controls/FocusFrame.qml)
set_source_files_properties(src/qml/controls/BusySpinner.qml PROPERTIES QT_RESOURCE_ALIAS controls/BusySpinner.qml)
set_source_files_properties(src/qml/controls/SettingsRadioGroup.qml PROPERTIES QT_RESOURCE_ALIAS controls/SettingsRadioGroup.qml)
set_source_files_properties(src/qml/controls/SvgIcon.qml PROPERTIES QT_RESOURCE_ALIAS controls/SvgIcon.qml)

# Settings pages
set_source_files_properties(src/qml/settings/SettingsWindow.qml PROPERTIES QT_RESOURCE_ALIAS settings/SettingsWindow.qml)
set_source_files_properties(src/qml/settings/SettingsSidebar.qml PROPERTIES QT_RESOURCE_ALIAS settings/SettingsSidebar.qml)
set_source_files_properties(src/qml/settings/GeneralSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/GeneralSettings.qml)
set_source_files_properties(src/qml/settings/HotkeySettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/HotkeySettings.qml)
set_source_files_properties(src/qml/settings/DeviceSyncSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/DeviceSyncSettings.qml)
set_source_files_properties(src/qml/settings/CaptureSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/CaptureSettings.qml)
set_source_files_properties(src/qml/settings/PinWindowSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/PinWindowSettings.qml)
set_source_files_properties(src/qml/settings/ToolbarSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/ToolbarSettings.qml)
set_source_files_properties(src/qml/settings/OCRSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/OCRSettings.qml)
set_source_files_properties(src/qml/settings/RecordingSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/RecordingSettings.qml)
set_source_files_properties(src/qml/settings/SavingSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/SavingSettings.qml)
set_source_files_properties(src/qml/settings/UpdatesSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/UpdatesSettings.qml)
set_source_files_properties(src/qml/settings/AboutSettings.qml PROPERTIES QT_RESOURCE_ALIAS settings/AboutSettings.qml)

# Dialog components
set_source_files_properties(src/qml/components/DialogBase.qml PROPERTIES QT_RESOURCE_ALIAS components/DialogBase.qml)
set_source_files_properties(src/qml/controls/DialogButton.qml PROPERTIES QT_RESOURCE_ALIAS controls/DialogButton.qml)
set_source_files_properties(src/qml/dialogs/OCRResultDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/OCRResultDialog.qml)
set_source_files_properties(src/qml/dialogs/AppImageUpdateDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/AppImageUpdateDialog.qml)
set_source_files_properties(src/qml/dialogs/UpdateDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/UpdateDialog.qml)
set_source_files_properties(src/qml/dialogs/QRCodeResultDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/QRCodeResultDialog.qml)
set_source_files_properties(src/qml/dialogs/PinLayoutDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/PinLayoutDialog.qml)
set_source_files_properties(src/qml/dialogs/PinCloseDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/PinCloseDialog.qml)
set_source_files_properties(src/qml/dialogs/DeviceSyncCard.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/DeviceSyncCard.qml)
set_source_files_properties(src/qml/dialogs/ImageExportDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/ImageExportDialog.qml)
set_source_files_properties(src/qml/recording/RecordingPrompterView.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingPrompterView.qml)
set_source_files_properties(src/qml/dialogs/ScreenPickerDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/ScreenPickerDialog.qml)
set_source_files_properties(src/qml/dialogs/RecordingRecoveryDialog.qml PROPERTIES QT_RESOURCE_ALIAS dialogs/RecordingRecoveryDialog.qml)

# Recording preview
set_source_files_properties(src/qml/recording/EditorChoice.qml PROPERTIES QT_RESOURCE_ALIAS recording/EditorChoice.qml)
set_source_files_properties(src/qml/recording/EditorTimelineSegment.qml PROPERTIES QT_RESOURCE_ALIAS recording/EditorTimelineSegment.qml)
set_source_files_properties(src/qml/recording/RecordingPreview.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingPreview.qml)
set_source_files_properties(src/qml/recording/RecordingExportPanel.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingExportPanel.qml)
set_source_files_properties(src/qml/recording/RecordingEditorShell.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingEditorShell.qml)
set_source_files_properties(src/qml/recording/RecordingCropOverlay.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingCropOverlay.qml)

# Recording control bar
set_source_files_properties(src/qml/recording/RecordingControlBarLoader.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingControlBarLoader.qml)
set_source_files_properties(src/qml/recording/RecordingControlBar.qml PROPERTIES QT_RESOURCE_ALIAS recording/RecordingControlBar.qml)
set_source_files_properties(src/qml/panels/BeautifyPanel.qml PROPERTIES QT_RESOURCE_ALIAS panels/BeautifyPanel.qml)
set_source_files_properties(src/qml/panels/EmojiPickerPopup.qml PROPERTIES QT_RESOURCE_ALIAS panels/EmojiPickerPopup.qml)
set_source_files_properties(src/qml/panels/HistoryWindow.qml PROPERTIES QT_RESOURCE_ALIAS panels/HistoryWindow.qml)

# Capture overlay panels
set_source_files_properties(src/qml/panels/RegionControlPanel.qml PROPERTIES QT_RESOURCE_ALIAS panels/RegionControlPanel.qml)

set(SNAPTRAY_QML_NATIVE_SOURCES
    src/qml/QmlOverlayManager.mm
    src/qml/RecordingPrompter.mm
    src/qml/QmlRecordingBoundary.mm
    src/qml/QmlRecordingControlBar.mm
    src/qml/QmlCountdownOverlay.mm
    src/qml/RecordingPreviewBackend.mm
    src/qml/QmlWindowedToolbar.mm
    src/qml/ToolbarOverflowPopup.mm
    src/qml/QmlFloatingToolbar.mm
    src/qml/QmlFloatingSubToolbar.mm
    src/qml/ToolbarTooltipController.mm
    src/qml/QmlDialog.mm
    src/qml/QmlOverlayPanel.mm
)

if(NOT APPLE)
    set_source_files_properties(${SNAPTRAY_QML_NATIVE_SOURCES} PROPERTIES LANGUAGE CXX)
endif()

if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    set(linux_recording_dialog src/qml/dialogs/FFmpegSetupDialog.qml)
    set_source_files_properties(${linux_recording_dialog} PROPERTIES QT_RESOURCE_ALIAS dialogs/FFmpegSetupDialog.qml)
endif()

qt_add_qml_module(snaptray_qml
    URI SnapTrayQml
    VERSION 1.0
    STATIC
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/SnapTrayQml"
    RESOURCE_PREFIX "/"
    QML_FILES
        src/qml/tokens/PrimitiveTokens.qml
        src/qml/tokens/SemanticTokens.qml
        src/qml/tokens/ComponentTokens.qml
        src/qml/tokens/CursorTokens.qml
        src/qml/components/Toast.qml
        src/qml/components/Badge.qml
        src/qml/components/RecordingBoundary.qml
        src/qml/components/Countdown.qml
        src/qml/components/RecordingAreaSelector.qml
        src/qml/components/DelayedCaptureIndicator.qml
        src/qml/components/RecordingTooltip.qml
        src/qml/components/GlassSurface.qml
        src/qml/components/ToolbarButton.qml
        src/qml/components/PanelSurface.qml
        src/qml/components/ContextActionMenu.qml
        src/qml/components/ThumbnailCard.qml
        src/qml/components/ToolbarChevron.qml
        src/qml/components/DialogBase.qml
        src/qml/controls/SettingsSection.qml
        src/qml/controls/SettingsRow.qml
        src/qml/controls/SettingsPageHeader.qml
        src/qml/controls/SettingsToggle.qml
        src/qml/controls/SettingsSlider.qml
        src/qml/controls/SettingsStepper.qml
        src/qml/controls/SettingsCombo.qml
        src/qml/controls/SettingsPathPicker.qml
        src/qml/controls/SettingsButton.qml
        src/qml/controls/SettingsPermissionRow.qml
        src/qml/controls/Spacer.qml
        src/qml/controls/FocusFrame.qml
        src/qml/controls/BusySpinner.qml
        src/qml/controls/SettingsRadioGroup.qml
        src/qml/controls/SvgIcon.qml
        src/qml/controls/DialogButton.qml
        src/qml/settings/SettingsWindow.qml
        src/qml/settings/SettingsSidebar.qml
        src/qml/settings/GeneralSettings.qml
        src/qml/settings/HotkeySettings.qml
        src/qml/settings/DeviceSyncSettings.qml
        src/qml/settings/CaptureSettings.qml
        src/qml/settings/PinWindowSettings.qml
        src/qml/settings/ToolbarSettings.qml
        src/qml/settings/OCRSettings.qml
        src/qml/settings/RecordingSettings.qml
        src/qml/settings/SavingSettings.qml
        src/qml/settings/UpdatesSettings.qml
        src/qml/settings/AboutSettings.qml
        src/qml/recording/RecordingEditorShell.qml
        src/qml/recording/RecordingExportPanel.qml
        src/qml/recording/EditorChoice.qml
        src/qml/recording/EditorTimelineSegment.qml
        src/qml/recording/RecordingPreview.qml
        src/qml/recording/RecordingCropOverlay.qml
        src/qml/recording/RecordingControlBar.qml
        src/qml/recording/RecordingControlBarLoader.qml
        src/qml/panels/BeautifyPanel.qml
        src/qml/panels/EmojiPickerPopup.qml
        src/qml/panels/HistoryWindow.qml
        src/qml/dialogs/OCRResultDialog.qml
        src/qml/dialogs/UpdateDialog.qml
        src/qml/dialogs/AppImageUpdateDialog.qml
        src/qml/dialogs/QRCodeResultDialog.qml
        src/qml/recording/RecordingPrompterView.qml
        src/qml/dialogs/ScreenPickerDialog.qml
        src/qml/dialogs/PinLayoutDialog.qml
        src/qml/dialogs/PinCloseDialog.qml
        src/qml/dialogs/DeviceSyncCard.qml
        src/qml/dialogs/ImageExportDialog.qml
        ${linux_recording_dialog}
        src/qml/dialogs/RecordingRecoveryDialog.qml
        src/qml/toolbar/FloatingToolbar.qml
        src/qml/toolbar/ToolbarOverflowMenu.qml
        src/qml/pin/PinHoverBar.qml
        src/qml/pin/PinValuePanel.qml
        src/qml/toolbar/ToolOptionsStrip.qml
        src/qml/toolbar/ColorPaletteSection.qml
        src/qml/toolbar/WidthSection.qml
        src/qml/toolbar/TextFormattingSection.qml
        src/qml/toolbar/ShapeSection.qml
        src/qml/toolbar/CropSection.qml
        src/qml/toolbar/CutOutSection.qml
        src/qml/toolbar/MeasureSection.qml
        src/qml/toolbar/ArrowStyleSection.qml
        src/qml/toolbar/LineStyleSection.qml
        src/qml/toolbar/SizeSection.qml
        src/qml/toolbar/ArrangeSection.qml
        src/qml/panels/RegionControlPanel.qml
    RESOURCES
        src/qml/settings/PreviewLake.jpg
        src/qml/toolbar/ToolbarButtonState.js
    SOURCES
        src/ui/DesignSystem.cpp
        include/ui/DesignSystem.h
        src/qml/ThemeManager.cpp
        include/qml/ThemeManager.h
        src/qml/BeautifyPanelBackend.cpp
        include/qml/BeautifyPanelBackend.h
        src/qml/BeautifyPreviewItem.cpp
        include/qml/BeautifyPreviewItem.h
        src/qml/EmojiPickerBackend.cpp
        include/qml/EmojiPickerBackend.h
        ${SNAPTRAY_QML_NATIVE_SOURCES}
        src/qml/OverlayViewPool.cpp
        include/qml/QmlOverlayManager.h
        include/qml/OverlayViewPool.h
        include/qml/ToolbarTooltipController.h
        src/qml/QmlBeautifyPanel.cpp
        include/qml/QmlBeautifyPanel.h
        src/qml/QmlEmojiPickerPopup.cpp
        include/qml/QmlEmojiPickerPopup.h
        src/qml/QmlToast.cpp
        include/qml/QmlToast.h
        src/qml/QmlBadge.cpp
        include/qml/QmlBadge.h
        src/qml/QmlDelayedCaptureIndicator.cpp
        include/qml/QmlDelayedCaptureIndicator.h
        include/qml/QmlRecordingBoundary.h
        include/qml/QmlRecordingControlBar.h
        include/qml/QmlCountdownOverlay.h
        src/qml/VideoPlaybackItem.cpp
        include/qml/VideoPlaybackItem.h
        src/qml/RecordingFilmstrip.cpp
        include/qml/RecordingFilmstrip.h
        src/qml/RecordingCursorOverlay.cpp
        include/qml/RecordingCursorOverlay.h
        src/qml/RecordingAppearanceOverlay.cpp
        include/qml/RecordingAppearanceOverlay.h
        src/qml/RecordingKeyOverlay.cpp
        include/qml/RecordingKeyOverlay.h
        src/qml/RecordingOverlayItem.cpp
        include/qml/RecordingOverlayItem.h
        src/qml/SvgIconItem.cpp
        include/qml/SvgIconItem.h
        include/qml/RecordingPreviewBackend.h
        src/qml/ToolbarNavigation.cpp
        src/qml/ToolbarNavigation.h
        src/qml/ToolbarViewModelBase.cpp
        include/qml/ToolbarViewModelBase.h
        src/qml/PinToolbarViewModel.cpp
        include/qml/PinToolbarViewModel.h
        src/qml/PinHoverBarViewModel.cpp
        include/qml/PinHoverBarViewModel.h
        include/qml/QmlWindowedToolbar.h
        include/qml/ToolbarOverflowPopup.h
        src/qml/PinToolOptionsViewModel.cpp
        include/qml/PinToolOptionsViewModel.h
        src/qml/RegionToolbarViewModel.cpp
        include/qml/RegionToolbarViewModel.h
        src/qml/CanvasToolbarViewModel.cpp
        include/qml/CanvasToolbarViewModel.h
        include/qml/QmlFloatingToolbar.h
        include/qml/QmlFloatingSubToolbar.h
        include/qml/QmlDialog.h
        src/qml/DialogImageProvider.cpp
        include/qml/DialogImageProvider.h
        src/qml/ScreenPickerViewModel.cpp
        include/qml/ScreenPickerViewModel.h
        src/qml/RecordingRecoveryViewModel.cpp
        include/qml/RecordingRecoveryViewModel.h
        src/qml/RecordingLibraryViewModel.cpp
        src/qml/RecordingProjectThumbnail.cpp
        src/qml/QuickSaveAction.cpp
        include/qml/QuickSaveAction.h
        src/qml/QmlRecordingAreaSelector.cpp
        include/qml/QmlRecordingAreaSelector.h
        include/qml/RecordingLibraryViewModel.h
        src/qml/OCRResultViewModel.cpp
        include/qml/OCRResultViewModel.h
        src/qml/ImageExportViewModel.cpp
        include/qml/ImageExportViewModel.h
        src/qml/ImageExportDialogController.cpp
        include/qml/ImageExportDialogController.h
        src/qml/UpdateDialogViewModel.cpp
        include/qml/UpdateDialogViewModel.h
        src/qml/QRCodeResultViewModel.cpp
        include/qml/QRCodeResultViewModel.h
        include/qml/QmlOverlayPanel.h
        src/qml/RegionControlViewModel.cpp
        include/qml/RegionControlViewModel.h
)

if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_sources(snaptray_qml PRIVATE src/qml/FFmpegSetup_linux.cpp include/qml/FFmpegSetup.h)
    set_source_files_properties(src/MainApplication.cpp src/qml/RecordingPreviewBackend.mm
        src/encoding/EncodingWorker.cpp
        PROPERTIES COMPILE_DEFINITIONS SNAPTRAY_ENABLE_LINUX_RECORDING)
endif()

target_include_directories(snaptray_qml
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/include/qml
        ${CMAKE_SOURCE_DIR}/include/ui
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
        ${CMAKE_BINARY_DIR}
)

target_link_libraries(snaptray_qml
    PUBLIC
        snaptray_core
        snaptray_platform
        snaptray_algorithms
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickWidgets
        Qt6::Svg
        Qt6::Concurrent
)

if(APPLE)
    target_link_libraries(snaptray_qml PRIVATE "-framework Cocoa")
endif()

target_compile_definitions(snaptray_qml PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# Each library has different Qt definitions and include paths. Keep its PCH
# private, and leave project headers and generated files out of the header list.
foreach(target IN ITEMS snaptray_core snaptray_ui snaptray_qml)
    target_precompile_headers(${target} PRIVATE
        <QByteArray>
        <QList>
        <QObject>
        <QPoint>
        <QRect>
        <QString>
        <QVariant>
        <QColor>
        <QImage>
    )
endforeach()

# This project does not enable OBJCXX. On macOS Clang infers Objective-C++ from
# the .mm extension, so a CXX language expression alone cannot protect it.
# Include any new .mm sources in these PCH targets in the exclusion list below.
if(APPLE)
    set_source_files_properties(
        ${SNAPTRAY_QML_NATIVE_SOURCES}
        src/update/InstallSourceDetector_mac.mm
        src/update/SparkleUpdateService_mac.mm
        PROPERTIES SKIP_PRECOMPILE_HEADERS ON
    )
endif()

# ============================================================================
# Main Application Executable
# ============================================================================

# Application-specific sources (orchestration and entry point)
# NOTE: Recording components moved to snaptray_ui for testability
set(APP_SOURCES
    src/main.cpp
    src/MainApplication.cpp
    src/CaptureManager.cpp
    src/SingleInstanceGuard.cpp
    src/qml/SettingsBackend.cpp
    src/qml/QmlSettingsWindow.cpp
)

set(RESOURCES
    resources/resources.qrc
)

# Application-specific headers
set(APP_HEADERS
    include/MainApplication.h
    include/CaptureManager.h
    include/SingleInstanceGuard.h
    include/qml/SettingsBackend.h
    include/qml/QmlSettingsWindow.h
)

# Windows application icon resource
if(WIN32)
    set(WIN32_RESOURCES "${CMAKE_BINARY_DIR}/snaptray.rc")
endif()

# Create executable linking to library targets
add_executable(${PROJECT_NAME} ${APP_SOURCES} ${APP_HEADERS} ${RESOURCES} ${WIN32_RESOURCES})
set_target_properties(${PROJECT_NAME} PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Only use Windows subsystem (no console) for non-Debug builds
# Debug builds will show a console window for easier debugging
if(WIN32)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        WIN32_EXECUTABLE $<NOT:$<CONFIG:Debug>>
        OUTPUT_NAME "${APP_DISPLAY_NAME}"
    )
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_BINARY_DIR}
)

# Link all library targets - they handle their own dependencies
target_link_libraries(${PROJECT_NAME} PRIVATE
    snaptray_ui
    snaptray_cli
    snaptray_platform
    snaptray_algorithms
    snaptray_core
    snaptray_qmlplugin
    Qt6::Network
)

# Build the real controller without linking the probe or offline viewer.
# Windows candidates can exercise the production gate. Shipping builds
# omit the controller by default, even when a Debug hotkey was saved.
if(APPLE OR WIN32)
    set(scroll_controller "$<CONFIG:Debug>")
    if(WIN32)
        option(SNAPTRAY_WINDOWS_SCROLL_CANDIDATE "Link the gated Windows scroll controller outside Debug" OFF)
        if(SNAPTRAY_WINDOWS_SCROLL_CANDIDATE OR SNAPTRAY_WINDOWS_LONGSHOT_BETA)
            set(scroll_controller 1)
            target_compile_definitions(snaptray_core PUBLIC SNAPTRAY_WINDOWS_SCROLL_CANDIDATE)
        endif()
        if(SNAPTRAY_WINDOWS_LONGSHOT_BETA)
            target_compile_definitions(snaptray_core PUBLIC SNAPTRAY_WINDOWS_LONGSHOT_BETA)
        endif()
    endif()
    add_subdirectory(src/scrollcapture/debug)
    target_link_libraries(${PROJECT_NAME} PRIVATE $<${scroll_controller}:snaptray_scroll_controller>)
endif()

# Disable qDebug() output in Release builds
target_compile_definitions(${PROJECT_NAME} PRIVATE
    $<$<NOT:$<CONFIG:Debug>>:QT_NO_DEBUG_OUTPUT>
)

# macOS-specific settings
if(APPLE)
    # Suppress duplicate library warnings from the static library graph
    target_link_options(${PROJECT_NAME} PRIVATE "-Wl,-no_warn_duplicate_libraries")
    # Add icon to bundle
    set(MACOSX_BUNDLE_ICON_FILE snaptray.icns)
    set(APP_ICON_MACOSX ${CMAKE_SOURCE_DIR}/resources/icons/snaptray.icns)
    set_source_files_properties(${APP_ICON_MACOSX} PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(${PROJECT_NAME} PRIVATE ${APP_ICON_MACOSX})

    set_target_properties(${PROJECT_NAME} PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_BINARY_DIR}/Info.plist"
        MACOSX_BUNDLE_BUNDLE_NAME "${APP_DISPLAY_NAME}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${APP_BUNDLE_ID}"
        MACOSX_BUNDLE_ICON_FILE snaptray.icns
        OUTPUT_NAME "${APP_DISPLAY_NAME}"
    )
endif()

# ============================================================================
# Internationalization (i18n)
# ============================================================================
set(TS_FILES
    translations/snaptray_ar.ts
    translations/snaptray_cs.ts
    translations/snaptray_de.ts
    translations/snaptray_el.ts
    translations/snaptray_es_MX.ts
    translations/snaptray_fi.ts
    translations/snaptray_fr.ts
    translations/snaptray_it.ts
    translations/snaptray_ja.ts
    translations/snaptray_ko.ts
    translations/snaptray_lt.ts
    translations/snaptray_nl.ts
    translations/snaptray_pl.ts
    translations/snaptray_pt.ts
    translations/snaptray_pt_PT.ts
    translations/snaptray_ru.ts
    translations/snaptray_sr.ts
    translations/snaptray_sv.ts
    translations/snaptray_th.ts
    translations/snaptray_tr.ts
    translations/snaptray_vi.ts
    translations/snaptray_zh_CN.ts
    translations/snaptray_zh_HK.ts
    translations/snaptray_zh_TW.ts
)
list(TRANSFORM TS_FILES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

qt_add_translations(${PROJECT_NAME}
    TS_FILES ${TS_FILES}
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -locations none
    SOURCE_TARGETS
        snaptray_qml
        snaptray_core
        snaptray_ui
        snaptray_qml
        snaptray_platform
        snaptray_colorwidgets
        snaptray_algorithms
        ${PROJECT_NAME}
)

# ============================================================================
# Testing Configuration
# ============================================================================
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    add_executable(SnapTrayRecordingPrototype tools/recording-prototype/main.cpp)
    target_link_libraries(SnapTrayRecordingPrototype PRIVATE snaptray_ui)
endif()

if(BUILD_TESTING)
    # Developer tool: prints a recording's pointer sidecar.
    add_executable(SnapTrayCursorInspector tools/cursor-inspector/main.cpp)
    target_link_libraries(SnapTrayCursorInspector PRIVATE snaptray_core)
    # Developer tool: probes system-reported scroll areas and programmatic
    # scrolling, writing JSON lines for the #265 measurements.
    add_executable(SnapTrayScrollProbe tools/scroll-probe/main.cpp
        tools/scroll-probe/ContentExport.cpp)
    target_include_directories(SnapTrayScrollProbe PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(SnapTrayScrollProbe PRIVATE snaptray_ui Qt6::Widgets)
    add_subdirectory(tools/scroll-review)
    add_subdirectory(tests)
endif()
