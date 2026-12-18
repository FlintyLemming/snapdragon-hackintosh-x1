# 华硕 Vivobook 14（X1407QA）移植指南

**简体中文** · [繁體中文](../zh-TW/porting-x1407qa.md) · [English](../en/porting-x1407qa.md)

本指南记录 Snapdragon Hackintosh 向**华硕 Vivobook 14（X1407QA）**的实验性移植方案；该机搭载高通骁龙 X（`qcom,x126100` / `qcom,x1p42100`，代号 Purwa）SoC `[实测]`。与联想 Yoga Slim 7x（83ED）共用的工具链、IPSW 与 macOS 系统盘制作流程，请参阅 [install.md](install.md) 和 [architecture.md](architecture.md)。

本文按证据来源标注每项结论：**`[实测]`**（来自目标机实机 Linux DT/sysfs 观测或宿主机测试）、**`[上游文档]`**（核对自上游 Linux、Mesa、UniXNU 或 DarwinBoot 仓库与文档）、**`[推断]`**（基于硬件规格与源码分析推导出，尚待实机验证）。

> [!WARNING]
> - **实验性 Purwa 移植——实机启动 macOS 尚未验证。** 阶段 1–4 的多机型代码适配已完成并通过宿主机测试 `[实测]`，**但目标 BIOS `Insyde X1407QA.314` 上必做的阶段 0 门槛 2（PAC 检查）仍未执行** `[实测]`。在门槛 2 通过之前，请勿尝试启动 macOS。
> - **绝对不要写入高通固件分区（`nvme0n1p1–p11`）**，也**不要修改 `BootOrder`**。所有测试启动项仅使用一次性的 `BootNext`，保留 Windows Boot Manager（`nvme0n1p12`）与 Linux 回退启动项。
> - **进行任何磁盘或 ESP 写入前，必须先完整备份 ESP 与主/备 GPT**（见第 3.2 节），并将备份复制到另一台设备。
> - **净室与固件声明**：本仓库**不分发**任何 Apple 系统文件，也**不分发**任何华硕或高通固件二进制。Linux/Windows 驱动和 ACPI/设备树表仅作为硬件规格参考；所需固件必须从目标机本机的 Linux 或 Windows 安装中读取。保留原 MIT/BSD/APSL 版权头，GPL 组件保持独立构建。

## 目录

