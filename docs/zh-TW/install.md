# 安裝教學

[简体中文](../zh-CN/install.md) · **繁體中文** · [English](../en/install.md)

本教學帶你在 Lenovo Yoga Slim 7x 上從零建置並開機進入 macOS 27。熟悉 Linux 命令列的話，第一次完整走完約需半天，大部分時間花在下載與編譯。

> [!WARNING]
> - **只在備用機上實驗**。以下操作會修改分割表與 EFI 系統分割區（ESP），出錯可能導致無法開機或資料遺失。
> - 全程**不寫入韌體分割區**、**不修改 BootOrder**，每次只用一次性的 `BootNext` 開機進入 macOS。下次重新開機會自動回到原本的系統。
> - 專案不散布任何 Apple 系統檔案或廠商韌體。IPSW 需自行向 Apple 取得，韌體取自你本機的 Linux / Windows。

## 目錄

1. [事前準備](#1-事前準備)
2. [備份與還原路徑](#2-備份與還原路徑)
3. [為 macOS 分割磁碟](#3-為-macos-分割磁碟)
4. [準備工具鏈、核心快取與系統碟](#4-準備工具鏈核心快取與系統碟)
5. [產生本機設定（序號與磁碟）](#5-產生本機設定序號與磁碟)
6. [建置開機程式與核心](#6-建置開機程式與核心)
7. [部署並開機](#7-部署並開機)
8. [進入桌面後的設定](#8-進入桌面後的設定)
9. [還原與疑難排解](#9-還原與疑難排解)

---

## 1. 事前準備

### 硬體

| 項目 | 需求 |
| --- | --- |
| 筆電 | Lenovo Yoga Slim 7x Gen 9（型號 **83ED**，中國大陸名稱 YOGA Air 14s 驍龍版），X1E-78-100。目前只驗證過 32 GB 記憶體版本 |
| 儲存 | NVMe 上至少 **100 GB** 未配置空間給 macOS，Linux 端另需約 **60 GB** 存放建置產物 |
| 選用 | 一台 Apple 晶片 Mac（編譯 GPU Metal 外掛、音訊 HAL 外掛與影片常駐程式）；一個 USB-C 有線網路卡（方便除錯） |

### 軟體

- Yoga 上保留 **Windows 11**，另安裝一套 **aarch64 Linux**（Arch / Omarchy、Ubuntu、Fedora 皆可），以 Limine、systemd-boot 或 GRUB 開機。之後所有指令都在這套 Linux 中執行。
- Linux 套件：`git`、`clang`、`lld`、`llvm`、`python3`、`make`、`patch`、`gptfdisk`（提供 `sgdisk`）、`efibootmgr`、`rsync`，以及 `uuid` 開發標頭檔。
- `/lib/firmware` 中需有本機韌體（專案只在本機讀取，不會散布）：
  - `qcom/gen70500_gmu.bin`、`qcom/gen70500_sqe.fw`（GPU，來自 linux-firmware）
  - `qcom/x1e80100/LENOVO/83ED/`（GPU ZAP、ADSP、CDSP 等，來自發行版的 X1E 支援套件，或從 Windows 驅動程式擷取）
  - `ath12k/WCN7850/hw2.0/` 與 `qca/`（Wi-Fi / 藍牙，來自 linux-firmware）
- macOS **27.3（26C60）** UniversalMac IPSW。本專案實測的就是這個版本。可用 [blacktop/ipsw](https://github.com/blacktop/ipsw) 查詢下載網址：

```bash
ipsw download ipsw --macos --version 27.3 --urls
```

## 2. 備份與還原路徑

開始之前，先確認**至少有一個系統**能透過 Windows Boot Manager 或 Linux 開機程式正常開機，再備份 ESP、GPT 與 UEFI 開機項目：

```bash
git clone https://github.com/sqlsec/Snapdragon-Hackintosh.git ~/Snapdragon-Hackintosh
```

```bash
cd ~/Snapdragon-Hackintosh && sudo tools/backup-boot.sh
```

備份預設存放在 `~/boot-backups/<時間>/`，其中的 `RESTORE.md` 寫有還原指令。**請把整個目錄複製到另一台裝置。**

## 3. 為 macOS 分割磁碟

1. 若 Windows 啟用了 BitLocker，先**暫停 BitLocker**。接著在 Windows「磁碟管理」中壓縮 C 槽，騰出至少 100 GB 未配置空間。
2. 回到 Linux，確認未配置空間的位置：

```bash
sudo sgdisk -p /dev/nvme0n1
```

3. 在這段空間中依序新增兩個分割區：先建 APFS 分割區，緊接著建 **501 MiB** 的 iSC 分割區。iSC 分割區前 500 MiB 放 iBootSystemContainer，最後 1 MiB 保留給核心日誌環。兩個分割區必須相鄰，中間不能有其他分割區。以下範例給 APFS 100 GiB：

```bash
sudo sgdisk -n 0:0:+100G -t 0:7C3457EF-0000-11AA-AA11-00306543ECAC -c 0:"macOS" /dev/nvme0n1
```

```bash
sudo sgdisk -n 0:0:+501M -t 0:69646961-6700-11AA-AA11-00306543ECAC -c 0:"iSC" /dev/nvme0n1
```

4. 再看一次分割表，記下新分割區的編號（下文以 `pA` 代表 APFS 分割區，`pI` 代表 iSC 分割區）：

```bash
lsblk -o NAME,SIZE,PARTTYPENAME,PARTLABEL /dev/nvme0n1
```

> [!NOTE]
> 核心中的 NVMe 驅動程式只允許寫入**這兩個 Apple 分割區**，而且寫入範圍必須落在第 5 步算出的安全區間內。其他所有寫入（Windows、Linux、ESP、GPT）都會在驅動程式中被拒絕。

## 4. 準備工具鏈、核心快取與系統碟

核心編譯器、Kernel Collection 連結器與 IPSW 解包工具都來自 [macOS-DroidVM](https://github.com/Droid-VM/macOS-DroidVM)。本專案預設它位於 `~/Documents/Github/xnulinux-dvm`，若放在其他位置請設定 `DVM_DIR`。

```bash
git clone https://github.com/Droid-VM/macOS-DroidVM.git ~/Documents/Github/xnulinux-dvm
```

依照 DroidVM 儲存庫的 `REPO-LAYOUT.md` 依序完成以下步驟，並把 IPSW 設定改為 27.3（26C60）：

| 步驟 | DroidVM 指令 | 本專案用到的產物 |
| --- | --- | --- |
| 建置環境 | `scripts/setup-env.py toolchain`、`x12377`、`sources` | `toolchains/`、`out/x12377/`、`out/k27/xnu` |
| IPSW 輸入 | `scripts/product.py inputs` | `out/kc/kc27.bin`（Apple 核心快取）、`artifacts/<版本>/boot/kernel.macho.trustcache` |
| 系統碟 | `scripts/product.py disk <目錄>` | 一個 GPT 磁碟映像，內含 iSC 分割區與 APFS 容器 |

把系統碟映像寫入第 3 步建立的分割區（**寫入前務必再核對一次分割區編號**）：

```bash
sudo losetup -Pf --show macos-disk.img
```

假設上面輸出 `/dev/loop0`，映像中第 1 個分割區是 iSC，第 2 個是 APFS：

```bash
sudo dd if=/dev/loop0p2 of=/dev/nvme0n1pA bs=4M conv=fsync status=progress
```

```bash
sudo dd if=/dev/loop0p1 of=/dev/nvme0n1pI bs=4M conv=fsync status=progress
```

```bash
sudo losetup -d /dev/loop0
```

APFS 容器比分割區小沒有關係，第一次進入桌面後可以線上擴充（見第 8 步）。

## 5. 產生本機設定（序號與磁碟）

本機專屬的設定都放在 `config/machine.env`。這個檔案已列入 `.gitignore`，**不要提交，也不要分享給別人**。

**① 產生全新的序號、MLB、ECID 與 MAC 前綴**（隨機產生，格式合法，每台機器都不同）：

```bash
tools/gen-identity.py
```

**② 讀取磁碟配置**（唯讀）。腳本會算出安全寫入區間、日誌環位置與 APFS 容器 UUID：

```bash
sudo tools/detect-disk-layout.py /dev/nvme0n1 --write
```

**③ 填入 APFS 卷宗 UUID。** 在任一 macOS 環境（DroidVM 虛擬機、xnulinux，或掛載了此映像的 Mac）執行 `diskutil apfs list`：

- `X1E_ROOT_UUID`：`Macintosh HD`（Role: System）卷宗的 UUID
- `X1E_BOOT_UUID`：Data 卷宗所屬卷宗群組（Volume Group）的 UUID，也就是 `Preboot/` 底下那個目錄的名稱

打開 `config/machine.env`，確認 10 個欄位都已填好。

## 6. 建置開機程式與核心

```bash
tools/fetch-refs.sh
```

```bash
tools/build-unixnu-efi.sh
```

```bash
tools/stage1-kernel/prepare-tree.sh
```

```bash
tools/stage5-wifi/prepare-ath12k.sh
```

```bash
export X1E_MACOS_BUILD=custom
```

```bash
tools/stage1-kc/build-kc-x1e.sh
```

- `fetch-refs.sh` 淺層複製 UniXNU、DarwinBoot、Ath12kWifi 等參考儲存庫，放到 `refs/`。
- `build-unixnu-efi.sh` 產生 `build/efi/UniXNU.efi` 與 `DarwinBoot.efi`。
- `prepare-tree.sh` 把 `patches/xnu-x1e/` 套用到 DroidVM 的 k27 核心樹。
- `prepare-ath12k.sh` 複製 UniXNU/Ath12kWifi 的固定提交 `61c3fac`，套用 [Ath12kWifi-x1e-overlay.patch](../../patches/drivers/Ath12kWifi-x1e-overlay.patch)（AWDL / AirDrop 引擎與 WCN7850 資料路徑修正），再下載鎖定版本的 Linux、wpa_supplicant 原始碼，產生 `build/ath12k/src`。Wi-Fi 驅動 X1EWifi 與 wpa_supplicant 都由此編譯。
- `build-kc-x1e.sh` 編譯核心與所有原生 kext，再與 Apple kext 連結成 `build/efi/kc-x1e.macho`，同時產生 `.adt`（裝置樹，含你的序號）與 `.gpuaddon`（Wi-Fi / 藍牙韌體包）。
- `X1E_MACOS_BUILD=custom` 會略過維護者機器上的信任快取校驗。把 DroidVM 產生的信任快取複製過來：

```bash
cp ~/Documents/Github/xnulinux-dvm/artifacts/27.3/boot/kernel.macho.trustcache build/efi/kc-x1e.macho.trustcache
```

> 建置腳本偵測到 hosted `xnu.ko` 正在執行時會拒絕編譯，避免宿主機當機。

## 7. 部署並開機

```bash
sudo tools/deploy-esp.sh
```

腳本會：

1. 備份 ESP 上既有的 `EFI/UniXNU/`；
2. 複製 `UniXNU.efi`、`DarwinBoot.efi`、`kc-x1e.macho*` 與 [config/unixnu.toml](../../config/unixnu.toml)，並逐一校驗 SHA-256；
3. 用 `efibootmgr --create-only` 新增「UniXNU (macOS)」開機項目（**不會加入 BootOrder**），再設定一次性的 `BootNext`。

重新開機後進入 UniXNU 選單：

- **第一次開機請選 `macOS 27 (safe …)`**：使用 CPU 繪圖，60 Hz，驅動程式最少。
- 進入桌面並裝好 GPU 外掛後，再改用預設的 `macOS 27 (90 Hz, native GPU)`。

第一次開機會輸出大量詳細日誌，這是正常現象。想再次進入 macOS 時，在 Linux 中重新執行 `sudo efibootmgr --bootnext <編號>`，或在韌體開機選單（開機時按 F12）選擇「UniXNU (macOS)」。

## 8. 進入桌面後的設定

| 項目 | 做法 |
| --- | --- |
| **APFS 擴充** | 在開機參數中暫時加入 `x1e-apfs-grow=1`，開機一次，容器就會擴充至整個分割區 |
| **GPU 加速** | 在 Mac 上先執行一次 `MAC_HOST=<你的 Mac> tools/stage4-native-metal/prepare-sources-on-mac.sh`（取得 NativeMetal `f884d7e` 與 Mesa `85fda3b`，套用 `v59` 修補並編譯 Mesa），再執行 `MAC_HOST=<你的 Mac> tools/stage4-native-metal/build-bundle-on-mac.sh` 產生 `NativeAdrenoMetalV2.bundle`，再執行 `TARGET=user@<Yoga 的 IP> tools/macos/install-native-metal.sh` 安裝 |
| **外接顯示器 / 觸控螢幕** | 在 Mac 上執行 `clang -O2 -arch arm64 -o x1e-dp0d tools/stage1-kc/native-display/x1e-dp0d.c`，把 `x1e-dp0d` 與 `x1e-display-ready.sh` 複製到 Yoga 的 `/usr/local/libexec/`，把 `org.x1e.dp0.plist`、`org.x1e.display-ready.plist` 複製到 `/Library/LaunchDaemons/`（擁有者 `root:wheel`），再從開機選單選 `macOS 27 (90 Hz, native GPU, USB-C displays)`。3 個 USB-C 埠都能接 DP 顯示器，帶觸控的顯示器一條線即可 |
| **Wi-Fi** | 在 Yoga 的終端機執行 `sysctl -b debug.x1e_wifi_install > /tmp/i.sh && sudo sh /tmp/i.sh`，然後在選單列選擇網路 |
| **音訊 / 感測器韌體** | 把 `/lib/firmware/qcom/x1e80100/LENOVO/83ED/` 複製到 macOS 的 `/private/var/firmware/qcom/x1e80100/LENOVO/83ED/` |
| **音訊 HAL / 影片硬體加速** | 在 Mac 上分別執行 `tools/stage1-kc/native-audio/hal/build-hal-on-mac.sh` 與 `tools/stage1-kc/native-video/daemon/build-daemon-on-mac.sh` |

## 9. 還原與疑難排解

- **macOS 卡住或黑畫面**：長按電源鍵關機，再開機就會依原本的 BootOrder 回到 Windows 或 Linux。
- **查看上一次開機的核心日誌**：macOS 的驅動程式會把日誌寫到 iSC 分割區尾端的 512 KiB 環狀緩衝區。回到 Linux 後執行：

```bash
sudo tools/fetch-xnu-log.sh
```

- **開機項目亂掉了**：依備份中 `RESTORE.md` 的說明還原 ESP 與開機項目。
- **只想移除 macOS**：刪除 ESP 上的 `EFI/UniXNU/`，用 `efibootmgr -b <編號> -B` 刪除 UniXNU 開機項目，再刪除 APFS 與 iSC 兩個分割區。

回報 Issue 時請附上 `fetch-xnu-log.sh` 的輸出與你的 macOS 版本，**並刪除其中的序號與 UUID**。
