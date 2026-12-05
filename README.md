<div align="center">

# ARS PROJECT WOA — Xiaomi Redmi Pad SE (`xun`)

**Windows 11 on ARM64 + Android Dual-Boot Firmware, Recovery, Boot Picker & Drivers**  
Qualcomm Snapdragon 680 (`SM6225` / *khaje*, Wi-Fi only `apq`, eMMC `4 / 6 / 8 GB` RAM, `64 / 128 / 256 GB` Storage)

[![Build Drivers](https://github.com/Ariefrisn/xun-drivers/actions/workflows/build.yml/badge.svg)](https://github.com/Ariefrisn/xun-drivers/actions/workflows/build.yml)
[![Build Mesa UMD](https://github.com/Ariefrisn/xun-drivers/actions/workflows/mesa.yml/badge.svg)](https://github.com/Ariefrisn/xun-drivers/actions/workflows/mesa.yml)

[Downloads & Releases](https://github.com/Ariefrisn/xun-drivers/releases) • [Compatibility Status](#hardware--driver-compatibility) • [Build & Install Guide](docs/BUILD_AND_INSTALL.md) • [Changelog & Known Issues](CHANGELOG.md) • [Credits](#credits--acknowledgments)

</div>

---

## What Is Included in This Repository

| Component | Path | Description |
|---|---|---|
| **Windows 11 ARM64 Drivers** | [`drivers/`](drivers/) | 15 KMDF/UMDF/WDDM/ACX kernel drivers (`XunGpuW`, `XunTouch`, `XunWifi`, `XunBluetooth`, `XunAudio`, `XunSpeaker`, `XunButtons`, `XunBattery`, `XunBacklight`, `XunDisplay`, `XunCpu`, `XunRpm`, `XunUsb`, `XunModem`, `XunGpu`) |
| **Mesa Freedreno UMD** | [`mesa-overlay/`](mesa-overlay/) | Adreno 610 user-mode D3D10/D3D11 overlay (`xungpu_d3d10.dll`) built via `.github/workflows/mesa.yml` |
| **Mu-Silicium UEFI + ACPI** | [`efi/`](efi/) | `xunPkg`, `SimpleFbDxe` (180° landscape rotation), `MassStorage`, `DivarPkg`, `DSDT.dsl`, `build_uefi.py`, `pack_v4_uefi.py` (`Mu-xun-v4.img`) |
| **XunDualBoot Picker** | [`efi/XunDualBoot/`](efi/XunDualBoot/) | Standalone UEFI `BOOTAA64.EFI` (**Silver Frost 2x2** UI: Windows 11, Android Slot B, UMS Mode, Power Off) |
| **PBRP v3 & Scripts** | [`recovery/`](recovery/) | Docs & dynamic recovery scripts (`xun_partition.sh`, `xun_probe_hw.sh`, `pbrp_ums_enable.sh`, `unattend.xml`) for `PBRP 4.0 ARS v3` |
| **Deploy & Diag Toolkit** | [`tools/deploy/`](tools/deploy/) | Offline injector (`inject-pbrp-ums.ps1`), `install.cmd`, `ARS-XUN-Toolkit.ps1`, `xun-boot.ps1`, log/conflict checkers |

---

## Downloads

### 1. Prebuilt Firmware, Recovery & Driver Builds (on GitHub)
- **UEFI + Recovery + Boot Picker Binaries:** Available on **[GitHub Releases](https://github.com/Ariefrisn/xun-drivers/releases)**:
  - `pbrp-4.0-xun-ars-v3-los24base.img` — PBRP 4.0 ARS v3 Recovery (working `boot-hal-1-2` slot switching, `hwservicemanager`, ConfigFS UMS `mass_storage.0`, `sgdisk`/`mkfs.fat`/`parted`/`awk`, 3-panel touch)
  - `Mu-xun-v4.img` — Recompiled `Mu-Silicium` UEFI (`boot_a` Header v4)
  - `vbmeta_disabled.img` — AVB-disabled `vbmeta` (`flags=0x03`, required so ABL boots modified `boot_a`/`recovery`)
  - `XunDualBoot-BOOTAA64.efi` — Prebuilt Silver Frost 2x2 boot manager
- **Signed Driver Bundle & Mesa UMD:** Run or download from **[GitHub Actions](https://github.com/Ariefrisn/xun-drivers/actions)** (`XunBundle-arm64` + `xungpu-umd-arm64`).

### 2. All-in-One Windows 11 Dual-Boot GUI Studio (`ARS-PROJECT-WOA-XUN-V1.zip`)
> **External Download Link:** *(Coming soon — link will be added here due to the ~7.2 GiB bundled `install.esd` Windows 11 ARM64 image size.)*

---

## Hardware & Driver Compatibility

Honest live status verified on **Xiaomi Redmi Pad SE (`xun`)**:

| Subsystem | Driver / Component | Status | Technical Notes |
|---|---|---|---|
| **UEFI & Dual-Boot** | `Mu-xun-v4.img` + `XunDualBoot.efi` | **Working** | Dynamic RAM (`4/6/8 GB`) & storage (`64/128/256 GB`), 180° landscape `SimpleFbDxe`, clean Slot A/B switching without live GPT corruption |
| **Custom Recovery** | `PBRP 4.0 ARS v3` (LOS24 base) | **Working** | Full `boot-hal-1-2` + `hwservicemanager` slot control, UMS gadget, all partition CLI tools |
| **Display & Adreno 610 GPU** | `XunGpuW` + `xungpu_d3d10.dll` + `XunDisplay` | **Working** | `1200x1920@90Hz` & 60Hz, 180° hardware flip (`disp.noflip` override), direct scanout + Mesa Freedreno D3D, `KTZ8866` backlight |
| **Backlight** | `XunBacklight` / `XunGpuW` | **Working** | `KTZ8866@0x11` on `QUP0 SE1`, `xun_qup_lock.h` synchronization, `bl.dcs` fallback |
| **Touch (Huaxing & BOE)** | `XunTouch` | **Working** | FocalTech `FT8203` SPI (`QUP0 SE0`), 2ms poll, wake-on-touch, 180° flip (`touch.noflip` override), firmware from unit `/vendor/firmware` |
| **Touch (Tianma Panel)** | Novatek `NVT-ts-spi` (`m84_36_02_0a`) | **Not Working / Untested** | Screen & GPU boot fine, **touch input is not implemented yet** (USB/BT mouse required; no Tianma hardware unit for testing) |
| **Buttons, Hall Cover & Auto-Rotate** | `XunButtons` + `XunAudio` | **Working** | Power (`Win+L` + panel off / shutdown), Volume Up/Down, Hall lid switch (`hall.off` override), HID 3D Accelerometer Auto-Rotate |
| **Battery & Charging Gauge** | `XunBattery` | **Working** | `SC89890H` + `SC2150` + `WUSB3801` + `SH366101` (`QUP0 SE1/SE2`), 8000 mAh reporting |
| **Wi-Fi (`WCN3990`)** | `XunWifi` (`v0.32`) | **Working** | Active 22ch non-DFS scan + WPA2 + warm-restart MPSS retry *(mutually exclusive with `XunModem`)* |
| **Bluetooth (`WCN3990`)** | `XunBluetooth` (`v0.34`) | **Working** | UART H4/IBS (`921600` baud fallback), Windows Settings pairing & TWS audio |
| **Audio & Speakers** | `XunAudio` + `XunSpeaker` (`v0.38`) | **Working (WIP tuning)** | ADSP PAS boot, `WCD937x` + `FS1815`/`sia81xx` runtime amp detection; unit-to-unit amp variance still monitored |
| **CPU & RPM** | `XunCpu` + `XunRpm` | **Working** | SoC clocks and RPM GLINK requests |
| **USB Host / OTG** | `XunUsb` (`v0.1` LowerFilter) | **Experimental** | DWC3 Host + Femto PHY bring-up; Type-C TCPC/PD & unpowered hubs may need reboot or powered OTG hub |
| **MicroSD Slot (`SDC2`)** | Inbox SD via `DSDT.dsl` (`QCOM2466`) | **Untested / Limited** | Resource node defined in ACPI; card stability depends on inbox SD driver & unit |
| **Sleep (`S0ix`), Cameras & HW Video Codec** | — | **Not Working / Unimplemented** | Short power press turns panel off + locks PC (`Win+L`); no deep `S0ix`, no Camera ISP, no Venus HW decode/encode |

> See [`CHANGELOG.md`](CHANGELOG.md) for the full commit-by-commit changelog and detailed list of unsolved bugs/warnings.

---

## Quick Recompile & Manual Dual-Boot Guide

Full instructions for compiling drivers, `Mu-Silicium` UEFI (`Mu-xun-v4.img`), `XunDualBoot.efi`, flashing `PBRP v3` + `vbmeta_disabled.img`, and manually deploying Windows 11 ARM64 over PBRP UMS are in:

- **[`docs/BUILD_AND_INSTALL.md`](docs/BUILD_AND_INSTALL.md)** — Complete build, recompile & manual installation walkthrough
- **[`efi/README.md`](efi/README.md)** — EDK2 `Mu-Silicium` + `DSDT.dsl` + `XunDualBoot` build details
- **[`recovery/README.md`](recovery/README.md)** — `PBRP 4.0 ARS v3` details, VINTF slot fix, and `vbmeta_disabled.img` usage

### Dual-Boot Slot A / Slot B Summary

| Slot | OS | Kernel / Recovery | Notes |
|---|---|---|---|
| **Slot A (`_a`)** | **Windows 11 ARM64** | `boot_a` = `Mu-xun-v4.img` | `XunDualBoot` (`BOOTAA64.EFI`) boots Windows by default |
| **Slot B (`_b`)** | **Android + PBRP v3** | `recovery_a/b` = `PBRP v3` | First Android boot requires **PBRP → Wipe → Format Data → `yes`**. *(If your ROM was originally on Slot A, flash Android/Custom ROM to Slot B in PBRP.)* |

---

## Credits & Acknowledgments

Big thanks to the developers and open-source projects that made Redmi Pad SE (`xun`) Windows on ARM possible:

- **[Project-Silicium (`Mu-Silicium` & `Silicium-ACPI`)](https://github.com/Project-Silicium/Mu-Silicium)** — Snapdragon 680 (`SM6225` / `DivarPkg`) EDK2 UEFI & ACPI foundation
- **[PitchBlack Recovery Project (PBRP)](https://pitchblackrecovery.com/) & [TWRP](https://twrp.me/)** — Custom Recovery foundation (`pbrp-4.0-xun-ars-v3-los24base`)
- **[KernelZero123 (`UEFI-xun` & `UniXNU-xun`)](https://github.com/KernelZero123/UEFI-xun)** — Initial `xunPkg` / `SimpleFbRotate` & hardware bring-up notes
- **[MakrSas (`topaz-woa`)](https://github.com/MakrSas/topaz-woa)** — SM6225 driver porting patterns, `mu-fat-fixes.patch`, DWC3 & ACPI references
- **[ntdevlabs (`exynos9810-woa`)](https://github.com/ntdevlabs/exynos9810-woa)** — WinRE boot menu design inspiration & `S9WoA Sans` / Selawik typography (`NOTICE.md`)
- **[max8rr8 (`mesa` `viogpu_win`)](https://gitlab.freedesktop.org/max8rr8/mesa/-/tree/viogpu_win) & Freedreno/Mesa** — User-mode `d3d10umd` + Freedreno WDDM Adreno 610 driver base (`xungpu_d3d10.dll`)
- **[WOA-Project (`UEFIReader`)](https://github.com/WOA-Project/UEFIReader)**, **[herobuxx (`mi_driver`)](https://github.com/herobuxx/mi_driver)**, & **[bkerler (`edl`)](https://github.com/bkerler/edl)** — UEFI extraction, USB drivers, and Linux no-auth EDL `9008` rescue
- **Xiaomi Redmi Pad SE (`xun`) WOA & Custom ROM Community** — Unit testing, panel reports, and firmware dumps
