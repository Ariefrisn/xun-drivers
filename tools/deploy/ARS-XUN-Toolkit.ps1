$ErrorActionPreference = 'Continue'
$ToolkitDir = Split-Path -Parent $MyInvocation.MyCommand.Path

function Show-Menu {
    Clear-Host
    Write-Host '============================================================' -ForegroundColor Cyan
    Write-Host '  ARS PROJECT - Redmi Pad SE (xun) Windows 11 Toolkit' -ForegroundColor Cyan
    Write-Host '============================================================' -ForegroundColor Cyan
    Write-Host ''
    Write-Host '  [1] Change Local Windows Username'
    Write-Host '  [2] Enable OpenSSH Server (Live Wi-Fi Debug / SSH)'
    Write-Host '  [3] Check XUN Drivers, Conflicts (!), Logs & IP'
    Write-Host '  [4] Repair / Re-run XUN Driver Installer (install.cmd)'
    Write-Host '  [5] Exit'
    Write-Host ''
}

function Invoke-RenameUser {
    Write-Host ''
    $cur = (Get-CimInstance Win32_ComputerSystem).UserName
    if ($cur -match '\\(.+)$') { $cur = $matches[1] } else { $cur = $env:USERNAME }
    if (-not (Get-LocalUser -Name $cur -ErrorAction SilentlyContinue)) {
        $cur = (Get-LocalUser | Where-Object Enabled | Select-Object -First 1).Name
    }
    if ([string]::IsNullOrWhiteSpace($cur)) {
        Write-Host '[ERR] Could not determine active local user account.' -ForegroundColor Red
        return
    }
    Write-Host ("Current local account : $cur") -ForegroundColor Cyan
    Write-Host ("Current computer name : $env:COMPUTERNAME") -ForegroundColor Cyan

    $rawInput = Read-Host 'Enter new username (1-20 chars, no spaces or \ / : * ? < > | @, blank to cancel)'
    if ($null -eq $rawInput) { return }
    $newName = $rawInput.Trim()
    if ([string]::IsNullOrWhiteSpace($newName)) {
        Write-Host 'Cancelled.' -ForegroundColor Yellow
        return
    }

    $reserved = @('Administrator', 'Guest', 'DefaultAccount', 'WDAGUtilityAccount', 'SYSTEM', 'LOCAL SERVICE', 'NETWORK SERVICE')
    if ($newName.Length -gt 20 -or $newName -match '[\\/\[\]:;\|=,\+\*\?<>""@ ]' -or $newName.EndsWith('.')) {
        Write-Host '[ERR] Invalid username format!' -ForegroundColor Red
        return
    }
    if ($reserved -contains $newName) {
        Write-Host ("[ERR] '$newName' is a reserved Windows account name.") -ForegroundColor Red
        return
    }
    if ($newName -ieq $env:COMPUTERNAME) {
        Write-Host ("[ERR] Username cannot be identical to Computer Name ($env:COMPUTERNAME).") -ForegroundColor Red
        return
    }
    if ($newName -ieq $cur) {
        Write-Host 'New name is identical to current name.' -ForegroundColor Yellow
    } else {
        if (Get-LocalUser -Name $newName -ErrorAction SilentlyContinue) {
            Write-Host ("[ERR] Account '$newName' already exists.") -ForegroundColor Red
            return
        }
        try {
            Rename-LocalUser -Name $cur -NewName $newName -ErrorAction Stop
            Set-LocalUser -Name $newName -FullName $newName -ErrorAction SilentlyContinue

            $winlogon = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon'
            $defUser = (Get-ItemProperty -Path $winlogon -Name DefaultUserName -ErrorAction SilentlyContinue).DefaultUserName
            if ($defUser -ieq $cur) {
                Set-ItemProperty -Path $winlogon -Name DefaultUserName -Value $newName -ErrorAction SilentlyContinue
                Write-Host ("[OK] Updated Winlogon DefaultUserName -> $newName") -ForegroundColor Green
            }
            Write-Host ("[OK] Account renamed: $cur -> $newName") -ForegroundColor Green
        } catch {
            Write-Host ("[ERR] Rename failed: $($_.Exception.Message)") -ForegroundColor Red
            return
        }
    }

    $pcAns = Read-Host 'Also rename Computer Name? [y/N]'
    if ($null -ne $pcAns -and $pcAns.Trim().ToLower() -eq 'y') {
        $rawPc = Read-Host 'Enter new Computer Name (1-15 chars, letters/digits/hyphen only)'
        if ($null -ne $rawPc) {
            $newPc = $rawPc.Trim()
            if ($newPc -match '^[A-Za-z0-9-]{1,15}$' -and $newPc -notmatch '^-' -and $newPc -notmatch '-$' -and $newPc -ine $newName) {
                try {
                    Rename-Computer -NewName $newPc -Force -ErrorAction Stop
                    Write-Host ("[OK] Computer Name set to $newPc (Reboot required).") -ForegroundColor Green
                } catch {
                    Write-Host ("[ERR] Computer rename failed: $($_.Exception.Message)") -ForegroundColor Red
                }
            } else {
                Write-Host '[ERR] Invalid Computer Name (must be 1-15 chars A-Z, 0-9, -, not equal to username).' -ForegroundColor Red
            }
        }
    }

    $rbAns = Read-Host 'Reboot now to apply all changes? [y/N]'
    if ($null -ne $rbAns -and $rbAns.Trim().ToLower() -eq 'y') {
        Restart-Computer -Force
    } else {
        Write-Host '[INFO] Sign out or reboot later to apply changes.' -ForegroundColor Yellow
    }
}

