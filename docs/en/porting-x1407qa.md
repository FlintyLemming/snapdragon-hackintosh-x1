# ASUS Vivobook 14 (X1407QA) porting guide

[简体中文](../zh-CN/porting-x1407qa.md) · [繁體中文](../zh-TW/porting-x1407qa.md) · **English**

This guide documents the experimental port of Snapdragon Hackintosh to the **ASUS Vivobook 14 (X1407QA)** running the Qualcomm Snapdragon X (`qcom,x126100` / `qcom,x1p42100`, codename Purwa) SoC `[measured]`. For general toolchain, IPSW, and macOS system-disk steps shared with the Lenovo Yoga Slim 7x (83ED), see [install.md](install.md) and [architecture.md](architecture.md).

Claims in this document are labeled by evidence source: **`[measured]`** (observed on target hardware, live Linux DT/sysfs, or host test runs), **`[upstream docs]`** (verified from upstream Linux, Mesa, UniXNU, or DarwinBoot repositories/documentation), and **`[inferred]`** (deduced from hardware/code analysis and pending on-device verification).

> [!WARNING]
> - **Experimental Purwa bring-up port — on-device macOS boot is not yet verified.** Code-level Stage 1–4 multi-board adaptation is implemented and host-tested `[measured]`, **but the mandatory Stage-0 Gate-2 PAC check on BIOS `Insyde X1407QA.314` is still pending** `[measured]`. Do not attempt macOS boot until Gate 2 passes.
> - **Never write to Qualcomm firmware partitions (`nvme0n1p1–p11`)** and **never modify `BootOrder`**. Always boot test entries via one-shot `BootNext` only, keeping your Windows Boot Manager (`nvme0n1p12`) and Linux fallback entries intact.
> - **Back up the ESP and primary/backup GPT before any disk or ESP write** (Section 3.2) and copy the backup to another device.
> - **Clean-room notice**: This repository distributes **no** Apple system files and **no** ASUS or Qualcomm firmware binaries. Linux/Windows drivers and ACPI/DeviceTree tables are used solely as hardware specifications; all required firmware must be read locally from the target machine's own Linux or Windows installation. Original MIT/BSD/APSL headers are preserved, and GPL components remain separate.

## Contents

