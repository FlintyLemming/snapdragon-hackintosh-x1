#!/usr/bin/env python3
# Stage 5 W4: pack Qualcomm Wi-Fi / BT firmware into a DarwinBoot addon (<kernel>.gpuaddon) for X1Wifi / X1Bluetooth.
#   - lenovo-83ed  : WCN7850 hw2.0 (ath12k: amss.bin, m3.bin, board-2.bin; qca BT: hmtbtfw20.tlv, hmtnv20.*)
#   - asus-x1407qa : WCN6855 hw2.1 (ath11k: amss.bin, m3.bin, board.bin [or board-2.bin], regdb.bin; qca BT: wcnhpbtfw21.tlv, wcnhpnv21g.b10c)
#
# DarwinBoot only checks "NGPUADD2" at 0 and the total size (u64) at 16, then publishes the payload's
# physical range as /chosen/memory-map/GpuAddon (the ADT needs the placeholder: build_x1_adt.py --addon).
# Layout (ours): "NGPUADD2" | "X1WF" | u32 count | u64 total | count x {char name[48]; u64 off; u64 size} | blobs (4 KiB aligned).
#
# The firmware is Qualcomm's, taken from the build host's linux-firmware: the output lives only in build/
# and on the lab ESP, never in git, never distributed.
#
# W5 extras (both optional, both only in build/ and on the lab ESP):
#   --bundle DIR  (default build/stage5-wifi/bundle, from build-supplicant-macos.sh): x1-wpa_supplicant,
#                 org.x1.wifi.supplicant.plist, x1-wifi-install.sh; X1Wifi serves them read-only as
#                 sysctl debug.x1_wifi_{supplicant,plist,install} so the target can install the supplicant without network.
#   --join FILE   (default build/stage5-wifi/join.txt): network name on line 1, WPA2 passphrase on line 2, written by the
#                 user. X1Wifi joins that network once the supplicant is on the control socket; never logged, never
#                 exposed through sysctl. The lab ESP then holds the key in plain text: delete the file when done.
from __future__ import annotations

import argparse
import lzma
import os
import struct
import subprocess
import sys
from pathlib import Path

FILES = ("amss.bin", "m3.bin", "board-2.bin")
BT_FILES = ("hmtbtfw20.tlv", "hmtnv20.b112", "hmtnv20.bin")
BOARD_BT_FILES = {
    "lenovo-83ed": BT_FILES,
    "asus-x1407qa": ("wcnhpbtfw21.tlv", "wcnhpnv21g.b10c"),
}
BOARD_DEFAULT_FW_DIR = {
    "lenovo-83ed": Path("/lib/firmware/ath12k/WCN7850/hw2.0"),
    "asus-x1407qa": Path("/lib/firmware/ath11k/WCN6855/hw2.1"),
}
BOARD_DEFAULT_FW_UPDATES_DIR = {
    "lenovo-83ed": None,
    "asus-x1407qa": Path("/lib/firmware/updates/ath11k/WCN6855/hw2.1"),
}
BUNDLE = ("x1-wpa_supplicant", "org.x1.wifi.supplicant.plist", "x1-wifi-install.sh")
ROOT = Path(__file__).resolve().parents[2]


def _decompress_zst(path: Path) -> bytes:
    try:
        from compression import zstd  # Python 3.14+ stdlib

        return zstd.decompress(path.read_bytes())
    except ImportError:
        pass
    try:
        import zstandard  # optional third-party module

        return zstandard.ZstdDecompressor().decompress(path.read_bytes())
    except ImportError:
        pass
    res = subprocess.run(["zstd", "-dc", str(path)], check=True, capture_output=True)
    return res.stdout


def read_fw_blob(directory: Path, name: str) -> bytes | None:
    raw = directory / name
    if raw.is_file():
        return raw.read_bytes()
    xz = directory / f"{name}.xz"
    if xz.is_file():
        return lzma.decompress(xz.read_bytes())
    zst = directory / f"{name}.zst"
    if zst.is_file():
        return _decompress_zst(zst)
    return None


