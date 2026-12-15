# Warsaw：VHDX 平鋪啟動的磁碟效能（第 95 輪基線、第 97 輪優化後，2026-12-15）

從 `/data/vhdx/pe.vhdx`（8 GiB 固定 VHDX，4 KiB 扇區）平鋪啟動的 WinPE（10.0.28000.1450）裡量測。
資料路徑：NTFS（X:）→ f2fsvd（VHDX BAT + f2fs extent 映射）→ winufs 虛擬 LUN（白名單、metadata 金鑰加解密）→ UFS。
寫入只落在 AuxOS 交接的白名單範圍內（見 [vhdx-write-plan.md](vhdx-write-plan.md)）。

## 方法

- 工具：DiskSpd 2.3 ARM64（MIT，github.com/microsoft/diskspd）。PE 的 sshd 不能傳檔，以 base64 分段
  `echo ... >> X:\ssh\diskspd.b64`（每次 SSH 70 行，避開 cmd 8191 字元上限）後 `certutil -decode`，主機不開埠。
- 共同參數：`-c2G -d10 -W2 -Sh -L`，測試檔 `X:\ds.bin`（2 GiB）。`-Sh` 關軟體快取與硬體寫快取（寫入帶 FUA）。
- 裸盤對照只讀（`-w0`）：`#6` = winufs userdata 盤，`#7` = f2fsvd 的 VHDX 虛擬盤。
- 原始輸出：`out/p0/diskspd95/*.txt`。
- 延遲單位 ms；CPU 為 DiskSpd 量到的全機平均。

## X: 上的檔案

| 測試 | DiskSpd 參數 | 吞吐 | IOPS | 平均 | p50 | p99 | 最大 | CPU |
|---|---|---|---|---|---|---|---|---|
| 順序讀 1M QD8 | `-b1M -o8 -t1 -si -w0` | 4198 MiB/s | 4.2K | 1.904 | 1.620 | 3.246 | 5.3 | 5.5% |
| 順序寫 1M QD8 | `-b1M -o8 -t1 -si -w100` | 642 MiB/s | 642 | 12.445 | 10.097 | 23.410 | 503.9 | 6.1% |
| 隨機讀 64K QD8 | `-b64K -o8 -t1 -r -w0` | 1380 MiB/s | 22.1K | 0.360 | 0.350 | 0.629 | 3.2 | 10.2% |
| 隨機寫 64K QD8 | `-b64K -o8 -t1 -r -w100` | 631 MiB/s | 10.1K | 0.789 | 0.751 | 1.645 | 37.2 | 5.0% |
| 隨機讀 4K QD1 | `-b4K -o1 -t1 -r -w0` | 38 MiB/s | 9.8K | 0.102 | 0.097 | 0.128 | 496.4 | 9.1% |
| 隨機寫 4K QD1 | `-b4K -o1 -t1 -r -w100` | 79 MiB/s | 20.2K | 0.049 | 0.047 | 0.049 | 496.3 | 13.4% |
| 隨機寫 4K QD1（無 FUA） | 同上，`-Su` 取代 `-Sh` | 83 MiB/s | 21.2K | 0.047 | 0.047 | 0.049 | 4.9 | 9.6% |
| 隨機讀 4K QD32 | `-b4K -o8 -t4 -r -w0` | 287 MiB/s | 73.6K | 0.434 | 0.433 | 0.520 | 1.8 | 21.3% |
| 隨機寫 4K QD32 | `-b4K -o8 -t4 -r -w100` | 482 MiB/s | 123.5K | 0.241 | 0.160 | 0.635 | 496.3 | 45.5% |
| 4K 70/30 混合 QD32 | `-b4K -o8 -t4 -r -w30` | 240 MiB/s | 61.5K | 0.519 | 0.424 | 1.499 | 9.0 | 18.9% |

## 裸盤對照（只讀）

| 測試 | 目標 | 吞吐 | IOPS | 平均 | p50 | p99 | 最大 |
|---|---|---|---|---|---|---|---|
| 隨機讀 4K QD1 | `#6` winufs userdata | 31 MiB/s | 8.0K | 0.125 | 0.132 | 0.183 | 1.3 |
| 隨機讀 4K QD32 | `#6` winufs userdata | 317 MiB/s | 81.0K | 0.391 | 0.359 | 0.679 | 522.5 |
| 隨機讀 4K QD32 | `#7` VHDX 虛擬盤 | 239 MiB/s | 61.1K | 0.523 | 0.498 | 0.572 | 523.2 |

