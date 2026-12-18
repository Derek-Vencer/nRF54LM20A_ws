@echo off
setlocal
set "ROLE=%~1"
if not defined ROLE set "ROLE=all"
if /I not "%ROLE%"=="all" if /I not "%ROLE%"=="keyboard" if /I not "%ROLE%"=="dongle" (
    echo Usage: build_dk.cmd [all^|keyboard^|dongle]
    exit /b 2
)
where west >nul 2>&1
if errorlevel 1 (
    echo ERROR: Open the matching Nordic toolchain environment first.
    exit /b 1
)
pushd "%~dp0.." || exit /b 1
if /I "%ROLE%"=="all" (
    call :build keyboard
    if errorlevel 1 goto failed
    call :build dongle
    if errorlevel 1 goto failed
) else (
    call :build %ROLE%
    if errorlevel 1 goto failed
)
echo DK build completed. Do not flash to nRF54LM20A PCBA.
popd
exit /b 0
:failed
echo ERROR: Build failed. See west output above.
popd
exit /b 1
:build
echo Building %~1 for official nRF54LM20A DK only...
west build -p always --no-sysbuild -b nrf54lm20dk/nrf54lm20a/cpuapp -d build/%~1 apps/%~1
if errorlevel 1 exit /b 1
exit /b 0
