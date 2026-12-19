#!/usr/bin/env python3
"""Generate a minimal Apple Device Tree (ADT) for supported Snapdragon X laptops.

ADT binary encoding and CHRP NVRAM proxy structure follow UniXNU
(`refs/UniXNU_UniXNU/scripts/unixnu/devicetree.py`, BSD-2-Clause-Patent).
Hardware values come from on-device Stage 0 measurements:
  - asus-x1407qa (default, ASUS Vivobook 14 X1407QA, Snapdragon X X1-26-100 / Purwa):
      * 8x Oryon CPUs across 2 clusters (MPIDR Aff2 = 0..1), 19.2 MHz CNTVCT
      * Contiguous ConventionalMemory window: 0x880000000 .. 0xc00000000 (14 GiB)
      * I2C-HID: ASUS kbd (I2C5 0x3A, GPIO 67), PixArt tpd (I2C1 0x15, GPIO 3), no touchscreen
      * Bluetooth: WCN6855 on UART14 (0x00A98000) @ 3.0 Mbps
  - lenovo-83ed (Lenovo Yoga Slim 7x, X1E80100):
      * 12x Oryon CPUs across 3 clusters (MPIDR Aff2 = 0..2), 19.2 MHz CNTVCT
      * Contiguous ConventionalMemory window: 0x880000000 .. 0x1000000000 (30 GiB)
      * I2C-HID: ITE kbd (I2C1 0x3A), Synaptics tpd (I2C1 0x2C), Goodix ts (I2C9 0x14)
      * Bluetooth: WCN7850 @ 3.2 Mbps
  - Shared platform: GICv3 GICD 0x17000000 (64 KiB), GICR 0x17080000 (3 MiB), stride 0x40000; PSCI smc
"""
import argparse
import os
import re
import struct
import zlib
from pathlib import Path


def adt_node(name: str, properties=(), children=()) -> bytes:
    props = [("name", name.encode("ascii") + b"\0"), *properties]
    out = struct.pack("<II", len(props), len(children))
    for key, data in props:
        kbytes = key.encode("ascii")
        if len(kbytes) > 31:
            raise ValueError(f"ADT property name exceeds 31 bytes: {key}")
        out += struct.pack("<32sI", kbytes, len(data))
        out += data + bytes((-len(data)) % 4)
    return out + b"".join(children)


def u32(val: int) -> bytes:
    return struct.pack("<I", val)


def u64(val: int) -> bytes:
    return struct.pack("<Q", val)


def cstr(text: str) -> bytes:
    return text.encode("ascii") + b"\0"


_UUID_RE = re.compile(r"^[0-9A-F]{8}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{4}-[0-9A-F]{12}$")


def _load_machine_env() -> dict:
    """Read KEY=VALUE pairs from $X1_MACHINE_ENV (fallback $X1E_MACHINE_ENV) or <repo>/config/machine.env; the environment wins."""
    env_path = os.environ.get("X1_MACHINE_ENV") or os.environ.get("X1E_MACHINE_ENV")
    path = Path(env_path) if env_path else (Path(__file__).resolve().parents[2] / "config" / "machine.env")
    values = {}
    if path.is_file():
        for line in path.read_text().splitlines():
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                key, val = line.split("=", 1)
                values[key.strip()] = val.strip().strip('"').strip("'")
    for key in list(values) + [k for k in os.environ if k.startswith(("X1_", "X1E_"))]:
        if key in os.environ:
            values[key] = os.environ[key]
    # Legacy config/machine.env compatibility: fall back to X1E_<K> when X1_<K> is unset/empty.
    for key, val in list(values.items()):
        if key.startswith("X1E_") and val:
            new_key = "X1_" + key[4:]
            if not values.get(new_key):
                values[new_key] = val
    return values


