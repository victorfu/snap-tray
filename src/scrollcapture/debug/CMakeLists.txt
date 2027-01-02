# Only the macOS Debug app links this controller. Other consumers are test fixtures.
add_library(snaptray_scroll_controller STATIC EXCLUDE_FROM_ALL
    AreaGrab.cpp AreaGrab.h AreaMosaic.cpp AreaMosaic.h)
target_include_directories(snaptray_scroll_controller PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(snaptray_scroll_controller PUBLIC snaptray_ui Qt6::Concurrent)
qt_add_resources(snaptray_scroll_controller "area_scroll"
    PREFIX "/scroll" FILES AreaSelect.qml AreaControls.qml AreaFrame.qml)
if(APPLE)
    target_sources(snaptray_scroll_controller PRIVATE AreaSource_mac.mm)
    target_link_libraries(snaptray_scroll_controller PRIVATE "-framework AppKit" "-framework Vision")
    set_source_files_properties(AreaSource_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
