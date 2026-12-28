@echo off
setlocal
cd /d "%~dp0..\.." || exit /b 1
call scripts\setup-msvc.bat || exit /b 1
call scripts\detect-qt.bat || exit /b 1
set "BUILD=%CD%\build\longshot-beta"
set "BINARY=SnapTray-Longshot-Beta.exe"
set "STAGE=%BUILD%\stage-%RANDOM%-%RANDOM%"
set "ISCC=%ProgramFiles(x86)%\Inno Setup 6\ISCC.exe"
if not exist "%ISCC%" (
    echo Install Inno Setup 6 to build the internal installer.
    exit /b 1
)
if not exist "%BUILD%\bin\%BINARY%" (
    echo Run scripts\build-longshot-beta.bat first.
    exit /b 1
)
mkdir "%STAGE%" || exit /b 1
copy "%BUILD%\bin\%BINARY%" "%STAGE%\" >nul || exit /b 1
copy packaging\windows\license.txt "%STAGE%\" >nul || exit /b 1
copy docs\developer\longshot-beta.md "%STAGE%\Longshot.md" >nul || exit /b 1
rem Deploy the runtime app-local, without an elevated machine-wide install.
for /d %%C in ("%VCToolsRedistDir%x64\Microsoft.VC*.CRT") do copy "%%C\*.dll" "%STAGE%\" >nul
if not exist "%STAGE%\vcruntime140_1.dll" exit /b 1
"%QT_PATH%\bin\windeployqt.exe" --release --no-compiler-runtime --no-translations --qmldir "%CD%\src\qml" --qmlimport "%BUILD%" "%STAGE%\%BINARY%"
if errorlevel 1 exit /b 1
for %%P in (imageformats\qwebp.dll imageformats\qtiff.dll platforms\qwindows.dll qml\QtQuick\Controls\Basic\qmldir) do (
    if not exist "%STAGE%\%%P" exit /b 1
)
"%ISCC%" "/DStage=%STAGE%" "/DDestination=%BUILD%\installer" packaging\windows\longshot-beta.iss
exit /b %errorlevel%