function Invoke-EnableSsh {
    Write-Host ''
    $cands = @(
        (Join-Path $ToolkitDir 'ssh\enable-ssh.ps1'),
        'C:\xun\ssh\enable-ssh.ps1',
        'C:\xun\tools\ssh\enable-ssh.ps1',
        (Join-Path $ToolkitDir 'enable-ssh.ps1')
    )
    $sshScript = $cands | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $sshScript) {
        Write-Host '[ERROR] enable-ssh.ps1 not found in C:\xun\tools\ssh\.' -ForegroundColor Red
        return
    }
    & powershell -NoProfile -ExecutionPolicy Bypass -File $sshScript
    $ipFile = Join-Path (Split-Path -Parent $sshScript) 'tablet-ip.txt'
    if (Test-Path $ipFile) {
        Write-Host ''
        Write-Host 'Tablet IP(s):' -ForegroundColor Green
        Get-Content $ipFile | Write-Host
    }
}

function Invoke-CheckStatus {
    Write-Host ''
    Write-Host '=== Tablet IPv4 Addresses ===' -ForegroundColor Cyan
    Get-NetIPAddress -AddressFamily IPv4 |
        Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
        Select-Object InterfaceAlias, IPAddress | Format-Table -AutoSize
    Write-Host '=== OpenSSH Service ===' -ForegroundColor Cyan
    $svc = Get-Service sshd -ErrorAction SilentlyContinue
    if ($svc) {
        $svc | Select-Object Name, Status, StartType | Format-Table -AutoSize
    } else {
        Write-Host 'sshd is not installed yet. Run option [2] first.' -ForegroundColor Yellow
    }
    Write-Host '=== XUN Drivers Status ===' -ForegroundColor Cyan
    Get-PnpDevice |
        Where-Object { $_.FriendlyName -like '*Xun*' -or $_.InstanceId -like 'ROOT\XUN*' -or $_.InstanceId -like 'ACPI\TPZG0610*' -or $_.InstanceId -like 'ACPI\PNP0D10*' } |
        Select-Object Status, Class, FriendlyName | Format-Table -AutoSize
    foreach ($helper in @((Join-Path $ToolkitDir 'Check-Driver-Conflicts.ps1'), 'C:\xun\Check-Driver-Conflicts.ps1')) {
        if (Test-Path $helper) {
            & powershell -NoProfile -ExecutionPolicy Bypass -File $helper
            break
        }
    }
    foreach ($logHelper in @((Join-Path $ToolkitDir 'Check-Xun-Logs.ps1'), 'C:\xun\Check-Xun-Logs.ps1')) {
        if (Test-Path $logHelper) {
            & powershell -NoProfile -ExecutionPolicy Bypass -File $logHelper
            break
        }
    }
}

function Invoke-RepairDrivers {
    Write-Host ''
    if (Test-Path 'C:\xun\install.cmd') {
        Remove-Item 'C:\xun\installed.flag' -Force -ErrorAction SilentlyContinue
        & cmd.exe /c 'C:\xun\install.cmd'
        Write-Host '[OK] Driver installer selesai dijalankan.' -ForegroundColor Green
    } else {
        Write-Host '[ERROR] C:\xun\install.cmd tidak ditemukan.' -ForegroundColor Red
    }
}

while ($true) {
    Show-Menu
    $rawChoice = Read-Host 'Select an option [1-5]'
    if ($null -eq $rawChoice) { break }
    $choice = $rawChoice.Trim()
    switch ($choice) {
        '1' { Invoke-RenameUser; Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '2' { Invoke-EnableSsh;  Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '3' { Invoke-CheckStatus; Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '4' { Invoke-RepairDrivers; Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '5' { exit 0 }
        default { Write-Host 'Invalid selection.' -ForegroundColor Yellow; Start-Sleep -Milliseconds 700 }
    }
}
