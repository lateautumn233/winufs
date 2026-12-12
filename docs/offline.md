# 離線映像與跨重啟日誌

[主計畫](plan.md) · [進度](progress.md) · [問題 I12–I14](issues.md) · [儲存權限](storage.md)

## Windows 開發機

| 項目 | 設定 |
|---|---|
| 登入帳號與主機 | `user@debug-host` |
| Windows 工作目錄 | `D:\winufs` |
| Linux 專案目錄 | `~/Project/winufs` |

Windows 開發機可用於 ARM64 驅動建置、簽章打包及 WIM、VHDX 離線維護。首次使用前核對工作目錄、原始碼版本、MSVC、WDK、SDK、DISM 和掛載權限。臨時密碼另行管理，不寫入專案或建置日誌。

## 映像分工

| 目標 | 離線準備 | 啟動後預期 |
|---|---|---|
| P0 救援 WIM | 保留獨立副本，排除 storufs，不注入 winufs | RAM WinPE 可操作，無 UFS miniport 接管 |
| P1–P4 測試 WIM | 從已驗證的 P0 副本建立，按階段注入簽章包與測試工具 | winufs 唯一綁定，按階段限制 I/O |
| P4–P5 VHDX | 單獨維護其中的 Windows 系統卷、ESP 和 BCD | 啟動期儲存驅動在系統卷掛載前就緒 |

## P0 從 Android 暫存到 AuxOS RAM

**不得建立、改寫、修復或調整 Android 任何分割區表。** 下列 GPT 和 ESP 僅存在於開發機製作的普通映像檔。手機上不對實體裝置執行分割或格式化。

1. 在 Windows 工作副本中複製 BYDJ ISO 的 EFI、BCD 與 SDI，將同套件另附的 `boot\BOOT\boot.wim` 放在 `media\sources\boot.wim`。用 [prepare-p0.ps1](../scripts/prepare-p0.ps1) 配置救援副本，與 [p0-start.cmd](../scripts/p0-start.cmd) 放在一起。此腳本僅停用內建 storufs，適用於 I12 隔離調試。
2. Linux 端執行 `scripts/make-p0-disk.sh out/p0/media out/p0/rescue.img`。使用新的輸出檔名，驗證 FAT、GPT 並比對 EFI、BCD、SDI、WIM。另存主機 SHA-256。
3. Android 運行時透過 ADB 傳入暫存檔，在既有 userdata 的 `/data/winufs` 下新建受限普通檔案，核對 SHA-256 後發布為 `rescue.img`。勿跨加密目錄直接搬移 inode。Android 完成同步後才進入 kexec。大型映像不併入 initrd，現有載入器要求單一連續區塊。
4. AuxOS 確認唯讀掛載和 CE 鎖定後，將 `/android-data/winufs/rescue.img` 完整複製到容量足夠的 tmpfs。核對 RAM 副本長度與主機 SHA-256，關閉來源檔案。掛載不可用或 I15 未確認時，可改用下方 ADB 流程。摘要不一致必須停止。
5. 僅對 RAM 副本使用 `losetup -r`，依回傳裝置及 GPT 辨識 ESP。確認 EFI Block I/O 來自該 RAM 磁碟，啟動 `EFI/Boot/bootaa64.efi`。在交接前核對 UFS 請求已排空且無殘留 DMA。回收 RAM 時需保護仍被載入器使用的頁面。

### RAM 複製工具

Linux 主機執行 `scripts/build-p0-copy.sh --test`，使用 Warsaw 建置的 libc、libauxinstall 與 Monocypher。主機測試需要 `out/p0/rescue.img` 和足夠的 /dev/shm 空間。輸出 `out/p0/p0-initramfs.cpio` 為原 initramfs 附加工具，未包含救援磁碟。

從 userdata 讀取時需先確認 I15 韌體條件和唯讀掛載。於 tmpfs 建立僅 root 可用的空目錄後，以下為本次映像的預定操作，尚未實機執行。

```sh
/p0-copy /android-data/winufs/rescue.img /tmp/winufs-p0 7a558e2f2f104f4337586a819445d619e1d285323830e4d59a1b949f59951e0e
```

