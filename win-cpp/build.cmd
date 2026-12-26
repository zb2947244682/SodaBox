@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%v"
if not defined VSROOT exit /b 1
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
set "PATH=%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
set "TARGET="
if /i "%~1"=="core" set "TARGET=SodaBox"
if /i "%~1"=="gba" set "TARGET=RapidGBA"
if /i "%~1"=="arcade" set "TARGET=RapidGBA"
if /i "%~1"=="arcade-test" set "TARGET=arcade_checks"
if not defined TARGET (
    echo Usage: build.cmd core ^| arcade ^| gba ^| arcade-test [output-dir]
    echo   Output goes to E:\Soda by default; pass a second argument to override.
    exit /b 2
)
if "%TARGET%"=="SodaBox" powershell.exe -NoProfile -ExecutionPolicy Bypass -File video-deps.ps1 || exit /b 1
set "OUTARG="
if not "%~2"=="" set "OUTARG=-DSODA_OUTPUT_DIR=%~2"
cmake -P version.cmake || exit /b 1
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl %OUTARG% || exit /b 1
if "%TARGET%"=="SodaBox" set "TARGET=package_core"
cmake --build build --target %TARGET% || exit /b 1
if "%TARGET%"=="arcade_checks" ctest --test-dir build -R "^arcade_library$" --output-on-failure || exit /b 1
exit /b 0
