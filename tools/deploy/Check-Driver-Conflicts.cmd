@echo off
setlocal
fltmc >nul 2>&1
if %errorlevel% neq 0 (
    if /i "%~1"=="ELEVATED" (
        echo [ERROR] Administrator privileges are required.
        pause
        exit /b 1
    )
    powershell -NoProfile -Command "Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', ('\"' + '%~f0' + '\" ELEVATED') -Verb RunAs"
    exit /b
)

set "PS_SCRIPT=%~dp0Check-Driver-Conflicts.ps1"
if not exist "%PS_SCRIPT%" if exist "C:\xun\Check-Driver-Conflicts.ps1" set "PS_SCRIPT=C:\xun\Check-Driver-Conflicts.ps1"
if not exist "%PS_SCRIPT%" (
    echo [ERROR] Check-Driver-Conflicts.ps1 not found next to this script or in C:\xun\.
    pause
    exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%PS_SCRIPT%"
set "RC=%errorlevel%"
echo.
echo [Exit code: %RC%]
pause
exit /b %RC%
