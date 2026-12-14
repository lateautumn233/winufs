# Warsaw 實機調試紀錄

以下保留當時使用的版本、命令和觀察。現行操作見 [KDNET](../kdnet.md)。

## 第 34 輪實機驗證

使用含 EP1 IN FIFO 修正的工作樹核心及 kd20.img 副本，只將 BCD hostip 由廣播改為偵錯主機 EEM 的 169.254.3.4。保留 UDP 50000、DHCP Yes、索引 1、核心 debug 及原金鑰，兩個 bootdebug 均關閉。kd.exe 在 2026-12-14 01:01:54 UTC+8 連上 169.254.142.233，回報 ARM64 26100 並可執行 `vertarget`、`r pc`、`g`。目標位址會隨開機改變。看門狗仍會自動結束測試。

## 第 30 至 33 輪

第 30 輪未配置 FIFO 1，Bulk IN 共四筆完成，均為零位元組。第 31 輪配置 FIFO 1 後，123 筆成功，共 23,740 位元組。第 32 輪在主機觀察到 UDP 50000 收包和丟包。第 33 輪 EEM 位址進入 Preferred，追蹤資料不足以確認丟包原因。

## Fastboot 暫時啟動 AuxOS

第 22 輪使用 `out/warsaw/build-kd/kernel.kern` 經 gzip -1 壓縮，附上從 `~/kexec/tmp/direct-ufs/Image.gz-dtb` 提取並核對型號為 Warsaw SM8750 的 DTB。合併檔 `out/warsaw/aux21.gz-dtb` 的 SHA-256 為 `04f1a5466ec4ea510cfb63ed53d73d4e2ad7483f9e8f1c883a376cca56271e66`。取得實機授權且確認 DroidVM 停止、手機進入 bootloader、序號一致後，在持有 fastboot 介面的主機執行。

```sh
run_id=$(date +%s)
fastboot -s $SERIAL boot out/warsaw/aux21.gz-dtb out/warsaw/build-kd/initramfs.cpio --cmdline "arm_smmu.handoff=1 panic=10 earlycon=msm-geni,0xa9c000 bootserial=ramoops qcom_ufs.readonly=1 warsaw_kdnet=1 efi_trace_errors p0_watchdog_run=$run_id"
```

核對 AuxOS ADB 和 UFS 防寫後沿用 RAM 映像流程。直啟只替換 Android 到 AuxOS 的第一段，AuxOS 內部 EFI 仍用 native kexec handoff。直啟沒有 Android kexec_lkm 分界，回收時需對照本輪編號、啟動參數與 EFI commit。

## DBG2 索引對照

`set-kdnet-bcd.ps1` 接受 `-BusParams 1`（預設）或 `-BusParams 2`，並從離線 `{dbgsettings}` 回讀索引。`listen-kdnet.ps1` 從工作副本的同一份 BCD 讀取 UDP 埠和金鑰。第 20 輪需在獨立工作目錄重現，先用第 19 輪的 BCD 為底，保持兩個 bootdebug 關閉，再執行下列 PowerShell。僅使用私有工作副本，避免在日誌中保留金鑰。

```powershell
$bcd = '.\media\efi\microsoft\boot\bcd'
$key = Read-Host 'Private test key'
bcdedit /store $bcd /set '{default}' debug on
bcdedit /store $bcd /set '{default}' loadoptions EEM
bcdedit /store $bcd /set '{dbgsettings}' loadoptions EEM
bcdedit /store $bcd /set '{default}' dbgtransport kdnet.dll
bcdedit /store $bcd /set '{dbgsettings}' debugtype NET
bcdedit /store $bcd /dbgsettings NET HOSTIP:169.254.255.255 PORT:50000 "KEY:$key" | Out-Null
bcdedit /store $bcd /set '{dbgsettings}' busparams 1
bcdedit /store $bcd /enum '{dbgsettings}' | Where-Object {$_ -match '^(busparams|loadoptions|debugtype|hostip|port|dhcp)\s'}
```

