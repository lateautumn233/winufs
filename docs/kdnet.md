# Warsaw 的 KDNET USB EEM

[零收包排查與來源](kdnet-research.md)

[進度](progress.md) · [問題](issues.md) · [離線映像](offline.md)

## 偵錯媒體

使用微軟的 [KDNET-EEM-USB](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-kernel-mode-debugging-over-usb-eem-arm-kdnet)。使用 DWC3 裝置模式，USB 線連到開發機，手機不需要 LAN。單獨製作診斷磁碟，原 BYDJ 救援副本保留。

1. 在 Windows 開發機的新工作目錄放入 `prepare-kdnet.ps1`、`set-kdnet-bcd.ps1`、`listen-kdnet.ps1`、`p0-start.cmd`。使用系統管理員權限，需有 7-Zip、DISM 和 Microsoft WinDbg。
2. 執行以下命令。第一步匯出 Windows PE ARM64 索引 1、設為可開機並停用 storufs。第二步只設定工作目錄下的離線 BCD。預設產生新金鑰，需重新打包並重啟偵錯器。為同一輪對照保留原金鑰時加上 `-KeepKey`。

```powershell
.\prepare-kdnet.ps1 -Iso F:\Library\Downloads\Win11_25H2_English_Arm64_v2.iso
.\set-kdnet-bcd.ps1 -BootDebug -BootManagerDebug
```

   `-BootDebug` 設定 `{default}` 的 winload 偵錯，`-BootManagerDebug` 設定 `{bootmgr}` 並把 EFI 版 Qualcomm 模組放入兩個 EFI 啟動目錄。核心 `debug` 獨立開啟。`-Eem` 另將兩個項目的 loadoptions 設為 EEM，未指定時清除值恰為 EEM 的設定。若已有自訂選項，腳本會拒絕覆蓋。

3. 安全複製 media 至 Linux 的 `out/kd/media`。在主機執行 `umask 077` 和 `scripts/make-p0-disk.sh out/kd/media out/kd/kd.img`，核對兩端 SHA-256。BCD、鏡像、偵錯器命令列和原始日誌均視為敏感資料，不納入 Git。
4. 執行 `./listen-kdnet.ps1`，確認 UDP 50005 由對應的 kd.exe 監聽。預設 600 秒後結束。設定為 NET、169.254.255.255、DHCP No、busparams 1。Windows USBNet 的 EEM 裝置應由直接接線的開發機持有。不要將它轉發到 Linux，也不要關閉全機防火牆。

## Fastboot 暫時啟動 AuxOS

第 22 輪使用 `out/warsaw/build-kd/kernel.kern` 經 gzip -1 壓縮，附上從 `~/kexec/tmp/direct-ufs/Image.gz-dtb` 提取並核對型號為 Warsaw SM8750 的 DTB。合併檔 `out/warsaw/aux21.gz-dtb` 的 SHA-256 為 `04f1a5466ec4ea510cfb63ed53d73d4e2ad7483f9e8f1c883a376cca56271e66`。取得實機授權且確認 DroidVM 停止、手機進入 bootloader、序號一致後，在持有 fastboot 介面的主機執行。

```sh
run_id=$(date +%s)
fastboot -s PHONE-SERIAL boot out/warsaw/aux21.gz-dtb out/warsaw/build-kd/initramfs.cpio --cmdline "arm_smmu.handoff=1 panic=10 earlycon=msm-geni,0xa9c000 bootserial=ramoops qcom_ufs.readonly=1 warsaw_kdnet=1 efi_trace_errors p0_watchdog_run=$run_id"
```

核對 AuxOS ADB 和 UFS 防寫後沿用 RAM 映像流程。直啟只替換 Android 到 AuxOS 的第一段，AuxOS 內部 EFI 仍用 native kexec handoff。直啟沒有 Android kexec_lkm 分界，回收時需對照本輪編號、啟動參數與 EFI commit。

## USB 交接

- 依[離線流程](offline.md)建置 `P0_PROBE=1` 版本。使用 `MEM=64` 並確認 kernel、initrd、DTB 在同一個連續 64 MiB 區塊。保留唯讀 UFS、低碎片配置與看門狗，在 AUXARGS 加入 `warsaw_kdnet=1 p0_watchdog_run=<本次非零編號>`。實機切換需確認已獲授權且 DroidVM 停止。每次使用新編號。
- 從 Windows 經 AuxOS ADB 使用 `stage-p0-ram.ps1` 傳送本次 kd.img，指定新摘要和 `-CopyTool`。核對 RAM 回讀、唯讀 loop 及 ESP。在 native kexec Runtime 指定 `--boot-disk loop0`，依實際回傳的裝置和 Runtime 編號調整。
- 以下以 Runtime 2 示範。執行前確認 host 正在監聽。USB 交出後 ADB 會中斷，必須把 EFI 用戶程序從 ADB 工作階段分離。

```sh
killall -STOP desktop-session
killall -TERM window-manager notificationd assistive desktop-shell
sleep 1
setsid -f nohup efi run --runtime 2 --debug-yield /mnt/esp/EFI/Boot/bootaa64.efi </dev/null >/run/kd-result 2>&1
```

