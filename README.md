<p align="center">
  <img src="docs/assets/elite-circuit.webp" alt="Snapdragon X" width="100%">
</p>

<h1 align="center">Snapdragon Hackintosh X1</h1>

<p align="center">
  <b>在骁龙 X 笔记本上，从 UEFI 直接启动 macOS 27</b><br>
  华硕无畏 14 骁龙版 X1407QA（X1-26-100 · Adreno X1-45，默认）· 联想 Yoga Slim 7x（X1E-78-100 · Adreno X1-85）· macOS 27.3
</p>

<p align="center">
  <b>简体中文</b> · <a href="README.zh-TW.md">繁體中文</a> · <a href="README.en.md">English</a>
</p>

<p align="center">
  <a href="https://github.com/FlintyLemming/snapdragon-hackintosh-x1">仓库主页</a> ·
  <a href="docs/zh-CN/porting-x1407qa.md">X1407QA 移植指南</a> ·
  <a href="docs/zh-CN/install.md">安装教程</a> ·
  <a href="docs/zh-CN/benchmarks.md">跑分与优化</a> ·
  <a href="docs/zh-CN/architecture.md">工作原理</a> ·
  <a href="CONTRIBUTING.md">参与贡献</a>
</p>

---

> [!WARNING]
> 这是实验性软件，按现状提供。安装可能导致设备无法启动或数据丢失，请先备份，只在备用机上尝试。本项目由社区独立开展，开源、非营利，与 Apple、高通、华硕、联想均无隶属关系。项目**不分发**任何 Apple 系统文件和高通、华硕、联想固件。

## 这是什么