1. [状态与范围](#1-状态与范围)
2. [实测硬件规格](#2-实测硬件规格)
3. [阶段 0 启动前检查（必做）](#3-阶段-0-启动前检查必做)
4. [阶段 1 安全启动（仅外置 ESP）](#4-阶段-1-安全启动仅外置-esp)
5. [阶段 2-4 驱动适配与启动](#5-阶段-2-4-驱动适配与启动)
6. [阶段 5 路线图与上游可行性](#6-阶段-5-路线图与上游可行性)

---

## 1. 状态与范围

| 阶段 | 范围 | 当前状态 |
| --- | --- | --- |
| **阶段 0** | 硬件/设备树盘点、门槛 2 PAC 检查、原始 `efi=debug` 内存表、ESP/GPT 二进制备份 | 硬件盘点已完成 `[实测]`；移除 `arm64.nopauth` 的门槛 2 PAC 检查、原始 `efi=debug` 内存表及 `nvme0n1p12`/GPT 二进制备份**待执行** `[实测]` |
| **阶段 1** | 外置 ESP 引导 UEFI → UniXNU → DarwinBoot → XNU 控制台、8 核 SMP、动态 GOP WC、只读 NVMe 探测 | 多机型 ADT、XNU 补丁（`0003`/`0004`/`0021`/`0035`）、`build-kc-x1e.sh`、`macos-x1407qa-stage1` 及驱动 MMIO 保护已实现并通过宿主机测试 `[实测]`；实机启动待门槛 2 通过 `[推断]` |
| **阶段 2–4** | 安全桌面（`macos-x1407qa-safe`）、Purwa 4× DWC3 USB xHCI、华硕 I2C-HID 键盘 + PixArt PTP 触控板、双簇 11 档 CPUFreq、3 控制器 TSENS、3S 电池、单 LM DPU、WCN6855 蓝牙 | 驱动适配与 ASan/UBSan 宿主机单元测试已实现并通过 `[实测]`；实机验证待门槛 2 与阶段 1 完成 `[推断]` |
| **阶段 5** | Adreno X1-45 Metal GPU、WCN6855 `ath11k` Wi-Fi、PMIC SPMI PWM 背光、WCD9385 + 双扬声器音频 | 路线图与上游可行性已完成分析（`[上游文档]` / `[推断]`）；尚未进入实现 |

---

## 2. 实测硬件规格

以下 X1407QA 硬件参数全部采自目标机实机 aarch64 Linux 环境（`Insyde X1407QA.314`，UEFI 2.90，安全启动已关闭，EL2 运行 Gunyah），并与基准机型联想 Yoga Slim 7x（83ED）对照 `[实测]`。

| 子系统 | 华硕 Vivobook 14 X1407QA（`asus-x1407qa`） | 联想 Yoga Slim 7x 83ED（`lenovo-83ed`） | 移植影响 |
| --- | --- | --- | --- |
| **SoC / DT compatible** | 骁龙 X X1-26-100 / Purwa（`qcom,x126100`、`qcom,x1p42100`，`soc_id=635`，rev 1.0）`[实测]` | 骁龙 X Elite X1E-78-100 / Hamoa（`qcom,x1e80100`）`[实测]` | 独立板型配置 `X1E_BOARD=asus-x1407qa` `[实测]` |
| **CPU 拓扑** | 8 核 Oryon，**2×4 双簇**（`Aff2=0..1`：MPIDR `0x0..0x300` `MIDR 0x512f0011`，`0x10000..0x10300` `MIDR 0x511f0011`），`710.4–2956.8 MHz`（11 个 SCMI OPP），PSCI v1.1 `smc`，19.2 MHz 计时器 `[实测]` | 12 核 Oryon，3×4 三簇（`Aff2=0..2`），13 个 SCMI OPP `[实测]` | `cpus=8`，ADT 标记 4P+4E 以满足 `sched_amp`，双域 11 档 CPUFreq `[实测]` |
| **核心平台** | GICv3 `GICD 0x17000000`（64 KiB）/ `GICR 0x17080000`（3 MiB，步长 `0x40000`），TLMM `0x0F100000`（汇总中断 INTID `240`），APPS SMMUv2 `0x15000000`，GPU SMMUv2 `0x03DA0000`，SCMI shmem `0x18B4E000`，ADSP `0x87E00000`（58 MiB），SMEM `0xFFE00000`（2 MiB）`[实测]` | 基址与 GICv3 布局一致 `[实测]` | 直接复用 `[实测]` |
| **内存 / 高位 DRAM** | **16 GB** LPDDR5X；高位连续 System RAM `0x880000000..0xbffffffff`（**14.0 GiB**，含 `gic-lpi-tables@8a0000000` 1 MiB 与 `0xbf8000000` 处 Linux CMA 128 MiB）`[实测]`；原始 `efi=debug` 内存表待采集 `[实测]` | 32 GB LPDDR5X（`0x880000000..0x1000000000`，30 GiB 高位 DRAM）`[实测]` | ADT `dram-size=0x380000000`（最大窗口 14 GiB）；补丁 `0035` 增加 16 GiB 取整 `[实测]` |
| **内置 NVMe** | PCIe Segment 6（`pcie@1bf8000`，RP/DBI `0x70000000`，端点 CFG `0x70100000`，BAR0 `0x70300000`，`dma-coherent`），**SK hynix PC711 512 GB**（`1c5c:174a`），`nsid=1`，**512 B** 扇区 `[实测]` | PCIe Segment 6（`0x70000000`/`0x70100000`），WD SN740，512 B 扇区 `[实测]` | 与 `X1ENVMeBlock` 直接匹配；新增 `-DX1E_NVME_READONLY=1` 用于阶段 1 零写入探测 `[实测]` |
| **内置 GPT 布局** | `nvme0n1p1–p11` 高通固件（**严禁触碰**）、`p12` Windows ESP（260 MiB）、`p13` MSR、`p14` Windows C 盘（BitLocker）、`p15` 恢复分区、`p16` `MYASUS`；未分配空间约 0 `[实测]` | Windows + Linux + APFS + iSC 分区 `[实测]` | 阶段 1 完全从外置 Linux ESP 启动；阶段 2–3 桌面需在 Windows 内压缩 `p14` 腾出空间 `[推断]` |
| **USB xHCI（DWC3）** | **仅 4 个控制器**：`0x0A200000`（SID `0x14E0`）、`0x0A400000`（`dwc3-mp`，SID `0x1400`）、`0x0A600000`（Type-C 0，SID `0x1420`）、`0x0A800000`（Type-C 1，SID `0x1460`）——**不存在 `0x0A000000`** `[实测]` | 3 个控制器：`0x0A000000`（`0x14A0`）、`0x0A600000`（`0x1420`）、`0x0A800000`（`0x1460`）`[实测]` | 必须移除 `0x0A000000`（避免总线异常/SError `[推断]`），数组容量改为动态 `kNumControllers=4` `[实测]` |
| **显示与背光** | MDSS `0x0AE00000` / DPU `0x0AE01000`（rev `0x90020000`），eDP `0x0AEA0000`（`port@5` / `INTF_5`），**BOE `0x0929`** `1920×1200@60 Hz`（另有 40 Hz），`300×190 mm`，sRGB LCD（单 LM `[推断]`），行距 `7680 B`（`XRGB8888`，`iomem` 保留区 `0xE4800000–0xE69BFFFF` `[实测]`，GOP 物理地址 `[推断]`）；**PMIC0 SPMI PWM 背光**（`spmi@c42d000/pmic@0/pwm`，使能 `pmic@3/gpio@8800` pin 4，`max=4095`）`[实测]` | `2944×1840@60/90 Hz` P3 OLED（双 LM）+ eDP AUX DPCD 背光 `[实测]` | 动态 GOP WC（`0003`/`0021`）、单 LM DPU 自动检测、`300×190 mm` sRGB 默认参数；SPMI PWM 后端就绪前保持 `x1e-backlight=0` `[实测]` / `[推断]` |
| **键盘（I2C-HID）** | GENI **I2C5**（`0x00B94000`），地址 `0x3A`，描述符 `0x01`，**华硕 `0B05:4543`**，TLMM **GPIO 67**（`0x0F143000`），RID `0x36`（按键+LED）/ `0x37`（多媒体）/ `0x5A`（华硕 `0xFF31` Fn）`[实测]` | GENI I2C1（`0x00B80000`），地址 `0x3A`，ITE `048D:8987`，GPIO 67，RID `0x32`/`0x33` `[实测]` | ADT 节点 + `hid-keyboard.c` 动态 RID 检测 + `snap_i2c_fnkeys=1` `[实测]` |
| **触控板 / 触摸屏** | GENI **I2C1**（`0x00B80000`），地址 `0x15`，描述符 `0x01`，**PixArt `093A:3020`** 5 指 Windows PTP（RID `0x03` 模式 / `0x05` 选择上报 / `0x54` 42 B 输入，`3911×2382`，`124.2×75.6 mm`），TLMM **GPIO 3**（`0x0F103000`）；**无触摸屏** `[实测]` | I2C1 Synaptics `0x2C` + I2C9 Goodix `27C6:0123` 触摸屏 `[实测]` | 添加 ADT 节点后由动态 `hid-ptp` 解析器直接支持；保持 `x1e-touch-native=0` `[实测]` |
| **合盖开关** | TLMM **GPIO 92**（低有效）`[实测]` | TLMM GPIO 92 `[实测]` | 阶段 1 与安全项通过 `x1e-lid=0` 隔离 `[实测]` |
| **GPU** | **Adreno X1-45**（`chip_id 0x43030c00`，`a7xx_gen2`，`gmu_chipid 0x070f0000`，1.5 MiB GMEM，3 个 CCU，UBWC 4.0 HBB=16）`[实测]` / `[上游文档]`，MMIO `0x03D00000`，GMU `0x03D6A000`，12 档 OPP `280–1400 MHz`，固件 `gen71500_{sqe.fw,gmu.bin}` + `qcdxkmsucpurwa.mbn` `[实测]` | Adreno X1-85（`0x43050c01`，`a7xx_gen2`，`gen70500`，3 MiB GMEM，6 个 CCU）`[实测]` | 阶段 1–4 保持 CPU Metal（`x1e-gpu-probe=0 x1e-native-metal=0`）；阶段 5 GPU 路线见第 6.1 节 `[实测]` / `[推断]` |
| **Wi-Fi** | 高通 **WCN6855 hw2.1 / QCNFA765**（`17cb:1103`），PCIe4 `0004:01:00.0`（BAR0 `0x7C400000`，32 路 MSI，`WLAN_EN` GPIO 117），Linux 驱动为 **`ath11k_pci`**（非 `ath12k`）`[实测]` | WCN7850（`ath12k`）`[实测]` | 默认 `WIFI_ADDON=0`、`x1e-wifi=0`；阶段 1–4 使用 USB-C 有线网卡；`ath11k` 归入阶段 5（第 6.2 节）`[实测]` / `[上游文档]` |
| **蓝牙** | `qcom,wcn6855-bt`，GENI UART14（`0x00A98000`，`geniqup@ac0000`，SPI `806` / INTID `838`），最高 **3 Mbps**，`BT_EN` GPIO `116`，`WLAN_EN` GPIO `117`，固件 `qca/wcnhpbtfw21.tlv` + `qca/wcnhpnv21g.b10c` `[实测]` | `qcom,wcn7850-bt`，同 UART14 / GPIO 116–117，`3.2 Mbps`，`hmtbtfw20.tlv` `[实测]` | 驱动已适配（`3.0 Mbaud` 与 WCN6855 固件名）`[实测]`；蓝牙固件包封装完成前保持 `x1e-bt=0` `[推断]` |
| **温控（TSENS）** | **仅 3 个控制器**：`0x0C271000`、`0x0C272000`、`0x0C273000`（不存在 `0x0C274000`）`[实测]` | 4 个控制器（`0x0C271000–0x0C274000`）`[实测]` | 参数化为 `kNumControllers=3`，永不映射 `0x0C274000` `[实测]` |
| **音频** | `qcom,x1e80100-sndcard`，SoundWire RX `0x06AD0000` / TX `0x06D30000`（**WCD9385**，复位 GPIO `191`），WSA `0x06B10000`（**2× 扬声器功放**），DP 音频 `[实测]` | 4× WSA884x 扬声器 `[实测]` | 阶段 1–4 保持 `x1e-audio=0`；阶段 5 音频路线见第 6.4 节 `[推断]` |
| **电池** | 经 `pmic-glink` → ADSP 的 `qcom-battmgr`（`X321-42`，满电 `12.54 V`，设计容量 `50.01 Wh` → **3S 锂电池**，标称约 11.55 V `[推断]`，支持充电上限 `[实测]`） | 2S 锂电池（标称约 7.72 V）`[实测]` | `X1EBattery.h` 在 `designMv == 0` 时回退到 `11550 mV` `[实测]` |

> [!NOTE]
> 目标机 Linux 本地已自带签名后的 Purwa/华硕固件，位于 `/usr/lib/firmware/qcom/x126100/ASUSTeK/vivobook-16/`、`/usr/lib/firmware/qcom/gen71500_*`、`/usr/lib/firmware/ath11k/WCN6855/hw2.1/` 与 `/usr/lib/firmware/qca/` `[实测]`。部分发行版以 `.xz` 压缩存放 `.mbn`/`.elf` 文件，复制到 macOS `/private/var/firmware/` 前需先在本地解压 `[实测]`。

---

## 3. 阶段 0 启动前检查（必做）

在为 X1407QA 构建或部署任何 macOS 产物之前，必须在目标机 Linux 下完成以下**两项**必做检查。

### 3.1 门槛 2：Gunyah EL2 下的硬件 PAC 验证（硬性放行门槛）

macOS 27（`arm64e` XNU、保留的 Apple kext 与 `dyld_shared_cache_arm64e`）强依赖硬件指针认证（`FEAT_PAuth`），且要求 Gunyah EL2 保持 `HCR_EL2.APK=1`、`HCR_EL2.API=1`，使 EL1 写入 `APIA/APIB/APDA/APDB/APGA` 密钥寄存器以及执行 `PACIA`/`AUTIA` 不会陷入异常 `[上游文档]`。

骁龙 Linux 发行版默认在内核命令行附带 `arm64.nopauth` `[上游文档]`。X1407QA 基准启动的 `/proc/cmdline` 仍带有 `arm64.nopauth`，导致 `ID_AA64ISAR1_EL1` 的 `PACA`/`PACG` 被强制清零（`paca=0/8`、`pacg=0/8`）`[实测]`。内核日志中的 `forced to 0` 说明 Purwa 芯片本身具备 PAC 能力 `[推断]`，但 BIOS `Insyde X1407QA.314` 下的 Gunyah 是否允许 EL1 使用 PAC 仍**未实测** `[实测]`。

1. 重启进入 Linux 引导菜单（systemd-boot、Limine 或 GRUB），仅对**这一次启动**临时编辑内核命令行（不要改动默认配置）：
   - **删除** `arm64.nopauth`。
   - **添加** `efi=debug`（在内核日志中输出原始 UEFI `EfiConventionalMemory` 描述符和 GOP 信息，用于确认是否存在 ≥ 8.5 GiB 的连续高位内存段以及精确的 GOP 物理地址 `[推断]`）。
2. 启动 Linux。只要能正常进入用户态，就证明 Gunyah 没有拦截 Linux 在 EL1 写入 PAC 密钥寄存器 `[上游文档]`。
3. 运行 [tools/stage0-pac-check.sh](../../tools/stage0-pac-check.sh)（只读、无需 root），并保存 `efi=debug` 内存表：

```bash
bash tools/stage0-pac-check.sh
journalctl -k -b --no-pager | grep -iE 'efi:|ConventionalMemory|framebuffer|simpledrm' > <backup-dir>/efi-memmap-debug.txt
```

- **通过标准**：`/proc/cpuinfo` 在 **8 / 8 个 CPU** 上均显示 `paca`，`AT_HWCAP` 显示 `PACA=1`，`pacia1716` 输出 `SIGNED: PAC active at EL0`，`autia1716` 输出 `restored` `[实测]`。同时检查 `efi-memmap-debug.txt` 中 `0x880000000..0xbffffffff` 内是否存在 ≥ 8.5 GiB 的单个连续 `EfiConventionalMemory` 区间（DarwinBoot 高端放置 8 GiB 窗口的必要条件 `[上游文档]`）；若最大连续区间不足 8.5 GiB，请在第 4 节构建时设置 `X1E_WINDOW_GIB=4` `[推断]`。
- **失败处置**：若移除 `arm64.nopauth` 后 Linux 卡死或 panic，或 PAC 依然不可用/触发异常，长按电源键重启回到未改动的 Linux 启动项（仍保留 `arm64.nopauth`）。此时原生 EL1 `arm64e` macOS 27 在原厂 Gunyah 下**受阻** `[推断]`。

### 3.2 ESP、GPT 与设备树二进制备份

`tools/backup-boot.sh` 默认只备份挂载 `/boot` 的那块磁盘 `[实测]`。若 Linux 安装在**外置 USB SSD** 而 Windows 留在内置 `/dev/nvme0n1`，必须**同时备份**外置 Linux ESP 和内置 Windows ESP（`nvme0n1p12`）、内置盘主/备 GPT 及 `/sys/firmware/fdt`：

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

请将整个 `<backup-dir>` 复制到另一台设备或离线存储。切勿提交或分享包含本机 UUID 的 `efibootmgr-v.txt`、`config/machine.env` 或原始分区镜像。

---

## 4. 阶段 1 安全启动（仅外置 ESP）

阶段 1 验证 `Insyde UEFI → UniXNU.efi → DarwinBoot.efi → XNU (EL1) → 8 核 SMP → 1920×1200 GOP 控制台 → SK hynix PC711 只读 NVMe 探测`，全程**仅部署在外置 Linux ESP**，对内置 Windows NVMe（`nvme0n1`）**零写入**，对 `BootOrder` **零修改** `[实测]` / `[推断]`。

### 4.1 生成本机标识并构建阶段 1 KC

1. 按 [install.md](install.md) 第 4.1 节与第 6 节准备好共用工具链、DroidVM k27 内核树、`tools/fetch-refs.sh`、`tools/build-unixnu-efi.sh`、`tools/stage1-kernel/prepare-tree.sh`、`tools/stage5-wifi/prepare-ath12k.sh`（链接 `X1EWifi` 仍需该目录，但 `x1e-wifi=0` 时保持静默且 `asus-x1407qa` 自动默认 `WIFI_ADDON=0` `[实测]`）以及 `tools/build-trustcache.py`。
2. 在 `config/machine.env` 生成唯一的本机标识（切勿提交该文件）。由于 `X1E_NVME_READONLY=1` 会跳过对 APFS UUID 和磁盘写入边界的要求 `[实测]`，阶段 1 **无需**给 `nvme0n1` 分区，也无需运行 `detect-disk-layout.py`：

```bash
cp config/machine.env.example config/machine.env
tools/gen-identity.py
```

3. 使用 [tools/stage1-kc/build-kc-x1e.sh](../../tools/stage1-kc/build-kc-x1e.sh) 构建阶段 1 只读 Kernel Collection 与 ADT：

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa X1E_NVME_READONLY=1 X1E_NO_I2C_HID=1 tools/stage1-kc/build-kc-x1e.sh
```

*（如果阶段 0 `efi=debug` 显示高位 DRAM 没有 ≥ 8.5 GiB 的连续区间，请在命令前加上 `X1E_WINDOW_GIB=4` `[推断]`。）*

各环境变量的作用 `[实测]`：
- `X1E_BOARD=asus-x1407qa`：选用 Purwa ADT（`dram-size=0x380000000`、8 核 2×4 拓扑 4P+4E、`asus,vivobook-14-x1407qa` / `qcom,x1p42100`），向原生 kext 传递 `-DX1E_BOARD_ASUS_X1407QA=1`，默认 `WIFI_ADDON=0`，并生成 0 字节 GPU 固件桩（绝不嵌入 83ED 固件）。
- `X1E_NVME_READONLY=1`：以 `-DX1E_NVME_READONLY=1` 编译 `X1ENVMeBlock`（强制 `is_write_allowed() == false`、`write_enabled_ = false`、`klog_ready_ = false`），并向 [build_x1e_adt.py](../../tools/stage1-kernel/build_x1e_adt.py) 传入 `--stage1-readonly` 以省略 APFS root/boot UUID。
- `X1E_NO_I2C_HID=1`：向 `build_x1e_adt.py` 传入 `--no-i2c-hid`，不生成任何 I2C-HID 节点，使 `SnapI2CHID` 不做任何 I2C 探测。

### 4.2 部署到外置 Linux ESP 并设置一次性 `BootNext`

先确认 `/boot` 是**外置 Linux ESP**（而非 `nvme0n1p12`），再使用 [tools/deploy-esp.sh](../../tools/deploy-esp.sh) 部署：

```bash
findmnt -o SOURCE,TARGET,FSTYPE /boot
sudo tools/deploy-esp.sh --esp /boot
```

`deploy-esp.sh` 会先备份已有的 `/boot/EFI/UniXNU/`，复制 `UniXNU.efi`、`DarwinBoot.efi`、`kc-x1e.macho*` 与 [config/unixnu.toml](../../config/unixnu.toml) 并逐个校验 SHA-256，用 `efibootmgr --create-only` 创建 `UniXNU (macOS)` 启动项（**不修改 `BootOrder`**），最后设置一次性的 `BootNext` `[实测]`。

重启后在 UniXNU 菜单中选择 **`macos-x1407qa-stage1`**（`macOS 27 - X1407QA Stage 1 (console, 8c SMP, RO NVMe)`）`[实测]`：
- 启动参数启用 `cpus=8 sheng-smp=1 -v vc-text=1 droidvm-display-hz=60` 及自动安全重启网（`x1e-reset-after=120 x1e-boot-wdog=180 x1e-panic-wait=25`）`[实测]`。
- 显式关闭全部 83ED 及阶段 2+ 驱动（`x1e-gpu-probe=0`、`x1e-usb-host=0`、`x1e-usb-smmu=0`、`x1e-wifi=0`、`x1e-bt=0`、`x1e-audio=0`、`x1e-dpu-*=0`、`x1e-backlight=0`、`x1e-batt=0`、`x1e-cpufreq=0`、`x1e-memlat=0`、`x1e-lid=0`、`x1e-hid-irq=0`、`x1e-native-metal=0` 等），确保不会探测不存在的 `0x0A000000`（USB）、`0x0C274000`（TSENS）或 I2C-HID `[实测]`。
- 预期现象：DarwinBoot 横幅 → 绿色进度条 → `1920×1200` GOP 帧缓冲上的 XNU 详细控制台输出（由补丁 `0003`/`0021` 动态映射 write-combine）→ 8 核 SMP 拉起 → 只读识别 SK hynix PC711 NVMe → 等待根卷（无 APFS 分区时的正常表现），并在 120 秒后自动重启 `[推断]`。

### 4.3 回退与恢复路径

- **卡死或黑屏**：等待 120 秒触发 `x1e-reset-after=120`，或长按电源键关机。由于 `BootNext` 为一次性且 `BootOrder` 未修改，下次开机将直接回到原本的 Linux 或 Windows 启动项 `[实测]`。
- **清理阶段 1 测试文件**：在 Linux 中删除 `/boot/EFI/UniXNU/`，并用 `sudo efibootmgr -b <num> -B` 仅删除 `UniXNU (macOS)` 启动项。不要触碰 `nvme0n1p1–p12`。
- **完整恢复 ESP / GPT**：按 `<backup-dir>` 中的 `RESTORE.md` 操作，并在写回任何镜像前执行 `sha256sum -c SHA256SUMS` 校验 `[实测]`。

---

## 5. 阶段 2-4 驱动适配与启动

当阶段 1 确认 8 核 SMP 正常且只读识别 SK hynix PC711 后，即可推进至安全桌面启动（`macos-x1407qa-safe`）以及阶段 2–4 的增量驱动验证。

### 5.1 存储前置条件与安全桌面构建

由于内置 `nvme0n1` 未分配空间约 0 `[实测]`，且上游 UniXNU / Snapdragon-Hackintosh 移植均由内置存储承载 APFS 根分区以及 iSC 分区末尾的 512 KiB 持久化早期日志环 `[上游文档]`：

1. 进入 Windows，如开启 BitLocker 先暂停保护，在“磁盘管理”中压缩 `nvme0n1p14`（C 盘）腾出至少 100 GB 未分配空间（**严禁触碰 `nvme0n1p1–p11` 和 `p12`**）。
2. 回到 Linux，按 [install.md](install.md) 第 3 节至第 4.2 节新建相邻的 APFS（`<apfs-part>`）与 501 MiB iSC（`<isc-part>`）分区，在 Apple Silicon Mac 上制作带 `XnuCpuMetal.bundle` 的 macOS 27.3 系统盘并写入这两个分区。*（使用 macOS 27.3 `26C62` 或 sRGB 屏幕时，建议用 `build_x1e_adt.py --display-gamut sRGB` 重新生成 ADT `[上游文档]`。）*
3. 在 `config/machine.env` 填入 NVMe 写白名单与 APFS 卷 UUID（`X1ENVMeBlock` 会拒绝落在 `[X1E_NVME_SAFE_FIRST, X1E_NVME_SAFE_LAST]` 或 Apple APFS/iSC 分区之外的一切写入 `[实测]`）：

```bash
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
# 再将 mac.conf 中的 X1E_ROOT_UUID 与 X1E_BOOT_UUID 填入 config/machine.env
```

4. 去掉 `X1E_NVME_READONLY=1` 与 `X1E_NO_I2C_HID=1` 重新构建，部署到外置 Linux ESP，并在 UniXNU 菜单选择 **`macos-x1407qa-safe`**（`macOS 27 - X1407QA Safe (CPU graphics, 60 Hz, USB + Input)`）：

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa tools/stage1-kc/build-kc-x1e.sh
sudo tools/deploy-esp.sh --esp /boot
```

### 5.2 已适配的阶段 2–4 子系统

| 子系统 | `asus-x1407qa` 适配实现 | 启动参数与上机要点 |
| --- | --- | --- |
| **Purwa USB xHCI**（`native-usb/X1EUsbXhci.cpp`） | 映射 Purwa 实测的 4 个 DWC3 控制器（`0x0A200000`/SID `0x14E0`、`0x0A400000`/`0x1400`、`0x0A600000`/`0x1420`、`0x0A800000`/`0x1460`），移除不存在的 `0x0A000000`，并将数组长度动态化为 `kNumControllers=4`；36 位 APPS SMMU 恒等映射覆盖全部 16 GB RAM `[实测]`。 | `macos-x1407qa-safe` 默认启用（`x1e-usb-host=1 x1e-usb-smmu=1`）`[实测]`。USB-C 有线网卡可直接使用 `kc-keep-x1e.txt` 中已保留的 Apple 原生 CDC/ECM/NCM/ASIX/Realtek8153 kext `[实测]`。上机后需核对 `dwc3-mp @ 0x0A400000` 在 UEFI 移交后的上电状态（`validHost` 会安全跳过未上电控制器）`[推断]`。 |
| **华硕 I2C-HID 键盘 + PixArt PTP**（`native-input/`） | ADT 生成 `i2c-hid-kbd`（`0x00B94000`、`0x3A`、GPIO 67、`0B05:4543`）与 `i2c-hid-tpd`（`0x00B80000`、`0x15`、GPIO 3、`093A:3020`），无触摸屏 `[实测]`。`hid-keyboard.c` 动态识别 RID `0x36`（按键+LED）、`0x37`（多媒体）与 `0x5A`（华硕 `0xFF31` Fn），已用实测 196 字节描述符通过 ASan/UBSan 宿主机测试 `[实测]`。PixArt `093A:3020` 为标准 5 指 Windows PTP，由 `hid-ptp` 动态解析 `[实测]`。 | `macos-x1407qa-safe` 默认启用（`x1e-hid-irq=2 snap_i2c_fnkeys=1 x1e-touch-native=0`）`[实测]`。TLMM 汇总中断（`0x0F100000`，INTID `240`）与 83ED 一致 `[实测]`。待实机验证 `[推断]`。 |
| **双簇 11 档 CPUFreq**（`native-display/X1ECpuFreq.h`） | 参数化为 `kNumDomains=2`、`kNumCpus=8` 及 11 档实测 Purwa SCMI OPP（`710.4`–`2956.8 MHz`，`kBalancedKhz=2188800`，`kSoftThrottleLvl=7`）；仅查询域 `0..1`，避开 Purwa 固件多余的第 3 个虚拟 SCMI 域 `[实测]` / `[推断]`。 | `macos-x1407qa-safe` 默认启用（`x1e-cpufreq=3`）`[实测]`。在补齐 Purwa 双簇 DDR/LLCC 监控表前保持 `x1e-memlat=0` `[推断]`。 |
| **3 控制器 TSENS**（`native-display/X1ETsens.h`） | 仅启用 Purwa 存在的 3 个控制器（`0x0C271000–0x0C273000`），绝不映射 `0x0C274000`（已由 `test_board_purwa.cpp` 通过 ASan 验证）`[实测]`。 | 启用温控降频前，需实机核对 Purwa `tsens0..2` 的温区通道映射 `[推断]`。 |
| **3S 电池与 ADSP 路径**（`X1EBattery.h`、`X1EAdspPas.h`） | `designMv` 落在 `3000–24000 mV` 时优先采用，否则回退到 X1407QA 3S 电池标称值 `11550 mV` `[实测]` / `[推断]`。默认 ADSP 固件目录为 `/private/var/firmware/qcom/x126100/ASUSTeK/vivobook-16` `[实测]`。 | `macos-x1407qa-safe` 已启用 `x1e-batt=1` `[实测]`。测试 `x1e-adsp-pas` 前需先复制并解压本机 Purwa ADSP 固件，并核对 `q6-adsp-dtb` 物理地址及 `*.jsn` `qmi_instance_id` `[推断]`。 |
| **单 LM DPU 与 1920×1200@60 LCD**（`X1EGopDisplay.cpp`、`X1EDpuPcc.h`） | eDP 位于 `port@5`（`INTF_5`），与 83ED 的 VSYNC/underrun 中断位一致 `[实测]`。`initDpuVsync()` 根据 `VIG_1` 自动检测单/双 LM；单 LM 模式仅操作 `VIG_0`/`LM_0`/`DMA_0`/`DSPP_0`（flush 掩码 `0x1`），配合 `300×190 mm` 60 Hz sRGB 默认参数，已由 `test_board_purwa.cpp` 测试通过 `[实测]`。 | 安全项保持 GOP CPU 拷贝（`x1e-dpu-vsync=0 x1e-dpu-flip=0`）`[实测]`。进入桌面后可测试原生 DPU 翻转（`x1e-dpu-vsync=1 x1e-dpu-flip=2`）`[推断]`。 |
| **WCN6855 蓝牙**（`native-bt/`） | 与 83ED 相同的 UART14（`0x00A98000`，INTID `838`）及 GPIO（`BT_EN=116`、`WLAN_EN=117`）`[实测]`；驱动已适配 `qcom,wcn6855-bt`、`3000000` 波特率（码值 `0x0E`）与固件 `wcnhpbtfw21.tlv` / `wcnhpnv21g.b%02x`（回退 `wcnhpnv21g.b10c`），已通过宿主机模拟测试 `[实测]`。 | 因 `WIFI_ADDON=0` 不生成 `.gpuaddon`，`macos-x1407qa-safe` 暂保持 `x1e-bt=0` `[实测]`。启用 `x1e-bt=3/4` 前需先封装 WCN6855 蓝牙固件包，并验证 Purwa GCC 时钟投票与 `3P3` GPIO `[推断]`。 |

---

## 6. 阶段 5 路线图与上游可行性

以下四个硬件子系统与 Yoga Slim 7x（83ED）差异较大，独立规划为阶段 5 专项工作。

### 6.1 Adreno X1-45 GPU（`0x43030c00` / `gen71500`）—— 内核 + NativeMetal

可行性**高**（属于清晰的参数化适配，无需重写）`[上游文档]` / `[推断]`：

- **与 X1-85 共享架构**：Adreno X1-45（`0x43030c00`）与 Adreno X1-85（`0x43050c01`）同属 **`ADRENO_7XX_GEN2`（`a7xx_gen2`）**，UBWC 4.0 HBB=16、分块几何（`96×32`，最大 `2016×2032`）以及 Linux `a6xx_gmu.c` / `a7xx_gpu_funcs` 路径（`preempt_record_size = 4192 KiB`，BCM `SH0/MC0/ACV`）完全一致，且 **Mesa `85fda3b` 已原生定义 `Adreno X1-45`（`0xffff43030c00`）** `[上游文档]`。
- **内核驱动改动（`tools/stage1-kc/native-gpu/`）**：
  - 设置 `chip_id = 0x43030c00`、`gmu_chipid = 0x070f0000`、`gmu_cgc_mode = 0x00020222`，并关闭 IFPC `[上游文档]`。
  - 加载本机 Purwa 固件（`gen71500_sqe.fw`、`gen71500_gmu.bin` 与 OEM `qcdxkmsucpurwa.mbn`——目标机 Linux 本地均已存在 `[实测]`）。
  - 补齐 Purwa speedbin（`{0,0},{294,1},{263,2},{233,3},{141,4}`）、12 档实测 Purwa GPU OPP（`280–1400 MHz`）及 X1-45 `magic_regs`（`RB_DBG_ECO_CNTL=0x1`、`TPL1_DBG_ECO_CNTL1=0x00040724`、`SP_CHICKEN_BITS_2=0x00430800`、`RB_CCU_DBG_ECO_CNTL=0x02080000`、`enable_tp_ubwc_flag_hint=true`）`[实测]` / `[上游文档]`。
  - 在 `X1EAdrenoService.cpp`（`gmem_bytes`）和 `X1EAdrenoCp.cpp`（`kRegUcheGmemMax`）中**将 GMEM 减半至 1.5 MiB（`0x180000` 字节）**（X1-85 为 3 MiB）`[上游文档]`。
- **`NativeMetal` 改动（`tools/stage4-native-metal/`）**：
  - 在白名单中加入 `0x43030c00`，沿用原生 `a7xx_gen2` 延迟槽（无需 A750 nop 规避；3 SP / 折合 6 Apple 核心）`[上游文档]` / `[推断]`。
  - **参数化 1.5 MiB GMEM（`0x180000`）与 `num_ccu = 3` 的 CCU 缓存偏移**（当前硬编码为 X1-85/A740 的 3 MiB GMEM / 6 CCU，若不调整将导致 GMEM 越界）`[上游文档]` / `[推断]`。

### 6.2 WCN6855 Wi-Fi（`ath11k_pci`）与 USB 有线网卡

- **上游现状**：`UniXNU/*`、`Snapintosh/*` 以及本仓库目前均**无** `ath11k` / WCN6855 驱动；`UniXNU/Ath12kWifi` 封装的是面向 WCN7850 的 Linux `ath12k` `[上游文档]`。
- **阶段 1–4 推荐联网方案**：使用 **USB-C 有线网卡**（`kc-keep-x1e.txt` 已包含 Apple 原生 CDC/ECM/NCM/ASIX/Realtek8153 USB 网卡 kext `[实测]`）。
- **阶段 5 原生 Wi-Fi 路线**：复用 `Ath12kWifi` 上层 `mac80211`/`cfg80211`/`wpa_supplicant`/Apple80211 适配层（GPL 组件保持独立构建），将底层驱动替换为 Linux `ath11k` + `ath11k_pci`，并对接 PCIe4（`0004:01:00.0`，BAR0 `0x7C400000`，32 路 MSI）、TLMM GPIO `117`（`WLAN_EN`）以及本机 OEM 板级数据文件（`bdwlan_wcn685x_2p1_nfa765a_AS_SA_X14QA.elf`）`[实测]` / `[推断]`。

### 6.3 PMIC SPMI PWM 背光

- BOE `0x0929` LCD 背光通过 **PMIC0 SPMI LPG PWM** 控制（`spmi@c42d000/pmic@0/pwm`，周期 `416667 ns`，使能 GPIO `pmic@3/gpio@8800` pin 4，`max_brightness=4095`），而非 eDP AUX DPCD `[实测]`。
- 阶段 1–4 保持 `x1e-backlight=0`（屏幕维持 UEFI 启动时的默认亮度 `[推断]`）。阶段 5 需要基于 SPMI v7 仲裁器（`0x0C400000`，补丁 `0038` 已使用该寄存器模型）实现净室 SPMI LPG PWM 后端 `[推断]`。

### 6.4 WCD9385 + 双扬声器功放音频

- 音频硬件为 `qcom,x1e80100-sndcard`，包含接至 **WCD9385** 编解码器（复位 TLMM GPIO `191`）的 SoundWire RX（`0x06AD0000`）/ TX（`0x06D30000`），以及驱动 **2× 扬声器功放**的 WSA（`0x06B10000`，83ED 为 4× WSA884x），另含 DP0–DP2 音频 `[实测]`。
- 阶段 5 需改造 `tools/stage1-kc/native-audio/` 以枚举 WCD9385 SoundWire 编解码器与双扬声器 WSA 拓扑，并读取本机的 AudioReach 拓扑文件（`X1E80100-ASUS-Vivobook-16-tplg.bin`）`[实测]` / `[推断]`。
