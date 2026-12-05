# Changelog & Known Issues (`xun-drivers` / ARS PROJECT WOA)

---

## Changelog (Verified Changes & Fixes)

### UEFI, Dual-Boot & Recovery (`Mu-Silicium`, `XunDualBoot`, `PBRP v3`)
- **`XunDualBoot` Silver Frost 2x2 UI (`73a244e`):** Redesigned UEFI boot picker into a crisp 2x2 portrait card UI with 4 safe options: **Windows 11**, **Android (Slot B)**, **USB Storage (UMS)**, and **Power Off**; uses `S9WoA Sans` / Selawik font metrics (`XunFont8x19.h`).
- **`XunDualBoot` Boot-Loop & Slot Integrity Fixes (`21ed2b3`, `e7324be`, `b745ee6`, `09e8bdf`):**
  - Removed risky live GPT writes on `ACTION_WINDOWS` that caused fastboot boot loops; auto-heals `boot_a` `successful` bit via `SwitchGptActiveSlot` only when missing.
  - Added `[VOL+ x3]` lock guard on **USB Storage (UMS)** mode + UMS watchdog so UMS stays connected reliably.
- **`Mu-Silicium` UEFI (`Mu-xun-v4.img`):**
  - `SimpleFbDxe`: landscape `1200x1920` with hardware/FB 180° rotation (`PcdFrameBufferRotate`), native `xun` `xbl_b` DXE stack (`SdccDxe`, `DisplayDxe`, `ButtonsDxe`, `QcomChargerDxeLA`, etc.).
  - Dynamic DDR memory mapping (`4 / 6 / 8 GB` RAM) & dynamic eMMC `userdata`/`esp`/`win` layout support (`64 / 128 / 256 GB`).
  - Packed as Android Boot Image v4 (`pack_v4_uefi.py`) paired with `vbmeta_disabled.img` (`flags=0x03`) so ABL boots `boot_a` cleanly without AVB `LoadImage` rejection.
- **`PBRP 4.0 ARS v3` (`pbrp-4.0-xun-ars-v3-los24base.img`):**
  - Rebuilt on LineageOS 24 `xun` base with fixed VINTF manifests (`boot-hal-1-2` + `hwservicemanager` running, `Set Boot Slot` returns `status=0`).
  - Full ConfigFS `mass_storage.0` UMS gadget (`pbrp_ums_enable.sh`) + 0 missing ELF deps (`sgdisk`, `mkfs.fat`, `parted`, `awk`, `avbctl`, `make_f2fs`, `twrp`).

### Windows 11 ARM64 Drivers & Toolkit
- **`XunGpuW` + `xungpu_d3d10.dll` (`8afa8a3`..`b17d02a`):** Adreno 610 WDDM 2.x + Mesa Freedreno `d3d10umd`; `KTZ8866` VPOS/VNEG bias kept alive (`0x9E`), direct scanout flip tracking (`g_DirectFlips`), idle/power-off display gating (`PathPoweredOff`), touch-to-wake handshake.
- **`XunTouch` (`8afa8a3`, `f5325ab`):** FocalTech `FT8203` SPI (`QUP0 SE0`, `6.4 MHz`, 62-byte read + CRC16) stabilized at `2ms` polling, 180° coordinate transform + `touch.noflip` override, wake-on-touch hook.
- **`XunButtons` (`fe7ed94`, `7374554`, `d7efcd9`, `84636f4`):**
  - Short Power press sends `Win+L` + panel off (`XunPanelOff`); long press triggers power down.
  - Fixed HID Sensor **3D Accelerometer NAry descriptor** (`fe7ed94`) + `\Callback\XunAccel` bridge from `XunAudio` `SNS_CLIENT_SVC` (`0x190`) enabling **Windows Auto-Rotate**.
