# Benchmarks and optimization

[简体中文](../zh-CN/benchmarks.md) · [繁體中文](../zh-TW/benchmarks.md) · **English**

This page records current performance, what the major optimizations gained, and the **standard test method**. Every PR must be measured this way and include before/after numbers (see [CONTRIBUTING.en.md](../../CONTRIBUTING.en.md)).

## Best results to date (as of 2026-12-14, macOS 27.3 26C60)

Test machine: Lenovo Yoga Slim 7x 83ED, X1E-78-100, 32 GB LPDDR5X-8448, on AC power, 90 Hz.

### Geekbench 7.1

| Test | macOS (this project) | Windows 11, same machine | Linux, same machine |
| --- | ---: | ---: | ---: |
| CPU single-core | **2,219** | 2,119 | — |
| CPU multi-core | **16,025** | 14,967 | 12,404 |
| GPU Metal | **20,619** | — | — |
| GPU OpenCL | **15,427** | 15,910 | — |

The CPU scores are from 2026-12-12; the GPU scores are from NativeAdrenoMetalV2 `v59` on 2026-12-14 (one run each, 0 validation failures). In the same `v59` session, after hours of load, the CPU scored 2,163 / 15,619; treat that as the hot-machine reference. OpenCL reaches 97.0% of Qualcomm's own Win11 driver on the same machine. Windows has no direct counterpart to the Metal test; against the same GPU's median Geekbench GPU score on Win11 (15,905), Metal is about 1.3×.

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
X1E_LAB_KEY=~/.ssh/id_ed25519 tools/perf-suite/run-full-benchmark.sh results/my-change --target user@yoga.local --with-gb7
```

The `sysinfo.txt`, `microbench-*.txt` and drag JSON files in the output folder are the raw data your PR should attach.

### Smoothness (frame pacing)

- `tools/frame-pacing/`: measures frame intervals in a browser (`frame-pacing.html`) and builds a report (`report.py`).
- `tools/perf-suite/ui_smoothness_6layer.py`: p50 / p95 / p99 for each layer, from input through compositing to display.
- The key numbers are **average FPS, 1% low, and the share of frames over 16 ms**. At 90 Hz each frame has an 11.11 ms budget.

### Correctness

If your change touches the GPU or display, also run `tools/stage4-native-metal/probes/pixel_regression.m`; it must pass 21/21. A PR that raises scores but breaks rendering will not be accepted.
