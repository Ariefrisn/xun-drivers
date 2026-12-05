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
    Write-Host '  [3] Check XUN Drivers & Tablet IP Status'
    Write-Host '  [4] Exit'
    Write-Host ''
}

function Invoke-RenameUser {
    Write-Host ''
    $cur = (Get-CimInstance Win32_ComputerSystem).UserName
    if ($cur -match '\\(.+)$') { $cur = $matches[1] } else { $cur = $env:USERNAME }
    if (-not (Get-LocalUser -Name $cur -ErrorAction SilentlyContinue)) {
        $cur = (Get-LocalUser | Where-Object Enabled | Select-Object -First 1).Name
    }
    Write-Host ("Current local account: $cur") -ForegroundColor Cyan
    $newName = (Read-Host 'Enter new username (1-20 chars, no spaces or \ / : * ? < > | @)').Trim()
    if ([string]::IsNullOrWhiteSpace($newName) -or $newName.Length -gt 20 -or $newName -match '[\\/\[\]:;\|=,\+\*\?<>""@ ]') {
        Write-Host 'Invalid username!' -ForegroundColor Red
        return
    }
    if ($newName -eq $cur) {
        Write-Host 'New name is identical to current name.' -ForegroundColor Yellow
        return
    }
    Rename-LocalUser -Name $cur -NewName $newName
    Set-LocalUser -Name $newName -FullName $newName
    Write-Host ("[OK] Account renamed to: $newName (Sign out to apply).") -ForegroundColor Green
}

function Invoke-EnableSsh {
    Write-Host ''
    $cands = @(
        (Join-Path $ToolkitDir 'ssh\enable-ssh.ps1'),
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
}

while ($true) {
    Show-Menu
    $choice = (Read-Host 'Select an option [1-4]').Trim()
    switch ($choice) {
        '1' { Invoke-RenameUser; Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '2' { Invoke-EnableSsh;  Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '3' { Invoke-CheckStatus; Write-Host ''; Read-Host 'Press Enter to return to menu' | Out-Null }
        '4' { exit 0 }
        default { Write-Host 'Invalid selection.' -ForegroundColor Yellow; Start-Sleep -Milliseconds 700 }
    }
}