- **`XunWifi v0.32` (`08798c9`, `8645453`):** Retry MPSS boot once on warm-restart failure, reset `s_FwReady` on stop, 22 non-DFS active probe scan + `105ms` dwell, 35s scan timeout. *(Note: `XunWifi` and `XunModem` are mutually exclusive—never install both.)*
- **`XunBluetooth v0.34`:** `WCN3990` UART H4/IBS with automatic fallback `2000000` -> `921600` baud; pairing and TWS audio playback working.
- **`XunAudio` & `XunSpeaker v0.38` (`3dec96c`, `02907b4`):** ADSP PAS boot (`adsp_apps` UP), QMI `SNS_CLIENT_SVC` sensor fix (`1714215`), `RX_MACRO` unmute (`0x24`), `WCD937x` + SoundWire Port1 (`0x403`/`0x142C`) + `FS1815`/`sia81xx` runtime amplifier detection.
- **`XunBattery` (`26ed44f`, `7047108`, `1c3e354`):** `SC89890H` + `SC2150` + `WUSB3801` + `SH366101` I2C synchronized via `xun_qup_lock.h` (`\BaseNamedObjects\XunQup0Se1Lock` / `Se2Lock`).
- **`XunUsb v0.1` (`09e8bdf`, `f0cfb1f`, `730d7ba`):** Converted to KMDF LowerFilter for `ACPI\PNP0D10` (`USBXHCI`), SMMU SID `0x120` bypass, SNPS Femto HS PHY + DWC3 Host mode.
- **Deployment & Toolkit (`fe7ed94`, `fde37b2`, `f7bbd80`, `de5f521`, `09e8bdf`):**
  - Fixed `install.cmd` race/BSOD via atomic `install.lock`, duplicate `ROOT\Xun*` node cleanup, `fltmc` admin check across all `.cmd` scripts, `ARS-XUN-Toolkit.ps1` + diagnostics scripts (`Check-Driver-Conflicts.ps1`, `Check-Xun-Logs.ps1`).
  - Disabled excessive runtime file logging in stable drivers (`8afa8a3`, `5763be5`, `6992dfb`).

---

## Known Issues, Limitations & Unsolved Items

To be completely transparent for users and developers:

1. **Tianma Display Panel (`m84_36_02_0a` / Novatek `NVT-ts-spi`) — Touch Not Implemented:**
   - Display output & Adreno 610 GPU work across all 3 panel variants (Huaxing, BOE, Tianma), **but `XunTouch` (`drivers/XunTouch/touch.c`) only supports FocalTech `FT8203` (Huaxing & BOE)**.
   - Tablets with the **Tianma Novatek SPI touchscreen (`novatek_ts_fw_tianma.bin`)** currently have **no Windows touch input** (use a USB/Bluetooth mouse) because no physical Tianma test unit has been available to capture SPI registers/firmware upload behavior.
2. **USB Host / OTG (`XunUsb` & `SC2150` Type-C PD) — Experimental:**
   - `XunUsb` (`v0.1` LowerFilter on `PNP0D10`) brings up DWC3 host mode, but USB OTG reliability varies across units/hubs/cables (`SC2150` TCPC probe can return `c000000e`, causing `tcpc: not found -> cc detect OFF` in `XunBattery` logs). A powered USB OTG hub or reboot with device connected may be required.
3. **Sleep / Modern Standby (`S0ix`):**
   - Full Qualcomm low-power `S0ix` suspend is not implemented. Short-pressing Power locks Windows (`Win+L`) and powers off the panel/backlight (`XunPanelOff`) cleanly, while deeper suspend states remain unimplemented.
4. **Cameras & Hardware Video Codec (`Venus`):**
   - Front/rear cameras (`CSID`/`ISP`/`QUP` camera sensors) and Windows Media Foundation hardware video decode/encode (`Venus` V4L2/MFT) are **not implemented** (software decode works via CPU).
5. **Experimental FastRPC (`Fastrpc.c`) Reverted:**
   - Experimental user/kernel FastRPC probing in `XunAudio` (`Fastrpc.c`) was removed in `02907b4` to preserve stability; `XunAudio` currently runs ADSP PAS + QMI `SNS_CLIENT_SVC` sensors only.
6. **Non-Fatal Driver Log Warnings & Hardware Unit Variance:**
   - **`XunWifi`:** Logs `WDI message 34 (port 0, 16 bytes): not supported` and initial pre-mission `ERROR 9 "End of Transfer"` (non-blocking; Wi-Fi & WPA2 connect normally).
   - **`XunBattery`:** May log `duplicate device node detected, rejecting duplicate instance` if ACPI enumerates a secondary node (safely rejected).
   - **`XunSpeaker` / Panel Brightness:** Audio amplifier revisions (`FS1815` vs `sia81xx`) and panel revisions vary by batch; fallback flags exist (`C:\xun\disp.noflip`, `C:\xun\touch.noflip`, `C:\xun\bl.dcs`, `C:\xun\hall.off`).
7. **MicroSD Card Reader (`SDC2` @ `0x04784000`):**
   - Mapped in `DSDT.dsl` (`QCOM2466`), relies on the inbox Windows SD host controller driver and is less tested than internal eMMC (`SDC1`).
8. **Android Dual-Boot First-Time Encryption (`Format Data`) & Slot A ROMs:**
   - After partitioning, Android (`Slot B`) requires **`Wipe → Format Data → yes`** in PBRP Recovery before its first boot so `/data` and FBE metadata match.
   - If your MIUI/HyperOS/Custom ROM originally lives on **Slot A**, remember Dual-Boot uses `boot_a` for Windows UEFI — flash/install your Android ROM onto **Slot B** in PBRP to use both OSes.
