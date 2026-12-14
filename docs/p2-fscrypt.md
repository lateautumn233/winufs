# P2 Windows 唯讀解密 userdata 與 F2FS

[主計畫](plan.md) · [儲存與交接設計](storage.md) · [Warsaw 實機記錄](records/warsaw.md)

## 範圍

本階段只讀取 Android userdata，目標先限於 metadata 解密後的 F2FS 結構及一份非敏感 DE 測試檔。CE 解鎖、任何媒體寫入、UNMAP、Flush 型修改請求、GPT 修復及 VHDX 寫入均不在範圍內。使用者選擇略過 P1 剩餘唯讀 I/O 驗收，因此 P1 保持未通過。本文件描述 P2 工程工作，不能視為實機讀取已驗收。

## 已核實的平台條件

winf2fs `docs/design.md` 記錄目標 userdata 疊加兩種加密設定：外層 `dm-default-key` 使用 `aes-xts-plain64`、4096-byte sector、`iv_large_sectors` 及 `wrappedkey_v0`；F2FS 檔案策略使用 fscrypt v2、AES-256-XTS 內容、AES-256-CTS 檔名及 `inlinecrypt_optimized`。所以只讀出 UFS LUN 或 GPT 不等於已解密 F2FS。

AuxOS 已有可對照的參考實作：

- `AuxiliaryOS/kernel/drivers/storage/ufs/ufs-qcom/crypto.c` 註冊 ICE keyslot 及 wrapped-key/derive-secret 回呼。
- `AuxiliaryOS/kernel/drivers/storage/ufs/ufs-qcom/protocol.c` 組裝 UFS crypto UTRD extension，攜帶 slot 與 64-bit DUN。
- `AuxiliaryOS/kernel/drivers/storage/ufs/ufs-qcom/readonly.c` 限制 keyslot、LUN、分割區範圍及 DUN。metadata slot 使用 `(sector - partition_start) / 8`，每個 sector 為 512 bytes，8 個 sector 對應 4096-byte crypto data unit。FBE 內容使用 inode number 與檔案邏輯 block 組成的 `IV_INO_LBLK_64` DUN。
- `AuxiliaryOS/kernel/drivers/soc/firmware/qcom-qtee/metadata.c` 取得 metadata 與 FBE 的 wrapped blob，透過 HWKM 派生 fscrypt 軟體 secret，並把 wrapped FBE key 安裝到內容 keyslot。
- `AuxiliaryOS/kernel/fs/crypto/fscrypt.c` 和 `fname.c` 是行為參考，涵蓋 fscrypt v2 HKDF、inode/DUN 計算及 AES-CTS 檔名處理。

## Windows 現況

- `winufs` 已有 crypto 描述符與 keyslot 綁定表（`b10b713`，`src/uke_ufs_crypto.c`）：解析 CCAP/CRYPTOCAP（AES-256-XTS、4 KiB data unit），UTRD 的 CE（Dw0 bit 23）、CCI（Dw0[7:0]）、DUN（Dw1 低 32 位、Dw3 高 32 位），以及帶 generation 的 metadata/FBE 綁定。StartIo 對綁定分割區內的一般讀取套 metadata slot，對寫入、非整 data unit、重設後未重新裝載金鑰的請求回 DATA PROTECT。host 測試 325 項。**目前沒有任何路徑會綁定金鑰，也還沒有 ICE/HWKM 裝載金鑰（SCM 呼叫）與 CGE 設定**，所以實機上所有請求仍是明文，行為不變。
- `winf2fs` 核心已支援 fscrypt v2（`1322355`，`core/f2fs_crypt.c`）：讀 inline/xattr 節點中的 context，HKDF-SHA512 主金鑰並以 key identifier 核對，AES-256-CTS 檔名與 symlink，AES-256-XTS 內容（IV_INO_LBLK_64 或 per-file key）。包裝金鑰只派生檔名金鑰，內容經 `f2fs_ops.read_crypt`（key identifier + DUN）交給 ICE。無金鑰時回 `F2FS_ENOKEY`，不輸出密文。加密原語由平台提供（host 測試用 OpenSSL；Windows 驅動尚未接 BCrypt，也尚未呼叫 `f2fs_crypt_enable`）。
- 驗證：`tests/image/mkcrypt.sh` 由 Linux 內核以合成金鑰加密 lblk64、perfile、casefold+lblk64 三個目錄，核心讀出的 1269 項名稱、內容、symlink 與內核一致；無金鑰時加密目錄不列出任何名稱。此為合成映像驗證，非實機 userdata。
- `winf2fs` 驅動（`4ebffe3`）已讓非快取讀、直通轉發、原地寫入和 bootdisk 拒絕加密檔案的原始區塊路徑，避免啟用金鑰後繞過解密。
- 一般 Windows disk read 沒有附帶 ICE slot/DUN 的欄位。F2FS 驅動需要一條受核心 ACL 保護的 miniport 介面，或等效的 kernel-to-miniport 路徑，才能要求 UFS 對指定讀取使用正確 crypto context。不能透過一般 user-mode 磁碟 IOCTL 接收 key 或任意 DUN。

## 實作分層

### 1. 加密上下文交接

