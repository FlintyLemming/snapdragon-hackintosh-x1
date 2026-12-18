#!/usr/bin/env bash
# Manage MacBook-Pro-style practical 16:10 HiDPI display override on Snapdragon X laptops:
#   Default (83ED): 2944x1840 (14.5" 16:10 OLED, APP 0x0610 / ProductID 0xa068)
#   --x1407qa:      1920x1200 (14.0" 16:10 LCD,  APP 0x0610 / ProductID 0xa068)
#
# Usage:
#   hidpi-override.sh [--x1407qa] --install   [user@yoga.local]
#   hidpi-override.sh [--x1407qa] --rollback  [user@yoga.local]
#   hidpi-override.sh [--x1407qa] --status    [user@yoga.local]
set -euo pipefail

PROFILE="83ed"
ACTION=""
TARGET=""
for arg in "$@"; do
  case "$arg" in
    --x1407qa)
      PROFILE="x1407qa"
      ;;
    --install|--rollback|--status)
      ACTION="$arg"
      ;;
    *)
      if [ -z "$TARGET" ] && [[ "$arg" != --* ]]; then
        TARGET="$arg"
      else
        echo "Usage: $0 [--x1407qa] [--install|--rollback|--status] [user@host]" >&2
        exit 2
      fi
      ;;
  esac
done
ACTION="${ACTION:---status}"
TARGET="${TARGET:-user@yoga.local}"
KEY="${X1E_LAB_KEY:-$HOME/.ssh/id_ed25519}"
SSH=(ssh -i "$KEY" -o IdentitiesOnly=yes -o ConnectTimeout=5)

OVERRIDE_DIR="/Library/Displays/Contents/Resources/Overrides/DisplayVendorID-610"
OVERRIDE_FILE_A068="$OVERRIDE_DIR/DisplayProductID-a068"
OVERRIDE_FILE_UNKN="$OVERRIDE_DIR/DisplayProductID-756e6b6e"
BACKUP_DIR="/Library/Displays/Contents/Resources/Overrides/.x1e-hidpi-backup"

gen_plist() {
local prod_id="${1:-0x756e6b6e}"
local profile="${2:-83ed}"
python3 - "$prod_id" "$profile" <<'PY'
import plistlib, struct, sys

prod_id = int(sys.argv[1], 0)
profile = sys.argv[2]

if profile == "x1407qa":
    # 5 primary MacBook-Pro-style scaled UI presets for 14" 1920x1200 16:10 LCD
    # (8-byte entries -> Larger Text .. More Space; 1440x900@2x best 14" default)
    product_name = "Built-in LCD Display"
    primary_2x = [
        (3840, 2400),  # 1920x1200 HiDPI (More Space)
        (3360, 2100),  # 1680x1050 HiDPI (Spacious)
        (2880, 1800),  # 1440x900  HiDPI (Default 14" practical)
        (2560, 1600),  # 1280x800  HiDPI (Comfortable larger)
        (2304, 1440),  # 1152x720  HiDPI (Larger Text)
    ]
    extra_2x = [
        (3584, 2240),  # 1792x1120 HiDPI
        (3200, 2000),  # 1600x1000 HiDPI
        (2688, 1680),  # 1344x840  HiDPI
        (2048, 1280),  # 1024x640  HiDPI
    ]
else:
    # 5 primary MacBook-Pro-style scaled UI presets (8-byte entries -> Larger Text .. More Space)
    # Exact 16:10 ratios around native 2944x1840 (1472x920@2x)
    product_name = "Built-in PROLED XDR Display"
    primary_2x = [
        (3840, 2400),  # 1920x1200 HiDPI (More Space)
        (3360, 2100),  # 1680x1050 HiDPI (Spacious practical)
        (2944, 1840),  # 1472x920  HiDPI (Default native 2x)
        (2560, 1600),  # 1280x800  HiDPI (Comfortable larger)
        (2304, 1440),  # 1152x720  HiDPI (Larger Text)
    ]
    # 4 extra practical 16:10 HiDPI steps (12-byte entries with flag 0x1 -> Show All Resolutions)
    extra_2x = [
        (3584, 2240),  # 1792x1120 HiDPI
        (3200, 2000),  # 1600x1000 HiDPI
        (2688, 1680),  # 1344x840  HiDPI
        (2048, 1280),  # 1024x640  HiDPI
    ]

scale_res = []
for w, h in primary_2x:
    scale_res.append(struct.pack('>II', w, h))
for w, h in extra_2x:
    scale_res.append(struct.pack('>III', w, h, 1))

plist = {
    "DisplayProductID": prod_id,
    "DisplayVendorID": 0x0610,
    "DisplayProductName": product_name,
    "IOGFlags": 4,
    "display-refresh-rate-policy": b"\x00\x00\x00\x00\x00\x00\x00\x01",
    "scale-resolutions": scale_res,
}
sys.stdout.buffer.write(plistlib.dumps(plist, fmt=plistlib.FMT_XML))
PY
}

