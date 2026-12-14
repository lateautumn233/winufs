# Warsaw 的 KDNET USB EEM

[離線映像與 AuxOS 建置](offline.md)

## 連線條件

Windows 偵錯主機直接接管 USB EEM 介面，USBNet 標頭編碼設為 Auto。離線 BCD 的 `HostIp` 填入這張介面的 IPv4 單播位址。以下以 `169.254.3.4/16` 為例，其他主機請按實際位址調整。目標端使用 DHCP，UDP 埠為 50000，DBG2 索引為 1。

## 偵錯媒體

使用微軟的 [KDNET-EEM-USB](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-kernel-mode-debugging-over-usb-eem-arm-kdnet)。使用 DWC3 裝置模式，USB 線連到開發機，手機不需要 LAN。單獨製作診斷磁碟，原 BYDJ 救援副本保留。

1. 在 Windows 開發機的新工作目錄放入 `prepare-kdnet.ps1`、`set-kdnet-bcd.ps1`、`listen-kdnet.ps1`、`p0-start.cmd`。使用系統管理員權限，需有 7-Zip、DISM 和 Microsoft WinDbg。
2. 執行以下命令。第一步匯出 Windows PE ARM64 索引 1、設為可開機並停用 storufs。第二步只設定工作目錄下的離線 BCD。預設產生新金鑰，需重新打包並重啟偵錯器。為同一輪對照保留原金鑰時加上 `-KeepKey`。

```powershell
.\prepare-kdnet.ps1 -Iso F:\Library\Downloads\Win11_25H2_English_Arm64_v2.iso
.\set-kdnet-bcd.ps1 -Eem -HostIp 169.254.3.4
```

   `-BootDebug` 設定 `{default}` 的 winload 偵錯，`-BootManagerDebug` 設定 `{bootmgr}` 並把 EFI 版 Qualcomm 模組放入兩個 EFI 啟動目錄。核心 `debug` 獨立開啟。`-Eem` 另將 `{bootmgr}`、`{default}` 和 `{dbgsettings}` 的 loadoptions 設為 EEM，未指定時清除值恰為 EEM 的設定。若已有自訂選項，腳本會拒絕覆蓋。

3. 安全複製 media 至 Linux 的 `out/kd/media`。在主機執行 `umask 077` 和 `scripts/make-p0-disk.sh out/kd/media out/kd/kd.img`，核對兩端 SHA-256。BCD、鏡像、偵錯器命令列和原始日誌均視為敏感資料，不納入 Git。
4. 執行 `./listen-kdnet.ps1`，確認 UDP 50000 由對應的 kd.exe 監聽。預設 600 秒後結束。設定為 NET、DHCP Yes、busparams 1。將 `-HostIp` 設為 Windows 偵錯主機 USB-EEM 介面的實際 IPv4，這台主機為 `169.254.3.4/16`，標頭編碼保持 Auto。Windows USBNet 的 EEM 裝置應由直接接線的開發機持有。不要將它轉發到 Linux，也不要關閉全機防火牆。

## USB 交接

1. 依[離線流程](offline.md)建置並載入 AuxOS，在 `AUXARGS` 加入 `warsaw_kdnet=1`。確認 UFS 防寫已啟用。
2. 透過 AuxOS ADB 將 KDNET 映像傳到 RAM，以唯讀 loop 掛載 ESP。建立 native kexec Runtime 後停在 `efi info`，跳過一般啟動命令。
3. 確認 Windows 上的 KD 已監聽。在 AuxOS 的 root shell 執行下列命令，將 2 換成實際 Runtime 編號。交出 USB 後 ADB 會中斷。核心不會定時重啟，若交接停滯可能需要長按電源鍵恢復。

```sh
killall -STOP desktop-session
killall -TERM window-manager notificationd assistive desktop-shell
sleep 1
setsid -f nohup efi run --runtime 2 --debug-yield /mnt/esp/EFI/Boot/bootaa64.efi </dev/null >/run/kd-result 2>&1
```

AuxOS 原生 DT 提供 UART 和 DWC3 的 DBG2 項。Warsaw 主埠為 `\_SB_.URS0` 的高速模式，索引 1、類型 8003、子類型 5143、OEM 148 位元組。原生 EFI 僅在交出控制器後檢查 DBG2 視窗並映射 DWC3 與 QSCRATCH。暫時使用直接 DMA 的路徑要求主控制器、獨立的 SID 0x40 與無其他使用者的上下文。若 EFI 返回，重新啟用原本的轉譯。

## 驗收

確認 Windows 枚舉 `045E:064D`，KD 顯示 `Kernel Debugger connection established.`，且 `vertarget` 和 `r pc` 能讀出目標版本和暫存器。監聽腳本會執行這些命令並以 `g` 繼續。手動偵錯時請先結束占用同一埠的監聽程序。

若已有雙向資料但無法握手，核對 EEM 介面位址、離線 BCD、監聽埠及配對金鑰。

若 EEM 已枚舉而 RX 持續為零，下一步只追蹤該裝置的 USB Bulk IN 完成狀態和長度，與交接時間比對。若有傳輸完成但網卡未收包，核對 EEM 封裝。若無資料完成，檢查目標 DWC3 端點與 DMA 事件。僅憑網卡計數不能判定手機有沒有送出 USB 資料。

## 主機 USB 傳輸統計

在 Windows 11 x64 開發機的系統管理員 x64 Native Tools Command Prompt 編譯及執行。先確認手機實體路徑仍是 PCI 00:14.0 下 USB(2)#USB(4)，對照同一時間的 usbipd 裝置身分。換孔需調整程式中的路徑。於 RAM 驗證完畢後、啟動 EFI 之前開始取樣。

```bat
cl /EHsc /std:c++17 trace-warsaw-ucx.cpp
trace-warsaw-ucx.exe 119 > ucx.txt
```

工具使用 UCX 即時 ETW，開啟 Default、Rundown 和 HeadersBusTrace，在記憶體依控制器、埠路徑和 Bulk pipe 篩選。沒有啟用 payload 或寫入 ETL。每筆依序記錄 Windows FILETIME 毫秒、端點、送出或完成、USBD 狀態和位元組數。只統計 045E:064D 各段，排除相同連接埠先後出現的 AuxOS 和 Android。確認結尾 stop、lost 和 buffersLost 為零。若中途強制關閉，使用 `logman stop WinufsWarsawUCX -ets` 停止本工具的工作階段。
