#!/usr/bin/env python3
"""Wrapper around xnulinux-dvm's kc-build.py using our local build/xnu-x1/segaddrs.json."""
import importlib.util
import json
import os
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DVM = Path(os.environ.get("DVM_DIR", str(Path.home() / "Documents/Github/xnulinux-dvm")))
SEGADDRS_JSON = Path(os.environ.get("SEGADDRS_JSON", str(ROOT / "build/xnu-x1/segaddrs.json")))

spec = importlib.util.spec_from_file_location("kc_build", DVM / "scripts/kc-build.py")
source = spec.loader.get_data(spec.origin).decode()
source = source[: source.rindex("\nmain()")]
module = importlib.util.module_from_spec(spec)
sys.modules["kc_build"] = module
sys.path.insert(0, str(DVM / "scripts"))
# Use best-fit gap placement + Best-Fit Decreasing (BFD) pre-allocation for native kext __DATA
# so adding X1CdspNpu + X1Camera + FairPlayIOKit on asus-x1407qa fits kc27.bin's fragmented __DATA
# gaps without altering native kext link/symbol-resolution order.
_old_alloc = """        def allocate(segment, size, align):
            low, high = regions[segment]
            cursor = low
            for start, end in sorted(used):
                if end <= cursor:
                    continue
                if start >= cursor + size:
                    break
                cursor = (max(cursor, end) + align - 1) // align * align
            if cursor + size > high:
                gaps, at = [], low
                for start, end in sorted(used) + [(high, high)]:
                    if start > at:
                        gaps.append(min(start, high) - at)
                    at = max(at, end)
                raise SystemExit(f'no room for a {size:#x}-byte native kext {segment} (largest gap {max(gaps, default=0):#x})')
            used.append((cursor, cursor + size))
            return NEW_BASE + cursor

        current, native_exports = {}, {}"""
_new_alloc = """        def _alloc_best_fit(segment, size, align):
            low, high = regions[segment]
            at = low
            best = None
            for start, end in sorted(used) + [(high, high)]:
                if end <= at and start < high:
                    continue
                lim = min(start, high)
                cand = (at + align - 1) // align * align
                if lim >= cand + size:
                    gap = lim - cand
                    if best is None or gap < best[0]:
                        best = (gap, cand)
                if start >= high:
                    break
                at = max(at, end)
            if best is None:
                gaps, pos = [], low
                for start, end in sorted(used) + [(high, high)]:
                    if start > pos:
                        gaps.append(min(start, high) - pos)
                    pos = max(pos, end)
                raise SystemExit(f'no room for a {size:#x}-byte native kext {segment} (largest gap {max(gaps, default=0):#x})')
            chosen = best[1]
            used.append((chosen, chosen + size))
            return NEW_BASE + chosen

        def _measure_data_size(obj_paths, data_reserve):
            objs = [kc_native.Object(p) for p in obj_paths]
            slots = []
            for obj in objs:
                for sect in obj.placed():
                    seg, name = kc_native.PLACEMENT[(sect['segment'], sect['name'])]
                    if seg != '__DATA':
                        continue
                    slot = next((e for e in slots if e[0] == name), None)
                    if slot is None:
                        slot = (name, [])
                        slots.append(slot)
                    slot[1].append((obj, sect))
            cur = data_reserve
            for _name, members in slots:
                for _obj, sect in members:
                    al = 1 << sect['align']
                    cur = (cur + al - 1) // al * al + sect['size']
            for obj in objs:
                for sym in obj.symbols:
                    if sym['type'] & 0x0e == 0 and sym['type'] & 1 and sym['value']:
                        cur = (cur + 15) // 16 * 16 + sym['value']
            return (cur + 15) // 16 * 16

        _prealloc_data = {}
        _data_reqs = [(_measure_data_size(json.loads(Path(sp['objects']).read_text()), 0xd0), sp['bundle']) for sp in natives]
        for _sz, _bundle in sorted(_data_reqs, key=lambda x: (-x[0], x[1])):
            _prealloc_data[_bundle] = (_sz, _alloc_best_fit('__DATA', _sz, 16))

        def allocate(segment, size, align):
            if segment == '__DATA' and current.get('bundle') in _prealloc_data:
                pre_sz, pre_va = _prealloc_data.pop(current['bundle'])
                assert pre_sz == size, f"{current['bundle']}: __DATA prealloc {pre_sz:#x} != {size:#x}"
                return pre_va
            return _alloc_best_fit(segment, size, align)

        current, native_exports = {}, {}"""
