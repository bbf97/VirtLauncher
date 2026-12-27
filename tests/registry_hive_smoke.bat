@echo off
setlocal EnableExtensions

if "%~1"=="" goto :usage
if "%~2"=="" goto :usage
if "%~3"=="" goto :usage

set "LAUNCHER32=%~1"
set "LAUNCHER64=%~2"
set "HIVE=%~3"
set "REG32=%SystemRoot%\SysWOW64\reg.exe"
set "REG64=%SystemRoot%\System32\reg.exe"
if not exist "%REG32%" set "REG32=%REG64%"

set "TAG=VirtLauncherHiveSmoke_%RANDOM%_%RANDOM%"
set "HKCU_KEY=HKCU\Software\%TAG%"
set "HKLM_KEY=HKLM\Software\%TAG%"

echo [1/6] Write HKCU through 32-bit launcher...
"%LAUNCHER32%" --registry-hive "%HIVE%" --exec "%REG32%" add "%HKCU_KEY%" /v Persist /t REG_SZ /d From32Bit /f
if errorlevel 1 goto :fail

echo [2/6] Read HKCU through 64-bit launcher (same hive file)...
"%LAUNCHER64%" --registry-hive "%HIVE%" --exec "%REG64%" query "%HKCU_KEY%" /v Persist
if errorlevel 1 goto :fail

echo [3/6] Write HKLM through 64-bit launcher...
"%LAUNCHER64%" --registry-hive "%HIVE%" --exec "%REG64%" add "%HKLM_KEY%" /v Persist /t REG_SZ /d From64Bit /f
if errorlevel 1 goto :fail

echo [4/6] Read HKLM through 32-bit launcher...
"%LAUNCHER32%" --registry-hive "%HIVE%" --exec "%REG32%" query "%HKLM_KEY%" /v Persist
if errorlevel 1 goto :fail

echo [5/6] Verify virtual data did not leak into the real HKCU/HKLM trees...
"%REG64%" query "%HKCU_KEY%" /v Persist >nul 2>&1
if not errorlevel 1 (
    echo ERROR: HKCU test value leaked into the real registry.
    goto :fail
)
"%REG64%" query "%HKLM_KEY%" /v Persist >nul 2>&1
if not errorlevel 1 (
    echo ERROR: HKLM test value leaked into the real registry.
    goto :fail
)

echo [6/6] PASS. Hive file: "%HIVE%"
echo Test keys used: %HKCU_KEY% and %HKLM_KEY%
exit /b 0

:usage
echo Usage: %~nx0 ^<VirtLauncher32.exe^> ^<VirtLauncher64.exe^> ^<test.hiv^>
echo Run from an elevated command prompt. Requires both launcher builds and hook DLLs.
exit /b 2

:fail
echo.
echo FAIL. Review the error above. Hive and .vl_tmp recovery files were not deleted.
exit /b 1
