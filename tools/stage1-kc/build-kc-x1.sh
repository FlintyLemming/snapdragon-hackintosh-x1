#!/usr/bin/env bash
# 在本仓库 build/xnu-x1/ 与 build/efi/ 下独立构建阶段 1.3 MH_FILESET Kernel Collection：
# 1. 确保基础内核已编译（含 mockfs），用 kc27-layout.py 计算 KC 段布局 segaddrs.sh / segaddrs.json；
# 2. 开启 XNU_NATIVE_TRUST_CACHE=1 并注入 XNU_KC_SEGADDRS 链接 kernel-x1-kc.macho（若段槽移动自动二次重链）；
# 3. 编译净室 X1SoftwareAES 原生 kext 对象并生成本地 JSON 描述文件；
# 4. 合成 build/efi/kc-x1.macho（MH_FILESET）与 build/efi/kc-x1.macho.adt。
# 27.3 候选用 X1_KC_PROFILE=26C60，对照用 26C60-control，产物在 build/xnu-x1/<配置>/efi。
# 启用三口 USB4 / 雷电 4 驱动（仅支持 X1_BOARD=lenovo-83ed）：先用 tools/usb4/extract-uc-fw.sh 提取固件，再加 X1_BOARD=lenovo-83ed X1_KC_PROFILE=26C60 X1_USB4=1。
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DVM="${DVM_DIR:-$HOME/Documents/Github/xnulinux-dvm}"
source "$ROOT/tools/stage1-kernel/x1-profile.sh"
export PYTHONDONTWRITEBYTECODE=1

X1_BOARD="${X1_BOARD:-${X1E_BOARD:-asus-x1407qa}}"
case "$X1_BOARD" in
  lenovo-83ed|asus-x1407qa) ;;
  *) echo "ERROR: unsupported X1_BOARD='$X1_BOARD' (expected asus-x1407qa or lenovo-83ed)" >&2; exit 1 ;;
esac
export X1_BOARD

X1_WINDOW_GIB="${X1_WINDOW_GIB:-${X1E_WINDOW_GIB:-8}}"
X1_NO_I2C_HID="${X1_NO_I2C_HID:-${X1E_NO_I2C_HID:-0}}"
X1_NVME_READONLY="${X1_NVME_READONLY:-${X1E_NVME_READONLY:-0}}"
export X1_WINDOW_GIB X1_NO_I2C_HID X1_NVME_READONLY

if [ "$X1_BOARD" = "asus-x1407qa" ]; then
  # WCN6855 uses the GPL-separated ath11k backend; default WIFI_ADDON=0 unless explicitly overridden
  # (WIFI_ADDON=1 builds ath11k objects + WCN6855 Wi-Fi/BT addon; WIFI_ADDON=0 BT_ADDON=1 builds BT-only addon).
  WIFI_ADDON="${WIFI_ADDON:-0}"
  WIFI_BACKEND="${WIFI_BACKEND:-ath11k}"
  # Default BT_ADDON=1 on asus-x1407qa when WCN6855 BT firmware exists locally (or explicitly overridden).
  BT_FW_DIR="${BT_FW_DIR:-/lib/firmware/qca}"
  if [ -z "${BT_ADDON+x}" ]; then
    if [ -f "$BT_FW_DIR/wcnhpbtfw21.tlv" ] || [ -f "$BT_FW_DIR/wcnhpbtfw21.tlv.xz" ] || [ -f "$BT_FW_DIR/wcnhpbtfw21.tlv.zst" ]; then
      BT_ADDON=1
    else
      BT_ADDON=0
    fi
  fi
  # BOE 0x0929 SDR LCD panel (and 26C62 WindowServer) uses sRGB gamut unless explicitly overridden.
  X1_DISPLAY_GAMUT="${X1_DISPLAY_GAMUT:-${X1E_DISPLAY_GAMUT:-sRGB}}"
else
  WIFI_ADDON="${WIFI_ADDON:-1}"
  WIFI_BACKEND="${WIFI_BACKEND:-ath12k}"
  BT_ADDON="${BT_ADDON:-0}"
  X1_DISPLAY_GAMUT="${X1_DISPLAY_GAMUT:-${X1E_DISPLAY_GAMUT:-}}"
fi
export WIFI_ADDON WIFI_BACKEND BT_ADDON X1_DISPLAY_GAMUT

# Optional 3-port USB4 / Thunderbolt 4 build (lenovo-83ed only; default 0, legacy X1E_USB4* env fallback).
X1_USB4="${X1_USB4:-${X1E_USB4:-0}}"
X1_USB4_U1="${X1_USB4_U1:-${X1E_USB4_U1:-0}}"
X1_USB4_FW_CHECK="${X1_USB4_FW_CHECK:-${X1E_USB4_FW_CHECK:-0}}"
X1_USB4_ID_CHECK="${X1_USB4_ID_CHECK:-${X1E_USB4_ID_CHECK:-0}}"
X1_USB4_COLD_CHECK="${X1_USB4_COLD_CHECK:-${X1E_USB4_COLD_CHECK:-0}}"
X1_USB4_HANDOFF="${X1_USB4_HANDOFF:-${X1E_USB4_HANDOFF:-0}}"
X1_USB4_R1="${X1_USB4_R1:-${X1E_USB4_R1:-0}}"
X1_USB4_PORT2="${X1_USB4_PORT2:-${X1E_USB4_PORT2:-0}}"
if [ "$X1_USB4" = "1" ]; then
  X1_USB4_U1=1
  X1_USB4_FW_CHECK=1
  X1_USB4_ID_CHECK=1
  X1_USB4_COLD_CHECK=1
  X1_USB4_HANDOFF=1
  X1_USB4_R1=1
fi
export X1_USB4 X1_USB4_U1 X1_USB4_FW_CHECK X1_USB4_ID_CHECK X1_USB4_COLD_CHECK X1_USB4_HANDOFF X1_USB4_R1 X1_USB4_PORT2
USB4_ADDON=()
if [ "$X1_USB4" = "1" ] || [ "$X1_USB4_U1" = "1" ] || [ "$X1_USB4_FW_CHECK" = "1" ] || \
   [ "$X1_USB4_ID_CHECK" = "1" ] || [ "$X1_USB4_COLD_CHECK" = "1" ] || \
   [ "$X1_USB4_HANDOFF" = "1" ] || [ "$X1_USB4_R1" = "1" ] || [ "$X1_USB4_PORT2" = "1" ]; then
  if [ "$X1_BOARD" != "lenovo-83ed" ]; then
    echo "ERROR: X1_USB4=1 is only supported on X1_BOARD=lenovo-83ed (X1_BOARD=$X1_BOARD lacks Purwa USB4 router/retimer/TLMM/bus-mapping support)" >&2
    exit 1
  fi
fi
if [ "$X1_USB4_U1" = "1" ]; then
  [[ "${X1_KC_PROFILE:-legacy}" == 26C60 ]] || { echo 'USB4 U1 requires X1_KC_PROFILE=26C60' >&2; exit 1; }
fi
if [ "$X1_USB4_FW_CHECK" = "1" ]; then
  [[ "$X1_USB4_U1" == 1 && "${WIFI_ADDON:-1}" == 1 ]] || {
    echo 'USB4 firmware check requires X1_USB4_U1=1 and WIFI_ADDON=1' >&2; exit 1; }
  USB4_ADDON+=(--usb4-uc)
fi
if [ "$X1_USB4_ID_CHECK" = "1" ] && [ "$X1_USB4_FW_CHECK" != "1" ]; then
  echo 'USB4 identity check requires X1_USB4_FW_CHECK=1' >&2; exit 1
fi
if [ "$X1_USB4_COLD_CHECK" = "1" ] && [ "$X1_USB4_ID_CHECK" != "1" ]; then
  echo 'USB4 cold check requires X1_USB4_ID_CHECK=1' >&2; exit 1
fi
if [ "$X1_USB4_HANDOFF" = "1" ] && [ "$X1_USB4_COLD_CHECK" != "1" ] && [ "$X1_USB4_PORT2" != "1" ]; then
  echo 'USB4 handoff requires X1_USB4_COLD_CHECK=1' >&2; exit 1
fi
if [ "$X1_USB4_R1" = "1" ] && [ "$X1_USB4_HANDOFF" != "1" ]; then
  echo 'USB4 R1 requires X1_USB4_HANDOFF=1' >&2; exit 1
fi
if [ "$X1_USB4_PORT2" = "1" ]; then
  [[ "$X1_USB4_U1" == 1 && "$X1_USB4_FW_CHECK" == 0 && "${WIFI_ADDON:-1}" == 1 ]] || {
    echo 'Port 2 requires X1_USB4_U1=1, X1_USB4_FW_CHECK=0, WIFI_ADDON=1' >&2; exit 1; }
fi

