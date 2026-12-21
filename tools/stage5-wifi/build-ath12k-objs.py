#!/usr/bin/env python3
# Stage 5 W4: compile UniXNU Ath12kWifi (Linux ath12k or ath11k + mac80211 + cfg80211 + MHI + QRTR; GPL-2.0, used as an
# independent component under its own license) into XNU arm64e kernel objects on the Linux host.
#
# Input : build/ath12k/src = copy of refs/UniXNU_Ath12kWifi after tools/fetch-sources.py + tools/prepare.sh
#         (kernel.org timed out here: the copy's source-lock.json points Linux at the GitHub stable mirror;
#          the locked commit is still verified).
# Output: build/<backend>/obj/*.o, objects.json, undefined.txt (symbols the board / XNU must still provide).
#
# Source prefixes follow upstream tools/test-mainline-runtime.py: mac80211/cfg80211/crypto -> out/<tree>/,
# generated -> out/, ath12k -> out/ath12k-src/, ath11k -> out/ath11k-src/, mhi -> out/mhi-src/, qmi -> out/os-src/.
import argparse
import fcntl
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "build/ath12k/src"
CLANG = os.environ.get("CLANG") or shutil.which("clang-22") or shutil.which("clang-23") or shutil.which("clang") or "clang-23"
AWDL_UNIT = "src/nw_awdl_bridge.c"
AWDL_FIX = ROOT / "patches/drivers/Ath12kWifi-awdl-ba-deadline.patch"
AWDL_SESSION = ROOT / "patches/drivers/Ath12kWifi-awdl-ba-session.patch"
ATH11K_BACKEND_PATCH = ROOT / "patches/drivers/Ath12kWifi-ath11k-backend.patch"


def backend_obj_dir(backend):
    return ROOT / "build" / backend / "obj"


def make_flags(backend):
    resource = subprocess.check_output([CLANG, "-print-resource-dir"], text=True).strip()
    debug_define = "-DCONFIG_ATH11K_DEBUG" if backend == "ath11k" else "-DCONFIG_ATH12K_DEBUG"
    flags = [
        "--target=arm64e-apple-ios26.0", "-mkernel", "-march=armv8.5a+crypto", "-O2",
        "-fno-builtin", "-fno-common", "-fno-strict-aliasing", "-fwrapv", "-ffunction-sections",
        "-fptrauth-function-pointer-type-discrimination",
        "-nostdinc", "-isystem", str(SRC / "shim/libc"), "-isystem", f"{resource}/include",
        "-std=gnu11", "-w", "-g0", "-Wno-incompatible-pointer-types", "-Wno-pointer-sign", "-Wno-macro-redefined",
        "-DCONFIG_CFG80211=1", "-DCONFIG_MAC80211=1", "-DCONFIG_MAC80211_STA_HASH_MAX_SIZE=0",
        '-DCONFIG_MAC80211_RC_DEFAULT=""', debug_define,
        "-include", "lx_pci.h",
    ]
    for d in ("shim/include", "include", "src", "out/pinned", "out"):
        flags += ["-I", str(SRC / d)]
    return flags


def ensure_ath11k_backend_patch():
    abi = SRC / "include/nw_abi.h"
    prep = SRC / "tools/prepare-ath11k.sh"
    if prep.is_file() and abi.is_file() and "nw_wifi_set_debug_mask" in abi.read_text():
        return False
    if not ATH11K_BACKEND_PATCH.is_file():
        raise FileNotFoundError(ATH11K_BACKEND_PATCH)
    if (SRC / ".git").exists():
        subprocess.run(["git", "-C", str(SRC), "apply", "--whitespace=nowarn", str(ATH11K_BACKEND_PATCH)], check=True)
    else:
        subprocess.run(["patch", "-d", str(SRC), "-p1", "--batch", "--forward", "--no-backup-if-mismatch",
                        "-i", str(ATH11K_BACKEND_PATCH)], check=True)
    prep.chmod(0o755)
    print(f"applied {ATH11K_BACKEND_PATCH.name} to {SRC}")
    return True


