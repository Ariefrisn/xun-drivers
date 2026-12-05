# Third-Party Notices & Credits

`ARS PROJECT WOA XUN` (`xun-drivers`) stands on the work of open-source firmware, recovery, graphics, and Windows on ARM projects:

## 1. Mu-Silicium & Silicium-ACPI (Project Silicium)
- Upstream: https://github.com/Project-Silicium/Mu-Silicium & https://github.com/Project-Silicium/Silicium-ACPI
- Used as the Snapdragon 680 (`SM6225` / `DivarPkg`) EDK2 UEFI base for `Mu-xun-v4.img` (`SimpleFbDxe`, `MassStorage`, `MemoryMapLib`, ACPI base tables).
- `efi/XunBootGraphicsLib` / BootGraphics conventions follow `MsGraphicsPkg` (Microsoft, Intel, BSD-2-Clause-Patent).

## 2. PitchBlack Recovery Project (PBRP) & TeamWin Recovery Project (TWRP)
- Custom recovery base (`pbrp-4.0-xun-ars-v3-los24base.img`) built on the Redmi Pad SE (`xun`) LineageOS 24 device/kernel base with added VINTF manifests (`android.hardware.boot@1.2` QTI HAL + `hwservicemanager`), ConfigFS `mass_storage.0` (UMS) gadget, and CLI partitioning/filesystem utilities (`sgdisk`, `mkfs.fat`, `parted`, `awk`, `avbctl`).

## 3. ntdevlabs/exynos9810-woa (NTDEV) — XunDualBoot UI Assets
- Upstream: https://github.com/ntdevlabs/exynos9810-woa (`tools/twrp-winre`, commit `6e2cacf15f6b99b198ed12ad242da69eb2259bac`, BSD-2-Clause-Patent)
- `efi/XunDualBoot` references `S9WoA Sans` font metrics (`XunFont8x19.h`) derived from Microsoft's open-source **Selawik** (`SIL Open Font License 1.1`, https://github.com/microsoft/Selawik) and WinRE visual design inspiration. No proprietary Segoe UI font files are used.

## 4. KernelZero123 (`UEFI-xun` & `UniXNU-xun`)
- Upstream: https://github.com/KernelZero123/UEFI-xun & https://github.com/KernelZero123/UniXNU-xun
- Initial Redmi Pad SE (`xun`) `xunPkg` memory/configuration references, `SimpleFbRotate`, and hardware DTB/device notes.

## 5. MakrSas (`topaz-woa`)
- Upstream: https://github.com/MakrSas/topaz-woa
- Snapdragon 680 (`SM6225`) Windows on ARM driver architecture, `mu-fat-fixes.patch`, DWC3/ACPI patterns, and Mesa UMD packaging insights.

## 6. Mesa / Freedreno (`max8rr8/mesa` `viogpu_win`)
- Upstream: https://gitlab.freedesktop.org/max8rr8/mesa/-/tree/viogpu_win
- Provides `d3d10umd` + `gdikmt` WDDM user-mode display driver infrastructure combined with `mesa-overlay/` to build `xungpu_d3d10.dll` for Adreno 610 (`XunGpuW`).

## 7. Ecosystem Tools & Community
- **WOA-Project** (`UEFIReader`, https://github.com/WOA-Project/UEFIReader)
- **bkerler** (`edl`, https://github.com/bkerler/edl) — No-auth Qualcomm EDL `9008` rescue workflow for Linux
- **herobuxx** (`mi_driver`, https://github.com/herobuxx/mi_driver) — Xiaomi USB Fastboot/ADB drivers
- **Xiaomi Redmi Pad SE (`xun`) WOA & Custom ROM Community** — Device testing, panel dumps, and feedback