只在回傳成功時使用 RAM 檔案。重新封裝會改變 GPT 識別及映像摘要，須以開發機新產物更新預期值。工具不執行分割、格式化、掛載或 kexec。

### AuxOS ADB 直傳 RAM

1. 在 Linux 主機執行 `scripts/build-warsaw-p0.sh /path/to/adbkey.pub`。傳入 USB 直連開發機的 ADB 公鑰，勿複製私鑰。需要本機 `~/kexec`、已初始化的依賴和對應的 kexec-lkm 產物。腳本在全新 `out/warsaw` 中套用補丁並建置 `build-p0`，不執行 kexec。
2. 切換前確認實機授權及 DroidVM 已停止。使用 Warsaw 唯讀 UFS 設定，保留 Gunyah watchdog 接管。Windows 直連 AuxiliaryOS USB 時保留本機 ADB，避免經 USBIP 重新綁定。先核對機型、序號及可用 RAM，至少預留兩份鏡像與 EFI 執行空間。
   第四次測試的 Linux 載入參數如下。此命令僅載入，切換仍須另外核實授權、DroidVM 停止狀態、記憶體掃描、SMMU 和 mtdoops。低碎片配置捨棄部分可用 RAM，實際容量隨 Android 狀態改變。

   ```sh
   AUXBUILD=build-p0 RECLAIM=0 MODARGS="wdt_bite_ms=40000 full_mem_min_pages=8192" PANIC=10 AUXARGS="arm_smmu.handoff=1 efi_trace_errors" out/warsaw/scripts/kexec-run.sh auxos
   ```

3. 在 Windows 開發機的 `D:\winufs\p0` 執行以下命令。腳本核對主機摘要、AuxOS 身分、root 和 tmpfs，傳送到獨立私有目錄，回讀驗證後只建立唯讀 loop。

```powershell
.\stage-p0-ram.ps1 -Serial PHONE-SERIAL -Image .\rescue-7a558e2f.img -Sha256 7a558e2f2f104f4337586a819445d619e1d285323830e4d59a1b949f59951e0e
```

若 AuxOS 出現 `initrd is outside available memory`，先確認 ADB 已授權。可從同一份建置複製 `out/p0/p0-copy` 到 Windows 開發目錄，核對工具摘要後加上 `-CopyTool .\p0-copy`。工具只放在該輪私有 tmpfs 目錄。

4. 依輸出的實際名稱確認整顆 loop 和 ESP 的 RO 均為 1。以下僅為首次實測的裝置及 Runtime 編號。逐步核對，不使用預設 Runtime，禁止代入實體 UFS 裝置。

```sh
mkdir -p /mnt/esp
mount -t vfat -o ro /dev/loop01 /mnt/esp
ls /mnt/esp/EFI/Boot
efi create --pages 4096 --execution native --handoff kexec --boot-disk loop0
efi info 2
efi run --runtime 2 /mnt/esp/EFI/Boot/bootaa64.efi
```

手機 USB 在交接時可能消失。AuxOS 的 `watchdog_handoff_stop` 也會停止監看計時器，需預留實體電源鍵恢復手段。Android 恢復後唯讀擷取 `/data/vendor/diag/last_kmsg` 和 `last_hyplog`，確認識別碼、時間和本次 EFI 映射吻合。USB 斷開不足以證明 Windows 啟動。

### 僅供 P0 一次性交接診斷

使用獨立的新建置目錄，執行 `P0_PROBE=1 scripts/build-warsaw-p0.sh /path/to/adbkey.pub`，改選 `AUXBUILD=build-probe`。僅在同意中斷 Android 並自動重啟的單次測試中，於上述 AUXARGS 附加 `p0_watchdog_run=<唯一非零十進位 uint32>`。未指定編號時維持正常停止看門狗的行為。