這次省略 NODHCP，回讀為 DHCP Yes。此處保留第 20 輪廣播位址供歷史對照，新映像請用前述單播設定。打包後從該工作目錄啟動監聽，再核對 UDP 50000。測試用固定金鑰不要用於其他環境。

使用者提供的《WinDbg KDNET 操作手冊》第 2 節記錄 Piano 以 `busparams=2` 成功，未記錄該次位址與連接埠。Warsaw 實機 DBG2 索引 1 與 2 均指向 URS0、基址 `0xa600000`。AuxOS 的 `kernel/drivers/usb/dwc3/acpi.c` 分別套用 High Speed 與 SuperSpeed 初始化設定，包含不同的 DCFG、DCTL 及 VBUS 處理。索引 2 不保證實體線路能協商到 SuperSpeed。

對照第十六輪時只改離線副本的 `busparams`，保留金鑰、雙 bootdebug、核心 debug、主機 Auto 及同一條線。分別記錄 EEM 枚舉、Bulk IN 成功位元組與 KD 連線。若要單獨測試核心偵錯，再另做關閉雙 bootdebug 的對照組。

## 舊版裝置端取樣

以下欄位只適用於歷史日誌。目前的工作樹已移除定時取樣，保留 FIFO 配置結果和交接紀錄。

若 `in` 最低四位為 7，最後命令為 UpdateTransfer，其參數不能作為描述符位址。此時不輸出 TRB 欄位，無法據此判斷 IN 端點是否有待傳資料。

`P0 IN` 僅檢查實體端點 3 最後一次成功 StartTransfer 所指的首個 TRB。要求 16 位元組對齊、受管理 RAM 及正常記憶體映射。取樣不追蹤資料指標。`hwo` 表示硬體所有權，`type` 為描述符類型，`remaining` 是長度欄位，`status` 是 TRB 狀態，`high` 表示描述符位址是否高於 4 GiB。首個 TRB 未必仍是目前硬體處理的位置，需和同一時段的 UCX 完成事件對照。

診斷補丁的 Gunyah 看門狗監督執行緒每秒嘗試一次非阻塞取樣，限已交出的 Warsaw 主控制器。在 EFI 交接凍結監督執行緒後取樣結束。搜尋本輪 kmsg 的 `P0 DWC3` 行。欄位 `sts`、`eps`、`events` 對應 DSTS、DALEPENA 和 GEVNTCOUNT0 待處理位元組數。`out` 和 `in` 對應實體端點 2、3 的 DEPCMD，分別對照 USB 0x01 與 0x81。除 events 外皆為十六進位。取樣不會清除事件或寫入端點，單次讀數也無法證明傳輸已完成。

### 僅供 P0 一次性交接診斷

看門狗已整合到 `build-p0`。僅在同意中斷 Android 並自動重啟的單次測試中，於上述 AUXARGS 附加 `p0_watchdog_run=<唯一非零十進位 uint32>`。未指定編號時維持正常停止看門狗的行為。

[KDNET USB 偵錯](../kdnet.md)使用獨立的 WinPE 副本。指定非零編號時，Gunyah 看門狗設定為 30 秒。若使用 USB debug yield，交出 USB 後 95 秒仍在 AuxOS 時，監控執行緒將停止餵狗。在指定 RAM loop 的 EFI kexec commit 階段會最後餵狗一次。即使 Windows 正常啟動，也可能被重置。**禁止用於持久化或可寫磁碟測試。**

Android 恢復後，在主機私有目錄保存本次轉存，使用 `python3 scripts/check-p0-log.py <編號> <last_kmsg 路徑>`。工具只讀取最後一次 kexec 之後的對應標記，匹配成功只代表本次 USB 交接請求或 EFI commit 有紀錄。核對後續各行，勿從檔案修改時間或舊看門狗紀錄推斷啟動結果。

## 平台原始紀錄

- `~/kexec/tmp/auxlog-1211-231108/aux.log` 記錄 Warsaw 在 AuxiliaryOS 的結果，
  包括 UFSHCI 0x400、控制器 0x60010000、HS-G5 Rate-B 雙通道和六個 LUN。

