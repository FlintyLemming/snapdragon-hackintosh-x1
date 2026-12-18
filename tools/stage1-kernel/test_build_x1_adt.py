#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host unit tests for tools/stage1-kernel/build_x1_adt.py.

Verifies:
  1. Byte-for-byte SHA-256 regression safety for the default lenovo-83ed board.
  2. Complete ADT structure for asus-x1407qa (Purwa 8c 2x4, 14 GiB DRAM, I2C-HID, WCN6855 BT).
  3. --no-i2c-hid and --stage1-readonly modes, plus CLI execution and error checks.
"""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_x1_adt as adt_mod  # noqa: E402


# Deterministic pre-edit SHA-256 baselines for lenovo-83ed (captured with synthetic env + os.urandom=bytes(range(n))).
BASELINES_83ED = {
    "default_standalone": (
        17864,
        "e54af53de4fcbd66e083b0c33b9a24fab7f364e7bc9e3331e4e10b1a8802107c",
    ),
    "kc_mac17_11_8g_addon": (
        20336,
        "a4ad29a77ffd67179c52c55ca10b6a5d9d937fb438719866ab2afe5cdd63f6c7",
    ),
    "kc_mac17_9_4g_srgb": (
        18764,
        "ce771e2155e419c0697d3235ed0f9e95875316befbf3497e6f3b3893b985f390",
    ),
}

SYNTHETIC_FULL_ENV = {
    "X1_SERIAL": "C02TEST00001",
    "X1_MLB": "C0200000000000001",
    "X1_ECID": "0x1122334455667788",
    "X1_MAC_PREFIX": "02:aa:bb:cc",
    "X1_ROOT_UUID": "11111111-2222-3333-4444-555555555555",
    "X1_BOOT_UUID": "66666666-7777-8888-9999-AAAAAAAAAAAA",
}

SYNTHETIC_STAGE1_ENV = {
    "X1_SERIAL": "C02TEST00001",
    "X1_MLB": "C0200000000000001",
    "X1_ECID": "0x1122334455667788",
    "X1_MAC_PREFIX": "02:aa:bb:cc",
}


def parse_adt(blob: bytes, offset: int = 0):
    """Parse Apple Device Tree binary format into nested dicts."""
    nprops, nchildren = struct.unpack_from("<II", blob, offset)
    pos = offset + 8
    props = {}
    for _ in range(nprops):
        raw_name, length = struct.unpack_from("<32sI", blob, pos)
        pos += 36
        name = raw_name.split(b"\0", 1)[0].decode("ascii")
        data = blob[pos : pos + length]
        pos += length + ((-length) % 4)
        props[name] = data
    children = {}
    child_order = []
    for _ in range(nchildren):
        child, pos = parse_adt(blob, pos)
        cname = child["props"]["name"].rstrip(b"\0").decode("ascii")
        children[cname] = child
        child_order.append(cname)
    return {"props": props, "children": children, "child_order": child_order}, pos


def decode_u32(raw: bytes) -> int:
    assert len(raw) == 4
    return struct.unpack("<I", raw)[0]


def decode_u64(raw: bytes) -> int:
    assert len(raw) == 8
    return struct.unpack("<Q", raw)[0]


def decode_cstr(raw: bytes) -> str:
    assert raw.endswith(b"\0")
    return raw[:-1].decode("ascii")


class TestBuildX1Adt(unittest.TestCase):
    def _clean_env(self, overrides: dict) -> dict:
        env = {k: v for k, v in os.environ.items() if not k.startswith(("X1_", "X1E_"))}
        env["X1_MACHINE_ENV"] = "/nonexistent/machine.env"
        env.update(overrides)
        return env

    def test_lenovo_83ed_byte_for_byte_regression(self):
        cases = {
            "default_standalone": dict(),
            "kc_mac17_11_8g_addon": dict(
                window_gib=8, for_kc=True, lp_sip0=0x802,
                include_ramdisk=False, include_addon=True, identity="Mac17,11",
            ),
            "kc_mac17_9_4g_srgb": dict(
                window_gib=4, for_kc=True, lp_sip0=0x2,
                include_ramdisk=True, include_addon=False, display_gamut="sRGB", identity="Mac17,9",
            ),
        }
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_FULL_ENV), clear=True), \
             mock.patch.object(os, "urandom", side_effect=lambda n: bytes(range(n))):
            for label, kw in cases.items():
                exp_len, exp_sha = BASELINES_83ED[label]
                raw_explicit = adt_mod.build_adt(board="lenovo-83ed", **kw)
                self.assertEqual(len(raw_explicit), exp_len, label)
                self.assertEqual(hashlib.sha256(raw_explicit).hexdigest(), exp_sha, label)

    def test_default_board_is_asus_x1407qa_and_legacy_env_fallback(self):
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_FULL_ENV), clear=True), \
             mock.patch.object(os, "urandom", side_effect=lambda n: bytes(range(n))):
            raw_default = adt_mod.build_adt(window_gib=8, for_kc=True, identity="Mac17,9")
            raw_asus = adt_mod.build_adt(window_gib=8, for_kc=True, identity="Mac17,9", board="asus-x1407qa")
            self.assertEqual(raw_default, raw_asus)

        # Legacy X1E_* environment variables must fall back cleanly when X1_* is unset
        legacy_env = {("X1E_" + k[3:]): v for k, v in SYNTHETIC_FULL_ENV.items()}
        with mock.patch.dict(os.environ, self._clean_env(legacy_env), clear=True), \
             mock.patch.object(os, "urandom", side_effect=lambda n: bytes(range(n))):
            raw_legacy = adt_mod.build_adt(window_gib=8, for_kc=True, identity="Mac17,9")
            self.assertEqual(raw_legacy, raw_asus)

    def test_asus_x1407qa_full_structure(self):
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_FULL_ENV), clear=True), \
             mock.patch.object(os, "urandom", side_effect=lambda n: bytes(range(n))):
            raw = adt_mod.build_adt(
                window_gib=8, for_kc=True, lp_sip0=0x802,
                include_ramdisk=False, include_addon=False,
                identity="Mac17,9", board="asus-x1407qa",
            )
        root, end = parse_adt(raw)
        self.assertEqual(end, len(raw))

        # Root compatible
        self.assertEqual(
            root["props"]["compatible"],
            b"asus,vivobook-14-x1407qa\0Mac17,9\0qcom,x1p42100\0",
        )

        # /chosen DRAM & UUIDs
        chosen = root["children"]["chosen"]["props"]
        self.assertEqual(decode_u64(chosen["dram-base"]), 0x880000000)
        self.assertEqual(decode_u64(chosen["dram-size"]), 0x380000000)
        self.assertEqual(decode_cstr(chosen["dram-type"]), "LPDDR5X")
        self.assertEqual(decode_cstr(chosen["dram-vendor"]), "Unknown")
        self.assertEqual(decode_u64(chosen["darwinboot-memory-size"]), 8 * 1024**3)
        self.assertIn("root-matching", chosen)
        self.assertIn("boot-uuid", chosen)
        self.assertIn("apfs-preboot-uuid", chosen)

        # /cpus: 8 cores across 2x4 clusters (4P + 4E)
        cpus = root["children"]["cpus"]
        self.assertEqual(cpus["child_order"], [f"cpu{i}" for i in range(8)])
        expected_mpidrs = [0x00000, 0x00100, 0x00200, 0x00300, 0x10000, 0x10100, 0x10200, 0x10300]
        for idx, mpidr in enumerate(expected_mpidrs):
            cprops = cpus["children"][f"cpu{idx}"]["props"]
            self.assertEqual(decode_u32(cprops["reg"]), mpidr)
            self.assertEqual(decode_cstr(cprops["state"]), "running" if idx == 0 else "waiting")
            self.assertEqual(decode_cstr(cprops["compatible"]), "qcom,oryon")
            self.assertEqual(decode_u32(cprops["timebase-frequency"]), 19200000)
            self.assertEqual(decode_u32(cprops["cluster-type"]), ord("P") if idx < 4 else ord("E"))

        # /arm-io: 24-byte ranges, ASUS kbd + PixArt tpd, NO touchscreen, WCN6855 BT
        arm_io = root["children"]["arm-io"]
        self.assertEqual(len(arm_io["props"]["ranges"]), 24)
        self.assertEqual(arm_io["child_order"], ["intc", "gpu", "i2c-hid-kbd", "i2c-hid-tpd", "bluetooth"])
        self.assertNotIn("i2c-hid-ts", arm_io["children"])

        kbd = arm_io["children"]["i2c-hid-kbd"]["props"]
        self.assertEqual(decode_u64(kbd["snapintosh,geni-phys"]), 0x00B94000)
        self.assertEqual(decode_u64(kbd["snapintosh,gpio-phys"]), 0x0F143000)
        self.assertEqual(decode_u32(kbd["snapintosh,hid-address"]), 0x3A)
        self.assertEqual(decode_u32(kbd["snapintosh,hid-descriptor-reg"]), 0x01)
        self.assertEqual(struct.unpack("<II", kbd["snapintosh,hid-vendor-product"]), (0x0B05, 0x4543))
        self.assertEqual(decode_cstr(kbd["snapintosh,hid-product"]), "ASUS I2C Keyboard")

        tpd = arm_io["children"]["i2c-hid-tpd"]["props"]
        self.assertEqual(decode_u64(tpd["snapintosh,geni-phys"]), 0x00B80000)
        self.assertEqual(decode_u64(tpd["snapintosh,gpio-phys"]), 0x0F103000)
        self.assertEqual(decode_u32(tpd["snapintosh,hid-address"]), 0x15)
        self.assertEqual(decode_u32(tpd["snapintosh,hid-descriptor-reg"]), 0x01)
        self.assertEqual(struct.unpack("<II", tpd["snapintosh,hid-vendor-product"]), (0x093A, 0x3020))
        self.assertEqual(decode_cstr(tpd["snapintosh,hid-product"]), "PixArt Precision Touchpad")

        bt = arm_io["children"]["bluetooth"]["props"]
        self.assertEqual(decode_cstr(bt["compatible"]), "qcom,wcn6855-bt")
        self.assertEqual(decode_u32(bt["transport-speed"]), 3000000)
        self.assertEqual(decode_u64(bt["qcom,uart-phys"]), 0x00A98000)
        self.assertNotIn("reg", bt)

        # /product: BOE 0x0929 SDR sRGB LCD defaults (non-OLED)
        product = root["children"]["product"]["props"]
        self.assertEqual(decode_cstr(product["artwork-display-gamut"]), "sRGB")
        self.assertEqual(decode_cstr(product["ideal-screen-colorspace"]), "sRGB")
        for oled_prop in (
            "oled-display",
            "has-round-cornered-mac-display",
            "partially-occluded-display",
            "supports-burnin-mitigation",
        ):
            self.assertNotIn(oled_prop, product)

    def test_asus_x1407qa_mac17_11_compat(self):
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_FULL_ENV), clear=True):
            raw = adt_mod.build_adt(window_gib=8, for_kc=True, identity="Mac17,11", board="asus-x1407qa")
            raw_override = adt_mod.build_adt(
                window_gib=8, for_kc=True, identity="Mac17,11", board="asus-x1407qa",
                display_gamut="Rec2020", oled_display=True,
            )
        root, end = parse_adt(raw)
        self.assertEqual(end, len(raw))
        compat = root["props"]["compatible"]
        self.assertEqual(compat, b"K114cAP\0Mac17,11\0asus,vivobook-14-x1407qa\0qcom,x1p42100\0")
        self.assertNotIn(b"lenovo", compat)
        self.assertNotIn(b"x1e80100", compat)

        # Mac17,11 on asus-x1407qa defaults to sRGB LCD (not Rec2020/P3A OLED)
        product = root["children"]["product"]["props"]
        self.assertEqual(decode_cstr(product["artwork-display-gamut"]), "sRGB")
        self.assertEqual(decode_cstr(product["ideal-screen-colorspace"]), "sRGB")
        for oled_prop in (
            "oled-display",
            "has-round-cornered-mac-display",
            "partially-occluded-display",
            "supports-burnin-mitigation",
            "front-cam-offset-from-center",
            "artwork-device-subtype",
        ):
            self.assertNotIn(oled_prop, product)
        # Non-OLED K114cAP MobileGestalt properties remain intact
        self.assertEqual(decode_cstr(product["graphics-featureset-class"]), "APPLE10")
        self.assertEqual(decode_u32(product["display-mirroring"]), 1)

        # Explicit overrides restore wide gamut and OLED/notch display flags when requested
        ov_root, ov_end = parse_adt(raw_override)
        self.assertEqual(ov_end, len(raw_override))
        ov_prod = ov_root["children"]["product"]["props"]
        self.assertEqual(decode_cstr(ov_prod["artwork-display-gamut"]), "Rec2020")
        self.assertEqual(decode_cstr(ov_prod["ideal-screen-colorspace"]), "P3A")
        for oled_prop in (
            "oled-display",
            "has-round-cornered-mac-display",
            "partially-occluded-display",
            "supports-burnin-mitigation",
        ):
            self.assertEqual(decode_u32(ov_prod[oled_prop]), 1)
        self.assertEqual(ov_prod["front-cam-offset-from-center"], adt_mod.IDENTITIES["Mac17,11"]["front_cam_offset"])
        self.assertEqual(decode_u32(ov_prod["artwork-device-subtype"]), 1986)

    def test_no_i2c_hid_and_stage1_readonly(self):
        # Normal mode MUST reject missing APFS root/boot UUIDs
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_STAGE1_ENV), clear=True):
            with self.assertRaises(SystemExit):
                adt_mod.build_adt(window_gib=8, for_kc=True, board="asus-x1407qa", stage1_readonly=False)

            # Stage-1 read-only mode succeeds without APFS UUIDs and omits I2C-HID when requested
            raw = adt_mod.build_adt(
                window_gib=8, for_kc=True, include_ramdisk=False,
                board="asus-x1407qa", no_i2c_hid=True, stage1_readonly=True,
            )
        root, end = parse_adt(raw)
        self.assertEqual(end, len(raw))
        chosen = root["children"]["chosen"]["props"]
        self.assertIn("boot-manifest-hash", chosen)
        self.assertNotIn("root-matching", chosen)
        self.assertNotIn("boot-uuid", chosen)
        self.assertNotIn("apfs-preboot-uuid", chosen)
        memmap = root["children"]["chosen"]["children"]["memory-map"]["props"]
        self.assertIn("TrustCache", memmap)
        self.assertNotIn("RAMDisk", memmap)
        self.assertNotIn("GpuAddon", memmap)
        arm_io = root["children"]["arm-io"]
        self.assertEqual(arm_io["child_order"], ["intc", "gpu", "bluetooth"])

    def test_window_bounds_and_cli(self):
        with mock.patch.dict(os.environ, self._clean_env(SYNTHETIC_STAGE1_ENV), clear=True):
            with self.assertRaises(ValueError):
                adt_mod.build_adt(window_gib=15, board="asus-x1407qa", stage1_readonly=True)

        with tempfile.TemporaryDirectory() as tmpdir:
            out_path = Path(tmpdir) / "x1407qa.adt"
            env = self._clean_env(SYNTHETIC_STAGE1_ENV)
            res = subprocess.run(
                [
                    sys.executable, str(HERE / "build_x1_adt.py"),
                    "--board", "asus-x1407qa",
                    "--for-kc", "--no-ramdisk", "--no-i2c-hid", "--stage1-readonly",
                    "--window-gib", "8", "--lp-sip0", "0x802", "--identity", "Mac17,11",
                    "--output", str(out_path),
                ],
                env=env, capture_output=True, text=True, check=True,
            )
            self.assertIn("board=asus-x1407qa", res.stdout)
            root, end = parse_adt(out_path.read_bytes())
            self.assertEqual(end, out_path.stat().st_size)
            self.assertEqual(len(root["children"]["cpus"]["child_order"]), 8)
            prod = root["children"]["product"]["props"]
            self.assertEqual(decode_cstr(prod["artwork-display-gamut"]), "sRGB")
            self.assertEqual(decode_cstr(prod["ideal-screen-colorspace"]), "sRGB")
            self.assertNotIn("oled-display", prod)
            self.assertNotIn("has-round-cornered-mac-display", prod)
            self.assertNotIn("partially-occluded-display", prod)
            self.assertNotIn("supports-burnin-mitigation", prod)
            self.assertNotIn("front-cam-offset-from-center", prod)
            self.assertNotIn("artwork-device-subtype", prod)


if __name__ == "__main__":
    unittest.main()
