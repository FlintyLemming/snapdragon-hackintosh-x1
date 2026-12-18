# 華碩 Vivobook 14（X1407QA）移植指南

[简体中文](../zh-CN/porting-x1407qa.md) · **繁體中文** · [English](../en/porting-x1407qa.md)

本指南記錄 Snapdragon Hackintosh 向**華碩 Vivobook 14（X1407QA）**的實驗性移植方案；該機搭載 Qualcomm Snapdragon X（`qcom,x126100` / `qcom,x1p42100`，代號 Purwa）SoC `[實測]`。與 Lenovo Yoga Slim 7x（83ED）共用的工具鏈、IPSW 與 macOS 系統碟製作流程，請參閱 [install.md](install.md) 與 [architecture.md](architecture.md)。

本文依證據來源標註每項結論：**`[實測]`**（來自目標機實機 Linux DT/sysfs 觀測或宿主機測試）、**`[上游文件]`**（核對自上游 Linux、Mesa、UniXNU 或 DarwinBoot 儲存庫與文件）、**`[推斷]`**（依據硬體規格與原始碼分析推導而出，尚待實機驗證）。

> [!WARNING]
> - **實驗性 Purwa 移植——實機開機進入 macOS 尚未驗證。** 階段 1–4 的多機型程式碼適配已完成並通過宿主機測試 `[實測]`，**但目標 BIOS `Insyde X1407QA.314` 上必做的階段 0 關卡 2（PAC 檢查）仍未執行** `[實測]`。在關卡 2 通過之前，請勿嘗試開機進入 macOS。
> - **絕對不要寫入 Qualcomm 韌體分割區（`nvme0n1p1–p11`）**，也**不要修改 `BootOrder`**。所有測試開機項目僅使用一次性的 `BootNext`，保留 Windows Boot Manager（`nvme0n1p12`）與 Linux 回退開機項目。
> - **進行任何磁碟或 ESP 寫入前，必須先完整備份 ESP 與主／備 GPT**（見第 3.2 節），並將備份複製到另一台裝置。
> - **淨室與韌體聲明**：本儲存庫**不散布**任何 Apple 系統檔案，也**不散布**任何華碩或 Qualcomm 韌體二進位檔。Linux/Windows 驅動程式與 ACPI/裝置樹表格僅作為硬體規格參考；所需韌體必須從目標機本機的 Linux 或 Windows 安裝中讀取。保留原始 MIT/BSD/APSL 版權標頭，GPL 元件維持獨立建置。

## 目錄

