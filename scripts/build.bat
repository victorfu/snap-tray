@echo off
REM Build debug version of SnapTray (without running)

setlocal enabledelayedexpansion
set "VSLANG=1033"
if not defined CMAKE_BUILD_PARALLEL_LEVEL set "CMAKE_BUILD_PARALLEL_LEVEL=8"

set "SCRIPT_DIR=%~dp0"
set "PROJECT_DIR=%SCRIPT_DIR%.."
set "BUILD_DIR=%PROJECT_DIR%\build"
set "BIN_DIR=%BUILD_DIR%\bin"
set "EXE_PATH=%BIN_DIR%\SnapTray-Debug.exe"

cd /d "%PROJECT_DIR%"

REM Load compiler headers and libraries even when using an existing CMake cache.
call "%SCRIPT_DIR%setup-msvc.bat"
if errorlevel 1 exit /b 1

REM Detect the supported Qt installation (or preserve an explicit QT_PATH).
call "%SCRIPT_DIR%detect-qt.bat"
if errorlevel 1 exit /b 1

echo Using Qt from: %QT_PATH%
echo.

REM Configure if needed, including stale Qt package caches.
set "BUILD_TARGET=SnapTray"
set "REQUIRE_TESTS=OFF"
if "%~1"=="--all" (
    set "BUILD_TARGET=all"
    set "REQUIRE_TESTS=ON"
) else if not "%~1"=="" goto usage
if not "%~2"=="" goto usage
cmake "-DSNAPTRAY_BUILD_DIR=%BUILD_DIR%" -DSNAPTRAY_BUILD_TYPE=Debug -DSNAPTRAY_REQUIRE_TESTS=%REQUIRE_TESTS% -P "%SCRIPT_DIR%configure-windows.cmake"
if errorlevel 1 exit /b 1

echo Building target: %BUILD_TARGET%
cmake --build build --target %BUILD_TARGET%
if %ERRORLEVEL% neq 0 (
    echo.
    echo Build failed with error code %ERRORLEVEL%
    exit /b %ERRORLEVEL%
)

REM Deploy matching Qt dependencies for the app.
cmake "-DSNAPTRAY_BUILD_DIR=%BUILD_DIR%" -DSNAPTRAY_BUILD_TYPE=Debug -P "%SCRIPT_DIR%deploy-windows-qt.cmake"
if errorlevel 1 exit /b 1

echo.
echo Build complete: %EXE_PATH%
exit /b 0

:usage
echo Usage: build.bat [--all] 1>&2
exit /b 2
