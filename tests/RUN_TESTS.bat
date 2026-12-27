@echo off
setlocal EnableExtensions
set "ROOT=%~dp0.."
set "TESTDIR=%~dp0"
set "BIN=%TESTDIR%build"
set "HOOK=%ROOT%\\build"
if not exist "%BIN%\RegistryHiveTest32.exe" (
    echo ERROR: Run BUILD_TESTS.bat first.
    exit /b 1
)
if not exist "%HOOK%\VirtHook32.dll" (
    echo ERROR: Build VirtHook32.dll and VirtHook64.dll first with the repository BUILD.bat.
    exit /b 1
)
if not exist "%BIN%\RegistryHiveTest64.exe" (
    echo ERROR: x64 test executable is missing.
    exit /b 1
)

if not exist "%HOOK%\\VirtHook64.dll" (
    echo ERROR: VirtHook64.dll is missing from the build directory.
    exit /b 1
)

set "TEST_ID=VHK_%RANDOM%_%RANDOM%_%RANDOM%"
echo Test ID: %TEST_ID%
echo.

call :run_appkey
if errorlevel 1 exit /b 1

echo.
echo Checking that no test keys leaked into the real registry...
call :check_real
if errorlevel 1 exit /b 1

echo.
echo APPKEY TESTS PASSED.
if /i "%VIRTHOOK_TEST_APPKEY_ONLY%"=="1" (
    echo MOUNT tests skipped by VIRTHOOK_TEST_APPKEY_ONLY.
    exit /b 0
)
net session >nul 2>&1
if errorlevel 1 (
    echo MOUNT tests skipped: run this script elevated to test administrator MOUNT mode.
    exit /b 0
)

echo.
echo Running explicit MOUNT tests as administrator...
call :run_mount
if errorlevel 1 exit /b 1
call :check_real
if errorlevel 1 exit /b 1

echo.
echo ALL APPKEY AND MOUNT TESTS PASSED.
exit /b 0

:run_appkey
set "HIVE=%TEMP%\VirtHook_%TEST_ID%_shared_appkey.hiv"
echo [APPKEY] x86 writes its logical HKCU/HKLM Software keys...
"%BIN%\RegistryHiveTest32.exe" "%HOOK%\VirtHook32.dll" "%HIVE%" appkey write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [APPKEY] x64 writes the SAME logical key path...
"%BIN%\RegistryHiveTest64.exe" "%HOOK%\VirtHook64.dll" "%HIVE%" appkey write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [APPKEY] x86 verifies its data after both processes exited...
"%BIN%\RegistryHiveTest32.exe" "%HOOK%\VirtHook32.dll" "%HIVE%" appkey verify "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [APPKEY] x64 verifies its data...
"%BIN%\RegistryHiveTest64.exe" "%HOOK%\VirtHook64.dll" "%HIVE%" appkey verify "%TEST_ID%"
if errorlevel 1 exit /b 1
exit /b 0

:run_mount
set "HIVE=%TEMP%\VirtHook_%TEST_ID%_shared_mount.hiv"
echo [MOUNT] x86 writes...
"%BIN%\RegistryHiveTest32.exe" "%HOOK%\VirtHook32.dll" "%HIVE%" mount write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [MOUNT] x64 writes the SAME logical key path...
"%BIN%\RegistryHiveTest64.exe" "%HOOK%\VirtHook64.dll" "%HIVE%" mount write "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [MOUNT] x86 verifies its data...
"%BIN%\RegistryHiveTest32.exe" "%HOOK%\VirtHook32.dll" "%HIVE%" mount verify "%TEST_ID%"
if errorlevel 1 exit /b 1
echo [MOUNT] x64 verifies its data...
"%BIN%\RegistryHiveTest64.exe" "%HOOK%\VirtHook64.dll" "%HIVE%" mount verify "%TEST_ID%"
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