[KDNET USB 偵錯](kdnet.md)使用獨立的 WinPE 副本。診斷版指定非零編號時，Gunyah 看門狗設定為 30 秒。若使用 USB debug yield，交出 USB 後 95 秒仍在 AuxOS 時，監控執行緒將停止餵狗。在指定 RAM loop 的 EFI kexec commit 階段會最後餵狗一次。即使 Windows 正常啟動，也可能被重置。**禁止用於持久化或可寫磁碟測試。**

Android 恢復後，在主機私有目錄保存本次轉存，使用 `python3 scripts/check-p0-log.py <編號> <last_kmsg 路徑>`。工具只讀取最後一次 kexec 之後的對應標記，匹配成功只代表本次 USB 交接請求或 EFI commit 有紀錄。核對後續各行，勿從檔案修改時間或舊看門狗紀錄推斷啟動結果。

## 開發主機離線製作

1. 保留原始映像和上一份可啟動的救援映像。用 DISM 查詢 WIM 索引，按實際啟動項掛載所有會使用的索引。VHDX 掛載後按分割區識別確認 Windows 目錄。不要假定索引或磁碟機代號固定。
2. **先移除內建 storufs，避免與 winufs 衝突。** 以 DISM 的 `/Get-Drivers /All`、INF、離線 SYSTEM 的服務項和硬體 ID 核對實際套件。可移除的第三方版本依已發佈的 OEM INF 使用 `/Remove-Driver`。內建套件不支援以此命令移除，優先選用可在映像製作階段排除此元件的基底。保留 `storport.sys`、`disk.sys` 和共用儲存元件，禁止直接刪除 DriverStore 內的單一檔案。
3. 若內建套件無法移除，記錄版本及原因。僅供隔離調試的副本可在離線 SYSTEM 的有效 ControlSet 停用對應服務，核對 StartOverride 與開機服務設定，並確認沒有搶佔裝置節點。標記「僅停用」，I12 保持開放。無法排除綁定衝突時退回救援入口，停止 UFS 測試。
4. 測試 WIM 與 VHDX 各自以 DISM `/Add-Driver` 注入適用的 ARM64 INF、CAT、SYS 完整簽章套件，核對信任鏈與版本。依各驅動安裝方式配置 winf2fs 和 f2fsvd 的服務、啟動群組及相依性。VHDX 必須能在系統卷掛載前載入整條儲存路徑。
5. WinPE 將工具和測試清單放進 WIM，透過 Startnet.cmd 保留 wpeinit 並自動執行對應階段。可將完整套件另存於 `X:\Drivers` 供 drvload 臨時診斷。RAM 內變更重啟後消失，不能依賴 EFI RAM 磁碟在 Windows 接管後仍可見。
6. 提交並卸載映像，重新唯讀掛載核對套件、服務和啟動檔案。記錄映像雜湊、WIM 索引、驅動版本及 storufs 處置結果。Android 還在運行時透過 ADB 傳入 RAM 啟動所需檔案並核對雜湊。更新或重製映像後重新檢查。

## 無人值守驗收與回收

- AuxOS 產生本次識別碼，記錄交接前最後階段。Windows 早期記錄器與 WinPE 自動測試依序回報啟動、PnP 綁定、實際載入模組、測試結果及結束標記。若未進入 WinPE，依最後有效階段定位，不能視作成功。
- 首選在平台保留且兩端均排除分配的 RAM 區域保存有界日誌。先驗證韌體、AuxOS、Windows 與 Android 對該區的保留和可見性，避免覆蓋既有 ramoops。記錄識別碼、序號、長度和校驗值。不得記錄 PIN、金鑰或檔案明文。
- 暖重啟返回 Android 後透過 ADB 取回紀錄，核對識別碼和校驗值，分別驗證正常完成與提前中斷。冷斷電不保證 RAM 留存。若平台清空 RAM，保留 I14，另驗證可用的外部串口或 EMS 擷取。僅有 AuxOS 日誌無法證明 Windows 已接管。
- 核對控制器裝置堆疊、載入服務、驅動版本和 SetupAPI 安裝紀錄。即使 storufs 未載入，也要確認目標控制器已由預期驅動正確接管。P0 救援映像例外，應無 UFS 綁定。
