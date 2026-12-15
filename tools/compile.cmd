@echo off
setlocal
cd /d "%~dp0.."
if not exist build\temp mkdir build\temp
set "TEMP=%CD%\build\temp"
set "TMP=%TEMP%"
set "VSCMD_SKIP_SENDTELEMETRY=1"
if not defined VSROOT set "VSROOT=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W4 /Fo:build\Controller.obj /Fe:build\ControllerTests.exe tests\Controller.cpp || exit /b 1
build\ControllerTests.exe || exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W4 /Fo:build\Recovery.obj /Fe:build\RecoveryTests.exe tests\Recovery.cpp || exit /b 1
build\RecoveryTests.exe || exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W4 /Fo:build\Session.obj /Fe:build\SessionTests.exe tests\Session.cpp || exit /b 1
build\SessionTests.exe || exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W4 /Fo:build\Scabbards.obj /Fe:build\ScabbardTests.exe tests\Scabbards.cpp || exit /b 1
build\ScabbardTests.exe || exit /b 1
cl /nologo /std:c++20 /EHsc /utf-8 /W4 /Fo:build\DrawSync.obj /Fe:build\DrawSyncTests.exe tests\DrawSync.cpp || exit /b 1
build\DrawSyncTests.exe || exit /b 1
for %%T in (GlideCadence BackCatch BackReturn MotionLog Diagnostics) do (
    cl /nologo /std:c++latest /O2 /EHsc /utf-8 /permissive- /Fo:build\%%T.obj /Fe:build\%%T.exe tests\%%T.cpp || exit /b 1
    build\%%T.exe || exit /b 1
)
call tools\compile_daisho.cmd test || exit /b 1
if /i "%~1"=="test" exit /b 0
tools\compile_daisho.cmd core