def machine_identity(stage1_readonly: bool = False) -> dict:
    env = _load_machine_env()
    required = ["X1_SERIAL", "X1_MLB", "X1_ECID", "X1_MAC_PREFIX"]
    if not stage1_readonly:
        required.extend(["X1_ROOT_UUID", "X1_BOOT_UUID"])
    missing = [k for k in required if not env.get(k)]
    if missing:
        raise SystemExit("config/machine.env is missing " + ", ".join(missing) +
                         " (run tools/gen-identity.py and tools/detect-disk-layout.py, see docs/*/install.md)")
    mac = bytes(int(b, 16) for b in env["X1_MAC_PREFIX"].split(":"))
    if len(mac) != 4 or not (mac[0] & 0x02) or (mac[0] & 0x01):
        raise SystemExit("X1_MAC_PREFIX must be 4 locally administered unicast bytes, e.g. 02:ab:cd:ef")
    out = {
        "serial": env["X1_SERIAL"],
        "mlb": env["X1_MLB"],
        "ecid": int(env["X1_ECID"], 16),
        "mac_prefix": mac,
        "root_uuid": env.get("X1_ROOT_UUID", "").upper(),
        "boot_uuid": env.get("X1_BOOT_UUID", "").upper(),
    }
    for key in ("root_uuid", "boot_uuid"):
        if out[key]:
            if not _UUID_RE.match(out[key]):
                raise SystemExit(f"X1_{key.upper()} is not a UUID: {out[key]}")
        elif not stage1_readonly:
            raise SystemExit(f"X1_{key.upper()} is missing")
    return out


