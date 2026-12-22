# 工作原理

**简体中文** · [繁體中文](../zh-TW/architecture.md) · [English](../en/architecture.md)

## 启动链

```
按下电源
  └─ 原厂 Insyde UEFI（Gunyah 虚拟机监控器占据 EL2）
       └─ UniXNU.efi           引导菜单，读取 EFI/UniXNU/unixnu.toml
            └─ DarwinBoot.efi  相当于 iBoot：加载 KC、ADT、信任缓存和固件 addon，ExitBootServices
                 └─ XNU（EL1） xnu-12377 + patches/xnu-x1，12 核三簇 SMP
                      └─ 原生 kext + macOS 27.2 / 27.3 自带 kext → launchd → WindowServer → 桌面
```

- **不替换 Gunyah**：XNU 和 Windows、Linux 一样运行在 EL1。看门狗、DSP 启动、部分 SMMU 由 Gunyah 或 TrustZone 处理，驱动通过 SCM / PAS 调用使用这些服务。
- **DarwinBoot 内存窗口**（[问题 #4](https://github.com/sqlsec/Snapdragon-Hackintosh/issues/4)）：ADT 请求 8 GiB。连续空闲区至少有 8.5 GiB 时，优先在高端按内核偏移对齐，顶部留 256 MiB 给 DXE。分配失败回退到原低地址。0035 仅接管窗口下方的合格页。83ED 32 GB 历史实测接管 5,701,120 页，拒绝 0 页，`hw.memsize_usable` 为 31,941,722,112 字节。
- **ADT**：由 `tools/stage1-kernel/build_x1_adt.py` 生成，包含 CPU 拓扑、GIC、PSCI、机型身份（Mac17,11），以及从 `config/machine.env` 读取的序列号和卷 UUID。
- 默认 `legacy` 使用 27.2（26B123）vma2 驱动搭配 27.3 系统盘。实验配置 `26C60` 使用同版 27.3 驱动，`26C60-control` 用 27.2 驱动做对照。

## 内核补丁（`patches/xnu-x1/`）

基线是 macOS-DroidVM 的 k27 树（xnu-12377，提交 `2681bf7`），按 `series` 顺序打补丁。主要内容：

| 范围 | 补丁 |
| --- | --- |
| CPU 启动与 SMP | 0001（16 CPU、Aff2 三簇）、0008、0031（缓存几何）、0032（SSBS） |
| 控制台与诊断 | 0003、0004、0011–0014、0018、0019（NVMe 日志环） |
| 内存 | 0005、0027（16K 用户 VA 对齐）、0035（DRAM 外区域、48 位页表） |
| macOS 27 兼容 | 0015、0016、0017、0022、0030、0036、0039、0040 (ANE)、0041 (26C60)、0042 (VOLFS)、0043 (no-assert)、0044 (mockfs=24) |
| 电源 | 0002、0020（复位跟踪）、0028、0029（启动挂起看门狗）、0038（S2Idle） |
| 性能 | 0024（UI 关键线程组）、0025（热路径缓存与 idle）、0033、0037 |

## 原生驱动（`tools/stage1-kc/`）

全部是净室编写：Linux、Windows 驱动和 ACPI 表只当作规格参考，不复制代码。

| 目录 | 驱动 | 功能 |
| --- | --- | --- |
| `native-nvme/` | X1NVMeBlock | NVMe 块设备、GPT 写入白名单、内核日志环、APFS 在线扩容 |
| `native-display/` | X1GopDisplay | DPU 扫描输出、90 Hz、HiDPI、PCC 色彩、10 bit、背光、环境光、电池、CPU 调频、内存调频、Type-C DP |
| `native-gpu/` | X1Adreno* | Adreno X1-45 / X1-85：GMU、CP 环、页表（含 TLB 同步回收）、抢占、DCVS、slumber、UBWC 扫描输出、可选跨队列依赖跟踪（`x1-gpu-raw=1`，默认关闭） |
| `native-input/` | X1I2CHID | GENI I²C + HID：键盘、精确式触控板、Goodix 触摸屏（基于 Snapintosh SnapI2CHID，MIT） |
| `native-usb/` | X1UsbXhci | DWC3 xHCI、一级 Hub 唤醒恢复 |
| `native-usb4/` | X1Usb4 | 三口 USB4 / 雷电 4 Host Router、40 Gb/s CL0、双向 XDomain、非阻塞雷电面板与 ThunderboltIP 网桥（可选 `X1_USB4=1` + `x1-usb4=7`，仅限 `lenovo-83ed`） |
| `native-wifi/` | X1Wifi | WCN6855 / WCN7850 Wi-Fi（独立构建的 GPL `ath11k` / `ath12k` 组件）、Apple80211 接口、AWDL（隔空投送） |
| `native-bt/` | X1Bluetooth | GENI UART + QCA 蓝牙、`/dev/cu.BLTH`、H4 |
| `native-audio/` | X1Audio | ADSP AudioReach、SoundWire，以及配套的 CoreAudio HAL 插件 |
| `native-video/` | X1Vpu33 | Iris VPU 3.3 硬件编解码 + VideoToolbox 守护进程 |
| `native-camera/` | X1Camera | OV02C10 / CAMSS → `tools/stage5-camera/` (ISP, CMIO) |
| `native-cdsp/` | X1CdspNpu | Hexagon v73 / FastRPC → `tools/cdsp-npu/` (HMX、`x1-npud`、`x1-aned`、可选 Metal NPU 协同 `NM_V2_NPU_OFFLOAD=1`；见 [npu.md](npu.md)) |
| `native-aes/` | X1SoftwareAES、X1EAN | 软件 AES（ECB/CTR/CBC）与平台替身（含 `X1EAN` 只读 SysCfg 服务 `AppleDiagnosticDataAccessReadOnly`） |

GPU 用户态是 Metal 插件 `NativeAdrenoMetalV2.bundle`，基于 UniXNU/NativeMetal（MIT）和 Mesa 编译器，补丁见 `tools/stage4-native-metal/`（含 `v59` + `compat` + `x145` + `ds-mips` + `astc` + `rha` 补丁栈、4 槽并行 AIR-to-IR3 编译池、沙盒安全 `x1-nmv2-v1` 着色器包缓存与只读 PCM 预热、可选 `NM_V2_NPU_OFFLOAD=1` NPU 协同，以及面向 `lenovo-83ed` / `26C60` 与 `asus-x1407qa` / `26C62` 的可选 `X1_PHOTOS_XR=1` 照片 / Color LCD XR 兼容模块 `tools/stage4-native-metal/photos/`）。

三口 USB4 / 雷电 4 驱动源码（`tools/stage1-kc/native-usb4/`）与固件只读提取脚本（`tools/usb4/extract-uc-fw.sh`）已合入仓库，**仅支持 `X1_BOARD=lenovo-83ed`**（在 `asus-x1407qa` 上启用任何 `X1_USB4*` 开关会被 `build-kc-x1.sh` 拒绝，默认构建保持关闭 `X1_USB4=0`）。在 `lenovo-83ed` + `26C60` 下显式设置 `X1_USB4=1` 并搭配 `x1-usb4=7` 可启用三口 Host Router 冷启、40 Gb/s CL0、双向 XDomain、非阻塞雷电面板及 ThunderboltIP 网桥；PCIe/USB3/DP 隧道及动态并发多口压测仍在推进中 `[upstream docs]`。

## 安全设计

- NVMe 驱动只接受落在 `[X1_NVME_SAFE_FIRST, X1_NVME_SAFE_LAST]` 区间内、并且位于 Apple APFS 或 iSC 分区之内的写入。区间外的写入一律拒绝，找不到符合条件的分区时整块盘保持只读。
- 实验启动只用 `BootNext`，原有的 BootOrder 和回退启动项保持不变。
- 每台机器的身份信息由 `tools/gen-identity.py` 随机生成，仓库里不保存任何真实序列号。