case "$ACTION" in
  --install)
    TMP_UNKN="/tmp/x1e-DisplayProductID-756e6b6e.plist"
    TMP_A068="/tmp/x1e-DisplayProductID-a068.plist"
    gen_plist 0x756e6b6e "$PROFILE" > "$TMP_UNKN"
    gen_plist 0xa068     "$PROFILE" > "$TMP_A068"
    scp -q -i "$KEY" -o IdentitiesOnly=yes -o StrictHostKeyChecking=no "$TMP_UNKN" "$TARGET:/tmp/x1e-DisplayProductID-756e6b6e.plist"
    scp -q -i "$KEY" -o IdentitiesOnly=yes -o StrictHostKeyChecking=no "$TMP_A068" "$TARGET:/tmp/x1e-DisplayProductID-a068.plist"
    rm -f "$TMP_UNKN" "$TMP_A068"
    "${SSH[@]}" "$TARGET" "sudo -n bash -c 'set -eu; mkdir -p \"$OVERRIDE_DIR\" \"$BACKUP_DIR\"; for id in 756e6b6e a068; do for ext in \"\" \".plist\"; do f=\"$OVERRIDE_DIR/DisplayProductID-\${id}\${ext}\"; if [ -f \"\$f\" ] && [ ! -f \"$BACKUP_DIR/DisplayProductID-\${id}\${ext}.orig\" ]; then cp -p \"\$f\" \"$BACKUP_DIR/DisplayProductID-\${id}\${ext}.orig\"; fi; cp \"/tmp/x1e-DisplayProductID-\$id.plist\" \"\$f\"; chown root:wheel \"\$f\"; chmod 644 \"\$f\"; plutil -lint \"\$f\"; done; rm -f \"/tmp/x1e-DisplayProductID-\$id.plist\"; done; echo \"HIDPI_OVERRIDE_INSTALLED ($PROFILE): 756e6b6e + a068 (both plain and .plist)\"'"
    ;;
  --rollback)
    "${SSH[@]}" "$TARGET" "sudo -n bash -c 'set -eu; for id in 756e6b6e a068; do for ext in \"\" \".plist\"; do f=\"$OVERRIDE_DIR/DisplayProductID-\${id}\${ext}\"; if [ -f \"$BACKUP_DIR/DisplayProductID-\${id}\${ext}.orig\" ]; then cp -p \"$BACKUP_DIR/DisplayProductID-\${id}\${ext}.orig\" \"\$f\"; chown root:wheel \"\$f\"; chmod 644 \"\$f\"; else rm -f \"\$f\"; fi; done; done; echo HIDPI_OVERRIDE_ROLLED_BACK'"
    ;;
  --status)
    "${SSH[@]}" "$TARGET" "ls -la '$OVERRIDE_DIR' 2>/dev/null || echo 'NO_OVERRIDE_INSTALLED'; plutil -p '$OVERRIDE_FILE_UNKN' 2>/dev/null || true"
    ;;
  *)
    echo "Usage: $0 [--x1407qa] [--install|--rollback|--status] [user@host]" >&2
    exit 2
    ;;
esac
