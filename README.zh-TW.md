<p align="center">
  <img src="docs/assets/elite-circuit.webp" alt="Snapdragon X" width="100%">
</p>

<h1 align="center">Snapdragon Hackintosh X1</h1>

<p align="center">
  <b>在驍龍 X 筆電上，從 UEFI 直接開機進入 macOS 27</b><br>
  ASUS Vivobook 14 X1407QA（X1-26-100 · Adreno X1-45，預設）· Lenovo Yoga Slim 7x（X1E-78-100 · Adreno X1-85）· macOS 27.3
</p>

<p align="center">
  <a href="README.md">简体中文</a> · <b>繁體中文</b> · <a href="README.en.md">English</a>
</p>

<p align="center">
  <a href="https://github.com/FlintyLemming/snapdragon-hackintosh-x1">儲存庫首頁</a> ·
  <a href="docs/zh-TW/porting-x1407qa.md">X1407QA 移植指南</a> ·
  <a href="docs/zh-TW/install.md">安裝教學</a> ·
  <a href="docs/zh-TW/benchmarks.md">跑分與最佳化</a> ·
  <a href="docs/zh-TW/architecture.md">運作原理</a> ·
  <a href="CONTRIBUTING.zh-TW.md">參與貢獻</a>
</p>

---

> [!WARNING]
> 這是實驗性軟體，依現狀提供。安裝可能導致裝置無法開機或資料遺失，請先備份，只在備用機上嘗試。本專案由社群獨立進行，開源、非營利，與 Apple、高通、華碩、聯想皆無隸屬關係。專案**不散布**任何 Apple 系統檔案及高通、華碩、聯想韌體。

## 這是什麼

