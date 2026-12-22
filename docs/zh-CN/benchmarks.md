# 跑分与优化

**简体中文** · [繁體中文](../zh-TW/benchmarks.md) · [English](../en/benchmarks.md)

本页记录当前的性能水平、主要优化带来的提升，以及**统一的测试方法**。提交 PR 时必须按这里的方法测量，并附上前后对比（见 [CONTRIBUTING.md](../../CONTRIBUTING.md)）。

## ASUS Vivobook 14 X1407QA（`asus-x1407qa`，默认板型）

> [!NOTE]
> **X1407QA（`X1-26-100` · `Adreno X1-45`，16 GB，macOS 27.3 `26C62`）** 的系统级 Geekbench 7 与帧节拍基线尚未收录；实机硬件验证状态（含 WCN6855 Wi-Fi `2161.3 Mbps` 持续吞吐、WCD9385 DMIC 录音、Adreno X1-45 原生 Metal 合成等 `[实测]`）见 [README](../../README.md) 与 [X1407QA 移植指南](porting-x1407qa.md)。
>
> **除下方 X1407QA NPU 小节外，以下全部 Geekbench 7、NPU、Metal、USB4 与 12 月 16–20 日成绩均为上游 `lenovo-83ed`（Yoga Slim 7x，X1E-78-100 / Adreno X1-85，32 GB，macOS 27.3 `26C60`）参考数据（`[upstream docs]`），并非 X1407QA 实测。**

### X1407QA NPU（`[实测]`，2026-12-22）

| 项目 | 对照 | 实验 | 变化 |
| --- | ---: | ---: | ---: |
| FP16 GEMM 256³（默认 → IRQ + 硬件一致性） | 70.43 GFLOPS | **108.26 GFLOPS** | +53.7% |
| Q4_0 GEMM 4×256×512（默认 → IRQ + 硬件一致性） | 0.46 ms | **0.38 ms** | −17.4% |
| 合成 MPSGraph 热态 p50（仅 GPU → 自动路由至 NPU） | 16.16 ms | **5.23 ms** | 3.09× |