AuxOS 已在 SM8750 實機以 `qcom_ufs.readonly=1` 完成 metadata、DE、CE user0、F2FS 檔名和檔案內容的只讀解密。這些 keyring、ICE slot 和 F2FS inode 狀態屬於 AuxOS 執行期，不能假定 Windows 接管後仍有效。

## 第 38 輪　WinPE 已進入命令列

使用 AuxiliaryOS 7f94cb54e、kd34.img、唯讀 RAM loop 與原有 KD 監聽程序。Windows 端沿用 kd37.log，STOP37 為監聽程序的固定標記。以本次核心基址與啟動時序區分。摘要在 out/p0/kd38-summary.log。

- uiomap 回傳 0xc00000bb 後，仍命中 IoInitSystem 內的返回點並進入使用者空間。
- 目標運行 77.779 秒時，wpeinit 主執行緒在 WpeUtil!WpeWaitForNetworkToInitialize 中 SleepEx。之後觀察到 pnputil.exe 建立請求。
- 135.020 秒取樣時，cmd.exe 的主執行緒在 cmd!ReadBufFromConsole 經 ReadConsoleW 等候輸入。此時未列出 wpeinit 和 pnputil。
- BasicDisplay 及 Default_Monitor 為 DeviceNodeStarted。實體面板更新仍待確認。storufs 裝置回報 CM_PROB_DISABLED_SERVICE，lm 未列出 storufs 或 winufs。
- 尚未取得 X 盤的 winufs-p0.log 完成標記。上述觀察不足以判定 P0 全部通過。

### 第 38 輪顯示交接

使用者確認手機仍停留在開機 Logo。同一輪 KD 已看到 cmd 等候輸入。BasicDisplay 啟動只證明 Windows 裝置狀態，無法證明面板更新。

Warsaw 參考 DTB（out/warsaw/direct21.dtb）的 p12x_42_02_0a_dsc_cmd 面板為 dsi_cmd_mode。AuxiliaryOS 的 qcom-dsi/downstream-binding.c 將此模式的 MIPI_DSI_MODE_VIDEO 清除。qcom/dpu/handoff.c 的 dpu_handoff_supported 和 pipeline.c 的 dpu_handoff_bind 都只接受 video_mode。EFI providers/display/handoff.c 跳過非原生緩衝區，dpu_handoff_drain 會停止未保留的輸出。這能解釋面板保留最後一幀。尚未取得本輪實際 GOP 實體位址和 DPU 掃描位址。

後續驗證需確認同一塊低於 4 GiB 的保留緩衝區可跨交接存取，且命令模式在 AuxOS 停止後仍有刷新觸發。以 WinPE 下連續變化的畫面作為驗收。

## 第 39 輪　SM8750 命令模式開始刷新，隨後停在轉圈

AuxiliaryOS a6ce1fc9f 在確認 TE 啟用後保留 GOP 緩衝區，提交交接時啟用主介面自動刷新。使用 kd34.img、唯讀 RAM loop，WinDbg 連上 ARM64 26100，使用者先確認畫面有更新，隨後回報停在轉圈。此輪未確認命令列可見。KD 直接讀取 DPU 寄存器失敗，KD 最後一次在 KeDelayExecutionThread 停下，執行 g 後未能再取得堆疊。持續刷新尚未驗收。

## 第 41、42 輪　轉圈停止與時鐘對照

兩輪 KD 都觀察到 pnputil.exe 建立請求，使用者確認畫面停在轉圈。兩輪 INTF TE enable 均為 1，AUTOREFRESH 為 0x80000001，STATUS 為 1。DMA1、DMA3 的來源位址均為 0xf2277000，stride 為 5120。

第 41 輪 TE source 為 0，行計數多次讀到 0xa51。現場切換計時器後已還原。第 42 輪在交接時將來源切換為 15，KD 確認設定生效，行計數多次讀到 0x539。使用者回報轉一圈後停止，已撤回此次計時器改動。停機取樣不足以證明執行期間計數不動。

