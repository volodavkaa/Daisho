@echo off
setlocal
cd /d "%~dp0.."
if not exist build\temp mkdir build\temp
set "TEMP=%CD%\build\temp"
set "TMP=%TEMP%"
set "VSCMD_SKIP_SENDTELEMETRY=1"
if not defined VSROOT set "VSROOT=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set "out=build\Daisho\NG"
if /i "%~1"=="test" (
    set "out=build\Daisho\test"
    goto test
)
if not defined SPDLOG_ROOT exit /b 2
if not defined WJ_SDK exit /b 2
if not exist "%out%" mkdir "%out%"
set "spd=%WJ_SDK%\build\spdlog\Release\spdlog.lib"
set "base=/nologo /O2 /std:c++latest /EHsc /MT /utf-8 /permissive- /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN"
set "flags=%base% /DWIN32 /D_WINDOWS /DWINVER=0x0601 /D_WIN32_WINNT=0x0601 /DENABLE_SKYRIM_SE=1 /DENABLE_SKYRIM_AE=1 /DHAS_SKYRIM_MULTI_TARGETING=1 /DSPDLOG_COMPILED_LIB"
if /i "%~1"=="sdk" goto sdk
if /i "%~1"=="lib" goto lib
if /i "%~1"=="runtimes" goto runtimes
if "%~1"=="" goto dll
if /i "%~1"=="core" goto dll
echo Usage: compile_daisho.cmd sdk ^| core ^| test ^| runtimes [AddressLibraryDir]
exit /b 2
:dll
if not exist "%spd%" exit /b 2
if not exist "%out%\CommonLibSSE.lib" (
    call "%~f0" sdk || exit /b 1
)
cl %base% /c /Fo:%out%\Pairs.obj src\Pairs.cpp || exit /b 1
cl %flags% /I"%out%\sdk\include" /I"%SPDLOG_ROOT%\include" /Fo:%out%\Plugin.obj /LD src\Plugin.cpp %out%\Pairs.obj /link /OUT:%out%\Daisho.dll /IMPLIB:%out%\Daisho.lib /OPT:REF /OPT:ICF "%out%\CommonLibSSE.lib" "%spd%" Advapi32.lib D3D11.lib d3dcompiler.lib Dbghelp.lib DXGI.lib Ole32.lib Version.lib user32.lib shell32.lib windowsapp.lib || exit /b 1
dumpbin /exports %out%\Daisho.dll | findstr SKSEPlugin
exit /b
:runtimes
if not exist "%out%\CommonLibSSE.lib" exit /b 2
cl %flags% /DENABLE_COMMONLIBSSE_TESTING /I"%out%\sdk\include" /I"%SPDLOG_ROOT%\include" /Fo:%out%\Runtimes.obj /Fe:%out%\Runtimes.exe tests\Runtimes.cpp /link /OPT:REF "%out%\CommonLibSSE.lib" "%spd%" Advapi32.lib D3D11.lib d3dcompiler.lib Dbghelp.lib DXGI.lib Ole32.lib Version.lib user32.lib shell32.lib || exit /b 1
%out%\Runtimes.exe %2
exit /b %ERRORLEVEL%
:sdk
if not exist build\Daisho\NG\obj mkdir build\Daisho\NG\obj
xcopy /q /s /i /y "%WJ_SDK%\vendor\CommonLibSSE\include" build\Daisho\NG\sdk\include >nul || exit /b 1
xcopy /q /s /i /y "%WJ_SDK%\vendor\CommonLibSSE\src" build\Daisho\NG\sdk\src >nul || exit /b 1
set "flags=%flags% /c /Gy /Ibuild\Daisho\NG\sdk\include /I"%SPDLOG_ROOT%\include" /Fpbuild\Daisho\NG\sdk.pch /FISKSE/Impl/PCH.h /wd4624"
cl %flags% /YcSKSE/Impl/PCH.h /Fobuild\Daisho\NG\obj\PCH.obj build\Daisho\NG\sdk\src\SKSE\Impl\PCH.cpp || exit /b 1
set "flags=%flags% /YuSKSE/Impl/PCH.h"
cl %flags% /Fobuild\Daisho\NG\obj\W32Version.obj build\Daisho\NG\sdk\src\REX\W32\VERSION.cpp || exit /b 1
powershell.exe -NoProfile -NonInteractive -Command "Get-ChildItem build\Daisho\NG\sdk\src -Recurse -Filter *.cpp | Where-Object { $_.Name -ne 'PCH.cpp' -and $_.FullName -notlike '*\REX\W32\VERSION.cpp' } | ForEach-Object { $_.FullName.Substring($PWD.Path.Length + 1) } | Set-Content -Encoding ASCII build\Daisho\NG\sources.rsp" || exit /b 1
cl %flags% /MP6 /Fobuild\Daisho\NG\obj\ @build\Daisho\NG\sources.rsp >build\Daisho\NG\sdk.log || exit /b 1
:lib
lib /nologo /OUT:build\Daisho\NG\CommonLibSSE.lib build\Daisho\NG\obj\*.obj || exit /b 1
exit /b 0
:test
if not exist "%out%" mkdir "%out%"
cl /nologo /std:c++latest /EHsc /MD /utf-8 /permissive- /Fo:%out%\ /Fe:%out%\PairsTests.exe tests\Registry.cpp src\Pairs.cpp /link windowsapp.lib || exit /b 1
%out%\PairsTests.exe || exit /b 1
