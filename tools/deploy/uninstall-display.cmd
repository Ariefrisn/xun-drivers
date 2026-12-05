@echo off
net session >nul 2>&1
if %errorlevel% neq 0 (
    if /i "%~1"=="ELEVATED" (
        echo [ERROR] Administrator privileges are required.
        pause
        exit /b 1
    )
    powershell -NoProfile -Command "Start-Process -FilePath 'cmd.exe' -ArgumentList '/c','\"%~f0\" ELEVATED' -Verb RunAs"
    exit /b
)
rem Back to Microsoft Basic Display: enable it first, then remove XunDisplay, then reboot.
cd /d "%~dp0"
reg add "HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\BASICDISPLAY\0000" /v ConfigFlags /t REG_DWORD /d 0 /f >> "%~dp0uninstall.log" 2>&1
devcon.exe enable ROOT\BasicDisplay >> "%~dp0uninstall.log" 2>&1
devcon.exe remove Root\XunDisplay >> "%~dp0uninstall.log" 2>&1
copy /y C:\XunDisplay.log "%~dp0XunDisplay.log" >nul 2>&1
shutdown /r /t 5
