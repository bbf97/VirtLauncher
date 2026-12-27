@echo off
setlocal EnableExtensions
set "ROOT=%~dp0.."
set "TESTDIR=%~dp0"
set "BIN=%TESTDIR%build"
set "HOOK=%ROOT%build"
if not exist "%BIN%\RegistryHiveTest32.exe" (
    echo ERROR: Run BUILD_TESTS.bat first.
    exit /b 1
)
if not exist "%HOOK%\VirtHook32.dll" (
    echo ERROR: Build VirtHook32.dll and VirtHook64.dll first with the repository BUILD.bat.
    exit /b 1
)

set "TEST_ID=VHK_%RANDOM%_%RANDOM%_%RANDOM%"
echo Test ID: %TEST_ID%
echo.

call :run_arch 32
if errorlevel 1 exit /b 1
call :run_arch 64
if errorlevel 1 exit /b 1

echo.
echo Checking that no test keys leaked into the real registry...
call :check_real
if errorlevel 1 exit /b 1

echo.
echo ALL APPKEY TESTS PASSED.
net session >nul 2>&1
if errorlevel 1 (
    echo MOUNT tests skipped: run this script elevated to test the administrator MOUNT mode.
    exit /b 0
)

echo.
echo Running explicit MOUNT tests as administrator...
call :run_mount 32
if errorlevel 1 exit /b 1
call :run_mount 64
if errorlevel 1 exit /b 1
echo.
echo ALL APPKEY AND MOUNT TESTS PASSED.
exit /b 0

:run_arch
set "ARCH=%~1"
if "%ARCH%"=="32" (
    set "EXE=%BIN%\RegistryHiveTest32.exe"
    set "DLL=%HOOK%\VirtHook32.dll"
) else (
    set "EXE=%BIN%\RegistryHiveTest64.exe"
    set "DLL=%HOOK%\VirtHook64.dll"
)
set "HIVE=%TEMP%\VirtHook_%TEST_ID%_x%ARCH%_appkey.hiv"
echo [x%ARCH%] APPKEY write...
"%EXE%" "%DLL%" "%HIVE%" appkey write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [x%ARCH%] APPKEY verify after process restart...
"%EXE%" "%DLL%" "%HIVE%" appkey verify "%TEST_ID%"
if errorlevel 1 exit /b 1
exit /b 0

:run_mount
set "ARCH=%~1"
if "%ARCH%"=="32" (
    set "EXE=%BIN%\RegistryHiveTest32.exe"
    set "DLL=%HOOK%\VirtHook32.dll"
) else (
    set "EXE=%BIN%\RegistryHiveTest64.exe"
    set "DLL=%HOOK%\VirtHook64.dll"
)
set "HIVE=%TEMP%\VirtHook_%TEST_ID%_x%ARCH%_mount.hiv"
echo [x%ARCH%] MOUNT write...
"%EXE%" "%DLL%" "%HIVE%" mount write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [x%ARCH%] MOUNT verify after process restart...
"%EXE%" "%DLL%" "%HIVE%" mount verify "%TEST_ID%"
if errorlevel 1 exit /b 1
exit /b 0

:check_real
for %%V in (32 64) do (
    reg query "HKCU\Software\VirtHookRegression\%TEST_ID%" /reg:%%V >nul 2>&1
    if not errorlevel 1 (
        echo ERROR: HKCU test data leaked into real registry view %%V.
        exit /b 1
    )
    reg query "HKLM\Software\VirtHookRegression\%TEST_ID%" /reg:%%V >nul 2>&1
    if not errorlevel 1 (
        echo ERROR: HKLM test data leaked into real registry view %%V.
        exit /b 1
    )
)
exit /b 0
