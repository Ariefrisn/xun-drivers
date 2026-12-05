# PBRP v3 Custom Recovery, VBMeta & Dual-Boot Partition Scripts (`xun`)

This directory documents the **PitchBlack Recovery Project (PBRP 4.0 ARS v3)** recovery build and contains the verified device-side scripts used for **Xiaomi Redmi Pad SE (`xun`)** Windows 11 Dual-Boot setup.

## Why PBRP v3 (`pbrp-4.0-xun-ars-v3-los24base.img`) Is Required

Standard stock MIUI/HyperOS recovery or generic TWRP/LineageOS recovery cannot complete an automated Windows 11 Dual-Boot deploy because they miss one or more required pieces:
1. **A/B Slot Switching (`boot-hal-1-2` + `hwservicemanager`):**
   - `pbrp-4.0-xun-ars-v3-los24base.img` is built on a LineageOS 24 (`xun`) base with fixed VINTF manifests (`system/etc/vintf/manifest.xml` + `vendor/etc/vintf/manifest.xml`), `android.hardware.boot@1.0-impl-1.2-qti.so`, and running `hwservicemanager` + `boot-hal-1-2` so `Set Boot Slot A/B` succeeds with `status=0`.
2. **USB Mass Storage (UMS) Gadget (`mass_storage.0`):**
   - Exposes GPT partitions (`win`, `esp`) directly as USB block devices to the Windows PC (`pbrp_ums_enable.sh`) for fast `DISM /Apply-Image` and offline driver/BCD deployment.
3. **Bundled Recovery Utilities:**
   - Verified with `0` missing ELF dependencies across all binaries: `sgdisk`, `mkfs.fat`, `fsck.fat`, `parted`, `awk`, `make_f2fs`, `twrp`, `avbctl`, `simg2img`, `pigz`, `zip`.
4. **3-Panel Touch Support:**
   - Supports Redmi Pad SE (`xun`) FocalTech `FT8203` (Huaxing / BOE) and Novatek `NT36532` (Tianma) touch panels inside PBRP.

## Booting After Modifying `boot_a` / `recovery` (`vbmeta_disabled.img`)

Redmi Pad SE enforces Android Verified Boot (AVB) in ABL. Flashing `Mu-xun-v4.img` to `boot_a` or custom `PBRP` to `recovery_a/b` requires disabling verity/verification on `vbmeta_a` and `vbmeta_b`:

```bash
fastboot --disable-verity --disable-verification flash vbmeta_a vbmeta_disabled.img
fastboot --disable-verity --disable-verification flash vbmeta_b vbmeta_disabled.img
fastboot flash recovery_a pbrp-4.0-xun-ars-v3-los24base.img
fastboot flash recovery_b pbrp-4.0-xun-ars-v3-los24base.img
```

> Download prebuilt `pbrp-4.0-xun-ars-v3-los24base.img`, `Mu-xun-v4.img`, `vbmeta_disabled.img`, and `BOOTAA64.EFI` from **[GitHub Releases](https://github.com/Ariefrisn/xun-drivers/releases)**.

## Included Device & Unattend Scripts (`recovery/scripts/`)

| File | Purpose |
|---|---|
| `xun_partition.sh` | Dynamic GPT partitioner for `64 / 128 / 256 GB` eMMC (`/dev/block/mmcblk0`). Plans and creates `userdata`, `esp` (`512 MiB` FAT32), and `win` (NTFS), prints GPT/partition GUIDs (`--guids`), and supports `--restore-stock`. |
| `xun_probe_hw.sh` | Reads `/proc/cmdline` (`msm_drm.dsi_display0`) to detect panel (`42_03_0c` Huaxing, `35_03_0b` BOE, `36_02_0a` Tianma), storage size, active slot, and extracts unit firmware from `/vendor/firmware`. |
| `pbrp_ums_enable.sh` | Binds `/dev/block/by-name/{win,esp}` via ConfigFS `/config/usb_gadget/g1/functions/mass_storage.0` (`SELinux` permissive, composite `mass_storage,adb` first with ConfigFS fallback). |
| `unattend.xml` | Windows 11 ARM64 `specialize`/`oobeSystem` unattend template for manual custom ISO deploys. |