第 42 輪畫面停止後，KD 讀取 SMMU MMIO 到 0x15000980 時失敗，出現 0x124，參數一為 0x11。WHEA 記錄 01da841306785c42 顯示 Synchronous Error Abort，KERNEL SEA ERROR。偵錯主機保存 boot42-whea.log。此事件可能由讀取引發，後續避免以 KD 掃描 SMMU 寄存器。

## 第 43 輪　WinPE 命令列可見，隨後發生 0x109

保留面板 TE，在最後交接時對保留的 qcom,smmu_sde_unsec 專用上下文（SID 0x800、mask 2）切換為實體尋址。RAM 9054 MiB，UFS 防寫，loop0 和 ESP 唯讀，runtime 2。使用者先看到 cmd 視窗，KD 觀察到 pnputil.exe 建立請求後，使用者確認提示符或游標持續閃爍。結果支持顯示依賴交接後的 DMA 映射，尚未直接觀察到任何頁表被重用。

運行 182.373 秒時出現 CRITICAL_STRUCTURE_CORRUPTION (0x109)，第三參數 0xfffff801b6259990 精確對應本輪軟體斷點 nt!KeDelayExecutionThread。已清除斷點。後續使用無軟體斷點的對照測試。

## 第 44 輪　提交版無斷點複測通過

使用 AuxiliaryOS c0d3d80e6，新增 qcom,sun 平台限制。可用 RAM 9260 MiB，UFS 防寫，loop0、ESP 唯讀，runtime 2。載入記錄見 out/p0/stage44.log。KD 連上 ARM64 26100，初始停機時 uptime 11.012 秒，bl 無斷點，執行 g。主機觀察超過三分鐘後未再記錄 0x109，使用者確認手機顯示命令提示符且游標仍閃爍。uiomap 仍回報 0xc00000bb，未阻止命令列顯示。此輪通過持續刷新驗收，尚未驗證長時間穩定性或 P0 全項。

## 26300.9457 中文 Pro ARM64 離線 LZX 測試

來源 Windows11_Client_arm64_zh-cn_26300_9457.iso 索引 3。偵錯主機 D:\winufs\remote 下的 zh\warsaw.vhdx 唯讀擷取，wimlib 1.14.5 使用 slim\capture.ini 排除瀏覽器、OneDrive 安裝檔及部分媒體。中間檔 slim\system.wim 為 6610434623 bytes，尚未移除後續 9 個選用功能。此 WIM 及兩個虛擬磁碟均包含首次開機登入資料，不能公開散發。

以 --compact=LZX 部署，使用 DISM 移除 slim\trim.log 所列功能，重建 EFI 和 BCD。storufs Start=4，已檢查中文輸入檔案及遠端服務腳本。NTFS 已用 7379570688 bytes，最終 slim\warsaw.vhdx 為 7538212864 bytes，動態容量 24 GiB。尚未實機開機，未驗證 RDP 或 SSH。第 44 輪 9260 MiB 若扣除映像 7189 MiB，只餘 2071 MiB，未計啟動及寫入開銷。現有 EFI loop 無法獨立提供 Windows 接手後的系統磁碟。

## 第 45 輪　完整 Windows 試啟動

第 44 輪後使用實驗 loop 讀取 7185 MiB 非零資料及索引。預設 /run 的 tmpfs 上限為記憶體一半，首次傳送在約 4 GiB 中止。改用獨立 tmpfs 後成功識別 24 GiB 邏輯磁碟、唯讀 ESP 和 bootaa64.efi。使用者看到 Windows 復原畫面，AuxOS 觀察到 ResetSystem，未取得復原錯誤碼。後續依使用者要求回到第 44 輪核心及 RAM WinPE。

## 第 46 至 51 輪　WinPE SSH 與 EMS

第 46 至 48 輪修正 sshd 絕對路徑，移除 WinPE 缺少的 findstr 和 sc.exe 依賴。第 49 輪固定 169.254.3.5 綁定回報 WSA 10049。第 50 輪按前往偵錯主機的路由選擇實際本機 IPv4，手機顯示 169.254.32.116 監聽 TCP 22。偵錯主機在同一網卡先看到的 169.254.202.105 不能當作 WinPE 位址。該輪 SSH 逾時。