# 每台机器自己的序列号、MAC 前缀与磁盘布局（tools/gen-identity.py + tools/detect-disk-layout.py 生成）
MACHINE_ENV="${X1_MACHINE_ENV:-${X1E_MACHINE_ENV:-$ROOT/config/machine.env}}"
[ -f "$MACHINE_ENV" ] || { echo "ERROR: missing $MACHINE_ENV (cp config/machine.env.example config/machine.env, then run tools/gen-identity.py and tools/detect-disk-layout.py)" >&2; exit 1; }
set -a; source "$MACHINE_ENV"; set +a
# Legacy config/machine.env compatibility: fall back to X1E_* when X1_* is unset.
for _k in SERIAL MLB ECID MAC_PREFIX ROOT_UUID BOOT_UUID APFS_CONTAINER_UUID \
          NVME_SAFE_FIRST NVME_SAFE_LAST NVME_LOG_RING_LBA; do
  _new="X1_${_k}"
  _old="X1E_${_k}"
  if [ -z "${!_new:-}" ] && [ -n "${!_old:-}" ]; then
    export "${_new}=${!_old}"
  fi
done
REQUIRED_ENV=(X1_SERIAL X1_MLB X1_ECID X1_MAC_PREFIX)
if [ "$X1_NVME_READONLY" != "1" ]; then
  REQUIRED_ENV+=(X1_ROOT_UUID X1_BOOT_UUID X1_APFS_CONTAINER_UUID \
                 X1_NVME_SAFE_FIRST X1_NVME_SAFE_LAST X1_NVME_LOG_RING_LBA)
fi
for v in "${REQUIRED_ENV[@]}"; do
  [ -n "${!v:-}" ] || { echo "ERROR: $v is empty in $MACHINE_ENV" >&2; exit 1; }
done
LAA_PREFIX="$(echo "$X1_MAC_PREFIX" | awk -F: '{printf "0x%s,0x%s,0x%s,0x%s", $1, $2, $3, $4}')"
KEXT_DEFINES="-DX1_LAA_PREFIX=$LAA_PREFIX"
if [ "$X1_NVME_READONLY" != "1" ]; then
  KEXT_DEFINES="$KEXT_DEFINES -DX1_NVME_SAFE_FIRST=${X1_NVME_SAFE_FIRST}ULL -DX1_NVME_SAFE_LAST=${X1_NVME_SAFE_LAST}ULL -DX1_NVME_LOG_RING_LBA=${X1_NVME_LOG_RING_LBA}ULL -DX1_APFS_CONTAINER_UUID='\"${X1_APFS_CONTAINER_UUID}\"'"
fi
if [ "$X1_BOARD" = "asus-x1407qa" ]; then
  KEXT_DEFINES="$KEXT_DEFINES -DX1_BOARD_ASUS_X1407QA=1"
fi
export X1_KEXT_DEFINES="$KEXT_DEFINES"

if grep -q '^xnu ' /proc/modules 2>/dev/null; then
  echo "ERROR: hosted xnu.ko is currently running; refusing heavy KC build." >&2
  exit 1
fi

[ -f "$KC27_BIN" ] || { echo "ERROR: missing Apple macOS 27 kernelcache at $KC27_BIN" >&2; exit 1; }
if [[ "${X1_KC_PROFILE:-legacy}" == 26C60 ]]; then
  echo "96d4d0ca6f528aebf92d6ed4cd6c0abce454d044f85d0c89cb117187ff771c3c  $KC27_BIN" | sha256sum -c -
fi
mkdir -p "$WORK" "$OUT_EFI"

KCONF="${KERNEL_CONFIG:-DEVELOPMENT}"
KCONF_LC="${KCONF,,}"
KCONF_SUFFIX=""
if [ "$KCONF" != "DEVELOPMENT" ]; then KCONF_SUFFIX="-${KCONF_LC}"; fi
KC_KERNEL="$WORK/kernel-x1-kc${KCONF_SUFFIX}.macho"
SEG_SH="$WORK/segaddrs${KCONF_SUFFIX}.sh"
SEG_JSON="$WORK/segaddrs${KCONF_SUFFIX}.json"

USB4_DIR="$ROOT/tools/stage1-kc/native-usb4"
USB4_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1Usb4"
export USB4_DIR USB4_OUT
mkdir -p "$USB4_OUT"

if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  [[ -s "$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.trustcache" ]] || {
    echo "Run tools/build-trustcache.py --ipsw <26C60 IPSW> --out $OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.trustcache first" >&2
    exit 1
  }
fi

kernel_layout() {
  python3 "$ROOT/tools/stage1-kc/kc_layout_x1.py" "$DVM" "$KC27_BIN" "$1" --write "$SEG_SH"
}

if [ "${KC_ONLY:-0}" != "1" ] || [ ! -f "$KC_KERNEL" ] || [ ! -f "$SEG_JSON" ]; then
  echo "==> [1/5] Building standalone kernel-x1.macho (with mockfs) to measure segment sizes..."
  XNU_NATIVE_TRUST_CACHE=0 KERNEL_OUT="$OUT_EFI/kernel-x1${KCONF_SUFFIX}.macho" \
    bash "$ROOT/tools/stage1-kernel/build-xnu-x1.sh"

  echo "==> [2/5] Computing kc27 segment layout from kernel-x1.macho..."
  kernel_layout "$OUT_EFI/kernel-x1${KCONF_SUFFIX}.macho"

  echo "==> [3/5] Linking segmented KC kernel (XNU_NATIVE_TRUST_CACHE=1)..."
  XNU_NATIVE_TRUST_CACHE=1 XNU_KC_SEGADDRS="$(bash "$SEG_SH")" KERNEL_OUT="$KC_KERNEL" \
    bash "$ROOT/tools/stage1-kernel/build-xnu-x1.sh"

  # 校验重链后的分段内核是否使布局偏移发生变化；若变化则用新 segaddrs 再链一次确保 100% 吻合
  SEG_BEFORE="$(sha256sum "$SEG_SH" | awk '{print $1}')"
  kernel_layout "$KC_KERNEL"
  SEG_AFTER="$(sha256sum "$SEG_SH" | awk '{print $1}')"
  if [ "$SEG_BEFORE" != "$SEG_AFTER" ]; then
    echo "==> Segment layout shifted after first KC link; relinking kernel-x1-kc.macho..."
    XNU_NATIVE_TRUST_CACHE=1 XNU_KC_SEGADDRS="$(bash "$SEG_SH")" KERNEL_OUT="$KC_KERNEL" \
      bash "$ROOT/tools/stage1-kernel/build-xnu-x1.sh"
    kernel_layout "$KC_KERNEL"
    if [[ "$(sha256sum "$SEG_SH" | awk '{print $1}')" != "$SEG_AFTER" ]]; then
      echo 'ERROR: kernel segment layout did not converge' >&2
      exit 1
    fi
  fi
fi

grep -aqF "Darwin Kernel Version $DARWIN_VERSION:" "$KC_KERNEL" || {
  echo "ERROR: wrong Darwin release in $KC_KERNEL, rebuild without KC_ONLY" >&2
  exit 1
}

echo "==> [4/5] Compiling clean-room X1SoftwareAES and X1PlatformStandIn native kexts..."
RECIPE="$WORK/obj/${KCONF}_ARM64_BCM2837/iokit/${KCONF}/IOPlatformExpert.cpo.json"
AES_SRC="$ROOT/tools/stage1-kc/native-aes/X1SoftwareAES.cpp"
STANDIN_SRC="$ROOT/tools/stage1-kc/native-aes/X1PlatformStandIn.cpp"
AES_INC="$ROOT/tools/stage1-kc/native-aes"
AES_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1SoftwareAES"
STANDIN_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1PlatformStandIn"
NVME_SRC="$ROOT/tools/stage1-kc/native-nvme/X1NVMeBlock.cpp"
NVME_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1NVMeBlock"
DISP_SRC="$ROOT/tools/stage1-kc/native-display/X1GopDisplay.cpp"
DISP_INC="$ROOT/tools/stage1-kc/native-display"
DISP_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1GopDisplay"
METAL_SRC="$ROOT/tools/stage1-kc/native-display/X1CpuMetal.cpp"
METAL_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1CpuMetal"
EAN_SRC="$ROOT/tools/stage1-kc/native-aes/X1EAN.cpp"
EAN_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1EAN"
NET_SRC="$ROOT/tools/stage1-kc/native-display/X1Ethernet.cpp"
NET_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1Ethernet"
HID_DIR="$ROOT/tools/stage1-kc/native-input"
HID_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1I2CHID"
USB_SRC="$ROOT/tools/stage1-kc/native-usb/X1UsbXhci.cpp"
USB_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1UsbXhci"
GPU_PROBE_SRC="$ROOT/tools/stage1-kc/native-gpu/X1AdrenoProbe.cpp"
GPU_PROBE_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1AdrenoProbe"
WIFI_PROBE_SRC="$ROOT/tools/stage1-kc/native-wifi/X1WifiProbe.cpp"
WIFI_PROBE_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1WifiProbe"
export WIFI_PROBE_SRC WIFI_PROBE_OUT
WIFI_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1Wifi"
export WIFI_OUT ROOT
mkdir -p "$WIFI_OUT"
BT_DIR="$ROOT/tools/stage1-kc/native-bt"
BT_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1Bluetooth"
export BT_DIR BT_OUT
mkdir -p "$BT_OUT"
if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  CDSP_DIR="$ROOT/tools/stage1-kc/native-cdsp"
  CDSP_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1CdspNpu"
  export CDSP_DIR CDSP_OUT
  mkdir -p "$CDSP_OUT"