[Snapdragon Hackintosh X1](https://github.com/FlintyLemming/snapdragon-hackintosh-x1)（基於上游 [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)）讓 macOS 27 **直接在驍龍 X 筆電上執行**：不用虛擬機，也不借助 Linux 宿主。預設建置板型為 `asus-x1407qa`（ASUS Vivobook 14 X1407QA），同時完整保留 `lenovo-83ed`（Lenovo Yoga Slim 7x）支援。開機鏈為：

```
原廠 Insyde UEFI → UniXNU 開機選單 → DarwinBoot → XNU（EL1，Gunyah 位於 EL2）+ 原生驅動程式
```

核心以 Apple 開源的 XNU 12377.121.6 為基礎。預設 `legacy` 使用 27.2（26B123）vma2 驅動程式搭配 27.3（26C62）系統碟。實驗設定 `26C60` 使用同版 27.3 驅動程式，`26C60-control` 用 27.2 驅動程式作對照（上游 `lenovo-83ed` 進度 `[upstream docs]`：[12 月 20 日](docs/zh-TW/benchmarks.md#dec20)、[12 月 19 日](docs/zh-TW/benchmarks.md#dec19)、[12 月 18 日](docs/zh-TW/benchmarks.md#dec18)、[12 月 16 日](docs/zh-TW/benchmarks.md#dec16)）。

## 硬體支援（ASUS Vivobook 14 X1407QA · `asus-x1407qa`，預設）

以下為 **ASUS Vivobook 14 X1407QA**（`X1-26-100` · `Adreno X1-45`，16 GB，macOS 27.3 `26C62`）的目前狀態；`lenovo-83ed`（Yoga Slim 7x）支援完整保留，其歷史狀態與跑分見[跑分與最佳化](docs/zh-TW/benchmarks.md)。

| 功能 | 狀態 | 說明 |
| --- | :---: | --- |
| Oryon CPU（`X1-26-100`，8 核） | ✅ | `[實測]` SMP 全核執行，調頻最高 `2956.8 MHz`，TSENS `31–37°C`，EC 風扇遙測（`2580 RPM`） |
| GPU（`Adreno X1-45`） | ✅ | `[實測]` 原生 Metal 桌面合成，DCVS（`1107 MHz`）；顯示為 `Apple M5 Pro GPU (Adreno X1-45)`（為維持 `Mac17,11` 相容性，`product-soc-name` 保留 `Apple M5 Pro`） |
| 內建顯示器（1920×1200） | ✅ | `[實測]` 無瀏海／無 OLED 屬性，原生 `1920×1200` / `960×600 (HiDPI)`；支援闔蓋息屏與背光（`x1-lid=1`、`x1-backlight=1`） |
| NVMe SSD / APFS | ✅ | `[實測]` 從內建 SSD 開機，APFS 讀寫，附 LBA 寫入保護白名單 |
| 鍵盤 / 觸控板 | ✅ | `[實測]` `hid_irq=2`，按壓式觸控板（clickpad）可用 |
| USB（xHCI，3 控制器） | ✅ | `[實測]` `X1UsbXhci` 在 `ioreg -p IOUSB` 下運作正常（外觀小問題：`SPUSBDataType` 為空） |
| Wi-Fi（WCN6855，GPL 隔離 `ath11k`） | ✅ | `[實測]` WPA3-SAE / WPA2，`cc=CN`，`5180 MHz`，`0.84 s` 連線，持續速率 `2161.3 Mbps`（峰值 `2401.9 Mbps`），`0%` 封包遺失（平均 `5.111 ms`），`x1-wifi-irq=0` 輪詢、`x1-wifi-debug=0`；已修復單執行緒 `flush_work(&ar->wmi_mgmt_tx_work)`（`2× 5 s` → `85 ms`）、`ath11k/reg.c:815` `ATH11K_11D_RUNNING`（消除 `20 s` 死結）及 `__ath11k_dbg` 遮罩檢查 |
| 藍牙（WCN6855 UART14 / QUP1 SE6） | ✅ | `[實測]` `3 Mbaud`，HCI-IBS 傳送喚醒閘控（`ret=0 tmo=0`），`le_adv` 接收零遺失，macOS 可正常探索附近裝置（註：`HCI_Write_LE_Host_Support` `0x0c6d` 回傳 `st=0x11`，目前無害） |
| 揚聲器 / 內建麥克風（`ASUS Vivobook 14 Audio`） | ✅ | `[實測]` AudioReach/ADSP（`st=70 err=0 hal=1`），揚聲器可發聲；內建 DMIC（`gpio6/7`，`mux=1,2`）由 **`WCD9385` `MICB3`（`0x3025=0x50`）** 供電，時脈 **`2.4 MHz`（`DIV_4`，`0x084=0x05`）**，搭配 `bobb1`（`3032 mV`）、`gpio191` 重設與 TX SWR `0x06D30000`（修復上游 Linux `7.3.6-47-omarchy` DT 誤用 `MIC BIAS1` 導致錄音全零 `0/61440` 的問題）。語音備忘錄在 `Transport: Built-in` 下可用，前提是將使用者自有同版 `27.3` IPSW 中的 `SILManagerAssets.framework` + `SILManagerComponent.framework/secureindicatorassets/` 還原至 `/System/Volumes/Preboot/Cryptexes/ExclaveOS/`（本儲存庫不散布 Apple 檔案） |
| 電池 | ✅ | `[實測]` `pmset` 正常讀取 `100%` / AC 電源狀態 |
| 平台背景程式（`x1-absentd`） | 🔧 | `[實測]` `/usr/local/libexec/x1-absentd` 正常接管 `dasd`、`ospredictiond`、`mobileactivationd`；`endpointsecurityd` 因早期開機 `pid 20` 在 `amfid` 之前觸發 AMFI panic 已移出 `k27-deny-exec`，目前為無害的 30 s 重試 |
| 前置相機（OV02C10） | 🔧 | `[實測]` Photo Booth `154` 影格 @ `30.06 fps`（`lp-sip0=2051` 維護開機項目）；切回預設 `lp-sip0=2050` 後，CMIO 延伸功能仍為 `[activated enabled]` 並列舉 `X1 FaceTime HD Camera`，該模式下 `x1-camsnap` 可穩定取流（約 30 fps），使用者確認 Photo Booth 畫面正常。需用 `X1_CAMERA_LINUX` 建置核心集合，從 `macos-x1407qa-camera` 開機，見[安裝指南](docs/zh-TW/install.md) |
| NPU（Hexagon v73 / FastRPC） | 🔧 | `[實測]` 手動啟動後 `x1-npud` 在線（HMX，8 MiB VTCM，約 `1400 MHz`）；FP16 256³ GEMM 中位數 `70.43 → 108.26 GFLOPS`（開啟 IRQ + 硬體一致性）。Metal 協同預設關閉，1024³ GEMM 會使 DSP 停止回應，見 [npu.md](docs/zh-TW/npu.md#x1407qa) |
| 睡眠 / 外接 USB-C DP / VPU / 硬體 ALS / GPU Slumber | ⏳ | `[實測]` 待啟用與驗證（`x1_sleep_enable=0`、`dp0 unprobed`、`typec en=0`、`vpu idle`、`sns_probe=0`、`gpu_slumber=0`） |

✅ 已在實機驗證 · 🔧 除錯中 · ⏳ 待驗證。詳細資訊與移植紀錄見 **[X1407QA 移植指南](docs/zh-TW/porting-x1407qa.md)**。

## 歷史跑分（`[upstream docs]`，僅限上游 `lenovo-83ed` Yoga Slim 7x 32 GB，非 X1407QA）

> [!NOTE]
> 以下為上游 **`lenovo-83ed`（Yoga Slim 7x，X1E-78-100 / Adreno X1-85，32 GB）** 的參考 Geekbench 7 與影格率資料（`[upstream docs]`），**並非 X1407QA 成績**。X1407QA 的系統級 Geekbench 7 跑分尚未收錄。

| 項目 | macOS 27.3（`lenovo-83ed`） | Windows 11（同機） | 對比 |
| --- | ---: | ---: | ---: |
| CPU 單核 | **2,219** | 2,119 | +4.7% |
| CPU 多核 | **16,025** | 14,967 | +7.1% |
| GPU Metal（純 GPU，不含 NPU） | **20,999** | — | 約為同機 Win11 GPU 分數的 1.3 倍 |
| GPU Metal（Hexagon NPU 協同，`NM_V2_NPU_OFFLOAD=1`） | **22,418** | — | 較基線 `20,931` +7.10%（分支複測中位數 **22,610**，見 [npu.md](docs/zh-TW/npu.md)） |
| GPU OpenCL（純 GPU） | **15,984** | 15,910 | 100.5% |

`lenovo-83ed` 歷史流暢度：Safari 起始頁拖曳毛玻璃視窗平均 **90.02 FPS**（1% low 87.58 FPS，0% 影格超過 16 ms）；同時啟動地圖與照片時拖曳視窗平均 **86.35 FPS**；GPU 顯示記憶體頻寬 **97 GB/s**，CPU 記憶體頻寬 **115 GB/s**（與 Win11 持平）。測試方法與逐版最佳化見[跑分與最佳化](docs/zh-TW/benchmarks.md)。

## 快速開始

完整步驟見 **[安裝教學](docs/zh-TW/install.md)** 與 **[X1407QA 移植指南](docs/zh-TW/porting-x1407qa.md)**。大致流程如下：

1. 在目標機上保留 Windows，安裝一套 aarch64 Linux，用來建置與部署。
2. 備份 ESP 與分割表：`sudo tools/backup-boot.sh`。
3. 騰出約 100 GB 空間，新增 APFS 分割區與 iSC 分割區。
4. 用 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM) 從你自行下載的 macOS 27.3 IPSW 產生核心快取與系統碟，再寫入新分割區。
5. 為本機產生**獨立的**序號與磁碟設定：`tools/gen-identity.py`、`sudo tools/detect-disk-layout.py --write`。
6. 建置開機程式與核心：`tools/build-unixnu-efi.sh`、`tools/stage1-kc/build-kc-x1.sh`（預設 `X1_BOARD=asus-x1407qa`；Yoga Slim 7x 請傳 `X1_BOARD=lenovo-83ed`）。
7. 部署到 ESP，並設定一次性開機項目：`sudo tools/deploy-esp.sh`，然後重新開機。

> [!IMPORTANT]
> 每台機器都必須用 `tools/gen-identity.py` 產生自己的序號、MLB 與 MAC。不要複製別人的 `config/machine.env`，也不要把自己的提交到儲存庫（`.gitignore` 已排除這個檔案）。

## 儲存庫結構

| 路徑 | 內容 |
| --- | --- |
| [patches/xnu-x1/](patches/xnu-x1/) | xnu-12377 核心修補程式（SMP、主控台、PSCI、記憶體配置、macOS 27 適配、睡眠等） |
| [patches/efi/](patches/efi/) | DarwinBoot 修補程式（8 GiB 記憶體視窗、EBS 診斷） |
| [patches/drivers/](patches/drivers/) | 上游驅動程式修補（16 CPU、RTC 時鐘、Ath12kWifi 完整改動） |
| [tools/stage1-kc/](tools/stage1-kc/) | **原生 kext 原始碼**與 Kernel Collection 建置腳本 |
| [tools/stage1-kernel/](tools/stage1-kernel/) | XNU 核心建置、Apple 裝置樹（ADT）產生 |
| [tools/stage4-native-metal/](tools/stage4-native-metal/) | Adreno X1-45 / X1-85 原生 Metal 外掛（`v59` + `compat` + `x145` + `ds-mips` + `astc` + `rha`、平行編譯池、包快取、選用 NPU 協同與 Photos XR）的完整修補與建置腳本 |
| [tools/cdsp-npu/](tools/cdsp-npu/)、[tools/usb4/](tools/usb4/) | Hexagon NPU 使用者空間堆疊（[npu.md](docs/zh-TW/npu.md)）與 `lenovo-83ed` 選用 USB4 韌體擷取工具 |
| [tools/stage5-wifi/](tools/stage5-wifi/)、[tools/stage5-bt/](tools/stage5-bt/) | Wi-Fi / 藍牙使用者空間元件 |
| [tools/perf-suite/](tools/perf-suite/)、[tools/frame-pacing/](tools/frame-pacing/) | 跑分與流暢度測試套件（提交 PR 時必須使用） |
| [config/](config/) | 開機選單範本、本機設定範本 |
| [docs/](docs/) | 三語文件 |

## 參與貢獻

歡迎提交 PR。**每個 PR 都必須附上跑分與最佳化前後的對比資料**，否則不會被合併。詳見 [CONTRIBUTING.zh-TW.md](CONTRIBUTING.zh-TW.md)。

## 致謝

本專案基於上游 [sqlsec/Snapdragon-Hackintosh](https://github.com/sqlsec/Snapdragon-Hackintosh)（[上游官網](https://apple.sqlsec.com/)），並建立在這些社群專案之上（依字母排序）：[UniXNU](https://github.com/UniXNU)（開機、DarwinBoot、驅動框架）、[Snapintosh](https://github.com/Snapintosh)（X2 Elite、SnapI2CHID）、[macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)（k27 核心與 KC 工具鏈）、[xnulinux](https://github.com/AFK-surf/xnulinux)、[lenzhang/UniXNU-xiaomipad8pro](https://github.com/lenzhang/UniXNU-xiaomipad8pro)、[yzddmr6](https://github.com/yzddmr6)、[CyberK1911](https://github.com/CyberK1911)、[mccding](https://github.com/mccding)、[Mesa](https://gitlab.freedesktop.org/mesa/mesa)，以及 Apple 開源的 [XNU](https://github.com/apple-oss-distributions/xnu)。完整清單見 [tools/fetch-refs.sh](tools/fetch-refs.sh)。

## 授權

本專案原創程式碼以 [MIT 授權](LICENSE) 釋出，第三方程式碼說明見 [NOTICE](NOTICE)。各原始檔以檔頭標註的授權為準。改寫自第三方的程式碼保留原作者版權聲明（MIT / BSD / APSL）。GPL 元件（如 Ath12k Wi-Fi）以獨立元件建置，維持原授權。本儲存庫不含任何 Apple、高通、華碩或聯想的二進位檔案。
