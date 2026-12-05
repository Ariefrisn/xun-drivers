#!/system/bin/sh
# Dynamic GPT auto-partitioner for Xiaomi Redmi Pad SE (xun) in PBRP/TWRP.
# Safely supports 64 GB, 128 GB, and 256 GB eMMC (/dev/block/mmcblk0).
# Uses ONLY verified PBRP binaries: sgdisk (long options), mkfs.fat, twrp, blockdev.
#
# Usage:
#   sh xun_partition.sh --plan <win_gb>
#   sh xun_partition.sh --apply <win_gb> --confirm YES
#   sh xun_partition.sh --format-post
#   sh xun_partition.sh --restore-stock --confirm YES
#   sh xun_partition.sh --format-stock-data
#   sh xun_partition.sh --guids

set -eu
export PATH="/tmp/bin:$PATH"
BLK="/dev/block/mmcblk0"
ESP_MIB=512
MIN_ANDROID_GIB=14
MIN_WIN_GIB=24

MODE=""
WIN_GB=""
CONFIRM=""

while [ $# -gt 0 ]; do
  case "$1" in
    --plan)              MODE="plan";              WIN_GB="${2:-}"; shift 2 ;;
    --apply)             MODE="apply";             WIN_GB="${2:-}"; shift 2 ;;
    --format-post)       MODE="format_post";       shift 1 ;;
    --restore-stock)     MODE="restore_stock";     shift 1 ;;
    --format-stock-data) MODE="format_stock_data"; shift 1 ;;
    --guids)             MODE="guids";             shift 1 ;;
    --confirm)           CONFIRM="${2:-}";         shift 2 ;;
    *) echo "Unknown arg: $1" >&2; exit 2 ;;
  esac
done

[ -n "$MODE" ] || { echo "Usage: $0 --plan <gb> | --apply <gb> --confirm YES | --format-post | --guids" >&2; exit 2; }
[ -b "$BLK" ] || { echo "Block device $BLK not found" >&2; exit 1; }
command -v sgdisk >/dev/null 2>&1 || { echo "sgdisk not found" >&2; exit 1; }

GPT_TXT="$(sgdisk --print "$BLK")"

if [ "$MODE" = "guids" ]; then
  DISK_GUID="$(printf '%s\n' "$GPT_TXT" | awk '/Disk identifier \(GUID\):/{print $4; exit}')"
  ESP_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="esp"{print $1; exit}')"
  WIN_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="win"{print $1; exit}')"
  [ -n "$ESP_NUM" ] && [ -n "$WIN_NUM" ] || { echo "esp or win partition missing" >&2; exit 1; }
  ESP_PART_GUID="$(sgdisk --info="$ESP_NUM" "$BLK" | awk '/Partition unique GUID:/{print $4; exit}')"
  WIN_PART_GUID="$(sgdisk --info="$WIN_NUM" "$BLK" | awk '/Partition unique GUID:/{print $4; exit}')"
  echo "DISK_GUID=$DISK_GUID"
  echo "ESP_NUM=$ESP_NUM"
  echo "ESP_PART_GUID=$ESP_PART_GUID"
  echo "WIN_NUM=$WIN_NUM"
  echo "WIN_PART_GUID=$WIN_PART_GUID"
  exit 0
fi

format_partitions_clean() {
  ud_n="$1"; esp_n="$2"; win_n="$3"
  [ -b "${BLK}p${esp_n}" ] && [ -b "${BLK}p${win_n}" ] || { echo "Partition nodes not ready yet" >&2; return 1; }
  mkfs.fat -F 32 -n ESP "${BLK}p${esp_n}"
  # Pre-seed a clean FAT32 VBR on 'win' so every Windows 10/11 PC auto-assigns a drive letter without nested MBR/GPT
  mkfs.fat -F 32 -n WIN11 "${BLK}p${win_n}"
  # Properly wipe & reformat Android F2FS userdata + metadata encryption keys
  if command -v twrp >/dev/null 2>&1; then
    twrp format data >/dev/null 2>&1 || true
  fi
  if command -v make_f2fs >/dev/null 2>&1; then
    # Fallback verify/format F2FS cleanly if userdata was not mounted/formatted by twrp
    if ! blkid "${BLK}p${ud_n}" 2>/dev/null | grep -qi 'f2fs'; then
      make_f2fs -f -l userdata "${BLK}p${ud_n}" >/dev/null 2>&1 || true
    fi
  fi
  sync
  return 0
}