fi
CAMERA_DIR="$ROOT/tools/stage1-kc/native-camera"
CAMERA_OUT="$WORK/native-kexts${KCONF_SUFFIX}/X1Camera"
export CAMERA_DIR CAMERA_OUT
if [[ -n "${X1_CAMERA_LINUX:-}" ]]; then
  mkdir -p "$CAMERA_OUT"
  sensor="$X1_CAMERA_LINUX/drivers/media/i2c/ov02c10.c"
  phy="$X1_CAMERA_LINUX/drivers/media/platform/qcom/camss/camss-csiphy-3ph-1-0.c"
  if command -v sha256sum >/dev/null 2>&1; then
    CAM_SHA_CHECK=(sha256sum -c -)
  else
    CAM_SHA_CHECK=(shasum -a 256 -c -)
  fi
  echo "dad178adde33b0c5f5e179830187e2a42bddb7fa40686ce1a7b906caf14346d3  $sensor" | "${CAM_SHA_CHECK[@]}"
  echo "7b1fc8f45d02bd861455ab90ca509e3a688e1714290121e6f7319c8a10091d71  $phy" | "${CAM_SHA_CHECK[@]}"
  python3 "$CAMERA_DIR/gen-ov02c10-regs.py" "$sensor" "$CAMERA_OUT/X1CameraOv02c10Regs.h"
  python3 "$CAMERA_DIR/gen-csiphy-x1-lanes.py" "$phy" "$CAMERA_OUT/X1CameraCsiphyLanes.h"
fi
# Stage 5 W4: Ath12kWifi / Ath11k backend (GPL-2.0, independent component) objects; prepared once in build/ath12k/src
python3 -I "$ROOT/tools/stage5-wifi/build-ath12k-objs.py" --backend "$WIFI_BACKEND" --incremental-awdl
SDK_KERN_INC="$DVM/toolchains/sdks/MacOSX26.1.sdk/System/Library/Frameworks/Kernel.framework/Headers"
NET_INC="$WORK/inc-net"
mkdir -p "$AES_OUT" "$STANDIN_OUT" "$NVME_OUT" "$DISP_OUT" "$METAL_OUT" "$EAN_OUT" "$NET_OUT" "$HID_OUT" "$USB_OUT" "$GPU_PROBE_OUT" "$WIFI_PROBE_OUT" "$NET_INC/IOKit"
# X1Ethernet needs Apple's open-source IONetworkingFamily-188 headers (APSL-2.0); the SDK's copy lacks the reserved
# vtable slots it links against (_RESERVEDIONetworkController5 ...). Fetched once into build/.
NET_HEADERS="${IONETWORKING_DIR:-$ROOT/build/IONetworkingFamily-188}"
if [ ! -f "$NET_HEADERS/IOEthernetController.h" ]; then
  git clone -q --depth 1 --branch IONetworkingFamily-188 https://github.com/apple-oss-distributions/IONetworkingFamily.git "$NET_HEADERS"
fi
if [ ! -e "$NET_INC/IOKit/network" ]; then
  ln -s "$NET_HEADERS" "$NET_INC/IOKit/network"
fi
if [ ! -f "$USB_OUT/OriginalUsbXhciABI.h" ]; then
  python3 "$ROOT/refs/lenzhang_UniXNU-xiaomipad8pro/tooling/k27/xhci-abi.py" header \
    --abi "$ROOT/refs/lenzhang_UniXNU-xiaomipad8pro/data/usb-xhci/abi-26C5035r-mac17j.json" \
    --out "$USB_OUT"
fi

python3 - "$RECIPE" "$AES_SRC" "$STANDIN_SRC" "$AES_INC" "$AES_OUT" "$STANDIN_OUT" "$NVME_SRC" "$NVME_OUT" "$SDK_KERN_INC" "$DISP_SRC" "$DISP_INC" "$DISP_OUT" "$METAL_SRC" "$METAL_OUT" "$EAN_SRC" "$EAN_OUT" "$NET_SRC" "$NET_OUT" "$NET_INC" "$HID_DIR" "$HID_OUT" "$USB_SRC" "$USB_OUT" "$GPU_PROBE_SRC" "$GPU_PROBE_OUT" <<'PY'
import json
import lzma
import os
import shlex
import subprocess
import sys
from pathlib import Path

recipe_path = Path(sys.argv[1])
aes_src = Path(sys.argv[2]).resolve()
standin_src = Path(sys.argv[3]).resolve()
inc_dir = Path(sys.argv[4]).resolve()
aes_out = Path(sys.argv[5]).resolve()
standin_out = Path(sys.argv[6]).resolve()
nvme_src = Path(sys.argv[7]).resolve()
nvme_out = Path(sys.argv[8]).resolve()
sdk_kern_inc = Path(sys.argv[9]).resolve()
disp_src = Path(sys.argv[10]).resolve()
disp_inc = Path(sys.argv[11]).resolve()
disp_out = Path(sys.argv[12]).resolve()
metal_src = Path(sys.argv[13]).resolve()
metal_out = Path(sys.argv[14]).resolve()
ean_src = Path(sys.argv[15]).resolve()
ean_out = Path(sys.argv[16]).resolve()
net_src = Path(sys.argv[17]).resolve()
net_out = Path(sys.argv[18]).resolve()
net_inc = Path(sys.argv[19]).resolve()
hid_dir = Path(sys.argv[20]).resolve()
hid_out = Path(sys.argv[21]).resolve()
usb_src = Path(sys.argv[22]).resolve()
usb_out = Path(sys.argv[23]).resolve()

record = json.JSONDecoder().raw_decode(recipe_path.read_text())[0]

def compile_obj(src_path: Path, obj_path: Path, extra_flags=None, is_c: bool = False):
    cmd, args, idx = [], record["arguments"], 0
    while idx < len(args):
        val = args[idx]
        if val == record["file"]:
            if is_c:
                cmd += ["-x", "c", "-std=gnu11"]
            cmd.append(str(src_path))
        elif val == "-o":
            cmd += ["-o", str(obj_path)]
            idx += 1
        elif val in ("-MF", "-MJ", "-MT", "-MQ"):
            idx += 1
        elif val == "-Xclang" and args[idx + 1].startswith("-W"):
            idx += 1
        elif is_c and (val.startswith("-std=") or val in ("-fapple-kext", "-fno-exceptions", "-fno-rtti", "-fcheck-new", "-fno-use-cxa-atexit", "-faligned-allocation") or val.startswith("-stdlib=")):
            pass
        elif is_c and val == "-x":
            idx += 1
        elif val not in ("-MD", "-MMD", "-MP", "-g") and not val.startswith("-W"):
            cmd.append(val)
        idx += 1

    cmd += [
        "-I", str(net_inc),
        "-I", str(inc_dir),
        "-I", str(disp_inc),
        "-isystem", str(sdk_kern_inc),
        "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
        "-Wno-c99-designator", "-Wno-reorder-init-list",
        "-Wno-deprecated-enum-enum-conversion", "-Wno-unnecessary-virtual-specifier",
        "-Wno-missing-designated-field-initializers", "-Wno-unused-but-set-global",
        "-Wno-unknown-warning-option",
    ]
    cmd += shlex.split(os.environ.get("X1_KEXT_DEFINES", ""))
    if extra_flags:
        cmd += extra_flags
    env = dict(os.environ, CCC_OVERRIDE_OPTIONS="+-Wno-error=missing-designated-field-initializers")
    res = subprocess.run(cmd, cwd=record["directory"], capture_output=True, text=True, env=env)
    if res.returncode != 0:
        sys.stderr.write(res.stdout + res.stderr)
        sys.exit(res.returncode)
    print(f"  compiled {src_path.name} -> {obj_path}")

aes_obj = aes_out / "X1SoftwareAES.o"
compile_obj(aes_src, aes_obj)
(aes_out / "objects.json").write_text(json.dumps([str(aes_obj)], indent=2) + "\n")
(aes_out / "X1SoftwareAES.json").write_text(json.dumps({
    "name": "X1SoftwareAES",
    "bundle": "com.x1.driver.SoftwareAES",
    "version": "1.0.0",
    "objects": str(aes_out / "objects.json"),
    "start": "_x1_native_aes_start",
    "stop": "_x1_native_aes_stop",
    "libraries": {
        "com.apple.iokit.IOCryptoAcceleratorFamily": "1.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1SoftwareAES": {
            "CFBundleIdentifier": "com.x1.driver.SoftwareAES",
            "IOClass": "X1SoftwareAES",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOBSD",
            "IOProbeScore": 1000,
            "IOMatchCategory": "X1SoftwareAES"
        }
    },
    "vtable": {
        "class": "X1SoftwareAES",
        "base": "IOAESAccelerator",
        "base_kext": "com.apple.iokit.IOCryptoAcceleratorFamily",
        "slots": 285,
        "ignore_slots": [16]
    }
}, indent=2) + "\n")

