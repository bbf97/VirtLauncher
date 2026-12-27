@echo off
setlocal EnableExtensions
set "ROOT=%~dp0.."
set "TESTDIR=%~dp0"
if not exist "%TESTDIR%build" mkdir "%TESTDIR%build"

set "VCVARS="
if defined VSINSTALLDIR if exist "%VSINSTALLDIR%VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%VSINSTALLDIR%VC\Auxiliary\Build\vcvarsall.bat"
if "%VCVARS%"=="" if exist "%VS100COMNTOOLS%..\..\VC\vcvarsall.bat" set "VCVARS=%VS100COMNTOOLS%..\..\VC\vcvarsall.bat"
for /f "usebackq tokens=*" %%i in (`where vcvarsall.bat 2^>nul`) do (
    if not defined VCVARS set "VCVARS=%%i"
)
if not defined VCVARS (
    echo ERROR: vcvarsall.bat not found. Run from a Visual Studio environment.
    exit /b 1
)

(
    echo @echo off
    echo call "%VCVARS%" x86
    echo cd /d "%TESTDIR%build"
    echo cl /nologo /EHsc /O2 /MT /W3 "%TESTDIR%RegistryHiveTest.cpp" /Fe:RegistryHiveTest32.exe /Fo. /link advapi32.lib
    echo if errorlevel 1 exit /b 1
) > "%TESTDIR%_build_test_x86.bat"

(
    echo @echo off
    echo call "%VCVARS%" x64
    echo cd /d "%TESTDIR%build"
    echo cl /nologo /EHsc /O2 /MT /W3 "%TESTDIR%RegistryHiveTest.cpp" /Fe:RegistryHiveTest64.exe /Fo. /link advapi32.lib
    echo if errorlevel 1 exit /b 1
) > "%TESTDIR%_build_test_x64.bat"

echo [1/2] Building x86 test...
cmd /c "%TESTDIR%_build_test_x86.bat"
if errorlevel 1 goto :failed

echo [2/2] Building x64 test...
cmd /c "%TESTDIR%_build_test_x64.bat"
if errorlevel 1 goto :failed

del /q "%TESTDIR%_build_test_x86.bat" "%TESTDIR%_build_test_x64.bat" 2>nul
echo.
echo Test executables created:
echo   %TESTDIR%build\RegistryHiveTest32.exe
echo   %TESTDIR%build\RegistryHiveTest64.exe
exit /b 0

:failed
del /q "%TESTDIR%_build_test_x86.bat" "%TESTDIR%_build_test_x64.bat" 2>nul
echo TEST BUILD FAILED.
exit /b 1