if [ "$MODE" = "format_post" ]; then
  UD_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="userdata"{print $1; exit}')"
  ESP_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="esp"{print $1; exit}')"
  WIN_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="win"{print $1; exit}')"
  format_partitions_clean "$UD_NUM" "$ESP_NUM" "$WIN_NUM"
  echo "POST_FORMAT_OK=1"
  exit 0
fi

format_userdata_clean() {
  ud_n="$1"
  if command -v twrp >/dev/null 2>&1; then
    twrp format data >/dev/null 2>&1 || true
  fi
  if command -v make_f2fs >/dev/null 2>&1; then
    if ! blkid "${BLK}p${ud_n}" 2>/dev/null | grep -qi 'f2fs'; then
      make_f2fs -f -l userdata "${BLK}p${ud_n}" >/dev/null 2>&1 || true
    fi
  fi
  sync
}

if [ "$MODE" = "format_stock_data" ]; then
  UD_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="userdata"{print $1; exit}')"
  [ -n "$UD_NUM" ] || { echo "userdata partition not found" >&2; exit 1; }
  format_userdata_clean "$UD_NUM"
  echo "STOCK_FORMAT_OK=1"
  exit 0
fi

if [ "$MODE" = "restore_stock" ]; then
  [ "$CONFIRM" = "YES" ] || { echo "Refusing --restore-stock without --confirm YES" >&2; exit 2; }
  UD_LINE="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="userdata"{print $1, $2, $3, $(NF-1); exit}')"
  [ -n "$UD_LINE" ] || { echo "userdata partition not found in GPT" >&2; exit 1; }
  set -- $UD_LINE
  UD_NUM="$1"; UD_START="$2"; UD_CODE="$4"
  UD_TYPE_GUID="$(sgdisk --info="$UD_NUM" "$BLK" | awk '/Partition GUID code:/{print $4; exit}')"
  [ -n "$UD_TYPE_GUID" ] || UD_TYPE_GUID="1B81E7E6-F50D-419B-A739-2AEEF8DA3335"
  ESP_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="esp"{print $1; exit}')"
  WIN_NUM="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="win"{print $1; exit}')"

  for mp in /data /sdcard /storage; do
    umount "$mp" >/dev/null 2>&1 || umount -f "$mp" >/dev/null 2>&1 || true
  done

  ARGS=""
  [ -n "$WIN_NUM" ] && ARGS="$ARGS --delete=$WIN_NUM"
  [ -n "$ESP_NUM" ] && ARGS="$ARGS --delete=$ESP_NUM"
  ARGS="$ARGS --delete=$UD_NUM --new=${UD_NUM}:${UD_START}:0 --typecode=${UD_NUM}:${UD_TYPE_GUID} --change-name=${UD_NUM}:userdata"
  # shellcheck disable=SC2086
  sgdisk $ARGS "$BLK" >/dev/null
  sync

  NEED_REBOOT=0
  if command -v blockdev >/dev/null 2>&1; then
    blockdev --rereadpt "$BLK" >/dev/null 2>&1 || NEED_REBOOT=1
  else
    NEED_REBOOT=1
  fi
  if [ "$NEED_REBOOT" = "0" ]; then
    sleep 1
    format_userdata_clean "$UD_NUM"
  fi
  echo "RESTORE_STOCK_APPLIED=1"
  echo "NEED_REBOOT=$NEED_REBOOT"
  exit 0
fi

case "$WIN_GB" in
  ''|*[!0-9]*) echo "Invalid Windows size (integer GiB required): '$WIN_GB'" >&2; exit 2 ;;
esac
command -v mkfs.fat >/dev/null 2>&1 || { echo "mkfs.fat not found" >&2; exit 1; }

SEC_SZ="$(printf '%s\n' "$GPT_TXT" | awk '/Sector size/{sub(/\/.*/,"",$4); gsub(/[^0-9]/,"",$4); print $4; exit}')"
[ "$SEC_SZ" = "512" ] || { echo "Unexpected sector size '$SEC_SZ' (expected 512)" >&2; exit 1; }

LAST_USABLE="$(printf '%s\n' "$GPT_TXT" | awk '/last usable sector is/{gsub(/[^0-9]/,"",$NF); print $NF; exit}')"
[ -n "$LAST_USABLE" ] || { echo "Failed to parse last usable sector" >&2; exit 1; }

