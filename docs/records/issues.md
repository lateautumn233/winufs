# 開放問題

[主計畫](../plan.md) · [進度](progress.md) · [儲存設計](../storage.md)

## 第 23 輪 EFI 提前重設（I01）

第 23 輪的 `EFI_SVC_RESET_SYSTEM` 記錄顯示 EFI 呼叫了重設服務，但尚未取得錯誤碼。第 24 至 27 輪均沒有 ResetSystem 或 ExitBootServices 記錄。第 27 輪最後一筆 EFI service trap 是已返回的 service 132（provider method），caller LR `0x9361db980`，ELR `0x936141030`，loaded-image base `0x936188000`，對應 RVA `0x53980`。IDA 將其定位在 `bootaa64.efi` 的 `EfiPrintfArgList`，是 Console Output 間接呼叫返回位置；後續程式會呼叫 `BlpArchSwitchContext(0)`，必要時進入涉及 EL 層級與頁表暫存器切換的 `ArchSwitchContext`。約 94 秒沒有新 trap，但尚無證據確認轉換路徑是停滯點。第 27 輪日誌在 `~/kexec/tmp/auxlog-1213-220312/last_kmsg`。Windows 接管仍未證實。第 20 輪與第 23 輪 AuxOS 可用記憶體分別為 8.46 和 4.57 GiB，尚無分配失敗證據。`warsaw_kdnet_phy_clear=1` 仍需以新 run ID 確認 EFI fixup 和交接後 PHY 狀態。

歷史探針已通過，常駐掛載另行驗證。以下問題集中於 Windows 接管和持久化，未觀察到的風險不記作實機故障。

| 編號 | 影響 | 待確認事項 | 關閉條件 |
|---|---|---|---|
| I01 | P0 | Warsaw 的 EFI 記憶體、ACPI、中斷和 ExitBootServices 是否可穩定啟動 RAM WinPE | 無 winufs 和不載入試驗驅動時可重複進入 WinPE |
| I02 | P1 | 暫定 ACPI ID、403 MHz 時鐘、PHY、SMMU、DMA 和傳統佇列是否符合實機 | Windows 唯讀 UFS 通過枚舉、壓力、重置和拒絕寫入測試 |
| I03 | P2 | AuxOS 結束、Windows HCE 重置後如何重建 ICE 和 fscrypt 讀取上下文 | Windows 可重新建立有效加密上下文並讀出與 AuxOS 相同摘要 |
| I04 | P2、P4 | 目標檔案是否使用 DE，能否在 CE 鎖定時讀取 | 記錄實際策略並核對兩端摘要。若僅使用 metadata 加密，另列與 DE 目標的差異 |
| I05 | P2 | F2FS inode、邏輯 block、DUN 和 ICE key identity 如何交接 | 隨機讀和檔案內容驗證通過，重置或映射失效時拒絕請求 |
| I06 | P3 | 如何確保只有 `winf2fs` 可向 winufs 提交寫入 | 未授權、透傳、越界、過期映射和其他驅動請求均遭拒 |
| I07 | P3、P4 | F2FS 區塊能否安全原地改寫，Flush/FUA 和 checkpoint 如何處理 | 隔離映像重啟後一致，否則維持唯讀 |
| I08 | P4 | `/data/win.vhdx` 實際 fscrypt policy、映射穩定性和 VHDX 配置是否符合要求 | 重啟 RAM WinPE 後標記、映像和 F2FS 均一致 |
| I09 | P5 | Windows 啟動期驅動能否在掛載系統卷前就緒 | 從目標 VHDX 開機，核對系統卷來源並跨重啟保留資料 |
| I10 | P5 | Windows 交接後 AuxOS 是否已停止所有 UFS/F2FS I/O | 交接前後各自有請求審計，無 DMA 或未完成請求跨邊界 |
| I11 | A0 複驗、P0、P4 | 新版 `/android-data` 在 CE 鎖定時能否穩定讀取 | 記錄版本、DE 就緒、測試檔摘要與零寫入審計，經 userdata 載入前需完成此項。P0 可走 ADB |
| I12 | P0、P1、P4、P5 | 內建 `storufs` 殘留、被更新還原或搶先綁定 | 分別記錄 WIM 和 VHDX 的移除結果，驗證救援環境無接管、測試環境僅 winufs 接管。僅停用時保留移除待辦 |
| I13 | P0、P1、P4 | 無網路下能否安裝簽章驅動並自動測試 | 核對目標索引、套件簽章、實際載入版本與測試結果，無須線上下載或人工輸入 |
| I14 | P0–P5 | Windows 日誌能否跨暖重啟保留 | 從 Android 回收匹配本次識別碼的成功與中斷紀錄，檢查資料完整性及 UFS 零寫入要求 |
| I15 | P0 | 經 userdata 載入時新版 KeyMint 韌體是否滿足無持久化寫入的條件 | 核對目前槽位的韌體清單、實際載入版本及 S2D 策略。資料不足時不宣告 volatile，UFS 命令審計無法涵蓋安全世界的 RPMB 行為 |
| I16 | P0 | 能否在 AuxOS 以 RAM 副本提供 EFI 磁碟 | 核對 tmpfs 容量、RAM 副本摘要、loop 後端、ESP 與交接前的 DMA 狀態 |
| I17 | P0 | bootaa64.efi 回報 BlInitializeLibrary failed 0xc0000001 | 記錄 EFI 記憶體描述符數量及服務錯誤，核對修正前後能否載入 BCD 和 WIM |
| I18 | P0 | EFI 執行後 USB 消失，畫面停留首屏 | 第五次已取得交接前紀錄。需驗證 EL1 跳轉後的載入器、Windows 核心和顯示狀態 |
| I19 | P0 | initrd 有時落在 AuxOS 可用 RAM 之外 | 核對 Linux 載入位置與最終記憶體表，多次確認 initrd 可讀。ADB 補傳工具僅為暫時方案 |
| I20 | P0 | KDNET USB-EEM 已枚舉，主機 Bulk OUT 成功，Bulk IN 未見非零完成 | 分階段確認 EEM 收包、UDP 50005 與 KD 連線，記錄目標版本和 PC，區分 Boot Manager、Winload 與核心 |

每個問題關閉時記錄重現條件、硬體或 VM、提交、日誌、映像識別、錯誤碼和複驗結果。
