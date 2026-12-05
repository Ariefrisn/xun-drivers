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
    powershell -NoProfile -Command "Start-Process -FilePath 'cmd.exe' -ArgumentList '/c','\"%~f0\" ELEVATED' -Verb RunAs"
    exit /b
)

chcp 65001 >nul
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0ARS-XUN-Toolkit.ps1"
if %errorlevel% neq 0 (
    echo.
    echo Toolkit exited with error code %errorlevel%.
    pause
    exit /b %errorlevel%
)
exit /b 0
