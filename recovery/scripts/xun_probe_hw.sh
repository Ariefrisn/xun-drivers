#!/system/bin/sh
# Probe hardware details (panel DSI, touch IC, storage size, active slot) and extract
# device-specific /vendor/firmware blobs on Redmi Pad SE (xun) in PBRP/TWRP.

set -eu
export PATH="/tmp/bin:$PATH"
FW_OUT="${1:-/tmp/xun_fw}"
mkdir -p "$FW_OUT"

SLOT="$(getprop ro.boot.slot_suffix 2>/dev/null || echo '')"
DEVICE="$(getprop ro.product.device 2>/dev/null || getprop ro.product.system.device 2>/dev/null || echo 'unknown')"
CMDLINE="$(cat /proc/cmdline 2>/dev/null || true)"

PANEL="unknown"
for tok in $CMDLINE; do
  case "$tok" in
    msm_drm.dsi_display0=*)
      PANEL="${tok#msm_drm.dsi_display0=}"
      PANEL="${PANEL%:}"
      ;;
  esac
done

TOUCH_TYPE="unknown"
case "$PANEL" in
  *42_03_0c*) TOUCH_TYPE="focaltech_ft8203_huaxing" ;;
  *35_03_0b*) TOUCH_TYPE="focaltech_ft8203_boe" ;;
  *36_02_0a*) TOUCH_TYPE="novatek_spi_tianma" ;;
esac

SECTORS="$(cat /sys/block/mmcblk0/size 2>/dev/null || echo 0)"
STORAGE_GIB=$((SECTORS / 2097152))

WAS_MOUNTED=0
if awk '$2=="/vendor"{found=1} END{exit !found}' /proc/mounts 2>/dev/null; then
  WAS_MOUNTED=1
else
  mount -o ro /vendor /vendor 2>/dev/null || true
fi

COPIED=0
if [ -d /vendor/firmware ]; then
  for pat in 'a610_zap.*' 'a630_sqe.fw' 'focaltech_ts_fw*.bin' 'novatek_ts_fw*.bin' 'fs1815.fsm' 'sipa.bin'; do
    for f in /vendor/firmware/$pat; do
      if [ -f "$f" ]; then
        cp -f "$f" "$FW_OUT/"
        COPIED=$((COPIED + 1))
      fi
    done
  done
fi

if [ "$WAS_MOUNTED" -eq 0 ]; then
  umount /vendor 2>/dev/null || true
fi

echo "DEVICE=$DEVICE"
echo "SLOT=$SLOT"
echo "STORAGE_GIB=$STORAGE_GIB"
echo "PANEL=$PANEL"
echo "TOUCH_TYPE=$TOUCH_TYPE"
echo "FW_COPIED=$COPIED"
echo "FW_OUT=$FW_OUT"
