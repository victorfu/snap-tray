# Only Debug executables link this library. Do not pull in the offline
# review tool, its fixture allowlist or its settings override.
add_library(snaptray_scroll_debug STATIC EXCLUDE_FROM_ALL
    ManualScrollCapture.h ManualScrollCapture.cpp ScrollTarget_mac.mm)
target_compile_definitions(snaptray_scroll_debug PUBLIC SNAPTRAY_DEBUG_SCROLL_CAPTURE)
target_include_directories(snaptray_scroll_debug PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(snaptray_scroll_debug PUBLIC snaptray_ui Qt6::Concurrent PRIVATE "-framework AppKit")
set_source_files_properties(ScrollTarget_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
qt_add_resources(snaptray_scroll_debug "manual_scroll"
    PREFIX "/scroll"
    FILES Select.qml Controls.qml Preview.qml)
