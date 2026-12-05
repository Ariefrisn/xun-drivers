# EDK2 UEFI (Mu-Silicium), ACPI & XunDualBoot Source for Redmi Pad SE (`xun`)

This directory contains all `xun` UEFI, ACPI, and Dual-Boot bootloader sources:
1. **`Platforms/Xiaomi/xunPkg/`** & **`Silicon/`** & **`Resources/Configs/xun.toml`** — EDK2 `Mu-Silicium` device package, `SimpleFbDxe` (180° landscape rotation + framebuffer base `0x5C000000`), `MassStorage` (`USB` gadget support), `FrameBufferSerialPortLib`, custom `BootLogo.bmp`, dynamic `MemoryMapLib`, and `DivarPkg` (`SM6225`) platform glue.
2. **`ACPI/`** — Hand-tuned `DSDT.dsl` & `AcpiTables.inf` for `xun` (`SDC1` eMMC @ `0x04744000`, `SDC2` MicroSD @ `0x04784000`, `USB0` `PNP0D10` @ `0x04E00000`, `KTZ8866`, `FT8203`/`XUNT0001`, `SH366101`, `TPZG0610` Adreno 610, `WCN3990`, SMMU).
3. **`XunDualBoot/`** — Standalone UEFI boot picker (`BOOTAA64.EFI`, **Silver Frost 2x2** UI) that boots Windows 11, switches safely to Android (`Slot B`), exposes USB Mass Storage (`UMS`), or powers off — **without touching GPT partition tables during Windows boot**.
4. **`scripts/`** — Build helpers (`build_uefi.py`, `pack_v4_uefi.py`, `setup_env.sh`).

## Recompiling `XunDualBoot.efi` (`BOOTAA64.EFI`)

Requires LLVM (`clang.exe`, `lld-link.exe`) + `Mu-Silicium/Mu_Basecore`:

```powershell
cd efi\XunDualBoot
.\build.ps1 -MuBasecore D:\path\to\Mu-Silicium\Mu_Basecore
```

Output: `efi\XunDualBoot\XunDualBoot.efi` -> deploy to ESP as `\EFI\BOOT\BOOTAA64.EFI`.

## Recompiling `Mu-xun-v4.img` (`Mu-Silicium` UEFI)

1. Clone [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium) (with submodules `--recursive`), plus check out ACPICA `iasl` and LLVM/Clang (`CLANGPDB`).
2. Overlay the `xun` files from `efi/`:
   - `efi/Platforms/Xiaomi/xunPkg` -> `Mu-Silicium/Platforms/Xiaomi/xunPkg`
   - `efi/Silicon/Qualcomm/*` & `efi/Silicon/Silicium/*` -> `Mu-Silicium/Silicon/`
   - `efi/Resources/Configs/xun.toml` -> `Mu-Silicium/Resources/Configs/xun.toml`
   - `efi/ACPI/*` -> `Mu-Silicium/Silicium-ACPI/`
   - Extract device-specific proprietary DXEs & `uefiplat.cfg` from your unit's `xbl_a`/`xbl_b` image into `Mu-Silicium/Binaries/xun/` (e.g., via [UEFIReader](https://github.com/WOA-Project/UEFIReader)).
3. Compile ACPI (`DSDT.dsl` -> `DSDT.aml`):
   ```bash
   iasl -ve Silicium-ACPI/Platforms/Xiaomi/xun/DSDT.dsl
   ```
4. Build UEFI boot image (`boot_v1`) and repack to Android Boot Header v4 (`Mu-xun-v4.img`):
   ```bash
   python build_uefi.py -d xun -r RELEASE
   python efi/scripts/pack_v4_uefi.py Mu-xun.img Mu-xun-v4.img
   ```

> Prebuilt binaries (`Mu-xun-v4.img`, `XunDualBoot.efi`, `pbrp-4.0-xun-ars-v3-los24base.img`, `vbmeta_disabled.img`) are also published under **[GitHub Releases](https://github.com/Ariefrisn/xun-drivers/releases)**.
