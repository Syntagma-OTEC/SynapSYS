@echo off
rem Builds, tests and packages the Windows installer into dist\ with MSVC (the windows-msvc-release preset).
rem Needs CMAKE_PREFIX_PATH (Qt for MSVC), SODIUM_ROOT_DIR and PROTOC set, and cargo, git, LLVM and NSIS on the machine.
rem   packaging\windows\build-release.cmd [VERSION]      (the project's version if left out)

setlocal
cd /d "%~dp0..\.."
set "BUILD=%CD%\build\windows-msvc-release"

for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >NUL || exit /b 1
if not defined LIBCLANG_PATH set "LIBCLANG_PATH=%VCINSTALLDIR%Tools\Llvm\x64\bin"

cmake --preset windows-msvc-release -DSYNAPSYS_BUILD_TESTS=ON -DENABLE_LTO=OFF || exit /b 1
cmake --build --preset windows-msvc-release || exit /b 1
cmake --build --preset windows-msvc-release --target windeployqt || exit /b 1

rem The tests find Qt and its plugins in its own folder and libsodium and LiveKit beside the application.
set "PATH=%CMAKE_PREFIX_PATH%\bin;%BUILD%;%PATH%"
set "QT_PLUGIN_PATH=%CMAKE_PREFIX_PATH%\plugins"
rem The offscreen platform has no fonts of its own on Windows.
set "QT_QPA_FONTDIR=%WINDIR%\Fonts"
set "QT_QPA_PLATFORM=offscreen"
ctest --test-dir "%BUILD%" -LE "protocol|uishots|e2e" --output-on-failure -j %NUMBER_OF_PROCESSORS% || exit /b 1
set "QT_QPA_PLATFORM="

cd /d "%BUILD%" || exit /b 1
del /q SynapSYS-*-win64.exe 2>NUL
cpack -G NSIS || exit /b 1
cd /d "%~dp0..\.."

if exist dist rmdir /s /q dist
mkdir dist
for %%f in ("%BUILD%\SynapSYS-*-win64.exe") do (
    if "%~1"=="" (copy "%%f" dist\ >NUL) else (copy "%%f" "dist\SynapSYS-%~1-win64.exe" >NUL)
)
dir /b dist
