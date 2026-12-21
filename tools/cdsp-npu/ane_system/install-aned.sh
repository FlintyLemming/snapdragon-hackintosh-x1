#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Install and activate system-wide x1-aned on target macOS host.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PLIST_SRC="$SCRIPT_DIR/com.x1.aned.plist"
PLIST_DST="/Library/LaunchDaemons/com.x1.aned.plist"
DISABLED_DB="/private/var/db/com.apple.xpc.launchd/disabled.plist"
DISABLED_BAK="/private/var/db/x1-ane-backup-disabled.plist"

if [[ ! -x /usr/local/libexec/x1-aned || ! -f "$PLIST_SRC" ]]; then
    echo "Install the signed /usr/local/libexec/x1-aned and supply $PLIST_SRC first." >&2
    exit 1
fi
plutil -lint "$PLIST_SRC"
codesign --verify --strict /usr/local/libexec/x1-aned
if [[ ! -S /var/run/x1-npud.sock ]] || ! /usr/local/bin/x1-ane-stat | grep -E 'npud +: online .*hmx=1 '; then
    echo "Start the matching x1-npud and verify HMX first." >&2
    exit 1
fi
if [[ -e $PLIST_DST || -e /private/var/db/x1-ane-disabled ]]; then
    echo 'Existing ANE installation or disable flag. Resolve it before switching services.' >&2
    exit 1
fi
if [ ! -f "$DISABLED_BAK" ] && [ -f "$DISABLED_DB" ]; then
    sudo cp -p "$DISABLED_DB" "$DISABLED_BAK"
fi

trap 'bash "$SCRIPT_DIR/rollback-aned.sh"' ERR
sudo launchctl bootout system/com.apple.aned 2>/dev/null || true
sudo launchctl bootout system/com.apple.aneuserd 2>/dev/null || true
sudo launchctl disable system/com.apple.aned
sudo launchctl disable system/com.apple.aneuserd

sudo launchctl bootout system/com.x1.aned 2>/dev/null || true
sudo cp "$PLIST_SRC" "$PLIST_DST"
sudo chown root:wheel "$PLIST_DST"
sudo chmod 644 "$PLIST_DST"
sudo launchctl enable system/com.x1.aned 2>/dev/null || true
sudo launchctl bootstrap system "$PLIST_DST"
sudo launchctl kickstart -k system/com.x1.aned
sleep 2
sudo launchctl print system/com.x1.aned | grep 'state = running'
trap - ERR
