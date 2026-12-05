# Build, Recompile & Manual Dual-Boot Install Guide (`xun`)

This guide is for developers and power users who want to **recompile the drivers, Mesa UMD, UEFI, Dual-Boot picker**, or **install Dual-Boot manually** without the large All-in-One Studio installer archive.

---

## Prerequisites

- **Device:** Xiaomi Redmi Pad SE (`xun`, SM6225, Wi-Fi only) with **Unlocked Bootloader**.
- **Firmware:** Recent official HyperOS / MIUI base (Android 14/15 firmware) already flashed.
- **Backup first:** Always back up `gpt`, `boot_a`, `boot_b`, `recovery_a`, `recovery_b`, `vbmeta_a`, `vbmeta_b`, `modemst1/2`, `fsg`, `fsc`, and `persist` before modifying partitions.
- **PC Drivers:** [Xiaomi USB / Google `android_winusb.inf`](https://github.com/herobuxx/mi_driver) installed as Administrator.

---

## Part A: Recompile Components from Source

### 1. Kernel Drivers & Deployment Bundle (GitHub Actions or Local WDK)

#### Option 1 — GitHub Actions *(Easiest, Recommended)*
1. Fork this repository on GitHub.
2. Open the **Actions** tab:
   - Run **Build drivers** (`.github/workflows/build.yml`) → download artifact **`XunBundle-arm64`** (all 15 test-signed drivers, `xun-woa-test.cer`, `devcon.exe`, `tools/deploy/*`).
   - Run **Build Mesa UMD** (`.github/workflows/mesa.yml`) → download artifact **`xungpu-umd-arm64`** (`xungpu_d3d10.dll`).

#### Option 2 — Local Windows Build
Requires **Visual Studio 2022 (ARM64 C++ build tools)** + **Windows WDK `10.0.26100.0`** + **LLVM/Clang**:
```powershell
foreach ($name in @("XunTouch","XunBattery","XunDisplay","XunButtons","XunModem","XunWifi","XunCpu","XunRpm","XunBacklight","XunGpu","XunGpuW","XunAudio","XunSpeaker","XunBluetooth","XunUsb")) {
  msbuild "drivers\$name\$name.vcxproj" /p:Configuration=Release /p:Platform=ARM64 /p:ApiValidator_Enable=false /m /v:minimal
}
```
Then `stampinf` → `inf2cat /os:10_NI_ARM64` → test-sign `.cat` & `.sys` with `signtool.exe`.

### 2. Recompile `XunDualBoot.efi` (`BOOTAA64.EFI`)
Requires **LLVM** (`clang.exe` + `lld-link.exe`) and `Mu_Basecore` headers (`MdePkg\Include`):
```powershell
cd efi\XunDualBoot
.\build.ps1 -MuBasecore D:\path\to\Mu-Silicium\Mu_Basecore
```

### 3. Recompile `Mu-xun-v4.img` (`Mu-Silicium` UEFI + ACPI)
See [`efi/README.md`](../efi/README.md) for the exact Mu-Silicium overlay steps (`iasl DSDT.dsl` → `build_uefi.py -d xun -r RELEASE` → `pack_v4_uefi.py`).

---

## Part B: Manual Windows 11 ARM64 Dual-Boot Installation

> If you prefer ready-to-flash recovery/UEFI binaries, grab `pbrp-4.0-xun-ars-v3-los24base.img`, `Mu-xun-v4.img`, `vbmeta_disabled.img`, and `BOOTAA64.EFI` from **[GitHub Releases](https://github.com/Ariefrisn/xun-drivers/releases)**.

### Step 1: Flash `vbmeta_disabled` & `PBRP v3`
Boot tablet into Fastboot (`Vol- + Power`):
```powershell
fastboot --disable-verity --disable-verification flash vbmeta_a vbmeta_disabled.img
fastboot --disable-verity --disable-verification flash vbmeta_b vbmeta_disabled.img
fastboot flash recovery_a pbrp-4.0-xun-ars-v3-los24base.img
fastboot flash recovery_b pbrp-4.0-xun-ars-v3-los24base.img
fastboot reboot recovery
```

### Step 2: Probe Panel, Extract Unit Firmware & Partition eMMC (`64 / 128 / 256 GB`)
In PBRP Recovery (ADB active):
```powershell
adb push recovery\scripts\xun_probe_hw.sh /tmp/
adb shell "sh /tmp/xun_probe_hw.sh /tmp/xun_fw"
adb pull /tmp/xun_fw .\unit_fw

adb push recovery\scripts\xun_partition.sh /tmp/
# Example: allocate 64 GiB to Windows 11
adb shell "sh /tmp/xun_partition.sh --plan 64"
adb shell "sh /tmp/xun_partition.sh --apply 64 --confirm YES"
```
If `NEED_REBOOT=1`, run `adb reboot recovery`, wait for PBRP ADB, then format post-reboot:
```powershell
adb push recovery\scripts\xun_partition.sh /tmp/
adb shell "sh /tmp/xun_partition.sh --format-post"
adb shell "sh /tmp/xun_partition.sh --guids"
```
*(Save `DISK_GUID`, `ESP_PART_GUID`, and `WIN_PART_GUID` printed by `--guids`.)*

### Step 3: Mount `win` via UMS & Apply Windows 11 ARM64
```powershell
adb push recovery\scripts\pbrp_ums_enable.sh /tmp/
adb shell "nohup sh /tmp/pbrp_ums_enable.sh win >/tmp/ums.log 2>&1 </dev/null &"
```
1. Format the mounted Windows UMS partition (e.g., `W:`):
   ```powershell
   format W: /FS:NTFS /Q /V:WIN11 /Y
   ```
2. Apply Windows 11 ARM64 image (`install.esd` or `install.wim` from Windows 11 ARM64 ISO):
   ```powershell
   dism /Apply-Image /ImageFile:path\to\install.esd /Index:1 /ApplyDir:W:\
   ```
3. Inject drivers, `xungpu_d3d10.dll`, and extracted unit firmware:
   ```powershell
   powershell -ExecutionPolicy Bypass -File tools\deploy\inject-pbrp-ums.ps1 `
     -WinDrive W: `
     -BundleDir path\to\XunBundle-arm64 `
     -UmdDll path\to\xungpu_d3d10.dll `
     -FwDir .\unit_fw
   ```
   Copy `recovery\scripts\unattend.xml` to `W:\Windows\Panther\Unattend\unattend.xml` if deploying a clean Microsoft ISO.
4. Eject `W:` cleanly and turn off UMS (`adb shell "nohup sh /tmp/pbrp_ums_enable.sh off >/tmp/ums_off.log 2>&1 </dev/null &"`).

### Step 4: Configure UEFI BCD (`testsigning on`) & Deploy `XunDualBoot` to `esp`
Expose `esp` via UMS (`pbrp_ums_enable.sh esp`, mounted as e.g. `S:`), then:
1. Generate UEFI BCD (`bcdboot W:\Windows ...`) using tablet GPT/partition GUIDs (`DISK_GUID`, `ESP_PART_GUID`, `WIN_PART_GUID`) or a temporary VHD template + `bcdedit /store <BCD> /set {bootmgr} testsigning on` & `nointegritychecks on` & `{default} testsigning on`.
2. Copy `XunDualBoot.efi` to `S:\EFI\BOOT\BOOTAA64.EFI`.
3. Eject `S:` cleanly and turn off UMS.

### Step 5: Flash `Mu-xun-v4.img` to `boot_a` & Switch Active Slot to `a`
```powershell
adb push Mu-xun-v4.img /tmp/mu_v4.img
adb shell "dd if=/tmp/mu_v4.img of=/dev/block/by-name/boot_a bs=4096 conv=fsync && sync"
adb reboot bootloader
fastboot set_active a
fastboot reboot
```

### Step 6: First Boot into Android (`Slot B`)
- On your **first time booting Android** from XunDualBoot (or Vol+ + Power into PBRP):
  1. Enter **PBRP Recovery**.
  2. Go to **Wipe → Format Data** → type **`yes`**.
  3. Reboot System to boot Android cleanly on Slot B.
- *(If your stock MIUI/HyperOS or Custom ROM was originally on **Slot A**, flash your Android/Custom ROM zip to **Slot B** inside PBRP Recovery.)*

---

## Emergency EDL `9008` Rescue

If your tablet ever gets stuck in Qualcomm EDL (`VID_05C6&PID_9008`), note that `xun` requires no Xiaomi Auth on Linux with **[bkerler/edl](https://github.com/bkerler/edl)** using your stock fastboot ROM's `prog_firehose_ddr.elf` + `rawprogram`/`patch0` XML files.