均为 3 次运行的中位数。测试条件、限制与未测项见 [npu.md](npu.md#x1407qa-results)。

### X1407QA 天气与照片（`[实测]`，2026-12-21）

- **天气**：驱动原先拒绝创建 `Depth32Float_Stencil8` 多级贴图（16×16，4 级），应用因此崩溃。加入 `NativeMetal-x1-ds-mips.patch` 后可以打开。
- **深度 / 模板多级贴图读回**：`probes/depth_stencil_mips.mm` 覆盖 16×16、100×40、256×256、257×257、960×600，每级逐像素比对。默认与 `NATIVE_METAL_FORCE_SYSMEM=1` 两种设置下错误像素均为 0，`X1GpuResets` 保持 0。
- **照片**：`X1_PHOTOS_XR=1` 构建可以打开空图库，缩略图未验证，见 [Photos XR 说明](../../tools/stage4-native-metal/photos/README.md)。
- **ASTC**：`NativeMetal-x1-astc.patch` 加入 ASTC LDR 与 sRGB 二维格式（4×4 到 12×12），不含 HDR。在 X1-45 上，`probes/astc_formats.mm` 的 14 种块尺寸全部通过：常量块与 CPU 值一致，217732 个随机块中凡有 LDR 定义的像素都与 Apple M2 一致（其中 102727 块另含 LDR 未定义的像素，不参与比对）。该探针以免安装方式加载驱动运行。安装并重启后，天气收到的地图瓦片格式为 `ktx_8x8_ldr`；打开后约 1 分钟的日志中，ASTC 8×8（`MTLPixelFormat` 212）创建失败和 `copyTexture` 报错均为 0（旧驱动约 21 分钟内分别为 95 和 112 次），`X1GpuResets` 保持 0，用户确认地图显示正常。
- **桌面半浮点贴图**：驱动原先不支持 `&RhA`（无损压缩 RGBA16Float）IOSurface，WindowServer 反复记录 `Failed to allocate MTLTexture from IOSurface`。加入 `NativeMetal-x1-rha.patch` 后，`probes/lossless_surfaces.mm` 的 11 种尺寸全部通过，GPU 读回与 CPU 读取的错误像素均为 0（旧驱动拒绝其中 10 种），`&BGA` 结果不变。安装并重启后约 4 分钟内报错为 0（旧驱动开机头两分钟 382 次），同时 WindowServer 和通知中心确有 `&RhA` 贴图在用，`X1GpuResets` 保持 0，用户确认桌面小组件显示正常（2026-12-22）。性能影响未测。
- **已知限制**：系统 `MXI.framework` 里的 ASTC 计算编码器超出着色器编译器的复杂度上限，无法编译；天气的地图瓦片下发时已压缩，本次日志中没有出现这类编译错误。改动前后的性能对比尚未测量。

## 上游 `lenovo-83ed` 主线参考成绩（`[upstream docs]`，截至 2026-12-20，macOS 27.3 `26C60`）

测试机：联想 Yoga Slim 7x 83ED，X1E-78-100，32 GB LPDDR5X-8448，接交流电源，90 Hz（`[upstream docs]`）。

### Geekbench 7.1（`[upstream docs]`，`lenovo-83ed`）

| 项目 | macOS（上游 `lenovo-83ed`） | Windows 11 同机 | Linux 同机 |
| --- | ---: | ---: | ---: |
| CPU 单核 | **2,219** | 2,119 | — |
| CPU 多核 | **16,025** | 14,967 | 12,404 |
| GPU Metal（纯 GPU，不含 NPU） | **20,999** | — | — |
| GPU Metal（Hexagon NPU 协同，`NM_V2_NPU_OFFLOAD=1`） | **22,418** | — | — |
| GPU OpenCL（纯 GPU） | **15,984** | 15,910 | — |

`[upstream docs]` CPU 成绩实测于 12 月 12 日；纯 GPU 最高成绩为 12 月 14 日不同构建的单次最高值（Metal 20,999 来自 5.52f，OpenCL 15,984 来自 5.52j，比同机 Windows 高约 0.5%）。NPU 协同成绩为 12 月 18 日在 `lenovo-83ed` 开启 `NM_V2_NPU_OFFLOAD=1` 后的 Geekbench 7 Metal 实测（较同日基线 `20,931` 提升 **+7.10%**；开启动态路由为 `20,733 → 22,402`，**+8.05%**）。

[**Hexagon NPU 编译、部署与复测**](npu.md)（含 [X1407QA 适配说明](npu.md#x1407qa)）

`[upstream docs]` `lenovo-83ed` [分支实机复测](npu.md#retest)在同一插件上交替测试三组，纯 GPU → NPU 协同的中位数为 **20,848 → 22,610 (+8.45%)**。

`[upstream docs]` 在[重建内核后的单轮对照](npu.md#kernel-ab)中，`lenovo-83ed` 候选版纯 GPU → NPU 协同为 **20,689 → 22,671 (+9.58%)**。原有自动启动配置曾出现意外重启；改用[延后启动并检查设备状态](npu.md#startup-retest)后连续通过 3 次启动。三轮套件的同缓冲区调度中位耗时（DCVS）为 1.50 → 1.45 ms，底层复位原因未确认。

<a id="dec20"></a>

### 12 月 20 日上游实机进展（`[upstream docs]`，`lenovo-83ed` `26C60`）

- **三口 USB4 / 雷电 4 开源整合（`X1_USB4=1` + `x1-usb4=7`，仅限 `lenovo-83ed`）**：整合 `tools/stage1-kc/native-usb4/` 与只读固件提取脚本 `tools/usb4/extract-uc-fw.sh`（默认构建保持 `X1_USB4=0`）。在 83ED `26C60` 上构建通过 9 组 vtable（`0 problem slots`）、`verify_26c60.py --usb4-u1 --loaded`（`com.x1.driver.Usb4 1.0.0` 已加载，`97 loaded UUIDs match KC`），`SPThunderboltDataType` 完整枚举 `Bus 0 / Bus 1 / Bus 2`（Port 1 `mode=usb4-gen3 spd=20G`，`crc=0`、`fault=0`、`gfsr=0`）；`pixel_regression` **21/21 PASS**，`threadgroup_memory` **PASS**，`AppleDiagnosticDataSysCfg` 24 字节全 `0xff` 与 `X1BlockModesSelfTestPassed = Yes` 均通过。
- **1 轮基准对比（上游 `be5273c` 3 轮中位数 → 合入全部 PR + USB4 1 轮，83ED 90 Hz）**：CPU 单核 `2,176 → 2,223`（**+2.16%**）、多核 `16,399 → 16,382`（-0.10%）、Metal `20,668 → 20,853`（**+0.90%**）、OpenCL `15,679 → 15,713`（**+0.22%**）、`BENCH_BW_VEC4` DCVS `69.12 → 69.20` GB/s（+0.12%）、OPP11 `68.94 → 68.98` GB/s（+0.06%）、Safari 拖窗 avg FPS `90.004 → 89.962`、1% low `84.856 → 83.625`（-1.45%，`>16ms = 0.074%`）。注：开机初期（多 GUI 窗口与壁纸解码并发期间）捕获到 1 次已自愈的 GPU 抢占超时（`X1GpuResets=1`，`X1GpuRecoveryFailures=0`，`X1GpuPoisoned=No`），基准全程 `0` 新增重置（`1 → 1`）。

<a id="dec19"></a>

### 12 月 19 日上游实机进展（`[upstream docs]`，`lenovo-83ed` `26C60`）

- **照片（Photos XR）与 Color LCD 色彩描述文件**：修复 Color LCD 下零平面 554 路径的“所有照片 / 月 / 年”图库网格缩略图空白（先发布线性收据再唤醒、按批次限定实际写者并触发图库切层，搭配 ARM64 NEON 554 写回 ~2.2–2.4 ms）。在 83ED `26C60` 完成 TRACE 版与正式版各 3 次冷启动、30 次图库往返、单张查看、编辑及完整 HDR 开关实测，GPU 重置 `0`。默认仍为 `X1_PHOTOS_XR=0`（实体屏短帧闪烁与 HDR 色准仍建议目视核对）。详见 [Photos XR 说明](../../tools/stage4-native-metal/photos/README.md)。
- **灵动岛与矮菜单栏（`compact_menubar.py`，仅限 `lenovo-83ed` `26C60`）**：原位替换本机 `SystemAppearance.bundle/Contents/Resources/Assets.car` 中的 `Eraserhead_1986` 矢量图，菜单栏由 `45 pt` 降至 `35 pt` 并保留活跃灵动岛（`57×28 pt`、离顶 `4 pt`），不改可执行文件、无需重建信任缓存（见[安装教程 §6.3](install.md#compact-menubar)）。
- **USB4 / 雷电 4（阶段里程碑，源码已于 12 月 20 日合入仓库）**：完成 Port 0/1/2 三口 Host Router 冷启（10,000 次控制读 0 错，系统信息显示 `Qualcomm 0x05C6:0x0938`）、根治 CL0 硬复位、与 M1 Max MacBook Pro 完成双向 XDomain 发现（枚举 `Qualcomm / Yoga Slim 7x` 与 `Internet Protocol`）及 ThunderboltIP 雷电网桥 `en5`（双向 `ping` 10/10 0% 丢包，64 MiB TCP Yoga→Mac 实测 **380.13 MiB/s / 3.189 Gbps**）。PCIe/USB3/DP 隧道及动态并发多口压测仍在推进中。
- **社区修复（`6ba03ad`，`#21/#22/#23/#24`）**：`mockfs` 类型号改为 `24`（`vfs.generic.maxtypenum` `1836016492 → 29`，`lsvfs 0.00s`）、6 处 SMMU GR0 `TLBIALLNSNH` 偏移修正（`0x78 → 0x68`）、ELAN `0x04f3:0x3303` 触控板支持与 `SnapI2CHID` 叶锁保护环形队列加固。已在 83ED `26C60` 实机验收通过（三看门狗与 GPU 重置为 `0`，零新增崩溃）。

<a id="dec18"></a>

### 12 月 18 日上游实机进展（`[upstream docs]`，`lenovo-83ed` `26C60`）

- **Hexagon NPU**：`Live Text` K1B 端到端中位数降至 **630 ms**；`Super Resolution` 整图卸载至 NPU 提速 **2.4x**；`Face Tracking` 启用 VTCM 分块后达 **21.6 ms**；Metal 计算路径在显式开启 `NM_V2_NPU_OFFLOAD=1` 时 Geekbench 7 Metal 达 **22,418**（同时保留纯 GPU 峰值 `20,999` 作为无 NPU 基准）。
- **显示与色彩描述文件**：修正内屏 `SPDisplays` 报告；合入照片/Color XR 扩展格式与像素路径修复（PR #10，`b7acd86`）；修正 `&BGA` BPE 兼容（`4 / 1 / 1024`）及 10-bit 模式校验（Issue #15）。
- **SMC 与开发内核裁剪**：`X1AppleSmc` 补齐 type-0 与 `0xa8` 枚举，客户端拒绝计数（`X1AppleSmcRefusedClients`）由 `1,928` 降至 **`0`**，`PerfPowerServices` 保持 `0.0%` CPU；可选补丁 `0043-x1-dev-no-assertions.patch`（`XNU_ASSERTIONS=0`，参考 `AFK-surf/xnulinux#203`）3 轮中位数对比：`open_close_50k` **-28.0%**、`spawn_true_200` **-22.0%**、`mmap_fault_64k_2k` **-19.2%**、`ioreg_smc_25` **-19.0%**。
- **社区 PR 与稳定性**：合入 `SnapI2CHID` 锁序修复（PR #17，`af212fd`）、Metal 命令提交优化（PR #20，`82c86c3`）、GPU 抢占超时恢复与 fence 故障计数修正（Issue #15）、`FairPlayIOKit` KC 保留（Issue #16）及 `ath12k` clang 自动回退（Issue #15），均已在 `565` 实机验证。

<a id="dec16"></a>

### 12 月 16 日上游实机进展（`[upstream docs]`，`lenovo-83ed`）

以下为 Yoga Slim 7x 83ED 32 GB 的分阶段实测，各项来自不同构建。

- **兼容内核**。5.57 使用 XNU 12377.121.6、Darwin 27.3.0 兼容接口和 26C60 驱动。首次启动后意外复位一次，原因待查。同包再次启动进入桌面，94 项加载记录与 KC 一致，像素回归 21/21。5.59 上实况文本两张样图各 6 次均匹配当时的基准。
- **电池**。5.55d 冷启动后健康状态正常、最大容量可读，`powerd` 重新下发 80% 停充、75% 恢复。启用 PowerLog 并关闭 SMC 轮询后，301 秒内 `PerfPowerServices` 平均占用 0.013% CPU，电量记录已写入。24 小时曲线及连续合盖唤醒待验。
- **摄像头**。实景 10 秒采集 294 帧。CMIO 扩展在 Photo Booth 和 FaceTime 中持续出帧，5.52k 在 Photo Booth 中连续两次拨动开关，关闭时传感器断电、指示灯熄灭并输出黑帧，打开后恢复。通话和画质待验。
- **Hexagon**。`cr_td` 文字检测阶段耗时 53.7 ms。加入 AIR 元数据缓存后，两张样图的实况文本热态中位数为 837 / 818 ms。再将 `cj_v3` 的 W450 和 W1000 路径迁到 NPU 后为 832 / 816 ms，两个结果都与逐字基准有差异，仍有错字。以上是混合执行的端到端耗时。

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
X1_LAB_KEY=~/.ssh/id_ed25519 tools/perf-suite/run-full-benchmark.sh results/my-change --target user@yoga.local --with-gb7
```

输出目录里的 `sysinfo.txt`、`microbench-*.txt` 和拖窗 JSON 就是 PR 需要附的原始数据。

### 流畅度（帧节拍）

- `tools/frame-pacing/`：在浏览器里测量帧间隔（`frame-pacing.html`）并生成报告（`report.py`）。
- `tools/perf-suite/ui_smoothness_6layer.py`：从输入到合成到显示，逐层统计 p50 / p95 / p99。
- 主要看**平均 FPS、1% low、超过 16 ms 的帧占比**。90 Hz 下每帧预算是 11.11 ms。

### 正确性

改动涉及 GPU 或显示时，必须同时跑 `tools/stage4-native-metal/probes/pixel_regression.m`，结果须为 21/21 通过。只提升跑分、但破坏渲染正确性的 PR 不会被接受。