第 50 輪起 BCD 啟用 EMS 並選用 BIOS 設定。初始 KD 停機時沒有列出 sacdrv，偵錯主機只找到藍牙 COM 埠，尚未驗證 SAC 主控台。第 51 輪在離線 SYSTEM 設定只允許 169.254.3.4 連入 TCP 22 的規則，保留公鑰登入。實機 UFS 防寫和 loop、ESP 唯讀狀態見 out/p0/stage51.log。

## 第 52 輪　WinPE SSH 登入通過

第 51 輪已能連入 TCP 22，但 Win32-OpenSSH 在版本交換前重設連線。第 52 輪 F:\Warsaw45\ssh52.img 改用 ARM64 pe-sshd。偵錯主機 169.254.3.4 透過介面 16 的 /32 路由，以 LocalUser 登入手機 169.254.58.208，讀取 X:\ssh-time.log、X:\winufs-p0.log，ver 回報 10.0.26100.8037。wpeinit 開始至 SSH 啟動間隔 92.90 秒。pnputil 回報 UFS 服務停用，storufs Start=4，P0 日誌仍標記 CHECK_REQUIRED。EMS 未驗證。

### 第 52 輪 UFS PnP 核對

透過 SSH 查詢 pnputil /enum-devices /instanceid ACPI\QCOM24A5\0 /deviceids /services /drivers /resources。硬體 ID 含 ACPI\QCOM24A5，兼容 ID 為 PRP0001。IRQ 297，MMIO 0x01D84000 至 0x01DA6FFF。唯一候選 storufs.inf 已安裝，服務停用，問題碼 32。pnputil /enum-drivers /class SCSIAdapter 無第三方包，Services\winufs 不存在。此輪未測到 winufs 初始化。packaging/winufs.inf 只列 ACPI\WUF8750，尚無法匹配實機。

## 第 53 至 55 輪　Windows UFS 啟動

- 第 53 輪將匹配 ACPI\QCOM24A5 的測試簽章 INF、CAT、SYS 離線注入 WIM。storufs Start=4，winufs Start=0。PnP 選中 winufs 1.0.0.11，但出現 Code 10，鏈路嘗試四次，NOP 為 0。另試 restart-device 出現 Code 39（0xC0000018），尚未驗證熱重載。
- 第 54 輪保留原 AuxOS，重試前重新啟用 HCE、等待 100 µs、恢復時鐘配置，最後一次重設後才設定傳輸表基址。鏈路嘗試三次，NOP 嘗試兩次，DeviceInit 為 0，仍為 Code 10。
- 第 55 輪沿用 F:\Warsaw45\ufs54.img，只更換 AuxOS 的 UFS DMA 交接。控制器服務 winufs（oem0.inf）及 SKhynix HN8T271EJKX152 的 LUN 0 至 5 均 Started。NOP、DeviceInit、HS 均為 1，雙向 Gear 5、雙通道、Rate B。DiskPart 顯示六個 GPT 磁碟 Online，依次為 490 GB、12 MB、12 MB、8 MB、1972 MB、64 MB。

磁碟 0 至 5 分別列出 34、5、5、3、81、7 個分割區，共 135 個。磁碟 0 的第 34 區為 477 GB，起點 14411628544 bytes，類型 1b81e7e6-f50d-419b-a739-2aeef8da3335。與 boot34-kmsg.log 的 /data 對應 /dev/block/sda34 相符，未掛載或解密。DiskPart 的 Current Read-only State 與 Read-only 均為 No。驅動 UkeUfsTelemetry.ConfigFlags=1 表示已啟用唯讀策略，未向實體磁碟送出試寫。P1 仍需另驗證重複讀、並行、逾時、重設與拒寫。

WinPE 透過 UDP 50052 回報本輪位址 169.254.176.33，主機核對 KDNET 介面及鄰居 MAC 後建立 /32 路由。wpeutil reboot 三次均回到 Android 並恢復 ADB。

## P1 驗收範圍調整與 P2 源碼盤點

使用者選擇略過剩餘的唯讀 UFS I/O 驗收。此決定不代表 P1 通過，也不補做任何寫入測試。已完成的證據限於 winufs 啟動、六個 LUN/GPT 可列舉，以及唯讀設定旗標。