[Snapdragon Hackintosh X1](https://github.com/FlintyLemming/snapdragon-hackintosh-x1)（基于上游 [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)）让 macOS 27 **直接跑在骁龙 X 笔记本上**：不用虚拟机，也不借 Linux 宿主。默认构建板型为 `asus-x1407qa`（华硕无畏 14 骁龙版 X1407QA），同时完整保留 `lenovo-83ed`（联想 Yoga Slim 7x）支持。启动链为：

```
原厂 Insyde UEFI → UniXNU 引导菜单 → DarwinBoot → XNU（EL1，Gunyah 在 EL2）+ 原生驱动
```

内核基于 Apple 开源的 XNU 12377.121.6。默认 `legacy` 使用 27.2（26B123）vma2 驱动搭配 27.3（26C62）系统盘。实验配置 `26C60` 使用同版 27.3 驱动，`26C60-control` 用 27.2 驱动做对照（上游 `lenovo-83ed` 进展 `[upstream docs]`：[12 月 20 日](docs/zh-CN/benchmarks.md#dec20)、[12 月 19 日](docs/zh-CN/benchmarks.md#dec19)、[12 月 18 日](docs/zh-CN/benchmarks.md#dec18)、[12 月 16 日](docs/zh-CN/benchmarks.md#dec16)）。

## 硬件支持（ASUS Vivobook 14 X1407QA · `asus-x1407qa`，默认）

以下为 **ASUS Vivobook 14 X1407QA**（`X1-26-100` · `Adreno X1-45`，16 GB，macOS 27.3 `26C62`）的当前状态；`lenovo-83ed`（Yoga Slim 7x）支持完整保留，其历史状态与跑分见[跑分与优化](docs/zh-CN/benchmarks.md)。

| 功能 | 状态 | 说明 |
| --- | :---: | --- |
| Oryon CPU（`X1-26-100`，8 核） | ✅ | `[实测]` SMP 全核运行，调频最高 `2956.8 MHz`，TSENS `31–37°C`，EC 风扇遥测（`2580 RPM`） |
| GPU（`Adreno X1-45`） | ✅ | `[实测]` 原生 Metal 桌面合成，DCVS（`1107 MHz`）；显示为 `Apple M5 Pro GPU (Adreno X1-45)`（为保持 `Mac17,11` 兼容，`product-soc-name` 保留 `Apple M5 Pro`） |
| 内置显示屏（1920×1200） | ✅ | `[实测]` 无刘海/无 OLED 属性，原生 `1920×1200` / `960×600 (HiDPI)`；支持合盖息屏与背光（`x1-lid=1`、`x1-backlight=1`） |
| NVMe SSD / APFS | ✅ | `[实测]` 从内置 SSD 启动，APFS 读写，带 LBA 写保护白名单 |
| 键盘 / 触控板 | ✅ | `[实测]` `hid_irq=2`，按压式触控板（clickpad）可用 |
| USB（xHCI，3 控制器） | ✅ | `[实测]` `X1UsbXhci` 在 `ioreg -p IOUSB` 下工作正常（外观小问题：`SPUSBDataType` 为空） |
| Wi-Fi（WCN6855，GPL 隔离 `ath11k`） | ✅ | `[实测]` WPA3-SAE / WPA2，`cc=CN`，`5180 MHz`，`0.84 s` 连接，持续速率 `2161.3 Mbps`（峰值 `2401.9 Mbps`），`0%` 丢包（平均 `5.111 ms`），`x1-wifi-irq=0` 轮询、`x1-wifi-debug=0`；已修复单线程 `flush_work(&ar->wmi_mgmt_tx_work)`（`2× 5 s` → `85 ms`）、`ath11k/reg.c:815` `ATH11K_11D_RUNNING`（消除 `20 s` 死锁）及 `__ath11k_dbg` 掩码检查 |
| 蓝牙（WCN6855 UART14 / QUP1 SE6） | ✅ | `[实测]` `3 Mbaud`，HCI-IBS 发送唤醒门控（`ret=0 tmo=0`），`le_adv` 接收零丢包，macOS 可正常发现附近设备（注：`HCI_Write_LE_Host_Support` `0x0c6d` 返回 `st=0x11`，目前无害） |
| 扬声器 / 内置麦克风（`ASUS Vivobook 14 Audio`） | ✅ | `[实测]` AudioReach/ADSP（`st=70 err=0 hal=1`），扬声器可发声；内置 DMIC（`gpio6/7`，`mux=1,2`）由 **`WCD9385` `MICB3`（`0x3025=0x50`）** 供电，时钟 **`2.4 MHz`（`DIV_4`，`0x084=0x05`）**，配合 `bobb1`（`3032 mV`）、`gpio191` 复位与 TX SWR `0x06D30000`（修复上游 Linux `7.3.6-47-omarchy` DT 误用 `MIC BIAS1` 导致录音全零 `0/61440` 的问题）。语音备忘录在 `Transport: Built-in` 下可用，前提是将用户自有同版 `27.3` IPSW 中的 `SILManagerAssets.framework` + `SILManagerComponent.framework/secureindicatorassets/` 恢复至 `/System/Volumes/Preboot/Cryptexes/ExclaveOS/`（本仓库不分发 Apple 文件） |
| 电池 | ✅ | `[实测]` `pmset` 正常读取 `100%` / AC 电源状态 |
| 平台守护进程（`x1-absentd`） | 🔧 | `[实测]` `/usr/local/libexec/x1-absentd` 正常接管 `dasd`、`ospredictiond`、`mobileactivationd`；`endpointsecurityd` 因早期启动 `pid 20` 在 `amfid` 之前触发 AMFI panic 已移出 `k27-deny-exec`，当前为无害的 30 s 重试 |
| 前置摄像头（OV02C10） | 🔧 | `[实测]` Photo Booth `154` 帧 @ `30.06 fps`（`lp-sip0=2051` 维护启动项）；切回默认 `lp-sip0=2050` 后，CMIO 扩展仍为 `[activated enabled]` 并枚举 `X1 FaceTime HD Camera`，该模式下 `x1-camsnap` 可稳定取流（约 30 fps），用户确认 Photo Booth 画面正常。需用 `X1_CAMERA_LINUX` 构建内核集合，从 `macos-x1407qa-camera` 启动，见[安装指南](docs/zh-CN/install.md) |
| NPU（Hexagon v73 / FastRPC） | 🔧 | `[实测]` 手动启动后 `x1-npud` 在线（HMX，8 MiB VTCM，约 `1400 MHz`）；FP16 256³ GEMM 中位数 `70.43 → 108.26 GFLOPS`（开启 IRQ + 硬件一致性）。Metal 协同默认关闭，1024³ GEMM 会挂起 DSP，见 [npu.md](docs/zh-CN/npu.md#x1407qa) |
| 睡眠 / 外接 USB-C DP / VPU / 硬件 ALS / GPU Slumber | ⏳ | `[实测]` 待启用与验证（`x1_sleep_enable=0`、`dp0 unprobed`、`typec en=0`、`vpu idle`、`sns_probe=0`、`gpu_slumber=0`） |

✅ 已在实机验证 · 🔧 调试中 · ⏳ 待验证。详细信息与移植记录见 **[X1407QA 移植指南](docs/zh-CN/porting-x1407qa.md)**。

## 历史跑分（`[upstream docs]`，仅限上游 `lenovo-83ed` Yoga Slim 7x 32 GB，非 X1407QA）

> [!NOTE]
> 以下为上游 **`lenovo-83ed`（Yoga Slim 7x，X1E-78-100 / Adreno X1-85，32 GB）** 的参考 Geekbench 7 与帧率数据（`[upstream docs]`），**并非 X1407QA 成绩**。X1407QA 的系统级 Geekbench 7 跑分尚未收录。

| 项目 | macOS 27.3（`lenovo-83ed`） | Windows 11（同机） | 对比 |
| --- | ---: | ---: | ---: |
| CPU 单核 | **2,219** | 2,119 | +4.7% |
| CPU 多核 | **16,025** | 14,967 | +7.1% |
| GPU Metal（纯 GPU，不含 NPU） | **20,999** | — | 约为同机 Win11 GPU 得分的 1.3 倍 |
| GPU Metal（Hexagon NPU 协同，`NM_V2_NPU_OFFLOAD=1`） | **22,418** | — | 较基线 `20,931` +7.10%（分支复测中位数 **22,610**，见 [npu.md](docs/zh-CN/npu.md)） |
| GPU OpenCL（纯 GPU） | **15,984** | 15,910 | 100.5% |

`lenovo-83ed` 历史流畅度：Safari 起始页拖动毛玻璃窗口平均 **90.02 FPS**（1% low 87.58 FPS，0% 帧超过 16 ms）；同时启动地图和照片时拖窗平均 **86.35 FPS**；GPU 显存带宽 **97 GB/s**，CPU 内存带宽 **115 GB/s**（与 Win11 持平）。测试方法与逐版本优化见[跑分与优化](docs/zh-CN/benchmarks.md)。

## 快速开始

完整步骤见 **[安装教程](docs/zh-CN/install.md)** 与 **[X1407QA 移植指南](docs/zh-CN/porting-x1407qa.md)**。大致流程如下：

1. 在目标机上保留 Windows，安装一个 aarch64 Linux，用来构建和部署。
2. 备份 ESP 和分区表：`sudo tools/backup-boot.sh`。
3. 腾出约 100 GB 空间，新建 APFS 分区和 iSC 分区。
4. 用 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 从你自己下载的 macOS 27.3 IPSW 生成内核缓存和系统盘，再写入新分区。
5. 为本机生成**独立的**序列号和磁盘配置：`tools/gen-identity.py`、`sudo tools/detect-disk-layout.py --write`。
6. 构建引导器和内核：`tools/build-unixnu-efi.sh`、`tools/stage1-kc/build-kc-x1.sh`（默认 `X1_BOARD=asus-x1407qa`；Yoga Slim 7x 请传 `X1_BOARD=lenovo-83ed`）。
7. 部署到 ESP，并设置一次性启动项：`sudo tools/deploy-esp.sh`，然后重启。

> [!IMPORTANT]
> 每台机器必须用 `tools/gen-identity.py` 生成自己的序列号、MLB 和 MAC。不要复制别人的 `config/machine.env`，也不要把自己的提交到仓库（`.gitignore` 已经排除了这个文件）。

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| [patches/xnu-x1/](patches/xnu-x1/) | xnu-12377 内核补丁（SMP、控制台、PSCI、内存布局、macOS 27 适配、睡眠等） |
| [patches/efi/](patches/efi/) | DarwinBoot 补丁（8 GiB 内存窗口、EBS 诊断） |
| [patches/drivers/](patches/drivers/) | 上游驱动补丁（16 CPU、RTC 时钟、Ath12kWifi 完整改动） |
| [tools/stage1-kc/](tools/stage1-kc/) | **原生 kext 源码**与 Kernel Collection 构建脚本 |
| [tools/stage1-kernel/](tools/stage1-kernel/) | XNU 内核构建、Apple 设备树（ADT）生成 |
| [tools/stage4-native-metal/](tools/stage4-native-metal/) | Adreno X1-45 / X1-85 原生 Metal 插件（`v59` + `compat` + `x145` + `ds-mips` + `astc` + `rha`、并行编译池、包缓存、可选 NPU 协同与 Photos XR）的完整补丁与构建脚本 |
| [tools/cdsp-npu/](tools/cdsp-npu/)、[tools/usb4/](tools/usb4/) | Hexagon NPU 用户态栈（[npu.md](docs/zh-CN/npu.md)）与 `lenovo-83ed` 可选 USB4 固件提取工具 |
| [tools/stage5-wifi/](tools/stage5-wifi/)、[tools/stage5-bt/](tools/stage5-bt/) | Wi-Fi / 蓝牙用户态组件 |
| [tools/perf-suite/](tools/perf-suite/)、[tools/frame-pacing/](tools/frame-pacing/) | 跑分与流畅度测试套件（提交 PR 时必须用） |
| [config/](config/) | 引导菜单模板、本机配置模板 |
| [docs/](docs/) | 三语文档 |

## 参与贡献

欢迎提交 PR。**每个 PR 都必须附上跑分和优化前后的对比数据**，否则不会被合并。详见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 致谢

本项目基于上游 [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)（[上游官网](https://apple.sqlsec.com/)），并站在这些社区项目的肩膀上（按字母排序）：[UniXNU](https://github.com/UniXNU)（引导、DarwinBoot、驱动框架）、[Snapintosh](https://github.com/Snapintosh)（X2 Elite、SnapI2CHID）、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)（k27 内核与 KC 工具链）、[xnulinux](https://github.com/AFK-surf/xnulinux)、[lenzhang/UniXNU-xiaomipad8pro](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[yzddmr6](https://github.com/yzddmr6)、[CyberK1911](https://github.com/CyberK1911)、[mccding](https://github.com/mccding)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa)，以及 Apple 开源的 [XNU](https://github.com/apple-oss-distributions/xnu)。完整列表见 [tools/fetch-refs.sh](tools/fetch-refs.sh)。

## 许可证

本项目原创代码以 [MIT 许可证](LICENSE) 发布，第三方代码说明见 [NOTICE](NOTICE)。各源文件以文件头标注的许可证为准。改写自第三方的代码保留原作者版权头（MIT / BSD / APSL）。GPL 组件（如 Ath12k Wi-Fi）作为独立组件构建，保持原许可证。本仓库不包含任何 Apple、高通、华硕或联想的二进制文件。
