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
cmake --build build --parallel 8 --target App_MainApplicationTrayMenu PinWindow_PinHoverBar ^
    ScrollCapture_MacScrollPosition ScrollCapture_ScrollCaptureSession ScrollCapture_ScrollContentAssembler ^
    RegionSelector_RegionExportManager RegionSelector_RegionPainterChrome RegionSelector_RegionInputHandler || exit /b 1

node scripts\capture-perf.mjs --self-test || exit /b 1
call :check ScrollCapture_MacScrollPosition pointerParkingOutsideCrop || exit /b 1
call :check ScrollCapture_ScrollCaptureSession recheckUsesNoAdditionalInput restartRequiresStableTopAndSharesLimit || exit /b 1
call :check RegionSelector_RegionPainterChrome testFrozenFrameKeepsNativePixels || exit /b 1
call :check RegionSelector_RegionExportManager fractionalCropAcrossScreenMidpoint fractionalSelectionUsesActualPixels || exit /b 1
call :check RegionSelector_RegionInputHandler testDetectedWindowClickDefersSelectionUntilRealDrag testDetectedWindowRealDragClearsDetectionAndStartsSelection || exit /b 1
call :check PinWindow_PinHoverBar followsPin keepsItsHeightWhenTheWindowWasResized || exit /b 1
ctest --test-dir build --no-tests=error -R "^PinWindow_HoverBarAcrossScreens$" --output-on-failure || exit /b 1
ctest --test-dir build --no-tests=error -R "^App_RegionHotkeyAcrossScreens$" --output-on-failure || exit /b 1

set "assembler="
set "controller="
if "%~1"=="--stress" (
    set "QTEST_FUNCTION_TIMEOUT=2400000"
    set "SNAPTRAY_SCROLL_STRESS=1"
    set "SNAPTRAY_SCROLL_TEST_MEMORY=3"
    set "assembler=repeatedLongPage"
    set "controller=scrollCaptureRepeatedMemory"
)
call :check ScrollCapture_ScrollContentAssembler respectsPixelBudget incrementalBoundedReplay rejectsRepeatingContentWithoutUniqueEvidence rejectsInvalidOrBlankInput rejectsCroppingScrollingTextAroundAnOcclusion %assembler% || exit /b 1
call :check App_MainApplicationTrayMenu scrollCaptureStaticBands scrollCaptureRejectsFloatingButtonInsideOverlap scrollCaptureKeepsVerifiedSegment %controller% || exit /b 1
exit /b 0

:check
echo Checking %1
build\bin\%* -o build/offline-%1.txt,txt
if errorlevel 1 (
    type build\offline-%1.txt
    exit /b 1
)
findstr /C:"SCROLL_MEMORY" /C:"SCROLL_TEST_MEMORY" /C:"Totals:" build\offline-%1.txt
findstr /C:" 0 failed, 0 skipped," build\offline-%1.txt >nul || exit /b 1
exit /b 0

:usage
echo Usage: scripts\test-capture-offline.bat [--stress]
exit /b 1
