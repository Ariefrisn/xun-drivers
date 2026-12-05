@echo off
setlocal
title Enable OpenSSH Server - ARS PROJECT v1

net session >nul 2>&1
if %errorlevel% neq 0 (
    if /i "%~1"=="ELEVATED" (
        echo [ERROR] Administrator privileges are required to enable OpenSSH Server.
        pause
        exit /b 1
    )
    echo Requesting Administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath 'cmd.exe' -ArgumentList '/c','\"%~f0\" ELEVATED' -Verb RunAs"
    exit /b
)

chcp 65001 >nul
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0enable-ssh.ps1"
if exist "%~dp0tablet-ip.txt" (
    echo.
    echo Tablet IP(s):
    type "%~dp0tablet-ip.txt"
)
echo.
pause
