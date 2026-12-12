#!/usr/bin/env bash
# Copy UniXNU + DarwinBoot + the kernel collection onto the ESP from Linux on the Yoga, and arm a one-shot BootNext.
# It never touches BootOrder, firmware partitions, or files outside <ESP>/EFI/UniXNU/ (which it backs up first).
#
#   sudo tools/deploy-esp.sh [--esp /boot] [--no-bootnext]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EFI_OUT="$ROOT/build/efi"
ESP=""
BOOTNEXT=1
while [ $# -gt 0 ]; do
  case "$1" in
    --esp) ESP="$2"; shift 2 ;;
    --no-bootnext) BOOTNEXT=0; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
[ "$(id -u)" = 0 ] || { echo "run with sudo" >&2; exit 1; }
if [ -z "$ESP" ]; then
  for c in /boot /efi /boot/efi; do
    if mountpoint -q "$c" && [ "$(findmnt -no FSTYPE "$c")" = vfat ] && [ -d "$c/EFI" ]; then ESP="$c"; break; fi
  done
fi
[ -n "$ESP" ] && [ -d "$ESP/EFI" ] || { echo "ESP not found; pass --esp <mountpoint>" >&2; exit 1; }

need=(UniXNU.efi DarwinBoot.efi kc-x1e.macho kc-x1e.macho.adt kc-x1e.macho.trustcache)
for f in "${need[@]}"; do [ -f "$EFI_OUT/$f" ] || { echo "missing build/efi/$f (build it first)" >&2; exit 1; }; done
opt=(kc-x1e.macho.gpuaddon)

DST="$ESP/EFI/UniXNU"
TOTAL=$(du -cb "${need[@]/#/$EFI_OUT/}" $(for f in "${opt[@]}"; do [ -f "$EFI_OUT/$f" ] && echo "$EFI_OUT/$f"; done) | tail -1 | cut -f1)
FREE=$(( $(stat -f -c '%a*%S' "$ESP") ))
echo "ESP $ESP: need $((TOTAL / 1048576)) MiB, free $((FREE / 1048576)) MiB"
[ "$FREE" -gt $((TOTAL + 8 * 1048576)) ] || { echo "not enough space on the ESP" >&2; exit 1; }

if [ -d "$DST" ]; then
  BK="$ROOT/build/esp-backup/UniXNU-$(date +%Y%m%d-%H%M%S)"
  mkdir -p "$BK"; cp -a "$DST/." "$BK/"; echo "backed up $DST -> $BK"
fi
mkdir -p "$DST/Drivers" "$DST/Payloads"
install -m 644 "$EFI_OUT/UniXNU.efi" "$DST/UniXNU.efi"
install -m 644 "$EFI_OUT/DarwinBoot.efi" "$DST/Drivers/DarwinBoot.efi"
for f in kc-x1e.macho kc-x1e.macho.adt kc-x1e.macho.trustcache "${opt[@]}"; do
  [ -f "$EFI_OUT/$f" ] && install -m 644 "$EFI_OUT/$f" "$DST/Payloads/$f"
done
install -m 644 "$ROOT/config/unixnu.toml" "$DST/unixnu.toml"
sync
( cd "$EFI_OUT" && sha256sum UniXNU.efi DarwinBoot.efi kc-x1e.macho* ) > /tmp/x1e-src.sha
( cd "$DST" && sha256sum UniXNU.efi Drivers/DarwinBoot.efi Payloads/kc-x1e.macho* ) | sed 's# Drivers/# #; s# Payloads/# #' > /tmp/x1e-dst.sha
diff <(awk '{print $1}' /tmp/x1e-src.sha | sort) <(awk '{print $1}' /tmp/x1e-dst.sha | sort) >/dev/null \
  && echo "SHA-256 verified" || { echo "SHA-256 mismatch after copy" >&2; exit 1; }

[ "$BOOTNEXT" = 1 ] || exit 0
command -v efibootmgr >/dev/null || { echo "install efibootmgr to arm BootNext" >&2; exit 1; }
NUM=$(efibootmgr -v | awk 'tolower($0) ~ /\\efi\\unixnu\\unixnu.efi/ {sub(/^Boot/, "", $1); sub(/\*.*/, "", $1); print $1; exit}')
if [ -z "$NUM" ]; then
  SRC=$(findmnt -no SOURCE "$ESP")
  DISK="/dev/$(lsblk -no PKNAME "$SRC")"
  PART=$(cat "/sys/class/block/$(basename "$SRC")/partition")
  # --create-only: add the entry WITHOUT putting it into BootOrder
  efibootmgr --create-only --disk "$DISK" --part "$PART" --label "UniXNU (macOS)" --loader '\EFI\UniXNU\UniXNU.efi' >/dev/null
  NUM=$(efibootmgr -v | awk 'tolower($0) ~ /\\efi\\unixnu\\unixnu.efi/ {sub(/^Boot/, "", $1); sub(/\*.*/, "", $1); print $1; exit}')
fi
efibootmgr --bootnext "$NUM" >/dev/null
echo "BootNext=$NUM (one shot). BootOrder unchanged: $(efibootmgr | awk '/^BootOrder/ {print $2}')"
echo "Reboot to start macOS; the next boot after that returns to your normal OS."