交接內容僅能包含 wrapped metadata/FBE blob、使用目的、UFS 控制器與 LUN 身分、userdata GPT unique GUID、分割區起始與長度、crypto mode、資料單位大小及 DUN 格式。Windows 必須重新核對硬體與分割區身分，並將上下文限定於該分割區及唯讀服務。

不傳 PIN、raw master key 或由 HWKM 派生的 fscrypt secret。wrapped blob 只在 RAM 中短暫交接。消費後清除來源緩衝，Windows 控制器重設或 keyslot 清除後撤銷上下文。任何身分或策略不吻合均拒絕掛載。

交接媒介尚未選定。需先比較 Windows 能可靠讀取的 EFI/ACPI 表與保留 RAM 方案，確認表格可用範圍、生命週期、存取控制及清除時機。不得將 wrapped blob 寫入 UEFI persistent variable、映像、日誌或磁碟。

### 2. ICE/HWKM 與 UFS 傳輸

先核實 SM8750 UFS crypto capability、slot 數、reset 後狀態及 SMC DMA 要求。Windows 的 SMC 呼叫必須使用 Secure Monitor 支援的共享緩衝區與 ABI，不能把一般非分頁池地址直接當作可信 DMA buffer。

Miniport 為受限的 wrapped AES-256-XTS key 建立 slot。metadata slot 與 FBE 內容 slot 分開管理。每筆加密讀取只允許一個 keyslot 和一個合法的 64-bit DUN，且只能讀取已核對的 userdata 範圍。UFS reset 後先撤銷舊 slot handle，完成重新配置前拒絕加密讀取。失敗時不提供軟體解密或未加密讀取的 fallback。

### 3. F2FS fscrypt v2

可攜式 core 需讀取 inode encryption context/xattr，驗證 policy version、mode、flags、nonce/key identifier、資料單位大小與保留欄位。只接受目標政策，不支援的 policy、inline data、compression、casefold 語義或加密模式須明確拒絕。

檔名路徑在受控 kernel 元件中呼叫 HWKM derive-secret，使用 fscrypt v2 HKDF 及 AES-256-CTS 解密名稱；派生 secret 與 per-inode 暫存金鑰在用後清零。檔案內容使用已裝入 ICE slot 的 wrapped FBE key，DUN 依該 inode context 計算，再由 miniport 執行 XTS。不得把內容 wrapped key 誤用為 metadata key，也不能將兩層加密連續套用到同一筆 I/O。

### 4. 區塊讀取介面

先明確定義 miniport 私有 read request，欄位限於 LUN、分割區內偏移、長度、keyslot handle、DUN 與輸出 buffer。miniport 必須自行核對 handle 的生命週期、範圍、4096-byte 對齊、非溢位及 request read-only 狀態。一般 StorPort 路徑仍拒絕所有修改型 SCSI 命令。

外層 metadata 和 FBE 檔案內容的 key/DUN 選擇需按 F2FS 讀取用途決定。依 `dm-default-key` 語義，userdata 內凡不帶 fscrypt 上下文的區塊都用 metadata key 加密，所以 miniport 對一般 SCSI 讀取透明套 metadata slot（DUN = LBA − 分割區起點），Windows 因此看到的是只剩 FBE 內容加密的 F2FS。加密檔案內容只能走私有介面的 FBE slot（`winf2fs` 的 `f2fs_ops.read_crypt`），一般路徑讀到這些區塊會得到錯誤明文，`winf2fs` 已禁止對加密檔案走原始區塊路徑。

## 驗證順序

1. Host tests 驗證 fscrypt v2 context/xattr 邊界、HKDF 測試向量、AES-CTS 名稱向量、DUN 計算、整數溢位與錯誤 policy 拒絕。測試材料必須是合成金鑰。
2. UFS descriptor tests 驗證 crypto slot/DUN 的 endian、欄位位置、未加密 request 欄位清零、invalid keyslot/DUN 拒絕。
3. 使用合成 F2FS image 及 mock HWKM/ICE provider，驗證目錄解密、檔案跨 block 讀取、metadata/FBE slot 分離、reset 後 handle 失效及零 write/unmap。
4. 完成以上項目後才在實機讀取指定非敏感 DE 測試檔，核對 F2FS context、跨 block 內容及 AuxOS 參考結果。此項僅驗證 P2，不回頭宣稱 P1 全面通過。全程不得讀取或輸出個人檔案內容。

## 尚未解決的工程問題

- Windows ARM64 miniport 如何安全呼叫 Qualcomm SCM/HWKM，並取得合規的共享 DMA buffer。
- Windows kernel 如何從一次性開機交接接收 wrapped blob，且不讓一般 user mode 或持久 firmware 儲存區取得它。
- `winf2fs.sys` 與 StorPort miniport 間使用哪種受 ACL 保護的核心介面，如何避免一般磁碟 I/O 繞過 per-request DUN。
- Windows 端如何重建與 Android `dm-default-key` 完全一致的 userdata 分割區範圍、4096-byte DUN 及 FBE context。必須以 target source/config 核對，不能從 DiskPart 容量推算。
- F2FS 開啟目標目錄所需的加密檔名查找、大小寫摺疊及 Unicode 正規化語義。
