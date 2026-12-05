@echo off
setlocal
title ARS PROJECT - Redmi Pad SE (xun) Toolkit

fltmc >nul 2>&1
if %errorlevel% neq 0 (
    if /i "%~1"=="ELEVATED" (
        echo [ERROR] Administrator privileges are required to run ARS XUN Toolkit.
        pause
        exit /b 1
    )
    echo Requesting Administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', ('\"' + '%~f0' + '\" ELEVATED') -Verb RunAs"
    exit /b
)

set "PS_TOOL=%~dp0ARS-XUN-Toolkit.ps1"
if not exist "%PS_TOOL%" if exist "C:\xun\ARS-XUN-Toolkit.ps1" set "PS_TOOL=C:\xun\ARS-XUN-Toolkit.ps1"
if not exist "%PS_TOOL%" (
    echo [ERROR] ARS-XUN-Toolkit.ps1 not found next to this script or in C:\xun\.
    pause
    exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%PS_TOOL%"
if %errorlevel% neq 0 (
    echo.
    echo Toolkit exited with error code %errorlevel%.
    pause
    exit /b %errorlevel%
)
exit /b 0
