# 儲存權限與開機交接

[主計畫](plan.md) · [進度](progress.md) · [問題](issues.md)

## 已完成的 AuxOS 讀取邊界

AuxOS 已在 SM8750 實機以 `qcom_ufs.readonly=1` 完成 metadata、DE、CE user0、F2FS 檔名和檔案內容的只讀解密。這些 keyring、ICE slot 和 F2FS inode 狀態屬於 AuxOS 執行期，不能假定 Windows 接管後仍有效。

新版 `qcom-qtee/metadata.c` 使用唯讀 `/android-data` 掛載，DE 就緒後由特權使用者空間另行請求 CE。Windows 啟動不依賴該請求。禁止將 PIN 或明文金鑰放入命令列、交接資料或日誌。

### 新版掛載限制

在 `6e7366f80` 的 `query.c` 和 `metadata.c`，單獨執行 FBE 探針可能只建立暫時檢視。常駐掛載走 `ce_probe` 分支，掛載完成仍須等待特權請求才會解鎖 CE。P0 不提出 CE 請求。必須實際核對掛載點及讀取結果。

確認 userdata 和 metadata 的 GPT 識別與 Linux 核心回報一致，並核對目前槽位與金鑰轉換限制。依 `~/kexec/src/AuxiliaryOS/docs/storage/ice-wrapped-keys.md` 檢查韌體是否可能寫入 RPMB。只讀 UFS 審計無法證明 KeyMint 不會另外寫入。未取得韌體依據前，保持查詢停用。

## 控制器所有權

所有啟動映像均依[離線流程](offline.md)排除 `storufs`。保留 Windows 共用的 `storport.sys`。救援環境不接管 UFS，測試環境僅允許 winufs 綁定目標控制器。若實際載入版本、服務或裝置堆疊不符，停止測試並保留日誌。P0 至 P2 的日誌回收不得依賴寫入 userdata 或其他 UFS 分割區。

## 兩種開機來源

P0 的檔案路徑依序為 Android `/data/winufs/rescue.img`、AuxOS `/android-data/winufs/rescue.img`、tmpfs 內的完整副本。若掛載不可用，允許直接透過 AuxOS ADB 傳到 tmpfs。兩條路徑均只使用經回讀驗證的 RAM 副本作為 EFI loop 後端。詳見[離線流程](offline.md)。保留不載入試驗驅動的救援映像。RAM 系統的變更不會自行保存為 VHDX。

P5 使用 `/data/win.vhdx` 內的完整平鋪系統。只取出 boot.wim 再從 RAM 運行，只能證明預啟動讀取，不能證明 VHDX 開機。必須在 Windows 核對系統卷、分割區、f2fsvd 後端 I/O 和跨開機結果。

## 分工與權限

| 元件 | 職責 | 權限 |
|---|---|---|
| AuxOS | 解析 userdata、解密 F2FS、定位 VHDX、提供 EFI 磁碟 | 交接前唯讀，交接前停止所有 I/O |
| winufs.sys | UFS、ICE、DMA、範圍檢查和請求完成 | P1/P2 唯讀，拒絕修改型透傳 |
| winf2fs | F2FS、fscrypt、文件映射和唯一寫入授權 | P3 起唯一可向 winufs 提交授權寫入的客戶端 |
| f2fsvd.sys | VHDX 位址轉換與虛擬磁碟呈現 | 不得直接寫實體 UFS |

現有 `~/winf2fs/boot/vd/disk.c` 的直接下發路徑需要改為受控核心介面。不能用進程名稱、驅動檔名或普通 SRB 猜測呼叫者。公開 IOCTL、全域登錄值和普通磁碟工具不得啟用實體盤寫入。

## 加密與文件定位

Android `/data/win.vhdx` 對應 userdata 根目錄 `/win.vhdx`，在新版 AuxOS 預期為 `/android-data/win.vhdx`。核對同一個 inode 及 fscrypt policy。metadata 解密只代表目錄結構可讀，文件內容是否使用 DE 必須逐一驗證。Windows 需要取得受控的解密上下文，不能直接接收明文 key，也不能依賴 ICE 槽號跨核心或控制器重置保留。

Windows 重新解析或驗證交接資料時須核對檔案 inode、邏輯文件偏移、F2FS block mapping、加密 policy、DUN 規則、VHDX 範圍、LUN 和分割區識別。不能只交接物理 LBA，因為 F2FS 位址可能改變。

## 寫入與恢復

首版先限制為隔離、預分配、固定大小的 VHDX。排除 sparse、壓縮、動態擴容、需要未驗證 checkpoint replay 的情況。Android 交接前要完成一致性卸載，Windows 交接後由唯一的 `winf2fs` 路徑處理寫入。

每筆請求先驗證本次掛載授權，再按 F2FS 映射和加密單元切分。需要驗證部分扇區寫入、Flush、FUA、控制器重置、映射撤銷和異常斷電。卸載、重置、交接異常或 mapping 改變時立即撤銷寫入授權。

禁止修改 Android 任何分割區表。即使 P3 以後允許指定檔案寫入，也不得對實體盤分割、調整分割區大小或修復 GPT。一般實體盤介面全程保持唯讀。AuxOS 的 `allow_mounted` 只適用於唯讀檢視，無法證明 Android 已乾淨卸載。未確認排他存取與一致性時，拒絕核發寫入授權。
