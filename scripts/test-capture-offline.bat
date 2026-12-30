@echo off
setlocal
set "VSLANG=1033"
cd /d "%~dp0.." || exit /b 1
if not "%~2"=="" goto usage
if not "%~1"=="" if not "%~1"=="--stress" goto usage
call scripts\setup-msvc.bat || exit /b 1
call scripts\detect-qt.bat || exit /b 1
set "PATH=%QT_PATH%\bin;%PATH%"
set "QT_QPA_PLATFORM=offscreen"
set "QT_QUICK_BACKEND=software"
cmake -DSNAPTRAY_BUILD_DIR=build -DSNAPTRAY_BUILD_TYPE=Debug -DSNAPTRAY_REQUIRE_TESTS=ON -P scripts\configure-windows.cmake || exit /b 1
cmake --build build --parallel 8 --target SnapTray App_MainApplicationTrayMenu PinWindow_PinHoverBar ^
    ScrollCapture_MacScrollPosition ScrollCapture_ScrollCaptureSession ScrollCapture_ScrollContentAssembler ^
    RegionSelector_RegionExportManager RegionSelector_RegionPainterChrome RegionSelector_RegionInputHandler || exit /b 1

cmake -DSNAPTRAY_BUILD_DIR=build -DSNAPTRAY_BUILD_TYPE=Debug -P scripts\deploy-windows-qt.cmake || exit /b 1
node scripts\capture-perf.mjs --self-test || exit /b 1
ctest --test-dir build --no-tests=error -R "^PinWindow_HoverBarAcrossScreens$" --output-on-failure || exit /b 1
ctest --test-dir build --no-tests=error -R "^App_RegionHotkeyAcrossScreens$" --output-on-failure || exit /b 1

set "stress=OFF"
if "%~1"=="--stress" set "stress=ON"
cmake -DSTRESS=%stress% -P build\capture-offline-Debug.cmake || exit /b 1
exit /b 0

:usage
echo Usage: scripts\test-capture-offline.bat [--stress]
exit /b 1