P2 源碼盤點顯示 winf2fs `core/f2fs_core.c` 的 `f2fs_inode_readable()` 對加密 inode 回傳 `F2FS_EUNSUPP`，`f2fs_readdir()` 對加密目錄同樣拒絕。`winufs` miniport 尚未實作 UFS ICE 金鑰配置。Windows 端尚無可用的 F2FS fscrypt/ICE/DUN 讀取路徑，因此不應將磁碟列舉結果解讀為 userdata 可讀或已解密。後續 P2 工作需先設計不暴露明文金鑰的受控上下文交接，再分別實作檔名、檔案內容及 inline-crypto 支援。此次沒有讀取 userdata 內容。

## 第 56、57 輪　SCM 與 ICE 探針、WinPE 快速上網

- 第 56 輪（CryptoProbe=1）：Windows 在 Gunyah 下可直接以 SMC 呼叫 TZ。ScmAvail=0x1F（SET_ICE_KEY_V2、CLEAR_ICE_KEY、DERIVE_SW_SECRET、SHM bridge 建立與刪除均可用），8 KiB 非快取區建立 bridge 再刪除均成功，CCAP 回報 64 個 keyslot。首次嘗試時 AuxiliaryOS 只拿到約 756 MB，映像推送 Broken pipe；重啟 Android 等 2 分鐘再 kexec 後正常。
- 第 57 輪（CryptoProbe=3）：IceProbe=0，ICE 版本 0x04000003，Fuse=0，BIST=0；UkeIceEnable=0，TZ_KM_STATUS=0x287（v2 就緒位全齊），HWKM IP 0x02020000（slot 偏移 0）。SHM 實體位址 0x8F504A000。ICE 寄存器在 Windows 下可安全存取，沒有藍屏，未裝載任何金鑰，未讀 userdata。
- 第 57 輪改用 pe57.cmd + netup.exe：wpeinit 開始至 pe-sshd 監聽 169.254.3.5 共 1.3 秒（第 52 輪為 92.9 秒）。winufs（oem0.inf）Started。ssh-time.log 少了「wpeinit end」一行，原因是 `rc=%wpe_rc%>>` 展開成 `rc=0>>`，cmd 將 `0>>` 當成 stdin 重導向，已在 bde6366 加空格修正。

## 第 58 輪　金鑰交接與 metadata 層透明解密

AuxOS `eecd2aa1a` 以 `qcom_ufs.key_handoff=1` 保留 0xEAE47000 一頁，開機時 keymint-ro-fbe 轉換 metadata、DE system、DE user0 三把包裝金鑰（各 100 字節）並寫入該頁，DE 驗證 system_de/0 列出 13 項。Windows 端 winufs `a03d18b`（1.0.0.14）：pnputil 顯示 UFS 第二段記憶體資源 0xEAE47000–0xEAE47FFF；UkeUfsKeyHandoff 解析 OK、3 把金鑰、userdata 起點 3518464、長度 125101051 塊（4 KiB），ICE 啟用、綁定、SCM 裝載皆 0，KmStatus 0x287。WinPE 以 rawread 讀 PhysicalDrive0 偏移 14411628544，塊 0、1 在 1024 處為 F2FS 魔數 0xF2F52010，即 metadata 層已在 ICE 解掉。全程唯讀，未讀任何檔案內容。之後 wpeutil reboot 回 Android，USB 重新共享給開發機。

## 第 59 至 64 輪　userdata 虛擬磁碟