standin_obj = standin_out / "X1PlatformStandIn.o"
compile_obj(standin_src, standin_obj)
(standin_out / "objects.json").write_text(json.dumps([str(standin_obj)], indent=2) + "\n")
(standin_out / "X1PlatformStandIn.json").write_text(json.dumps({
    "name": "X1PlatformStandIn",
    "bundle": "com.x1.driver.PlatformStandIn",
    "version": "1.0.0",
    "objects": str(standin_out / "objects.json"),
    "start": "_x1_standin_start",
    "stop": "_x1_standin_stop",
    "stands_in_for": [
        "com.apple.driver.AppleARMPlatform",
        "com.apple.driver.AppleSMC",
        "com.apple.driver.AppleIISController",
        "com.apple.driver.AppleAudioClockLibs"
    ],
    "libraries": {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0"
    },
    "personalities": {}
}, indent=2) + "\n")

# stage 2.2a: read-only NVMe IOBlockStorageDevice (adopts SN740/PC711 after ExitBootServices, publishes /dev/disk0)
nvme_obj = nvme_out / "X1NVMeBlock.o"
nvme_flags = []
if os.environ.get("X1_NVME_READONLY") == "1":
    nvme_flags.append("-DX1_NVME_READONLY=1")
    nvme_flags.append(f'-DX1_APFS_CONTAINER_UUID="{os.environ.get("X1_APFS_CONTAINER_UUID", "")}"')
compile_obj(nvme_src, nvme_obj, extra_flags=nvme_flags)
(nvme_out / "objects.json").write_text(json.dumps([str(nvme_obj)], indent=2) + "\n")
(nvme_out / "X1NVMeBlock.json").write_text(json.dumps({
    "name": "X1NVMeBlock",
    "bundle": "com.x1.driver.NVMeBlock",
    "version": "1.0.0",
    "objects": str(nvme_out / "objects.json"),
    "start": "_x1_nvme_block_start",
    "stop": "_x1_nvme_block_stop",
    "libraries": {
        "com.apple.iokit.IOStorageFamily": "1.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1NVMeBlock": {
            "CFBundleIdentifier": "com.x1.driver.NVMeBlock",
            "IOClass": "X1NVMeBlock",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "X1NVMeBlock"
        }
    }
}, indent=2) + "\n")

# stage 3.1: bare-metal GOP display (IOMobileFramebufferLegacy) + software Metal device (XnuCpuMetal)
disp_obj = disp_out / "X1GopDisplay.o"
handoff_flags = ["-DX1_USB4_HANDOFF=1"] if os.environ.get("X1_USB4_HANDOFF") == "1" else []
port2_observer = os.environ.get("X1_USB4_PORT2") == "1"
if port2_observer:
    handoff_flags = ["-DX1_USB4_HANDOFF=1", "-DX1_USB4_PORT2=1"]
disp_flags = handoff_flags.copy()
if os.environ.get("X1_KC_PROFILE") == "26C60":
    disp_flags.append("-DX1_IOMFB_26C60=1")
compile_obj(disp_src, disp_obj, extra_flags=disp_flags)
disp_objs = [str(disp_obj)]
for c_name in ("QcomGlink.c", "QcomMdt.c", "QcomQmp.c", "QcomRpmh.c", "QcomSmem.c", "QcomSmp2p.c", "QcomQrtr.c", "X1AdspFw.c", "X1FastRpcCore.c"):
    c_src = disp_src.parent / c_name
    c_obj = disp_out / (Path(c_name).stem + ".o")
    compile_obj(c_src, c_obj, is_c=True)
    disp_objs.append(str(c_obj))
for c_name in ("X1Gpr.c", "X1AudioReach.c"):
    c_src = disp_src.parent.parent / "native-audio" / c_name
    c_obj = disp_out / (Path(c_name).stem + ".o")
    compile_obj(c_src, c_obj, is_c=True)
    disp_objs.append(str(c_obj))
for c_name in ("X1Vpu33Hfi.c",):
    c_src = disp_src.parent.parent / "native-video" / c_name
    c_obj = disp_out / (Path(c_name).stem + ".o")
    compile_obj(c_src, c_obj, is_c=True)
    disp_objs.append(str(c_obj))
(disp_out / "objects.json").write_text(json.dumps(disp_objs, indent=2) + "\n")
(disp_out / "X1GopDisplay.json").write_text(json.dumps({
    "name": "X1GopDisplay",
    "bundle": "com.x1.driver.GopDisplay",
    "version": "1.0.0",
    "objects": str(disp_out / "objects.json"),
    "start": "_x1_gop_display_start",
    "stop": "_x1_gop_display_stop",
    "stands_in_for": [
        "com.apple.driver.AppleSMC"
    ],
    "libraries": {
        "com.apple.iokit.IOAVFamily": "1.0.0",
        "com.apple.iokit.IOHIDFamily": "2.0.0",
        "com.apple.iokit.IOMobileGraphicsFamily": "1.0.0",
        "com.apple.iokit.IOSurface": "1.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "AppleParavirtGPU": {
            "CFBundleIdentifier": "com.x1.driver.GopDisplay",
            "IOClass": "AppleParavirtGPU",
            "IOProviderClass": "IOPlatformDevice",
            "IONameMatch": "paravirtualizedgraphics,gpu"
        },
        "XnuDisplay": {
            "CFBundleIdentifier": "com.x1.driver.GopDisplay",
            "IOClass": "AppleParavirtDisplay",
            "IOProviderClass": "AppleParavirtGPU"
        },
        "X1AmbientLightService": {
            "CFBundleIdentifier": "com.x1.driver.GopDisplay",
            "IOClass": "X1AmbientLightService",
            "IOProviderClass": "IOHIDInterface",
            "PrimaryUsagePage": 32,
            "PrimaryUsage": 65,
            "VendorID": 1452,
            "HIDServiceSupport": True,
            "IOCFPlugInTypes": {
                "0516B563-B15B-11DA-96EB-0014519758EF": "AppleHIDALSService.kext/Contents/PlugIns/AppleHIDALS.plugin"
            }
        }
    },
    "vtable": {
        "class": "XnuDisplay",
        "base": "IOMobileFramebufferLegacy",
        "base_kext": "com.apple.iokit.IOMobileGraphicsFamily",
        "slots": 483,
        "ignore_slots": [16]
    }
}, indent=2) + "\n")

metal_obj = metal_out / "X1CpuMetal.o"
compile_obj(metal_src, metal_obj)
(metal_out / "objects.json").write_text(json.dumps([str(metal_obj)], indent=2) + "\n")
(metal_out / "X1CpuMetal.json").write_text(json.dumps({
    "name": "X1CpuMetal",
    "bundle": "com.x1.driver.CpuMetal",
    "version": "1.0.0",
    "objects": str(metal_out / "objects.json"),
    "start": "_x1_cpumetal_start",
    "stop": "_x1_cpumetal_stop",
    "libraries": {
        "com.apple.iokit.IOGraphicsFamily": "1.0.0b1",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0"
    },
    "personalities": {
        "X1CpuMetal": {
            "CFBundleIdentifier": "com.x1.driver.CpuMetal",
            "IOClass": "XnuCpuMetalAccelerator",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "IOAccelerator",
            "MetalPluginName": "XnuCpuMetal",
            "MetalPluginClassName": "XnuCpuMetalDevice"
        }
    },
    "vtable": {
        "class": "XnuCpuMetalAccelerator",
        "base": "IOAccelerator",
        "base_kext": "com.apple.iokit.IOGraphicsFamily",
        "slots": 272,
        "ignore_slots": [16]
    }
}, indent=2) + "\n")

ean_obj = ean_out / "X1EAN.o"
compile_obj(ean_src, ean_obj)
(ean_out / "objects.json").write_text(json.dumps([str(ean_obj)], indent=2) + "\n")
(ean_out / "X1EAN.json").write_text(json.dumps({
    "name": "X1EAN",
    "bundle": "com.x1.driver.EAN",
    "version": "1.0.0",
    "objects": str(ean_out / "objects.json"),
    "start": "_x1_ean_start",
    "stop": "_x1_ean_stop",
    "libraries": {
        "com.apple.iokit.AppleVirtIOStorage": "1.0.0",
        "com.apple.driver.AppleVirtualPlatform": "1.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1 ReadOnly SysCfg": {
            "CFBundleIdentifier": "com.x1.driver.EAN",
            "IOClass": "AppleDiagnosticDataAccessReadOnly",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "AppleDiagnosticDataAccessReadOnly"
        },
        "X1EAN": {
            "CFBundleIdentifier": "com.x1.driver.EAN",
            "IOClass": "X1EAN",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "X1EAN"
        }
    }
}, indent=2) + "\n")

