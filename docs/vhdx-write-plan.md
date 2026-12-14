# Warsaw：讓 Windows 原地寫 /data/vhdx/pe.vhdx（已實施，scratch 與 pe.vhdx 平鋪啟動均已驗證）

現狀（第 78 輪）：AuxOS 交接後 NT 內核起來，藍屏 UNMOUNTABLE_BOOT_VOLUME。原因是 winufs 的 userdata
虛擬盤寫保護（MODE SENSE WP，WRITE 一律 DATA PROTECT），NTFS 無法以讀寫方式掛載系統卷。

目標：預設讓開機映射的 VHDX（目前是 pe.vhdx）自己的資料塊可寫，其餘 userdata（以及 UFS 上其他所有東西）保持唯讀。任何一層判斷失誤都不能寫到
白名單以外。

## 為什麼原地寫對 f2fs 是安全的

- pe.vhdx 是 pinned + fallocate 的檔，vhdxput 已把全部 8 GiB 寫過，每個塊都有真實地址（不是 NEW_ADDR）。
- Windows 只覆寫這些塊的內容，不改檔案大小、不分配新塊，f2fs 的 node、NAT、SIT、checkpoint 都不碰。
  這和 f2fs 對 pinned 檔做 IPU（in-place update）是同一回事。
- 寫入走 ICE，用 metadata 金鑰加密，DUN 與讀取相同（`lba - 分區起點`），Android 讀回時解密結果一致。
- 檔案內容本身沒有 FBE（i_advise 0、無 xattr index 9），不需要檔案金鑰。
- 已知風險：Android GC 對 pinned 檔多次失敗後會自動解除 pin，之後可能搬塊。所以白名單**每次開機都在 AuxOS
  現場算**，不用 Android 留下的舊清單。

## 三層把關

### 1. AuxOS：產生白名單（獨立來源）

- vhdmap 映射時已得到 dm 線性表（2421 段，userdata-view 扇區）。合併相鄰段，換算成 userdata 分區內的 4K 塊範圍
  （起點、長度），並排序、去重。
- 每段還要再驗一次：在 f2fs 裡確實屬於該 VHDX 檔（node 的資料塊地址），檔案是 pinned 且大小未變，且不落在
  checkpoint、SIT、NAT、SSA 區。驗不過就不發佈那個檔的白名單。
- 交接時把白名單放進新的保留區（約 10 頁，物理連續，位址寫在 key handoff 頁新增的欄位裡，版本號 +1）。
  區內帶 magic、段數、userdata 分區的 GPT GUID，以及本次 run id。
- 預設就發佈：vhdmap 開機映射到的每個 VHDX（`/data` 根目錄和其下一層的未加密目錄）都可讀寫，不需要開關。
  AuxOS 自己仍然全唯讀（它映射出的 dm 盤是唯讀的，防火牆遇寫只報錯），白名單只給交接後的 Windows 用。
- 白名單驗不過（見下）時不發佈，Windows 那邊就保持唯讀，系統卷照舊藍屏 0xED，但不會寫壞任何東西。

### 2. winufs：強制執行（最終把關）

- 開機讀白名單：檢查 magic、版本、GUID 與目前綁定的 userdata 分區一致；每段必須在分區內、互不重疊、已排序。
  任一項不對，就整份作廢，保持唯讀。
- 虛擬 LUN 只接受 WRITE(10)/WRITE(16)：範圍必須整個落在某一段白名單內（二分查找）。改寫成真實 LUN 的
  WRITE(16) 時保留 FUA。
- UNMAP、WRITE SAME、FORMAT UNIT、WRITE BUFFER 一律拒絕（沿用現有寫入視窗的規則）。
- `UkeUfsCryptoMetadataFor` 的 isWrite 分支：只對白名單內的範圍給 slot/DUN，否則照舊 EINVAL。這是第二次獨立
  檢查，防止虛擬 LUN 那層出錯。
- MODE SENSE：有有效白名單時才清 WP 位。
- SYNCHRONIZE CACHE：現在是空操作，改為轉發到真實 LUN，否則 NTFS 的 flush 沒有落盤保證。
- 診斷：計數接受和拒絕的寫入，記下第一筆被拒的 LBA，用 VPD 頁讀出。

### 3. f2fsvd：交叉核對

- f2fsvd 在 Windows 裡用自己的 f2fs 程式碼算出 VHDX 資料塊的映射。啟用寫入前，透過新的 VPD 頁（0xC2）讀 winufs
  的白名單，逐段比對：自己每一段都必須在白名單內，總塊數一致。
- 不一致：f2fsvd 自己報 WP，只讀，並在日誌記錄第一處不一致。
- 寫入 VHDX 的空洞照舊拒絕（固定 VHDX 本來就沒有空洞）。

## 測試順序（每一步都先停下給你看結果）

1. 宿主單元測試：winufs 白名單解析、邊界、重疊、跨段寫入的拒絕；crypto 層 isWrite 分支。
2. 犧牲檔：在 Android 建一個 64 MiB 的 pinned `/data/vhdx/scratch.vhdx`（固定 VHDX，只格式化 NTFS）。
   AuxOS 只對它發佈白名單，WinPE 仍從 RAM 盤啟動，把 scratch 掛成資料盤。
   - 在 Windows 寫入已知圖樣；故意往白名單外寫（raw 寫 scratch 前後鄰近的 LBA），確認被拒、計數增加。
   - 回 Android：用 `cmp` 比對 scratch 內圖樣區與本地生成的圖樣（逐字節比較，不做雜湊）；`dmesg` 看 f2fs 無錯誤；
     scratch 以外的檔案照常。