# Parse userdata + tail partitions dynamically ($NF is always partition name)
UD_LINE="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="userdata"{print $1, $2, $3, $(NF-1); exit}')"
if [ -n "$UD_LINE" ]; then
  set -- $UD_LINE
  UD_NUM="$1"
  UD_START="$2"
  CUR_UD_END="$3"
  UD_CODE="$4"
  UD_INFO="$(sgdisk --info="$UD_NUM" "$BLK")"
  UD_TYPE_GUID="$(printf '%s\n' "$UD_INFO" | awk '/Partition GUID code:/{print $4; exit}')"
  [ -n "$UD_TYPE_GUID" ] || UD_TYPE_GUID="1B81E7E6-F50D-419B-A739-2AEEF8DA3335"
else
  # Recover cleanly if userdata was deleted by an interrupted previous run
  SUPER_LINE="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="super"{print $1, $3; exit}')"
  [ -n "$SUPER_LINE" ] || { echo "Neither 'userdata' nor 'super' found in GPT!" >&2; exit 1; }
  set -- $SUPER_LINE
  UD_NUM="$(($1 + 1))"
  UD_START="$(($2 + 1))"
  CUR_UD_END="$LAST_USABLE"
  UD_CODE="FFFF"
  UD_TYPE_GUID="1B81E7E6-F50D-419B-A739-2AEEF8DA3335"
fi

ESP_LINE="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="esp"{print $1, $2, $3; exit}')"
WIN_LINE="$(printf '%s\n' "$GPT_TXT" | awk '$1 ~ /^[0-9]+$/ && $NF=="win"{print $1, $2, $3; exit}')"

UNEXPECTED="$(printf '%s\n' "$GPT_TXT" | awk -v ud="$UD_NUM" '$1 ~ /^[0-9]+$/ && $1 >= ud && $NF != "userdata" && $NF != "esp" && $NF != "win" {print $1":"$NF}')"
if [ -n "$UNEXPECTED" ]; then
  echo "Refusing: unexpected partition(s) after userdata: $UNEXPECTED" >&2
  exit 1
fi

ALIGN=2048 # 1 MiB alignment in 512-byte sectors
ESP_SECTORS=$((ESP_MIB * 2048))
REQ_WIN_SECTORS=$((WIN_GB * 2097152))

RAW_ESP_START=$((LAST_USABLE - ESP_SECTORS - REQ_WIN_SECTORS + 1))
ESP_START=$(((RAW_ESP_START / ALIGN) * ALIGN))
ESP_END=$((ESP_START + ESP_SECTORS - 1))
WIN_START=$((ESP_END + 1))
WIN_END="$LAST_USABLE"
NEW_UD_END=$((ESP_START - 1))

NEW_UD_SECTORS=$((NEW_UD_END - UD_START + 1))
ACTUAL_WIN_SECTORS=$((WIN_END - WIN_START + 1))
MIN_UD_SECTORS=$((MIN_ANDROID_GIB * 2097152))
MIN_WIN_SECTORS=$((MIN_WIN_GIB * 2097152))

ESP_NUM=$((UD_NUM + 1))
WIN_NUM=$((UD_NUM + 2))

TOTAL_AVAIL_GIB=$(((LAST_USABLE - UD_START + 1) / 2097152))
NEW_UD_GIB=$((NEW_UD_SECTORS / 2097152))
ACTUAL_WIN_GIB=$((ACTUAL_WIN_SECTORS / 2097152))

echo "MODE=$MODE"
echo "BLK=$BLK"
echo "TOTAL_USER_POOL_GIB=$TOTAL_AVAIL_GIB"
echo "UD_NUM=$UD_NUM"
echo "UD_TYPE_GUID=$UD_TYPE_GUID"
echo "UD_START=$UD_START"
echo "NEW_UD_END=$NEW_UD_END"
echo "NEW_UD_GIB=$NEW_UD_GIB"
echo "ESP_NUM=$ESP_NUM"
echo "ESP_START=$ESP_START"
echo "ESP_END=$ESP_END"
echo "ESP_MIB=$ESP_MIB"
echo "WIN_NUM=$WIN_NUM"
echo "WIN_START=$WIN_START"
echo "WIN_END=$WIN_END"
echo "WIN_GIB=$ACTUAL_WIN_GIB"
echo "EXISTING_ESP=$([ -n "$ESP_LINE" ] && echo 1 || echo 0)"
echo "EXISTING_WIN=$([ -n "$WIN_LINE" ] && echo 1 || echo 0)"
CUR_UD_GIB=0
if [ -n "$UD_LINE" ]; then
  CUR_UD_GIB=$(((CUR_UD_END - UD_START + 1) / 2097152))
