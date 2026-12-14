# 跑分與最佳化

[简体中文](../zh-CN/benchmarks.md) · **繁體中文** · [English](../en/benchmarks.md)

本頁記錄目前的效能水準、主要最佳化帶來的提升，以及**統一的測試方法**。提交 PR 時必須依此方法量測，並附上前後對比（見 [CONTRIBUTING.zh-TW.md](../../CONTRIBUTING.zh-TW.md)）。

## 歷史最高成績（截至 2026-12-14，macOS 27.3 26C60）

測試機：Lenovo Yoga Slim 7x 83ED，X1E-78-100，32 GB LPDDR5X-8448，接交流電源，90 Hz。

### Geekbench 7.1

| 項目 | macOS（本專案） | Windows 11 同機 | Linux 同機 |
| --- | ---: | ---: | ---: |
| CPU 單核 | **2,219** | 2,119 | — |
| CPU 多核 | **16,025** | 14,967 | 12,404 |
| GPU Metal | **20,619** | — | — |
| GPU OpenCL | **15,427** | 15,910 | — |

CPU 兩項取自 2026-12-12，GPU 兩項取自 2026-12-14 的 NativeAdrenoMetalV2 `v59`（各跑 1 輪，0 項校驗失敗）。同輪 `v59` 長時間壓測後熱態下 CPU 為 2,163 / 15,619，可作為熱態參考。OpenCL 已達同機 Win11 高通官方驅動的 97.0%。Metal 沒有能直接對應的 Windows 項目，以同一 GPU 在 Win11 上的 Geekbench GPU 中位數 15,905 換算，約為其 1.3 倍。

### 微基準與流暢度

| 指標 | 結果 | 參照 |
| --- | ---: | --- |
| GPU 顯示記憶體頻寬（`BENCH_BW_VEC4`） | **97.05 GB/s** | 同機 Linux Mesa 74.69 GB/s |
| CPU 記憶體頻寬 | **115.2 GB/s** | 與 Win11 持平 |
| GPU SGEMM 1024 | **~97 GFLOPS** | — |
| Safari 毛玻璃視窗拖曳（90 Hz） | **平均 90.02 FPS**，1% low 87.58 FPS，>16 ms 影格 0% | 滿幀 90 FPS |
| 同時冷啟動地圖與照片時拖曳視窗 | **平均 86.35 FPS** | — |
| 像素回歸 `pixel_regression` | **21/21 通過** | 以 Apple M1 Max 的繪製結果為基準 |

## 主要最佳化歷程

| 最佳化 | 前 | 後 | 提升 |
| --- | ---: | ---: | ---: |
| CPU 依叢集調頻 + TSENS 溫控 + 記憶體延遲調校（多核） | 13,242 | 16,025 | +21% |
| CPU 單核 | 2,042 | 2,219 | +8.7% |
| 原生 Adreno Metal（取代 CPU 軟體繪圖）+ GMU 頻寬投票 + GPU LLCC + SMMU ACTLR | Metal 4,641 | 13,226 | +185% |
| 修正 GMU LPDDR5x-8448 頻寬投票 | GPU 頻寬 49.72 GB/s | 81.31 GB/s | +63.5% |
| CPUCP SCMI MEMLAT 解除記憶體頻寬牆 | CPU 頻寬 48.4 GB/s | 115.2 GB/s | +138% |
| 同上（GPU 端效益） | GPU 頻寬 81.31 GB/s | 97.05 GB/s | +19% |
| NativeAdrenoMetalV2 編譯器與執行階段（`v31`–`v59`：結構化控制流、原生 8 位元存取、迴圈強度削減、UBO 除法特化、大區塊記憶體池、唯讀紋理迴圈展開） | Metal 13,226 | 20,619 | +55.9% |
| 同上（OpenCL） | OpenCL 10,212 | 15,427 | +51.1% |
| 顯示提交路徑與 CoreAnimation 節拍最佳化 | 冷啟動地圖時拖曳視窗掉幀 | 掉幀減少 70% | — |

## 測試方法

### 基本要求

1. 接交流電源，電量 > 80%，更新率 90 Hz，使用預設的 `macOS 27 (90 Hz, native GPU)` 開機項目。
2. 開機進入桌面後**等待 5 分鐘**，讓 Spotlight 索引等背景工作先跑完。只保留終端機，關閉其他 App。
3. 每個項目**至少跑 3 次，取中位數**。註明機型、記憶體、macOS 版本，以及本次改動的提交編號。
4. 前後兩組資料必須在**同一台機器、同一套條件**下取得：先測改動前（`main`），再測改動後（你的分支）。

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

附上 Geekbench Browser 的結果連結。

### 一鍵測試套件

在 Linux 開發機上透過 SSH 執行完整套件（系統資訊、GPU 微基準、HiDPI 模式、Safari 拖曳視窗、選用 Geekbench）。目標機需開啟「遠端登入」，並允許 `sudo -n sysctl`：

```bash
X1E_LAB_KEY=~/.ssh/id_ed25519 tools/perf-suite/run-full-benchmark.sh results/my-change --target user@yoga.local --with-gb7
```

輸出目錄中的 `sysinfo.txt`、`microbench-*.txt` 與拖曳視窗 JSON 就是 PR 需要附上的原始資料。

### 流暢度（影格節拍）

- `tools/frame-pacing/`：在瀏覽器中量測影格間隔（`frame-pacing.html`）並產生報告（`report.py`）。
- `tools/perf-suite/ui_smoothness_6layer.py`：從輸入、合成到顯示，逐層統計 p50 / p95 / p99。
- 主要看**平均 FPS、1% low、超過 16 ms 的影格比例**。90 Hz 下每個影格的預算是 11.11 ms。

### 正確性

改動涉及 GPU 或顯示時，必須同時執行 `tools/stage4-native-metal/probes/pixel_regression.m`，結果須為 21/21 通過。只提升跑分卻破壞繪製正確性的 PR 不會被接受。
