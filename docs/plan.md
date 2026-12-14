# SM8750 從 AuxOS 啟動 Windows 到持久化 VHDX

目標是在 Warsaw 上由 AuxOS 啟動 ARM64 Windows，最終讓 Windows 透過 `winf2fs` 讀寫 Android userdata 裡的 `/data/win.vhdx`。啟動僅依賴 metadata 和 DE，不要求 CE 解鎖或輸入 PIN。

[進度](records/progress.md) · [問題](records/issues.md) · [儲存與交接設計](storage.md) · [SM8750 平台](sm8750.md)

A0 是 AuxOS 唯讀參考基準，涵蓋 UFS、metadata、DE 和 F2FS。歷史 CE 測試另記於[進度](records/progress.md)。Windows 按 P0 至 P5 依序獨立驗收。**全階段禁止修改 Android 任何實體分割區表，包括主、備 GPT 及保護 MBR。** Android 僅透過現有檔案系統暫存映像。P0 至 P2 在 AuxOS 和 Windows 中保持實體 UFS 唯讀。

## P0　離線製作映像、從 RAM 啟動 WinPE 並回收日誌

由 `~/Project/winufs/AuxiliaryOS` 整合 `~/kexec` 的 Warsaw 平台和 Windows EFI 啟動流程。Android 將 `rescue.img` 存在 `/data/winufs/`，AuxOS 從唯讀 `/android-data/winufs/` 完整複製到 RAM。核對摘要後，以唯讀 loop 掛載 RAM 映像內的 ESP，啟動 ARM64 WinPE。交接前停止實體 UFS I/O，Windows 不依賴 userdata、winufs 或 VHDX。

依[離線映像與日誌流程](offline.md)製作獨立救援及測試 WIM。先排除內建 `storufs`，再驗證離線驅動注入流程。救援映像保持無 UFS 驅動接管。若唯讀掛載不可用，可由開發機透過 AuxOS ADB 直接傳到 tmpfs，再核對完整副本。這條路徑僅驗證 P0，I11、I15 仍須獨立驗收。交接後 Windows 端不依賴網路、鍵盤或 USB。

**驗收**　CE 保持鎖定，確認 RAM 副本與開發機摘要一致、EFI 磁碟僅引用 RAM。SM8750 實機可重複通過 ExitBootServices 進入 RAM WinPE，自動回報映像識別、啟動來源及驅動狀態。確認無 UFS 驅動綁定。回到 Android 後可取回同一次測試的 Windows 日誌，並能辨別未完成的測試。

## P1　Windows 唯讀 UFS

在測試 WIM 離線注入完整簽章包，確認 `storufs` 未載入且目標控制器只綁定預期版本的 `winufs.sys`，再開始自動唯讀測試。核對 ACPI 資源、DMA、LUN、容量、邏輯扇區和 GPT，並定位 userdata。Windows 路徑禁止寫入、UNMAP、SYNC 和修改型透傳。

**驗收**　重複讀取摘要與 AuxOS 基準一致，並通過並行讀、逾時、控制器重置和拒絕寫入測試。

## P2　Windows 唯讀解密 userdata 並讀取 F2FS

實作分層、金鑰邊界與驗證次序見 [P2 加密設計](p2-fscrypt.md)。

Windows 端需要重建自己的 F2FS fscrypt 和 ICE 讀取上下文，不能假定 AuxOS 的 keyring、ICE 槽號或 DMA 狀態跨越 ExitBootServices 保留。先核對 metadata 解密後的 F2FS superblock、checkpoint 和根目錄，再以同一份非敏感 DE 測試檔比對跨區塊隨機讀和完整摘要。

**驗收**　Windows 讀出的目錄、檔案內容和摘要與 A0 基準一致，金鑰缺失、策略不符、控制器重置或映射失效時拒絕讀取。整個階段媒體寫入為零。

## P3　只向 winf2fs 開放受限讀寫

P2 通過後才啟用專用讀寫介面。一般 Windows 儲存路徑仍唯讀。先使用隔離測試映像，驗證預留檔案的寫入、Flush、FUA、回讀和失效撤銷。

**驗收**　只有授權的 `winf2fs` 驅動可提交指定檔案範圍的寫入。未授權、越界、過期映射、直接實體盤和修改型透傳請求均遭拒。重啟後核對測試檔持久化、相鄰資料及 F2FS 一致性。

## P4　建立持久化 `/data/win.vhdx`

仍從 RAM WinPE 啟動。先對 VHDX 內的 Windows 系統卷獨立執行 `storufs` 移除檢查、離線注入及 boot-start 相依性核對。核對 `/data/win.vhdx` 的實際 fscrypt policy、文件映射和配置狀態，使用預分配、固定大小的 VHDX。先完成隔離映像測試，再寫入目標文件。

**驗收**　寫入標記、Flush、卸載並重啟 RAM WinPE。重新解析後標記、VHDX 識別、GPT、ESP 和 NTFS 均一致，AuxOS 在 CE 鎖定時可從 `/android-data/win.vhdx` 讀出 ESP 和 Windows Boot Manager。離線唯讀檢查 F2FS 一致性。

## P5　從 `/data/win.vhdx` 測試開機

AuxOS 唯讀開啟 VHDX，提供 EFI 磁碟給 bootmgr 和 winload。交接後由 Windows 的 `winufs.sys`、`winf2fs` 和 `f2fsvd.sys` 接管同一映像。先測試平鋪 WinPE，再測試完整 Windows。

**驗收**　冷啟動後重查 `storufs` 未載入及 `winufs` 唯一綁定。Windows 核對系統卷確實來自目標 VHDX，底層 I/O 經授權路徑。正常關機後再次從 VHDX 開機，資料仍在。回到 Android 核對 F2FS 和其他檔案，RAM 救援入口仍可用。