net_obj = net_out / "X1Ethernet.o"
compile_obj(net_src, net_obj)
(net_out / "objects.json").write_text(json.dumps([str(net_obj)], indent=2) + "\n")
(net_out / "X1Ethernet.json").write_text(json.dumps({
    "name": "X1Ethernet",
    "bundle": "com.x1.driver.Ethernet",
    "version": "1.0.0",
    "objects": str(net_out / "objects.json"),
    "start": "_x1_ethernet_start",
    "stop": "_x1_ethernet_stop",
    "libraries": {
        "com.apple.iokit.IONetworkingFamily": "1.0.0b1",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1Ethernet": {
            "CFBundleIdentifier": "com.x1.driver.Ethernet",
            "IOClass": "X1Ethernet",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOBSD",
            "IOMatchCategory": "X1Ethernet"
        }
    },
    "patch_personalities": {
        "com.apple.iokit.IOTimeSyncFamily": {
            "IOTimeSyncRootService": {
                "IOResourceMatch": "X1Ethernet"
            }
        }
    },
    "vtable": [{
        "class": "X1Ethernet",
        "base": "IOEthernetController",
        "base_kext": "com.apple.iokit.IONetworkingFamily",
        "slots": 400,
        "ignore_slots": [16]
    }, {
        "class": "X1WifiInterface",
        "base": "IOEthernetInterface",
        "base_kext": "com.apple.iokit.IONetworkingFamily",
        "slots": 346,
        "ignore_slots": [16]
    }]
}, indent=2) + "\n")

# stage 3.2: GENI I2C HID keyboard + Precision Touchpad / Apple Multitouch driver (MIT, adapted from SnapI2CHID)
hid_flags = ["-I", str(hid_dir), "-I", str(hid_dir / "include"), "-Wno-sign-compare", "-Wno-missing-field-initializers"]
if os.environ.get("X1_TRACKPAD_TEST") == "1":
    hid_flags.append("-DX1_TRACKPAD_TEST=1")
hid_objs = []
hid_cpp_obj = hid_out / "SnapI2CHID.o"
compile_obj(hid_dir / "SnapI2CHID.cpp", hid_cpp_obj, extra_flags=hid_flags + ["-DSNAP_I2C_HID_LATENCY=1"])
hid_objs.append(str(hid_cpp_obj))
for cname in ("geni-i2c", "hid-rdesc", "i2c-hid", "hid-keyboard", "hid-pointer", "hid-ptp", "hid-mt2"):
    c_obj = hid_out / f"{cname}.o"
    compile_obj(hid_dir / f"{cname}.c", c_obj, extra_flags=hid_flags, is_c=True)
    hid_objs.append(str(c_obj))
(hid_out / "objects.json").write_text(json.dumps(hid_objs, indent=2) + "\n")
(hid_out / "X1I2CHID.json").write_text(json.dumps({
    "name": "X1I2CHID",
    "bundle": "com.x1.driver.I2CHID",
    "version": "1.0.0",
    "objects": str(hid_out / "objects.json"),
    "start": "_x1_i2c_hid_start",
    "stop": "_x1_i2c_hid_stop",
    "libraries": {
        "com.apple.iokit.IOHIDFamily": "2.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "SnapI2CHIDBus": {
            "CFBundleIdentifier": "com.x1.driver.I2CHID",
            "IOClass": "SnapI2CHIDBus",
            "IOProviderClass": "IOPlatformDevice",
            "IONameMatch": "snapintosh,geni-i2c-hid"
        }
    }
}, indent=2) + "\n")

# stage 3.3: Qualcomm X1E80100 DWC3 xHCI host controller bridge (AppleUSBXHCI 3-slot subclass + polled-IRQ nub)
usb_obj = usb_out / "X1UsbXhci.o"
usb_abi = (usb_out / "OriginalUsbXhciABI.h").read_text()
# xhci-abi.py renders every slot it does not gate as opaque. X1UsbXhci also overrides slots 418 / 420, whose
# real symbols in abi-26C5035r-mac17j.json are __ZN12AppleUSBXHCI9regRead32Eyj / __ZN12AppleUSBXHCI10regWrite32Eyjj
# (PORTSC filtering for the Type-C ports): name them here instead of in a hand-edited header.
for opaque, named in (("virtual void opaque418_122748();", "virtual uint32_t regRead32(uint64_t, uint32_t);"),
                      ("virtual void opaque420_269576();", "virtual void regWrite32(uint64_t, uint32_t, uint32_t);")):
    if usb_abi.count(opaque) == 1:
        usb_abi = usb_abi.replace(opaque, named)
    elif usb_abi.count(named) != 1:
        raise SystemExit(f"Unrecognized AppleUSBXHCI ABI slot: {opaque}")
device_slot = "virtual void opaque299_340410();"
if usb_abi.count(device_slot) != 1:
    raise SystemExit("Unrecognized AppleUSBXHCI device ABI")
usb_abi = usb_abi.replace(device_slot,
    "virtual IOUSBHostDevice *opaque299_226219(unsigned int, unsigned short, unsigned int);")
(usb_out / "X1UsbXhciABI.h").write_text(usb_abi)
usb_flags = ["-I", str(usb_out), "-Wno-deprecated-declarations"] + handoff_flags
if os.environ.get("X1_USB_TOUCH_TEST") == "1":
    usb_flags.append("-DX1_USB_TOUCH_TEST=1")
compile_obj(usb_src, usb_obj, extra_flags=usb_flags)
# Remap synthetic opaque<slot>_* and inherited IOService override symbols in X1UsbXhci.o directly to real AppleUSBXHCI/AppleUSBHostController symbols
abi_path = usb_src.parents[3] / "refs/lenzhang_UniXNU-xiaomipad8pro/data/usb-xhci/abi-26C5035r-mac17j.json"
abi_data = json.loads(abi_path.read_text())
nm_out = subprocess.check_output(["llvm-nm", "-u", str(usb_obj)], text=True)
import re as _re
# Build method-suffix -> real symbol map for slots inherited from AppleUSBHostController
svc_remap = {}
for slot_idx, (_, _, real_sym) in enumerate(abi_data["slots"]):
    if real_sym.startswith("__ZN22AppleUSBHostController"):
        svc_remap["__ZN12AppleUSBXHCI" + real_sym[len("__ZN22AppleUSBHostController"):]] = real_sym
    elif real_sym.startswith("__ZNK22AppleUSBHostController"):
        svc_remap["__ZNK12AppleUSBXHCI" + real_sym[len("__ZNK22AppleUSBHostController"):]] = real_sym
redefs = []
for line in nm_out.splitlines():
    sym = line.strip()
    m = _re.search(r"opaque(\d+)_", sym)
    if m:
        slot = int(m.group(1))
        real_sym = abi_data["slots"][slot][2]
        redefs.append(f"{sym} {real_sym}\n")
    elif sym in svc_remap:
        redefs.append(f"{sym} {svc_remap[sym]}\n")
redef_file = usb_out / "redefs.txt"
redef_file.write_text("".join(redefs))
subprocess.check_call(["llvm-objcopy", f"--redefine-syms={redef_file}", str(usb_obj)])
print(f"  remapped {len(redefs)} AppleUSBXHCI/AppleUSBHostController vtable symbols in {usb_obj.name}")
(usb_out / "objects.json").write_text(json.dumps([str(usb_obj)], indent=2) + "\n")
(usb_out / "X1UsbXhci.json").write_text(json.dumps({
    "name": "X1UsbXhci",
    "bundle": "com.x1.driver.UsbXhci",
    "version": "1.0.0",
    "objects": str(usb_out / "objects.json"),
    "start": "_x1_usb_xhci_start",
    "stop": "_x1_usb_xhci_stop",
    "libraries": {
        "com.apple.driver.usb.AppleUSBXHCI": "1.2",
        "com.apple.iokit.IOHIDFamily": "2.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1UsbManager": {
            "CFBundleIdentifier": "com.x1.driver.UsbXhci",
            "IOClass": "X1UsbManager",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOBSD",
            "IOMatchCategory": "X1UsbManager"
        },
        "X1UsbXhci": {
            "CFBundleIdentifier": "com.x1.driver.UsbXhci",
            "IOClass": "X1UsbXhci",
            "IOProviderClass": "X1UsbXhciNub",
            "IOProbeScore": 1000
        },
        "X1UsbTouchNative": {
            "CFBundleIdentifier": "com.x1.driver.UsbXhci",
            "IOClass": "X1UsbTouchNative",
            "IOProviderClass": "IOHIDInterface",
            "IOPropertyMatch": {
                "VendorID": 0x32d7,
                "ProductID": 0x10,
                "PrimaryUsagePage": 13,
                "PrimaryUsage": 4,
                "MaxInputReportSize": 64
            },
            "IOProbeScore": 100000
        },
        "X1GenericUSBHID": {
            "CFBundleIdentifier": "com.apple.driver.usb.IOUSBHostHIDDevice",
            "IOClass": "IOUSBHostHIDDevice",
            "IOProviderClass": "IOUSBHostInterface",
            "bInterfaceClass": 3,
            "IOProbeScore": 10000
        }
    },
    "vtable": [{
        "class": "X1UsbXhci",
        "base": "AppleUSBXHCI",
        "base_kext": "com.apple.driver.usb.AppleUSBXHCI",
        "slots": 427,
        "ignore_slots": [16]
    }, {
        "class": "X1UsbTouchDevice",
        "base": "IOUSBHostDevice",
        "base_kext": "com.apple.iokit.IOUSBHostFamily",
        "slots": 420,
        "ignore_slots": [16]
    }, {
        "class": "X1UsbTouchNative",
        "base": "IOHIDDevice",
        "base_kext": "com.apple.iokit.IOHIDFamily",
        "slots": 334,
        "ignore_slots": [16]
    }]
}, indent=2) + "\n")