def job(line, backend, obj_dir):
    tree, _, name = line.partition(":") if ":" in line else ("", "", line)
    extra = []
    if tree in ("mac80211", "cfg80211", "crypto"):
        source = SRC / "out" / tree / name
    elif tree == "generated":
        source = SRC / "out" / name
    elif tree == "ath12k":
        source = SRC / "out/ath12k-src" / name
        extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    elif tree == "ath11k":
        source = SRC / "out/ath11k-src" / name
        extra += ["-I", str(SRC / "out/ath11k-src")]
    elif tree == "mhi":
        source = SRC / "out/mhi-src" / name
        extra += ["-I", str(SRC / "out/mhi-src")]
    elif tree == "qmi":
        source = SRC / "out/os-src" / name
    else:
        source = SRC / name
    if tree in ("mac80211", "cfg80211"):
        extra += ["-I", str(SRC / "out" / tree)]
    if tree == "crypto" or name == "src/nw_crypto_mac80211.c":
        extra += ["-I", str(SRC / "shim/crypto"), "-I", str(SRC / "out/crypto")]
    if name in ("src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        extra += ["-I", str(SRC / "out/mac80211")]
    if name.startswith("src/nw_cfg80211_") or name == "src/nw_awdl_bridge.c":
        extra += ["-I", str(SRC / "out/cfg80211")]
    if name.startswith("src/nw_mhi") or name == "shim/src/mhi_hook.c" or name.startswith("src/nw_qrtr"):
        extra += ["-I", str(SRC / "out/mhi-src")]
    if name == "src/nw_wifi.c":
        # nw_wifi_start() zeroes ath12k_debug_mask; send that store to a board-owned sink so X1Wifi can
        # enable BOOT/QMI/PCI/HTC/MAC debug lines during bring-up (x1-wifi-debug).
        extra += ["-Dath12k_debug_mask=nw_board_debug_mask_sink"]
    if name.startswith("src/") and not name.startswith("src/nw_cfg80211_") and name not in ("src/nw_awdl_bridge.c", "src/nw_fils.c", "src/nw_crypto_mac80211.c"):
        if backend == "ath11k":
            extra += ["-I", str(SRC / "out/ath11k-src")]
        else:
            extra += ["-I", str(SRC / "out/ath12k-src"), "-I", str(SRC / "out/ath12k-src/wifi7")]
    if tree == "crypto" and name == "aes-siv.c":
        extra += ["-Daes_siv_encrypt=nw_aes_siv_encrypt", "-Daes_siv_decrypt=nw_aes_siv_decrypt"]
    stem = name.replace("/", "_").removesuffix(".c")
    dest = obj_dir / ((tree + "_" if tree else "") + stem + ".o")
    return source, dest, extra


def patched_bridge(source):
    return source.read_text()


def compile_one(j, flags):
    source, dest, extra = j
    unit = [str(source)]
    contents = None
    if source == SRC / AWDL_UNIT:
        try:
            contents = patched_bridge(source)
        except ValueError as error:
            return str(error)
        unit = ["-x", "c", "-"]
    cmd = [CLANG, "-c", *extra, *flags, *unit, "-o", str(dest)]
    r = subprocess.run(cmd, input=contents, capture_output=True, text=True, cwd=SRC)
    if r.returncode:
        return f"{source.relative_to(SRC)}:\n" + "\n".join(l for l in r.stderr.splitlines() if "error" in l)[:1500]
    return None


def patch_bhie_hooks():
    # W4e: board hooks around the BHIe doorbell in the generated copy of MHI boot.c (GPL component copy under
    # build/, regenerated by prepare.sh): log the vector table, then let the board hold off all BAR access.
    p = SRC / "out/mhi-src/boot.c"
    s = p.read_text()
    if "nw_board_bhie" in s:
        return
    old = "\tret = mhi_write_reg_field(mhi_cntrl, base, BHIE_TXVECDB_OFFS,"
    assert s.count(old) == 1, "bhie doorbell mark"
    s = s.replace(old, "\t{ extern void nw_board_bhie(const void *, unsigned long long, unsigned long); "
                       "nw_board_bhie(mhi_buf->buf, mhi_buf->dma_addr, mhi_buf->len); }\n" + old, 1)
    old = "\tread_unlock_bh(pm_lock);\n\n\tif (ret)\n\t\treturn ret;\n\n\t/* Wait for the image download to complete */"
    assert s.count(old) == 1, "bhie quiet mark"
    s = s.replace(old, old.replace("/* Wait for", "{ extern void nw_board_bhie_quiet(void); nw_board_bhie_quiet(); }\n\t/* Wait for"), 1)
    p.write_text(s)


def patch_reg_freq_range():
    # W4m: after a regulatory update ath12k recomputes ar->freq_range and filters the WMI scan channel list with it
    # (ath12k_reg_update_chan_list). A pdev with supports_6ghz skips the 5 GHz branch and takes 5 GHz from the
    # 6 GHz rules only; for a country without 6 GHz rules (11d -> CN, 4.31l) the range shrinks to 2402-2482 MHz and
    # the firmware never scans 5 GHz again. WCN7850 is single_pdev_only (2/5/6 GHz on one pdev): add the 5 GHz range
    # for it too (update_freq_range takes the union). Edits only the generated copy under build/ (the out/ symlink is
    # replaced by a patched file; prepare.sh recreates the link).
    p = SRC / "out/ath12k-src/reg.c"
    s = p.read_text()
    if "W4m" in s:
        return
    old = "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP && !ar->supports_6ghz) {"
    assert s.count(old) == 1, "reg 5 GHz branch mark"
    s = s.replace(old, "\t/* W4m (X1 board build): single-pdev chips also need the 5 GHz range */\n"
                       "\tif (supported_bands & WMI_HOST_WLAN_5GHZ_CAP &&\n"
                       "\t    (!ar->supports_6ghz || ab->hw_params->single_pdev_only)) {", 1)
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def patch_dp_peer_id_zero():
    # W11: WCN7850 firmware validly assigns peer_id 0 on radio power/reconnect rotation;
    # ath12k_dp_peer_find_by_peerid() mistakenly rejected !peer_id as invalid, dropping all RX/TX data-plane frames.
    p = SRC / "out/ath12k-src/dp_peer.c"
    s = p.read_text()
    if "W11 (X1 board build)" in s:
        return
    old = "\tif (!peer_id || peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;"
    if old not in s and "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n\t\treturn NULL;" in s:
        return
    assert s.count(old) == 1, "dp_peer_find_by_peerid !peer_id mark"
    s = s.replace(
        old,
        "\t/* W11 (X1 board build): peer_id 0 is valid on WCN7850 firmware */\n"
        "\tif (peer_id >= ATH12K_DP_PEER_ID_INVALID)\n"
        "\t\treturn NULL;",
        1,
    )
    if p.is_symlink():
        p.unlink()
    p.write_text(s)


def bridge_signature(source, extra, flags):
    digest = hashlib.sha256()
    digest.update(json.dumps([CLANG, *extra, *flags]).encode())
    digest.update(subprocess.check_output([CLANG, "--version"]))
    for path in (source, AWDL_FIX, AWDL_SESSION, Path(__file__)):
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def refresh_bridge(backend, obj_dir, flags):
    source, dest, extra = job(AWDL_UNIT, backend, obj_dir)
    signature = bridge_signature(source, extra, flags)
    stamp = dest.with_suffix(".sha256")
    if dest.is_file() and stamp.is_file():
        if stamp.read_text().split() == [signature, hashlib.sha256(dest.read_bytes()).hexdigest()]:
            return 0
    with tempfile.TemporaryDirectory(dir=obj_dir) as directory:
        candidate = Path(directory) / dest.name
        error = compile_one((source, candidate, extra), flags)
        if error:
            print(error, file=sys.stderr)
            return 1
        if signature != bridge_signature(source, extra, flags):
            raise RuntimeError("编译期间 AWDL 输入改变，保留旧对象")
        updated = Path(directory) / stamp.name
        updated.write_text(f"{signature} {hashlib.sha256(candidate.read_bytes()).hexdigest()}\n")
        candidate.replace(dest)
        updated.replace(stamp)
    print(f"AWDL rebuilt {dest.name}")
    return 0


def build(backend, incremental, obj_dir):
    patch_applied = ensure_ath11k_backend_patch()
    patch_hash = hashlib.sha256(ATH11K_BACKEND_PATCH.read_bytes()).hexdigest()
    patch_stamp = obj_dir / ".backend-patch.sha256"
    if patch_applied or not patch_stamp.is_file() or patch_stamp.read_text().strip() != patch_hash:
        incremental = False
    flags = make_flags(backend)
    sources_path = SRC / ("tools/sources-ath11k.txt" if backend == "ath11k" else "tools/sources.txt")
    lines = [line.strip() for line in sources_path.read_text().splitlines()]
    jobs = [job(line, backend, obj_dir) for line in lines if line and not line.startswith("#")]
    manifest = obj_dir / "objects.json"
    objects = [str(dest) for _, dest, _ in jobs]
    if incremental and manifest.is_file() and json.loads(manifest.read_text()) == objects:
        if all(dest.is_file() or source == SRC / AWDL_UNIT for source, dest, _ in jobs):
            return refresh_bridge(backend, obj_dir, flags)
    if backend == "ath11k":
        subprocess.run(["bash", str(SRC / "tools/prepare-ath11k.sh")], cwd=SRC, check=True)
    patch_bhie_hooks()
    if backend == "ath12k":
        patch_reg_freq_range()
        patch_dp_peer_id_zero()
    with tempfile.TemporaryDirectory(dir=obj_dir) as directory:
        staging = Path(directory)
        staged = [(source, staging / dest.name, extra) for source, dest, extra in jobs]
        with ThreadPoolExecutor(os.cpu_count() or 8) as pool:
            errors = [error for error in pool.map(lambda item: compile_one(item, flags), staged) if error]
        for error in errors:
            print(error, file=sys.stderr)
        print(f"[{backend}] compiled {len(jobs) - len(errors)}/{len(jobs)} units, {len(errors)} failed")
        if errors:
            return 1
        missing = missing_symbols([dest for _, dest, _ in staged])
        (staging / "undefined.txt").write_text("\n".join(missing) + "\n")
        (staging / "objects.json").write_text(json.dumps(objects, indent=2) + "\n")
        for _, dest, _ in jobs:
            (staging / dest.name).replace(dest)
        (staging / "undefined.txt").replace(obj_dir / "undefined.txt")
        (staging / "objects.json").replace(manifest)
        patch_stamp.write_text(patch_hash + "\n")
    print(f"[{backend}] {len(missing)} symbols left for board / XNU -> {obj_dir / 'undefined.txt'}")
    return 0


def missing_symbols(objs):
    nm = os.environ.get("NM", "llvm-nm")
    defined, undefined = set(), set()
    for o in objs:
        for l in subprocess.check_output([nm, "-g", o], text=True).splitlines():
            p = l.split()
            if len(p) >= 2 and p[-2] == "U":
                undefined.add(p[-1])
            elif len(p) >= 3:
                defined.add(p[-1])
    return sorted(undefined - defined)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--backend", choices=("ath12k", "ath11k"), default="ath12k")
    parser.add_argument("--incremental-awdl", action="store_true")
    args = parser.parse_args()
    obj_dir = backend_obj_dir(args.backend)
    obj_dir.mkdir(parents=True, exist_ok=True)
    with (obj_dir / ".build.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return build(args.backend, args.incremental_awdl, obj_dir)


if __name__ == "__main__":
    sys.exit(main())
