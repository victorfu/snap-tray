# Only Debug executables link this library. Do not pull in the offline
# review tool, its fixture allowlist or its settings override.
add_library(snaptray_scroll_debug STATIC EXCLUDE_FROM_ALL
    WindowScrollCapture.h WindowScrollCapture.cpp WindowScrollBackend.h)
target_compile_definitions(snaptray_scroll_debug PUBLIC SNAPTRAY_DEBUG_SCROLL_CAPTURE)
target_include_directories(snaptray_scroll_debug PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(snaptray_scroll_debug PUBLIC snaptray_ui Qt6::Concurrent)
if(APPLE)
    target_sources(snaptray_scroll_debug PRIVATE WindowScrollBackend_mac.mm WindowScrollBackend_mac.h)
    target_link_libraries(snaptray_scroll_debug PRIVATE "-framework AppKit")
    set_source_files_properties(WindowScrollBackend_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
elseif(WIN32)
    target_sources(snaptray_scroll_debug PRIVATE WindowScrollBackend_win.cpp)
    target_link_libraries(snaptray_scroll_debug PRIVATE dwmapi)
endif()
qt_add_resources(snaptray_scroll_debug "window_scroll"
    PREFIX "/scroll"
    FILES Select.qml Controls.qml Preview.qml)