assert _old_alloc in source, "kc-build.py allocate() pattern changed"
source = source.replace(_old_alloc, _new_alloc, 1)
exec(compile(source, spec.origin, "exec"), module.__dict__)

layout = json.loads(SEGADDRS_JSON.read_text())
module.DATA_CONST_START = layout["DATA_CONST_START"]
module.DATA_START = layout["DATA_START"]
native_273 = os.environ.get("X1_KC_PROFILE") == "26C60"


def page_shift_slot(path):
    # 27.2 与 27.3 的 GOT 位置不同。按所属成员、段和实际指向的符号定位。
    kc = module.fileset_kc.Kernelcache(path.read_bytes())
    kernel = kc.macho("com.apple.kernel")
    targets = {value for name, _, section, _, value in kc.symbols(kernel)
               if name == "_PAGE_SHIFT_CONST" and section and value}
    amfi = kc.macho("com.apple.driver.AppleMobileFileIntegrity")
    const = next(s for s in amfi["segments"] if s["name"] == "__DATA_CONST")
    slots = [site for site, _, target, *_ in kc.chained_sites()
             if target in targets and const["va"] <= site < const["va"] + const["size"]]
    if len(slots) != 1:
        raise SystemExit(f"Expected one AMFI page shift reference, found {len(slots)}")
    return slots[0]


module.KEPT_POINTER_REBINDS = [(page_shift_slot(Path(sys.argv[1])), "_k27_amfi_page_shift")]

# Stage 5 W4: clang places some constant u16 tables (Ath12kWifi mac.c switch tables) in __TEXT,__ustring;
# keep them as read-only data instead of letting kc_native drop the section.
module.kc_native.PLACEMENT.setdefault(('__TEXT', '__ustring'), ('__TEXT', '__const'))

natives = {}
orig_link = module.kc_native.link


def recording_link(*args, **kwargs):
    linked = orig_link(*args, **kwargs)
    natives.update(linked["symbols"])
    return linked


# Compact __PRELINK_INFO XML indentation/newlines (OSUnserializeXML ignores inter-tag whitespace)
# so adding USB/HID/network kexts fits comfortably before __DATA without touching xnulinux-dvm.
_orig_plist_dumps = module.plistlib.dumps


def _compact_plist_dumps(value, *args, **kwargs):
    blob = _orig_plist_dumps(value, *args, **kwargs)
    return re.sub(rb">\s+<", b"><", blob)


_orig_stand_in = module.stand_in


def _stand_in_and_iomfb_compat(kc, image, keep, stand_ins, kext_sites, kext_targets, shift, old_off):
    _orig_stand_in(kc, image, keep, stand_ins, kext_sites, kext_targets, shift, old_off)

    compat_va = natives.get("_x1_iomfb_s_swap_submit_compat")
    if native_273 != (compat_va is None):
        raise SystemExit("IOMFB: display driver does not match KC profile")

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

    expected_size = 2096 if native_273 else 1760
    dispatch = []
    for index, (va, target, auth, diversity, addr_div, key) in enumerate(kext_sites):
        if target != orig_s_swap:
            continue
        off = old_off(va - shift)
        fields = struct.unpack_from("<4I", image, off + 8)
        if fields == (0, expected_size, 0, 0):
            dispatch.append((index, off))

    if len(dispatch) != 1:
        raise SystemExit(f"IOMFB: expected one {expected_size}-byte selector 5, got {len(dispatch)}")
    index, off = dispatch[0]
    va, _, auth, diversity, addr_div, key = kext_sites[index]
    if native_273:
        print(f"IOMFB selector 5 at {va:#x}: native 2096 bytes")
        return
    struct.pack_into("<I", image, off + 12, 0xFFFFFFFF)
    kext_sites[index] = (va, compat_va, auth, diversity, addr_div, key)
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