def empty_nvram_proxy():
    def header(name: bytes, size: int) -> bytearray:
        raw = bytearray(struct.pack("<BBH12s", 0x70, 0, size // 16, name))
        checksum = sum(raw)
        while checksum > 255:
            checksum = (checksum & 255) + (checksum >> 8)
        raw[1] = checksum
        return raw

    image = bytearray(8192)
    image[:16] = header(b"nvram", 32)
    image[32:48] = header(b"common", 16 + 2048)
    free_at = 32 + 16 + 2048
    image[free_at : free_at + 16] = header(b"free", len(image) - free_at)
    struct.pack_into("<I", image, 16, zlib.adler32(image[20:]))
    return [
        ("nvram-bank-size", u32(len(image))),
        ("nvram-bank-count", u32(1)),
        ("nvram-current-bank", u32(0)),
        ("nvram-proxy-data", bytes(image)),
    ]


# Model identity presets. Mac17,9 = MacBook Pro 14-inch M5 Pro: inferred (2026-12-08) from macOS 27.2.1 (26B131)'s
# AppleTopCaseDriverV2 actuator revisions, which follow the M4 Pro/Max order (Mac16,5..8 = 16" Max, 14" Max, 16" Pro, 14" Pro,
# revisions 11/10/11/10) for Mac17,6..9 (11/10/11/10). The model / regulatory numbers of the M5 Pro are not known: kept from Mac16,1.
IDENTITIES = {
    "Mac16,1": dict(desc="MacBook Pro (14-inch, Nov 2024)", soc="Apple M4 Pro", gpu="Apple M4 Pro GPU (Adreno X1-85)"),
    "Mac17,9": dict(desc="MacBook Pro (14-inch, M5 Pro)", soc="Apple M5 Pro", gpu="Apple M5 Pro GPU (Adreno X1-85)"),
    # 4.86/4.94 (2026-12-09): 完整 Mac17,11 / K114cAP (14-inch PROLED XDR Display) 外形与 MobileGestalt 属性，
    # 来自 UniXNU profiles/os/macos-27.3-26C5035r/profile.toml (BSD-2-Clause-Patent) 与 26B8132/26C60 官方 DeviceTree.k114cap.im4p；
    # 随着 26C60 CoreTypes.bundle 已补齐 Mac17,11 静态 UTType 与灵动岛笔记本图标，root_model 直接设为原生 "Mac17,11"。
    "Mac17,11": dict(
        root_model="Mac17,11",
        product_name="MacBook Pro (14-inch PROLED XDR Display)",
        desc="MacBook Pro (14-inch PROLED XDR Display)",
        soc="Apple M5 Pro",
        gpu="Apple M5 Pro GPU (Adreno X1-85)",
        target_type="K114c",
        target_sub_type="K114cAP",
        unique_model="K114cAP",
        fallback="Mac17,7",
        regulatory="A3375",
        product_id=bytes.fromhex("d7d8c529da92e037b5c4ef4d7b51765b657f1de5"),
        front_cam_offset=bytes.fromhex("00000000e12a0000e20000006400000000000000"),
        gamut="Rec2020",
        proled_k114=True,
    ),
}


BOARDS = {
    "lenovo-83ed": {
        "dram_base": 0x880000000,
        "dram_size": 0x780000000,
        "dram_type": "LPDDR5X",
        "dram_vendor": "Samsung",
        "max_window_gib": 30,
        "mpidrs": [
            0x00000, 0x00100, 0x00200, 0x00300,
            0x10000, 0x10100, 0x10200, 0x10300,
            0x20000, 0x20100, 0x20200, 0x20300,
        ],
        "board_compat": b"lenovo,yoga-slim7x",
        "soc_compat": b"qcom,x1e80100",
        "bt_compat": "qcom,wcn7850-bt",
        "bt_speed": 3200000,
        "bt_uart_phys": None,
        "default_display_gamut": "",
        "oled_display": True,
        # Yoga Slim 7x I2C1 @ 0x00B80000 (shared by ITE keyboard 0x3A and Synaptics touchpad 0x2C)
        # and Goodix 27C6:0123 touchscreen on I2C9 @ 0x00A80000 (addr 0x14, TLMM GPIO 51).
        "i2c_hid": [
            {
                "node": "i2c-hid-kbd",
                "geni_phys": 0x00B80000,
                "gpio_phys": 0x0F143000,
                "address": 0x3A,
                "desc_reg": 0x01,
                "vid_pid": (0x048D, 0x8987),
                "product": "Yoga Slim 7x Keyboard",
            },
            {
                "node": "i2c-hid-tpd",
                "geni_phys": 0x00B80000,
                "gpio_phys": 0x0F103000,
                "address": 0x2C,
                "desc_reg": 0x20,
                "vid_pid": None,
                "product": "Yoga Slim 7x Touchpad",
            },
            {
                "node": "i2c-hid-ts",
                "geni_phys": 0x00A80000,
                "gpio_phys": 0x0F133000,
                "address": 0x14,
                "desc_reg": 0x01,
                "vid_pid": None,
                "product": "Yoga Slim 7x Touchscreen",
            },
        ],
    },
    "asus-x1407qa": {
        "dram_base": 0x880000000,
        "dram_size": 0x380000000,
        "dram_type": "LPDDR5X",
        "dram_vendor": "Unknown",
        "max_window_gib": 14,
        "mpidrs": [
            0x00000, 0x00100, 0x00200, 0x00300,
            0x10000, 0x10100, 0x10200, 0x10300,
        ],
        "board_compat": b"asus,vivobook-14-x1407qa",
        "soc_compat": b"qcom,x1p42100",
        "bt_compat": "qcom,wcn6855-bt",
        "bt_speed": 3000000,
        "bt_uart_phys": 0x00A98000,
        # BOE 0x0929 1920x1200@60 SDR sRGB LCD (not Rec2020 OLED / no notch or rounded corners).
        "default_display_gamut": "sRGB",
        "oled_display": False,
        # ASUS Vivobook 14 X1407QA (measured from live DT):
        #   Keyboard: I2C5 @ 0x00B94000, addr 0x3A, desc 0x01, TLMM GPIO 67 -> 0x0F143000, VID:PID 0B05:4543
        #   Touchpad: I2C1 @ 0x00B80000, addr 0x15, desc 0x01, TLMM GPIO  3 -> 0x0F103000, VID:PID 093A:3020
        #   No touchscreen.
        "i2c_hid": [
            {
                "node": "i2c-hid-kbd",
                "geni_phys": 0x00B94000,
                "gpio_phys": 0x0F143000,
                "address": 0x3A,
                "desc_reg": 0x01,
                "vid_pid": (0x0B05, 0x4543),
                "product": "ASUS I2C Keyboard",
            },
            {
                "node": "i2c-hid-tpd",
                "geni_phys": 0x00B80000,
                "gpio_phys": 0x0F103000,
                "address": 0x15,
                "desc_reg": 0x01,
                "vid_pid": (0x093A, 0x3020),
                "product": "PixArt Precision Touchpad",
            },
        ],
    },
}


def build_adt(window_gib: int = 4, for_kc: bool = False, lp_sip0: int = 0, include_ramdisk: bool = True, include_addon: bool = False,
              display_gamut: str = "", ecore_count: int = 4, identity: str = "Mac17,9", root_model: str = "",
              board: str = "asus-x1407qa", no_i2c_hid: bool = False, stage1_readonly: bool = False,
              oled_display=None) -> bytes:
    if board not in BOARDS:
        raise ValueError(f"Unsupported board: {board} (expected one of {', '.join(sorted(BOARDS))})")
    bcfg = BOARDS[board]
    ident = IDENTITIES[identity]
    max_window_gib = bcfg["max_window_gib"]
    if not (1 <= window_gib <= max_window_gib) or (window_gib * 1024) % 2 != 0:
        raise ValueError(f"DarwinBoot window must be 1..{max_window_gib} GiB for board {board}")
    window_bytes = window_gib * 1024 * 1024 * 1024

    # Per-machine identity (serial / MLB / ECID / MACs) comes from config/machine.env, generated by
    # tools/gen-identity.py. Every install must use its own values; nothing is hard-coded here.
    mid = machine_identity(stage1_readonly=stage1_readonly)
    serial_number = mid["serial"]
    mlb_serial = mid["mlb"]
    ecid = mid["ecid"]
    prov_udid = f"00008132-{ecid:016X}"
    en0_mac = mid["mac_prefix"] + bytes([0x00, 0x01])
    wifi_mac = mid["mac_prefix"] + bytes([0x00, 0x02])
    bt_mac = mid["mac_prefix"] + bytes([0x00, 0x03])

    chosen_props = [
        ("random-seed", os.urandom(256)),
        ("dram-base", u64(bcfg["dram_base"])),
        ("dram-size", u64(bcfg["dram_size"])),
        ("dram-type", cstr(bcfg["dram_type"])),
        ("dram-vendor", cstr(bcfg["dram_vendor"])),
        ("darwinboot-memory-size", u64(window_bytes)),
        ("darwinboot-memory-outside", bytes(16 * 16)),
        *empty_nvram_proxy(),
        ("debug-enabled", u32(1)),
        ("chip-id", u32(0xfe00)),
        ("board-id", u32(0x20)),
        ("unique-chip-id", u64(ecid)),
        ("die-id", u64(ecid)),
        ("mlb-serial-number", cstr(mlb_serial)),
        ("provisioning-udid", cstr(prov_udid)),
        ("mac-address-en0", en0_mac),
        # Like iBoot on a Mac: MobileGestalt's Wi-Fi address (UDID inputs) reads /chosen mac-address-wifi0 first; without it every
        # process computing the UDID waited 5 s for an IONetworkController match ("giving up waiting for match", then "Could not
        # get wifi address"), e.g. system_profiler SPHardwareDataType / System Information. Locally administered, stable.
        ("mac-address-wifi0", wifi_mac),
        ("mac-address-bluetooth0", bt_mac),
        ("osenvironment", cstr("main")),
        ("crypto-hash-method", cstr("sha2-384")),
        ("security-domain", u32(1)),
        ("certificate-production-status", u32(0)),
        ("effective-production-status-ap", u32(0)),
        ("certificate-security-mode", u32(0)),
        ("effective-security-mode-ap", u32(0)),
        ("gpu-model", cstr(ident["gpu"].replace("Adreno X1-85", "Adreno X1-45") if board == "asus-x1407qa" else ident["gpu"])),
        ("gpu-core-count", u32(12)),
    ]
    memmap_props = []
    if for_kc:
        # macOS 27 AppleImage4 requires /chosen/boot-manifest-hash (48-byte SHA-384)
        # to initialize its nonce magazine; DarwinBoot fills 16-byte {pa, len} in memory-map.
        chosen_props.append(("boot-manifest-hash", bytes(48)))
        # Stage 2.2b: APFS root volume matching + preboot UUID + minimal SysCfg v2 ('SCfg')
        # Note: explicit rd=md0 boot-arg still overrides root-matching for Stage 1.3/2.2a RAMDisk entries.
        # In --stage1-readonly mode (before APFS partitions exist), omit root/boot UUIDs if not provided.
        root_uuid = mid["root_uuid"]   # APFS System volume ("Macintosh HD") UUID
        boot_uuid = mid["boot_uuid"]   # APFS Volume Group / Data volume UUID (Preboot/<uuid>)
        if root_uuid:
            root_matching = (
                "<dict><key>IOProviderClass</key><string>IOMedia</string>"
                "<key>IOPropertyMatch</key><dict><key>UUID</key>"
                f"<string>{root_uuid}</string></dict></dict>"
            )
            chosen_props.append(("root-matching", cstr(root_matching)))
        if boot_uuid:
            chosen_props.extend([
                ("boot-uuid", cstr(boot_uuid)),
                ("apfs-preboot-uuid", cstr(boot_uuid)),
            ])
        chosen_props.extend([
            ("syscfg-v2-data", b"\xff" * 24),
            ("firmware-version", cstr("iBoot-13822.61.12")),
            ("system-firmware-version", cstr("iBoot-13822.61.12")),
            ("booter-version", cstr("iBoot-13822.61.12")),
            ("chip-epoch", u32(0)),
            ("mix-n-match-prevention-status", u32(0)),
        ])
        memmap_props = [
            ("TrustCache", bytes(16)),
        ]
        if include_ramdisk:
            memmap_props.append(("RAMDisk", bytes(16)))
        if include_addon:
            # Stage 5 W4: DarwinBoot fills {pa, len} of <kernel>.gpuaddon here (WCN7850 firmware for X1Wifi).
            # Must be present exactly when the .gpuaddon file is next to the kernel, or DarwinBoot refuses to boot.
            memmap_props.append(("GpuAddon", bytes(16)))

    asmb_node = adt_node("asmb", properties=[("lp-sip0", u64(lp_sip0)), ("lp-sip1", u32(1))])
    chosen_node = adt_node(
        "chosen",
        properties=chosen_props,
        children=[adt_node("memory-map", properties=memmap_props), adt_node("manifest-properties"), asmb_node],
    )

    mpidrs = bcfg["mpidrs"]
    cpu_children = []
    # XNU's AMP scheduler (sched_amp) routes QOS_CLASS_UTILITY and QOS_CLASS_BACKGROUND
    # exclusively to E-cores via sched_amp_qos_max_parallelism() -> ecore_set->cpu_set_count.
    # If all 12 Oryon cores are marked 'P', ecore_set is NULL (ecount == 0), so workqueue
    # sets wq_max_parallelism[UTILITY/BG] = 0 and no UTILITY/BACKGROUND dispatch blocks ever run
    # (breaking System Information.app and other macOS services). Mark the last cluster
    # (cpu8..cpu11 by default, matching 12-core M4 Pro 8P+4E) as 'E'.
    pcore_count = max(1, len(mpidrs) - max(0, ecore_count))
    for idx, mpidr in enumerate(mpidrs):
        ctype = ord("P") if idx < pcore_count else ord("E")
        cpu_children.append(
            adt_node(
                f"cpu{idx}",
                properties=[
                    ("reg", u32(mpidr)),
                    ("state", cstr("running" if idx == 0 else "waiting")),
                    ("device_type", cstr("cpu")),
                    ("compatible", cstr("qcom,oryon")),
                    ("timebase-frequency", u32(19200000)),
                    ("cluster-type", u32(ctype)),
                ],
            )
        )
    cpus_node = adt_node("cpus", children=cpu_children)

    psci_node = adt_node(
        "psci",
        properties=[
            ("compatible", cstr("arm,psci-1.0")),
            ("method", cstr("smc")),
        ],
    )

    # arm-io base = 0x17000000, size = 0x01000000 (16 MiB)
    # GICD: offset 0x0, size 0x10000 -> 0x17000000
    # GICR: offset 0x80000, size 0x300000 -> 0x17080000
    intc_node = adt_node(
        "intc",
        properties=[
            ("compatible", cstr("arm,gic-v3")),
            ("reg", struct.pack("<QQQQ", 0x0, 0x10000, 0x80000, 0x300000)),
            ("redistributor-stride", u64(0x40000)),
            ("#interrupt-cells", u32(4)),
            ("#address-cells", u32(0)),
            ("interrupt-controller", b""),
        ],
    )
    gpu_node = adt_node(
        "gpu",
        properties=[
            ("compatible", cstr("paravirtualizedgraphics,gpu")),
        ],
    )
    # NOTE: Keep /arm-io ranges as a single 24-byte entry (ArmCpu requires ranges->getLength() == 24),
    # and pass physical MMIO addresses via snapintosh,geni-phys / snapintosh,gpio-phys.
    i2c_hid_nodes = []
    if not no_i2c_hid:
        for dev in bcfg["i2c_hid"]:
            props = [
                ("compatible", cstr("snapintosh,geni-i2c-hid")),
                ("snapintosh,geni-phys", u64(dev["geni_phys"])),
                ("snapintosh,gpio-phys", u64(dev["gpio_phys"])),
                ("snapintosh,hid-address", u32(dev["address"])),
                ("snapintosh,hid-descriptor-reg", u32(dev["desc_reg"])),
            ]
            if dev["vid_pid"] is not None:
                props.append(("snapintosh,hid-vendor-product", struct.pack("<II", *dev["vid_pid"])))
            props.extend([
                ("snapintosh,bus-hz", u32(400000)),
                ("snapintosh,poll-us", u32(8000)),
                ("snapintosh,irq-policy", u32(1)),
                ("snapintosh,attention", struct.pack("<II", 0x4, 1)),
                ("snapintosh,hid-product", cstr(dev["product"])),
            ])
            i2c_hid_nodes.append(adt_node(dev["node"], properties=props))

    bt_props = [
        ("device_type", cstr("bluetooth")),
        ("compatible", cstr(bcfg["bt_compat"])),
        ("transport-encoding", u32(1)),
        ("transport-speed", u32(bcfg["bt_speed"])),
    ]
    if bcfg["bt_uart_phys"] is not None:
        bt_props.append(("qcom,uart-phys", u64(bcfg["bt_uart_phys"])))
    bt_props.append(("local-mac-address", bt_mac))
    bt_node = adt_node("bluetooth", properties=bt_props)
    devices = [intc_node, gpu_node, *i2c_hid_nodes, bt_node]
    if (os.environ.get("X1_KC_PROFILE") or os.environ.get("X1E_KC_PROFILE")) in ("26C60", "26C60-control"):
        devices.append(adt_node(
            "ane",
            properties=[
                ("device_type", cstr("ane")),
                ("compatible", cstr("ane,t8132")),
                ("ane-type", u32(0xd0)),
            ],
        ))
    arm_io_node = adt_node(
        "arm-io",
        properties=[
            ("device_type", cstr("arm-io")),
            ("soc-generation", cstr("H16G")),
            ("#address-cells", u32(2)),
            ("#size-cells", u32(2)),
            ("ranges", struct.pack("<QQQ", 0, 0x17000000, 0x01000000)),
        ],
        children=devices,
    )

    product_props = [
        ("product-name", cstr(ident.get("product_name", "MacBook Pro"))),
        ("product-description", cstr(ident["desc"])),
        ("product-soc-name", cstr(ident["soc"])),
        ("sub-product-type", cstr(identity)),
        ("unique-model", cstr(ident.get("unique_model", identity))),
        *([("fdr-product-type", cstr(identity)), ("compatible-device-fallback", cstr(ident["fallback"]))]
          if "fallback" in ident else []),
        ("partition-style", cstr("macOS")),
    ]
    effective_gamut = display_gamut if display_gamut else bcfg["default_display_gamut"]
    use_oled_props = bcfg["oled_display"] if oled_display is None else bool(oled_display)
    if ident.get("proled_k114"):
        gamut_val = effective_gamut if effective_gamut else ident["gamut"]
        ideal_colorspace = "sRGB" if gamut_val.lower() == "srgb" else "P3A"
        product_props.extend([
            ("product-id", ident["product_id"]),
            *([("front-cam-offset-from-center", ident["front_cam_offset"])] if use_oled_props else []),
            ("compatible-app-variant", cstr("MacFamily20,1")),
            ("app-macho-architecture", cstr("arm64")),
            ("artwork-device-idiom", cstr("mac")),
            ("artwork-display-gamut", cstr(gamut_val)),
            ("ideal-screen-colorspace", cstr(ideal_colorspace)),
            ("artwork-dynamic-displaymode", cstr("0")),
            ("framebuffer-identifier", cstr("0")),
            ("chrome-identifier", cstr("0")),
            ("graphics-featureset-class", cstr("APPLE10")),
            ("graphics-featureset-fallbacks", cstr("APPLE9:APPLE8:APPLE7:APPLE6:APPLE5:APPLE4:APPLE3:APPLE3v1:APPLE2:APPLE1:GLES2,0")),
            ("mobiledevice-min-ver", cstr("1857")),
            ("udid-version", u32(2)),
            ("artwork-scale-factor", u32(2)),
            *([("artwork-device-subtype", u32(1986))] if use_oled_props else []),
            ("device-perf-memory-class", u32(16)),
            ("allow-32bit-apps", u32(1)),
        ])
        if use_oled_props:
            product_props.extend([
                ("oled-display", u32(1)),
                ("has-round-cornered-mac-display", u32(1)),
                ("partially-occluded-display", u32(1)),
                ("supports-burnin-mitigation", u32(1)),
            ])
        product_props.extend([
            ("display-mirroring", u32(1)),
            ("sandman-support", u32(1)),
            ("lockdown-certtype", u32(1)),
            ("has-virtualization", u32(1)),
            ("upgradeable-memory", u32(0)),
            ("single-stage-boot", u32(1)),
            ("dual-iboot-support", u32(1)),
            ("atomic-firmware-update-support", u32(1)),
            ("ptp-large-files", u32(1)),
        ])
    elif effective_gamut:
        # CoreAnimation picks a 10-bit 2-plane 'b3a8' framebuffer for a wide-gamut display (MobileGestalt's ArtworkDisplayGamut,
        # Mac16,1's table entry is wide); "sRGB" asks for plain 8-bit 'BGRA' (4 B/px, one plane, cheaper to compose and copy).
        product_props.append(("artwork-display-gamut", cstr(effective_gamut)))
        if not bcfg["oled_display"] and effective_gamut.lower() == "srgb":
            product_props.append(("ideal-screen-colorspace", cstr("sRGB")))
    product_node = adt_node("product", properties=product_props)

    effective_root_model = root_model if root_model else ident.get("root_model", identity)
    root_compat = bcfg["board_compat"] + b"\0" + identity.encode() + b"\0" + bcfg["soc_compat"] + b"\0"
    if "target_sub_type" in ident:
        # 将 target_sub_type (如 K114cAP) 放到 compatible[0] 使 hw.target 与 HWModelStr 匹配真机分支；切勿放入 AppleARM。
        root_compat = ident["target_sub_type"].encode() + b"\0" + identity.encode() + b"\0"
        if effective_root_model != identity:
            root_compat += effective_root_model.encode() + b"\0"
        root_compat += bcfg["board_compat"] + b"\0" + bcfg["soc_compat"] + b"\0"
    target_props = ([("target-type", cstr(ident["target_type"])), ("target-sub-type", cstr(ident["target_sub_type"]))]
                    if "target_type" in ident else [])
    return adt_node(
        "device-tree",
        properties=[
            ("compatible", root_compat),
            ("#address-cells", u32(2)),
            ("#size-cells", u32(2)),
            ("model", cstr(effective_root_model)),
            *target_props,
            ("manufacturer", cstr("Apple Inc.")),
            ("serial-number", cstr(serial_number)),
            ("model-number", cstr("MX2H3")),
            ("region-info", cstr("CH/A")),
            ("mlb-serial-number", cstr(mlb_serial)),
            ("regulatory-model-number", cstr(ident.get("regulatory", "A3112"))),
            ("secure-root-prefix", cstr("md")),
        ],
        children=[
            chosen_node,
            cpus_node,
            psci_node,
            arm_io_node,
            adt_node("defaults", properties=[("sleep-disabled", u32(1)), ("vmm-present", u32(0))]),
            adt_node("options"),
            product_node,
        ],
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    default_board = os.environ.get("X1_BOARD") or os.environ.get("X1E_BOARD") or "asus-x1407qa"
    parser.add_argument("--board", default=default_board, choices=sorted(BOARDS), help="Target board profile (default asus-x1407qa)")
    parser.add_argument("--no-i2c-hid", action="store_true", help="Omit all I2C-HID child nodes from /arm-io (Stage-1 safe bring-up)")
    parser.add_argument("--stage1-readonly", action="store_true", help="Allow generating a Stage-1 read-only ADT without APFS root/boot UUIDs")
    parser.add_argument("--window-gib", type=int, default=4)
    parser.add_argument("--for-kc", action="store_true", help="Include boot-manifest-hash, TrustCache and RAMDisk placeholders")
    parser.add_argument("--no-ramdisk", action="store_true", help="Omit /chosen/memory-map/RAMDisk (required for real APFS libignition boot)")
    parser.add_argument("--addon", action="store_true", help="Add /chosen/memory-map/GpuAddon (needs <kernel>.gpuaddon on the ESP)")
    parser.add_argument("--lp-sip0", type=lambda s: int(s, 0), default=None)
    parser.add_argument("--display-gamut", default="", help='/product artwork-display-gamut, e.g. "sRGB" (empty: board default)')
    parser.add_argument("--oled-display", action=argparse.BooleanOptionalAction, default=None,
                        help="Override OLED/rounded/notched display properties in /product (default: board profile)")
    parser.add_argument("--identity", default="Mac17,9", choices=sorted(IDENTITIES), help="Model identity (default Mac17,9 = 14-inch M5 Pro)")
    parser.add_argument("--root-model", default="", help="Override root device-tree 'model' property (default: identity preset)")
    parser.add_argument("--ecore-count", type=int, default=4, help="Number of trailing CPUs marked cluster-type 'E' for sched_amp (default 4)")
    parser.add_argument(
        "--output",
        type=Path,
        default=Path(__file__).resolve().parents[2] / "build/efi/kernel-x1.macho.adt",
    )
    args = parser.parse_args()
    lp_sip0 = args.lp_sip0 if args.lp_sip0 is not None else (0x2 if args.for_kc else 0x0)
    adt_bytes = build_adt(args.window_gib, for_kc=args.for_kc, lp_sip0=lp_sip0, include_ramdisk=not args.no_ramdisk, include_addon=args.addon,
                          display_gamut=args.display_gamut, ecore_count=args.ecore_count, identity=args.identity, root_model=args.root_model,
                          board=args.board, no_i2c_hid=args.no_i2c_hid, stage1_readonly=args.stage1_readonly,
                          oled_display=args.oled_display)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(adt_bytes)
    print(f"Built ADT: {args.output} ({len(adt_bytes)} bytes, board={args.board}, window={args.window_gib} GiB, for_kc={args.for_kc}, lp_sip0={lp_sip0:#x}, ecores={args.ecore_count}, identity={args.identity}, no_i2c_hid={args.no_i2c_hid}, stage1_readonly={args.stage1_readonly})")


if __name__ == "__main__":
    main()