# stage 4.1-4.3: Adreno X1-85 hardware probe & GMU/CP/SQE/ZAP bring-up
gpu_probe_src = Path(sys.argv[24]).resolve()
gpu_probe_dir = gpu_probe_src.parent
gpu_probe_out = Path(sys.argv[25]).resolve()
gpu_probe_obj = gpu_probe_out / "X1AdrenoProbe.o"
gpu_gmu_src = gpu_probe_dir / "X1AdrenoGmu.cpp"
gpu_gmu_obj = gpu_probe_out / "X1AdrenoGmu.o"
gpu_cp_src = gpu_probe_dir / "X1AdrenoCp.cpp"
gpu_cp_obj = gpu_probe_out / "X1AdrenoCp.o"
gpu_svc_src = gpu_probe_dir / "X1AdrenoService.cpp"
gpu_svc_obj = gpu_probe_out / "X1AdrenoService.o"
board = os.environ.get("X1_BOARD", "asus-x1407qa")
gpu_fw_c = gpu_probe_out / f"gpu_fw_blobs_{board}.c"
gpu_fw_obj = gpu_probe_out / f"gpu_fw_blobs_{board}.o"

# Generate build-time firmware blobs from local /lib/firmware (never committed to git).
# Keyed by X1_BOARD so switching boards never reuses stale blobs, with automatic .xz
# decompression fallback (e.g. qcdxkmsucpurwa.mbn.xz on Purwa) and clean 0-byte stubs
# when firmware is absent on the build host.
if board == "lenovo-83ed":
    fw_specs = [
        ("x1_gmu_fw", Path("/lib/firmware/qcom/gen70500_gmu.bin")),
        ("x1_sqe_fw", Path("/lib/firmware/qcom/gen70500_sqe.fw")),
        ("x1_zap_fw", Path("/lib/firmware/qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn")),
    ]
elif board == "asus-x1407qa":
    fw_specs = [
        ("x1_gmu_fw", Path("/lib/firmware/qcom/gen71500_gmu.bin")),
        ("x1_sqe_fw", Path("/lib/firmware/qcom/gen71500_sqe.fw")),
        ("x1_zap_fw", Path("/lib/firmware/qcom/x126100/ASUSTeK/vivobook-16/qcdxkmsucpurwa.mbn")),
    ]
else:
    fw_specs = [
        ("x1_gmu_fw", None),
        ("x1_sqe_fw", None),
        ("x1_zap_fw", None),
    ]
parts = [f"/* Generated for X1_BOARD={board} */\n#include <stdint.h>\n"]
for sym, fpath in fw_specs:
    raw = b""
    if fpath is not None:
        if fpath.is_file():
            raw = fpath.read_bytes()
        else:
            xz_path = Path(f"{fpath}.xz")
            if xz_path.is_file():
                raw = lzma.decompress(xz_path.read_bytes())
    parts.append(f"const uint32_t {sym}_size = {len(raw)}u;\n")
    parts.append(f"const uint8_t {sym}[] = {{\n")
    if raw:
        for i in range(0, len(raw), 16):
            chunk = raw[i:i+16]
            parts.append("  " + ",".join(f"0x{b:02x}" for b in chunk) + ",\n")
    else:
        parts.append("  0x00\n")
    parts.append("};\n")
gpu_fw_text = "".join(parts)
if not gpu_fw_c.exists() or gpu_fw_c.read_text() != gpu_fw_text:
    gpu_fw_c.write_text(gpu_fw_text)

compile_obj(gpu_probe_src, gpu_probe_obj, extra_flags=[f"-I{gpu_probe_dir}"])
compile_obj(gpu_gmu_src, gpu_gmu_obj, extra_flags=[f"-I{gpu_probe_dir}"])
compile_obj(gpu_cp_src, gpu_cp_obj, extra_flags=[f"-I{gpu_probe_dir}"])
compile_obj(gpu_svc_src, gpu_svc_obj, extra_flags=[f"-I{gpu_probe_dir}"])
compile_obj(gpu_fw_c, gpu_fw_obj, is_c=True)
(gpu_probe_out / "objects.json").write_text(json.dumps([str(gpu_probe_obj), str(gpu_gmu_obj), str(gpu_cp_obj), str(gpu_svc_obj), str(gpu_fw_obj)], indent=2) + "\n")
(gpu_probe_out / "X1AdrenoProbe.json").write_text(json.dumps({
    "name": "X1AdrenoProbe",
    "bundle": "com.x1.driver.AdrenoProbe",
    "version": "1.0.0",
    "objects": str(gpu_probe_out / "objects.json"),
    "start": "_x1_adreno_probe_start",
    "stop": "_x1_adreno_probe_stop",
    "libraries": {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1AdrenoProbe": {
            "CFBundleIdentifier": "com.x1.driver.AdrenoProbe",
            "IOClass": "X1AdrenoProbe",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOBSD",
            "IOMatchCategory": "X1AdrenoProbe"
        }
    }
}, indent=2) + "\n")

# stage 5 W0: WCN7850 / PCIe4 read-only probe
wifi_src = Path(os.environ["WIFI_PROBE_SRC"]).resolve()
wifi_out = Path(os.environ["WIFI_PROBE_OUT"]).resolve()
wifi_obj = wifi_out / "X1WifiProbe.o"
compile_obj(wifi_src, wifi_obj)
(wifi_out / "objects.json").write_text(json.dumps([str(wifi_obj)], indent=2) + "\n")
(wifi_out / "X1WifiProbe.json").write_text(json.dumps({
    "name": "X1WifiProbe",
    "bundle": "com.x1.driver.WifiProbe",
    "version": "1.0.0",
    "objects": str(wifi_out / "objects.json"),
    "start": "_x1_wifi_probe_start",
    "stop": "_x1_wifi_probe_stop",
    "libraries": {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1WifiProbe": {
            "CFBundleIdentifier": "com.x1.driver.WifiProbe",
            "IOClass": "X1WifiProbe",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "X1WifiProbe"
        }
    }
}, indent=2) + "\n")

# stage 5 W4: X1Wifi board kext + Ath12kWifi objects + firmware blobs
root = Path(os.environ["ROOT"])
wsrc = root / "tools/stage1-kc/native-wifi"
wout = Path(os.environ["WIFI_OUT"]).resolve()
wobj = wout / "X1Wifi.o"
compile_obj(wsrc / "X1Wifi.cpp", wobj, extra_flags=[f"-I{root}/build/ath12k/src/include"])
# W6: Apple80211 requests for airportd (menu-bar Wi-Fi); ported from UniXNU sheng WifiNet.cpp (BSD-2-Clause-Patent)
a80211_obj = wout / "X1Apple80211.o"
compile_obj(wsrc / "X1Apple80211.cpp", a80211_obj, extra_flags=[f"-I{root}/build/ath12k/src/include"])
# AirDrop A2: software AWDL (awdl0) bridge; ported from UniXNU sheng WifiAwdl.cpp (BSD-2-Clause-Patent)
awdl_obj = wout / "X1WifiAwdl.o"
compile_obj(wsrc / "X1WifiAwdl.cpp", awdl_obj, extra_flags=[f"-I{root}/build/ath12k/src/include"])
wifi_backend = os.environ.get("WIFI_BACKEND", "ath12k")
ath = json.loads((root / "build" / wifi_backend / "obj/objects.json").read_text())
(wout / "objects.json").write_text(json.dumps([str(wobj), str(a80211_obj), str(awdl_obj), *ath], indent=2) + "\n")
(wout / "X1Wifi.json").write_text(json.dumps({
    "name": "X1Wifi",
    "bundle": "com.x1.driver.Wifi",
    "version": "1.0.0",
    "objects": str(wout / "objects.json"),
    "start": "_x1_wifi_start",
    "stop": "_x1_wifi_stop",
    "libraries": {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1Wifi": {
            "CFBundleIdentifier": "com.x1.driver.Wifi",
            "IOClass": "X1Wifi",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "X1Wifi"
        }
    }
}, indent=2) + "\n")
print(f"  X1Wifi: {len(ath)} {wifi_backend} objects + board (firmware comes from the DarwinBoot addon)")