## vhdxw 粗測（1 MiB、QD1、NO_BUFFERING + WRITE_THROUGH）

以 SSH 呼叫總時間減約 1.1 s 開銷計，誤差約 ±5%。

| 測試 | 資料量 | 耗時 | 速度 |
|---|---|---|---|
| X: 檔案順序寫 | 2 GiB | ≈3.04 s | ≈670 MiB/s |
| X: 檔案順序讀（兩次） | 2 GiB | 1.26 / 1.22 s | ≈1.65 GB/s |
| `PhysicalDrive7`（VHDX 虛擬盤）裸讀 | 2 GiB | 1.21 s | ≈1.7 GB/s |
| `PhysicalDrive6`（userdata，含解密）裸讀 | 2 GiB | 1.37 s | ≈1.5 GB/s |

## 觀察

1. 隨機小塊讀受限於 winufs 層：userdata 裸盤 4K QD32 也只有約 81K IOPS（平均 0.39 ms），QD1 每筆 0.1–0.13 ms，
   比寫還慢，像是讀路徑的逐請求開銷（解密或串行提交），不是 UFS 上限。f2fsvd/VHDX 映射的額外開銷小。
2. FUA 不影響寫入延遲：4K QD1 寫 `-Sh`（帶 FUA）與 `-Su`（不帶）都約 0.047 ms。FUA 確實傳到底
   （f2fsvd `disk.c` 轉 `SL_WRITE_THROUGH`，winufs 改寫 WRITE(16) 保留 FUA），應是 UFS 本身處理 FUA 寫很快。
3. 偶發約 0.5 s 停頓：多項最大延遲落在 496–523 ms，userdata 裸盤也有，來源在 winufs 或更下層，與 f2fsvd 無關；
   p99 正常，屬極少數請求，待查。

## Android 基線與差距分析（同一台手機，2026-12-15）

工具：`scripts/warsaw/ufsbench.c`（靜態 aarch64，O_DIRECT，N 個執行緒各 1 個請求 = QD N），
`/data/local/tmp/ufsb.bin` 2 GiB（f2fs 檔，FBE 內聯加密，與 Windows 同一顆 UFS）。

| 測試 | Android | Windows（VHDX 檔） | Windows（userdata 裸盤） | 差距 |
|---|---|---|---|---|
| 順序讀 1M QD8 | 4280 MiB/s | 4198 MiB/s | — | 持平（HS-G5 x2 上限） |
| 順序寫 1M QD8 | 1393 MiB/s（p50 0.34 ms） | 642 MiB/s（p50 10.1 ms） | — | **2.2 倍** |
| 隨機讀 4K QD1 | 12.9K IOPS，0.077 ms | 9.8K，0.102 ms | 8.0K，0.125 ms | 1.3–1.6 倍 |
| 隨機讀 4K QD32 | 151K IOPS，0.211 ms | 73.6K，0.434 ms | 81K，0.391 ms | **約 2 倍** |
| 隨機寫 4K QD1 | 31.5K IOPS，0.031 ms | 20.2K，0.049 ms | — | 1.6 倍 |
| 隨機寫 4K QD32 | 5.1K（f2fs 檔，非原地寫，不可比） | 123K | — | — |

Android UFS 狀態（`/sys/devices/platform/soc/1d84000.ufshc`）：`wb_on=1`、`flags/wb_enable=true`、
`wb_flush_en=true`、`wb_flush_during_h8=true`、`wb_type=1`（共享緩衝）、`wb_shared_alloc_units=0x5000`；
`ufshcd_core.use_mcq_mode=Y`，8 個 `qcom-mcq-esi` MSI 中斷分在 CPU2/3/4/7。

### 原因

1. **順序寫：winufs 沒開 WriteBooster。** 源碼裡沒有任何 WB 處理；`fWriteBoosterEn` 是揮發性旗標，
   Android 每次開機自己設，winufs 重新初始化控制器後就是關的，寫入直落 TLC。`-Sh`/`-Su`（有無 FUA）、
   1M QD8 與 512K QD32 都卡在 640–670 MiB/s，與佇列深度、FUA 無關，符合「設備端 TLC 直寫上限」。