1. [狀態與範圍](#1-狀態與範圍)
2. [實測硬體規格](#2-實測硬體規格)
3. [階段 0 開機前檢查（必做）](#3-階段-0-開機前檢查必做)
4. [階段 1 安全開機（僅外接 ESP）](#4-階段-1-安全開機僅外接-esp)
5. [階段 2-4 驅動適配與開機](#5-階段-2-4-驅動適配與開機)
6. [階段 5 路線圖與上游可行性](#6-階段-5-路線圖與上游可行性)

---

## 1. 狀態與範圍

| 階段 | 範圍 | 目前狀態 |
| --- | --- | --- |
| **階段 0** | 硬體/裝置樹盤點、關卡 2 PAC 檢查、原始 `efi=debug` 記憶體表、ESP/GPT 二進位備份 | 硬體盤點已完成 `[實測]`；移除 `arm64.nopauth` 的關卡 2 PAC 檢查、原始 `efi=debug` 記憶體表及 `nvme0n1p12`/GPT 二進位備份**待執行** `[實測]` |
| **階段 1** | 外接 ESP 引導 UEFI → UniXNU → DarwinBoot → XNU 主控台、8 核 SMP、動態 GOP WC、唯讀 NVMe 探測 | 多機型 ADT、XNU 修補（`0003`/`0004`/`0021`/`0035`）、`build-kc-x1e.sh`、`macos-x1407qa-stage1` 與驅動 MMIO 保護已實作並通過宿主機測試 `[實測]`；實機開機待關卡 2 通過 `[推斷]` |
| **階段 2–4** | 安全桌面（`macos-x1407qa-safe`）、Purwa 4× DWC3 USB xHCI、華碩 I2C-HID 鍵盤 + PixArt PTP 觸控板、雙叢集 11 檔 CPUFreq、3 控制器 TSENS、3S 電池、單 LM DPU、WCN6855 藍牙 | 驅動程式適配與 ASan/UBSan 宿主機單元測試已實作並通過 `[實測]`；實機驗證待關卡 2 與階段 1 完成 `[推斷]` |
| **階段 5** | Adreno X1-45 Metal GPU、WCN6855 `ath11k` Wi-Fi、PMIC SPMI PWM 背光、WCD9385 + 雙揚聲器音訊 | 路線圖與上游可行性已完成分析（`[上游文件]` / `[推斷]`）；尚未進入實作 |

---

## 2. 實測硬體規格

以下 X1407QA 硬體參數全部量測自目標機實機 aarch64 Linux 環境（`Insyde X1407QA.314`，UEFI 2.90，安全開機已關閉，EL2 執行 Gunyah），並與基準機型 Lenovo Yoga Slim 7x（83ED）對照 `[實測]`。

| 子系統 | 華碩 Vivobook 14 X1407QA（`asus-x1407qa`） | Lenovo Yoga Slim 7x 83ED（`lenovo-83ed`） | 移植影響 |
| --- | --- | --- | --- |
| **SoC / DT compatible** | Snapdragon X X1-26-100 / Purwa（`qcom,x126100`、`qcom,x1p42100`，`soc_id=635`，rev 1.0）`[實測]` | Snapdragon X Elite X1E-78-100 / Hamoa（`qcom,x1e80100`）`[實測]` | 獨立板型設定 `X1E_BOARD=asus-x1407qa` `[實測]` |
| **CPU 拓撲** | 8 核 Oryon，**2×4 雙叢集**（`Aff2=0..1`：MPIDR `0x0..0x300` `MIDR 0x512f0011`，`0x10000..0x10300` `MIDR 0x511f0011`），`710.4–2956.8 MHz`（11 個 SCMI OPP），PSCI v1.1 `smc`，19.2 MHz 計時器 `[實測]` | 12 核 Oryon，3×4 三叢集（`Aff2=0..2`），13 個 SCMI OPP `[實測]` | `cpus=8`，ADT 標記 4P+4E 以滿足 `sched_amp`，雙域 11 檔 CPUFreq `[實測]` |
| **核心平台** | GICv3 `GICD 0x17000000`（64 KiB）/ `GICR 0x17080000`（3 MiB，步長 `0x40000`），TLMM `0x0F100000`（彙整中斷 INTID `240`），APPS SMMUv2 `0x15000000`，GPU SMMUv2 `0x03DA0000`，SCMI shmem `0x18B4E000`，ADSP `0x87E00000`（58 MiB），SMEM `0xFFE00000`（2 MiB）`[實測]` | 基底位址與 GICv3 配置一致 `[實測]` | 直接沿用 `[實測]` |
| **記憶體 / 高位 DRAM** | **16 GB** LPDDR5X；高位連續 System RAM `0x880000000..0xbffffffff`（**14.0 GiB**，含 `gic-lpi-tables@8a0000000` 1 MiB 與 `0xbf8000000` 處 Linux CMA 128 MiB）`[實測]`；原始 `efi=debug` 記憶體表待擷取 `[實測]` | 32 GB LPDDR5X（`0x880000000..0x1000000000`，30 GiB 高位 DRAM）`[實測]` | ADT `dram-size=0x380000000`（最大視窗 14 GiB）；修補 `0035` 增加 16 GiB 取整 `[實測]` |
| **內建 NVMe** | PCIe Segment 6（`pcie@1bf8000`，RP/DBI `0x70000000`，端點 CFG `0x70100000`，BAR0 `0x70300000`，`dma-coherent`），**SK hynix PC711 512 GB**（`1c5c:174a`），`nsid=1`，**512 B** 磁區 `[實測]` | PCIe Segment 6（`0x70000000`/`0x70100000`），WD SN740，512 B 磁區 `[實測]` | 與 `X1ENVMeBlock` 直接相符；新增 `-DX1E_NVME_READONLY=1` 供階段 1 零寫入探測 `[實測]` |
| **內建 GPT 配置** | `nvme0n1p1–p11` Qualcomm 韌體（**嚴禁觸碰**）、`p12` Windows ESP（260 MiB）、`p13` MSR、`p14` Windows C 槽（BitLocker）、`p15` 復原分割區、`p16` `MYASUS`；未配置空間約 0 `[實測]` | Windows + Linux + APFS + iSC 分割區 `[實測]` | 階段 1 完全從外接 Linux ESP 開機；階段 2–3 桌面需在 Windows 內壓縮 `p14` 騰出空間 `[推斷]` |
| **USB xHCI（DWC3）** | **僅 4 個控制器**：`0x0A200000`（SID `0x14E0`）、`0x0A400000`（`dwc3-mp`，SID `0x1400`）、`0x0A600000`（Type-C 0，SID `0x1420`）、`0x0A800000`（Type-C 1，SID `0x1460`）——**不存在 `0x0A000000`** `[實測]` | 3 個控制器：`0x0A000000`（`0x14A0`）、`0x0A600000`（`0x1420`）、`0x0A800000`（`0x1460`）`[實測]` | 必須移除 `0x0A000000`（避免匯流排異常/SError `[推斷]`），陣列長度改為動態 `kNumControllers=4` `[實測]` |
| **顯示與背光** | MDSS `0x0AE00000` / DPU `0x0AE01000`（rev `0x90020000`），eDP `0x0AEA0000`（`port@5` / `INTF_5`），**BOE `0x0929`** `1920×1200@60 Hz`（另有 40 Hz），`300×190 mm`，sRGB LCD（單 LM `[推斷]`），行距 `7680 B`（`XRGB8888`，`iomem` 保留區 `0xE4800000–0xE69BFFFF` `[實測]`，GOP 實體位址 `[推斷]`）；**PMIC0 SPMI PWM 背光**（`spmi@c42d000/pmic@0/pwm`，致能 `pmic@3/gpio@8800` pin 4，`max=4095`）`[實測]` | `2944×1840@60/90 Hz` P3 OLED（雙 LM）+ eDP AUX DPCD 背光 `[實測]` | 動態 GOP WC（`0003`/`0021`）、單 LM DPU 自動偵測、`300×190 mm` sRGB 預設參數；SPMI PWM 後端就緒前維持 `x1e-backlight=0` `[實測]` / `[推斷]` |
| **鍵盤（I2C-HID）** | GENI **I2C5**（`0x00B94000`），位址 `0x3A`，描述元 `0x01`，**華碩 `0B05:4543`**，TLMM **GPIO 67**（`0x0F143000`），RID `0x36`（按鍵+LED）/ `0x37`（多媒體）/ `0x5A`（華碩 `0xFF31` Fn）`[實測]` | GENI I2C1（`0x00B80000`），位址 `0x3A`，ITE `048D:8987`，GPIO 67，RID `0x32`/`0x33` `[實測]` | ADT 節點 + `hid-keyboard.c` 動態 RID 偵測 + `snap_i2c_fnkeys=1` `[實測]` |
| **觸控板 / 觸控螢幕** | GENI **I2C1**（`0x00B80000`），位址 `0x15`，描述元 `0x01`，**PixArt `093A:3020`** 5 指 Windows PTP（RID `0x03` 模式 / `0x05` 選擇回報 / `0x54` 42 B 輸入，`3911×2382`，`124.2×75.6 mm`），TLMM **GPIO 3**（`0x0F103000`）；**無觸控螢幕** `[實測]` | I2C1 Synaptics `0x2C` + I2C9 Goodix `27C6:0123` 觸控螢幕 `[實測]` | 加入 ADT 節點後由動態 `hid-ptp` 解析器直接支援；維持 `x1e-touch-native=0` `[實測]` |
| **闔蓋開關** | TLMM **GPIO 92**（低態有效）`[實測]` | TLMM GPIO 92 `[實測]` | 階段 1 與安全項透過 `x1e-lid=0` 隔離 `[實測]` |
| **GPU** | **Adreno X1-45**（`chip_id 0x43030c00`，`a7xx_gen2`，`gmu_chipid 0x070f0000`，1.5 MiB GMEM，3 個 CCU，UBWC 4.0 HBB=16）`[實測]` / `[上游文件]`，MMIO `0x03D00000`，GMU `0x03D6A000`，12 檔 OPP `280–1400 MHz`，韌體 `gen71500_{sqe.fw,gmu.bin}` + `qcdxkmsucpurwa.mbn` `[實測]` | Adreno X1-85（`0x43050c01`，`a7xx_gen2`，`gen70500`，3 MiB GMEM，6 個 CCU）`[實測]` | 階段 1–4 維持 CPU Metal（`x1e-gpu-probe=0 x1e-native-metal=0`）；階段 5 GPU 路線見第 6.1 節 `[實測]` / `[推斷]` |
| **Wi-Fi** | Qualcomm **WCN6855 hw2.1 / QCNFA765**（`17cb:1103`），PCIe4 `0004:01:00.0`（BAR0 `0x7C400000`，32 路 MSI，`WLAN_EN` GPIO 117），Linux 驅動程式為 **`ath11k_pci`**（非 `ath12k`）`[實測]` | WCN7850（`ath12k`）`[實測]` | 預設 `WIFI_ADDON=0`、`x1e-wifi=0`；階段 1–4 使用 USB-C 有線網路卡；`ath11k` 歸入階段 5（第 6.2 節）`[實測]` / `[上游文件]` |
| **藍牙** | `qcom,wcn6855-bt`，GENI UART14（`0x00A98000`，`geniqup@ac0000`，SPI `806` / INTID `838`），最高 **3 Mbps**，`BT_EN` GPIO `116`，`WLAN_EN` GPIO `117`，韌體 `qca/wcnhpbtfw21.tlv` + `qca/wcnhpnv21g.b10c` `[實測]` | `qcom,wcn7850-bt`，同 UART14 / GPIO 116–117，`3.2 Mbps`，`hmtbtfw20.tlv` `[實測]` | 驅動程式已適配（`3.0 Mbaud` 與 WCN6855 韌體名稱）`[實測]`；藍牙韌體套件封裝完成前維持 `x1e-bt=0` `[推斷]` |
| **溫控（TSENS）** | **僅 3 個控制器**：`0x0C271000`、`0x0C272000`、`0x0C273000`（不存在 `0x0C274000`）`[實測]` | 4 個控制器（`0x0C271000–0x0C274000`）`[實測]` | 參數化為 `kNumControllers=3`，永不對應 `0x0C274000` `[實測]` |
| **音訊** | `qcom,x1e80100-sndcard`，SoundWire RX `0x06AD0000` / TX `0x06D30000`（**WCD9385**，重設 GPIO `191`），WSA `0x06B10000`（**2× 揚聲器功放**），DP 音訊 `[實測]` | 4× WSA884x 揚聲器 `[實測]` | 階段 1–4 維持 `x1e-audio=0`；階段 5 音訊路線見第 6.4 節 `[推斷]` |
| **電池** | 經 `pmic-glink` → ADSP 的 `qcom-battmgr`（`X321-42`，滿電 `12.54 V`，設計容量 `50.01 Wh` → **3S 鋰電池**，標稱約 11.55 V `[推斷]`，支援充電上限 `[實測]`） | 2S 鋰電池（標稱約 7.72 V）`[實測]` | `X1EBattery.h` 在 `designMv == 0` 時回退至 `11550 mV` `[實測]` |

> [!NOTE]
> 目標機 Linux 本機已內含簽署過的 Purwa/華碩韌體，位於 `/usr/lib/firmware/qcom/x126100/ASUSTeK/vivobook-16/`、`/usr/lib/firmware/qcom/gen71500_*`、`/usr/lib/firmware/ath11k/WCN6855/hw2.1/` 與 `/usr/lib/firmware/qca/` `[實測]`。部分發行版以 `.xz` 壓縮存放 `.mbn`/`.elf` 檔案，複製到 macOS `/private/var/firmware/` 前須先在本機解壓縮 `[實測]`。

---

## 3. 階段 0 開機前檢查（必做）

在為 X1407QA 建置或部署任何 macOS 產物之前，必須在目標機 Linux 下完成以下**兩項**必做檢查。

### 3.1 關卡 2：Gunyah EL2 下的硬體 PAC 驗證（硬性放行關卡）

macOS 27（`arm64e` XNU、保留的 Apple kext 與 `dyld_shared_cache_arm64e`）嚴格需要硬體指標驗證（`FEAT_PAuth`），且要求 Gunyah EL2 保持 `HCR_EL2.APK=1`、`HCR_EL2.API=1`，使 EL1 寫入 `APIA/APIB/APDA/APDB/APGA` 金鑰暫存器及執行 `PACIA`/`AUTIA` 不會觸發陷阱 `[上游文件]`。

Snapdragon Linux 發行版預設會在核心命令列附上 `arm64.nopauth` `[上游文件]`。X1407QA 基準開機的 `/proc/cmdline` 仍帶有 `arm64.nopauth`，導致 `ID_AA64ISAR1_EL1` 的 `PACA`/`PACG` 被強制歸零（`paca=0/8`、`pacg=0/8`）`[實測]`。核心日誌中的 `forced to 0` 顯示 Purwa 晶片本身具備 PAC 能力 `[推斷]`，但 BIOS `Insyde X1407QA.314` 下的 Gunyah 是否允許 EL1 使用 PAC 仍**未實測** `[實測]`。

1. 重新開機進入 Linux 開機選單（systemd-boot、Limine 或 GRUB），僅針對**這一次開機**暫時編輯核心命令列（切勿修改預設項目）：
   - **刪除** `arm64.nopauth`。
   - **加上** `efi=debug`（在核心日誌中印出原始 UEFI `EfiConventionalMemory` 描述元與 GOP 資訊，以確認是否存在 ≥ 8.5 GiB 的連續高位記憶體區段與精確的 GOP 實體位址 `[推斷]`）。
2. 開機進入 Linux。只要能順利進入使用者空間，即證明 Gunyah 沒有攔截 Linux 在 EL1 寫入 PAC 金鑰暫存器 `[上游文件]`。
3. 執行 [tools/stage0-pac-check.sh](../../tools/stage0-pac-check.sh)（唯讀、無需 root），並保存 `efi=debug` 記憶體表：

```bash
bash tools/stage0-pac-check.sh
journalctl -k -b --no-pager | grep -iE 'efi:|ConventionalMemory|framebuffer|simpledrm' > <backup-dir>/efi-memmap-debug.txt
```

- **通過標準**：`/proc/cpuinfo` 在 **8 / 8 個 CPU** 上皆列出 `paca`，`AT_HWCAP` 顯示 `PACA=1`，`pacia1716` 輸出 `SIGNED: PAC active at EL0`，`autia1716` 輸出 `restored` `[實測]`。同時檢查 `efi-memmap-debug.txt` 中 `0x880000000..0xbffffffff` 內是否存在 ≥ 8.5 GiB 的單一連續 `EfiConventionalMemory` 區段（DarwinBoot 高端配置 8 GiB 視窗的必要條件 `[上游文件]`）；若最大連續區段小於 8.5 GiB，請在第 4 節建置時設定 `X1E_WINDOW_GIB=4` `[推斷]`。
- **失敗處置**：若移除 `arm64.nopauth` 後 Linux 停住或 panic，或 PAC 依然無法使用／觸發異常，長按電源鍵重開機回到未改動的 Linux 開機項目（仍保留 `arm64.nopauth`）。此情況下原生 EL1 `arm64e` macOS 27 在原廠 Gunyah 下**受阻** `[推斷]`。

### 3.2 ESP、GPT 與裝置樹二進位備份

`tools/backup-boot.sh` 預設僅備份掛載 `/boot` 的那顆磁碟 `[實測]`。若 Linux 安裝在**外接 USB SSD** 而 Windows 留在內建 `/dev/nvme0n1`，必須**同時備份**外接 Linux ESP 與內建 Windows ESP（`nvme0n1p12`）、內建碟主／備 GPT 及 `/sys/firmware/fdt`：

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

請將整個 `<backup-dir>` 複製到另一台裝置或離線媒體。切勿提交或分享含有本機 UUID 的 `efibootmgr-v.txt`、`config/machine.env` 或原始分割區映像檔。

---

## 4. 階段 1 安全開機（僅外接 ESP）

階段 1 驗證 `Insyde UEFI → UniXNU.efi → DarwinBoot.efi → XNU (EL1) → 8 核 SMP → 1920×1200 GOP 主控台 → SK hynix PC711 唯讀 NVMe 探測`，全程**僅部署於外接 Linux ESP**，對內建 Windows NVMe（`nvme0n1`）**零寫入**，對 `BootOrder` **零修改** `[實測]` / `[推斷]`。

### 4.1 產生本機識別並建置階段 1 KC

1. 依 [install.md](install.md) 第 4.1 節與第 6 節完成共用工具鏈、DroidVM k27 核心樹、`tools/fetch-refs.sh`、`tools/build-unixnu-efi.sh`、`tools/stage1-kernel/prepare-tree.sh`、`tools/stage5-wifi/prepare-ath12k.sh`（連結 `X1EWifi` 仍需要該目錄，但 `x1e-wifi=0` 時保持停用且 `asus-x1407qa` 自動預設 `WIFI_ADDON=0` `[實測]`）以及 `tools/build-trustcache.py`。
2. 在 `config/machine.env` 產生唯一的本機識別（切勿提交該檔案）。由於 `X1E_NVME_READONLY=1` 會略過對 APFS UUID 與磁碟寫入區間的要求 `[實測]`，階段 1 **無需**分割 `nvme0n1`，也無需執行 `detect-disk-layout.py`：

```bash
cp config/machine.env.example config/machine.env
tools/gen-identity.py
```

3. 使用 [tools/stage1-kc/build-kc-x1e.sh](../../tools/stage1-kc/build-kc-x1e.sh) 建置階段 1 唯讀 Kernel Collection 與 ADT：

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa X1E_NVME_READONLY=1 X1E_NO_I2C_HID=1 tools/stage1-kc/build-kc-x1e.sh
```

*（如果階段 0 `efi=debug` 顯示高位 DRAM 沒有 ≥ 8.5 GiB 的連續區段，請在指令前加上 `X1E_WINDOW_GIB=4` `[推斷]`。）*

各環境變數的作用 `[實測]`：
- `X1E_BOARD=asus-x1407qa`：選用 Purwa ADT（`dram-size=0x380000000`、8 核 2×4 拓撲 4P+4E、`asus,vivobook-14-x1407qa` / `qcom,x1p42100`），向原生 kext 傳遞 `-DX1E_BOARD_ASUS_X1407QA=1`，預設 `WIFI_ADDON=0`，並產生 0 位元組 GPU 韌體樁（絕不嵌入 83ED 韌體）。
- `X1E_NVME_READONLY=1`：以 `-DX1E_NVME_READONLY=1` 編譯 `X1ENVMeBlock`（強制 `is_write_allowed() == false`、`write_enabled_ = false`、`klog_ready_ = false`），並向 [build_x1e_adt.py](../../tools/stage1-kernel/build_x1e_adt.py) 傳入 `--stage1-readonly` 以省略 APFS root/boot UUID。
- `X1E_NO_I2C_HID=1`：向 `build_x1e_adt.py` 傳入 `--no-i2c-hid`，不產生任何 I2C-HID 節點，使 `SnapI2CHID` 不進行任何 I2C 探測。

### 4.2 部署到外接 Linux ESP 並設定一次性 `BootNext`

先確認 `/boot` 是**外接 Linux ESP**（而非 `nvme0n1p12`），再執行 [tools/deploy-esp.sh](../../tools/deploy-esp.sh) 部署：

```bash
findmnt -o SOURCE,TARGET,FSTYPE /boot
sudo tools/deploy-esp.sh --esp /boot
```

`deploy-esp.sh` 會先備份既有的 `/boot/EFI/UniXNU/`，複製 `UniXNU.efi`、`DarwinBoot.efi`、`kc-x1e.macho*` 與 [config/unixnu.toml](../../config/unixnu.toml) 並逐一校驗 SHA-256，使用 `efibootmgr --create-only` 新增 `UniXNU (macOS)` 開機項目（**不修改 `BootOrder`**），最後設定一次性的 `BootNext` `[實測]`。

重新開機後於 UniXNU 選單選擇 **`macos-x1407qa-stage1`**（`macOS 27 - X1407QA Stage 1 (console, 8c SMP, RO NVMe)`）`[實測]`：
- 開機參數啟用 `cpus=8 sheng-smp=1 -v vc-text=1 droidvm-display-hz=60` 及自動安全重啟網（`x1e-reset-after=120 x1e-boot-wdog=180 x1e-panic-wait=25`）`[實測]`。
- 明確停用所有 83ED 與階段 2+ 驅動程式（`x1e-gpu-probe=0`、`x1e-usb-host=0`、`x1e-usb-smmu=0`、`x1e-wifi=0`、`x1e-bt=0`、`x1e-audio=0`、`x1e-dpu-*=0`、`x1e-backlight=0`、`x1e-batt=0`、`x1e-cpufreq=0`、`x1e-memlat=0`、`x1e-lid=0`、`x1e-hid-irq=0`、`x1e-native-metal=0` 等），確保不會探測不存在的 `0x0A000000`（USB）、`0x0C274000`（TSENS）或 I2C-HID `[實測]`。
- 預期現象：DarwinBoot 橫幅 → 綠色進度條 → `1920×1200` GOP 影格緩衝區上的 XNU 詳細主控台輸出（由修補 `0003`/`0021` 動態對應 write-combine）→ 8 核 SMP 啟動 → 唯讀偵測 SK hynix PC711 NVMe → 等待根卷宗（尚無 APFS 分割區時的正常行為），並在 120 秒後自動重開機 `[推斷]`。

### 4.3 回退與還原路徑

- **卡住或黑畫面**：等待 120 秒觸發 `x1e-reset-after=120`，或長按電源鍵關機。因為 `BootNext` 僅生效一次且 `BootOrder` 未修改，下次開機將直接回到原本的 Linux 或 Windows 開機項目 `[實測]`。
- **清理階段 1 測試檔案**：於 Linux 中刪除 `/boot/EFI/UniXNU/`，並用 `sudo efibootmgr -b <num> -B` 僅移除 `UniXNU (macOS)` 開機項目。請勿觸碰 `nvme0n1p1–p12`。
- **完整還原 ESP / GPT**：依 `<backup-dir>` 內的 `RESTORE.md` 執行，並在寫回任何映像檔前先以 `sha256sum -c SHA256SUMS` 驗證 `[實測]`。

---

## 5. 階段 2-4 驅動適配與開機

當階段 1 確認 8 核 SMP 正常運作且唯讀偵測到 SK hynix PC711 後，即可推進至安全桌面開機（`macos-x1407qa-safe`）以及階段 2–4 的漸進式驅動驗證。

### 5.1 儲存前置條件與安全桌面建置

由於內建 `nvme0n1` 未配置空間約 0 `[實測]`，且上游 UniXNU / Snapdragon-Hackintosh 移植均由內建儲存裝置承載 APFS 根分割區以及 iSC 分割區尾端的 512 KiB 持久化早期日誌環 `[上游文件]`：

1. 進入 Windows，若啟用了 BitLocker 先暫停保護，在「磁碟管理」中壓縮 `nvme0n1p14`（C 槽）騰出至少 100 GB 未配置空間（**嚴禁觸碰 `nvme0n1p1–p11` 與 `p12`**）。
2. 回到 Linux，依 [install.md](install.md) 第 3 節至第 4.2 節建立相鄰的 APFS（`<apfs-part>`）與 501 MiB iSC（`<isc-part>`）分割區，在 Apple Silicon Mac 上製作含 `XnuCpuMetal.bundle` 的 macOS 27.3 系統碟並寫入這兩個分割區。*（使用 macOS 27.3 `26C62` 或 sRGB 螢幕時，建議以 `build_x1e_adt.py --display-gamut sRGB` 重新產生 ADT `[上游文件]`。）*
3. 於 `config/machine.env` 填入 NVMe 寫入白名單與 APFS 卷宗 UUID（`X1ENVMeBlock` 會拒絕落在 `[X1E_NVME_SAFE_FIRST, X1E_NVME_SAFE_LAST]` 或 Apple APFS/iSC 分割區之外的一切寫入 `[實測]`）：

```bash
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
# 再將 mac.conf 中的 X1E_ROOT_UUID 與 X1E_BOOT_UUID 填入 config/machine.env
```

4. 移除 `X1E_NVME_READONLY=1` 與 `X1E_NO_I2C_HID=1` 重新建置，部署至外接 Linux ESP，並於 UniXNU 選單選擇 **`macos-x1407qa-safe`**（`macOS 27 - X1407QA Safe (CPU graphics, 60 Hz, USB + Input)`）：

```bash
export X1E_MACOS_BUILD=custom
X1E_BOARD=asus-x1407qa tools/stage1-kc/build-kc-x1e.sh
sudo tools/deploy-esp.sh --esp /boot
```

### 5.2 已適配的階段 2–4 子系統

| 子系統 | `asus-x1407qa` 適配實作 | 開機參數與上機要點 |
| --- | --- | --- |
| **Purwa USB xHCI**（`native-usb/X1EUsbXhci.cpp`） | 對應 Purwa 實測的 4 個 DWC3 控制器（`0x0A200000`/SID `0x14E0`、`0x0A400000`/`0x1400`、`0x0A600000`/`0x1420`、`0x0A800000`/`0x1460`），移除不存在的 `0x0A000000`，並將陣列長度動態化為 `kNumControllers=4`；36 位元 APPS SMMU 恆等對應涵蓋全部 16 GB RAM `[實測]`。 | `macos-x1407qa-safe` 預設啟用（`x1e-usb-host=1 x1e-usb-smmu=1`）`[實測]`。USB-C 有線網路卡可直接使用 `kc-keep-x1e.txt` 中已保留的 Apple 原生 CDC/ECM/NCM/ASIX/Realtek8153 kext `[實測]`。上機後須確認 `dwc3-mp @ 0x0A400000` 在 UEFI 移交後的供電狀態（`validHost` 會安全略過未供電控制器）`[推斷]`。 |
| **華碩 I2C-HID 鍵盤 + PixArt PTP**（`native-input/`） | ADT 產生 `i2c-hid-kbd`（`0x00B94000`、`0x3A`、GPIO 67、`0B05:4543`）與 `i2c-hid-tpd`（`0x00B80000`、`0x15`、GPIO 3、`093A:3020`），無觸控螢幕 `[實測]`。`hid-keyboard.c` 動態識別 RID `0x36`（按鍵+LED）、`0x37`（多媒體）與 `0x5A`（華碩 `0xFF31` Fn），已以實測 196 位元組描述元通過 ASan/UBSan 宿主機測試 `[實測]`。PixArt `093A:3020` 為標準 5 指 Windows PTP，由 `hid-ptp` 動態解析 `[實測]`。 | `macos-x1407qa-safe` 預設啟用（`x1e-hid-irq=2 snap_i2c_fnkeys=1 x1e-touch-native=0`）`[實測]`。TLMM 彙整中斷（`0x0F100000`，INTID `240`）與 83ED 一致 `[實測]`。待實機驗證 `[推斷]`。 |
| **雙叢集 11 檔 CPUFreq**（`native-display/X1ECpuFreq.h`） | 參數化為 `kNumDomains=2`、`kNumCpus=8` 與 11 檔實測 Purwa SCMI OPP（`710.4`–`2956.8 MHz`，`kBalancedKhz=2188800`，`kSoftThrottleLvl=7`）；僅查詢域 `0..1`，避開 Purwa 韌體多餘的第 3 個虛擬 SCMI 域 `[實測]` / `[推斷]`。 | `macos-x1407qa-safe` 預設啟用（`x1e-cpufreq=3`）`[實測]`。在補齊 Purwa 雙叢集 DDR/LLCC 監控表前維持 `x1e-memlat=0` `[推斷]`。 |
| **3 控制器 TSENS**（`native-display/X1ETsens.h`） | 僅啟用 Purwa 存在的 3 個控制器（`0x0C271000–0x0C273000`），絕不對應 `0x0C274000`（已由 `test_board_purwa.cpp` 通過 ASan 驗證）`[實測]`。 | 啟用溫控降頻前，須實機核對 Purwa `tsens0..2` 的溫區通道對應 `[推斷]`。 |
| **3S 電池與 ADSP 路徑**（`X1EBattery.h`、`X1EAdspPas.h`） | `designMv` 落於 `3000–24000 mV` 時優先採用，否則回退至 X1407QA 3S 電池標稱值 `11550 mV` `[實測]` / `[推斷]`。預設 ADSP 韌體目錄為 `/private/var/firmware/qcom/x126100/ASUSTeK/vivobook-16` `[實測]`。 | `macos-x1407qa-safe` 已啟用 `x1e-batt=1` `[實測]`。測試 `x1e-adsp-pas` 前須先複製並解壓縮本機 Purwa ADSP 韌體，並核對 `q6-adsp-dtb` 實體位址與 `*.jsn` `qmi_instance_id` `[推斷]`。 |
| **單 LM DPU 與 1920×1200@60 LCD**（`X1EGopDisplay.cpp`、`X1EDpuPcc.h`） | eDP 位於 `port@5`（`INTF_5`），與 83ED 的 VSYNC/underrun 中斷位元一致 `[實測]`。`initDpuVsync()` 依 `VIG_1` 自動偵測單／雙 LM；單 LM 模式僅操作 `VIG_0`/`LM_0`/`DMA_0`/`DSPP_0`（flush 遮罩 `0x1`），搭配 `300×190 mm` 60 Hz sRGB 預設參數，已由 `test_board_purwa.cpp` 測試通過 `[實測]`。 | 安全項維持 GOP CPU 拷貝（`x1e-dpu-vsync=0 x1e-dpu-flip=0`）`[實測]`。進入桌面後可測試原生 DPU 翻轉（`x1e-dpu-vsync=1 x1e-dpu-flip=2`）`[推斷]`。 |
| **WCN6855 藍牙**（`native-bt/`） | 與 83ED 相同的 UART14（`0x00A98000`，INTID `838`）與 GPIO（`BT_EN=116`、`WLAN_EN=117`）`[實測]`；驅動程式已適配 `qcom,wcn6855-bt`、`3000000` 鮑率（碼值 `0x0E`）與韌體 `wcnhpbtfw21.tlv` / `wcnhpnv21g.b%02x`（回退 `wcnhpnv21g.b10c`），已通過宿主機模擬測試 `[實測]`。 | 因 `WIFI_ADDON=0` 不產生 `.gpuaddon`，`macos-x1407qa-safe` 暫維持 `x1e-bt=0` `[實測]`。啟用 `x1e-bt=3/4` 前須先封裝 WCN6855 藍牙韌體套件，並驗證 Purwa GCC 時脈投票與 `3P3` GPIO `[推斷]`。 |

---

## 6. 階段 5 路線圖與上游可行性

以下四個硬體子系統與 Yoga Slim 7x（83ED）差異較大，獨立規劃為階段 5 專項工作。

### 6.1 Adreno X1-45 GPU（`0x43030c00` / `gen71500`）—— 核心 + NativeMetal

可行性**高**（屬於清晰的參數化適配，無需重寫）`[上游文件]` / `[推斷]`：

- **與 X1-85 共用架構**：Adreno X1-45（`0x43030c00`）與 Adreno X1-85（`0x43050c01`）同屬 **`ADRENO_7XX_GEN2`（`a7xx_gen2`）**，UBWC 4.0 HBB=16、分塊幾何（`96×32`，最大 `2016×2032`）以及 Linux `a6xx_gmu.c` / `a7xx_gpu_funcs` 路徑（`preempt_record_size = 4192 KiB`，BCM `SH0/MC0/ACV`）完全一致，且 **Mesa `85fda3b` 已原生定義 `Adreno X1-45`（`0xffff43030c00`）** `[上游文件]`。
- **核心驅動改動（`tools/stage1-kc/native-gpu/`）**：
  - 設定 `chip_id = 0x43030c00`、`gmu_chipid = 0x070f0000`、`gmu_cgc_mode = 0x00020222`，並停用 IFPC `[上游文件]`。
  - 載入本機 Purwa 韌體（`gen71500_sqe.fw`、`gen71500_gmu.bin` 與 OEM `qcdxkmsucpurwa.mbn`——目標機 Linux 本機皆已存在 `[實測]`）。
  - 補齊 Purwa speedbin（`{0,0},{294,1},{263,2},{233,3},{141,4}`）、12 檔實測 Purwa GPU OPP（`280–1400 MHz`）及 X1-45 `magic_regs`（`RB_DBG_ECO_CNTL=0x1`、`TPL1_DBG_ECO_CNTL1=0x00040724`、`SP_CHICKEN_BITS_2=0x00430800`、`RB_CCU_DBG_ECO_CNTL=0x02080000`、`enable_tp_ubwc_flag_hint=true`）`[實測]` / `[上游文件]`。
  - 在 `X1EAdrenoService.cpp`（`gmem_bytes`）與 `X1EAdrenoCp.cpp`（`kRegUcheGmemMax`）中**將 GMEM 減半至 1.5 MiB（`0x180000` 位元組）**（X1-85 為 3 MiB）`[上游文件]`。
- **`NativeMetal` 改動（`tools/stage4-native-metal/`）**：
  - 於白名單加入 `0x43030c00`，沿用原生 `a7xx_gen2` 延遲槽（無需 A750 nop 規避；3 SP / 折合 6 Apple 核心）`[上游文件]` / `[推斷]`。
  - **參數化 1.5 MiB GMEM（`0x180000`）與 `num_ccu = 3` 的 CCU 快取偏移**（目前硬編碼為 X1-85/A740 的 3 MiB GMEM / 6 CCU，若不調整將導致 GMEM 溢位）`[上游文件]` / `[推斷]`。

### 6.2 WCN6855 Wi-Fi（`ath11k_pci`）與 USB 有線網路卡

- **上游現況**：`UniXNU/*`、`Snapintosh/*` 以及本儲存庫目前皆**無** `ath11k` / WCN6855 驅動程式；`UniXNU/Ath12kWifi` 封裝的是針對 WCN7850 的 Linux `ath12k` `[上游文件]`。
- **階段 1–4 建議連線方案**：使用 **USB-C 有線網路卡**（`kc-keep-x1e.txt` 已包含 Apple 原生 CDC/ECM/NCM/ASIX/Realtek8153 USB 網路卡 kext `[實測]`）。
- **階段 5 原生 Wi-Fi 路線**：沿用 `Ath12kWifi` 上層 `mac80211`/`cfg80211`/`wpa_supplicant`/Apple80211 適配層（GPL 元件維持獨立建置），將底層驅動替換為 Linux `ath11k` + `ath11k_pci`，並銜接 PCIe4（`0004:01:00.0`，BAR0 `0x7C400000`，32 路 MSI）、TLMM GPIO `117`（`WLAN_EN`）以及本機 OEM 板級資料檔（`bdwlan_wcn685x_2p1_nfa765a_AS_SA_X14QA.elf`）`[實測]` / `[推斷]`。

### 6.3 PMIC SPMI PWM 背光

- BOE `0x0929` LCD 背光透過 **PMIC0 SPMI LPG PWM** 控制（`spmi@c42d000/pmic@0/pwm`，週期 `416667 ns`，致能 GPIO `pmic@3/gpio@8800` pin 4，`max_brightness=4095`），而非 eDP AUX DPCD `[實測]`。
- 階段 1–4 維持 `x1e-backlight=0`（螢幕保持 UEFI 開機時的預設亮度 `[推斷]`）。階段 5 須依據 SPMI v7 仲裁器（`0x0C400000`，修補 `0038` 已採用該暫存器模型）實作淨室 SPMI LPG PWM 後端 `[推斷]`。

### 6.4 WCD9385 + 雙揚聲器功放音訊

- 音訊硬體為 `qcom,x1e80100-sndcard`，包含接至 **WCD9385** 編解碼器（重設 TLMM GPIO `191`）的 SoundWire RX（`0x06AD0000`）/ TX（`0x06D30000`），以及驅動 **2× 揚聲器功放**的 WSA（`0x06B10000`，83ED 為 4× WSA884x），另含 DP0–DP2 音訊 `[實測]`。
- 階段 5 須調整 `tools/stage1-kc/native-audio/` 以列舉 WCD9385 SoundWire 編解碼器與雙揚聲器 WSA 拓撲，並讀取本機的 AudioReach 拓撲檔案（`X1E80100-ASUS-Vivobook-16-tplg.bin`）`[實測]` / `[推斷]`。
