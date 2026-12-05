param(
    [string]$OutFile = "C:\xun\driver_conflicts.txt"
)

$ErrorActionPreference = 'Continue'
$lines = New-Object System.Collections.Generic.List[string]
function Add-Line([string]$Text = "", [string]$Color = "Gray") {
    $lines.Add($Text)
    Write-Host $Text -ForegroundColor $Color
}

Add-Line "============================================================" "Cyan"
Add-Line "  ARS XUN - Detector Konflik & Tanda Seru (!) Driver Windows" "Cyan"
Add-Line "  $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')" "Cyan"
Add-Line "============================================================" "Cyan"

# 1. Present devices with Status != OK or ConfigManagerErrorCode != 0
Add-Line "`n[1] Perangkat Bermasalah / Tanda Seru (!) saat ini:" "Yellow"
$present = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue
$bad = @()
foreach ($d in $present) {
    $prob = $d.Problem
    if ($d.Status -ne 'OK' -or ($null -ne $prob -and $prob -ne 'CM_PROB_NONE' -and $prob -ne 0)) {
        $drvVer = (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue).Data
        $svc    = (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_Service' -ErrorAction SilentlyContinue).Data
        $bad += [pscustomobject]@{
            FriendlyName = $d.FriendlyName
            Class        = $d.Class
            Status       = $d.Status
            Problem      = $prob
            DriverVer    = $drvVer
            Service      = $svc
            InstanceId   = $d.InstanceId
        }
    }
}

if ($bad.Count -eq 0) {
    Add-Line "  [BERSIH] Tidak ada perangkat bermasalah / tanda seru (!) ditemukan." "Green"
} else {
    foreach ($b in $bad) {
        Add-Line ("  [!] {0} | Class={1} | Status={2} | Problem={3} | Ver={4} | Svc={5}" -f $b.FriendlyName, $b.Class, $b.Status, $b.Problem, $b.DriverVer, $b.Service) "Red"
        Add-Line ("      ID: {0}" -f $b.InstanceId) "DarkYellow"
    }
}

# 2. Duplicate ROOT\Xun* detection
Add-Line "`n[2] Cek Duplikat Node ROOT\Xun*:" "Yellow"
$dupes = @()
foreach ($cls in @('ROOT\SYSTEM', 'ROOT\MEDIA', 'ROOT\Bluetooth', 'ROOT\NET', 'ROOT\BATTERY')) {
    Get-ChildItem ("HKLM:\SYSTEM\CurrentControlSet\Enum\" + $cls) -ErrorAction SilentlyContinue | ForEach-Object {
        $h = (Get-ItemProperty $_.PSPath -Name HardwareID -ErrorAction SilentlyContinue).HardwareID
        if ($h -and $h[0] -like 'ROOT\Xun*') {
            $dupes += [pscustomobject]@{
                Id   = ($cls + '\' + $_.PSChildName)
                Name = $_.PSChildName
                Hw   = $h[0]
            }
        }
    }
}
$dupGroups = $dupes | Group-Object Hw | Where-Object { $_.Count -gt 1 }
if (-not $dupGroups) {
    Add-Line "  [BERSIH] Tidak ada node duplikat ROOT\Xun*." "Green"
} else {
    foreach ($g in $dupGroups) {
        Add-Line ("  [!] Duplikat {0} ({1}x): {2}" -f $g.Name, $g.Count, (($g.Group.Id) -join ', ')) "Red"
    }
}

# 3. Active Xun* Driver Summary
Add-Line "`n[3] Status & Versi Seluruh Driver Xun*:" "Yellow"
$xunDevs = $present | Where-Object { $_.InstanceId -match 'Xun|TPZG0610|PNP0D10' -or $_.FriendlyName -match 'Xun' }
foreach ($x in $xunDevs) {
    $drvVer = (Get-PnpDeviceProperty -InstanceId $x.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue).Data
    $svc    = (Get-PnpDeviceProperty -InstanceId $x.InstanceId -KeyName 'DEVPKEY_Device_Service' -ErrorAction SilentlyContinue).Data
    $col = if ($x.Status -eq 'OK') { "Green" } else { "Red" }
    Add-Line ("  {0,-30} Status={1,-8} Ver={2,-12} Svc={3}" -f $x.FriendlyName, $x.Status, $drvVer, $svc) $col
}

$outDir = Split-Path -Parent $OutFile
if ($outDir -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$lines | Set-Content -Path $OutFile -Encoding UTF8
$deskCopy = "C:\Users\Public\Desktop\DriverConflictsReport.txt"
if (Test-Path "C:\Users\Public\Desktop") {
    $lines | Set-Content -Path $deskCopy -Encoding UTF8
}
Add-Line "`n[OK] Laporan disimpan ke $OutFile dan $deskCopy" "Cyan"

if ($dupGroups -or $bad.Count -gt 0) {
    $rawAns = Read-Host "`nDitemukan masalah/duplikat driver. Jalankan pembersihan & perbaikan otomatis sekarang? [Y/n]"
    if ($null -eq $rawAns -or $rawAns.Trim() -eq '' -or $rawAns.Trim() -eq 'y' -or $rawAns.Trim() -eq 'Y') {
        if ($dupGroups) {
            foreach ($g in $dupGroups) {
                $g.Group | Sort-Object Name | Select-Object -Skip 1 | ForEach-Object {
                    Write-Host "  Menghapus duplikat $($_.Id) ..." -ForegroundColor Yellow
                    & pnputil.exe /remove-device $_.Id
                }
            }
        }
        foreach ($b in $bad) {
            Write-Host "  Memperbaiki $($b.FriendlyName) ($($b.InstanceId)) ..." -ForegroundColor Yellow
            if ($b.InstanceId -match 'ROOT\\NET\\') {
                if (Test-Path 'C:\xun\drivers\XunWifi\XunWifi.inf') {
                    & pnputil.exe /add-driver 'C:\xun\drivers\XunWifi\XunWifi.inf' /install | Out-Null
                }
            }
            & pnputil.exe /enable-device $b.InstanceId | Out-Null
            & pnputil.exe /restart-device $b.InstanceId | Out-Null
        }
        & pnputil.exe /scan-devices | Out-Null
        Write-Host "[OK] Pembersihan & perbaikan selesai. Cek ulang Device Manager / jalankan lagi untuk verifikasi." -ForegroundColor Green
    }
}
exit 0
