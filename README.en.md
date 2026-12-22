<p align="center">
  <img src="docs/assets/elite-circuit.webp" alt="Snapdragon X" width="100%">
</p>

<h1 align="center">Snapdragon Hackintosh X1</h1>

<p align="center">
  <b>macOS 27 booting straight from UEFI on Snapdragon X laptops</b><br>
  ASUS Vivobook 14 X1407QA (X1-26-100 · Adreno X1-45, default) · Lenovo Yoga Slim 7x (X1E-78-100 · Adreno X1-85) · macOS 27.3
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <a href="README.zh-TW.md">繁體中文</a> · <b>English</b>
</p>

<p align="center">
  <a href="https://github.com/FlintyLemming/snapdragon-hackintosh-x1">Repository</a> ·
  <a href="docs/en/porting-x1407qa.md">X1407QA porting guide</a> ·
  <a href="docs/en/install.md">Install guide</a> ·
  <a href="docs/en/benchmarks.md">Benchmarks</a> ·
  <a href="docs/en/architecture.md">How it works</a> ·
  <a href="CONTRIBUTING.en.md">Contributing</a>
</p>

---

> [!WARNING]
> This is experimental software, provided as is. Installing it can leave your device unbootable or lose data, so back up first and only try it on a spare machine. This is an independent, open-source, non-profit community project with no affiliation to Apple, Qualcomm, ASUS or Lenovo. It does **not** distribute any Apple system files or Qualcomm/ASUS/Lenovo firmware.

## What is it