# stage 5 P2.1 (B0+B1+B2): X1Bluetooth (clean-room BSD GENI UART SE6 + WCN7850 QCA BT + /dev/cu.BLTH + H4)
bt_dir = Path(os.environ["BT_DIR"]).resolve()
bt_out = Path(os.environ["BT_OUT"]).resolve()
bt_uart_obj = bt_out / "X1GeniUart.o"
bt_qca_obj = bt_out / "X1QcaBt.o"
bt_h4_obj = bt_out / "X1BtH4.o"
bt_tty_obj = bt_out / "X1BtTty.o"
bt_cpp_obj = bt_out / "X1Bluetooth.o"
compile_obj(bt_dir / "X1GeniUart.c", bt_uart_obj, extra_flags=[f"-I{bt_dir}"], is_c=True)
compile_obj(bt_dir / "X1QcaBt.c", bt_qca_obj, extra_flags=[f"-I{bt_dir}"], is_c=True)
compile_obj(bt_dir / "X1BtH4.c", bt_h4_obj, extra_flags=[f"-I{bt_dir}"], is_c=True)
compile_obj(bt_dir / "X1BtTty.c", bt_tty_obj, extra_flags=[f"-I{bt_dir}"], is_c=True)
compile_obj(bt_dir / "X1Bluetooth.cpp", bt_cpp_obj, extra_flags=[f"-I{bt_dir}"])
(bt_out / "objects.json").write_text(json.dumps([str(bt_uart_obj), str(bt_qca_obj), str(bt_h4_obj), str(bt_tty_obj), str(bt_cpp_obj)], indent=2) + "\n")
(bt_out / "X1Bluetooth.json").write_text(json.dumps({
    "name": "X1Bluetooth",
    "bundle": "com.x1.driver.Bluetooth",
    "version": "1.0.0",
    "objects": str(bt_out / "objects.json"),
    "start": "_x1_bt_start",
    "stop": "_x1_bt_stop",
    "libraries": {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    },
    "personalities": {
        "X1Bluetooth": {
            "CFBundleIdentifier": "com.x1.driver.Bluetooth",
            "IOClass": "X1Bluetooth",
            "IOProviderClass": "IOResources",
            "IOResourceMatch": "IOKit",
            "IOMatchCategory": "X1Bluetooth"
        }
    }
}, indent=2) + "\n")

if os.environ.get("X1_KC_PROFILE") in ("26C60", "26C60-control"):
    # Stage 6 N1+: X1CdspNpu (clean-room Hexagon CDSP 45 TOPS NPU PAS + GLINK FastRPC + APPS SMMU driver)
    cdsp_dir = Path(os.environ["CDSP_DIR"]).resolve()
    cdsp_out = Path(os.environ["CDSP_OUT"]).resolve()
    cdsp_objs = []
    for c_src in (
        cdsp_dir / "X1CdspCore.c",
        disp_inc / "X1FastRpcCore.c",
        disp_inc / "QcomGlink.c",
        disp_inc / "QcomMdt.c",
        disp_inc / "QcomQmp.c",
        disp_inc / "QcomRpmh.c",
        disp_inc / "QcomSmem.c",
        disp_inc / "QcomSmp2p.c",
        disp_inc / "X1AdspFw.c",
    ):
        c_obj = cdsp_out / (c_src.stem + ".o")
        compile_obj(c_src, c_obj, extra_flags=[f"-I{cdsp_dir}", f"-I{disp_inc}"], is_c=True)
        cdsp_objs.append(str(c_obj))
    cdsp_svc_obj = cdsp_out / "X1CdspService.o"
    compile_obj(cdsp_dir / "X1CdspService.cpp", cdsp_svc_obj, extra_flags=[f"-I{cdsp_dir}", f"-I{disp_inc}"])
    cdsp_objs.append(str(cdsp_svc_obj))
    (cdsp_out / "objects.json").write_text(json.dumps(cdsp_objs, indent=2) + "\n")
    (cdsp_out / "X1CdspNpu.json").write_text(json.dumps({
        "name": "X1CdspNpu",
        "bundle": "com.x1.driver.CdspNpu",
        "version": "1.0.0",
        "objects": str(cdsp_out / "objects.json"),
        "start": "_x1_cdsp_start",
        "stop": "_x1_cdsp_stop",
        "libraries": {
            "com.apple.iokit.IOSurface": "1.0",
            "com.apple.kpi.iokit": "18.0.0",
            "com.apple.kpi.libkern": "18.0.0",
            "com.apple.kpi.mach": "18.0.0",
            "com.apple.kpi.bsd": "18.0.0",
            "com.apple.kpi.private": "18.0.0",
            "com.apple.kpi.unsupported": "18.0.0"
        },
        "personalities": {
            "X1CdspNpu": {
                "CFBundleIdentifier": "com.x1.driver.CdspNpu",
                "IOClass": "X1CdspNpu",
                "IOProviderClass": "IOResources",
                "IOResourceMatch": "IOKit",
                "IOMatchCategory": "X1CdspNpu",
                "IOUserClientClass": "X1CdspUserClient"
            },
            "H11ANEIn": {
                "CFBundleIdentifier": "com.x1.driver.CdspNpu",
                "IOClass": "H11ANEIn",
                "IOProviderClass": "IOResources",
                "IOResourceMatch": "IOKit",
                "IOMatchCategory": "H11ANEIn",
                "IOUserClientClass": "H11ANEInUserClient"
            },
            "ANEDriver": {
                "CFBundleIdentifier": "com.x1.driver.CdspNpu",
                "IOClass": "ANEDriver",
                "IOProviderClass": "IOResources",
                "IOResourceMatch": "IOKit",
                "IOMatchCategory": "ANEDriver",
                "IOUserClientClass": "H11ANEInUserClient"
            }
        }
    }, indent=2) + "\n")

if os.environ.get("X1_CAMERA_LINUX"):
    # Stage 5 C1-C2: X1Camera (clean-room OV02C10 / CCI1 camera ladder; inert unless boot-arg x1-camera)
    camera_dir = Path(os.environ["CAMERA_DIR"]).resolve()
    camera_out = Path(os.environ["CAMERA_OUT"]).resolve()
    camera_objs = []
    cam_rpmh_obj = camera_out / "QcomRpmh.o"
    compile_obj(disp_inc / "QcomRpmh.c", cam_rpmh_obj, extra_flags=[f"-I{camera_out}", f"-I{camera_dir}", f"-I{disp_inc}"], is_c=True)
    camera_objs.append(str(cam_rpmh_obj))
    cam_svc_obj = camera_out / "X1Camera.o"
    compile_obj(camera_dir / "X1Camera.cpp", cam_svc_obj, extra_flags=[f"-I{camera_out}", f"-I{camera_dir}", f"-I{disp_inc}"])
    camera_objs.append(str(cam_svc_obj))
    (camera_out / "objects.json").write_text(json.dumps(camera_objs, indent=2) + "\n")
    (camera_out / "X1Camera.json").write_text(json.dumps({
        "name": "X1Camera",
        "bundle": "com.x1.driver.Camera",
        "version": "1.0.0",
        "objects": str(camera_out / "objects.json"),
        "start": "_x1_camera_start",
        "stop": "_x1_camera_stop",
        "libraries": {
            "com.apple.kpi.iokit": "18.0.0",
            "com.apple.kpi.libkern": "18.0.0",
            "com.apple.kpi.mach": "18.0.0",
            "com.apple.kpi.bsd": "18.0.0",
            "com.apple.kpi.private": "18.0.0",
            "com.apple.kpi.unsupported": "18.0.0"
        },
        "personalities": {
            "X1Camera": {
                "CFBundleIdentifier": "com.x1.driver.Camera",
                "IOClass": "X1Camera",
                "IOProviderClass": "IOResources",
                "IOResourceMatch": "IOKit",
                "IOMatchCategory": "X1Camera"
            }
        }
    }, indent=2) + "\n")

