#!/usr/bin/env python3
"""Wrapper around xnulinux-dvm's kc-build.py using our local build/xnu-x1e/segaddrs.json."""
import importlib.util
import json
import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DVM = Path(os.environ.get("DVM_DIR", str(Path.home() / "Documents/Github/xnulinux-dvm")))
SEGADDRS_JSON = Path(os.environ.get("SEGADDRS_JSON", str(ROOT / "build/xnu-x1e/segaddrs.json")))

spec = importlib.util.spec_from_file_location("kc_build", DVM / "scripts/kc-build.py")
source = spec.loader.get_data(spec.origin).decode()
source = source[: source.rindex("\nmain()")]
module = importlib.util.module_from_spec(spec)
sys.modules["kc_build"] = module
sys.path.insert(0, str(DVM / "scripts"))
exec(compile(source, spec.origin, "exec"), module.__dict__)

layout = json.loads(SEGADDRS_JSON.read_text())
module.DATA_CONST_START = layout["DATA_CONST_START"]
module.DATA_START = layout["DATA_START"]
# AMFI GOT slot for PAGE_SHIFT_CONST in macOS 27.2 vma2 kernelcache -> _k27_amfi_page_shift
module.KEPT_POINTER_REBINDS = [(0xFFFFFE0007B4BBC8, "_k27_amfi_page_shift")]

# Stage 5 W4: clang places some constant u16 tables (Ath12kWifi mac.c switch tables) in __TEXT,__ustring;
# keep them as read-only data instead of letting kc_native drop the section.
module.kc_native.PLACEMENT.setdefault(('__TEXT', '__ustring'), ('__TEXT', '__const'))

natives = {}
orig_link = module.kc_native.link


def recording_link(*args, **kwargs):
    linked = orig_link(*args, **kwargs)
    natives.update(linked["symbols"])
    return linked


import re

# Compact __PRELINK_INFO XML indentation/newlines (OSUnserializeXML ignores inter-tag whitespace)
# so adding USB/HID/network kexts fits comfortably before __DATA without touching xnulinux-dvm.
_orig_plist_dumps = module.plistlib.dumps


def _compact_plist_dumps(value, *args, **kwargs):
    blob = _orig_plist_dumps(value, *args, **kwargs)
    return re.sub(rb">\s+<", b"><", blob)


_orig_stand_in = module.stand_in


def _stand_in_and_iomfb_compat(kc, image, keep, stand_ins, kext_sites, kext_targets, shift, old_off):
    _orig_stand_in(kc, image, keep, stand_ins, kext_sites, kext_targets, shift, old_off)

    compat_va = natives.get("_x1e_iomfb_s_swap_submit_compat")
    if compat_va is None:
        raise SystemExit("IOMFB 27.3 compat: missing _x1e_iomfb_s_swap_submit_compat in natives")

    orig_sym = "__ZN29IOMobileFramebufferUserClient13s_swap_submitEPS_PvP25IOExternalMethodArguments"
    orig_s_swap = None
    for kext_name in sorted(keep):
        for symbol, _kind, sect, _desc, value in kc.symbols(kc.macho(kext_name)):
            if symbol == orig_sym and sect and value:
                orig_s_swap = value + shift
                break
        if orig_s_swap is not None:
            break
    if orig_s_swap is None:
        raise SystemExit(f"IOMFB 27.3 compat: cannot find {orig_sym} in kept kexts")

    rebound = []
    for index, (va, target, auth, diversity, addr_div, key) in enumerate(kext_sites):
        if target != orig_s_swap:
            continue
        off = old_off(va - shift)
        fields = struct.unpack_from("<4I", image, off + 8)
        if fields == (0, 1760, 0, 0):
            struct.pack_into("<I", image, off + 12, 0xFFFFFFFF)
            kext_sites[index] = (va, compat_va, auth, diversity, addr_div, key)
            rebound.append((va, off, auth, diversity, addr_div, key))

    if len(rebound) != 1:
        raise SystemExit(
            f"IOMFB 27.3 compat: expected 1 sMethods[5] entry targeting {orig_s_swap:#x}, got {len(rebound)}"
        )
    va, off, auth, diversity, addr_div, key = rebound[0]
    print(
        f"Rebound IOMFB selector 5 dispatch at {va:#x} (file {off:#x}): "
        f"{orig_s_swap:#x} -> {compat_va:#x}, checkStructureInputSize 1760 -> 0xffffffff "
        f"(pac=({auth},{diversity:#x},{addr_div},{key}))"
    )


module.plistlib.dumps = _compact_plist_dumps
module.kc_native.link = recording_link
module.stand_in = _stand_in_and_iomfb_compat
module.main()
pos_args = [a for a in sys.argv[1:] if not a.startswith("-")]
output = Path(pos_args[2])
output.with_suffix(".natives.json").write_text(json.dumps(natives, indent=2) + "\n")
print(f"Wrote native kext symbol map: {output.with_suffix('.natives.json')}")
