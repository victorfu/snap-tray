# ============================================================================
# SnapTray Tests Configuration
# ============================================================================
# Tests now link against library targets instead of compiling source files directly.
# This provides faster incremental builds and ensures tests use the same code as the app.
# ============================================================================

# Find Qt6 Test component for unit tests
find_package(Qt6 REQUIRED COMPONENTS Test QuickTest)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(NAME Build_AffectedTests
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Build/tst_AffectedTests.py"
            "${CMAKE_COMMAND}")
set_tests_properties(Build_AffectedTests PROPERTIES TIMEOUT 60 LABELS "unit")

add_test(NAME Docs_DeveloperRoutes
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Docs/tst_DeveloperRoutes.py" "${CMAKE_SOURCE_DIR}")
set_tests_properties(Docs_DeveloperRoutes PROPERTIES TIMEOUT 30 LABELS "unit;docs")

# Website analytics contract (docs/assets/js/analytics.js). Needs Node 18+.
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
    add_test(NAME Docs_SiteAnalytics
        COMMAND ${NODE_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Docs/tst_SiteAnalytics.js" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Docs_SiteAnalytics PROPERTIES TIMEOUT 30 LABELS "unit;docs")
else()
    message(STATUS "Node.js not found: skipping Docs_SiteAnalytics")
endif()


# Compile this bootstrap directly into every C++ test executable. It enables
# a test-only settings override before main() and gives each process its own
# temporary INI store, so calls through SnapTray::getSettings() cannot read,
# remove, or overwrite the user's SnapTray settings.
add_library(snaptray_test_settings_isolation OBJECT TestSettingsIsolation.cpp)
target_include_directories(snaptray_test_settings_isolation PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}/generated
)
target_link_libraries(snaptray_test_settings_isolation PRIVATE Qt6::Core)

add_test(
    NAME Packaging_MacMicrophoneMetadata
    COMMAND ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_MacMicrophoneMetadata.py"
            "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(Packaging_MacMicrophoneMetadata PROPERTIES TIMEOUT 30 LABELS "unit;packaging")

add_test(NAME Packaging_MacQtSelection
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_MacQtSelection.py"
            "${CMAKE_SOURCE_DIR}")
set_tests_properties(Packaging_MacQtSelection PROPERTIES TIMEOUT 60 LABELS "unit;packaging")

if(WIN32)
    add_test(NAME Packaging_WindowsNsisOwnership
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_WindowsNsisOwnership.py" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Packaging_WindowsNsisOwnership PROPERTIES TIMEOUT 90 LABELS "unit;packaging")
    add_test(NAME Packaging_WindowsNsisSigning
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_WindowsNsisSigning.py" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Packaging_WindowsNsisSigning PROPERTIES TIMEOUT 30 LABELS "unit;packaging")
    add_test(NAME Packaging_WindowsPackageWrapper
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_WindowsPackageWrapper.py" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Packaging_WindowsPackageWrapper PROPERTIES TIMEOUT 30 LABELS "unit;packaging")
    add_test(NAME Packaging_WindowsQtDetection
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_WindowsQtDetection.py" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Packaging_WindowsQtDetection PROPERTIES TIMEOUT 60 LABELS "unit;packaging")
endif()

if(UNIX AND NOT APPLE)
    add_test(NAME Packaging_LinuxQtSelection
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_LinuxQtSelection.py"
                "${CMAKE_SOURCE_DIR}")
    set_tests_properties(Packaging_LinuxQtSelection PROPERTIES TIMEOUT 60 LABELS "unit;packaging")
    add_test(
        NAME Packaging_AppImageFormat
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_AppImageFormat.sh" "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(Packaging_AppImageFormat PROPERTIES TIMEOUT 30 LABELS "unit;packaging")

    add_test(NAME Packaging_QtQuickSoftwareRendering
        COMMAND ${CMAKE_COMMAND} -E env
            --unset=QT_QUICK_BACKEND --unset=QMLSCENE_DEVICE --unset=QSG_RHI_BACKEND
            QT_QPA_PLATFORM=offscreen
            $<TARGET_FILE:SnapTray> --internal-qt-quick-smoke-check)
    set_tests_properties(Packaging_QtQuickSoftwareRendering PROPERTIES
        TIMEOUT 15 LABELS "integration;packaging")

    add_test(NAME Packaging_LinuxX11Startup
        COMMAND xvfb-run -a ${Python3_EXECUTABLE}
            "${CMAKE_CURRENT_SOURCE_DIR}/Packaging/tst_LinuxX11Startup.py"
            $<TARGET_FILE:SnapTray>)
    set_tests_properties(Packaging_LinuxX11Startup PROPERTIES
        TIMEOUT 60 LABELS "integration;packaging")
endif()

# Enable automoc for tests
set(CMAKE_AUTOMOC ON)

if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    # Independent processes and PulseAudio servers keep the deadlock guard
    # local to each workload. Qt Test discovers all slots and data rows.
    foreach(suite IN ITEMS LinuxMedia LinuxMediaPlayback LinuxMediaCapture)
        add_executable(Encoding_${suite} Encoding/tst_${suite}.cpp)
        target_include_directories(Encoding_${suite} PRIVATE ${CMAKE_SOURCE_DIR}/src)
        target_link_libraries(Encoding_${suite} PRIVATE snaptray_platform Qt6::Test)
        add_test(NAME Encoding_${suite} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/Encoding/run_linux_media_test.py $<TARGET_FILE:Encoding_${suite}>)
        set_tests_properties(Encoding_${suite} PROPERTIES TIMEOUT 60 LABELS "integration;encoding")
    endforeach()
    # Recording sync matrix (#163): synthetic content through the real timing
    # pipeline and encoder, then decoded and checked.
    add_executable(Encoding_SyncMatrix Encoding/tst_SyncMatrix.cpp Encoding/SyncMatrix.cpp)
    target_include_directories(Encoding_SyncMatrix PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/Encoding)
    target_compile_definitions(Encoding_SyncMatrix PRIVATE SNAPTRAY_SYNC_MATRIX_DECODE)
    target_link_libraries(Encoding_SyncMatrix PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Encoding_SyncMatrix COMMAND Encoding_SyncMatrix)
    set_tests_properties(Encoding_SyncMatrix PROPERTIES TIMEOUT 300 LABELS "integration;encoding"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(Encoding_FFmpegEncoder Encoding/tst_FFmpegEncoder.cpp)
    target_link_libraries(Encoding_FFmpegEncoder PRIVATE
        snaptray_platform Qt6::Test)
    add_test(NAME Encoding_FFmpegEncoder COMMAND Encoding_FFmpegEncoder)
    set_tests_properties(Encoding_FFmpegEncoder PROPERTIES TIMEOUT 60 LABELS "integration;encoding")
    add_executable(Encoding_LinuxRecordingPrototype Encoding/tst_LinuxRecordingPrototype.cpp)
    target_link_libraries(Encoding_LinuxRecordingPrototype PRIVATE
        snaptray_ui snaptray_qmlplugin Qt6::Test)
    target_sources(Encoding_LinuxRecordingPrototype PRIVATE
        ${CMAKE_SOURCE_DIR}/resources/resources.qrc
        ${CMAKE_SOURCE_DIR}/src/qml/SettingsBackend.cpp
        ${CMAKE_SOURCE_DIR}/include/qml/SettingsBackend.h)
    add_test(NAME Encoding_LinuxRecordingPrototype
        COMMAND xvfb-run -a -s "-screen 0 1920x1080x24"
            ${CMAKE_COMMAND} -E env --unset=WAYLAND_DISPLAY --unset=WAYLAND_SOCKET
            QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software XDG_SESSION_TYPE=x11 SNAPTRAY_TEST_ISOLATED_X11=1
            $<TARGET_FILE:Encoding_LinuxRecordingPrototype>)
    set_tests_properties(Encoding_LinuxRecordingPrototype PROPERTIES TIMEOUT 60 LABELS "integration;encoding")
endif()

add_executable(Packaging_ImageFormatDecoding Packaging/tst_ImageFormatDecoding.cpp)
target_link_libraries(Packaging_ImageFormatDecoding PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME Packaging_ImageFormatDecoding COMMAND Packaging_ImageFormatDecoding)
set_tests_properties(Packaging_ImageFormatDecoding PROPERTIES TIMEOUT 30 LABELS "integration;packaging")

# ============================================================================
# QML ViewModel Tests
# ============================================================================

add_executable(Qml_PinToolOptionsViewModel Qml/tst_PinToolOptionsViewModel.cpp)
target_link_libraries(Qml_PinToolOptionsViewModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_PinToolOptionsViewModel COMMAND Qml_PinToolOptionsViewModel)
set_tests_properties(Qml_PinToolOptionsViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_CanvasToolbarViewModel Qml/tst_CanvasToolbarViewModel.cpp)
target_link_libraries(Qml_CanvasToolbarViewModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_CanvasToolbarViewModel COMMAND Qml_CanvasToolbarViewModel)
set_tests_properties(Qml_CanvasToolbarViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_PinToolbarViewModel Qml/tst_PinToolbarViewModel.cpp)
target_link_libraries(Qml_PinToolbarViewModel PRIVATE snaptray_ui Qt6::Test)
target_compile_definitions(Qml_PinToolbarViewModel PRIVATE
    SNAPTRAY_TEST_TRANSLATION_DIR="${CMAKE_BINARY_DIR}"
)
add_dependencies(Qml_PinToolbarViewModel SnapTray_lrelease)
add_test(NAME Qml_PinToolbarViewModel COMMAND Qml_PinToolbarViewModel)
set_tests_properties(Qml_PinToolbarViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_PinHoverBarViewModel Qml/tst_PinHoverBarViewModel.cpp)
target_link_libraries(Qml_PinHoverBarViewModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_PinHoverBarViewModel COMMAND Qml_PinHoverBarViewModel)
set_tests_properties(Qml_PinHoverBarViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_RegionToolbarViewModel Qml/tst_RegionToolbarViewModel.cpp)
target_link_libraries(Qml_RegionToolbarViewModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_RegionToolbarViewModel COMMAND Qml_RegionToolbarViewModel)
set_tests_properties(Qml_RegionToolbarViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_RecordingControlBarIndicator Qml/tst_RecordingControlBarIndicator.cpp)
target_link_libraries(Qml_RecordingControlBarIndicator PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_sources(Qml_RecordingControlBarIndicator PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingControlBarIndicator COMMAND Qml_RecordingControlBarIndicator)
set_tests_properties(Qml_RecordingControlBarIndicator PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_CursorTokens Qml/tst_CursorTokens.cpp)
target_link_libraries(Qml_CursorTokens PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_sources(Qml_CursorTokens PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_CursorTokens COMMAND Qml_CursorTokens)
set_tests_properties(Qml_CursorTokens PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_BeautifyPanelBackend Qml/tst_BeautifyPanelBackend.cpp)
target_link_libraries(Qml_BeautifyPanelBackend PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_BeautifyPanelBackend COMMAND Qml_BeautifyPanelBackend)
set_tests_properties(Qml_BeautifyPanelBackend PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_BeautifyPanelQml Qml/tst_BeautifyPanelQml.cpp)
target_link_libraries(Qml_BeautifyPanelQml PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_BeautifyPanelQml PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_BeautifyPanelQml COMMAND Qml_BeautifyPanelQml)
set_tests_properties(Qml_BeautifyPanelQml PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_ToolbarEvidence Qml/tst_ToolbarEvidence.cpp)
target_link_libraries(Qml_ToolbarEvidence PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_ToolbarEvidence PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_ToolbarEvidence COMMAND Qml_ToolbarEvidence)
set_tests_properties(Qml_ToolbarEvidence PROPERTIES TIMEOUT 120 LABELS "unit")

add_executable(Qml_ToolbarOverflow Qml/tst_ToolbarOverflow.cpp)
target_link_libraries(Qml_ToolbarOverflow PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_ToolbarOverflow PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_ToolbarOverflow COMMAND Qml_ToolbarOverflow)
set_tests_properties(Qml_ToolbarOverflow PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_VisualBaseline Qml/tst_VisualBaseline.cpp)
add_dependencies(Qml_VisualBaseline SnapTray_lrelease)
target_link_libraries(Qml_VisualBaseline PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_VisualBaseline PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
target_compile_definitions(Qml_VisualBaseline PRIVATE BASELINE_BUILD="${CMAKE_BINARY_DIR}")
add_test(NAME Qml_VisualBaseline COMMAND Qml_VisualBaseline)
set_tests_properties(Qml_VisualBaseline PROPERTIES TIMEOUT 60 LABELS "unit;integration"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable(Qml_PinHoverBarQml Qml/tst_PinHoverBarQml.cpp)
target_link_libraries(Qml_PinHoverBarQml PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_PinHoverBarQml PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_PinHoverBarQml COMMAND Qml_PinHoverBarQml)
set_tests_properties(Qml_PinHoverBarQml PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_DialogModality Qml/tst_QmlDialogModality.cpp)
target_link_libraries(Qml_DialogModality PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_DialogModality PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_DialogModality COMMAND Qml_DialogModality)
set_tests_properties(Qml_DialogModality PROPERTIES TIMEOUT 60 LABELS "unit;integration" ENVIRONMENT "QT_QUICK_BACKEND=software")

add_executable(Qml_ImageExportDialog Qml/tst_ImageExportDialog.cpp)
target_link_libraries(Qml_ImageExportDialog PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_ImageExportDialog PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_ImageExportDialog COMMAND Qml_ImageExportDialog)
set_tests_properties(Qml_ImageExportDialog PROPERTIES TIMEOUT 60 LABELS "unit;integration" ENVIRONMENT "QT_QUICK_BACKEND=software")

add_executable(Qml_PinLayoutDialog Qml/tst_PinLayoutDialog.cpp)
target_link_libraries(Qml_PinLayoutDialog PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_PinLayoutDialog PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_PinLayoutDialog COMMAND Qml_PinLayoutDialog)
set_tests_properties(Qml_PinLayoutDialog PROPERTIES TIMEOUT 60 LABELS "unit;integration" ENVIRONMENT "QT_QUICK_BACKEND=software")

add_executable(Qml_SettingsCombo Qml/tst_SettingsCombo.cpp)
target_link_libraries(Qml_SettingsCombo PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_SettingsCombo PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_SettingsCombo COMMAND Qml_SettingsCombo)
set_tests_properties(Qml_SettingsCombo PROPERTIES TIMEOUT 60 LABELS "unit;integration" ENVIRONMENT "QT_QUICK_BACKEND=software")

add_executable(Qml_OverlayManagerLifetime Qml/tst_QmlOverlayManagerLifetime.cpp)
target_link_libraries(Qml_OverlayManagerLifetime PRIVATE snaptray_qml Qt6::Quick Qt6::Widgets)
add_test(NAME Qml_OverlayManagerLifetime COMMAND Qml_OverlayManagerLifetime)
set_tests_properties(Qml_OverlayManagerLifetime PROPERTIES TIMEOUT 10 LABELS "integration")

add_executable(Qml_OverlayViewPool Qml/tst_OverlayViewPool.cpp)
target_link_libraries(Qml_OverlayViewPool PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Widgets Qt6::Test)
add_test(NAME Qml_OverlayViewPool COMMAND Qml_OverlayViewPool)
set_tests_properties(Qml_OverlayViewPool PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(Qml_WidthSectionQml Qml/tst_WidthSectionQml.cpp)
target_link_libraries(Qml_WidthSectionQml PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME Qml_WidthSectionQml COMMAND Qml_WidthSectionQml)
set_tests_properties(Qml_WidthSectionQml PROPERTIES
    TIMEOUT 60
    LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    # windeployqt normally deploys only qwindows beside the test binaries.
    # Resolve the explicit offscreen backend from the configured Qt SDK even
    # when that deployed directory contains a qt.conf with a local Prefix.
    set_property(TEST Qml_WidthSectionQml APPEND PROPERTY ENVIRONMENT
        "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
endif()

add_executable(Qml_ToolOptionsAccessibility Qml/tst_ToolOptionsAccessibility.cpp)
target_link_libraries(Qml_ToolOptionsAccessibility PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME Qml_ToolOptionsAccessibility COMMAND Qml_ToolOptionsAccessibility)
set_tests_properties(Qml_ToolOptionsAccessibility PROPERTIES
    TIMEOUT 60
    LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    set_property(TEST Qml_ToolOptionsAccessibility APPEND PROPERTY ENVIRONMENT
        "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
endif()

add_executable(Qml_ColorPaletteSectionQml Qml/tst_ColorPaletteSectionQml.cpp)
target_link_libraries(Qml_ColorPaletteSectionQml PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME Qml_ColorPaletteSectionQml COMMAND Qml_ColorPaletteSectionQml)
set_tests_properties(Qml_ColorPaletteSectionQml PROPERTIES
    TIMEOUT 60
    LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    set_property(TEST Qml_ColorPaletteSectionQml APPEND PROPERTY ENVIRONMENT
        "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
endif()

add_executable(Qml_FloatingSubToolbarTooltip Qml/tst_FloatingSubToolbarTooltip.cpp)
target_link_libraries(Qml_FloatingSubToolbarTooltip PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME Qml_FloatingSubToolbarTooltip COMMAND Qml_FloatingSubToolbarTooltip)
set_tests_properties(Qml_FloatingSubToolbarTooltip PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_SettingsWindowFeatureGating
    Qml/tst_SettingsWindowFeatureGating.cpp
    ${CMAKE_SOURCE_DIR}/src/qml/SettingsBackend.cpp
    ${CMAKE_SOURCE_DIR}/include/qml/SettingsBackend.h
)
target_link_libraries(Qml_SettingsWindowFeatureGating PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_SettingsWindowFeatureGating PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_SettingsWindowFeatureGating COMMAND Qml_SettingsWindowFeatureGating)
set_tests_properties(Qml_SettingsWindowFeatureGating PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_UpdateDialogViewModel Qml/tst_UpdateDialogViewModel.cpp)
target_link_libraries(Qml_UpdateDialogViewModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_UpdateDialogViewModel COMMAND Qml_UpdateDialogViewModel)
set_tests_properties(Qml_UpdateDialogViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_OCRResultViewModel Qml/tst_OCRResultViewModel.cpp ../resources/resources.qrc)
target_link_libraries(Qml_OCRResultViewModel PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Qml_OCRResultViewModel COMMAND Qml_OCRResultViewModel)
add_test(NAME Qml_OCRClipboardFormats COMMAND Qml_OCRResultViewModel -platform offscreen clipboardFormats)
set_tests_properties(Qml_OCRClipboardFormats PROPERTIES TIMEOUT 30 LABELS "unit")
set_tests_properties(Qml_OCRResultViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_PlacementHelpers Qml/tst_PlacementHelpers.cpp)
target_link_libraries(Qml_PlacementHelpers PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME Qml_PlacementHelpers COMMAND Qml_PlacementHelpers)
set_tests_properties(Qml_PlacementHelpers PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_EmojiPickerBackend Qml/tst_EmojiPickerBackend.cpp)
target_link_libraries(Qml_EmojiPickerBackend PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_EmojiPickerBackend COMMAND Qml_EmojiPickerBackend)
set_tests_properties(Qml_EmojiPickerBackend PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_ScreenPickerViewModel Qml/tst_ScreenPickerViewModel.cpp)
target_link_libraries(Qml_ScreenPickerViewModel PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Qml_ScreenPickerViewModel COMMAND Qml_ScreenPickerViewModel)
set_tests_properties(Qml_ScreenPickerViewModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingSession RecordingManager/tst_RecordingSession.cpp)
target_link_libraries(RecordingManager_RecordingSession PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RecordingManager_RecordingSession COMMAND RecordingManager_RecordingSession)
set_tests_properties(RecordingManager_RecordingSession PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_DiskSpaceGuard RecordingManager/tst_DiskSpaceGuard.cpp)
target_link_libraries(RecordingManager_DiskSpaceGuard PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_DiskSpaceGuard COMMAND RecordingManager_DiskSpaceGuard)
set_tests_properties(RecordingManager_DiskSpaceGuard PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingHealth RecordingManager/tst_RecordingHealth.cpp)
target_link_libraries(RecordingManager_RecordingHealth PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_RecordingHealth COMMAND RecordingManager_RecordingHealth)
set_tests_properties(RecordingManager_RecordingHealth PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_SessionClock RecordingManager/tst_SessionClock.cpp)
target_link_libraries(RecordingManager_SessionClock PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_SessionClock COMMAND RecordingManager_SessionClock)
set_tests_properties(RecordingManager_SessionClock PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingSetup RecordingManager/tst_RecordingSetup.cpp)
target_link_libraries(RecordingManager_RecordingSetup PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(RecordingManager_RecordingSetup PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME RecordingManager_RecordingSetup COMMAND RecordingManager_RecordingSetup)
set_tests_properties(RecordingManager_RecordingSetup PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_RecordingPreviewCrop Qml/tst_RecordingPreviewCrop.cpp)
target_link_libraries(Qml_RecordingPreviewCrop PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Qml_RecordingPreviewCrop COMMAND Qml_RecordingPreviewCrop)
set_tests_properties(Qml_RecordingPreviewCrop PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_RecordingPreviewZoom Qml/tst_RecordingPreviewZoom.cpp)
target_link_libraries(Qml_RecordingPreviewZoom PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_RecordingPreviewZoom PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingPreviewZoom COMMAND Qml_RecordingPreviewZoom)
set_tests_properties(Qml_RecordingPreviewZoom PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_RecordingPreviewPointer Qml/tst_RecordingPreviewPointer.cpp)
target_link_libraries(Qml_RecordingPreviewPointer PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_RecordingPreviewPointer PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingPreviewPointer COMMAND Qml_RecordingPreviewPointer)
set_tests_properties(Qml_RecordingPreviewPointer PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_RecordingPreviewMp4Options Qml/tst_RecordingPreviewMp4Options.cpp)
target_link_libraries(Qml_RecordingPreviewMp4Options PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_RecordingPreviewMp4Options PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingPreviewMp4Options COMMAND Qml_RecordingPreviewMp4Options)
set_tests_properties(Qml_RecordingPreviewMp4Options PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_RecordingPreviewDiscard Qml/tst_RecordingPreviewDiscard.cpp)
target_link_libraries(Qml_RecordingPreviewDiscard PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_RecordingPreviewDiscard PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingPreviewDiscard COMMAND Qml_RecordingPreviewDiscard)
set_tests_properties(Qml_RecordingPreviewDiscard PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Qml_RecordingCropOverlay Qml/tst_RecordingCropOverlay.cpp)
target_link_libraries(Qml_RecordingCropOverlay PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_RecordingCropOverlay PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_RecordingCropOverlay COMMAND Qml_RecordingCropOverlay)
# These suites drive many full preview/editor windows. Pin the software scene graph:
# on a GPU desktop session (GNOME X11, NVIDIA) every OpenGL swap of these test
# windows can block for about a second, which pushes both suites past their
# timeouts (#264).
set_tests_properties(Qml_RecordingCropOverlay PROPERTIES TIMEOUT 60 LABELS "unit;integration"
    ENVIRONMENT "QT_QUICK_BACKEND=software")
if(WIN32)
    # The full 84-case overlay suite takes about 75 s on the Windows 10 Debug
    # acceptance machine (#210); keep every case within the CTest time budget.
    set_tests_properties(Qml_RecordingCropOverlay PROPERTIES TIMEOUT 120)
endif()

add_executable(Qml_WindowPolicyGuard Qml/tst_WindowPolicyGuard.cpp)
target_link_libraries(Qml_WindowPolicyGuard PRIVATE Qt6::Core Qt6::Test)
target_compile_definitions(Qml_WindowPolicyGuard PRIVATE
    WINDOW_POLICY_GUARD_SOURCE_ROOT="${CMAKE_SOURCE_DIR}/src")
add_test(NAME Qml_WindowPolicyGuard COMMAND Qml_WindowPolicyGuard)
set_tests_properties(Qml_WindowPolicyGuard PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_QtQuickBackendPolicy Qml/tst_QtQuickBackendPolicy.cpp)
target_link_libraries(Qml_QtQuickBackendPolicy PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Qml_QtQuickBackendPolicy COMMAND Qml_QtQuickBackendPolicy)
set_tests_properties(Qml_QtQuickBackendPolicy PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Platform_Capabilities Platform/tst_PlatformCapabilities.cpp)
if(WIN32)
    add_executable(Platform_WindowCaptureAffinity Platform/tst_WindowCaptureAffinity.cpp)
    target_include_directories(Platform_WindowCaptureAffinity PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(Platform_WindowCaptureAffinity PRIVATE snaptray_platform Qt6::Quick Qt6::Test)
    add_test(NAME Platform_WindowCaptureAffinity COMMAND Platform_WindowCaptureAffinity)
    set_tests_properties(Platform_WindowCaptureAffinity PROPERTIES TIMEOUT 30 LABELS "integration")
endif()
add_executable(Platform_PendingScreenSnapshot Platform/tst_PendingScreenSnapshot.cpp)
target_link_libraries(Platform_PendingScreenSnapshot PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Platform_PendingScreenSnapshot COMMAND Platform_PendingScreenSnapshot)
set_tests_properties(Platform_PendingScreenSnapshot PROPERTIES TIMEOUT 30 LABELS "integration")
add_executable(Platform_ClipboardImageFile Platform/tst_ClipboardImageFile.cpp)
target_link_libraries(Platform_ClipboardImageFile PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Platform_ClipboardImageFile COMMAND Platform_ClipboardImageFile)
set_tests_properties(Platform_ClipboardImageFile PROPERTIES TIMEOUT 45 LABELS "unit;integration")
add_executable(Platform_LinuxClipboardOwner Platform/tst_LinuxClipboardOwner.cpp)
target_link_libraries(Platform_LinuxClipboardOwner PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Platform_LinuxClipboardOwner COMMAND Platform_LinuxClipboardOwner)
set_tests_properties(Platform_LinuxClipboardOwner PROPERTIES TIMEOUT 45 LABELS "unit;integration")
if(UNIX AND NOT APPLE)
    add_executable(Platform_LinuxClipboardProbe Platform/LinuxClipboardProbe.cpp)
    target_link_libraries(Platform_LinuxClipboardProbe PRIVATE snaptray_platform Qt6::Gui)
    target_compile_definitions(Platform_LinuxClipboardOwner PRIVATE
        CLIPBOARD_PROBE_PATH="$<TARGET_FILE:Platform_LinuxClipboardProbe>")
    target_compile_definitions(Platform_ClipboardImageFile PRIVATE
        CLIPBOARD_PROBE_PATH="$<TARGET_FILE:Platform_LinuxClipboardProbe>")
    add_dependencies(Platform_ClipboardImageFile Platform_LinuxClipboardProbe)
    add_dependencies(Platform_LinuxClipboardOwner Platform_LinuxClipboardProbe)
endif()
add_executable(CLI_MacCLIInstaller CLI/tst_MacCLIInstaller.cpp)
target_link_libraries(CLI_MacCLIInstaller PRIVATE snaptray_core Qt6::Test)
add_test(NAME CLI_MacCLIInstaller COMMAND CLI_MacCLIInstaller)
set_tests_properties(CLI_MacCLIInstaller PROPERTIES TIMEOUT 30 LABELS "unit;integration")
add_executable(RecordingManager_FrameRateUpdateState RecordingManager/tst_FrameRateUpdateState.cpp)
target_link_libraries(RecordingManager_FrameRateUpdateState PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_FrameRateUpdateState COMMAND RecordingManager_FrameRateUpdateState)
set_tests_properties(RecordingManager_FrameRateUpdateState PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(RecordingManager_WindowTimeline RecordingManager/tst_WindowTimeline.cpp)
target_link_libraries(RecordingManager_WindowTimeline PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_WindowTimeline COMMAND RecordingManager_WindowTimeline)
set_tests_properties(RecordingManager_WindowTimeline PROPERTIES TIMEOUT 60 LABELS "unit")
add_executable(RecordingManager_WindowFrameMapping RecordingManager/tst_WindowFrameMapping.cpp)
target_link_libraries(RecordingManager_WindowFrameMapping PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_WindowFrameMapping COMMAND RecordingManager_WindowFrameMapping)
set_tests_properties(RecordingManager_WindowFrameMapping PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_WindowTimelineRecorder RecordingManager/tst_WindowTimelineRecorder.cpp)
target_link_libraries(RecordingManager_WindowTimelineRecorder PRIVATE snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_WindowTimelineRecorder COMMAND RecordingManager_WindowTimelineRecorder)
set_tests_properties(RecordingManager_WindowTimelineRecorder PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_CursorTimeline RecordingManager/tst_CursorTimeline.cpp)
target_link_libraries(RecordingManager_CursorTimeline PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_CursorTimeline COMMAND RecordingManager_CursorTimeline)
set_tests_properties(RecordingManager_CursorTimeline PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RedactionTrack RecordingManager/tst_RedactionTrack.cpp)
target_link_libraries(RecordingManager_RedactionTrack PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_RedactionTrack COMMAND RecordingManager_RedactionTrack)
set_tests_properties(RecordingManager_RedactionTrack PROPERTIES TIMEOUT 60 LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_ZoomTrack RecordingManager/tst_ZoomTrack.cpp)
target_link_libraries(RecordingManager_ZoomTrack PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_ZoomTrack COMMAND RecordingManager_ZoomTrack)
set_tests_properties(RecordingManager_ZoomTrack PROPERTIES TIMEOUT 60 LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_CursorEffects RecordingManager/tst_CursorEffects.cpp)
target_link_libraries(RecordingManager_CursorEffects PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_CursorEffects COMMAND RecordingManager_CursorEffects)
set_tests_properties(RecordingManager_CursorEffects PROPERTIES TIMEOUT 60 LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_Mp4ExportOptions RecordingManager/tst_Mp4ExportOptions.cpp)
target_link_libraries(RecordingManager_Mp4ExportOptions PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_Mp4ExportOptions COMMAND RecordingManager_Mp4ExportOptions)
set_tests_properties(RecordingManager_Mp4ExportOptions PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingAppearance RecordingManager/tst_RecordingAppearance.cpp)
target_link_libraries(RecordingManager_RecordingAppearance PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_RecordingAppearance COMMAND RecordingManager_RecordingAppearance)
set_tests_properties(RecordingManager_RecordingAppearance PROPERTIES TIMEOUT 120 LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_TimelineEdit RecordingManager/tst_TimelineEdit.cpp)
target_link_libraries(RecordingManager_TimelineEdit PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_TimelineEdit COMMAND RecordingManager_TimelineEdit)
set_tests_properties(RecordingManager_TimelineEdit PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_KeyTimeline RecordingManager/tst_KeyTimeline.cpp)
target_link_libraries(RecordingManager_KeyTimeline PRIVATE snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_KeyTimeline COMMAND RecordingManager_KeyTimeline)
set_tests_properties(RecordingManager_KeyTimeline PROPERTIES TIMEOUT 60 LABELS "unit"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_ShapeTrack RecordingManager/tst_ShapeTrack.cpp)
target_link_libraries(RecordingManager_ShapeTrack PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_ShapeTrack COMMAND RecordingManager_ShapeTrack)
set_tests_properties(RecordingManager_ShapeTrack PROPERTIES TIMEOUT 60 LABELS "unit" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(RecordingManager_OverlayTrack RecordingManager/tst_OverlayTrack.cpp)
target_link_libraries(RecordingManager_OverlayTrack PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_OverlayTrack COMMAND RecordingManager_OverlayTrack)
set_tests_properties(RecordingManager_OverlayTrack PROPERTIES TIMEOUT 60 LABELS "unit")
if(UNIX AND NOT APPLE)
    set_tests_properties(RecordingManager_OverlayTrack PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
# Windows/macOS use their native platform font databases. In particular, the
# Windows offscreen plugin looks for fonts in the SDK, where Qt no longer
# ships fonts. This image-only test creates no windows.

add_executable(RecordingManager_AudioTracks RecordingManager/tst_AudioTracks.cpp)
target_link_libraries(RecordingManager_AudioTracks PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_AudioTracks COMMAND RecordingManager_AudioTracks)
set_tests_properties(RecordingManager_AudioTracks PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingArea RecordingManager/tst_RecordingArea.cpp)
target_link_libraries(RecordingManager_RecordingArea PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_RecordingArea COMMAND RecordingManager_RecordingArea)
set_tests_properties(RecordingManager_RecordingArea PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingProject RecordingManager/tst_RecordingProject.cpp)
target_link_libraries(RecordingManager_RecordingProject PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_RecordingProject COMMAND RecordingManager_RecordingProject)
set_tests_properties(RecordingManager_RecordingProject PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_WindowsCursorSupport RecordingManager/tst_WindowsCursorSupport.cpp)
target_link_libraries(RecordingManager_WindowsCursorSupport PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_WindowsCursorSupport COMMAND RecordingManager_WindowsCursorSupport)
set_tests_properties(RecordingManager_WindowsCursorSupport PROPERTIES TIMEOUT 60 LABELS "unit")

if(WIN32)
    add_executable(RecordingManager_WindowsCursorProbe RecordingManager/tst_CursorProbe_win.cpp)
    target_link_libraries(RecordingManager_WindowsCursorProbe PRIVATE snaptray_platform Qt6::Gui Qt6::Test)
    add_test(NAME RecordingManager_WindowsCursorProbe COMMAND RecordingManager_WindowsCursorProbe)
    set_tests_properties(RecordingManager_WindowsCursorProbe PROPERTIES TIMEOUT 60 LABELS "integration")
endif()

add_executable(RecordingManager_CursorTimelineRecorder RecordingManager/tst_CursorTimelineRecorder.cpp)
target_include_directories(RecordingManager_CursorTimelineRecorder PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(RecordingManager_CursorTimelineRecorder PRIVATE snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_CursorTimelineRecorder COMMAND RecordingManager_CursorTimelineRecorder)
set_tests_properties(RecordingManager_CursorTimelineRecorder PROPERTIES TIMEOUT 60 LABELS "unit")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND X11_XTest_FOUND AND X11_Xfixes_FOUND AND X11_Xi_FOUND)
    # The real X11 probe, driven through XTest on its own Xvfb display.
    target_sources(RecordingManager_CursorTimelineRecorder PRIVATE RecordingManager/x11_pointer_helper.cpp)
    target_link_libraries(RecordingManager_CursorTimelineRecorder PRIVATE X11::X11 X11::Xtst)
    target_compile_definitions(RecordingManager_CursorTimelineRecorder PRIVATE SNAPTRAY_TEST_HAS_XTEST)
    add_test(NAME RecordingManager_X11CursorProbe
        COMMAND xvfb-run -a -s "-screen 0 800x600x24"
            ${CMAKE_COMMAND} -E env --unset=WAYLAND_DISPLAY --unset=WAYLAND_SOCKET
            QT_QPA_PLATFORM=xcb XDG_SESSION_TYPE=x11 SNAPTRAY_TEST_ISOLATED_X11=1
            $<TARGET_FILE:RecordingManager_CursorTimelineRecorder> x11ProbeOnIsolatedDisplay x11RecorderKeepsQueuedClicks x11QueuedClickKeepsItsDuration x11ClicksDuringAnotherPointerGrab occludedWindowDoesNotExcludeExternalClicks)
    set_tests_properties(RecordingManager_X11CursorProbe PROPERTIES TIMEOUT 60 LABELS "integration")
    # The real X11 key probe (#187): typed text follows the keyboard state.
    add_executable(RecordingManager_X11KeyProbe RecordingManager/tst_X11KeyProbe.cpp)
    target_link_libraries(RecordingManager_X11KeyProbe PRIVATE snaptray_platform X11::X11 X11::Xtst Qt6::Test)
    add_test(NAME RecordingManager_X11KeyProbe
        COMMAND xvfb-run -a -s "-screen 0 800x600x24"
            ${CMAKE_COMMAND} -E env --unset=WAYLAND_DISPLAY --unset=WAYLAND_SOCKET
            QT_QPA_PLATFORM=xcb XDG_SESSION_TYPE=x11 SNAPTRAY_TEST_ISOLATED_X11=1
            $<TARGET_FILE:RecordingManager_X11KeyProbe>)
    set_tests_properties(RecordingManager_X11KeyProbe PROPERTIES TIMEOUT 60 LABELS "integration")
endif()

add_executable(RecordingManager_WindowTimelineSidecar RecordingManager/tst_WindowTimelineSidecar.cpp)
target_link_libraries(RecordingManager_WindowTimelineSidecar PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_WindowTimelineSidecar COMMAND RecordingManager_WindowTimelineSidecar)
set_tests_properties(RecordingManager_WindowTimelineSidecar PROPERTIES TIMEOUT 60 LABELS "unit")
target_link_libraries(Platform_Capabilities PRIVATE snaptray_core Qt6::Test)
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_compile_definitions(Platform_Capabilities PRIVATE SNAPTRAY_ENABLE_LINUX_RECORDING)
endif()
add_test(NAME Platform_Capabilities COMMAND Platform_Capabilities)
set_tests_properties(Platform_Capabilities PROPERTIES TIMEOUT 60 LABELS "unit")

# Scroll capture core (#265)
add_executable(ScrollCapture_MacScrollPosition ScrollCapture/tst_MacScrollPosition.cpp)
target_include_directories(ScrollCapture_MacScrollPosition PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ScrollCapture_MacScrollPosition PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_MacScrollPosition COMMAND ScrollCapture_MacScrollPosition)
set_tests_properties(ScrollCapture_MacScrollPosition PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_WinScrollGeometry ScrollCapture/tst_WinScrollGeometry.cpp)
target_include_directories(ScrollCapture_WinScrollGeometry PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ScrollCapture_WinScrollGeometry PRIVATE Qt6::Test)
add_test(NAME ScrollCapture_WinScrollGeometry COMMAND ScrollCapture_WinScrollGeometry)
set_tests_properties(ScrollCapture_WinScrollGeometry PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_ManualReplay
    ScrollCapture/tst_ManualReplay.cpp
    ${CMAKE_SOURCE_DIR}/src/scrollcapture/debug/ManualScrollReplay.cpp)
target_include_directories(ScrollCapture_ManualReplay PRIVATE ${CMAKE_SOURCE_DIR}/src/scrollcapture/debug)
target_link_libraries(ScrollCapture_ManualReplay PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_ManualReplay COMMAND ScrollCapture_ManualReplay)
set_tests_properties(ScrollCapture_ManualReplay PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_RowHashShiftEstimator ScrollCapture/tst_RowHashShiftEstimator.cpp)
target_link_libraries(ScrollCapture_RowHashShiftEstimator PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_RowHashShiftEstimator COMMAND ScrollCapture_RowHashShiftEstimator)
set_tests_properties(ScrollCapture_RowHashShiftEstimator PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_ScrollContentAssembler ScrollCapture/tst_ScrollContentAssembler.cpp)
target_link_libraries(ScrollCapture_ScrollContentAssembler PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_ScrollContentAssembler COMMAND ScrollCapture_ScrollContentAssembler)
set_tests_properties(ScrollCapture_ScrollContentAssembler PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_AnimatedSpots ScrollCapture/tst_AnimatedSpots.cpp)
target_link_libraries(ScrollCapture_AnimatedSpots PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_AnimatedSpots COMMAND ScrollCapture_AnimatedSpots)
set_tests_properties(ScrollCapture_AnimatedSpots PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_ScrollCaptureSession ScrollCapture/tst_ScrollCaptureSession.cpp)
target_link_libraries(ScrollCapture_ScrollCaptureSession PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_ScrollCaptureSession COMMAND ScrollCapture_ScrollCaptureSession)
set_tests_properties(ScrollCapture_ScrollCaptureSession PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_FrameSettleDetector ScrollCapture/tst_FrameSettleDetector.cpp)
target_link_libraries(ScrollCapture_FrameSettleDetector PRIVATE snaptray_core Qt6::Test)
add_test(NAME ScrollCapture_FrameSettleDetector COMMAND ScrollCapture_FrameSettleDetector)
set_tests_properties(ScrollCapture_FrameSettleDetector PROPERTIES TIMEOUT 30 LABELS "unit")
add_executable(ScrollCapture_Review ScrollCapture/tst_Review.cpp)
target_link_libraries(ScrollCapture_Review PRIVATE scroll_review_ui Qt6::Test Qt6::QuickTest)
add_test(NAME ScrollCapture_Review COMMAND ScrollCapture_Review)
set_tests_properties(ScrollCapture_Review PROPERTIES TIMEOUT 60 LABELS "unit;integration"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable(ScrollCapture_ProbeContentExport ScrollCapture/tst_ProbeContentExport.cpp
    ${CMAKE_SOURCE_DIR}/tools/scroll-probe/ContentExport.cpp)
target_include_directories(ScrollCapture_ProbeContentExport PRIVATE ${CMAKE_SOURCE_DIR}/tools/scroll-probe)
target_link_libraries(ScrollCapture_ProbeContentExport PRIVATE snaptray_core Qt6::Test)
add_dependencies(ScrollCapture_ProbeContentExport SnapTrayScrollProbe)
target_compile_definitions(ScrollCapture_ProbeContentExport PRIVATE
    SCROLL_PROBE_EXECUTABLE="$<TARGET_FILE:SnapTrayScrollProbe>")
add_test(NAME ScrollCapture_ProbeContentExport COMMAND ScrollCapture_ProbeContentExport)
set_tests_properties(ScrollCapture_ProbeContentExport PROPERTIES TIMEOUT 30 LABELS "unit")


if(UNIX AND NOT APPLE)
    add_executable(Platform_LinuxDesktopEnvironment Platform/tst_LinuxDesktopEnvironment.cpp)
    target_link_libraries(Platform_LinuxDesktopEnvironment PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Platform_LinuxDesktopEnvironment COMMAND Platform_LinuxDesktopEnvironment)
    set_tests_properties(Platform_LinuxDesktopEnvironment PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

add_executable(Platform_PreviousAppFocus Platform/tst_PreviousAppFocus.cpp)
target_link_libraries(Platform_PreviousAppFocus PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Platform_PreviousAppFocus COMMAND Platform_PreviousAppFocus)
set_tests_properties(Platform_PreviousAppFocus PROPERTIES TIMEOUT 30 LABELS "unit")

if(APPLE)
    add_executable(Platform_MacTrayActivationGuard Platform/tst_MacTrayActivationGuard.mm)
    target_link_libraries(Platform_MacTrayActivationGuard PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Platform_MacTrayActivationGuard COMMAND Platform_MacTrayActivationGuard)
    set_tests_properties(Platform_MacTrayActivationGuard PROPERTIES TIMEOUT 30 LABELS "unit;integration")

    add_executable(Platform_MacTrayAccessibility Platform/tst_MacTrayAccessibility.mm)
    target_link_libraries(Platform_MacTrayAccessibility PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Platform_MacTrayAccessibility COMMAND Platform_MacTrayAccessibility)
    set_tests_properties(Platform_MacTrayAccessibility PROPERTIES TIMEOUT 30 LABELS "unit;integration")

    add_executable(Platform_MacDockPresence Platform/tst_MacDockPresence.mm)
    target_link_libraries(Platform_MacDockPresence PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Platform_MacDockPresence COMMAND Platform_MacDockPresence)
    set_tests_properties(Platform_MacDockPresence PROPERTIES TIMEOUT 30 LABELS "unit;integration")

    add_executable(Platform_GuiClipboardOrdering Platform/tst_GuiClipboardOrdering.mm)
    target_link_libraries(Platform_GuiClipboardOrdering PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Platform_GuiClipboardOrdering COMMAND Platform_GuiClipboardOrdering)
    set_tests_properties(Platform_GuiClipboardOrdering PROPERTIES TIMEOUT 30 LABELS "unit;integration")
endif()

add_executable(Qml_QmlBadge Qml/tst_QmlBadge.cpp)
target_link_libraries(Qml_QmlBadge PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Qml_QmlBadge COMMAND Qml_QmlBadge)
set_tests_properties(Qml_QmlBadge PROPERTIES TIMEOUT 60 LABELS "unit")

if(APPLE)
    add_executable(Qml_FloatingOverlayCaptureExclusion Qml/tst_FloatingOverlayCaptureExclusion.mm)
    target_link_libraries(Qml_FloatingOverlayCaptureExclusion PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
    add_test(NAME Qml_FloatingOverlayCaptureExclusion COMMAND Qml_FloatingOverlayCaptureExclusion)
    set_tests_properties(Qml_FloatingOverlayCaptureExclusion PROPERTIES TIMEOUT 60 LABELS "unit;integration")
endif()

# The sync matrix reports an explicit skip where decoded-media analysis is unavailable.
if(APPLE OR WIN32)
    add_executable(Encoding_SyncMatrix Encoding/tst_SyncMatrix.cpp)
    target_link_libraries(Encoding_SyncMatrix PRIVATE Qt6::Test)
    add_test(NAME Encoding_SyncMatrix COMMAND Encoding_SyncMatrix)
    set_tests_properties(Encoding_SyncMatrix PROPERTIES TIMEOUT 60 LABELS "integration;encoding")
endif()

# Recording preview export (native encoder + transcoder): every recording platform.
if(APPLE OR WIN32 OR SNAPTRAY_ENABLE_LINUX_RECORDING)
    add_executable(Qml_RecordingFilmstrip Qml/tst_RecordingFilmstrip.cpp)
    target_link_libraries(Qml_RecordingFilmstrip PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
    add_test(NAME Qml_RecordingFilmstrip COMMAND Qml_RecordingFilmstrip)
    set_tests_properties(Qml_RecordingFilmstrip PROPERTIES TIMEOUT 60 LABELS "integration")

    add_executable(Qml_RecordingProjectThumbnail Qml/tst_RecordingProjectThumbnail.cpp)
    target_link_libraries(Qml_RecordingProjectThumbnail PRIVATE snaptray_ui Qt6::Test)
    add_test(NAME Qml_RecordingProjectThumbnail COMMAND Qml_RecordingProjectThumbnail)
    set_tests_properties(Qml_RecordingProjectThumbnail PROPERTIES TIMEOUT 60 LABELS "unit")

    add_executable(Qml_RecordingProjectSave Qml/tst_RecordingProjectSave.cpp)
    target_link_libraries(Qml_RecordingProjectSave PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
    add_test(NAME Qml_RecordingProjectSave COMMAND Qml_RecordingProjectSave)
    set_tests_properties(Qml_RecordingProjectSave PROPERTIES TIMEOUT 60 LABELS "integration")

    add_executable(Qml_RecordingPreviewExport Qml/tst_RecordingPreviewExport.cpp)
    target_link_libraries(Qml_RecordingPreviewExport PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
    if(SNAPTRAY_ENABLE_LINUX_RECORDING)
        # The legacy speed-preview case opens a real audio output. Use the
        # existing private server so headless CI exercises it without hardware.
        add_test(NAME Qml_RecordingPreviewExport COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/Encoding/run_linux_media_test.py $<TARGET_FILE:Qml_RecordingPreviewExport>)
    else()
        add_test(NAME Qml_RecordingPreviewExport COMMAND Qml_RecordingPreviewExport)
    endif()
    set_tests_properties(Qml_RecordingPreviewExport PROPERTIES TIMEOUT 120 LABELS "integration")
    add_executable(Qml_RecordingPreviewAppearance Qml/tst_RecordingPreviewAppearance.cpp)
    target_link_libraries(Qml_RecordingPreviewAppearance PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
    target_sources(Qml_RecordingPreviewAppearance PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
    add_test(NAME Qml_RecordingPreviewAppearance COMMAND Qml_RecordingPreviewAppearance)
    set_tests_properties(Qml_RecordingPreviewAppearance PROPERTIES TIMEOUT 60 LABELS "integration")
    add_executable(Qml_RecordingEditor Qml/tst_RecordingEditor.cpp)
    target_link_libraries(Qml_RecordingEditor PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
    target_sources(Qml_RecordingEditor PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
    add_test(NAME Qml_RecordingEditor COMMAND Qml_RecordingEditor)
    # Software scene graph for the same reason as Qml_RecordingCropOverlay (#264).
    set_tests_properties(Qml_RecordingEditor PROPERTIES TIMEOUT 120 LABELS "integration"
        ENVIRONMENT "QT_QUICK_BACKEND=software")
    add_executable(Qml_RecordingPreviewTimeline Qml/tst_RecordingPreviewTimeline.cpp)
    target_link_libraries(Qml_RecordingPreviewTimeline PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
    target_sources(Qml_RecordingPreviewTimeline PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
    add_test(NAME Qml_RecordingPreviewTimeline COMMAND Qml_RecordingPreviewTimeline)
    set_tests_properties(Qml_RecordingPreviewTimeline PROPERTIES TIMEOUT 60 LABELS "integration")
    add_executable(Qml_RecordingPreviewMasks Qml/tst_RecordingPreviewMasks.cpp)
    target_link_libraries(Qml_RecordingPreviewMasks PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
    target_sources(Qml_RecordingPreviewMasks PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
    add_test(NAME Qml_RecordingPreviewMasks COMMAND Qml_RecordingPreviewMasks)
    set_tests_properties(Qml_RecordingPreviewMasks PROPERTIES TIMEOUT 120 LABELS "integration"
        ENVIRONMENT "QT_QUICK_BACKEND=software")
endif()

add_executable(Utils_ScreenCaptureRegionUtils Utils/tst_ScreenCaptureRegionUtils.cpp)
target_link_libraries(Utils_ScreenCaptureRegionUtils PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_ScreenCaptureRegionUtils COMMAND Utils_ScreenCaptureRegionUtils)
set_tests_properties(Utils_ScreenCaptureRegionUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_VideoCropGeometry Utils/tst_VideoCropGeometry.cpp)
target_link_libraries(Utils_VideoCropGeometry PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_VideoCropGeometry COMMAND Utils_VideoCropGeometry)
set_tests_properties(Utils_VideoCropGeometry PROPERTIES TIMEOUT 60 LABELS "unit")

set(APP_MainApplicationTrayMenu_SOURCES ${APP_SOURCES})
list(FILTER APP_MainApplicationTrayMenu_SOURCES EXCLUDE REGEX "^src/main\\.cpp$")
list(TRANSFORM APP_MainApplicationTrayMenu_SOURCES PREPEND "${CMAKE_SOURCE_DIR}/")

set(APP_MainApplicationTrayMenu_HEADERS ${APP_HEADERS})
list(TRANSFORM APP_MainApplicationTrayMenu_HEADERS PREPEND "${CMAKE_SOURCE_DIR}/")

add_executable(App_MainApplicationTrayMenu
    App/tst_MainApplicationTrayMenu.cpp
    ${CMAKE_SOURCE_DIR}/resources/resources.qrc
    ${APP_MainApplicationTrayMenu_SOURCES}
    ${APP_MainApplicationTrayMenu_HEADERS}
)
set_target_properties(App_MainApplicationTrayMenu PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
target_compile_definitions(App_MainApplicationTrayMenu PRIVATE
    $<$<BOOL:${SNAPTRAY_ENABLE_LINUX_RECORDING}>:SNAPTRAY_ENABLE_LINUX_RECORDING>
    SNAPTRAY_TEST_TRANSLATION_DIR="${CMAKE_BINARY_DIR}"
)
target_include_directories(App_MainApplicationTrayMenu PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_BINARY_DIR}
)
target_link_libraries(App_MainApplicationTrayMenu PRIVATE
    snaptray_ui
    snaptray_cli
    snaptray_platform
    snaptray_algorithms
    snaptray_core
    snaptray_qmlplugin
    Qt6::Network
    Qt6::Test
)
if(APPLE OR WIN32)
    target_link_libraries(App_MainApplicationTrayMenu PRIVATE $<$<CONFIG:Debug>:snaptray_scroll_controller>)
endif()
if(APPLE)
    target_sources(App_MainApplicationTrayMenu PRIVATE App/FinderClipboard_mac.mm)
    set_source_files_properties(App/FinderClipboard_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(App_MainApplicationTrayMenu PRIVATE "-framework AppKit" "-framework ImageIO"
        "-framework UniformTypeIdentifiers")
endif()
if((APPLE OR WIN32) AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_test(NAME App_ScrollCaptureClipboard
        COMMAND App_MainApplicationTrayMenu -platform offscreen scrollCaptureClipboard)
    set_tests_properties(App_ScrollCaptureClipboard PROPERTIES TIMEOUT 30 LABELS "unit")
endif()
add_dependencies(App_MainApplicationTrayMenu SnapTray_lrelease)
add_test(NAME App_MainApplicationTrayMenu COMMAND App_MainApplicationTrayMenu)
set_tests_properties(App_MainApplicationTrayMenu PROPERTIES TIMEOUT 90 LABELS "unit")
if(APPLE)
    # On its own: earlier cases can leave the test app in front.
    add_test(NAME App_RecordingSetupFocus COMMAND App_MainApplicationTrayMenu recordingSetupReturnsFocus)
    set_tests_properties(App_RecordingSetupFocus PROPERTIES TIMEOUT 60 LABELS "integration")
    add_test(NAME App_LibraryFocus COMMAND App_MainApplicationTrayMenu libraryCloseReturnsFocus)
    set_tests_properties(App_LibraryFocus PROPERTIES TIMEOUT 60 LABELS "integration")
endif()
if((APPLE OR WIN32) AND (CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_CONFIGURATION_TYPES))
    # Frame-fed controller tests include real settling and retry intervals.
    set_tests_properties(App_MainApplicationTrayMenu PROPERTIES TIMEOUT 180)
endif()
if(WIN32)
    add_test(NAME App_ClipboardPinSecondaryScreen
        COMMAND App_MainApplicationTrayMenu -platform offscreen:configfile=App/secondary-screen-layout.json
            pasteClipboardFile:secondary-screen-pixels pasteClipboardFile:secondary-screen-file
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(App_ClipboardPinSecondaryScreen PROPERTIES TIMEOUT 30 LABELS "unit")
endif()

add_executable(App_FullScreenCapture
    App/tst_FullScreenCapture.cpp
    ${CMAKE_SOURCE_DIR}/src/CaptureManager.cpp
    ${CMAKE_SOURCE_DIR}/include/CaptureManager.h
)
target_include_directories(App_FullScreenCapture PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_BINARY_DIR}
)
target_link_libraries(App_FullScreenCapture PRIVATE
    snaptray_ui
    snaptray_platform
    snaptray_algorithms
    snaptray_core
    snaptray_qmlplugin
    Qt6::Test
)
add_test(NAME App_FullScreenCapture COMMAND App_FullScreenCapture)
if(WIN32)
    add_test(NAME App_PostCaptureCardWindows
        COMMAND App_FullScreenCapture -platform windows
            nativeCardDragTracksCursor nativeCardDropUsesButtonUpMessage)
    set_tests_properties(App_PostCaptureCardWindows PROPERTIES LABELS "integration" RUN_SERIAL TRUE TIMEOUT 30)
endif()
if(UNIX AND NOT APPLE)
    find_program(XVFB_RUN xvfb-run)
    if(XVFB_RUN)
        add_test(NAME App_PostCaptureCardX11 COMMAND "${XVFB_RUN}" -a
            $<TARGET_FILE:App_FullScreenCapture> -platform xcb nativeCardFocusEscapeAndCaptureExclusion)
        set_tests_properties(App_PostCaptureCardX11 PROPERTIES LABELS "unit" TIMEOUT 30)
    endif()
endif()
set_tests_properties(App_FullScreenCapture PROPERTIES TIMEOUT 60 LABELS "unit")
if(TARGET Qt6::QOffscreenIntegrationPlugin)
    set_property(TEST App_FullScreenCapture APPEND PROPERTY ENVIRONMENT
        "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>")
endif()

add_executable(App_DelayedCapture
    App/tst_DelayedCapture.cpp
    ${CMAKE_SOURCE_DIR}/resources/resources.qrc
    ${CMAKE_SOURCE_DIR}/src/CaptureManager.cpp
    ${CMAKE_SOURCE_DIR}/include/CaptureManager.h
)
target_include_directories(App_DelayedCapture PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
    ${CMAKE_BINARY_DIR}
)
target_link_libraries(App_DelayedCapture PRIVATE
    snaptray_ui
    snaptray_platform
    snaptray_algorithms
    snaptray_core
    snaptray_qmlplugin
    Qt6::Test
)
add_test(NAME App_DelayedCapture COMMAND App_DelayedCapture)
set_tests_properties(App_DelayedCapture PROPERTIES TIMEOUT 60 LABELS "unit")
add_test(NAME App_HotkeyReturnToCapture
    COMMAND App_DelayedCapture -platform offscreen:configfile=two-screens.json
        hotkeyReportsReturnToCapture
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
set_tests_properties(App_HotkeyReturnToCapture PROPERTIES TIMEOUT 60 LABELS "integration"
    FAIL_REGULAR_EXPRESSION "Requires two virtual screens")

if(WIN32)
    add_executable(Qml_QtQuickBackendWin Qml/tst_QtQuickBackendWin.cpp)
    target_link_libraries(Qml_QtQuickBackendWin PRIVATE snaptray_platform Qt6::Qml Qt6::Quick Qt6::Test)
    add_test(NAME Qml_QtQuickBackendWin COMMAND Qml_QtQuickBackendWin)
    set_tests_properties(Qml_QtQuickBackendWin PROPERTIES TIMEOUT 60 LABELS "unit;integration")

    add_executable(Qml_WindowPolicyWin Qml/tst_WindowPolicyWin.cpp)
    target_link_libraries(Qml_WindowPolicyWin PRIVATE snaptray_ui snaptray_qml Qt6::Test)
    add_test(NAME Qml_WindowPolicyWin COMMAND Qml_WindowPolicyWin)
    set_tests_properties(Qml_WindowPolicyWin PROPERTIES TIMEOUT 60 LABELS "unit;integration")
endif()

# ============================================================================
# PinWindow Tests (link snaptray_ui which includes snaptray_platform)
# ============================================================================

add_executable(PinWindow_Transform PinWindow/tst_Transform.cpp)
target_link_libraries(PinWindow_Transform PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME PinWindow_Transform COMMAND PinWindow_Transform)
set_tests_properties(PinWindow_Transform PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_PinHoverBar PinWindow/tst_PinHoverBar.cpp)
target_link_libraries(PinWindow_PinHoverBar PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(PinWindow_PinHoverBar PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME PinWindow_PinHoverBar COMMAND PinWindow_PinHoverBar)
set_tests_properties(PinWindow_PinHoverBar PROPERTIES TIMEOUT 60 LABELS "unit;integration")
if(APPLE)
    add_executable(Platform_PassiveWindowFocus Platform/tst_PassiveWindowFocus.mm)
    target_link_libraries(Platform_PassiveWindowFocus PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test "-framework AppKit")
    target_sources(Platform_PassiveWindowFocus PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
    add_test(NAME Platform_PassiveWindowFocus COMMAND Platform_PassiveWindowFocus)
    set_tests_properties(Platform_PassiveWindowFocus PROPERTIES TIMEOUT 60 LABELS "unit;integration")
endif()

add_executable(PinWindow_PinHoverIntegration PinWindow/tst_PinHoverIntegration.cpp)
target_link_libraries(PinWindow_PinHoverIntegration PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(PinWindow_PinHoverIntegration PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(PinWindow_PinHoverIntegration PRIVATE X11::X11)
endif()
add_test(NAME PinWindow_PinHoverIntegration COMMAND PinWindow_PinHoverIntegration)
set_tests_properties(PinWindow_PinHoverIntegration PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_ContextMenuLayout PinWindow/tst_ContextMenuLayout.cpp)
target_link_libraries(PinWindow_ContextMenuLayout PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME PinWindow_ContextMenuLayout COMMAND PinWindow_ContextMenuLayout)
set_tests_properties(PinWindow_ContextMenuLayout PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_Evidence PinWindow/tst_PinWindowEvidence.cpp)
target_link_libraries(PinWindow_Evidence PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(PinWindow_Evidence PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME PinWindow_Evidence COMMAND PinWindow_Evidence)
set_tests_properties(PinWindow_Evidence PROPERTIES TIMEOUT 120 LABELS "unit")

add_executable(PinWindow_WatermarkRenderer PinWindow/tst_WatermarkRenderer.cpp)
target_link_libraries(PinWindow_WatermarkRenderer PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_WatermarkRenderer COMMAND PinWindow_WatermarkRenderer)
set_tests_properties(PinWindow_WatermarkRenderer PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_Resize PinWindow/tst_Resize.cpp)
target_link_libraries(PinWindow_Resize PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_Resize COMMAND PinWindow_Resize)
set_tests_properties(PinWindow_Resize PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_PinWindowPlacement PinWindow/tst_PinWindowPlacement.cpp)
target_link_libraries(PinWindow_PinWindowPlacement PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_PinWindowPlacement COMMAND PinWindow_PinWindowPlacement)
set_tests_properties(PinWindow_PinWindowPlacement PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_PinLayoutGeometry PinWindow/tst_PinLayoutGeometry.cpp)
target_link_libraries(PinWindow_PinLayoutGeometry PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_PinLayoutGeometry COMMAND PinWindow_PinLayoutGeometry)
set_tests_properties(PinWindow_PinLayoutGeometry PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_RegionLayoutManager PinWindow/tst_RegionLayoutManager.cpp)
target_link_libraries(PinWindow_RegionLayoutManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_RegionLayoutManager COMMAND PinWindow_RegionLayoutManager)
set_tests_properties(PinWindow_RegionLayoutManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_HistoryStore PinWindow/tst_HistoryStore.cpp)
target_link_libraries(PinWindow_HistoryStore PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_HistoryStore COMMAND PinWindow_HistoryStore)
set_tests_properties(PinWindow_HistoryStore PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_HistoryModel PinWindow/tst_HistoryModel.cpp)
target_link_libraries(PinWindow_HistoryModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_HistoryModel COMMAND PinWindow_HistoryModel)
set_tests_properties(PinWindow_HistoryModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_LibraryModel Qml/tst_LibraryModel.cpp)
target_link_libraries(Qml_LibraryModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Qml_LibraryModel COMMAND Qml_LibraryModel)
set_tests_properties(Qml_LibraryModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Qml_LibraryWindow Qml/tst_LibraryWindow.cpp)
target_link_libraries(Qml_LibraryWindow PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_LibraryWindow PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_LibraryWindow COMMAND Qml_LibraryWindow)
set_tests_properties(Qml_LibraryWindow PROPERTIES TIMEOUT 120 LABELS "unit;integration")

add_executable(Qml_LibraryEvidence Qml/tst_LibraryEvidence.cpp)
target_link_libraries(Qml_LibraryEvidence PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Quick Qt6::Test)
target_sources(Qml_LibraryEvidence PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_LibraryEvidence COMMAND Qml_LibraryEvidence)
set_tests_properties(Qml_LibraryEvidence PROPERTIES TIMEOUT 120 LABELS "unit")

add_executable(Qml_SettingsEvidence
    Qml/tst_SettingsEvidence.cpp
    ${CMAKE_SOURCE_DIR}/src/qml/SettingsBackend.cpp
    ${CMAKE_SOURCE_DIR}/include/qml/SettingsBackend.h
)
target_link_libraries(Qml_SettingsEvidence PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Qml Qt6::Quick Qt6::Test)
target_sources(Qml_SettingsEvidence PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME Qml_SettingsEvidence COMMAND Qml_SettingsEvidence)
set_tests_properties(Qml_SettingsEvidence PROPERTIES TIMEOUT 120 LABELS "unit")

add_executable(PinWindow_HistoryRecorder PinWindow/tst_HistoryRecorder.cpp)
target_link_libraries(PinWindow_HistoryRecorder PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_HistoryRecorder COMMAND PinWindow_HistoryRecorder)
set_tests_properties(PinWindow_HistoryRecorder PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_AnnotationSerializer PinWindow/tst_AnnotationSerializer.cpp)
target_link_libraries(PinWindow_AnnotationSerializer PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_AnnotationSerializer COMMAND PinWindow_AnnotationSerializer)
set_tests_properties(PinWindow_AnnotationSerializer PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_PinMergeHelper PinWindow/tst_PinMergeHelper.cpp)
target_link_libraries(PinWindow_PinMergeHelper PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_PinMergeHelper COMMAND PinWindow_PinMergeHelper)
set_tests_properties(PinWindow_PinMergeHelper PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(PinWindow_ImageStripTransform PinWindow/tst_ImageStripTransform.cpp)
target_link_libraries(PinWindow_ImageStripTransform PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_ImageStripTransform COMMAND PinWindow_ImageStripTransform)
set_tests_properties(PinWindow_ImageStripTransform PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_StripCutOut PinWindow/tst_StripCutOut.cpp)
target_link_libraries(PinWindow_StripCutOut PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_StripCutOut COMMAND PinWindow_StripCutOut)
set_tests_properties(PinWindow_StripCutOut PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_MeasureAuto PinWindow/tst_PinMeasureAuto.cpp)
target_link_libraries(PinWindow_MeasureAuto PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_MeasureAuto COMMAND PinWindow_MeasureAuto)
set_tests_properties(PinWindow_MeasureAuto PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_ForegroundCutout PinWindow/tst_ForegroundCutout.cpp)
target_link_libraries(PinWindow_ForegroundCutout PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_ForegroundCutout COMMAND PinWindow_ForegroundCutout)
set_tests_properties(PinWindow_ForegroundCutout PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_RemoveBackground PinWindow/tst_RemoveBackground.cpp)
target_sources(PinWindow_RemoveBackground PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
target_link_libraries(PinWindow_RemoveBackground PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME PinWindow_RemoveBackground COMMAND PinWindow_RemoveBackground)
set_tests_properties(PinWindow_RemoveBackground PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_CropUndo PinWindow/tst_CropUndo.cpp)
target_link_libraries(PinWindow_CropUndo PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_CropUndo COMMAND PinWindow_CropUndo)
set_tests_properties(PinWindow_CropUndo PROPERTIES TIMEOUT 60 LABELS "unit;integration")
add_test(NAME PinWindow_LayoutScreens
    COMMAND PinWindow_CropUndo -platform offscreen:configfile=two-screens.json transformedLayoutGesture
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
set_tests_properties(PinWindow_LayoutScreens PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(PinWindow_BeautifyHistory PinWindow/tst_BeautifyHistory.cpp)
target_link_libraries(PinWindow_BeautifyHistory PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_BeautifyHistory COMMAND PinWindow_BeautifyHistory)
set_tests_properties(PinWindow_BeautifyHistory PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(PinWindow_PinExportJob PinWindow/tst_PinExportJob.cpp)
target_link_libraries(PinWindow_PinExportJob PRIVATE snaptray_ui Qt6::Test)
add_test(NAME PinWindow_PinExportJob COMMAND PinWindow_PinExportJob)
set_tests_properties(PinWindow_PinExportJob PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(PinWindow_StyleSync PinWindow/tst_StyleSync.cpp)
target_sources(PinWindow_StyleSync PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
target_link_libraries(PinWindow_StyleSync PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
if(TARGET Platform_LinuxClipboardProbe)
    target_compile_definitions(PinWindow_StyleSync PRIVATE
        CLIPBOARD_PROBE_PATH="$<TARGET_FILE:Platform_LinuxClipboardProbe>")
    add_dependencies(PinWindow_StyleSync Platform_LinuxClipboardProbe)
endif()
add_test(NAME PinWindow_StyleSync COMMAND PinWindow_StyleSync)
set_tests_properties(PinWindow_StyleSync PROPERTIES TIMEOUT 60 LABELS "unit;integration")
# Direct OCR writes the Qt clipboard. Exercise it even on a developer desktop.
add_test(NAME PinWindow_DirectOcrFeedback COMMAND PinWindow_StyleSync -platform offscreen testDirectOcrFeedback)
set_tests_properties(PinWindow_DirectOcrFeedback PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(PinWindow_ContextMenuTranslations PinWindow/tst_ContextMenuTranslations.cpp)
target_link_libraries(PinWindow_ContextMenuTranslations PRIVATE Qt6::Core Qt6::Test)
target_compile_definitions(PinWindow_ContextMenuTranslations PRIVATE
    SNAPTRAY_TEST_TRANSLATION_DIR="${CMAKE_BINARY_DIR}"
    SNAPTRAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
add_dependencies(PinWindow_ContextMenuTranslations SnapTray_lrelease)
add_test(NAME PinWindow_ContextMenuTranslations COMMAND PinWindow_ContextMenuTranslations)
set_tests_properties(PinWindow_ContextMenuTranslations PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# ScreenCanvas Tests
# ============================================================================

add_executable(ScreenCanvas_StyleSync ScreenCanvas/tst_StyleSync.cpp)
target_link_libraries(ScreenCanvas_StyleSync PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME ScreenCanvas_StyleSync COMMAND ScreenCanvas_StyleSync)
set_tests_properties(ScreenCanvas_StyleSync PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(ScreenCanvas_Placement ScreenCanvas/tst_Placement.cpp)
target_link_libraries(ScreenCanvas_Placement PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(ScreenCanvas_Placement PRIVATE X11::X11 X11::Xext)
endif()
add_test(NAME ScreenCanvas_Placement COMMAND ScreenCanvas_Placement)
set_tests_properties(ScreenCanvas_Placement PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(ScreenCanvas_SessionRecovery ScreenCanvas/tst_SessionRecovery.cpp)
target_link_libraries(ScreenCanvas_SessionRecovery PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME ScreenCanvas_SessionRecovery COMMAND ScreenCanvas_SessionRecovery)
set_tests_properties(ScreenCanvas_SessionRecovery PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(ScreenCanvas_CopyExport ScreenCanvas/tst_CopyExport.cpp)
target_link_libraries(ScreenCanvas_CopyExport PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME ScreenCanvas_CopyExport COMMAND ScreenCanvas_CopyExport)
set_tests_properties(ScreenCanvas_CopyExport PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(ScreenCanvas_AnnotationRenderHelper ScreenCanvas/tst_AnnotationRenderHelper.cpp)
target_link_libraries(ScreenCanvas_AnnotationRenderHelper PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_include_directories(ScreenCanvas_AnnotationRenderHelper PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME ScreenCanvas_AnnotationRenderHelper COMMAND ScreenCanvas_AnnotationRenderHelper)
set_tests_properties(ScreenCanvas_AnnotationRenderHelper PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# RegionSelector Tests
# ============================================================================

add_executable(RegionSelector_MagnifierPanel RegionSelector/tst_MagnifierPanel.cpp)
target_link_libraries(RegionSelector_MagnifierPanel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_MagnifierPanel COMMAND RegionSelector_MagnifierPanel)
set_tests_properties(RegionSelector_MagnifierPanel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_CursorRulerPainter RegionSelector/tst_CursorRulerPainter.cpp)
target_link_libraries(RegionSelector_CursorRulerPainter PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_CursorRulerPainter COMMAND RegionSelector_CursorRulerPainter)
set_tests_properties(RegionSelector_CursorRulerPainter PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_CaptureShortcutHintsOverlay
    RegionSelector/tst_CaptureShortcutHintsOverlay.cpp
    RegionSelector/tst_CaptureShortcutHintsOverlay.h
)
target_link_libraries(RegionSelector_CaptureShortcutHintsOverlay PRIVATE snaptray_ui Qt6::Test)
target_compile_definitions(RegionSelector_CaptureShortcutHintsOverlay PRIVATE
    SNAPTRAY_TEST_TRANSLATION_DIR="${CMAKE_BINARY_DIR}"
    SNAPTRAY_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
add_dependencies(RegionSelector_CaptureShortcutHintsOverlay SnapTray_lrelease)
add_test(NAME RegionSelector_CaptureShortcutHintsOverlay COMMAND RegionSelector_CaptureShortcutHintsOverlay)
set_tests_properties(RegionSelector_CaptureShortcutHintsOverlay PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_CaptureChromeDirtyRegionPlanner
    RegionSelector/tst_CaptureChromeDirtyRegionPlanner.cpp
)
target_link_libraries(RegionSelector_CaptureChromeDirtyRegionPlanner PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_CaptureChromeDirtyRegionPlanner COMMAND RegionSelector_CaptureChromeDirtyRegionPlanner)
set_tests_properties(RegionSelector_CaptureChromeDirtyRegionPlanner PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_RegionPainterChrome RegionSelector/tst_RegionPainterChrome.cpp)
target_link_libraries(RegionSelector_RegionPainterChrome PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_RegionPainterChrome COMMAND RegionSelector_RegionPainterChrome)
set_tests_properties(RegionSelector_RegionPainterChrome PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_OCRBusyRepaint
    RegionSelector/tst_OCRBusyRepaint.cpp
    ../resources/resources.qrc)
target_link_libraries(RegionSelector_OCRBusyRepaint PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME RegionSelector_OCRBusyRepaint COMMAND RegionSelector_OCRBusyRepaint)
set_tests_properties(RegionSelector_OCRBusyRepaint PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(RegionSelector_AttachmentLayout RegionSelector/tst_AttachmentLayout.cpp)
target_link_libraries(RegionSelector_AttachmentLayout PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_include_directories(RegionSelector_AttachmentLayout PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME RegionSelector_AttachmentLayout COMMAND RegionSelector_AttachmentLayout)
set_tests_properties(RegionSelector_AttachmentLayout PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(RegionSelector_UpdateThrottler RegionSelector/tst_UpdateThrottler.cpp)
target_link_libraries(RegionSelector_UpdateThrottler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_UpdateThrottler COMMAND RegionSelector_UpdateThrottler)
set_tests_properties(RegionSelector_UpdateThrottler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_TextAnnotationEditor RegionSelector/tst_TextAnnotationEditor.cpp)
target_link_libraries(RegionSelector_TextAnnotationEditor PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_TextAnnotationEditor COMMAND RegionSelector_TextAnnotationEditor)
set_tests_properties(RegionSelector_TextAnnotationEditor PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_TransformationGizmo RegionSelector/tst_TransformationGizmo.cpp)
target_link_libraries(RegionSelector_TransformationGizmo PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_TransformationGizmo COMMAND RegionSelector_TransformationGizmo)
set_tests_properties(RegionSelector_TransformationGizmo PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_ShapeAnnotationEditor RegionSelector/tst_ShapeAnnotationEditor.cpp)
target_link_libraries(RegionSelector_ShapeAnnotationEditor PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_ShapeAnnotationEditor COMMAND RegionSelector_ShapeAnnotationEditor)
set_tests_properties(RegionSelector_ShapeAnnotationEditor PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_RegionSettingsHelper RegionSelector/tst_RegionSettingsHelper.cpp)
target_link_libraries(RegionSelector_RegionSettingsHelper PRIVATE snaptray_ui Qt6::Test)
target_sources(RegionSelector_RegionSettingsHelper PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME RegionSelector_RegionSettingsHelper COMMAND RegionSelector_RegionSettingsHelper)
set_tests_properties(RegionSelector_RegionSettingsHelper PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_SelectionStateManager RegionSelector/tst_SelectionStateManager.cpp)
target_link_libraries(RegionSelector_SelectionStateManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_SelectionStateManager COMMAND RegionSelector_SelectionStateManager)
set_tests_properties(RegionSelector_SelectionStateManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_SelectionDirtyRegionPlanner RegionSelector/tst_SelectionDirtyRegionPlanner.cpp)
target_link_libraries(RegionSelector_SelectionDirtyRegionPlanner PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_SelectionDirtyRegionPlanner COMMAND RegionSelector_SelectionDirtyRegionPlanner)
set_tests_properties(RegionSelector_SelectionDirtyRegionPlanner PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_RegionInputHandler RegionSelector/tst_RegionInputHandler.cpp)
target_link_libraries(RegionSelector_RegionInputHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_RegionInputHandler COMMAND RegionSelector_RegionInputHandler)
set_tests_properties(RegionSelector_RegionInputHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_ToolbarState RegionSelector/tst_ToolbarState.cpp)
target_link_libraries(RegionSelector_ToolbarState PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_ToolbarState COMMAND RegionSelector_ToolbarState)
set_tests_properties(RegionSelector_ToolbarState PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_SubToolbar RegionSelector/tst_SubToolbar.cpp)
target_link_libraries(RegionSelector_SubToolbar PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME RegionSelector_SubToolbar COMMAND RegionSelector_SubToolbar)
set_tests_properties(RegionSelector_SubToolbar PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_TransientUiCancelGuard RegionSelector/tst_TransientUiCancelGuard.cpp)
target_link_libraries(RegionSelector_TransientUiCancelGuard PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME RegionSelector_TransientUiCancelGuard COMMAND RegionSelector_TransientUiCancelGuard)
set_tests_properties(RegionSelector_TransientUiCancelGuard PROPERTIES TIMEOUT 60 LABELS "unit")
add_test(NAME RegionSelector_OCRResultClipboard
    COMMAND RegionSelector_TransientUiCancelGuard -platform offscreen
        testOCRResultCopyTextClosesViewModel testOCRResultCopyAsTsvClosesViewModel)
set_tests_properties(RegionSelector_OCRResultClipboard PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(RegionSelector_CopyToClipboard RegionSelector/tst_CopyToClipboard.cpp)
target_link_libraries(RegionSelector_CopyToClipboard PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME RegionSelector_CopyToClipboard COMMAND RegionSelector_CopyToClipboard)
set_tests_properties(RegionSelector_CopyToClipboard PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_HistoryReplay RegionSelector/tst_HistoryReplay.cpp)
target_link_libraries(RegionSelector_HistoryReplay PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_HistoryReplay COMMAND RegionSelector_HistoryReplay)
set_tests_properties(RegionSelector_HistoryReplay PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_RegionExportManager RegionSelector/tst_RegionExportManager.cpp)
target_link_libraries(RegionSelector_RegionExportManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_RegionExportManager COMMAND RegionSelector_RegionExportManager)
set_tests_properties(RegionSelector_RegionExportManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_QuickOCR RegionSelector/tst_QuickOCR.cpp)
target_link_libraries(RegionSelector_QuickOCR PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_sources(RegionSelector_QuickOCR PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
# Offscreen keeps the Qt clipboard isolated from the developer's own.
add_test(NAME RegionSelector_QuickOCR COMMAND RegionSelector_QuickOCR -platform offscreen)
set_tests_properties(RegionSelector_QuickOCR PROPERTIES TIMEOUT 30 LABELS "unit")
if(APPLE)
    # The opt-in profile can include a 60 s Vision cold start plus 30 warm scans.
    set_tests_properties(RegionSelector_QuickOCR PROPERTIES TIMEOUT 120)
endif()

add_executable(RegionSelector_StyleSync RegionSelector/tst_StyleSync.cpp)
target_link_libraries(RegionSelector_StyleSync PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
target_sources(RegionSelector_StyleSync PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME RegionSelector_StyleSync COMMAND RegionSelector_StyleSync)
set_tests_properties(RegionSelector_StyleSync PROPERTIES TIMEOUT 60 LABELS "unit;integration")
add_test(NAME RegionSelector_FrozenCutoutScreens
    COMMAND RegionSelector_StyleSync -platform offscreen:configfile=two-screens.json
        frozenCutoutAcrossScreens
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
set_tests_properties(RegionSelector_FrozenCutoutScreens PROPERTIES TIMEOUT 60 LABELS "integration"
    FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
add_test(NAME RegionSelector_AnnotationDragScreens
    COMMAND RegionSelector_StyleSync -platform offscreen:configfile=two-screens.json
        annotationDragAcrossScreens
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
set_tests_properties(RegionSelector_AnnotationDragScreens PROPERTIES TIMEOUT 60 LABELS "integration"
    FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
add_test(NAME RegionSelector_HotkeyScreens
    COMMAND RegionSelector_StyleSync -platform offscreen:configfile=two-screens.json
        hotkeyLeavesHistoryReplay hotkeyPreservesInlineText
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
set_tests_properties(RegionSelector_HotkeyScreens PROPERTIES TIMEOUT 60 LABELS "integration"
    FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
if(WIN32)
    # Resolve each executable in the current build, including custom output directories.
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/capture-offline-$<CONFIG>.cmake"
        INPUT "${CMAKE_SOURCE_DIR}/scripts/capture-offline.cmake.in")
    add_test(NAME App_RegionHotkeyAcrossScreens
        COMMAND App_MainApplicationTrayMenu -platform offscreen:configfile=two-screens.json
            regionHotkeyAcrossVirtualScreens
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
    set_tests_properties(App_RegionHotkeyAcrossScreens PROPERTIES TIMEOUT 90 LABELS "integration"
        FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
    add_test(NAME PinWindow_HoverBarAcrossScreens
        COMMAND PinWindow_PinHoverBar -platform offscreen:configfile=two-screens.json
            bottomInsetAcrossVirtualScreens
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
    set_tests_properties(PinWindow_HoverBarAcrossScreens PROPERTIES TIMEOUT 30 LABELS "integration"
        FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
    add_test(NAME RegionSelector_VirtualScreenSwitch
        COMMAND RegionSelector_StyleSync -platform offscreen:configfile=two-screens.json
            testVirtualScreenSwitchDuringDetection
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/RegionSelector")
    set_tests_properties(RegionSelector_VirtualScreenSwitch PROPERTIES TIMEOUT 60 LABELS "integration"
        FAIL_REGULAR_EXPRESSION "Requires two virtual screens")
endif()
add_test(NAME PinWindow_LiveTextClipboard COMMAND PinWindow_Transform -platform offscreen
    testLiveTextHostKeysCopyAndExit testLiveTextContextMenuCopy)
add_test(NAME RegionSelector_LiveTextClipboard COMMAND RegionSelector_StyleSync -platform offscreen
    testLiveTextHostKeysCopyAndExit)
set_tests_properties(PinWindow_LiveTextClipboard RegionSelector_LiveTextClipboard PROPERTIES TIMEOUT 30 LABELS "unit")
add_test(NAME RegionSelector_MagnifierClipboardShortcuts
    COMMAND RegionSelector_StyleSync -platform offscreen
        testCopySamplesLatestPointBeforePaint
        testDisabledMagnifierIgnoresShiftAndCopyShortcuts testBeaverStyleIgnoresShiftAndCopyShortcuts
        testSmartFocusIgnoresColorShortcuts)
set_tests_properties(RegionSelector_MagnifierClipboardShortcuts PROPERTIES TIMEOUT 30 LABELS "unit")

# Each disposable desktop has one shared native clipboard, including under ctest -j.
set_tests_properties(App_MainApplicationTrayMenu PinWindow_PinExportJob PinWindow_StyleSync
    PinWindow_Transform Platform_ClipboardImageFile Platform_LinuxClipboardOwner
    RecordingManager_RecordingSetup RegionSelector_StyleSync RegionSelector_TransientUiCancelGuard
    PROPERTIES RESOURCE_LOCK native_clipboard)
if(APPLE)
    set_tests_properties(Platform_GuiClipboardOrdering PROPERTIES RESOURCE_LOCK native_clipboard)
endif()

# ============================================================================
# Encoding Tests (link snaptray_platform)
# ============================================================================

add_executable(Encoding_NativeGifEncoder Encoding/tst_NativeGifEncoder.cpp)
target_link_libraries(Encoding_NativeGifEncoder PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Encoding_NativeGifEncoder COMMAND Encoding_NativeGifEncoder)
set_tests_properties(Encoding_NativeGifEncoder PROPERTIES TIMEOUT 120 LABELS "integration;slow")

add_executable(Encoding_EncoderFactory Encoding/tst_EncoderFactory.cpp)
target_link_libraries(Encoding_EncoderFactory PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Encoding_EncoderFactory COMMAND Encoding_EncoderFactory)
set_tests_properties(Encoding_EncoderFactory PROPERTIES TIMEOUT 120 LABELS "integration;slow")

add_executable(Encoding_WebPAnimEncoder Encoding/tst_WebPAnimEncoder.cpp)
target_link_libraries(Encoding_WebPAnimEncoder PRIVATE snaptray_platform webpdemux Qt6::Test)
add_test(NAME Encoding_WebPAnimEncoder COMMAND Encoding_WebPAnimEncoder)
set_tests_properties(Encoding_WebPAnimEncoder PROPERTIES TIMEOUT 60 LABELS "unit;encoding")

add_executable(Encoding_VideoBitrate Encoding/tst_VideoBitrate.cpp)
target_include_directories(Encoding_VideoBitrate PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(Encoding_VideoBitrate PRIVATE Qt6::Core Qt6::Test)
add_test(NAME Encoding_VideoBitrate COMMAND Encoding_VideoBitrate)
set_tests_properties(Encoding_VideoBitrate PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Encoding_IntermediateQuality Encoding/tst_IntermediateQuality.cpp)
target_include_directories(Encoding_IntermediateQuality PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(Encoding_IntermediateQuality PRIVATE Qt6::Core Qt6::Test)
add_test(NAME Encoding_IntermediateQuality COMMAND Encoding_IntermediateQuality)
set_tests_properties(Encoding_IntermediateQuality PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Encoding_EncodingWorker Encoding/tst_EncodingWorker.cpp)
target_link_libraries(Encoding_EncodingWorker PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Encoding_EncodingWorker COMMAND Encoding_EncodingWorker)
set_tests_properties(Encoding_EncodingWorker PROPERTIES TIMEOUT 60 LABELS "unit")

if(APPLE OR WIN32 OR SNAPTRAY_ENABLE_LINUX_RECORDING)
    add_executable(Video_FrameStep Video/tst_FrameStep.cpp)
    target_link_libraries(Video_FrameStep PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Video_FrameStep COMMAND Video_FrameStep)
    set_tests_properties(Video_FrameStep PROPERTIES TIMEOUT 30 LABELS "integration")
endif()

add_executable(Video_RemixedAudioPreview Video/tst_RemixedAudioPreview.cpp ../src/video/RemixedAudioPreview.cpp)
target_include_directories(Video_RemixedAudioPreview PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(Video_RemixedAudioPreview PRIVATE snaptray_core Qt6::Gui Qt6::Test)
add_test(NAME Video_RemixedAudioPreview COMMAND Video_RemixedAudioPreview)
set_tests_properties(Video_RemixedAudioPreview PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(Video_NativePcmReader Video/tst_NativePcmReader.cpp)
target_include_directories(Video_NativePcmReader PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(Video_NativePcmReader PRIVATE snaptray_platform Qt6::Test)
add_test(NAME Video_NativePcmReader COMMAND Video_NativePcmReader)
set_tests_properties(Video_NativePcmReader PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(Video_SourceReaderMailbox Video/tst_SourceReaderMailbox.cpp)
target_include_directories(Video_SourceReaderMailbox PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(Video_SourceReaderMailbox PRIVATE Qt6::Core Qt6::Test)
add_test(NAME Video_SourceReaderMailbox COMMAND Video_SourceReaderMailbox)
set_tests_properties(Video_SourceReaderMailbox PROPERTIES TIMEOUT 30 LABELS "unit")

# Cross-platform transcoder contract. The test-only audio decoder is native per
# platform; the stub (Linux, where the test skips) makes the audio contract fail
# if a platform gains a transcoder without a decoder.
add_executable(Video_VideoTranscoder
    Video/tst_VideoTranscoder.cpp
    $<IF:$<PLATFORM_ID:Darwin>,Video/VideoTranscoderTestAudio_mac.mm,$<IF:$<PLATFORM_ID:Windows>,Video/VideoTranscoderTestAudio_win.cpp,$<IF:$<BOOL:${SNAPTRAY_ENABLE_LINUX_RECORDING}>,Video/VideoTranscoderTestAudio_linux.cpp,Video/VideoTranscoderTestAudio_stub.cpp>>>
)
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_compile_definitions(Video_VideoTranscoder PRIVATE SNAPTRAY_ENABLE_LINUX_RECORDING)
endif()
set_source_files_properties(Video/VideoTranscoderTestAudio_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(Video_VideoTranscoder PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(Video_VideoTranscoder PRIVATE snaptray_platform Qt6::Test
    "$<$<PLATFORM_ID:Darwin>:-framework AVFoundation>" "$<$<PLATFORM_ID:Darwin>:-framework CoreMedia>"
    "$<$<PLATFORM_ID:Windows>:mfreadwrite>" "$<$<PLATFORM_ID:Windows>:mfplat>"
    "$<$<PLATFORM_ID:Windows>:mfuuid>" "$<$<PLATFORM_ID:Windows>:ole32>")
add_test(NAME Video_VideoTranscoder COMMAND Video_VideoTranscoder)
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    add_test(NAME Video_NativeEditExport COMMAND Video_VideoTranscoder)
    add_test(NAME Video_NativeEditConcurrentAudio COMMAND Video_VideoTranscoder)
    set_tests_properties(Video_NativeEditConcurrentAudio PROPERTIES TIMEOUT 120 LABELS "integration;slow"
        ENVIRONMENT "SNAPTRAY_TEST_NATIVE_EDIT_EXPORT=1;SNAPTRAY_TEST_CONCURRENT_AUDIO=1;QT_QPA_PLATFORM=offscreen")
    set_tests_properties(Video_NativeEditExport PROPERTIES TIMEOUT 120 LABELS "integration;slow"
        ENVIRONMENT "SNAPTRAY_TEST_NATIVE_EDIT_EXPORT=1;QT_QPA_PLATFORM=offscreen")
endif()

set_tests_properties(Video_VideoTranscoder PROPERTIES TIMEOUT 120 LABELS "integration;slow")

add_executable(Video_MediaFoundationFrameCopy Video/tst_MediaFoundationFrameCopy_win.cpp)
target_include_directories(Video_MediaFoundationFrameCopy PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(Video_MediaFoundationFrameCopy PRIVATE Qt6::Gui Qt6::Test
    "$<$<PLATFORM_ID:Windows>:mfplat>" "$<$<PLATFORM_ID:Windows>:mfuuid>" "$<$<PLATFORM_ID:Windows>:ole32>")
add_test(NAME Video_MediaFoundationFrameCopy COMMAND Video_MediaFoundationFrameCopy)
set_tests_properties(Video_MediaFoundationFrameCopy PROPERTIES TIMEOUT 30 LABELS "unit")

if(WIN32)

    foreach(suite IN ITEMS MediaFoundationPipeline MediaFoundationStepping MediaFoundationSeek MediaFoundationRestart)
        add_executable(Video_${suite} Video/tst_${suite}.cpp)
        target_link_libraries(Video_${suite} PRIVATE snaptray_platform Qt6::Test)
        add_test(NAME Video_${suite} COMMAND Video_${suite})
        set_tests_properties(Video_${suite} PROPERTIES TIMEOUT 60 LABELS "integration;slow")
    endforeach()

    add_executable(Encoding_MediaFoundationEncoderIntermediate Encoding/tst_MediaFoundationEncoderIntermediate_win.cpp)
    target_link_libraries(Encoding_MediaFoundationEncoderIntermediate PRIVATE snaptray_platform Qt6::Gui Qt6::Test mfreadwrite mfplat mfuuid ole32)
    add_test(NAME Encoding_MediaFoundationEncoderIntermediate COMMAND Encoding_MediaFoundationEncoderIntermediate)
    set_tests_properties(Encoding_MediaFoundationEncoderIntermediate PROPERTIES TIMEOUT 120 LABELS "integration;slow")

    add_executable(Encoding_MediaFoundationEncoderGpu Encoding/tst_MediaFoundationEncoderGpu_win.cpp)
    target_link_libraries(Encoding_MediaFoundationEncoderGpu PRIVATE snaptray_platform Qt6::Gui Qt6::Test d3d11 mfreadwrite mfplat mfuuid ole32)
    add_test(NAME Encoding_MediaFoundationEncoderGpu COMMAND Encoding_MediaFoundationEncoderGpu)
    set_tests_properties(Encoding_MediaFoundationEncoderGpu PROPERTIES TIMEOUT 120 LABELS "integration")
endif()

if(APPLE)
    add_executable(Encoding_AVFoundationEncoderIntermediate Encoding/tst_AVFoundationEncoderIntermediate_mac.mm)
    set_source_files_properties(Encoding/tst_AVFoundationEncoderIntermediate_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(Encoding_AVFoundationEncoderIntermediate PRIVATE snaptray_platform Qt6::Gui Qt6::Test
        "-framework AVFoundation" "-framework CoreMedia")
    add_test(NAME Encoding_AVFoundationEncoderIntermediate COMMAND Encoding_AVFoundationEncoderIntermediate)
    set_tests_properties(Encoding_AVFoundationEncoderIntermediate PROPERTIES TIMEOUT 120 LABELS "integration;slow")

    add_executable(Encoding_AVFoundationNativeFrames Encoding/tst_AVFoundationNativeFrames_mac.mm)
    set_source_files_properties(Encoding/tst_AVFoundationNativeFrames_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(Encoding_AVFoundationNativeFrames PRIVATE snaptray_platform Qt6::Gui Qt6::Test
        "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo")
    add_test(NAME Encoding_AVFoundationNativeFrames COMMAND Encoding_AVFoundationNativeFrames)
    set_tests_properties(Encoding_AVFoundationNativeFrames PROPERTIES TIMEOUT 120 LABELS "integration;slow")
endif()

# ============================================================================
# Detection Tests (link snaptray_algorithms)
# ============================================================================

add_executable(ColorWidgets_ColorWheel ColorWidgets/tst_ColorWheel.cpp)
target_link_libraries(ColorWidgets_ColorWheel PRIVATE snaptray_colorwidgets Qt6::Test)
add_test(NAME ColorWidgets_ColorWheel COMMAND ColorWidgets_ColorWheel)
set_tests_properties(ColorWidgets_ColorWheel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(ColorWidgets_ColorDialog ColorWidgets/tst_ColorDialog.cpp)
target_link_libraries(ColorWidgets_ColorDialog PRIVATE snaptray_colorwidgets Qt6::Test)
add_test(NAME ColorWidgets_ColorDialog COMMAND ColorWidgets_ColorDialog)
set_tests_properties(ColorWidgets_ColorDialog PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_LiveText Detection/tst_LiveText.cpp)
target_link_libraries(Detection_LiveText PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Detection_LiveText COMMAND Detection_LiveText -platform offscreen)
set_tests_properties(Detection_LiveText PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_RecognitionSession Detection/tst_RecognitionSession.cpp)
target_link_libraries(Detection_RecognitionSession PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Detection_RecognitionSession COMMAND Detection_RecognitionSession -platform offscreen)
set_tests_properties(Detection_RecognitionSession PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(Detection_TableDetector Detection/tst_TableDetector.cpp)
target_link_libraries(Detection_TableDetector PRIVATE snaptray_algorithms Qt6::Test)
add_test(NAME Detection_TableDetector COMMAND Detection_TableDetector)
set_tests_properties(Detection_TableDetector PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_OCRTextUtils Detection/tst_OCRTextUtils.cpp)
target_link_libraries(Detection_OCRTextUtils PRIVATE snaptray_algorithms Qt6::Test)
add_test(NAME Detection_OCRTextUtils COMMAND Detection_OCRTextUtils)
set_tests_properties(Detection_OCRTextUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_OCRImageUtils Detection/tst_OCRImageUtils.cpp)
target_link_libraries(Detection_OCRImageUtils PRIVATE snaptray_algorithms Qt6::Widgets Qt6::Test)
add_test(NAME Detection_OCRImageUtils COMMAND Detection_OCRImageUtils)
set_tests_properties(Detection_OCRImageUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_VerticalCJKNormalizer Detection/tst_VerticalCJKNormalizer.cpp)
target_link_libraries(Detection_VerticalCJKNormalizer PRIVATE snaptray_algorithms Qt6::Widgets Qt6::Test)
add_test(NAME Detection_VerticalCJKNormalizer COMMAND Detection_VerticalCJKNormalizer)
set_tests_properties(Detection_VerticalCJKNormalizer PROPERTIES TIMEOUT 60 LABELS "unit")

if(APPLE OR WIN32)
    add_executable(Detection_NativeOCR Detection/tst_NativeOCR.cpp)
    target_link_libraries(Detection_NativeOCR PRIVATE snaptray_platform snaptray_algorithms Qt6::Test)
    add_test(NAME Detection_NativeOCR COMMAND Detection_NativeOCR)
    set_tests_properties(Detection_NativeOCR PROPERTIES TIMEOUT 120 LABELS "integration")

    # Opt-in (SNAPTRAY_TEST_NATIVE_OCR=1): native OCR vs vertical CJK retry.
    add_executable(Detection_VerticalCJKOCRBenchmark Detection/tst_VerticalCJKOCRBenchmark.cpp)
    target_link_libraries(Detection_VerticalCJKOCRBenchmark PRIVATE snaptray_platform snaptray_algorithms Qt6::Test)
    add_test(NAME Detection_VerticalCJKOCRBenchmark COMMAND Detection_VerticalCJKOCRBenchmark)
    set_tests_properties(Detection_VerticalCJKOCRBenchmark PROPERTIES TIMEOUT 300 LABELS "integration")
endif()

add_executable(Detection_QRCodeManager Detection/tst_QRCodeManager.cpp)
target_link_libraries(Detection_QRCodeManager PRIVATE snaptray_platform Qt6::Widgets Qt6::Test)
target_compile_definitions(Detection_QRCodeManager PRIVATE
    ZXING_MICRO_QR_SAMPLE="${zxing_SOURCE_DIR}/test/samples/microqrcode-1/M2-Numeric.png")
add_test(NAME Detection_QRCodeManager COMMAND Detection_QRCodeManager)
set_tests_properties(Detection_QRCodeManager PROPERTIES TIMEOUT 60 LABELS "unit")

if(APPLE)
    add_executable(Detection_WindowDetectorMacFilters Detection/tst_WindowDetectorMacFilters.cpp)
    target_include_directories(Detection_WindowDetectorMacFilters PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(Detection_WindowDetectorMacFilters PRIVATE Qt6::Test)
    add_test(NAME Detection_WindowDetectorMacFilters COMMAND Detection_WindowDetectorMacFilters)
    set_tests_properties(Detection_WindowDetectorMacFilters PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

add_executable(Detection_WindowDetectorQueryMode Detection/tst_WindowDetectorQueryMode.cpp)
target_link_libraries(Detection_WindowDetectorQueryMode PRIVATE snaptray_platform Qt6::Widgets Qt6::Test)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME Detection_WindowDetectorQueryMode
        COMMAND xvfb-run -a ${CMAKE_COMMAND} -E env QT_QPA_PLATFORM=xcb
            SNAPTRAY_TEST_X11_DETECTION=1 $<TARGET_FILE:Detection_WindowDetectorQueryMode>)
else()
    add_test(NAME Detection_WindowDetectorQueryMode COMMAND Detection_WindowDetectorQueryMode)
endif()
set_tests_properties(Detection_WindowDetectorQueryMode PROPERTIES TIMEOUT 60 LABELS "unit")

if(WIN32)
    add_executable(Detection_WindowDetectorMetadata Detection/tst_WindowDetectorMetadata_win.cpp)
    target_link_libraries(Detection_WindowDetectorMetadata PRIVATE snaptray_platform Qt6::Test advapi32)
    add_test(NAME Detection_WindowDetectorMetadata COMMAND Detection_WindowDetectorMetadata)
    set_tests_properties(Detection_WindowDetectorMetadata PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

# ============================================================================
# Utils Tests (link snaptray_core)
# ============================================================================

add_executable(Utils_CoordinateHelper Utils/tst_CoordinateHelper.cpp)
target_link_libraries(Utils_CoordinateHelper PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Utils_CoordinateHelper COMMAND Utils_CoordinateHelper)
set_tests_properties(Utils_CoordinateHelper PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_FilenameTemplateEngine Utils/tst_FilenameTemplateEngine.cpp)
target_link_libraries(Utils_FilenameTemplateEngine PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_FilenameTemplateEngine COMMAND Utils_FilenameTemplateEngine)
set_tests_properties(Utils_FilenameTemplateEngine PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_TextLayoutUtils Utils/tst_TextLayoutUtils.cpp)
target_link_libraries(Utils_TextLayoutUtils PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_TextLayoutUtils COMMAND Utils_TextLayoutUtils)
set_tests_properties(Utils_TextLayoutUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_ImageSaveUtils Utils/tst_ImageSaveUtils.cpp)
target_link_libraries(Utils_ImageSaveUtils PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_ImageSaveUtils COMMAND Utils_ImageSaveUtils)
set_tests_properties(Utils_ImageSaveUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_ImageExportOptions Utils/tst_ImageExportOptions.cpp)
target_link_libraries(Utils_ImageExportOptions PRIVATE snaptray_core Qt6::Test)
add_test(NAME Utils_ImageExportOptions COMMAND Utils_ImageExportOptions)
set_tests_properties(Utils_ImageExportOptions PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_UniqueImageSaveProcess Utils/UniqueImageSaveProcess.cpp)
target_link_libraries(Utils_UniqueImageSaveProcess PRIVATE snaptray_core)
add_dependencies(Utils_ImageSaveUtils Utils_UniqueImageSaveProcess)

add_executable(Utils_TrayTooltipFormatter Utils/tst_TrayTooltipFormatter.cpp)
target_link_libraries(Utils_TrayTooltipFormatter PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Utils_TrayTooltipFormatter COMMAND Utils_TrayTooltipFormatter)
set_tests_properties(Utils_TrayTooltipFormatter PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_TrayRecordingIndicator Utils/tst_TrayRecordingIndicator.cpp)
target_link_libraries(Utils_TrayRecordingIndicator PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Utils_TrayRecordingIndicator COMMAND Utils_TrayRecordingIndicator)
set_tests_properties(Utils_TrayRecordingIndicator PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# CLI Tests
# ============================================================================

add_executable(CLI_NumericArgumentValidation CLI/tst_NumericArgumentValidation.cpp)
target_link_libraries(CLI_NumericArgumentValidation PRIVATE snaptray_cli Qt6::Test)
add_test(NAME CLI_NumericArgumentValidation COMMAND CLI_NumericArgumentValidation)
set_tests_properties(CLI_NumericArgumentValidation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(CLI_FeatureGating CLI/tst_CLIHandlerFeatureGating.cpp)
target_link_libraries(CLI_FeatureGating PRIVATE snaptray_cli Qt6::Test)
add_test(NAME CLI_FeatureGating COMMAND CLI_FeatureGating)
set_tests_properties(CLI_FeatureGating PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(CLI_GuiCommandOptions CLI/tst_GuiCommandOptions.cpp)
target_link_libraries(CLI_GuiCommandOptions PRIVATE snaptray_cli Qt6::Test)
add_test(NAME CLI_GuiCommandOptions COMMAND CLI_GuiCommandOptions)
set_tests_properties(CLI_GuiCommandOptions PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(CLI_CaptureOutputHelper CLI/tst_CaptureOutputHelper.cpp)
target_link_libraries(CLI_CaptureOutputHelper PRIVATE snaptray_cli Qt6::Test)
add_test(NAME CLI_CaptureOutputHelper COMMAND CLI_CaptureOutputHelper)
set_tests_properties(CLI_CaptureOutputHelper PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(CLI_PathPersistence
    CLI/tst_PathPersistence.cpp
    ${CMAKE_SOURCE_DIR}/src/platform/PathEnvUtils_win.cpp
)
target_include_directories(CLI_PathPersistence PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(CLI_PathPersistence PRIVATE Qt6::Core Qt6::Test)
add_test(NAME CLI_PathPersistence COMMAND CLI_PathPersistence)
set_tests_properties(CLI_PathPersistence PROPERTIES TIMEOUT 60 LABELS "unit")

if(WIN32)
    add_executable(CLI_WindowsPathEnv
        CLI/tst_WindowsPathEnv.cpp
        ${CMAKE_SOURCE_DIR}/src/platform/PathEnvUtils_win.cpp
    )
    target_include_directories(CLI_WindowsPathEnv PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(CLI_WindowsPathEnv PRIVATE Qt6::Core Qt6::Test)
    add_test(NAME CLI_WindowsPathEnv COMMAND CLI_WindowsPathEnv)
    set_tests_properties(CLI_WindowsPathEnv PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

# ============================================================================
# IPC Tests
# ============================================================================

add_executable(IPC_IPCProtocol
    IPC/tst_IPCProtocol.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/IPCProtocol.cpp
)
target_include_directories(IPC_IPCProtocol PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}/generated
)
target_link_libraries(IPC_IPCProtocol PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME IPC_IPCProtocol COMMAND IPC_IPCProtocol)
set_tests_properties(IPC_IPCProtocol PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(IPC_SingleInstanceGuard
    IPC/tst_SingleInstanceGuard.cpp
    ${CMAKE_SOURCE_DIR}/src/SingleInstanceGuard.cpp
    ${CMAKE_SOURCE_DIR}/include/SingleInstanceGuard.h
)
target_include_directories(IPC_SingleInstanceGuard PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(IPC_SingleInstanceGuard PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(NAME IPC_SingleInstanceGuard COMMAND IPC_SingleInstanceGuard)
set_tests_properties(IPC_SingleInstanceGuard PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(IPC_SingleInstanceGuardProbe
    IPC/SingleInstanceGuardProbe.cpp
    ${CMAKE_SOURCE_DIR}/src/SingleInstanceGuard.cpp
    ${CMAKE_SOURCE_DIR}/include/SingleInstanceGuard.h
)
target_include_directories(IPC_SingleInstanceGuardProbe PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(IPC_SingleInstanceGuardProbe PRIVATE Qt6::Core Qt6::Network)

add_executable(IPC_SingleInstanceGuardRace
    IPC/tst_SingleInstanceGuardRace.cpp
)
add_dependencies(IPC_SingleInstanceGuardRace IPC_SingleInstanceGuardProbe)
target_include_directories(IPC_SingleInstanceGuardRace PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(IPC_SingleInstanceGuardRace PRIVATE Qt6::Core Qt6::Network Qt6::Test)
add_test(
    NAME IPC_SingleInstanceGuardConcurrentStart
    COMMAND IPC_SingleInstanceGuardRace testConcurrentStart_ExactlyOnePrimary -o -,txt
)
add_test(
    NAME IPC_SingleInstanceGuardActivation
    COMMAND IPC_SingleInstanceGuardRace testSecondaryCanActivatePrimary -o -,txt
)
set_tests_properties(
    IPC_SingleInstanceGuardConcurrentStart
    IPC_SingleInstanceGuardActivation
    PROPERTIES TIMEOUT 30 LABELS "integration"
)

# ============================================================================
# Settings Tests (link snaptray_ui for full settings dependencies)
# ============================================================================

add_executable(Settings_AnnotationSettingsManager Settings/tst_AnnotationSettingsManager.cpp)
target_link_libraries(Settings_AnnotationSettingsManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Settings_AnnotationSettingsManager COMMAND Settings_AnnotationSettingsManager)
set_tests_properties(Settings_AnnotationSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_PinWindowSettingsManager Settings/tst_PinWindowSettingsManager.cpp)
target_link_libraries(Settings_PinWindowSettingsManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Settings_PinWindowSettingsManager COMMAND Settings_PinWindowSettingsManager)
set_tests_properties(Settings_PinWindowSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_FileSettingsManager Settings/tst_FileSettingsManager.cpp)
target_link_libraries(Settings_FileSettingsManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Settings_FileSettingsManager COMMAND Settings_FileSettingsManager)
set_tests_properties(Settings_FileSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_RegionCaptureSettingsManager Settings/tst_RegionCaptureSettingsManager.cpp)
target_link_libraries(Settings_RegionCaptureSettingsManager PRIVATE snaptray_core Qt6::Test)
add_test(NAME Settings_RegionCaptureSettingsManager COMMAND Settings_RegionCaptureSettingsManager)
set_tests_properties(Settings_RegionCaptureSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_DeviceSyncSettingsManager Settings/tst_DeviceSyncSettingsManager.cpp)
target_link_libraries(Settings_DeviceSyncSettingsManager PRIVATE snaptray_core Qt6::Test)
add_test(NAME Settings_DeviceSyncSettingsManager COMMAND Settings_DeviceSyncSettingsManager)
set_tests_properties(Settings_DeviceSyncSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_SettingsStorageLocation Settings/tst_SettingsStorageLocation.cpp)
target_link_libraries(Settings_SettingsStorageLocation PRIVATE snaptray_core Qt6::Test)
add_test(NAME Settings_SettingsStorageLocation COMMAND Settings_SettingsStorageLocation)
set_tests_properties(Settings_SettingsStorageLocation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_AutoLaunchSyncPolicy Settings/tst_AutoLaunchSyncPolicy.cpp)
target_link_libraries(Settings_AutoLaunchSyncPolicy PRIVATE snaptray_core Qt6::Test)
add_test(NAME Settings_AutoLaunchSyncPolicy COMMAND Settings_AutoLaunchSyncPolicy)
set_tests_properties(Settings_AutoLaunchSyncPolicy PROPERTIES TIMEOUT 60 LABELS "unit")

if(UNIX AND NOT APPLE)
    add_executable(Settings_AutoLaunchLinux Settings/tst_AutoLaunchLinux.cpp)
    target_link_libraries(Settings_AutoLaunchLinux PRIVATE snaptray_platform Qt6::Test)
    add_test(NAME Settings_AutoLaunchLinux COMMAND Settings_AutoLaunchLinux)
    set_tests_properties(Settings_AutoLaunchLinux PROPERTIES TIMEOUT 60 LABELS "integration")
endif()

add_executable(Settings_WindowsPrintScreenSettingsManager
    Settings/tst_WindowsPrintScreenSettingsManager.cpp
)
target_link_libraries(Settings_WindowsPrintScreenSettingsManager PRIVATE snaptray_core Qt6::Test)
add_test(NAME Settings_WindowsPrintScreenSettingsManager COMMAND Settings_WindowsPrintScreenSettingsManager)
set_tests_properties(Settings_WindowsPrintScreenSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_SettingsBackend
    Settings/tst_SettingsBackend.cpp
    ${CMAKE_SOURCE_DIR}/src/qml/SettingsBackend.cpp
    ${CMAKE_SOURCE_DIR}/include/qml/SettingsBackend.h
)
target_link_libraries(Settings_SettingsBackend PRIVATE snaptray_qml snaptray_ui Qt6::Test)
add_test(NAME Settings_SettingsBackend COMMAND Settings_SettingsBackend)
set_tests_properties(Settings_SettingsBackend PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Settings_QmlTranslations Settings/tst_QmlTranslations.cpp)
target_include_directories(Settings_QmlTranslations PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(Settings_QmlTranslations PRIVATE Qt6::Core Qt6::Test)
target_compile_definitions(Settings_QmlTranslations PRIVATE
    SNAPTRAY_TEST_TRANSLATION_DIR="${CMAKE_BINARY_DIR}"
    SNAPTRAY_QML_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src/qml"
)
add_dependencies(Settings_QmlTranslations SnapTray_lrelease)
add_test(NAME Settings_QmlTranslations COMMAND Settings_QmlTranslations)
set_tests_properties(Settings_QmlTranslations PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Cursor Tests
# ============================================================================

add_executable(Cursor_CursorStyleCatalog Cursor/tst_CursorStyleCatalog.cpp)
target_link_libraries(Cursor_CursorStyleCatalog PRIVATE snaptray_core Qt6::Test)
add_test(NAME Cursor_CursorStyleCatalog COMMAND Cursor_CursorStyleCatalog)
set_tests_properties(Cursor_CursorStyleCatalog PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Cursor_CursorAuthority Cursor/tst_CursorAuthority.cpp)
target_link_libraries(Cursor_CursorAuthority PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Cursor_CursorAuthority COMMAND Cursor_CursorAuthority)
set_tests_properties(Cursor_CursorAuthority PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Cursor_CursorManager Cursor/tst_CursorManager.cpp)
target_link_libraries(Cursor_CursorManager PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Cursor_CursorManager COMMAND Cursor_CursorManager)
set_tests_properties(Cursor_CursorManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Cursor_CursorSurfaceSupport Cursor/tst_CursorSurfaceSupport.cpp)
target_link_libraries(Cursor_CursorSurfaceSupport PRIVATE snaptray_platform Qt6::Gui Qt6::Test)
add_test(NAME Cursor_CursorSurfaceSupport COMMAND Cursor_CursorSurfaceSupport)
set_tests_properties(Cursor_CursorSurfaceSupport PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Cursor_CursorQmlGuard Cursor/tst_CursorQmlGuard.cpp)
target_link_libraries(Cursor_CursorQmlGuard PRIVATE Qt6::Core Qt6::Test)
target_compile_definitions(Cursor_CursorQmlGuard PRIVATE
    CURSOR_QML_SOURCE_DIR="${CMAKE_SOURCE_DIR}/src/qml"
    CURSOR_GUARD_SOURCE_ROOT="${CMAKE_SOURCE_DIR}/src")
add_test(NAME Cursor_CursorQmlGuard COMMAND Cursor_CursorQmlGuard)
set_tests_properties(Cursor_CursorQmlGuard PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Hotkey Tests (link snaptray_ui for HotkeyManager)
# ============================================================================

add_executable(Hotkey_HotkeyHoldFilter Hotkey/tst_HotkeyHoldFilter.cpp)
target_include_directories(Hotkey_HotkeyHoldFilter PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(Hotkey_HotkeyHoldFilter PRIVATE Qt6::Core Qt6::Test)
add_test(NAME Hotkey_HotkeyHoldFilter COMMAND Hotkey_HotkeyHoldFilter)
set_tests_properties(Hotkey_HotkeyHoldFilter PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(Hotkey_HotkeyManager Hotkey/tst_HotkeyManager.cpp)
target_link_libraries(Hotkey_HotkeyManager PRIVATE snaptray_ui Qt6::Test)
if(UNIX AND NOT APPLE)
    target_link_libraries(Hotkey_HotkeyManager PRIVATE X11::X11)
endif()
add_test(NAME Hotkey_HotkeyManager COMMAND Hotkey_HotkeyManager)
set_tests_properties(Hotkey_HotkeyManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Hotkey_TypeHotkeyDialog Hotkey/tst_TypeHotkeyDialog.cpp)
target_link_libraries(Hotkey_TypeHotkeyDialog PRIVATE snaptray_ui Qt6::Test)
target_include_directories(Hotkey_TypeHotkeyDialog PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME Hotkey_TypeHotkeyDialog COMMAND Hotkey_TypeHotkeyDialog)
set_tests_properties(Hotkey_TypeHotkeyDialog PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Annotations Tests (link snaptray_core for annotation classes)
# ============================================================================

add_executable(Annotations_ShapeAnnotation Annotations/tst_ShapeAnnotation.cpp)
target_link_libraries(Annotations_ShapeAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_ShapeAnnotation COMMAND Annotations_ShapeAnnotation)
set_tests_properties(Annotations_ShapeAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_ArrowAnnotation Annotations/tst_ArrowAnnotation.cpp)
target_link_libraries(Annotations_ArrowAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_ArrowAnnotation COMMAND Annotations_ArrowAnnotation)
set_tests_properties(Annotations_ArrowAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_MarkerStroke Annotations/tst_MarkerStroke.cpp)
target_link_libraries(Annotations_MarkerStroke PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_MarkerStroke COMMAND Annotations_MarkerStroke)
set_tests_properties(Annotations_MarkerStroke PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_MosaicStroke
    Annotations/tst_MosaicStroke.cpp
    Annotations/reference/LegacyMosaicStroke.cpp)
target_link_libraries(Annotations_MosaicStroke PRIVATE snaptray_algorithms Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_MosaicStroke COMMAND Annotations_MosaicStroke)
set_tests_properties(Annotations_MosaicStroke PROPERTIES TIMEOUT 180 LABELS "unit")

add_executable(Annotations_MosaicRectAnnotation Annotations/tst_MosaicRectAnnotation.cpp)
target_link_libraries(Annotations_MosaicRectAnnotation PRIVATE snaptray_algorithms Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_MosaicRectAnnotation COMMAND Annotations_MosaicRectAnnotation)
set_tests_properties(Annotations_MosaicRectAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Utils_ImageBlur Utils/tst_ImageBlur.cpp)
target_link_libraries(Utils_ImageBlur PRIVATE snaptray_algorithms Qt6::Gui Qt6::Test)
add_test(NAME Utils_ImageBlur COMMAND Utils_ImageBlur)
set_tests_properties(Utils_ImageBlur PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_PencilStroke Annotations/tst_PencilStroke.cpp)
target_link_libraries(Annotations_PencilStroke PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_PencilStroke COMMAND Annotations_PencilStroke)
set_tests_properties(Annotations_PencilStroke PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_StraightStrokes Tools/tst_StraightStrokes.cpp)
target_link_libraries(Tools_StraightStrokes PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_StraightStrokes COMMAND Tools_StraightStrokes)
set_tests_properties(Tools_StraightStrokes PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Detection_TextLineSnapper Detection/tst_TextLineSnapper.cpp)
target_link_libraries(Detection_TextLineSnapper PRIVATE snaptray_algorithms Qt6::Test)
add_test(NAME Detection_TextLineSnapper COMMAND Detection_TextLineSnapper)
set_tests_properties(Detection_TextLineSnapper PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_MarkerToolHandler Tools/handlers/tst_MarkerToolHandler.cpp)
target_link_libraries(Tools_MarkerToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_MarkerToolHandler COMMAND Tools_MarkerToolHandler)
set_tests_properties(Tools_MarkerToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_PolylineAnnotation Annotations/tst_PolylineAnnotation.cpp)
target_link_libraries(Annotations_PolylineAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_PolylineAnnotation COMMAND Annotations_PolylineAnnotation)
set_tests_properties(Annotations_PolylineAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationStyle Annotations/tst_AnnotationStyle.cpp)
target_link_libraries(Annotations_AnnotationStyle PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationStyle COMMAND Annotations_AnnotationStyle)
set_tests_properties(Annotations_AnnotationStyle PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationGeometry Annotations/tst_AnnotationGeometry.cpp)
target_link_libraries(Annotations_AnnotationGeometry PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationGeometry COMMAND Annotations_AnnotationGeometry)
set_tests_properties(Annotations_AnnotationGeometry PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationStyleEditor Annotations/tst_AnnotationStyleEditor.cpp)
target_link_libraries(Annotations_AnnotationStyleEditor PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationStyleEditor COMMAND Annotations_AnnotationStyleEditor)
set_tests_properties(Annotations_AnnotationStyleEditor PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_ColorPickOverlay Annotations/tst_ColorPickOverlay.cpp)
target_link_libraries(Annotations_ColorPickOverlay PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_ColorPickOverlay COMMAND Annotations_ColorPickOverlay)
set_tests_properties(Annotations_ColorPickOverlay PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_ArrowBindings Annotations/tst_ArrowBindings.cpp)
target_link_libraries(Annotations_ArrowBindings PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Annotations_ArrowBindings COMMAND Annotations_ArrowBindings)
set_tests_properties(Annotations_ArrowBindings PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationMultiSelection Annotations/tst_AnnotationMultiSelection.cpp)
target_link_libraries(Annotations_AnnotationMultiSelection PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationMultiSelection COMMAND Annotations_AnnotationMultiSelection)
set_tests_properties(Annotations_AnnotationMultiSelection PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationSelectionController Annotations/tst_AnnotationSelectionController.cpp)
target_link_libraries(Annotations_AnnotationSelectionController PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationSelectionController COMMAND Annotations_AnnotationSelectionController)
set_tests_properties(Annotations_AnnotationSelectionController PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_AnnotationLayer Annotations/tst_AnnotationLayer.cpp)
target_link_libraries(Annotations_AnnotationLayer PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationLayer COMMAND Annotations_AnnotationLayer)
set_tests_properties(Annotations_AnnotationLayer PROPERTIES TIMEOUT 60 LABELS "unit")
if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    # The 432 painted-geometry cases take about five minutes with Qt's debug
    # libraries. Keep every pixel/hit-test assertion and allow for slower hosts.
    set_tests_properties(Annotations_AnnotationLayer PROPERTIES TIMEOUT 600 LABELS "unit;slow")
endif()

add_executable(Annotations_AnnotationContext Annotations/tst_AnnotationContext.cpp)
target_link_libraries(Annotations_AnnotationContext PRIVATE snaptray_ui Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_AnnotationContext COMMAND Annotations_AnnotationContext)
set_tests_properties(Annotations_AnnotationContext PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_TextBoxAnnotation Annotations/tst_TextBoxAnnotation.cpp)
target_link_libraries(Annotations_TextBoxAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_TextBoxAnnotation COMMAND Annotations_TextBoxAnnotation)
set_tests_properties(Annotations_TextBoxAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_StepBadgeAnnotation Annotations/tst_StepBadgeAnnotation.cpp)
target_link_libraries(Annotations_StepBadgeAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_StepBadgeAnnotation COMMAND Annotations_StepBadgeAnnotation)
set_tests_properties(Annotations_StepBadgeAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Annotations_EmojiStickerAnnotation Annotations/tst_EmojiStickerAnnotation.cpp)
target_link_libraries(Annotations_EmojiStickerAnnotation PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Annotations_EmojiStickerAnnotation COMMAND Annotations_EmojiStickerAnnotation)
set_tests_properties(Annotations_EmojiStickerAnnotation PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Tools Tests (link snaptray_ui for tool system)
# ============================================================================

add_executable(Tools_ToolRegistry Tools/tst_ToolRegistry.cpp)
target_link_libraries(Tools_ToolRegistry PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_ToolRegistry COMMAND Tools_ToolRegistry)
set_tests_properties(Tools_ToolRegistry PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_ToolManagerEscape Tools/tst_ToolManagerEscape.cpp)
target_link_libraries(Tools_ToolManagerEscape PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_ToolManagerEscape COMMAND Tools_ToolManagerEscape)
set_tests_properties(Tools_ToolManagerEscape PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_ToolWidthSlot Tools/tst_ToolWidthSlot.cpp)
target_link_libraries(Tools_ToolWidthSlot PRIVATE snaptray_core Qt6::Test)
add_test(NAME Tools_ToolWidthSlot COMMAND Tools_ToolWidthSlot)
set_tests_properties(Tools_ToolWidthSlot PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_ToolManagerWidthRouting Tools/tst_ToolManagerWidthRouting.cpp)
target_link_libraries(Tools_ToolManagerWidthRouting PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_ToolManagerWidthRouting COMMAND Tools_ToolManagerWidthRouting)
set_tests_properties(Tools_ToolManagerWidthRouting PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Tool Handler Tests (link snaptray_ui for tool handlers)
# ============================================================================

add_executable(Tools_PencilToolHandler Tools/handlers/tst_PencilToolHandler.cpp)
target_link_libraries(Tools_PencilToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_PencilToolHandler COMMAND Tools_PencilToolHandler)
set_tests_properties(Tools_PencilToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_ArrowToolHandler Tools/handlers/tst_ArrowToolHandler.cpp)
target_link_libraries(Tools_ArrowToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_ArrowToolHandler COMMAND Tools_ArrowToolHandler)
set_tests_properties(Tools_ArrowToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_PolylineToolHandler Tools/handlers/tst_PolylineToolHandler.cpp)
target_link_libraries(Tools_PolylineToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_PolylineToolHandler COMMAND Tools_PolylineToolHandler)
set_tests_properties(Tools_PolylineToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_ShapeToolHandler Tools/handlers/tst_ShapeToolHandler.cpp)
target_link_libraries(Tools_ShapeToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_ShapeToolHandler COMMAND Tools_ShapeToolHandler)
set_tests_properties(Tools_ShapeToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_EraserToolHandler Tools/handlers/tst_EraserToolHandler.cpp)
target_link_libraries(Tools_EraserToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_EraserToolHandler COMMAND Tools_EraserToolHandler)
set_tests_properties(Tools_EraserToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_EraserHostRouting Tools/tst_EraserHostRouting.cpp)
target_link_libraries(Tools_EraserHostRouting PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
add_test(NAME Tools_EraserHostRouting COMMAND Tools_EraserHostRouting)
set_tests_properties(Tools_EraserHostRouting PROPERTIES TIMEOUT 60 LABELS "unit;integration")

add_executable(Tools_TextToolHandler Tools/handlers/tst_TextToolHandler.cpp)
target_link_libraries(Tools_TextToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_TextToolHandler COMMAND Tools_TextToolHandler)
set_tests_properties(Tools_TextToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_CropDraftModel Tools/tst_CropDraftModel.cpp)
target_link_libraries(Tools_CropDraftModel PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_CropDraftModel COMMAND Tools_CropDraftModel)
set_tests_properties(Tools_CropDraftModel PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_CropToolHandler Tools/handlers/tst_CropToolHandler.cpp)
target_link_libraries(Tools_CropToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_CropToolHandler COMMAND Tools_CropToolHandler)
set_tests_properties(Tools_CropToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_MeasureToolHandler Tools/handlers/tst_MeasureToolHandler.cpp)
target_link_libraries(Tools_MeasureToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_MeasureToolHandler COMMAND Tools_MeasureToolHandler)
set_tests_properties(Tools_MeasureToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_MeasureEdgeScanner Tools/tst_MeasureEdgeScanner.cpp)
target_link_libraries(Tools_MeasureEdgeScanner PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_MeasureEdgeScanner COMMAND Tools_MeasureEdgeScanner)
set_tests_properties(Tools_MeasureEdgeScanner PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Tools_MosaicToolHandler Tools/handlers/tst_MosaicToolHandler.cpp)
target_link_libraries(Tools_MosaicToolHandler PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_MosaicToolHandler COMMAND Tools_MosaicToolHandler)
set_tests_properties(Tools_MosaicToolHandler PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Video Tests (link snaptray_ui for video components)
# ============================================================================

# Video_VideoTimeline removed - VideoTimeline replaced by QML timeline

# ============================================================================
# RecordingManager Tests
# ============================================================================
# Re-enabled: Recording components moved to snaptray_ui library for testability
# Mock classes available in tests/mocks/ for advanced testing scenarios

if(TRUE)  # Enabled

add_executable(RecordingManager_StateMachine RecordingManager/tst_StateMachine.cpp)
target_link_libraries(RecordingManager_StateMachine PRIVATE snaptray_ui snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_StateMachine COMMAND RecordingManager_StateMachine)
set_tests_properties(RecordingManager_StateMachine PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(RecordingManager_Lifecycle RecordingManager/tst_Lifecycle.cpp)
target_link_libraries(RecordingManager_Lifecycle PRIVATE snaptray_ui snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_Lifecycle COMMAND RecordingManager_Lifecycle)
set_tests_properties(RecordingManager_Lifecycle PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(RecordingManager_Startup RecordingManager/tst_Startup.cpp)
if(SNAPTRAY_ENABLE_LINUX_RECORDING)
    target_compile_definitions(RecordingManager_Startup PRIVATE SNAPTRAY_ENABLE_LINUX_RECORDING)
endif()
target_link_libraries(RecordingManager_Startup PRIVATE snaptray_ui snaptray_platform snaptray_qmlplugin Qt6::Test)
target_sources(RecordingManager_Startup PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME RecordingManager_Startup COMMAND RecordingManager_Startup)
set_tests_properties(RecordingManager_Startup PROPERTIES TIMEOUT 120 LABELS "unit")

add_executable(RecordingManager_InitTask RecordingManager/tst_InitTask.cpp)
target_compile_definitions(RecordingManager_InitTask PRIVATE
    CAPTURE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}/src/capture"
)
target_link_libraries(RecordingManager_InitTask PRIVATE snaptray_ui snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_InitTask COMMAND RecordingManager_InitTask)
set_tests_properties(RecordingManager_InitTask PROPERTIES TIMEOUT 60 LABELS "integration")

add_executable(RecordingManager_CaptureDisplayResolver RecordingManager/tst_CaptureDisplayResolver.cpp)
target_compile_definitions(RecordingManager_CaptureDisplayResolver PRIVATE
    CAPTURE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}/src/capture"
)
target_link_libraries(RecordingManager_CaptureDisplayResolver PRIVATE snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_CaptureDisplayResolver COMMAND RecordingManager_CaptureDisplayResolver)
set_tests_properties(RecordingManager_CaptureDisplayResolver PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RegionSizing RecordingManager/tst_RegionSizing.cpp)
target_link_libraries(RecordingManager_RegionSizing PRIVATE snaptray_ui snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_RegionSizing COMMAND RecordingManager_RegionSizing)
set_tests_properties(RecordingManager_RegionSizing PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_ScreenSourceService RecordingManager/tst_ScreenSourceService.cpp)
target_link_libraries(RecordingManager_ScreenSourceService PRIVATE snaptray_ui snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_ScreenSourceService COMMAND RecordingManager_ScreenSourceService)
set_tests_properties(RecordingManager_ScreenSourceService PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_RecordingFileUtils RecordingManager/tst_RecordingFileUtils.cpp)
target_link_libraries(RecordingManager_RecordingFileUtils PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RecordingManager_RecordingFileUtils COMMAND RecordingManager_RecordingFileUtils)
set_tests_properties(RecordingManager_RecordingFileUtils PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RecordingManager_TimestampedPcmMixer
    RecordingManager/tst_TimestampedPcmMixer.cpp)
target_link_libraries(RecordingManager_TimestampedPcmMixer PRIVATE snaptray_platform Qt6::Test)
add_test(NAME RecordingManager_TimestampedPcmMixer
    COMMAND RecordingManager_TimestampedPcmMixer)
set_tests_properties(RecordingManager_TimestampedPcmMixer
    PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(RecordingManager_CoreAudioCaptureEngineSafety
    RecordingManager/tst_CoreAudioCaptureEngineSafety.cpp
)
target_compile_definitions(RecordingManager_CoreAudioCaptureEngineSafety PRIVATE
    CAPTURE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}/src/capture"
)
target_link_libraries(RecordingManager_CoreAudioCaptureEngineSafety PRIVATE Qt6::Test)
add_test(NAME RecordingManager_CoreAudioCaptureEngineSafety
    COMMAND RecordingManager_CoreAudioCaptureEngineSafety)
set_tests_properties(RecordingManager_CoreAudioCaptureEngineSafety
    PROPERTIES TIMEOUT 30 LABELS "unit")

if(APPLE)
add_executable(RecordingManager_CoreAudioRuntime RecordingManager/tst_CoreAudioRuntime.mm)
set_source_files_properties(RecordingManager/tst_CoreAudioRuntime.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(RecordingManager_CoreAudioRuntime PRIVATE snaptray_platform Qt6::Test
    "-framework AVFoundation" "-framework Foundation")
add_test(NAME RecordingManager_CoreAudioRuntime COMMAND RecordingManager_CoreAudioRuntime)
set_tests_properties(RecordingManager_CoreAudioRuntime PROPERTIES TIMEOUT 30 LABELS "unit")

# The macOS cursor probe (#322): image conversion, button mapping, lifecycle.
add_executable(RecordingManager_CursorProbeMac RecordingManager/tst_CursorProbe_mac.mm)
set_source_files_properties(RecordingManager/tst_CursorProbe_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(RecordingManager_CursorProbeMac PRIVATE snaptray_platform Qt6::Test
    "-framework AppKit" "-framework CoreGraphics")
add_test(NAME RecordingManager_CursorProbeMac COMMAND RecordingManager_CursorProbeMac)
set_tests_properties(RecordingManager_CursorProbeMac PROPERTIES TIMEOUT 30 LABELS "unit")

add_executable(RecordingManager_CaptureExclusion RecordingManager/tst_CaptureExclusion.mm)
set_source_files_properties(RecordingManager/tst_CaptureExclusion.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(RecordingManager_CaptureExclusion PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test
    "-framework ScreenCaptureKit" "-framework Cocoa")
target_sources(RecordingManager_CaptureExclusion PRIVATE ${CMAKE_SOURCE_DIR}/resources/resources.qrc)
add_test(NAME RecordingManager_CaptureExclusion COMMAND RecordingManager_CaptureExclusion)
set_tests_properties(RecordingManager_CaptureExclusion PROPERTIES TIMEOUT 60 LABELS "integration")
endif()

add_executable(RecordingManager_CaptureFrameTiming RecordingManager/tst_CaptureFrameTiming.cpp)
target_link_libraries(RecordingManager_CaptureFrameTiming PRIVATE snaptray_core Qt6::Test)
add_test(NAME RecordingManager_CaptureFrameTiming COMMAND RecordingManager_CaptureFrameTiming)
set_tests_properties(RecordingManager_CaptureFrameTiming PROPERTIES TIMEOUT 30 LABELS "unit")

if(WIN32)
add_executable(RecordingManager_DXGICaptureEngineThreadLifecycle
    RecordingManager/tst_DXGICaptureEngineThreadLifecycle_win.cpp
)
target_link_libraries(RecordingManager_DXGICaptureEngineThreadLifecycle PRIVATE
    snaptray_platform
    Qt6::Gui
    Qt6::Test
)
add_test(NAME RecordingManager_DXGICaptureEngineThreadLifecycle
    COMMAND RecordingManager_DXGICaptureEngineThreadLifecycle)
set_tests_properties(RecordingManager_DXGICaptureEngineThreadLifecycle
    PROPERTIES TIMEOUT 120 LABELS "integration")

add_executable(RecordingManager_WindowsGpuCapture
    RecordingManager/tst_WindowsGpuCapture_win.cpp
)
target_link_libraries(RecordingManager_WindowsGpuCapture PRIVATE
    snaptray_platform
    Qt6::Gui
    Qt6::Test
)
add_test(NAME RecordingManager_WindowsGpuCapture
    COMMAND RecordingManager_WindowsGpuCapture)
set_tests_properties(RecordingManager_WindowsGpuCapture
    PROPERTIES TIMEOUT 120 LABELS "integration")

add_executable(RecordingManager_WASAPIAudioCaptureEngineThreadSafety
    RecordingManager/tst_WASAPIAudioCaptureEngineThreadSafety_win.cpp
)
target_link_libraries(RecordingManager_WASAPIAudioCaptureEngineThreadSafety PRIVATE
    snaptray_platform
    Qt6::Test
)
add_test(NAME RecordingManager_WASAPIAudioCaptureEngineThreadSafety
    COMMAND RecordingManager_WASAPIAudioCaptureEngineThreadSafety)
set_tests_properties(RecordingManager_WASAPIAudioCaptureEngineThreadSafety
    PROPERTIES TIMEOUT 30 LABELS "unit")
endif()

endif()  # End of temporarily disabled RecordingManager tests

# ============================================================================
# Beautify Tests (link snaptray_core - settings and renderer live in core)
# ============================================================================

add_executable(Beautify_Settings Beautify/tst_BeautifySettings.cpp)
target_link_libraries(Beautify_Settings PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Beautify_Settings COMMAND Beautify_Settings)
set_tests_properties(Beautify_Settings PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Beautify_Renderer Beautify/tst_BeautifyRenderer.cpp)
target_link_libraries(Beautify_Renderer PRIVATE snaptray_core Qt6::Widgets Qt6::Test)
add_test(NAME Beautify_Renderer COMMAND Beautify_Renderer)
set_tests_properties(Beautify_Renderer PROPERTIES TIMEOUT 60 LABELS "unit")

# ============================================================================
# Update Tests (link snaptray_ui for update components)
# ============================================================================

add_executable(Update_UpdateSettingsManager Update/tst_UpdateSettingsManager.cpp)
target_link_libraries(Update_UpdateSettingsManager PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Update_UpdateSettingsManager COMMAND Update_UpdateSettingsManager)
set_tests_properties(Update_UpdateSettingsManager PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Update_UpdateCoordinator Update/tst_UpdateCoordinator.cpp)
target_link_libraries(Update_UpdateCoordinator PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Update_UpdateCoordinator COMMAND Update_UpdateCoordinator)
set_tests_properties(Update_UpdateCoordinator PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(Update_InstallSourceDetector Update/tst_InstallSourceDetector.cpp)
target_link_libraries(Update_InstallSourceDetector PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Update_InstallSourceDetector COMMAND Update_InstallSourceDetector)
set_tests_properties(Update_InstallSourceDetector PROPERTIES TIMEOUT 60 LABELS "unit")

if(APPLE)
    add_executable(Update_SparkleGentleReminders Update/tst_SparkleGentleReminders.mm)
    target_link_libraries(Update_SparkleGentleReminders PRIVATE snaptray_ui Qt6::Test)
    add_test(NAME Update_SparkleGentleReminders COMMAND Update_SparkleGentleReminders)
    set_tests_properties(Update_SparkleGentleReminders PROPERTIES TIMEOUT 30 LABELS "unit;integration")
endif()

add_test(
    NAME Update_GenerateAppcast
    COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/Update/tst_generate_appcast.py
            ${CMAKE_SOURCE_DIR}/scripts/generate_appcast.py
)
set_tests_properties(Update_GenerateAppcast PROPERTIES TIMEOUT 60 LABELS "unit")

add_test(
    NAME Update_RenderReleaseNotesPage
    COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/Update/tst_render_release_notes_page.py
            ${CMAKE_SOURCE_DIR}/scripts/render_release_notes_page.py
)
set_tests_properties(Update_RenderReleaseNotesPage PROPERTIES TIMEOUT 60 LABELS "unit")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(Update_AppImageUpdateService Update/tst_AppImageUpdateService.cpp)
    target_link_libraries(Update_AppImageUpdateService PRIVATE snaptray_ui snaptray_qmlplugin Qt6::Test)
    add_test(NAME Update_AppImageUpdateService COMMAND Update_AppImageUpdateService)
    set_tests_properties(Update_AppImageUpdateService PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

add_executable(Detection_BoundarySnapIndex Detection/tst_BoundarySnapIndex.cpp)
target_link_libraries(Detection_BoundarySnapIndex PRIVATE snaptray_algorithms Qt6::Test)
add_test(NAME Detection_BoundarySnapIndex COMMAND Detection_BoundarySnapIndex)
set_tests_properties(Detection_BoundarySnapIndex PROPERTIES TIMEOUT 60 LABELS "unit")

add_executable(RegionSelector_BoundarySnap RegionSelector/tst_BoundarySnap.cpp)
target_link_libraries(RegionSelector_BoundarySnap PRIVATE snaptray_ui Qt6::Test)
add_test(NAME RegionSelector_BoundarySnap COMMAND RegionSelector_BoundarySnap)
set_tests_properties(RegionSelector_BoundarySnap PROPERTIES TIMEOUT 60 LABELS "unit")

# Synthetic performance evidence: correctness gates CI; timing is reported.
add_executable(RegionSelector_BoundarySnapBenchmark RegionSelector/benchmark_boundary_snap.cpp)
target_link_libraries(RegionSelector_BoundarySnapBenchmark PRIVATE snaptray_ui)
add_test(NAME RegionSelector_BoundarySnapMetrics
    COMMAND RegionSelector_BoundarySnapBenchmark --report
        "${CMAKE_BINARY_DIR}/boundary-snap-metrics.json")
set_tests_properties(RegionSelector_BoundarySnapMetrics PROPERTIES
    TIMEOUT 30 LABELS "boundary-snap-acceptance;performance"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
set_property(TEST Detection_BoundarySnapIndex RegionSelector_BoundarySnap
    RegionSelector_RegionInputHandler RegionSelector_RegionPainterChrome
    RegionSelector_HistoryReplay RegionSelector_SelectionStateManager
    APPEND PROPERTY LABELS "boundary-snap-acceptance")


# Keep this after all test executable declarations so newly added test targets
# are isolated automatically as well.
add_executable(Tools_AnnotationSnapEngine Tools/tst_AnnotationSnapEngine.cpp)
target_link_libraries(Tools_AnnotationSnapEngine PRIVATE snaptray_ui Qt6::Test)
add_test(NAME Tools_AnnotationSnapEngine COMMAND Tools_AnnotationSnapEngine)
set_tests_properties(Tools_AnnotationSnapEngine PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: SyncCrypto
add_executable(Sync_SyncCrypto Sync/tst_SyncCrypto.cpp)
target_link_libraries(Sync_SyncCrypto PRIVATE snaptray_core Qt6::Test)
add_test(NAME Sync_SyncCrypto COMMAND Sync_SyncCrypto)
set_tests_properties(Sync_SyncCrypto PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: SyncPairing
add_executable(Sync_SyncPairing Sync/tst_SyncPairing.cpp)
target_link_libraries(Sync_SyncPairing PRIVATE snaptray_core Qt6::Test)
add_test(NAME Sync_SyncPairing COMMAND Sync_SyncPairing)
set_tests_properties(Sync_SyncPairing PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: DeviceGroup
add_executable(Sync_DeviceGroup Sync/tst_DeviceGroup.cpp)
target_link_libraries(Sync_DeviceGroup PRIVATE snaptray_core Qt6::Test)
add_test(NAME Sync_DeviceGroup COMMAND Sync_DeviceGroup)
set_tests_properties(Sync_DeviceGroup PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: SyncStore and received file names. Some cases start a service,
# which opens sockets.
add_executable(Sync_SyncStore Sync/tst_SyncStore.cpp)
target_link_libraries(Sync_SyncStore PRIVATE snaptray_core Qt6::Test Qt6::Network)
add_test(NAME Sync_SyncStore COMMAND Sync_SyncStore)
set_tests_properties(Sync_SyncStore PROPERTIES TIMEOUT 60 LABELS "integration")

# Device sync: decoding pictures and thumbnails from other machines
add_executable(Sync_SyncImageCodec Sync/tst_SyncImageCodec.cpp)
target_link_libraries(Sync_SyncImageCodec PRIVATE snaptray_core Qt6::Test)
add_test(NAME Sync_SyncImageCodec COMMAND Sync_SyncImageCodec)
set_tests_properties(Sync_SyncImageCodec PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: DPAPI on Windows and owner-only files on macOS
if(WIN32 OR APPLE)
    add_executable(Sync_PlatformSecretCodec Sync/tst_PlatformSecretCodec.cpp)
    target_link_libraries(Sync_PlatformSecretCodec PRIVATE snaptray_platform snaptray_core Qt6::Test)
    add_test(NAME Sync_PlatformSecretCodec COMMAND Sync_PlatformSecretCodec)
    set_tests_properties(Sync_PlatformSecretCodec PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

# Device sync: opt-in integration test with the Linux Secret Service.
if(SNAPTRAY_USE_LIBSECRET)
    add_executable(Sync_PlatformKeyVault Sync/tst_PlatformKeyVault.cpp)
    target_link_libraries(Sync_PlatformKeyVault PRIVATE snaptray_platform snaptray_core Qt6::Test)
    add_test(NAME Sync_PlatformKeyVault COMMAND Sync_PlatformKeyVault)
    set_tests_properties(Sync_PlatformKeyVault PROPERTIES TIMEOUT 60 LABELS "unit")
endif()

# Device sync: RateLimiter
add_executable(Sync_RateLimiter Sync/tst_RateLimiter.cpp)
target_link_libraries(Sync_RateLimiter PRIVATE snaptray_core Qt6::Test)
add_test(NAME Sync_RateLimiter COMMAND Sync_RateLimiter)
set_tests_properties(Sync_RateLimiter PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: SyncProtocol
add_executable(Sync_SyncProtocol Sync/tst_SyncProtocol.cpp)
target_link_libraries(Sync_SyncProtocol PRIVATE snaptray_core Qt6::Test Qt6::Network)
add_test(NAME Sync_SyncProtocol COMMAND Sync_SyncProtocol)
set_tests_properties(Sync_SyncProtocol PROPERTIES TIMEOUT 60 LABELS "unit")

# Device sync: two services talking over loopback
add_executable(Sync_SyncService Sync/tst_SyncService.cpp)
target_link_libraries(Sync_SyncService PRIVATE snaptray_core Qt6::Test Qt6::Network)
add_test(NAME Sync_SyncService COMMAND Sync_SyncService)
set_tests_properties(Sync_SyncService PROPERTIES TIMEOUT 300 LABELS "integration")

get_property(snaptray_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(snaptray_test_target IN LISTS snaptray_test_targets)
    get_target_property(snaptray_test_target_type ${snaptray_test_target} TYPE)
    if(snaptray_test_target_type STREQUAL "EXECUTABLE")
        target_sources(${snaptray_test_target} PRIVATE
            $<TARGET_OBJECTS:snaptray_test_settings_isolation>
        )
    endif()
endforeach()

# Windows GUI executables otherwise send QtTest diagnostics to the debugger,
# leaving failed CTest jobs with no assertion output in their CI logs.
get_property(snaptray_registered_tests DIRECTORY PROPERTY TESTS)
set_property(TEST ${snaptray_registered_tests} APPEND PROPERTY ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")

# ============================================================================
# CTest Label Summary
# ============================================================================
# Labels:
#   unit        - Fast unit tests (most tests)
#   integration - Tests requiring platform features or external resources
#   slow        - Tests with longer timeouts (120s+)
#
# Run by label:
#   ctest -L unit           # Run all unit tests
#   ctest -L integration    # Run integration tests
#   ctest -L slow           # Run slow tests
#   ctest -LE slow          # Exclude slow tests
# ============================================================================

add_test(NAME Update_AppImageArtifacts
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/Update/tst_appimage_artifacts.py")
set_tests_properties(Update_AppImageArtifacts PROPERTIES TIMEOUT 60 LABELS "unit")

# Group by prefix, since multiple CTest cases can share a single executable.
get_property(snaptray_module_tests DIRECTORY PROPERTY TESTS)
foreach(test_name IN LISTS snaptray_module_tests)
    string(REGEX MATCH "^[A-Za-z0-9]+" module "${test_name}")
    if(NOT TARGET check_build_${module})
        add_custom_target(check_build_${module})
    endif()
endforeach()
foreach(test_target IN LISTS snaptray_test_targets)
    string(REGEX MATCH "^[A-Za-z0-9]+" module "${test_target}")
    get_target_property(target_type ${test_target} TYPE)
    if(target_type STREQUAL "EXECUTABLE" AND TARGET check_build_${module})
        add_dependencies(check_build_${module} ${test_target})
    endif()
endforeach()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_dependencies(check_build_Packaging SnapTray)
elseif(WIN32)
    # The tray menu test shares the application's deployed Qt runtime in bin/.
    add_dependencies(check_build_App SnapTray)
endif()
