# Benchmarks and optimization

[简体中文](../zh-CN/benchmarks.md) · [繁體中文](../zh-TW/benchmarks.md) · **English**

This page records current performance, what the major optimizations gained, and the **standard test method**. Every PR must be measured this way and include before/after numbers (see [CONTRIBUTING.en.md](../../CONTRIBUTING.en.md)).

## ASUS Vivobook 14 X1407QA (`asus-x1407qa`, default target)

> [!NOTE]
> System-wide Geekbench 7 and frame-pacing baselines for **ASUS Vivobook 14 X1407QA** (`X1-26-100` · `Adreno X1-45`, 16 GB, macOS 27.3 `26C62`) have not been recorded yet. See [README.en.md](../../README.en.md) and the [X1407QA porting guide](porting-x1407qa.md) for current `[measured]` hardware bring-up status (including WCN6855 Wi-Fi `2161.3 Mbps` sustained throughput, WCD9385 DMIC capture, and native Adreno X1-45 Metal compositing).
>
> **Except for the X1407QA NPU section directly below, all Geekbench 7, NPU, Metal, USB4, and December 16–20 numbers below are `[upstream docs]` reference measurements from `lenovo-83ed` (Lenovo Yoga Slim 7x, X1E-78-100 / Adreno X1-85, 32 GB, macOS 27.3 `26C60`) — NOT X1407QA results.**

### X1407QA NPU (`[measured]`, 2026-12-22)

| Test | Control | Experiment | Change |
| --- | ---: | ---: | ---: |
| FP16 GEMM 256³ (default → IRQ + hardware coherency) | 70.43 GFLOPS | **108.26 GFLOPS** | +53.7% |
| Q4_0 GEMM 4×256×512 (default → IRQ + hardware coherency) | 0.46 ms | **0.38 ms** | −17.4% |
| Synthetic MPSGraph, warm p50 (GPU only → auto-routed to NPU) | 16.16 ms | **5.23 ms** | 3.09× |