1. [Status and scope](#1-status-and-scope)
2. [Measured hardware profile](#2-measured-hardware-profile)
3. [Stage 0 pre-flight checklist (mandatory)](#3-stage-0-pre-flight-checklist-mandatory)
4. [Stage 1 safe bring-up (external ESP only)](#4-stage-1-safe-bring-up-external-esp-only)
5. [Stage 2-4 bring-up](#5-stage-2-4-bring-up)
6. [Stage 5 roadmap and upstream feasibility](#6-stage-5-roadmap-and-upstream-feasibility)

---

## 1. Status and scope

| Stage | Scope | Current status |
| --- | --- | --- |
| **Stage 0** | Hardware/DT inventory, Gate 2 PAC check, raw `efi=debug` memory map, binary ESP/GPT backup | Hardware inventory complete `[measured]`; Gate 2 PAC check without `arm64.nopauth`, raw `efi=debug` map, and binary `nvme0n1p12`/GPT backup **pending** `[measured]` |
| **Stage 1** | UEFI → UniXNU → DarwinBoot → XNU console, 8-core SMP, dynamic GOP WC, read-only NVMe probe from external ESP | Multi-board ADT, XNU patches (`0003`/`0004`/`0021`/`0035`), `build-kc-x1e.sh`, `macos-x1407qa-stage1`, and driver MMIO guards implemented and host-tested `[measured]`; on-device boot pending Gate 2 `[inferred]` |
| **Stage 2–4** | Safe desktop (`macos-x1407qa-safe`), Purwa 4× DWC3 USB xHCI, ASUS I2C-HID keyboard + PixArt PTP touchpad, 2-cluster 11-OPP CPUFreq, 3-controller TSENS, 3S battery, single-LM DPU, WCN6855 BT | Driver adaptation and ASan/UBSan host unit tests implemented and passing `[measured]`; on-device verification pending Gate 2 and Stage 1 `[inferred]` |
| **Stage 5** | Adreno X1-45 Metal GPU, WCN6855 `ath11k` Wi-Fi, PMIC SPMI PWM backlight, WCD9385 + 2× speaker audio | Roadmap and upstream feasibility documented (`[upstream docs]` / `[inferred]`); implementation not started |

---

## 2. Measured hardware profile

All X1407QA values below were measured on the target machine under live aarch64 Linux (`Insyde X1407QA.314`, UEFI 2.90, Secure Boot disabled, Gunyah at EL2) and compared against the reference Lenovo Yoga Slim 7x (83ED) baseline `[measured]`.

| Subsystem | ASUS Vivobook 14 X1407QA (`asus-x1407qa`) | Lenovo Yoga Slim 7x 83ED (`lenovo-83ed`) | Porting impact |
| --- | --- | --- | --- |
| **SoC / DT compatible** | Snapdragon X X1-26-100 / Purwa (`qcom,x126100`, `qcom,x1p42100`, `soc_id=635`, rev 1.0) `[measured]` | Snapdragon X Elite X1E-78-100 / Hamoa (`qcom,x1e80100`) `[measured]` | Separate board profile `X1E_BOARD=asus-x1407qa` `[measured]` |
| **CPU topology** | 8-core Oryon, **2×4 clusters** (`Aff2=0..1`: MPIDR `0x0..0x300` `MIDR 0x512f0011`, `0x10000..0x10300` `MIDR 0x511f0011`), `710.4–2956.8 MHz` (11 SCMI OPPs), PSCI v1.1 `smc`, 19.2 MHz timer `[measured]` | 12-core Oryon, 3×4 clusters (`Aff2=0..2`), 13 SCMI OPPs `[measured]` | `cpus=8`, 4P+4E ADT tagging for `sched_amp`, 2-domain 11-OPP CPUFreq `[measured]` |
| **Core platform** | GICv3 `GICD 0x17000000` (64 KiB) / `GICR 0x17080000` (3 MiB, stride `0x40000`), TLMM `0x0F100000` (summary INTID `240`), APPS SMMUv2 `0x15000000`, GPU SMMUv2 `0x03DA0000`, SCMI shmem `0x18B4E000`, ADSP `0x87E00000` (58 MiB), SMEM `0xFFE00000` (2 MiB) `[measured]` | Identical base addresses and GICv3 layout `[measured]` | Reused as-is `[measured]` |
| **RAM / High DRAM** | **16 GB** LPDDR5X; high contiguous System RAM `0x880000000..0xbffffffff` (**14.0 GiB**, contains `gic-lpi-tables@8a0000000` 1 MiB and Linux CMA 128 MiB at `0xbf8000000`) `[measured]`; raw `efi=debug` map pending `[measured]` | 32 GB LPDDR5X (`0x880000000..0x1000000000`, 30 GiB high DRAM) `[measured]` | ADT `dram-size=0x380000000` (max window 14 GiB); patch `0035` adds 16 GiB rounding `[measured]` |
| **Internal NVMe** | PCIe Segment 6 (`pcie@1bf8000`, RP/DBI `0x70000000`, Endpoint CFG `0x70100000`, BAR0 `0x70300000`, `dma-coherent`), **SK hynix PC711 512 GB** (`1c5c:174a`), `nsid=1`, **512 B** sectors `[measured]` | PCIe Segment 6 (`0x70000000`/`0x70100000`), WD SN740, 512 B sectors `[measured]` | Matches `X1ENVMeBlock` out of the box; `-DX1E_NVME_READONLY=1` added for zero-write Stage 1 `[measured]` |
| **Internal GPT layout** | `nvme0n1p1–p11` Qualcomm firmware (**NEVER TOUCH**), `p12` Windows ESP (260 MiB), `p13` MSR, `p14` Windows C: (BitLocker), `p15` Recovery, `p16` `MYASUS`; ~0 unallocated space `[measured]` | Windows + Linux + APFS + iSC partitions `[measured]` | Stage 1 runs entirely from an external Linux ESP; Stage 2–3 desktop requires freeing space from `p14` inside Windows `[inferred]` |
| **USB xHCI (DWC3)** | **4 controllers**: `0x0A200000` (SID `0x14E0`), `0x0A400000` (`dwc3-mp`, SID `0x1400`), `0x0A600000` (Type-C 0, SID `0x1420`), `0x0A800000` (Type-C 1, SID `0x1460`) — **`0x0A000000` does NOT exist** `[measured]` | 3 controllers: `0x0A000000` (`0x14A0`), `0x0A600000` (`0x1420`), `0x0A800000` (`0x1460`) `[measured]` | Must drop `0x0A000000` (avoids bus fault / SError `[inferred]`) and size arrays to `kNumControllers=4` `[measured]` |
| **Display & backlight** | MDSS `0x0AE00000` / DPU `0x0AE01000` (rev `0x90020000`), eDP `0x0AEA0000` (`port@5` / `INTF_5`), **BOE `0x0929`** `1920×1200@60 Hz` (40 Hz alt), `300×190 mm`, sRGB LCD (single-LM `[inferred]`), stride `7680 B` (`XRGB8888`, `iomem` reserved `0xE4800000–0xE69BFFFF` `[measured]`, GOP PA `[inferred]`); **PMIC0 SPMI PWM backlight** (`spmi@c42d000/pmic@0/pwm`, enable `pmic@3/gpio@8800` pin 4, `max=4095`) `[measured]` | `2944×1840@60/90 Hz` P3 OLED (dual-LM) + eDP AUX DPCD backlight `[measured]` | Dynamic GOP WC (`0003`/`0021`), single-LM DPU auto-detect, `300×190 mm` sRGB defaults; keep `x1e-backlight=0` until SPMI PWM backend is added `[measured]` / `[inferred]` |
| **Keyboard (I2C-HID)** | GENI **I2C5** (`0x00B94000`), addr `0x3A`, desc `0x01`, **ASUS `0B05:4543`**, TLMM **GPIO 67** (`0x0F143000`), RIDs `0x36` (keys+LED) / `0x37` (consumer) / `0x5A` (ASUS `0xFF31` Fn) `[measured]` | GENI I2C1 (`0x00B80000`), addr `0x3A`, ITE `048D:8987`, GPIO 67, RIDs `0x32`/`0x33` `[measured]` | ADT board node + dynamic RID detection in `hid-keyboard.c` + `snap_i2c_fnkeys=1` `[measured]` |
| **Touchpad / Touch** | GENI **I2C1** (`0x00B80000`), addr `0x15`, desc `0x01`, **PixArt `093A:3020`** 5-finger Windows PTP (RID `0x03` mode / `0x05` selective / `0x54` 42 B input, `3911×2382`, `124.2×75.6 mm`), TLMM **GPIO 3** (`0x0F103000`); **no touchscreen** `[measured]` | I2C1 Synaptics `0x2C` + I2C9 Goodix `27C6:0123` touchscreen `[measured]` | Works with dynamic `hid-ptp` parser once ADT node is present; keep `x1e-touch-native=0` `[measured]` |
| **Lid switch** | TLMM **GPIO 92** (active-low) `[measured]` | TLMM GPIO 92 `[measured]` | Guarded by `x1e-lid=0` in Stage 1 / safe entries `[measured]` |
| **GPU** | **Adreno X1-45** (`chip_id 0x43030c00`, `a7xx_gen2`, `gmu_chipid 0x070f0000`, 1.5 MiB GMEM, 3 CCUs, UBWC 4.0 HBB=16) `[measured]` / `[upstream docs]`, MMIO `0x03D00000`, GMU `0x03D6A000`, 12 OPPs `280–1400 MHz`, fw `gen71500_{sqe.fw,gmu.bin}` + `qcdxkmsucpurwa.mbn` `[measured]` | Adreno X1-85 (`0x43050c01`, `a7xx_gen2`, `gen70500`, 3 MiB GMEM, 6 CCUs) `[measured]` | Stage 1–4 stays on CPU Metal (`x1e-gpu-probe=0 x1e-native-metal=0`); Stage 5 GPU track (Section 6.1) `[measured]` / `[inferred]` |
| **Wi-Fi** | Qualcomm **WCN6855 hw2.1 / QCNFA765** (`17cb:1103`) on PCIe4 `0004:01:00.0` (BAR0 `0x7C400000`, 32 MSI, `WLAN_EN` GPIO 117), Linux driver **`ath11k_pci`** (not `ath12k`) `[measured]` | WCN7850 (`ath12k`) `[measured]` | `WIFI_ADDON=0` default, `x1e-wifi=0`; use USB-C Ethernet in Stage 1–4; `ath11k` is Stage 5 (Section 6.2) `[measured]` / `[upstream docs]` |
| **Bluetooth** | `qcom,wcn6855-bt` on GENI UART14 (`0x00A98000`, `geniqup@ac0000`, SPI `806` / INTID `838`), max **3 Mbps**, `BT_EN` GPIO `116`, `WLAN_EN` GPIO `117`, fw `qca/wcnhpbtfw21.tlv` + `qca/wcnhpnv21g.b10c` `[measured]` | `qcom,wcn7850-bt` on same UART14 / GPIO 116–117, `3.2 Mbps`, `hmtbtfw20.tlv` `[measured]` | Driver adapted (`3.0 Mbaud` + WCN6855 firmware names) `[measured]`; disabled (`x1e-bt=0`) until BT firmware addon is packaged `[inferred]` |
| **Thermal (TSENS)** | **3 controllers**: `0x0C271000`, `0x0C272000`, `0x0C273000` (`0x0C274000` absent) `[measured]` | 4 controllers (`0x0C271000–0x0C274000`) `[measured]` | Parameterized `kNumControllers=3` so `0x0C274000` is never mapped `[measured]` |
| **Audio** | `qcom,x1e80100-sndcard`, SoundWire RX `0x06AD0000` / TX `0x06D30000` (**WCD9385**, reset GPIO `191`), WSA `0x06B10000` (**2× speaker amps**), DP audio `[measured]` | 4× WSA884x speakers `[measured]` | Keep `x1e-audio=0` in Stage 1–4; Stage 5 audio track (Section 6.4) `[inferred]` |
| **Battery** | `qcom-battmgr` via `pmic-glink` → ADSP (`X321-42`, `12.54 V` full, `50.01 Wh` design → **3S Li-Ion**, ~11.55 V nominal `[inferred]`, charge limits supported `[measured]`) | 2S Li-Ion (~7.72 V nominal) `[measured]` | `X1EBattery.h` falls back to `11550 mV` when `designMv == 0` `[measured]` |

> [!NOTE]
> On the target Linux installation, signed Purwa/ASUS firmware is already present locally under `/usr/lib/firmware/qcom/x126100/ASUSTeK/vivobook-16/`, `/usr/lib/firmware/qcom/gen71500_*`, `/usr/lib/firmware/ath11k/WCN6855/hw2.1/`, and `/usr/lib/firmware/qca/` `[measured]`. Some distributions store `.mbn`/`.elf` files compressed with `.xz`; decompress local copies before placing them into macOS `/private/var/firmware/` `[measured]`.

---

## 3. Stage 0 pre-flight checklist (mandatory)

Complete **both** steps below on the X1407QA under Linux before building or deploying any macOS payload.

### 3.1 Gate 2: Hardware PAC check under Gunyah EL2 (hard Go/No-Go gate)

macOS 27 (`arm64e` XNU, kept Apple kexts, and `dyld_shared_cache_arm64e`) strictly requires hardware Pointer Authentication (`FEAT_PAuth`) with Gunyah EL2 leaving `HCR_EL2.APK=1` and `HCR_EL2.API=1` so EL1 writes to `APIA/APIB/APDA/APDB/APGA` key registers and `PACIA`/`AUTIA` do not trap `[upstream docs]`.

Default Snapdragon Linux installations pass `arm64.nopauth` on the kernel command line `[upstream docs]`. On the X1407QA baseline boot, `/proc/cmdline` still contains `arm64.nopauth`, forcing `ID_AA64ISAR1_EL1` `PACA`/`PACG` to `0` (`paca=0/8`, `pacg=0/8`) `[measured]`. Because the kernel logs `forced to 0`, Purwa silicon exposes PAC `[inferred]`, but whether BIOS `Insyde X1407QA.314`'s Gunyah hypervisor allows EL1 PAC without trapping is **untested** `[measured]`.

1. Reboot to your Linux bootloader menu (systemd-boot, Limine, or GRUB) and edit the kernel command line for **one boot only** (do not overwrite your default entry):
   - **Remove** `arm64.nopauth`.
   - **Add** `efi=debug` (prints the raw UEFI `EfiConventionalMemory` descriptors and GOP details to the kernel log so you can verify an ≥ 8.5 GiB contiguous run and exact GOP physical address `[inferred]`).
2. Boot Linux. Reaching userspace proves that Gunyah did not trap Linux's EL1 PAC key register writes `[upstream docs]`.
3. Run [tools/stage0-pac-check.sh](../../tools/stage0-pac-check.sh) (read-only, no root) and save the `efi=debug` memory map:

```bash
bash tools/stage0-pac-check.sh
journalctl -k -b --no-pager | grep -iE 'efi:|ConventionalMemory|framebuffer|simpledrm' > <backup-dir>/efi-memmap-debug.txt
```

- **Pass criteria**: `/proc/cpuinfo` reports `paca` on **8 of 8 CPUs**, `AT_HWCAP` shows `PACA=1`, `pacia1716` prints `SIGNED: PAC active at EL0`, and `autia1716` prints `restored` `[measured]`. Also check `efi-memmap-debug.txt` for a contiguous `EfiConventionalMemory` run ≥ 8.5 GiB inside `0x880000000..0xbffffffff` (required for DarwinBoot's top-of-run 8 GiB window `[upstream docs]`); if the largest contiguous run is smaller than 8.5 GiB, set `X1E_WINDOW_GIB=4` in Section 4 `[inferred]`.
- **Fail outcome**: If Linux hangs or panics without `arm64.nopauth`, or PAC remains unavailable/trapping, hold the power button to reboot into your unmodified Linux entry (which keeps `arm64.nopauth`). Native EL1 `arm64e` macOS 27 is **blocked** on stock Gunyah in that case `[inferred]`.

### 3.2 Binary ESP, GPT, and device tree backup

`tools/backup-boot.sh` backs up the disk hosting `/boot` `[measured]`. If Linux is installed on an **external USB SSD** while Windows remains on internal `/dev/nvme0n1`, back up **both** the external Linux ESP and the internal Windows ESP (`nvme0n1p12`) plus primary/backup GPT and `/sys/firmware/fdt`:

```bash
sudo tools/backup-boot.sh <backup-dir>

OUT="<backup-dir>/internal-nvme-$(date +%Y%m%d-%H%M%S)"
sudo mkdir -p "$OUT"
SECT=$(sudo blockdev --getss /dev/nvme0n1)
TOTAL_512=$(sudo blockdev --getsz /dev/nvme0n1)
LAST=$(( TOTAL_512 * 512 / SECT ))

sudo dd if=/dev/nvme0n1p12 of="$OUT/nvme0n1p12-win-esp.img" bs=4M status=progress
sudo dd if=/dev/nvme0n1 of="$OUT/nvme0n1-gpt-primary.bin" bs="$SECT" count=34 status=none
sudo dd if=/dev/nvme0n1 of="$OUT/nvme0n1-gpt-backup.bin" bs="$SECT" skip=$(( LAST - 33 )) count=33 status=none
sudo sfdisk --dump /dev/nvme0n1 > "$OUT/nvme0n1-sfdisk.txt"
sudo cp /sys/firmware/fdt "$OUT/x1407qa.dtb"
efibootmgr -v > "$OUT/efibootmgr-v.txt"
( cd "$OUT" && sha256sum * > SHA256SUMS )
```

Copy `<backup-dir>` to another machine or offline storage. Never commit or share `efibootmgr-v.txt`, `config/machine.env`, or raw partition dumps containing machine UUIDs.

---

## 4. Stage 1 safe bring-up (external ESP only)

Stage 1 verifies `Insyde UEFI → UniXNU.efi → DarwinBoot.efi → XNU (EL1) → 8-core SMP → 1920×1200 GOP console → read-only SK hynix PC711 NVMe probe` **entirely from the external Linux ESP**, with **zero writes to the internal Windows NVMe (`nvme0n1`)** and **zero changes to `BootOrder`** `[measured]` / `[inferred]`.

### 4.1 Prepare per-machine identity and build the Stage 1 KC

1. Complete the shared toolchain, DroidVM k27 kernel tree, `tools/fetch-refs.sh`, `tools/build-unixnu-efi.sh`, `tools/stage1-kernel/prepare-tree.sh`, `tools/stage5-wifi/prepare-ath12k.sh` (still required so `X1EWifi` links, though it stays inert when `x1e-wifi=0` and `WIFI_ADDON=0` defaults automatically on `asus-x1407qa` `[measured]`), and `tools/build-trustcache.py` steps from [install.md](install.md) §4.1 and §6.
2. Generate a unique per-machine identity in `config/machine.env` (never commit this file). Because `X1E_NVME_READONLY=1` skips requiring APFS UUIDs and disk-layout bounds `[measured]`, you do **not** need to partition `nvme0n1` or run `detect-disk-layout.py` in Stage 1:

```bash
cp config/machine.env.example config/machine.env
tools/gen-identity.py
```

3. Build the Stage 1 read-only Kernel Collection and ADT with [tools/stage1-kc/build-kc-x1e.sh](../../tools/stage1-kc/build-kc-x1e.sh):

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa X1E_NVME_READONLY=1 X1E_NO_I2C_HID=1 tools/stage1-kc/build-kc-x1e.sh
```

*(If Stage 0 `efi=debug` showed no contiguous high-DRAM run ≥ 8.5 GiB, prepend `X1E_WINDOW_GIB=4` `[inferred]`.)*

What these flags enforce `[measured]`:
- `X1E_BOARD=asus-x1407qa`: selects the Purwa ADT (`dram-size=0x380000000`, 8 CPUs 2×4 with 4P+4E, `asus,vivobook-14-x1407qa` / `qcom,x1p42100`), passes `-DX1E_BOARD_ASUS_X1407QA=1` to native kexts, defaults `WIFI_ADDON=0`, and emits 0-byte GPU firmware stubs (never embedding 83ED firmware).
- `X1E_NVME_READONLY=1`: compiles `X1ENVMeBlock` with `-DX1E_NVME_READONLY=1` (`is_write_allowed() == false`, `write_enabled_ = false`, `klog_ready_ = false`) and passes `--stage1-readonly` to [build_x1e_adt.py](../../tools/stage1-kernel/build_x1e_adt.py) so APFS root/boot UUIDs are omitted.
- `X1E_NO_I2C_HID=1`: passes `--no-i2c-hid` to `build_x1e_adt.py` so zero I2C-HID nodes are emitted and `SnapI2CHID` performs no I2C probing.

### 4.2 Deploy to the external Linux ESP and arm one-shot `BootNext`

Verify `/boot` is your **external Linux ESP** (not `nvme0n1p12`), then deploy with [tools/deploy-esp.sh](../../tools/deploy-esp.sh):

```bash
findmnt -o SOURCE,TARGET,FSTYPE /boot
sudo tools/deploy-esp.sh --esp /boot
```

`deploy-esp.sh` backs up any existing `/boot/EFI/UniXNU/`, copies `UniXNU.efi`, `DarwinBoot.efi`, `kc-x1e.macho*`, and [config/unixnu.toml](../../config/unixnu.toml) with SHA-256 verification, creates a `UniXNU (macOS)` entry using `efibootmgr --create-only` (**leaving `BootOrder` untouched**), and sets a one-shot `BootNext` `[measured]`.

Reboot and select **`macos-x1407qa-stage1`** (`macOS 27 - X1407QA Stage 1 (console, 8c SMP, RO NVMe)`) in the UniXNU menu `[measured]`:
- Boot arguments enable `cpus=8 sheng-smp=1 -v vc-text=1 droidvm-display-hz=60` and an automatic safety reboot (`x1e-reset-after=120 x1e-boot-wdog=180 x1e-panic-wait=25`) `[measured]`.
- All 83ED and Stage 2+ drivers are explicitly disabled (`x1e-gpu-probe=0`, `x1e-usb-host=0`, `x1e-usb-smmu=0`, `x1e-wifi=0`, `x1e-bt=0`, `x1e-audio=0`, `x1e-dpu-*=0`, `x1e-backlight=0`, `x1e-batt=0`, `x1e-cpufreq=0`, `x1e-memlat=0`, `x1e-lid=0`, `x1e-hid-irq=0`, `x1e-native-metal=0`, etc.), guaranteeing zero probes of nonexistent `0x0A000000` (USB), `0x0C274000` (TSENS), or I2C-HID `[measured]`.
- Expected outcome: DarwinBoot banner → green progress bar → verbose XNU console on the `1920×1200` GOP framebuffer (using dynamic write-combine from patches `0003`/`0021`) → 8-core SMP bring-up → read-only SK hynix PC711 NVMe detection → waits for root volume (expected without APFS partitions) and auto-reboots after 120 seconds `[inferred]`.

### 4.3 Fallback and recovery path

- **Hang or black screen**: Wait 120 seconds for `x1e-reset-after=120`, or hold the power button to power off. Because `BootNext` is one-shot and `BootOrder` is never changed, the next power-on boots directly back to your normal Linux or Windows entry `[measured]`.
- **Clean up Stage 1 test files**: From Linux, remove `/boot/EFI/UniXNU/` and delete only the `UniXNU (macOS)` UEFI boot entry (`sudo efibootmgr -b <num> -B`). Never modify `nvme0n1p1–p12`.
- **Full ESP/GPT recovery**: Follow `RESTORE.md` inside `<backup-dir>` and verify `sha256sum -c SHA256SUMS` before restoring any image `[measured]`.

---

## 5. Stage 2-4 bring-up

Once Stage 1 reaches 8-core SMP and detects the SK hynix PC711 read-only, you can move to a safe desktop boot (`macos-x1407qa-safe`) and incremental Stage 2–4 driver bring-up.

### 5.1 Storage prerequisite and safe-desktop build

Because internal `nvme0n1` has ~0 unallocated space `[measured]` and upstream UniXNU / Snapdragon-Hackintosh ports boot root APFS (plus the 512 KiB persistent early-boot kernel log ring at the end of the iSC partition) from internal storage `[upstream docs]`:

1. Boot Windows, suspend BitLocker if active, and shrink `nvme0n1p14` (C:) in Windows Disk Management to free at least 100 GB (**never touch `nvme0n1p1–p11` or `p12`**).
2. Back in Linux, create adjacent APFS (`<apfs-part>`) and 501 MiB iSC (`<isc-part>`) partitions, build the macOS 27.3 system disk on an Apple Silicon Mac with `XnuCpuMetal.bundle`, and write the two partitions per [install.md](install.md) §3–§4.2. *(If using macOS 27.3 `26C62` or an sRGB panel, regenerating the ADT with `build_x1e_adt.py --display-gamut sRGB` is recommended `[upstream docs]`.)*
3. Populate the NVMe write whitelist and APFS volume UUIDs in `config/machine.env` (`X1ENVMeBlock` rejects every write outside `[X1E_NVME_SAFE_FIRST, X1E_NVME_SAFE_LAST]` and outside Apple APFS/iSC partitions `[measured]`):

```bash
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
# Then fill X1E_ROOT_UUID and X1E_BOOT_UUID from mac.conf into config/machine.env
```

4. Rebuild without `X1E_NVME_READONLY=1` and without `X1E_NO_I2C_HID=1`, deploy to the external Linux ESP, and pick **`macos-x1407qa-safe`** (`macOS 27 - X1407QA Safe (CPU graphics, 60 Hz, USB + Input)`):

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa tools/stage1-kc/build-kc-x1e.sh
sudo tools/deploy-esp.sh --esp /boot
```

### 5.2 Adapted Stage 2–4 subsystems

| Subsystem | Implementation for `asus-x1407qa` | Boot-args / bring-up notes |
| --- | --- | --- |
| **Purwa USB xHCI** (`native-usb/X1EUsbXhci.cpp`) | Maps Purwa's 4 measured DWC3 controllers (`0x0A200000`/SID `0x14E0`, `0x0A400000`/`0x1400`, `0x0A600000`/`0x1420`, `0x0A800000`/`0x1460`), drops nonexistent `0x0A000000`, dynamically sizes arrays to `kNumControllers=4`; 36-bit APPS SMMU identity map covers all 16 GB RAM `[measured]`. | Enabled in `macos-x1407qa-safe` (`x1e-usb-host=1 x1e-usb-smmu=1`) `[measured]`. USB-C Ethernet works via native Apple CDC/ECM/NCM/ASIX/Realtek8153 kexts in `kc-keep-x1e.txt` `[measured]`. Verify `dwc3-mp @ 0x0A400000` UEFI power state on device (`validHost` skips unpowered controllers safely) `[inferred]`. |
| **ASUS I2C-HID keyboard + PixArt PTP** (`native-input/`) | ADT emits `i2c-hid-kbd` (`0x00B94000`, `0x3A`, GPIO 67, `0B05:4543`) and `i2c-hid-tpd` (`0x00B80000`, `0x15`, GPIO 3, `093A:3020`), no touchscreen `[measured]`. `hid-keyboard.c` dynamically detects RIDs `0x36` (keys+LED), `0x37` (consumer), and `0x5A` (ASUS `0xFF31` Fn), ASan/UBSan-verified against the captured 196-byte descriptor `[measured]`. PixArt `093A:3020` uses standard 5-finger Windows PTP parsed dynamically by `hid-ptp` `[measured]`. | Enabled in `macos-x1407qa-safe` (`x1e-hid-irq=2 snap_i2c_fnkeys=1 x1e-touch-native=0`) `[measured]`. TLMM summary IRQ (`0x0F100000`, INTID `240`) matches 83ED `[measured]`. On-device verification pending `[inferred]`. |
| **2-cluster 11-OPP CPUFreq** (`native-display/X1ECpuFreq.h`) | Parameterized to `kNumDomains=2`, `kNumCpus=8`, and 11 measured Purwa SCMI OPPs (`710.4`–`2956.8 MHz`, `kBalancedKhz=2188800`, `kSoftThrottleLvl=7`); queries only domains `0..1`, avoiding Purwa firmware's phantom 3rd SCMI domain `[measured]` / `[inferred]`. | Enabled in `macos-x1407qa-safe` (`x1e-cpufreq=3`) `[measured]`. Keep `x1e-memlat=0` until Purwa 2-cluster DDR/LLCC monitor tables are added `[inferred]`. |
| **3-controller TSENS** (`native-display/X1ETsens.h`) | Restricted to Purwa's 3 existing controllers (`0x0C271000–0x0C273000`); never maps `0x0C274000` (ASan-verified in `test_board_purwa.cpp`) `[measured]`. | Verify Purwa `tsens0..2` thermal-zone channel mapping on device before relying on thermal throttling `[inferred]`. |
| **3S battery & ADSP path** (`X1EBattery.h`, `X1EAdspPas.h`) | Uses `designMv` when in `3000–24000 mV`, otherwise falls back to `11550 mV` nominal for X1407QA's 3S pack `[measured]` / `[inferred]`. Default ADSP firmware path is `/private/var/firmware/qcom/x126100/ASUSTeK/vivobook-16` `[measured]`. | `x1e-batt=1` enabled in `macos-x1407qa-safe` `[measured]`. Copy local Purwa ADSP firmware (decompressed) before testing `x1e-adsp-pas`; verify `q6-adsp-dtb` PA and `*.jsn` `qmi_instance_id` first `[inferred]`. |
| **Single-LM DPU & 1920×1200@60 LCD** (`X1EGopDisplay.cpp`, `X1EDpuPcc.h`) | eDP sits on `port@5` (`INTF_5`), matching 83ED VSYNC/underrun bits `[measured]`. `initDpuVsync()` auto-detects single-LM vs dual-LM from `VIG_1`; single-LM mode touches only `VIG_0`/`LM_0`/`DMA_0`/`DSPP_0` (flush mask `0x1`) with `300×190 mm` 60 Hz sRGB defaults, host-tested in `test_board_purwa.cpp` `[measured]`. | Safe entry keeps GOP CPU copy (`x1e-dpu-vsync=0 x1e-dpu-flip=0`) `[measured]`. After reaching the desktop, test native DPU flip with `x1e-dpu-vsync=1 x1e-dpu-flip=2` `[inferred]`. |
| **WCN6855 Bluetooth** (`native-bt/`) | Same UART14 (`0x00A98000`, INTID `838`) and GPIOs (`BT_EN=116`, `WLAN_EN=117`) as 83ED `[measured]`; driver adapted for `qcom,wcn6855-bt`, `3000000` baud (code `0x0E`), and firmware `wcnhpbtfw21.tlv` / `wcnhpnv21g.b%02x` (fallback `wcnhpnv21g.b10c`), host mock-tested `[measured]`. | Kept off (`x1e-bt=0`) in `macos-x1407qa-safe` because `WIFI_ADDON=0` omits `.gpuaddon` `[measured]`. Packaging WCN6855 BT firmware into an addon and verifying Purwa GCC vote / `3P3` GPIO are required before enabling `x1e-bt=3/4` `[inferred]`. |

---

## 6. Stage 5 roadmap and upstream feasibility

These four hardware areas diverge substantially from the Yoga Slim 7x (83ED) and are scoped as dedicated Stage 5 tracks.

### 6.1 Adreno X1-45 GPU (`0x43030c00` / `gen71500`) — kernel + NativeMetal

Feasibility is **high** (clean parameterization, not a rewrite) `[upstream docs]` / `[inferred]`:

- **Shared architecture with X1-85**: Both Adreno X1-45 (`0x43030c00`) and Adreno X1-85 (`0x43050c01`) are **`ADRENO_7XX_GEN2` (`a7xx_gen2`)** with identical UBWC 4.0 HBB=16, tile geometry (`96×32`, max `2016×2032`), and Linux `a6xx_gmu.c` / `a7xx_gpu_funcs` codepaths (`preempt_record_size = 4192 KiB`, BCMs `SH0/MC0/ACV`), and **Mesa `85fda3b` already defines `Adreno X1-45` (`0xffff43030c00`)** `[upstream docs]`.
- **Kernel driver deltas (`tools/stage1-kc/native-gpu/`)**:
  - Set `chip_id = 0x43030c00`, `gmu_chipid = 0x070f0000`, `gmu_cgc_mode = 0x00020222`, and disable IFPC `[upstream docs]`.
  - Load local Purwa firmware (`gen71500_sqe.fw`, `gen71500_gmu.bin`, OEM `qcdxkmsucpurwa.mbn` — all present on target Linux `[measured]`).
  - Add Purwa speedbins (`{0,0},{294,1},{263,2},{233,3},{141,4}`), 12 measured Purwa GPU OPPs (`280–1400 MHz`), and X1-45 `magic_regs` (`RB_DBG_ECO_CNTL=0x1`, `TPL1_DBG_ECO_CNTL1=0x00040724`, `SP_CHICKEN_BITS_2=0x00430800`, `RB_CCU_DBG_ECO_CNTL=0x02080000`, `enable_tp_ubwc_flag_hint=true`) `[measured]` / `[upstream docs]`.
  - **Halve GMEM to 1.5 MiB (`0x180000` bytes)** in `X1EAdrenoService.cpp` (`gmem_bytes`) and `X1EAdrenoCp.cpp` (`kRegUcheGmemMax`) (vs 3 MiB on X1-85) `[upstream docs]`.
- **`NativeMetal` deltas (`tools/stage4-native-metal/`)**:
  - Whitelist `0x43030c00` with native `a7xx_gen2` delay slots (no A750 nop workaround; 3 SPs / 6 Apple-equivalent cores) `[upstream docs]` / `[inferred]`.
  - **Parameterize 1.5 MiB GMEM (`0x180000`) and CCU cache offsets for `num_ccu = 3`** (currently hardcoded for 3 MiB GMEM / 6 CCUs on X1-85/A740, which would overflow GMEM if unchanged) `[upstream docs]` / `[inferred]`.

### 6.2 WCN6855 Wi-Fi (`ath11k_pci`) vs USB Ethernet

- **Upstream gap**: No `ath11k` / WCN6855 driver currently exists in `UniXNU/*`, `Snapintosh/*`, or this repository; `UniXNU/Ath12kWifi` wraps Linux `ath12k` for WCN7850 `[upstream docs]`.
- **Recommended Stage 1–4 networking**: Use a **USB-C Ethernet adapter** (`kc-keep-x1e.txt` already includes Apple's native CDC/ECM/NCM/ASIX/Realtek8153 USB Ethernet kexts `[measured]`).
- **Stage 5 native Wi-Fi path**: Reuse `Ath12kWifi`'s upper `mac80211`/`cfg80211`/`wpa_supplicant`/Apple80211 shim (keeping GPL components built separately), replace the lower hardware driver with Linux `ath11k` + `ath11k_pci`, and wire PCIe4 (`0004:01:00.0`, BAR0 `0x7C400000`, 32 MSI vectors), TLMM GPIO `117` (`WLAN_EN`), and the laptop's local OEM board data file (`bdwlan_wcn685x_2p1_nfa765a_AS_SA_X14QA.elf`) `[measured]` / `[inferred]`.

### 6.3 PMIC SPMI PWM backlight

- BOE `0x0929` LCD backlight is driven via **PMIC0 SPMI LPG PWM** (`spmi@c42d000/pmic@0/pwm`, period `416667 ns`, enable GPIO `pmic@3/gpio@8800` pin 4, `max_brightness=4095`), not eDP AUX DPCD `[measured]`.
- Keep `x1e-backlight=0` in Stage 1–4 (the panel remains at UEFI boot brightness `[inferred]`). Stage 5 requires a clean-room SPMI LPG PWM backend targeting the SPMI v7 arbiter (`0x0C400000`, whose register model is already used by patch `0038`) `[inferred]`.

### 6.4 WCD9385 + 2× speaker amplifiers audio

- Audio hardware uses `qcom,x1e80100-sndcard` with SoundWire RX (`0x06AD0000`) / TX (`0x06D30000`) attached to a **WCD9385** codec (reset TLMM GPIO `191`) and WSA (`0x06B10000`) driving **2× speaker amplifiers** (vs 4× WSA884x on 83ED), plus DP0–DP2 audio `[measured]`.
- Stage 5 requires adapting `tools/stage1-kc/native-audio/` to enumerate the WCD9385 SoundWire codec and 2-speaker WSA topology using the machine's local AudioReach topology file (`X1E80100-ASUS-Vivobook-16-tplg.bin`) `[measured]` / `[inferred]`.
