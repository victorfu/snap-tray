# This target lives exclusively under BUILD_TESTING. No review resources,
# settings overrides or capture entry points are linked into the product.
add_library(scroll_review_ui STATIC ReviewModel.cpp ReviewImage.cpp)
target_include_directories(scroll_review_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(scroll_review_ui PUBLIC snaptray_ui snaptray_qmlplugin Qt6::QuickControls2 Qt6::Concurrent)
qt_add_resources(scroll_review_ui "scroll_review"
    PREFIX "/review"
    FILES ScrollReview.qml
)
qt_add_resources(scroll_review_ui "review_brand"
    PREFIX "/review"
    BASE "${CMAKE_SOURCE_DIR}/resources/icons"
    FILES "${CMAKE_SOURCE_DIR}/resources/icons/snaptray.png"
)
add_executable(SnapTrayScrollReview main.cpp ../../tests/TestSettingsIsolation.cpp)
target_link_libraries(SnapTrayScrollReview PRIVATE scroll_review_ui)