def read_fw_blob_from_dirs(dirs: list[Path], name: str) -> tuple[bytes | None, Path | None]:
    for directory in dirs:
        data = read_fw_blob(directory, name)
        if data is not None:
            return data, directory / name
    return None, None


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    default_board = os.environ.get("X1_BOARD") or os.environ.get("X1E_BOARD") or "asus-x1407qa"
    ap.add_argument("--board", choices=sorted(BOARD_BT_FILES), default=default_board)
    ap.add_argument("--bt-only", action="store_true",
                    help="pack only Bluetooth firmware blobs (skip Wi-Fi firmware, supplicant bundle, and join.txt)")
    ap.add_argument("--fw-dir", type=Path, default=None,
                    help="Wi-Fi firmware directory (default depends on --board)")
    ap.add_argument("--fw-updates-dir", type=Path, default=None,
                    help="optional higher-priority Wi-Fi firmware updates directory (searched before --fw-dir)")
    ap.add_argument("--bt-fw-dir", type=Path, default=Path("/lib/firmware/qca"))
    ap.add_argument("--bundle", type=Path, default=ROOT / "build/stage5-wifi/bundle")
    ap.add_argument("--join", type=Path, default=ROOT / "build/stage5-wifi/join.txt")
    ap.add_argument("--usb4-uc", action="store_true", help="include verified local build/usb4/x1-usb4-uc.bin")
    ap.add_argument("output", type=Path)
    a = ap.parse_args()

    bt_only = a.bt_only
    bt_files = BOARD_BT_FILES[a.board]
    fw_dir = a.fw_dir if a.fw_dir is not None else BOARD_DEFAULT_FW_DIR[a.board]
    if a.fw_updates_dir is not None:
        fw_updates_dir = a.fw_updates_dir
    elif a.fw_dir is None:
        fw_updates_dir = BOARD_DEFAULT_FW_UPDATES_DIR[a.board]
    else:
        fw_updates_dir = None
    fw_dirs = [d for d in (fw_updates_dir, fw_dir) if d is not None]
    blobs = []

    if not bt_only:
        if a.board == "asus-x1407qa":
            # WCN6855 hw2.1 (ath11k): amss.bin, m3.bin, board.bin (updates/ first, fallback to board-2.bin), regdb.bin
            for n in ("amss.bin", "m3.bin"):
                data, _ = read_fw_blob_from_dirs(fw_dirs, n)
                if data is None:
                    raise FileNotFoundError(f"required WCN6855 Wi-Fi firmware missing: {n} (searched {', '.join(str(d) for d in fw_dirs)})")
                blobs.append((n, data))
            board_data, _ = read_fw_blob_from_dirs(fw_dirs, "board.bin")
            if board_data is not None:
                blobs.append(("board.bin", board_data))
                regdb_data, _ = read_fw_blob_from_dirs(fw_dirs, "regdb.bin")
                if regdb_data is None:
                    raise FileNotFoundError(f"required WCN6855 regdb.bin missing (searched {', '.join(str(d) for d in fw_dirs)})")
                blobs.append(("regdb.bin", regdb_data))
            else:
                board2_data, _ = read_fw_blob_from_dirs(fw_dirs, "board-2.bin")
                if board2_data is None:
                    raise FileNotFoundError(f"required WCN6855 board.bin/board-2.bin missing (searched {', '.join(str(d) for d in fw_dirs)})")
                blobs.append(("board-2.bin", board2_data))
                regdb_data, _ = read_fw_blob_from_dirs(fw_dirs, "regdb.bin")
                if regdb_data is not None:
                    blobs.append(("regdb.bin", regdb_data))
                else:
                    print(f"note: optional regdb.bin missing alongside board-2.bin in {fw_dir}")
        else:
            for n in FILES:
                data = read_fw_blob(fw_dir, n)
                if data is None:
                    raise FileNotFoundError(fw_dir / n)
                blobs.append((n, data))

    for n in bt_files:
        data = read_fw_blob(a.bt_fw_dir, n)
        if data is not None:
            blobs.append((n, data))
        elif bt_only:
            raise FileNotFoundError(f"required BT firmware missing: {a.bt_fw_dir / n} (.xz/.zst also checked)")
        else:
            print(f"note: optional BT firmware missing: {a.bt_fw_dir / n}")

    if not bt_only:
        if all((a.bundle / n).is_file() for n in BUNDLE):
            blobs += [(n, (a.bundle / n).read_bytes()) for n in BUNDLE]
        else:
            print(f"note: no supplicant bundle in {a.bundle} (run tools/stage5-wifi/build-supplicant-macos.sh)")
        if a.join.is_file():
            lines = a.join.read_bytes().splitlines()
            assert len(lines) >= 1 and 1 <= len(lines[0]) <= 32, "join.txt: line 1 must be the network name (1-32 bytes)"
            assert len(lines) < 2 or len(lines[1]) == 0 or 8 <= len(lines[1]) <= 63, "join.txt: passphrase must be 8-63 chars"
            blobs.append(("join.txt", a.join.read_bytes()))
    if a.usb4_uc:
        sys.path.insert(0, str(ROOT / "tools/usb4"))
        from firmware import DEST, verified
        try:
            blobs.append((DEST.name, verified(DEST.read_bytes())))
        except (OSError, ValueError) as exc:
            ap.error(f"USB4 firmware unavailable: {exc}")
    if len(blobs) > 16:
        ap.error("exceeds X1Wifi addon blob limit (16)")
    header = 24 + 64 * len(blobs)
    at = (header + 4095) & ~4095
    entries, body = [], bytearray()
    for name, data in blobs:
        entries.append(struct.pack("<48sQQ", name.encode(), at + len(body), len(data)))
        body += data
        body += bytes((-len(body)) % 4096)
    total = at + len(body)
    out = bytearray(b"NGPUADD2" + b"X1WF" + struct.pack("<IQ", len(blobs), total))
    out += b"".join(entries)
    out += bytes(at - len(out))
    out += body
    assert len(out) == total and total <= 64 << 20
    a.output.write_bytes(out)
    print(f"wrote {a.output}: {total} bytes, " + ", ".join(f"{n} {len(d)}" for n, d in blobs if n != "join.txt")
          + (", join.txt (contents not shown)" if any(n == "join.txt" for n, _ in blobs) else ""))


if __name__ == "__main__":
    main()