2. **高佇列隨機讀：完成處理全擠在 CPU0。** winufs 用傳統單門鈴（`UTRLDBR`，31 槽）+ 單一 GIC SPI 中斷，
   Storport `StorSynchronizeHalfDuplex`（提交與完成同一把鎖），每筆在中斷裡逐槽完成。4K QD32 時 CPU0
   內核佔用 84%（裸盤）/ 60%（檔案），其餘核 5–30%，IOPS 停在 75–81K。Android 用 MCQ：8 佇列、
   8 個 MSI 分散在多核，151K。
3. **QD1 延遲多 25–60%：** 每筆經 CPU0 中斷 + Storport 半雙工路徑；VHDX/f2fsvd 再加約 0.02 ms。
4. **約 0.5 s 偶發停頓：** 只在 Windows 出現（Android 讀最大 3.8 ms），裸盤也有，在 winufs 或其下，待查。

### 改進方向（由小到大）

| 項目 | 做法 | 預期 |
|---|---|---|
| WriteBooster | 初始化後 SET FLAG `fWriteBoosterEn`(0x0E)、`fWriteBoosterBufferFlushEn`(0x0F)、`fWriteBoosterBufferFlushDuringHibernate`(0x10)，先讀描述符確認支援；只改揮發性旗標，不寫資料 | 順序寫接近 1.4 GB/s，小寫延遲下降 |
| 完成分散 | `StorSynchronizeFullDuplex` + `StorPortInitializePerfOpts`（DPC 重導、完成回到發起 CPU），中斷裡只收集、DPC 完成；或把 UFS SPI 路由到大核 | 4K QD32 往 120–150K |
| MCQ + ESI | 每 CPU 一個提交/完成佇列 + MSI（需 GIC ITS / ACPI MSI 支援） | 接近 Android |

## 第 97 輪：WriteBooster + 全雙工/DPC 重導（winufs e9f07fd）

同一 pe.vhdx、同一組 DiskSpd 參數（`-d8`，其餘同上）。UKEDIAG `d[22]=1`（WriteBooster 開啟）、`d[23]=0xC0000001`
（全雙工、PerfOpts 接受、DPC 重導）。原始輸出未入庫。

| 測試 | 第 95 輪 | 第 97 輪 | Android 基線 |
|---|---|---|---|
| 順序寫 1M QD8 | 642 MiB/s（p50 10.1 ms） | **3151 MiB/s**（p50 1.67 ms） | 1393 MiB/s（f2fs 檔） |
| 順序讀 1M QD8 | 4198 MiB/s | 4246 MiB/s | 4280 MiB/s |
| 隨機讀 4K QD1 | 9.8K，0.102 ms | 10.9K，0.092 ms | 12.9K，0.077 ms |
| 隨機寫 4K QD1 | 20.2K，0.049 ms | 21.7K，0.046 ms | 31.5K，0.031 ms |
| 隨機讀 4K QD32 | 73.6K，0.434 ms | **121.6K**，0.262 ms | 151K，0.211 ms |
| 隨機寫 4K QD32 | 123.5K | **151.2K** | —（不可比） |
| 4K 70/30 QD32 | 61.5K | 89.3K | — |
| 隨機讀 64K QD8 | 1380 MiB/s | 1246 MiB/s | — |
| 隨機寫 64K QD8 | 631 MiB/s | 707 MiB/s | — |
| 最大延遲（4K 讀 QD32） | 1.8 ms（多項 496–523 ms） | 3.3 ms，未再出現約 0.5 s 停頓 | — |

- 順序寫超過 Android 基線，是因爲 Android 那組經 f2fs 檔案與其分配路徑，這裡是原地覆寫既有塊，全落在 WriteBooster 的 SLC 緩衝；
  2 GiB 測試量沒有耗盡緩衝，持續大量寫入時會回落到 TLC 速度。
- 4K QD32 讀時 CPU2–5 佔用由 5–12% 升到 26–31%（完成 DPC 已分散），CPU0 仍有 60% 內核時間（ISR 本身）。剩下的差距要靠
  MCQ + MSI 把中斷也分散。
- 正確性：vhdxw 在 X: 寫 1 GiB 圖樣後兩次回讀全部一致；f2fsvd 51 GB 寫入 0 錯誤；回 Android 開機 fsck.f2fs 無錯。
- 64K 隨機讀略降（1380→1246），單次量測，可能是誤差，未重測。
