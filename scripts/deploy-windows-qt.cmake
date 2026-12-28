cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED SNAPTRAY_BUILD_DIR OR NOT DEFINED SNAPTRAY_BUILD_TYPE OR "$ENV{QT_PATH}" STREQUAL "")
    message(FATAL_ERROR "Build directory, build type and QT_PATH are required")
endif()

get_filename_component(build_dir "${SNAPTRAY_BUILD_DIR}" ABSOLUTE)
get_filename_component(qt_prefix "$ENV{QT_PATH}" REALPATH)
set(suffix "")
set(app_name SnapTray)
if(SNAPTRAY_WINDOWS_LONGSHOT_BETA)
    set(app_name SnapTray-Longshot-Beta)
endif()
if(SNAPTRAY_BUILD_TYPE STREQUAL "Debug")
    set(app_name SnapTray-Debug)
    if(EXISTS "${qt_prefix}/bin/Qt6Cored.dll")
        set(suffix d)
    endif()
endif()
set(executable "${build_dir}/bin/${app_name}.exe")
if(NOT EXISTS "${executable}")
    message(FATAL_ERROR "Built application not found: ${executable}")
endif()

set(pending "${build_dir}/.qt-deploy-pending")
set(needs_deploy FALSE)
if(EXISTS "${pending}")
    set(needs_deploy TRUE)
endif()
foreach(module Core Gui Widgets Qml Quick QuickWidgets)
    if(NOT EXISTS "${build_dir}/bin/Qt6${module}${suffix}.dll")
        set(needs_deploy TRUE)
    endif()
endforeach()
set(required_plugins "imageformats/qwebp${suffix}.dll" "imageformats/qtiff${suffix}.dll")
foreach(required IN LISTS required_plugins)
    if(NOT EXISTS "${build_dir}/bin/${required}")
        set(needs_deploy TRUE)
    endif()
endforeach()
foreach(required "platforms/qwindows${suffix}.dll" "qml/QtQuick/Layouts" "qml/QtQuick/Controls/Basic")
    if(NOT EXISTS "${build_dir}/bin/${required}")
        set(needs_deploy TRUE)
    endif()
endforeach()

if(needs_deploy)
    # A partial copy can satisfy the file checks even if deployment later fails.
    file(WRITE "${pending}" "${qt_prefix}\n")
    set(deployer "${qt_prefix}/bin/windeployqt.exe")
    if(NOT EXISTS "${deployer}")
        message(FATAL_ERROR "Qt deployment tool not found: ${deployer}")
    endif()
    message(STATUS "Deploying Qt runtime from ${qt_prefix}")
    # Let windeployqt infer the actual linkage, including release-only Qt SDKs.
    execute_process(COMMAND "${deployer}" --force
        --qmldir "${CMAKE_CURRENT_LIST_DIR}/../src/qml" --qmlimport "${build_dir}" "${executable}"
        RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Qt deployment failed (${result}); pending deployment will be retried")
    endif()
    foreach(required IN LISTS required_plugins)
        if(NOT EXISTS "${build_dir}/bin/${required}")
            message(FATAL_ERROR "Missing ${required}; install Qt Image Formats (qtimageformats) for ${qt_prefix}")
        endif()
    endforeach()
    file(REMOVE "${pending}")
endif()

# windeployqt scans the application, which does not link Qt Test. Keep test
# executables on the selected SDK too when an older DLL is already deployed.
set(qt_test_runtime "${qt_prefix}/bin/Qt6Test${suffix}.dll")
if(EXISTS "${qt_test_runtime}")
    configure_file("${qt_test_runtime}" "${build_dir}/bin/Qt6Test${suffix}.dll" COPYONLY)
endif()

# Several GUI tests explicitly select offscreen. windeployqt only deploys the
# application's windows platform plugin, and its relocated Qt Core searches
# beside the executable rather than the SDK. Refresh this test plugin as well.
set(qt_offscreen_plugin "${qt_prefix}/plugins/platforms/qoffscreen${suffix}.dll")
if(EXISTS "${qt_offscreen_plugin}")
    configure_file("${qt_offscreen_plugin}"
        "${build_dir}/bin/platforms/qoffscreen${suffix}.dll" COPYONLY)
endif()
