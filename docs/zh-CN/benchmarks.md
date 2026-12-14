# 跑分与优化

**简体中文** · [繁體中文](../zh-TW/benchmarks.md) · [English](../en/benchmarks.md)

本页记录当前的性能水平、主要优化带来的提升，以及**统一的测试方法**。提交 PR 时必须按这里的方法测量，并附上前后对比（见 [CONTRIBUTING.md](../../CONTRIBUTING.md)）。

## 历史最高成绩（截至 2026-12-14，macOS 27.3 26C60）

测试机：联想 Yoga Slim 7x 83ED，X1E-78-100，32 GB LPDDR5X-8448，接交流电源，90 Hz。

### Geekbench 7.1

| 项目 | macOS（本项目） | Windows 11 同机 | Linux 同机 |
| --- | ---: | ---: | ---: |
| CPU 单核 | **2,219** | 2,119 | — |
| CPU 多核 | **16,025** | 14,967 | 12,404 |
| GPU Metal | **20,619** | — | — |
| GPU OpenCL | **15,427** | 15,910 | — |

CPU 两项取自 2026-12-12，GPU 两项取自 2026-12-14 的 NativeAdrenoMetalV2 `v59`（各跑 1 轮，0 项校验失败）。同轮 `v59` 长时压测后热态下 CPU 为 2,163 / 15,619，可作为热态参考。OpenCL 已达同机 Win11 高通官方驱动的 97.0%。Metal 没有能直接对应的 Windows 项目，按同一 GPU 在 Win11 上的 Geekbench GPU 中位数 15,905 换算，约为其 1.3 倍。

### 微基准与流畅度

| 指标 | 结果 | 参照 |
| --- | ---: | --- |
| GPU 显存带宽（`BENCH_BW_VEC4`） | **97.05 GB/s** | 同机 Linux Mesa 74.69 GB/s |
| CPU 内存带宽 | **115.2 GB/s** | 与 Win11 持平 |
| GPU SGEMM 1024 | **~97 GFLOPS** | — |
| Safari 毛玻璃窗口拖动（90 Hz） | **平均 90.02 FPS**，1% low 87.58 FPS，>16 ms 帧 0% | 满帧 90 FPS |
| 同时冷启动地图和照片时拖窗 | **平均 86.35 FPS** | — |
| 像素回归 `pixel_regression` | **21/21 通过** | 以 Apple M1 Max 的渲染结果为基准 |

## 主要优化历程

| 优化 | 前 | 后 | 提升 |
| --- | ---: | ---: | ---: |
| CPU 按簇调频 + TSENS 温控 + 内存延迟调优（多核） | 13,242 | 16,025 | +21% |
| CPU 单核 | 2,042 | 2,219 | +8.7% |
| 原生 Adreno Metal（替换 CPU 软件渲染）+ GMU 带宽投票 + GPU LLCC + SMMU ACTLR | Metal 4,641 | 13,226 | +185% |
| 修正 GMU LPDDR5x-8448 带宽投票 | GPU 带宽 49.72 GB/s | 81.31 GB/s | +63.5% |
| CPUCP SCMI MEMLAT 解锁内存带宽墙 | CPU 带宽 48.4 GB/s | 115.2 GB/s | +138% |
| 同上（GPU 侧收益） | GPU 带宽 81.31 GB/s | 97.05 GB/s | +19% |
| NativeAdrenoMetalV2 编译器与运行时（`v31`–`v59`：结构化控制流、原生 8 位访存、循环强度削减、UBO 除法特化、大块内存池、只读纹理循环展开） | Metal 13,226 | 20,619 | +55.9% |
| 同上（OpenCL） | OpenCL 10,212 | 15,427 | +51.1% |
| 显示提交路径与 CoreAnimation 节拍优化 | 冷启地图时拖窗掉帧 | 掉帧减少 70% | — |

## 测试方法

### 基本要求

1. 接交流电源，电量 > 80%，刷新率 90 Hz，使用默认的 `macOS 27 (90 Hz, native GPU)` 启动项。
2. 开机进入桌面后**等待 5 分钟**，让 Spotlight 索引等后台任务先跑完。只保留终端，关闭其他 App。
3. 每个项目**至少跑 3 次，取中位数**。注明机型、内存、macOS 版本，以及本次改动的提交号。
4. 前后两组数据必须在**同一台机器、同一套条件**下测得：先测改动前（`main`），再测改动后（你的分支）。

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

附上 Geekbench Browser 的结果链接。

### 一键测试套件

在 Linux 开发机上通过 SSH 跑完整套件（系统信息、GPU 微基准、HiDPI 模式、Safari 拖窗、可选 Geekbench）。目标机需要开启“远程登录”，并允许 `sudo -n sysctl`：

```bash
X1E_LAB_KEY=~/.ssh/id_ed25519 tools/perf-suite/run-full-benchmark.sh results/my-change --target user@yoga.local --with-gb7
```

输出目录里的 `sysinfo.txt`、`microbench-*.txt` 和拖窗 JSON 就是 PR 需要附的原始数据。

### 流畅度（帧节拍）

- `tools/frame-pacing/`：在浏览器里测量帧间隔（`frame-pacing.html`）并生成报告（`report.py`）。
- `tools/perf-suite/ui_smoothness_6layer.py`：从输入到合成到显示，逐层统计 p50 / p95 / p99。
- 主要看**平均 FPS、1% low、超过 16 ms 的帧占比**。90 Hz 下每帧预算是 11.11 ms。

### 正确性

改动涉及 GPU 或显示时，必须同时跑 `tools/stage4-native-metal/probes/pixel_regression.m`，结果须为 21/21 通过。只提升跑分、但破坏渲染正确性的 PR 不会被接受。
