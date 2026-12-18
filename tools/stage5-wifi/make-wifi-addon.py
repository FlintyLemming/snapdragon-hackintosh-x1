#!/usr/bin/env python3
# Stage 5 W4: pack the WCN7850 firmware into a DarwinBoot addon (<kernel>.gpuaddon) for X1Wifi.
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
from pathlib import Path

FILES = ("amss.bin", "m3.bin", "board-2.bin")
BT_FILES = ("hmtbtfw20.tlv", "hmtnv20.b112", "hmtnv20.bin")
BOARD_BT_FILES = {
    "lenovo-83ed": BT_FILES,
    "asus-x1407qa": ("wcnhpbtfw21.tlv", "wcnhpnv21g.b10c"),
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


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    default_board = os.environ.get("X1_BOARD") or os.environ.get("X1E_BOARD") or "asus-x1407qa"
    ap.add_argument("--board", choices=sorted(BOARD_BT_FILES), default=default_board)
    ap.add_argument("--bt-only", action="store_true",
                    help="pack only Bluetooth firmware blobs (skip Wi-Fi firmware, supplicant bundle, and join.txt)")
    ap.add_argument("--fw-dir", type=Path, default=Path("/lib/firmware/ath12k/WCN7850/hw2.0"))
    ap.add_argument("--bt-fw-dir", type=Path, default=Path("/lib/firmware/qca"))
    ap.add_argument("--bundle", type=Path, default=ROOT / "build/stage5-wifi/bundle")
    ap.add_argument("--join", type=Path, default=ROOT / "build/stage5-wifi/join.txt")
    ap.add_argument("output", type=Path)
    a = ap.parse_args()

    bt_only = a.bt_only or (a.board == "asus-x1407qa")
    bt_files = BOARD_BT_FILES[a.board]
    blobs = []

    if not bt_only:
        for n in FILES:
            data = read_fw_blob(a.fw_dir, n)
            if data is None:
                raise FileNotFoundError(a.fw_dir / n)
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