3. 再對 pe.vhdx 開寫入，從 VHDX 平鋪啟動 WinPE，看桌面是否正常、重開後資料是否還在。

## 實施（2026-12-15）

- AuxOS `887339c40`：`AUX_FBE_WRITABLE`（/data 根目錄 ioctl）由內核自己的 f2fs 讀取器核對 pinned、SIT 有效、
  無空洞，並逐個核對 dm 線性段；交接區 v2 擴到 64 KiB，第 4096 字節起是排序、不相交的範圍（分區內 4K 塊）。
  vhdmap 映射 userdata-view 上的檔後自動請求。第 82 輪實測：`/vhdx/pe.vhdx` 2421 段、2098176 塊。
  白名單只含 VHDX 的資料負載塊（dm 線性段），不含 VHDX 標頭、BAT、metadata。
- winufs：交接 v1/v2 都收；範圍複製後 `UkeWriteListCheck`，失敗整份作廢。虛擬 LUN 只收 WRITE(10/16)
  （`UkeVlunCheckWrite`），改寫成真實 LUN 的 WRITE(16) 並保留 FUA；StartIo 只對這類請求放行，並要求加密層
  再次以白名單核對（`UkeUfsCryptoMetadataFor` isWrite）且必須帶 metadata 金鑰，絕不寫明文。
  SYNC CACHE 有白名單時轉發到真實 LUN（原本 vlun 上的 SYNC CACHE 會被當寫命令拒掉）。
  VPD 0xC2：範圍、接受/拒絕計數、第一筆被拒 LBA。
- f2fsvd：後端是 winufs userdata 盤時，讀 VPD 0xC2，VHDX 每個已分配塊都必須落在某段內才可寫，否則 WP。
  其他磁盤（如 VM 的 virtio 盤）行爲不變。總塊數不比對：白名單可能是多個 VHDX 的聯集。

## 上機結果（第 82–84 輪，scratch.vhdx 64 MiB、28 extent）

- 第 82 輪：f2fsvd 先找到真實 UFS LUN 0（它的普通讀也被 winufs 解密，看得到同一份 userdata），把它當普通盤
  留可寫，寫入全被 winufs 唯讀閘擋下（0xC2 計數 0，沒到虛擬 LUN）。修正：f2fsvd 服務值 `WinufsOnly=1`
  只接受 winufs 虛擬盤（winf2fs 910a8e9），pack-pe / make-vhdx 都設上。
- 第 83 輪：f2fsvd 判定 16384 塊全在 2447 段內，可寫。WinPE 寫 56 MiB 圖樣、flush、回讀一致；回 Android
  fsck.f2fs 無錯，按 BAT 抽出虛擬盤 4–60 MiB 與本地圖樣 `cmp` 逐字節相同。
- 第 84 輪：`vhdxw guard` 對範圍前一塊、跨範圍尾、GPT 區寫入（先讀再原樣寫回），winufs 全部 DATA PROTECT，
  refused 1→4、accepted 0；圖樣跨開機仍一致。
- 測試注意：userdata 的 f2fs 卷掛著時，Windows 對該卷扇區的 pass-through 寫直接 ACCESS_DENIED（不到 miniport），
  要先 `fsutil volume dismount D:`；`\\.\Scsi0:` 適配器 pass-through 對已認領 LUN 回 INVALID_FUNCTION。
  PE 的 sshd 不能傳檔，工具要打進映像。

## 上機結果（第 87–95 輪，pe.vhdx 8 GiB 平鋪啟動）

- f2fsvd 判定 2097152 塊全在 2421 段內，可寫；從 VHDX 啟動進桌面，開機過程約 220 MB 寫入、0 錯誤。
- KDNET：BCD `{default}`/`{dbgsettings}` 都要 `loadoptions EEM`、`dbgtransport kdnet.dll`；BYDJ 映像無
  kdnet.dll，且必須和 28000 內核同版本（26100 那份讓 winload 重置，第 89 輪），改用 ADK 10.1.28000.3481
  WinPE 的 10.0.28000.1。掛 KD 時 CI 會在 BYDJ 簽名不對的 SysWOW64 DLL 上斷下（`CipReportAndReprieveUMCIFailure`），`g` 繼續。
- 網路：BYDJ 的 winpeshl.ini 走自己的鏈（wpeinit → `WinPE initialization.ps1` → Startup 資料夾的
  `StartUp.cmd`），從不執行 startnet.cmd。make-vhdx 在同一 Startup 資料夾放 `winufs.cmd`：寫 `X:\boots.txt`、
  加 Warsaw-SSH 防火牆規則（只許 169.254.3.4 連 TCP 22）、呼叫 overlay 的 startnet。overlay 要帶
  pe-sshd.exe、authorized_keys、announce.exe（主機 `pe46\overlay93`）。
- 第 94 輪：SSH 169.254.3.5 可用，寫入隨機標記 `X:\persist.txt` 後 `wpeutil reboot`；第 95 輪重新從 VHDX 啟動，
  標記一致，`boots.txt` 兩行（每次開機一行），持久化成立。

## 不做的事

- 不允許改檔案大小、不擴展、不 TRIM。
- 不寫 UFS 上 userdata 以外的任何分區或 LUN。
- 白名單有任何疑問時一律退回唯讀，不嘗試修正。