[Snapdragon Hackintosh X1](https://github.com/FlintyLemming/snapdragon-hackintosh-x1) (forked from upstream [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)) runs macOS 27 **directly on Snapdragon X laptops**, with no virtual machine and no Linux host. The default build target is `asus-x1407qa` (ASUS Vivobook 14 X1407QA), while `lenovo-83ed` (Lenovo Yoga Slim 7x) remains fully supported. The boot chain is:

```
Stock Insyde UEFI → UniXNU boot menu → DarwinBoot → XNU (EL1, Gunyah at EL2) + native drivers
```

The kernel is based on Apple's open-source XNU 12377.121.6. The default `legacy` build pairs 27.2 (26B123) vma2 drivers with the 27.3 (26C62) system disk. The experimental `26C60` profile uses matching 27.3 drivers. `26C60-control` uses the 27.2 drivers for comparison (upstream `lenovo-83ed` hardware results `[upstream docs]`: [December 20](docs/en/benchmarks.md#dec20), [December 19](docs/en/benchmarks.md#dec19), [December 18](docs/en/benchmarks.md#dec18), [December 16](docs/en/benchmarks.md#dec16)).

## Hardware support (ASUS Vivobook 14 X1407QA · `asus-x1407qa`, default)

The table below reflects the current state on **ASUS Vivobook 14 X1407QA** (`X1-26-100` · `Adreno X1-45`, 16 GB, macOS 27.3 `26C62`). Support for `lenovo-83ed` (Yoga Slim 7x) remains intact; see [Benchmarks](docs/en/benchmarks.md) for its historical results.

| Feature | Status | Notes |
| --- | :---: | --- |
| Oryon CPU (`X1-26-100`, 8 cores) | ✅ | `[measured]` All-core SMP, scaling up to `2956.8 MHz`, TSENS `31–37°C`, EC fan telemetry (`2580 RPM`) |
| GPU (`Adreno X1-45`) | ✅ | `[measured]` Native Metal desktop compositing, DCVS (`1107 MHz`); reported as `Apple M5 Pro GPU (Adreno X1-45)` (`product-soc-name` stays `Apple M5 Pro` for `Mac17,11` compatibility) |
| Internal display (1920×1200) | ✅ | `[measured]` Clean `1920×1200` / `960×600 (HiDPI)` without notch or OLED properties; lid blanking and backlight enabled (`x1-lid=1`, `x1-backlight=1`) |
| NVMe SSD / APFS | ✅ | `[measured]` Boots from the internal SSD with an LBA write-protect allowlist |
| Keyboard / trackpad | ✅ | `[measured]` `hid_irq=2`, clickpad working |
| USB (xHCI, 3 controllers) | ✅ | `[measured]` `X1UsbXhci` working in `ioreg -p IOUSB` (cosmetic note: `SPUSBDataType` is empty) |
| Wi-Fi (WCN6855, GPL-separated `ath11k`) | ✅ | `[measured]` WPA3-SAE / WPA2, `cc=CN`, `5180 MHz`, `0.84 s` join, `2161.3 Mbps` sustained (`2401.9 Mbps` max), `0%` ping loss (`5.111 ms` avg), `x1-wifi-irq=0` polling, `x1-wifi-debug=0`. Fixed single-threaded `flush_work(&ar->wmi_mgmt_tx_work)` (`2× 5 s` → `85 ms`), `ath11k/reg.c:815` `ATH11K_11D_RUNNING` (`20 s` deadlock removed), and `__ath11k_dbg` mask check |
| Bluetooth (WCN6855 UART14 / QUP1 SE6) | ✅ | `[measured]` `3 Mbaud`, HCI-IBS TX wake gating (`ret=0 tmo=0`), `le_adv` RX (`0` drops), macOS device discovery verified (note: benign `0x0c6d` `st=0x11` on `HCI_Write_LE_Host_Support`) |
| Speakers / internal mic (`ASUS Vivobook 14 Audio`) | ✅ | `[measured]` AudioReach/ADSP (`st=70 err=0 hal=1`), speakers audible; internal DMICs (`gpio6/7`, `mux=1,2`) powered by **`WCD9385` `MICB3` (`0x3025=0x50`)** at **`2.4 MHz` (`DIV_4`, `0x084=0x05`)** via `bobb1` (`3032 mV`) + `gpio191` reset + TX SWR `0x06D30000` (fixing the upstream Linux `7.3.6-47-omarchy` DT `MIC BIAS1` bug, which records `0/61440`). Voice Memos works under `Transport: Built-in` after restoring `SILManagerAssets.framework` + `SILManagerComponent.framework/secureindicatorassets/` from the user's own matching `27.3` IPSW into `/System/Volumes/Preboot/Cryptexes/ExclaveOS/` (never redistributed) |
| Battery | ✅ | `[measured]` `100%` / AC readout via `pmset` |
| Platform daemons (`x1-absentd`) | 🔧 | `[measured]` `/usr/local/libexec/x1-absentd` parks `dasd`, `ospredictiond`, and `mobileactivationd` cleanly; `endpointsecurityd` is excluded from `k27-deny-exec` (early-boot `pid 20` AMFI panic before `amfid`), currently a harmless 30 s retry |
| Front camera (OV02C10) | 🔧 | `[measured]` Photo Booth captured `154` frames @ `30.06 fps` (`lp-sip0=2051` maintenance entry). Back on the default `lp-sip0=2050`, the CMIO extension stays `[activated enabled]` and lists `X1 FaceTime HD Camera`; `x1-camsnap` streams steadily at about 30 fps in that mode, and the user confirmed that the Photo Booth image looks normal. Needs a KC built with `X1_CAMERA_LINUX`, booted from `macos-x1407qa-camera`; see the [install guide](docs/en/install.md) |
| NPU (Hexagon v73 / FastRPC) | 🔧 | `[measured]` `x1-npud` online after a manual start (HMX, 8 MiB VTCM, about `1400 MHz`); median FP16 256³ GEMM `70.43 → 108.26 GFLOPS` with IRQ and hardware coherency enabled. Metal offload is off by default, and a 1024³ GEMM hangs the DSP; see [npu.md](docs/en/npu.md#x1407qa) |
| Sleep / external USB-C DP / VPU / hardware ALS / GPU Slumber | ⏳ | `[measured]` Pending (`x1_sleep_enable=0`, `dp0 unprobed`, `typec en=0`, `vpu idle`, `sns_probe=0`, `gpu_slumber=0`) |

✅ verified on real hardware · 🔧 in progress · ⏳ not yet verified. Full details and bring-up notes are in the **[X1407QA porting guide](docs/en/porting-x1407qa.md)**.

## Historical benchmarks (`[upstream docs]`, `lenovo-83ed` Yoga Slim 7x 32 GB only, NOT X1407QA)

> [!NOTE]
> The Geekbench 7 and frame-pacing figures below are `[upstream docs]` reference results from **`lenovo-83ed` (Yoga Slim 7x, X1E-78-100 / Adreno X1-85, 32 GB)** — **not** X1407QA numbers. System-wide Geekbench 7 results for X1407QA have not been recorded yet.

| Test | macOS 27.3 (`lenovo-83ed`) | Windows 11 (same machine) | Ratio |
| --- | ---: | ---: | ---: |
| CPU single-core | **2,219** | 2,119 | +4.7% |
| CPU multi-core | **16,025** | 14,967 | +7.1% |
| GPU Metal (pure GPU, no NPU) | **20,999** | — | ≈ 1.3× the Win11 GPU score |
| GPU Metal (Hexagon NPU-assisted, `NM_V2_NPU_OFFLOAD=1`) | **22,418** | — | +7.10% over `20,931` (branch retest median **22,610**; see [npu.md](docs/en/npu.md)) |
| GPU OpenCL (pure GPU) | **15,984** | 15,910 | 100.5% |

Historical `lenovo-83ed` smoothness: dragging a frosted-glass window over the Safari start page averages **90.02 FPS** (1% low 87.58 FPS, 0% of frames over 16 ms); with Maps and Photos launching simultaneously, **86.35 FPS**. GPU memory bandwidth is **97 GB/s** and CPU memory bandwidth is **115 GB/s** (on par with Win11). See [Benchmarks](docs/en/benchmarks.md) for the method and optimization history.

## Quick start

The full walkthrough is in the **[install guide](docs/en/install.md)** and **[X1407QA porting guide](docs/en/porting-x1407qa.md)**. In short:

1. Keep Windows on the laptop and install an aarch64 Linux next to it for building and deploying.
2. Back up the ESP and partition table: `sudo tools/backup-boot.sh`.
3. Free about 100 GB and create an APFS partition plus an iSC partition.
4. Use [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) to build the kernelcache and system disk from a macOS 27.3 IPSW that you download yourself, then write the disk into the new partitions.
5. Generate a **unique** serial number and disk config for your machine: `tools/gen-identity.py` and `sudo tools/detect-disk-layout.py --write`.
6. Build the bootloader and kernel: `tools/build-unixnu-efi.sh` and `tools/stage1-kc/build-kc-x1.sh` (defaults to `X1_BOARD=asus-x1407qa`; pass `X1_BOARD=lenovo-83ed` for Yoga Slim 7x).
7. Deploy to the ESP and arm a one-time boot: `sudo tools/deploy-esp.sh`, then reboot.

> [!IMPORTANT]
> Every machine must generate its own serial number, MLB and MAC with `tools/gen-identity.py`. Never copy someone else's `config/machine.env`, and never commit yours (`.gitignore` already excludes it).

## Repository layout

| Path | Contents |
| --- | --- |
| [patches/xnu-x1/](patches/xnu-x1/) | xnu-12377 kernel patches (SMP, console, PSCI, memory layout, macOS 27 compatibility, sleep, …) |
| [patches/efi/](patches/efi/) | DarwinBoot patches (8 GiB memory window, EBS diagnostics) |
| [patches/drivers/](patches/drivers/) | Upstream driver patches (16 CPUs, RTC clock, the full Ath12kWifi changes) |
| [tools/stage1-kc/](tools/stage1-kc/) | **Native kext sources** and the Kernel Collection build |
| [tools/stage1-kernel/](tools/stage1-kernel/) | XNU kernel build and Apple Device Tree (ADT) generator |
| [tools/stage4-native-metal/](tools/stage4-native-metal/) | Full patches and build scripts for the native Adreno X1-45 / X1-85 Metal plugin (`v59` + `compat` + `x145` + `ds-mips` + `astc` + `rha`, parallel compiler pool, pack cache, opt-in NPU offload & Photos XR) |
| [tools/cdsp-npu/](tools/cdsp-npu/), [tools/usb4/](tools/usb4/) | Hexagon NPU userland stack ([npu.md](docs/en/npu.md)) and `lenovo-83ed` opt-in USB4 firmware extraction helper |
| [tools/stage5-wifi/](tools/stage5-wifi/), [tools/stage5-bt/](tools/stage5-bt/) | Wi-Fi / Bluetooth userland components |
| [tools/perf-suite/](tools/perf-suite/), [tools/frame-pacing/](tools/frame-pacing/) | Benchmark and smoothness suites (required for PRs) |
| [config/](config/) | Boot menu template and per-machine config template |
| [docs/](docs/) | Documentation in three languages |

## Contributing

PRs are welcome. **Every PR must include before/after benchmark numbers**, or it will not be merged. See [CONTRIBUTING.en.md](CONTRIBUTING.en.md).

## Credits

This project is forked from upstream [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh) ([upstream website](https://apple.sqlsec.com/)) and builds on the work of these communities (alphabetical): [UniXNU](https://github.com/UniXNU) (boot, DarwinBoot, driver framework), [Snapintosh](https://github.com/Snapintosh) (X2 Elite, SnapI2CHID), [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) (k27 kernel and KC toolchain), [xnulinux](https://github.com/AFK-surf/xnulinux), [lenzhang/UniXNU-xiaomipad8pro](https://github.com/lenzhang/UniXNU-xiaomipad8pro), [yzddmr6](https://github.com/yzddmr6), [CyberK1911](https://github.com/CyberK1911), [mccding](https://github.com/mccding), [Mesa](https://gitlab.freedesktop.org/mesa/mesa), and Apple's open-source [XNU](https://github.com/apple-oss-distributions/xnu). The full list is in [tools/fetch-refs.sh](tools/fetch-refs.sh).

## License

The project's original code is released under the [MIT License](LICENSE); see [NOTICE](NOTICE) for third-party code. Each source file is governed by the license in its header. Code adapted from third parties keeps the original copyright notice (MIT / BSD / APSL). GPL components such as Ath12k Wi-Fi are built as separate components under their original license. This repository contains no Apple, Qualcomm, ASUS or Lenovo binaries.
