param(
    [string]$MuBasecore = $(if ($env:MU_BASECORE) { $env:MU_BASECORE } else { "D:\Project\XUN\Mu-Silicium\Mu_Basecore" })
)
$ErrorActionPreference = "Stop"
$Clang = "C:\Program Files\LLVM\bin\clang.exe"
$LldLink = "C:\Program Files\LLVM\bin\lld-link.exe"
$MdeInc = Join-Path $MuBasecore "MdePkg\Include"
$Root = $PSScriptRoot

if (-not (Test-Path $MdeInc)) {
    throw "MdePkg\Include not found at '$MdeInc'. Pass -MuBasecore <path> or set MU_BASECORE env var."
}

& $Clang --target=aarch64-unknown-windows `
  -ffreestanding -fno-builtin -fno-stack-protector -fshort-wchar -mno-red-zone -Os `
  -Wall -Wextra -Werror -Wno-unused-parameter `
  -I"$MdeInc" -I"$MdeInc\AArch64" `
  -c "$Root\XunDualBoot.c" -o "$Root\XunDualBoot.obj"

if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

& $LldLink /subsystem:efi_application /entry:EfiMain /nodefaultlib /opt:ref /opt:icf `
  "$Root\XunDualBoot.obj" /out:"$Root\XunDualBoot.efi"

Remove-Item "$Root\XunDualBoot.obj" -Force -ErrorAction SilentlyContinue
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
Get-Item "$Root\XunDualBoot.efi" | Select-Object Name, Length, LastWriteTime
