param(
    [string]$OutFile = "C:\xun\diag_report.txt"
)

$ErrorActionPreference = 'Continue'
$lines = New-Object System.Collections.Generic.List[string]
function Add-Line([string]$Text = "") {
    $lines.Add($Text)
    Write-Host $Text
}

Add-Line "============================================================"
Add-Line "  ARS XUN Diagnostics & Crash/Driver Report ($(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'))"
Add-Line "============================================================"

Add-Line "`n[1] Xun PnP Devices & Active Driver Versions"
$devs = Get-PnpDevice | Where-Object { $_.InstanceId -match 'Xun|TPZG0610|PNP0D10' -or $_.FriendlyName -match 'Xun' }
foreach ($d in $devs) {
    $drvVer = (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion' -ErrorAction SilentlyContinue).Data
    $svc    = (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName 'DEVPKEY_Device_Service' -ErrorAction SilentlyContinue).Data
    Add-Line ("  {0,-28} Status={1,-8} Ver={2,-12} Svc={3,-14} ID={4}" -f $d.FriendlyName, $d.Status, $drvVer, $svc, $d.InstanceId)
}

Add-Line "`n[2] ACPI\PNP0D10 LowerFilters (XunUsb OTG)"
$pnp = Get-ChildItem "HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\PNP0D10" -ErrorAction SilentlyContinue
foreach ($item in $pnp) {
    $lf = (Get-ItemProperty $item.PSPath -ErrorAction SilentlyContinue).LowerFilters
    Add-Line ("  {0}: LowerFilters = {1}" -f $item.PSChildName, ($lf -join ', '))
}

Add-Line "`n[3] Firmware & Flag Files (C:\xun)"
foreach ($chk in @('C:\xun\installed.flag', 'C:\xun\umd.enable', 'C:\xun\fw\image\modem.mdt', 'C:\xun\fw\gpu\a610_zap.mdt', 'C:\Windows\System32\xungpu_d3d10.dll')) {
    Add-Line ("  {0}: {1}" -f $chk, $(if (Test-Path $chk) { "OK ($((Get-Item $chk).Length) bytes)" } else { "MISSING" }))
}

Add-Line "`n[4] Crash Dumps (Minidump / MEMORY.DMP)"
$dumps = @()
if (Test-Path 'C:\Windows\Minidump') { $dumps += Get-ChildItem 'C:\Windows\Minidump' -File -ErrorAction SilentlyContinue }
if (Test-Path 'C:\Windows\MEMORY.DMP') { $dumps += Get-Item 'C:\Windows\MEMORY.DMP' -ErrorAction SilentlyContinue }
if ($dumps.Count -eq 0) {
    Add-Line "  None found (0 crash dumps)."
} else {
    foreach ($dmp in $dumps) { Add-Line ("  {0} ({1} bytes, {2})" -f $dmp.FullName, $dmp.Length, $dmp.LastWriteTime) }
}

Add-Line "`n[5] Recent System & Application Errors / BugCheck / Xun Events (Max 25)"
foreach ($logName in @('System', 'Application')) {
    Add-Line "  --- $logName ---"
    $evts = Get-WinEvent -LogName $logName -MaxEvents 120 -ErrorAction SilentlyContinue |
        Where-Object { $_.LevelDisplayName -in @('Critical','Error') -or $_.Id -in @(41,1001,4101) -or $_.Message -match 'Xun|TPZG|dwm\.exe' } |
        Select-Object -First 15
    if (-not $evts) {
        Add-Line "    (no critical/error/Xun events)"
    } else {
        foreach ($ev in $evts) {
            $msg1 = ($ev.Message -replace "\r?\n", " ").Trim()
            if ($msg1.Length -gt 180) { $msg1 = $msg1.Substring(0, 180) + "..." }
            Add-Line ("    [{0}] ID={1} {2}: {3}" -f $ev.TimeCreated.ToString('MM-dd HH:mm:ss'), $ev.Id, $ev.ProviderName, $msg1)
        }
    }
}

Add-Line "`n[6] C:\xun Logs Tail"
Get-ChildItem 'C:\xun' -Filter '*.log' -ErrorAction SilentlyContinue | ForEach-Object {
    Add-Line "  --- $($_.Name) ---"
    Get-Content $_.FullName -Tail 30 -ErrorAction SilentlyContinue | ForEach-Object { Add-Line "    $_" }
}

$outDir = Split-Path -Parent $OutFile
if ($outDir -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force -Path $outDir | Out-Null }
$lines | Set-Content -Path $OutFile -Encoding UTF8
$deskCopy = "C:\Users\Public\Desktop\XunDiagReport.txt"
if (Test-Path "C:\Users\Public\Desktop") {
    $lines | Set-Content -Path $deskCopy -Encoding UTF8
}
Write-Host "`n[OK] Saved full diagnostic report to $OutFile and $deskCopy" -ForegroundColor Green
exit 0