winufs 在有金鑰交接時多報一個唯讀 LUN：合成 GPT（一個唯讀 Basic Data 分割區），分割區塊 1:1 映射到 LUN 0 的 userdata，經 metadata 金鑰解密。第 59–63 輪磁碟沒出現，原因依次為：虛擬 LUN 在 PassiveInitialize 才啟用，而 StorPort 只在那之前發一次 REPORT LUNS（UKEDIAG0 計數證實），BusChangeDetected 沒有觸發重掃；StorPort 自己的 REPORT LUNS 沒有 MDL，StorPortGetSystemAddress 失敗。另有兩個環境問題：開發機 adbkey.pub 無結尾換行使 adb_keys 拼成一行（偵錯主機 unauthorized），usbipd 強制 bind 須先 unbind 讓設備重新枚舉。第 64 輪（winufs 1.0.0.20，`4c549f3`）：Disk 6 477 GB，卷 D: 標籤 data、檔案系統 F2FS（f2fs.sys 由打包腳本註冊為開機服務），`dir D:\` 列出 /data 頂層目錄；DE 目錄內部仍需 FBE 金鑰。

## 第 65、66 輪　FBE 檔名與內容解密

winufs `8fa48eb`（1.0.0.21）把交接的 DE system、DE user0 兩把金鑰各綁一個 ICE slot，先在 passive 層以 SCM 導出 software secret。虛擬盤以 INQUIRY EVPD 0xC0 公佈金鑰識別碼和 secret，以廠商讀取 0xC1 指定金鑰與 DUN 讀出解密後的 userdata 塊。winf2fs `9c54563` 在掛載時讀 0xC0，把 secret 當成 hw-wrapped 主金鑰加入（檔名金鑰經內核 CNG 導出），加密檔案的內容改走 0xC1 直通。

- 第 65 輪：UKEDIAG0 FbeCount=2，兩把 FbeResult 都是 0。`dir D:\system_de\0` 列出真實檔名，但讀檔卡死，最後一個虛擬 LUN 命令是 0xC1。原因是直通 IRP 由 IoBuildDeviceIoControlRequest 建立，靠 APC 完成，而分頁讀取在 APC_LEVEL 執行，永遠等不到完成。已改用自己的完成例程（`f2fs_device_ioctl_inplace`）。
- 第 66 輪：rawread 讀 `D:\system_de\0\accounts_de.db` 第一塊，開頭為 `SQLite format 3\0`，塊內只有 107 種字節值，可見內容已解密。只看了檔頭，未讀其他內容。之後 wpeutil reboot 回 Android。

## 第 67–78 輪　從 /data 的 VHDX 啟動

- VHDX：make-vhdx.ps1 建 8 GiB 固定 4Kn VHDX（MSR、ESP、NTFS），vhdxput 以 pinned 檔放到 `/data/vhdx/pe.vhdx`。AuxOS 以 `qcom_ufs.userdata_view=1` 發佈解密的 userdata-view，vhdmap（kexec-win 0006/0008/0009）映射成 dm 盤，ESP 唯讀掛在 /mnt/esp，`efi create` 不帶 boot disk。
- 第 73 輪 adb 要手動授權：kexec-lkm 把 initrd 放進 4 MiB 沙盒塊，full-mem 只把 ≥ full_mem_min_pages（8192 頁）的連續段寫進 /memory，AuxOS 拒收 initrd（`initrd is outside available memory`）。kexec-auxos.sh 已加位址檢查，不合格時重新 load（winufs 90f97d1）。
- 第 73、75 輪 bootdebug：bootmgr 讀 VHDX 正常，winload 正常交出控制權，之後 NT KD 一直沒連上，手機重啟回 Android。winload 的「Failed to allocate memory from FW … 0xc0000225」是 AllocatePages(AllocateAddress) 被拒，winload 會改用別處，與失敗無關。
- 二分：第 76 輪 ufs66.img + userdata_view 同樣失敗；第 77 輪去掉 userdata_view，NT KD 正常，WinPE 起來。根因：發佈 view 後 readonly_key 一直綁定，`qcom_ufs_handoff_stop` 返回 EBUSY，交接提交階段 panic。已修（AuxOS 7df505726，test78）。
- 注意：/data/vendor/diag 的 last_kmsg、last_hyplog 這幾輪都是舊內容（同一次 2404 s 的 WDT bite），不能當這幾輪的證據。
- 第 78 輪：test78 + userdata_view，越過交接，Windows 藍屏 UNMOUNTABLE_BOOT_VOLUME。原因是 winufs userdata 虛擬盤寫保護（MODE SENSE WP），NTFS 無法以讀寫方式掛載系統卷。