# USB4 / Thunderbolt 4: X1Usb4 (lenovo-83ed opt-in clean-room Host Router + XDomain/ThunderboltIP; inert unless boot-arg x1-usb4)
if os.environ.get("X1_USB4_U1") == "1":
    usb4_dir = Path(os.environ["USB4_DIR"]).resolve()
    usb4_out = Path(os.environ["USB4_OUT"]).resolve()
    usb4_objs = []
    usb4_svc_obj = usb4_out / "X1Usb4.o"
    usb4_flags = [f"-I{usb4_dir}", f"-I{disp_inc}"] + handoff_flags
    if os.environ.get("X1_USB4_FW_CHECK") == "1":
        usb4_flags.append("-DX1_USB4_FW_CHECK=1")
    if os.environ.get("X1_USB4_ID_CHECK") == "1":
        usb4_flags.append("-DX1_USB4_ID_CHECK=1")
    if os.environ.get("X1_USB4_COLD_CHECK") == "1":
        usb4_flags.append("-DX1_USB4_COLD_CHECK=1")
    if os.environ.get("X1_USB4_R1") == "1":
        usb4_flags.append("-DX1_USB4_R1=1")
        if not port2_observer:
            usb4_flags.append(f"-I{net_inc}")
        usb4_rpmh_obj = usb4_out / "QcomRpmh.o"
        compile_obj(disp_inc / "QcomRpmh.c", usb4_rpmh_obj, extra_flags=[f"-I{usb4_dir}", f"-I{disp_inc}"], is_c=True)
        usb4_objs.append(str(usb4_rpmh_obj))
    compile_obj(usb4_dir / ("X1Usb4Observer.cpp" if port2_observer else "X1Usb4.cpp"), usb4_svc_obj, extra_flags=usb4_flags)
    usb4_objs.append(str(usb4_svc_obj))
    (usb4_out / "objects.json").write_text(json.dumps(usb4_objs, indent=2) + "\n")
    usb4_libs = {
        "com.apple.kpi.iokit": "18.0.0",
        "com.apple.kpi.libkern": "18.0.0",
        "com.apple.kpi.mach": "18.0.0",
        "com.apple.kpi.bsd": "18.0.0",
        "com.apple.kpi.private": "18.0.0",
        "com.apple.kpi.unsupported": "18.0.0"
    }
    usb4_manifest = {
        "name": "X1Usb4",
        "bundle": "com.x1.driver.Usb4",
        "version": "1.0.0",
        "objects": str(usb4_out / "objects.json"),
        "start": "_x1_usb4_start",
        "stop": "_x1_usb4_stop",
        "libraries": usb4_libs,
        "personalities": {
            "X1Usb4": {
                "CFBundleIdentifier": "com.x1.driver.Usb4",
                "IOClass": "X1Usb4",
                "IOProviderClass": "IOResources",
                "IOResourceMatch": "IOKit",
                "IOMatchCategory": "X1Usb4"
            }
        }
    }
    if os.environ.get("X1_USB4_R1") == "1" and not port2_observer:
        usb4_libs["com.apple.iokit.IONetworkingFamily"] = "1.0.0b1"
        usb4_manifest["vtable"] = [{
            "class": "X1Usb4Net",
            "base": "IOEthernetController",
            "base_kext": "com.apple.iokit.IONetworkingFamily",
            "slots": 400,
            "ignore_slots": [16]
        }]
    (usb4_out / "X1Usb4.json").write_text(json.dumps(usb4_manifest, indent=2) + "\n")

PY

echo "==> [5/5] Assembling MH_FILESET Kernel Collection in $OUT_EFI..."
# 保留核心 kext 闭包（corecrypto、pthread、AppleImage4、AMFI、sandbox、quarantine、apfs、hfs 等）
mapfile -t KEEP_KEXTS < <(grep -v '^#' "$ROOT/tools/stage1-kc/kc-keep-x1.txt")
EXTRA_DI=(
  com.apple.driver.DiskImages
  com.apple.driver.DiskImages.FileBackingStore
  com.apple.driver.DiskImages.KernelBacked
  com.apple.driver.DiskImages.RAMBackingStore
  com.apple.driver.DiskImages.ReadWriteDiskImage
  com.apple.driver.DiskImages.UDIFDiskImage
)

KC_OUT="$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho"
EXTRA_NATIVE=()
if [ "$X1_BOARD" = "asus-x1407qa" ]; then
  EXTRA_NATIVE+=("$WIFI_PROBE_OUT/X1WifiProbe.json")
fi
if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  EXTRA_NATIVE+=("$CDSP_OUT/X1CdspNpu.json")
fi
if [[ -n "${X1_CAMERA_LINUX:-}" ]]; then
  EXTRA_NATIVE+=("$CAMERA_OUT/X1Camera.json")
fi
if [[ "${X1_USB4_U1:-0}" == 1 ]]; then
  EXTRA_NATIVE+=("$USB4_OUT/X1Usb4.json")
fi
SEGADDRS_JSON="$SEG_JSON" DVM_DIR="$DVM" \
  python3 "$ROOT/tools/stage1-kc/kc_build_x1.py" \
  "$KC27_BIN" "$KC_KERNEL" "$KC_OUT" \
  --keep "${KEEP_KEXTS[@]}" "${EXTRA_DI[@]}" \
  --native "$AES_OUT/X1SoftwareAES.json" "$EAN_OUT/X1EAN.json" "$NVME_OUT/X1NVMeBlock.json" "$NET_OUT/X1Ethernet.json" "$DISP_OUT/X1GopDisplay.json" "$METAL_OUT/X1CpuMetal.json" "$HID_OUT/X1I2CHID.json" "$USB_OUT/X1UsbXhci.json" "$GPU_PROBE_OUT/X1AdrenoProbe.json" "$WIFI_OUT/X1Wifi.json" "$BT_OUT/X1Bluetooth.json" "${EXTRA_NATIVE[@]}" > "$WORK/kc-build${KCONF_SUFFIX}.log" 2>&1

grep -E "Unresolv|Error|not defined|lack|wrote|Traceback|vtable slot|conflict" "$WORK/kc-build${KCONF_SUFFIX}.log" | cut -c1-240 || true
if [[ "$DARWIN_VERSION" == 27.3.0 ]] && grep -Eq ': [1-9][0-9]* problem slots' "$WORK/kc-build${KCONF_SUFFIX}.log"; then
  echo 'ERROR: incompatible kext vtable' >&2
  exit 1
fi
# DarwinBoot 要求 KC 顶层与 com.apple.kernel 成员的 cpusubtype 完全相同（1.3 首测 Load Error 的原因）
python3 "$ROOT/tools/stage1-kc/kc_fix_subtype.py" "$KC_OUT"
ls -lh "$KC_OUT"

# Stage 5 W4: WCN7850 firmware travels as the DarwinBoot addon (<kernel>.gpuaddon + /chosen/memory-map/GpuAddon).
# The .gpuaddon must be deployed next to the KC whenever the ADT has the placeholder (WIFI_ADDON=0 builds neither).
ADT_EXTRA=(--board "$X1_BOARD")
if [ -n "$X1_DISPLAY_GAMUT" ]; then
  ADT_EXTRA+=(--display-gamut "$X1_DISPLAY_GAMUT")
fi
if [ "$X1_NO_I2C_HID" = "1" ]; then
  ADT_EXTRA+=(--no-i2c-hid)
fi
if [ "$X1_NVME_READONLY" = "1" ]; then
  ADT_EXTRA+=(--stage1-readonly)
fi
rm -f "$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.gpuaddon"
if [ "$WIFI_ADDON" = "1" ]; then
  # W5: wpa_supplicant + launchd job + install script ride in the addon (served by X1Wifi as sysctl debug.x1_wifi_*)
  bash "$ROOT/tools/stage5-wifi/build-supplicant-macos.sh" > "$WORK/supplicant-build.log" 2>&1 || { cat "$WORK/supplicant-build.log"; exit 1; }
  python3 -I "$ROOT/tools/stage5-wifi/make-wifi-addon.py" --board "$X1_BOARD" --bt-fw-dir "${BT_FW_DIR:-/lib/firmware/qca}" ${USB4_ADDON[@]+"${USB4_ADDON[@]}"} "$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.gpuaddon"
  ADT_EXTRA+=(--addon)
elif [ "$BT_ADDON" = "1" ]; then
  # Stage 5 BT-only addon (e.g. WCN6855 wcnhpbtfw21.tlv + wcnhpnv21g.b10c on asus-x1407qa without WCN7850 Wi-Fi blobs)
  python3 -I "$ROOT/tools/stage5-wifi/make-wifi-addon.py" --board "$X1_BOARD" --bt-only --bt-fw-dir "${BT_FW_DIR:-/lib/firmware/qca}" "$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.gpuaddon"
  ADT_EXTRA+=(--addon)
fi
python3 "$ROOT/tools/stage1-kernel/build_x1_adt.py" --for-kc --no-ramdisk --window-gib "$X1_WINDOW_GIB" --lp-sip0 0x802 --identity "${X1_ADT_IDENTITY:-${X1E_ADT_IDENTITY:-Mac17,11}}" "${ADT_EXTRA[@]}" --output "$OUT_EFI/kc-x1${KCONF_SUFFIX}.macho.adt"
llvm-nm -n --defined-only "$KC_KERNEL" > "$WORK/kc-x1${KCONF_SUFFIX}.nm"
if [[ "$DARWIN_VERSION" == 27.3.0 ]]; then
  verify_args=(--apple-kc "$KC27_BIN")
  if [[ "$X1_KC_PROFILE" == 26C60-control ]]; then
    verify_args+=(--control)
  fi
  if [[ "${X1_USB4_U1:-0}" == 1 ]]; then
    verify_args+=(--usb4-u1)
  fi
  DVM_DIR="$DVM" python3 -B "$ROOT/tools/stage1-kc/verify_26c60.py" "${verify_args[@]}" "$KC_OUT"
else
  python3 -B "$ROOT/tools/stage1-kc/desktop_payload.py" "$KC_OUT" --source "$OUT_EFI/kc-x1-26C60-menubar.trustcache"
fi
echo "==> KC and ADT build complete!"
