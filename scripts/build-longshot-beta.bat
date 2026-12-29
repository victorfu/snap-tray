@echo off
setlocal
set "VSLANG=1033"
if not defined CMAKE_BUILD_PARALLEL_LEVEL set "CMAKE_BUILD_PARALLEL_LEVEL=8"
cd /d "%~dp0.." || exit /b 1
call scripts\setup-msvc.bat || exit /b 1
call scripts\detect-qt.bat || exit /b 1
rem Use an isolated cache so a normal Release build never inherits the beta switch.
set "BETA_DIR=build\longshot-beta"
cmake -S . -B "%BETA_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON ^
    "-DCMAKE_PREFIX_PATH=%QT_PATH%" -DSNAPTRAY_WINDOWS_LONGSHOT_BETA=ON %*
if errorlevel 1 exit /b 1
cmake --build "%BETA_DIR%" --target SnapTray App_MainApplicationTrayMenu Hotkey_HotkeyManager Platform_Capabilities ScrollCapture_WinScrollGeometry RegionSelector_RegionExportManager Settings_SettingsStorageLocation
if errorlevel 1 exit /b 1
cmake "-DSNAPTRAY_BUILD_DIR=%BETA_DIR%" -DSNAPTRAY_BUILD_TYPE=Release -DSNAPTRAY_WINDOWS_LONGSHOT_BETA=ON -P scripts\deploy-windows-qt.cmake
exit /b %errorlevel%
