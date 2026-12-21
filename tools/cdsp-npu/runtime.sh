#!/bin/bash
# SPDX-License-Identifier: MIT
# Run on the target macOS X1 machine. No partition, firmware image, boot or launchd changes.
set -euo pipefail
PATH=/usr/bin:/bin:/usr/sbin:/sbin
cd "$(dirname "$0")/../.."
out=build/cdsp-npu
backup=/private/var/db/x1-npu-runtime.previous
fw_x1407qa=/private/var/firmware/qcom/x126100/ASUSTeK/vivobook-16
fw_83ed=/private/var/firmware/qcom/x1e80100/LENOVO/83ED
fail() { echo "$*" >&2; exit 1; }
[[ $(uname -s) == Darwin && $EUID == 0 ]] || fail 'Run with sudo on the target macOS X1 machine.'
if pgrep -x x1-aned >/dev/null || pgrep -x x1-npud >/dev/null || [[ -e /Library/LaunchDaemons/com.x1.aned.plist ]]; then
    fail 'Roll back x1-aned and stop x1-npud first.'
fi
resolve_fw() {
    if [[ ${1:-} == restore && -f $backup/fw_dir ]]; then
        fw=$(<"$backup/fw_dir")
        [[ $fw == /private/var/firmware/qcom/* && $fw != *..* ]] || fail "Unexpected saved firmware dir: $fw"
        return
    fi
    if [[ -n ${X1_CDSP_FW_DIR:-} ]]; then
        fw=$X1_CDSP_FW_DIR
        return
    fi
    case ${X1_BOARD:-} in
        asus-x1407qa) fw=$fw_x1407qa ;;
        lenovo-83ed)  fw=$fw_83ed ;;
        '')
            if [[ -s $fw_x1407qa/qccdsp8380.mbn && ! -s $fw_83ed/qccdsp8380.mbn ]]; then
                fw=$fw_x1407qa
            elif [[ -s $fw_83ed/qccdsp8380.mbn ]]; then
                fw=$fw_83ed
            elif [[ -d $fw_x1407qa ]]; then
                fw=$fw_x1407qa
            else
                fw=$fw_83ed
            fi ;;
        *) fail "Unsupported X1_BOARD=${X1_BOARD}; set X1_CDSP_FW_DIR explicitly." ;;
    esac
}
resolve_fw "${1:-}"
files=(/usr/local/lib/libcdsprpc.dylib /usr/local/bin/x1-npud /usr/local/bin/x1-ane-stat
       /usr/local/libexec/x1-aned /usr/local/lib/dsp/libx1_npu_skel.so "$fw/dsp/libx1_npu_skel.so")
[[ ! -L "$fw/dsp" && ( ! -e "$fw/dsp" || -d "$fw/dsp" ) ]] || fail "Unexpected directory $fw/dsp"
for dst in "${files[@]}"; do
    [[ ! -L $dst && ( ! -e $dst || -f $dst ) ]] || fail "Unexpected destination $dst"
done
restore() {
    [[ -f $backup/complete ]] || fail 'No complete backup.'
    for dst in "${files[@]}"; do
        if [[ -f $backup$dst ]]; then
            mkdir -p "$(dirname "$dst")"
            cp -p "$backup$dst" "$dst"
            cmp "$backup$dst" "$dst"
        elif [[ -f $backup$dst.absent ]]; then
            rm -f "$dst"
        else
            fail "Missing backup for $dst"
        fi
    done
    mv "$backup" "$backup.restored.$(date +%s).$$"
}
case ${1:-} in
    restore) restore; exit 0 ;;
    install) ;;
    *) fail 'Usage: runtime.sh install | restore' ;;
esac
case $(sw_vers -buildVersion) in
    26C60|26C62) ;;
    *) fail 'Only tested with 26C60 or 26C62.' ;;
esac
sysctl -n debug.x1_cdsp_stats | grep -q 'activeNpu=0 ' || fail 'CDSP driver unavailable or in use.'
for f in "$fw/qccdsp8380.mbn" "$fw/cdsp_dtbs.elf" "$out/libx1_npu_skel.so"; do
    [[ -s $f ]] || fail "Missing $f"
done
[[ -s $fw/dsp/fastrpc_shell_unsigned_3 || -s /usr/local/lib/dsp/fastrpc_shell_unsigned_3 ]] || fail 'Missing fastrpc_shell_unsigned_3.'
for f in libcdsprpc.dylib x1-npud x1-ane-stat x1-aned; do
    codesign --verify --strict "$out/$f"
done
ent=$(mktemp)
trap 'rm -f "$ent"' EXIT
codesign -d --entitlements - --xml "$out/x1-aned" >"$ent"
[[ $(/usr/libexec/PlistBuddy -c 'Print :com.apple.ane.iokit-user-access' "$ent") == true ]] || fail 'Missing ANE entitlement.'
mkdir -m 700 "$backup" || fail 'Previous backup exists. Restore it first.'
printf '%s\n' "$fw" >"$backup/fw_dir"
for dst in "${files[@]}"; do
    mkdir -p "$backup$(dirname "$dst")"
    if [[ -f $dst ]]; then cp -p "$dst" "$backup$dst"; else touch "$backup$dst.absent"; fi
done
touch "$backup/complete"
trap 'trap - ERR; restore' ERR
mkdir -p /usr/local/bin /usr/local/lib/dsp /usr/local/libexec "$fw/dsp"
for dst in "${files[@]}"; do
    src=$out/${dst##*/}
    install -o root -g wheel -m 755 "$src" "$dst"
    cmp "$src" "$dst"
done
trap - ERR
echo "Runtime installed (fw=$fw). Backup: $backup"
