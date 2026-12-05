@echo off
setlocal enableextensions
title ARS PROJECT - Redmi Pad SE (xun) Toolkit

net session >nul 2>&1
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

:MENU
cls
echo ============================================================
echo   ARS PROJECT - Redmi Pad SE (xun) Windows 11 Toolkit
echo ============================================================
echo.
echo   [1] Change Local Windows Username
echo   [2] Enable OpenSSH Server (Live Wi-Fi Debug / SSH)
echo   [3] Check XUN Drivers ^& Tablet IP Status
echo   [4] Exit
echo.
set "CHOICE="
set /p "CHOICE=Select an option [1-4]: "

if "%CHOICE%"=="1" goto :RENAME_USER
if "%CHOICE%"=="2" goto :ENABLE_SSH
if "%CHOICE%"=="3" goto :CHECK_STATUS
if "%CHOICE%"=="4" exit /b 0
goto :MENU

:RENAME_USER
echo.
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$cur = (Get-CimInstance Win32_ComputerSystem).UserName; if ($cur -match '\\(.+)$') { $cur = $matches[1] } else { $cur = $env:USERNAME }; " ^
  "if (-not (Get-LocalUser -Name $cur -ErrorAction SilentlyContinue)) { $cur = (Get-LocalUser | Where-Object Enabled | Select-Object -First 1).Name }; " ^
  "Write-Host ('Current local account: ' + $cur) -ForegroundColor Cyan; " ^
  "$newName = (Read-Host 'Enter new username (1-20 chars, no spaces/symbols like \ / : * ? < > |)').Trim(); " ^
  "if ([string]::IsNullOrWhiteSpace($newName) -or $newName.Length -gt 20 -or $newName -match '[\\/\[\]:;\|=,\+\*\?<>""@ ]') { Write-Host 'Invalid username!' -ForegroundColor Red; exit 1 }; " ^
  "if ($newName -eq $cur) { Write-Host 'New name is identical to current name.' -ForegroundColor Yellow; exit 0 }; " ^
  "Rename-LocalUser -Name $cur -NewName $newName; " ^
  "Set-LocalUser -Name $newName -FullName $newName; " ^
  "Write-Host ('[OK] Account renamed to: ' + $newName + ' (Sign out to apply).') -ForegroundColor Green"
echo.
pause
goto :MENU

:ENABLE_SSH
echo.
if exist "C:\xun\tools\ssh\enable-ssh.ps1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "C:\xun\tools\ssh\enable-ssh.ps1"
    if exist "C:\xun\tools\ssh\tablet-ip.txt" (
        echo.
        echo Tablet IP(s):
        type "C:\xun\tools\ssh\tablet-ip.txt"
    )
) else (
    echo [ERROR] C:\xun\tools\ssh\enable-ssh.ps1 not found.
)
echo.
pause
goto :MENU

:CHECK_STATUS
echo.
powershell -NoProfile -Command ^
  "Write-Host '=== Tablet IPv4 Addresses ===' -ForegroundColor Cyan; " ^
  "Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } | Select-Object InterfaceAlias, IPAddress | Format-Table -AutoSize; " ^
  "Write-Host '=== OpenSSH Service ===' -ForegroundColor Cyan; " ^
  "Get-Service sshd -ErrorAction SilentlyContinue | Select-Object Name, Status, StartType | Format-Table -AutoSize; " ^
  "Write-Host '=== XUN Drivers Status ===' -ForegroundColor Cyan; " ^
  "Get-PnpDevice | Where-Object { $_.FriendlyName -like '*Xun*' -or $_.InstanceId -like 'ROOT\XUN*' -or $_.InstanceId -like 'ACPI\TPZG0610*' -or $_.InstanceId -like 'ACPI\PNP0D10*' } | Select-Object Status, Class, FriendlyName | Format-Table -AutoSize"
echo.
pause
goto :MENU
