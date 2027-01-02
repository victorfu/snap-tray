# Keep the desktop controller independent of the offline
# review tool, its fixture allowlist or its settings override.
add_library(snaptray_scroll_controller STATIC EXCLUDE_FROM_ALL
    RegionalSequence.cpp RegionalSequence.h
    WindowScrollCapture.h WindowScrollCapture.cpp WindowScrollBackend.h)
target_include_directories(snaptray_scroll_controller PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(snaptray_scroll_controller PUBLIC snaptray_ui Qt6::Concurrent)
if(APPLE OR BUILD_TESTING)
    target_sources(snaptray_scroll_controller PRIVATE AreaGrab.cpp AreaGrab.h AreaMosaic.cpp AreaMosaic.h)
    qt_add_resources(snaptray_scroll_controller "area_scroll"
        PREFIX "/scroll" FILES AreaSelect.qml AreaControls.qml AreaFrame.qml)
endif()
if(APPLE)
    target_sources(snaptray_scroll_controller PRIVATE AreaSource_mac.mm)
    target_link_libraries(snaptray_scroll_controller PRIVATE "-framework Vision")
    set_source_files_properties(AreaSource_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_sources(snaptray_scroll_controller PRIVATE WindowScrollBackend_mac.mm WindowScrollBackend_mac.h)
    target_link_libraries(snaptray_scroll_controller PRIVATE "-framework AppKit")
    set_source_files_properties(WindowScrollBackend_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
elseif(WIN32)
    target_sources(snaptray_scroll_controller PRIVATE WindowScrollBackend_win.cpp)
    target_link_libraries(snaptray_scroll_controller PRIVATE dwmapi)
endif()
qt_add_resources(snaptray_scroll_controller "window_scroll"
    PREFIX "/scroll"
    FILES Select.qml Controls.qml Preview.qml)