AuxOS 原生 DT 提供 UART 和 DWC3 的 DBG2 項。Warsaw 主埠為 `\\_SB_.URS0` 的高速模式，索引 1、類型 8003、子類型 5143、OEM 148 位元組。原生 EFI 僅在交出控制器後檢查 DBG2 視窗並映射 DWC3 與 QSCRATCH。暫時使用直接 DMA 的路徑要求主控制器、獨立的 SID 0x40 與無其他使用者的上下文。若 EFI 返回，重新啟用原本的轉譯。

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

這次省略 NODHCP，回讀為 DHCP Yes。基線腳本預期 DHCP No，應分開使用。打包後從該工作目錄啟動監聽，再核對 UDP 50000。測試用固定金鑰不要用於其他環境。

使用者提供的《WinDbg KDNET 操作手冊》第 2 節記錄 Piano 以 `busparams=2` 成功，未記錄該次位址與連接埠。Warsaw 實機 DBG2 索引 1 與 2 均指向 URS0、基址 `0xa600000`。AuxOS 的 `kernel/drivers/usb/dwc3/acpi.c` 分別套用 High Speed 與 SuperSpeed 初始化設定，包含不同的 DCFG、DCTL 及 VBUS 處理。索引 2 不保證實體線路能協商到 SuperSpeed。

對照第十六輪時只改離線副本的 `busparams`，保留金鑰、雙 bootdebug、核心 debug、主機 Auto 及同一條線。分別記錄 EEM 枚舉、Bulk IN 成功位元組與 KD 連線。若要單獨測試核心偵錯，再另做關閉雙 bootdebug 的對照組。

## 驗收

分別核對 DWC3 交出、主機 `045E:064D` 枚舉、EEM 收發計數、kd.exe 印出的目標版本及暫存器。等待連線訊息或僅有網卡 Up 均不足以驗收。回到 Android 後使用 `python3 scripts/check-p0-log.py <編號> <kmsg 檔>` 核對本輪編號與階段。

若 EEM 已枚舉而 RX 持續為零，下一步只追蹤該裝置的 USB Bulk IN 完成狀態和長度，與交接時間比對。若有傳輸完成但網卡未收包，核對 EEM 封裝。若無資料完成，檢查目標 DWC3 端點與 DMA 事件。僅憑網卡計數不能判定手機有沒有送出 USB 資料。

## 主機 USB 傳輸統計

在 Windows 11 x64 開發機的系統管理員 x64 Native Tools Command Prompt 編譯及執行。先確認手機實體路徑仍是 PCI 00:14.0 下 USB(2)#USB(4)，對照同一時間的 usbipd 裝置身分。換孔需調整程式中的路徑。於 RAM 驗證完畢後、啟動 EFI 之前開始取樣。

```bat
cl /EHsc /std:c++17 trace-warsaw-ucx.cpp
trace-warsaw-ucx.exe 119 > ucx.txt
```

工具使用 UCX 即時 ETW，開啟 Default、Rundown 和 HeadersBusTrace，在記憶體依控制器、埠路徑和 Bulk pipe 篩選。沒有啟用 payload 或寫入 ETL。每筆依序記錄 Windows FILETIME 毫秒、端點、送出或完成、USBD 狀態和位元組數。只統計 045E:064D 各段，排除相同連接埠先後出現的 AuxOS 和 Android。確認結尾 stop、lost 和 buffersLost 為零。若中途強制關閉，使用 `logman stop WinufsWarsawUCX -ets` 停止本工具的工作階段。

## 裝置端取樣

若 `in` 最低四位為 7，最後命令為 UpdateTransfer，其參數不能作為描述符位址。此時不輸出 TRB 欄位，無法據此判斷 IN 端點是否有待傳資料。

`P0 IN` 僅檢查實體端點 3 最後一次成功 StartTransfer 所指的首個 TRB。要求 16 位元組對齊、受管理 RAM 及正常記憶體映射。取樣不追蹤資料指標。`hwo` 表示硬體所有權，`type` 為描述符類型，`remaining` 是長度欄位，`status` 是 TRB 狀態，`high` 表示描述符位址是否高於 4 GiB。首個 TRB 未必仍是目前硬體處理的位置，需和同一時段的 UCX 完成事件對照。

診斷補丁的 Gunyah 看門狗監督執行緒每秒嘗試一次非阻塞取樣，限已交出的 Warsaw 主控制器。在 EFI 交接凍結監督執行緒後取樣結束。搜尋本輪 kmsg 的 `P0 DWC3` 行。欄位 `sts`、`eps`、`events` 對應 DSTS、DALEPENA 和 GEVNTCOUNT0 待處理位元組數。`out` 和 `in` 對應實體端點 2、3 的 DEPCMD，分別對照 USB 0x01 與 0x81。除 events 外皆為十六進位。取樣不會清除事件或寫入端點，單次讀數也無法證明傳輸已完成。