All values are medians of 3 runs. See [npu.md](npu.md#x1407qa-results) for the setup, limitations and untested items.

### X1407QA Weather and Photos (`[measured]`, 2026-12-21)

- **Weather**: the driver used to refuse `Depth32Float_Stencil8` mipmapped textures (16×16, 4 levels), which crashed the app. It opens with `NativeMetal-x1-ds-mips.patch`.
- **Depth/stencil mip readback**: `probes/depth_stencil_mips.mm` covers 16×16, 100×40, 256×256, 257×257 and 960×600 and compares every pixel of every level. Both the default setting and `NATIVE_METAL_FORCE_SYSMEM=1` gave 0 wrong pixels, and `X1GpuResets` stayed at 0.
- **Photos**: the `X1_PHOTOS_XR=1` build opens an empty library. Thumbnails are not verified; see the [Photos XR notes](../../tools/stage4-native-metal/photos/README.en.md).
- **ASTC**: `NativeMetal-x1-astc.patch` adds the ASTC LDR and sRGB 2D formats (4×4 to 12×12); HDR is not included. On X1-45, `probes/astc_formats.mm` passed for all 14 block sizes: constant blocks match the CPU value, and in 217732 random blocks every texel with a defined LDR value matches an Apple M2 (102727 of those blocks also contain texels LDR does not define, which are not compared). The probe was run by loading the driver without installing it. After installing it and rebooting, Weather receives map tiles as `ktx_8x8_ldr`; in the first minute of its log, failed ASTC 8×8 (`MTLPixelFormat` 212) creations and `copyTexture` errors are both 0 (95 and 112 in about 21 minutes with the previous driver), `X1GpuResets` stays 0, and the user confirmed that the map looks normal.
- **Desktop half-float textures**: the driver did not support `&RhA` (lossless-compressed RGBA16Float) IOSurfaces, so WindowServer kept logging `Failed to allocate MTLTexture from IOSurface`. With `NativeMetal-x1-rha.patch`, all 11 sizes in `probes/lossless_surfaces.mm` pass with 0 wrong pixels in both GPU readback and CPU reads (the old driver refused 10 of them), and `&BGA` results are unchanged. After installing it and rebooting there were 0 such errors in about 4 minutes (382 in the first two minutes of a boot with the old driver) while WindowServer and Notification Center held `&RhA` surfaces, `X1GpuResets` stayed at 0, and the user confirmed that the desktop widgets look normal (2026-12-22). The performance effect has not been measured.
- **Known limitation**: the compute ASTC encoders in the system's `MXI.framework` exceed the shader compiler's complexity limit and do not compile; Weather's map tiles arrive already compressed, and no such compile error was logged in this run. Before/after performance has not been measured.

## Upstream `lenovo-83ed` mainline reference results (`[upstream docs]`, as of 2026-12-20, macOS 27.3 `26C60`)

Test machine: Lenovo Yoga Slim 7x 83ED, X1E-78-100, 32 GB LPDDR5X-8448, on AC power, 90 Hz (`[upstream docs]`).

### Geekbench 7.1 (`[upstream docs]`, `lenovo-83ed`)

| Test | macOS (upstream `lenovo-83ed`) | Windows 11, same machine | Linux, same machine |
| --- | ---: | ---: | ---: |
| CPU single-core | **2,219** | 2,119 | — |
| CPU multi-core | **16,025** | 14,967 | 12,404 |
| GPU Metal (pure GPU, no NPU) | **20,999** | — | — |
| GPU Metal (Hexagon NPU-assisted, `NM_V2_NPU_OFFLOAD=1`) | **22,418** | — | — |
| GPU OpenCL (pure GPU) | **15,984** | 15,910 | — |

`[upstream docs]` CPU results were measured on December 12. Pure-GPU scores are individual best runs from December 14 (Metal 20,999 on 5.52f; OpenCL 15,984 on 5.52j, about 0.5% above Windows on the same laptop). The NPU-assisted Metal score (22,418) was measured on December 18 on `lenovo-83ed` with opt-in `NM_V2_NPU_OFFLOAD=1` (**+7.10%** over the same-day `20,931` baseline; dynamic router `20,733 → 22,402`, **+8.05%**).

[**Build, deploy and benchmark the Hexagon NPU**](npu.md) (including [X1407QA bring-up notes](npu.md#x1407qa))

`[upstream docs]` The `lenovo-83ed` [branch retest](npu.md#retest) used three alternating pairs on one bundle; median GPU-only → assisted scores were **20,848 → 22,610 (+8.45%)**.

`[upstream docs]` In the [single run with rebuilt kernels](npu.md#kernel-ab) on `lenovo-83ed`, the candidate scored **20,689 → 22,671 (+9.58%)** on Metal (GPU only → NPU assisted). Unexpected restarts occurred with the old startup jobs; [delayed startup and readiness checks](npu.md#startup-retest) passed three consecutive boots. Median same-buffer dispatch time with DCVS was 1.50 → 1.45 ms across three suite runs; the underlying reset cause is unknown.

<a id="dec20"></a>

### Upstream hardware results from December 20 (`[upstream docs]`, `lenovo-83ed` `26C60`)

- **3-port USB4 / Thunderbolt 4 open-sourced (`X1_USB4=1` + `x1-usb4=7`, `lenovo-83ed` only)**. Integrated `tools/stage1-kc/native-usb4/` and the read-only firmware extraction helper `tools/usb4/extract-uc-fw.sh` (default builds keep `X1_USB4=0`). Verified on 83ED `26C60` with 9 vtables (`0 problem slots`), `verify_26c60.py --usb4-u1 --loaded` (`com.x1.driver.Usb4 1.0.0` loaded, `97 loaded UUIDs match KC`), `SPThunderboltDataType` enumerating `Bus 0 / Bus 1 / Bus 2` (Port 1 `mode=usb4-gen3 spd=20G`, `crc=0`, `fault=0`, `gfsr=0`), `pixel_regression` **21/21 PASS**, `threadgroup_memory` **PASS**, 24-byte all-`0xff` `AppleDiagnosticDataSysCfg`, and `X1BlockModesSelfTestPassed = Yes`.
- **1-round benchmark (upstream `be5273c` 3-run median → all PRs + USB4, 83ED 90 Hz)**. CPU single `2,176 → 2,223` (**+2.16%**), multi `16,399 → 16,382` (-0.10%), Metal `20,668 → 20,853` (**+0.90%**), OpenCL `15,679 → 15,713` (**+0.22%**), `BENCH_BW_VEC4` DCVS `69.12 → 69.20` GB/s (+0.12%), OPP11 `68.94 → 68.98` GB/s (+0.06%), Safari drag avg `90.004 → 89.962` FPS, 1% low `84.856 → 83.625` (-1.45%, `>16ms = 0.074%`). Note: one self-recovered GPU preemption timeout occurred early after boot while restoring multiple GUI apps (`X1GpuResets=1`, `X1GpuRecoveryFailures=0`, `X1GpuPoisoned=No`), with `0` additional resets during the entire benchmark run (`1 → 1`).

<a id="dec19"></a>

### Upstream hardware results from December 19 (`[upstream docs]`, `lenovo-83ed` `26C60`)

- **Photos (XR) and Color LCD compatibility**. Fixed blank All Photos / Months / Years thumbnails on the zero-plane 554 path under Color LCD (publish the linear receipt before scheduling, restrict writers per batch, trigger the gallery scan, and speed up ARM64 NEON 554 writeback to ~2.2–2.4 ms). On 83ED `26C60`, both the trace and release builds passed three cold starts, 30 Library/Collections round trips, single-asset viewing, edit, and full HDR toggle with `0` GPU resets. `X1_PHOTOS_XR=0` remains the default; please visually verify short-frame flicker and HDR color accuracy on the physical OLED panel. See [Photos XR notes](../../tools/stage4-native-metal/photos/README.en.md).
- **Compact menu bar with Dynamic Island (`compact_menubar.py`, `lenovo-83ed` `26C60` only)**. Patches the `Eraserhead_1986` vector shape in the user's own `SystemAppearance.bundle/Contents/Resources/Assets.car` in place, lowering the menu bar from `45 pt` to `35 pt` while keeping the active Dynamic Island (`57×28 pt`, `4 pt` below the top edge). No executables or trust cache changes are needed (see [install guide §6.3](install.md#compact-menubar)).
- **Thunderbolt / USB4 (milestone, driver source integrated December 20)**. Completed cold boot of all three Host Routers (10,000 control reads with 0 errors; System Information shows `Qualcomm 0x05C6:0x0938`), eliminated CL0 hard resets, achieved bidirectional XDomain discovery with an M1 Max MacBook Pro (enumerating `Qualcomm / Yoga Slim 7x` and `Internet Protocol`), and brought up the ThunderboltIP bridge `en5` (`ping` 10/10 0% loss; 64 MiB TCP Yoga→Mac **380.13 MiB/s / 3.189 Gbps**). PCIe/USB3/DP tunneling and multi-port concurrent stress testing remain in progress.
- **Community fixes (`6ba03ad`, `#21/#22/#23/#24`)**. Lowered `FT_MOCKFS` to `24` (`vfs.generic.maxtypenum` `1836016492 → 29`, `lsvfs` `0.00s`), fixed 6 SMMU GR0 `TLBIALLNSNH` offsets (`0x78 → 0x68`), added ELAN `0x04f3:0x3303` touchpad descriptor support, and hardened `SnapI2CHID` with the leaf-locked `SnapHIDReportQueue` ring buffer. Verified on 83ED `26C60` with zero watchdogs, zero GPU resets, and zero new crashes.

<a id="dec18"></a>

### Upstream hardware results from December 18 (`[upstream docs]`, `lenovo-83ed` `26C60`)

- **Hexagon NPU**. `Live Text` K1B median dropped to **630 ms**; `Super Resolution` whole-graph NPU offload ran **2.4x** faster; `Face Tracking` reached **21.6 ms** with VTCM tiling; opt-in `NM_V2_NPU_OFFLOAD=1` lifted Geekbench 7 Metal to **22,418**, while the pure-GPU peak (**20,999**) remains tracked separately as the no-NPU baseline.
- **Display and color profile**. Fixed built-in `SPDisplays` reporting; merged Photos/Color XR extended-range pixel fixes (PR #10, `b7acd86`); fixed `&BGA` BPE (`4 / 1 / 1024`) and 10-bit digital-out validation (Issue #15).
- **SMC and kernel assertions**. `X1AppleSmc` added type-0 and `0xa8` enumeration (`X1AppleSmcRefusedClients` `1,928 → 0`, `PerfPowerServices` steady at `0.0%` CPU); optional `0043-x1-dev-no-assertions.patch` (`XNU_ASSERTIONS=0`, inspired by `AFK-surf/xnulinux#203`) yielded 3-run median gains of **-28.0%** on `open_close_50k`, **-22.0%** on `spawn_true_200`, **-19.2%** on `mmap_fault_64k_2k`, and **-19.0%** on `ioreg_smc_25`.
- **Community PRs and stability**. Merged `SnapI2CHID` lock-ordering fix (PR #17, `af212fd`), Metal submit optimization (PR #20, `82c86c3`), GPU preemption timeout recovery and fence fault accounting fix (Issue #15), `FairPlayIOKit` KC keep (Issue #16), and `ath12k` clang fallback (Issue #15), all verified on build `565`.

<a id="dec16"></a>

### Upstream hardware results from December 16 (`[upstream docs]`, `lenovo-83ed`)

These measurements come from several builds on the 32 GB Yoga Slim 7x 83ED.

- **Compatibility kernel**. Build 5.57 used XNU 12377.121.6 with Darwin 27.3.0 compatibility and 26C60 drivers. One reset after the first boot remains unexplained. The same build reached the desktop on retry, all 94 loaded entries matched the KC and 21/21 pixel checks passed. On 5.59 both Live Text samples matched the then current reference in six runs each.
- **Battery**. After a cold boot on 5.55d, health read Normal, maximum capacity was visible and `powerd` restored the 80% stop and 75% resume thresholds. With PowerLog enabled and SMC polling disabled, `PerfPowerServices` averaged 0.013% CPU over 301 seconds and battery records appeared. The 24-hour chart and repeated lid sleep cycles await verification.
- **Camera**. A real scene yielded 294 frames in 10 seconds. The CMIO extension delivered frames to Photo Booth and FaceTime. In two shutter cycles in Photo Booth on 5.52k the sensor powered down, the light went off and the stream went black. Reopening restored capture. Call quality and image quality await verification.
- **Hexagon**. The `cr_td` detection stage took 53.7 ms. After AIR metadata caching, warm median Live Text times on two images were 837 / 818 ms. Moving `cj_v3` W450 and W1000 to the NPU brought these to 832 / 816 ms. Both outputs differed from the reference and still had recognition errors. The Live Text times cover the entire mixed pipeline.

### Microbenchmarks and smoothness

| Metric | Result | Reference |
| --- | ---: | --- |
| GPU memory bandwidth (`BENCH_BW_VEC4`) | **97.05 GB/s** | Linux Mesa on the same machine: 74.69 GB/s |
| CPU memory bandwidth | **115.2 GB/s** | On par with Win11 |
| GPU SGEMM 1024 | **~97 GFLOPS** | — |
| Safari frosted-glass window drag (90 Hz) | **avg 90.02 FPS**, 1% low 87.58 FPS, 0% of frames > 16 ms | Full rate is 90 FPS |
| Window drag while Maps and Photos cold-launch | **avg 86.35 FPS** | — |
| `pixel_regression` | **21/21 pass** | Golden images rendered on an Apple M1 Max |

## Optimization history

| Optimization | Before | After | Gain |
| --- | ---: | ---: | ---: |
| Per-cluster CPU DVFS + TSENS thermal control + memory-latency tuning (multi-core) | 13,242 | 16,025 | +21% |
| CPU single-core | 2,042 | 2,219 | +8.7% |
| Native Adreno Metal (replacing CPU software rendering) + GMU bandwidth vote + GPU LLCC + SMMU ACTLR | Metal 4,641 | 13,226 | +185% |
| Fixed GMU LPDDR5x-8448 bandwidth vote | GPU BW 49.72 GB/s | 81.31 GB/s | +63.5% |
| CPUCP SCMI MEMLAT lifts the memory-bandwidth wall | CPU BW 48.4 GB/s | 115.2 GB/s | +138% |
| Same change, GPU side | GPU BW 81.31 GB/s | 97.05 GB/s | +19% |
| NativeAdrenoMetalV2 compiler and runtime (`v31`–`v59`: structured control flow, native 8-bit loads/stores, loop strength reduction, UBO division specialization, large slab pools, read-only texture loop unrolling) | Metal 13,226 | 20,619 | +55.9% |
| Same (OpenCL) | OpenCL 10,212 | 15,427 | +51.1% |
| Display submit path and CoreAnimation pacing | Dropped frames dragging during Maps cold launch | 70% fewer dropped frames | — |

## Test method

### Ground rules

1. On AC power with the battery above 80%, at 90 Hz, using the default `macOS 27 (90 Hz, native GPU)` boot entry.
2. **Wait 5 minutes** after reaching the desktop so background work such as Spotlight indexing finishes. Close every app except Terminal.
3. Run each test **at least 3 times and report the median**. Include the model, RAM, macOS version and the commit you tested.
4. Take both sets of numbers on **the same machine under the same conditions**: `main` first, then your branch.

### Geekbench 7

```bash
/Applications/Geekbench\ 7.app/Contents/Resources/geekbench7 --cpu
```

```bash
/Applications/Geekbench\ 7.app/Contents/Resources/geekbench7 --gpu Metal
```

```bash
/Applications/Geekbench\ 7.app/Contents/Resources/geekbench7 --gpu OpenCL
```

Include the Geekbench Browser result links.

### One-shot suite

From the Linux dev machine, run the full suite over SSH (system info, GPU microbenchmarks, HiDPI modes, Safari window drag, optional Geekbench). The target needs Remote Login enabled and must allow `sudo -n sysctl`:

```bash
X1_LAB_KEY=~/.ssh/id_ed25519 tools/perf-suite/run-full-benchmark.sh results/my-change --target user@yoga.local --with-gb7
```

The `sysinfo.txt`, `microbench-*.txt` and drag JSON files in the output folder are the raw data your PR should attach.

### Smoothness (frame pacing)

- `tools/frame-pacing/`: measures frame intervals in a browser (`frame-pacing.html`) and builds a report (`report.py`).
- `tools/perf-suite/ui_smoothness_6layer.py`: p50 / p95 / p99 for each layer, from input through compositing to display.
- The key numbers are **average FPS, 1% low, and the share of frames over 16 ms**. At 90 Hz each frame has an 11.11 ms budget.

### Correctness

If your change touches the GPU or display, also run `tools/stage4-native-metal/probes/pixel_regression.m`; it must pass 21/21. A PR that raises scores but breaks rendering will not be accepted.
