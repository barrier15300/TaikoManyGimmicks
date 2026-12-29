@echo off
rem Builds the game from any command prompt. Visual Studio must be installed, but does not need to be open.
rem
rem   build_tmg.bat [release|debug] [options for "cmake --preset"]
rem
rem   build_tmg.bat                          x64\Release\TaikoManyGimmicks.exe
rem   build_tmg.bat debug                    x64\Debug\TaikoManyGimmicks.exe
rem   build_tmg.bat release -DTMG_TESTS=ON   with an option of CMakeLists.txt
rem
rem It builds in the same folders as Visual Studio does (out\build\windows-release and windows-debug).
rem The game is 64-bit only. The usual developer prompt of Visual Studio compiles for 32-bit, so this script always selects 64-bit.
setlocal
cd /d "%~dp0"

set "PRESET=windows-release"
set "OUTPUT=x64\Release"
set "OPTIONS=%*"
if /i "%~1"=="release" for /f "tokens=1,*" %%a in ("%*") do set "OPTIONS=%%b"
if /i "%~1"=="debug" for /f "tokens=1,*" %%a in ("%*") do set "OPTIONS=%%b"
if /i "%~1"=="debug" set "PRESET=windows-debug"
if /i "%~1"=="debug" set "OUTPUT=x64\Debug"

rem Visual Studio (the newest one that has the C++ tools)
set "PATH=%PATH%;%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
set "VS="
for /f "usebackq delims=" %%i in (`vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Visual Studio with the "Desktop development with C++" workload was not found.
if not defined VS exit /b 1
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x64" call "%VS%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo || exit /b 1

rem CMake and Ninja of Visual Studio (another CMake in PATH would make Visual Studio configure again, and the other way round)
set "TOOLS=%VSINSTALLDIR%Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%TOOLS%\CMake\bin;%TOOLS%\Ninja;%PATH%"

rem CMake keeps the compiler it found first. Start again if that was the 32-bit one
set "FRESH="
findstr /s /m /c:"/x86/cl.exe" "out\build\%PRESET%\CMakeFiles\CMakeCXXCompiler.cmake" >nul 2>nul && set "FRESH=--fresh"

rem ("if errorlevel 1" would miss the negative exit code of a failed link)
cmake --preset %PRESET% %FRESH% %OPTIONS% || exit /b 1
cmake --build --preset %PRESET% || exit /b 1
echo.
echo Built %OUTPUT%\TaikoManyGimmicks.exe