fi
CUR_ESP_MIB=0
if [ -n "$ESP_LINE" ]; then
  set -- $ESP_LINE
  CUR_ESP_MIB=$((($3 - $2 + 1) / 2048))
fi
CUR_WIN_GIB=0
if [ -n "$WIN_LINE" ]; then
  set -- $WIN_LINE
  CUR_WIN_GIB=$((($3 - $2 + 1) / 2097152))
fi
echo "EXISTING_USERDATA_GIB=$CUR_UD_GIB"
echo "EXISTING_ESP_MIB=$CUR_ESP_MIB"
echo "EXISTING_WIN_GIB=$CUR_WIN_GIB"

if [ "$ACTUAL_WIN_SECTORS" -lt "$MIN_WIN_SECTORS" ]; then
  echo "ERROR: Requested Windows size too small (${ACTUAL_WIN_GIB} GiB < ${MIN_WIN_GIB} GiB min)" >&2
  exit 1
fi
if [ "$NEW_UD_SECTORS" -lt "$MIN_UD_SECTORS" ]; then
  echo "ERROR: Not enough space left for Android userdata (${NEW_UD_GIB} GiB < ${MIN_ANDROID_GIB} GiB min)" >&2
  exit 1
fi

if [ "$MODE" = "plan" ]; then
  exit 0
fi

[ "$CONFIRM" = "YES" ] || { echo "Apply aborted: pass --confirm YES" >&2; exit 2; }

sgdisk --backup=/tmp/gpt_pre_ars.bin "$BLK"

for mp in /data /sdcard /storage /esp /win; do
  umount -f "$mp" 2>/dev/null || umount -l "$mp" 2>/dev/null || true
done
for pnum in "$WIN_NUM" "$ESP_NUM" "$UD_NUM"; do
  for m in $(awk -v d="${BLK}p${pnum}" '$1==d{print $2}' /proc/mounts 2>/dev/null); do
    umount -f "$m" 2>/dev/null || umount -l "$m" 2>/dev/null || true
  done
done

MAX_ENTS="$(printf '%s\n' "$GPT_TXT" | awk '/Partition table holds up to/{print $6; exit}')"
if [ -n "$MAX_ENTS" ] && [ "$MAX_ENTS" -lt "$WIN_NUM" ]; then
  sgdisk --resize-table=128 "$BLK"
fi

if [ -n "$WIN_LINE" ]; then
  W_CUR="$(printf '%s\n' "$WIN_LINE" | awk '{print $1}')"
  sgdisk --delete="$W_CUR" "$BLK"
fi
if [ -n "$ESP_LINE" ]; then
  E_CUR="$(printf '%s\n' "$ESP_LINE" | awk '{print $1}')"
  sgdisk --delete="$E_CUR" "$BLK"
fi
if [ -n "$UD_LINE" ]; then
  sgdisk --delete="$UD_NUM" "$BLK"
fi

sgdisk \
  --new="${UD_NUM}:${UD_START}:${NEW_UD_END}" \
  --typecode="${UD_NUM}:${UD_TYPE_GUID}" \
  --change-name="${UD_NUM}:userdata" \
  --new="${ESP_NUM}:${ESP_START}:${ESP_END}" \
  --typecode="${ESP_NUM}:EF00" \
  --change-name="${ESP_NUM}:esp" \
  --new="${WIN_NUM}:${WIN_START}:${WIN_END}" \
  --typecode="${WIN_NUM}:0700" \
  --change-name="${WIN_NUM}:win" \
  "$BLK"

sgdisk --verify "$BLK" || true
sync
blockdev --rereadpt "$BLK" 2>/dev/null || true
sleep 2

NEED_REBOOT=0
if [ ! -b "${BLK}p${ESP_NUM}" ] || [ ! -b "${BLK}p${WIN_NUM}" ]; then
  NEED_REBOOT=1
fi

if [ "$NEED_REBOOT" -eq 0 ]; then
  format_partitions_clean "$UD_NUM" "$ESP_NUM" "$WIN_NUM"
fi

echo "PARTITION_APPLIED=1"
echo "NEED_REBOOT=$NEED_REBOOT"
