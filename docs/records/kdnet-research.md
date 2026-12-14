# Warsaw USB KDNET 零收包排查

[操作](../kdnet.md) · [實測](progress.md) · [I20](issues.md)

## 已知限制

手機 Android 裝置樹 `/sys/firmware/devicetree/base/soc/ssusb@a600000/dwc3@a600000/maximum-speed` 讀值為 `high-speed`。這描述目前平台配置，不能由此判斷實體走線。依 [Linux DWC3 core.h](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/core.h) 解讀 DSTS，速度為低三位，鏈路狀態為位元 21 至 18。篩選四個端點啟用的 `eps=f` 樣本如下。

| 輪次 | DBG2 | HS 及 ON | 其餘樣本 |
|---|---|---|---|
| 15 | 1 | 94 | 0 |
| 16 | 1 | 73 | 1 筆 speed=1、link=4 |
| 17 | 1 | 79 | 1 筆 speed=1、link=4 |
| 18 | 2 | 57 | 1 筆 speed=4、link=4 |

第 18 輪的單筆 speed=4 未伴隨有效鏈路，缺乏持續 SuperSpeed 的證據。第 19、20 輪關閉雙 bootdebug，取樣在 EFI 交接時結束，無從觀察核心接手後的端點。

[微軟 USB EEM 指引](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-kernel-mode-debugging-over-usb-eem-arm-kdnet) 列出 USB 3.0 主機埠及標準 A 到 C 線，範例使用 169.254.255.255、DHCP No。現有路徑經 Hub，不能直接套用該文件的連線保證。索引 2 選擇另一份初始化資料，不能單獨提高協商速度。

## 優先驗證

1. 固定第 16 輪映像、主機 Auto、UDP 50005 和雙 bootdebug。先在原路徑對時 UCX、USBXHCI 和 USBHUB3 的端點錯誤與移除時間，僅保留目標裝置的狀態、長度及時間。開發機 SDK 10.0.26100.0 的 `shared/usb.h` 指出 `c0000011` 為 XACT_ERROR，`c0010000` 為 CANCELED。若只在裝置離線時報錯，不能歸因於線材。若在線時反覆報錯，先換同線直連主機原生埠，重新確認 UCX 的 PCI 與 USB 路徑篩選，再單獨換線。參見[微軟 USB ETW](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/usb-event-tracing-for-windows)。
2. 在同一基線唯讀取樣 GUSB2PHYCFG0、DCTL、DEPCMD。記錄 SUSPHY 位元 6、ENBLSLPM 位元 8 和 CMDACT 位元 10。每秒取樣只能看到持續狀態。若省電位元持續開啟，再以診斷版單獨對照重置後清除兩位的效果，維持原本 VBUS 和速度設定。[Linux gadget.c](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc3/gadget.c) 在 HS/FS 發端點命令前暫清兩位，命令後恢復。[Exynos 移植提交](https://github.com/vizPilot/exynos8895-woa/commit/8fc599fe971414cfd4815c468e1d14afa71dcb47) 以 DBG2 FIX2 phase 1 處理相同模組重置後的 PHY。該案例針對命令等待，Warsaw 已枚舉且尚無 CMDACT 持續卡住證據。
3. 驗證實際序列化 DBG2。依 AuxOS `kernel/drivers/base/acpi/dt/dbg2.c`，兩個 GAS 的名稱起點為 54，去除填充後的 `\_SB.URS0` 含 NUL 共 10 位元組，預期 OEM 起點 64、長度 148、整筆 212。偏移相對每筆裝置資料起點。檢查兩筆實際輸出的控制器類型、FIX2、寫入數與 USBC，特別核對 VBUS 寫入時機。[K40 成功案例](https://github.com/zhishixuebao-0791/K40_Win11/commit/5d2721e55d6668457da7cd84d6d82538f12b71d2) 修正 OEM 錯位；Warsaw 的偏移欄位和複製目的地共用同一計算，目前未證實有相同缺陷。[Apollo 案例](https://github.com/aTechGeekDev/renegade-apollo/commit/dc40dfd1f6d91318c592b82cf7a2997256ce2a2e) 也說明控制器編號依表格順序而定。

## 驗收

優先取得 045E:064D 在線時成功且非零的 Bulk IN 完成，再核對 EEM RX、UDP 收包及 KD 目標版本。首個 TRB 全零無法代表整個傳輸環。Android ADB 重新枚舉後的成功事件獨立統計。以上為研究結論，未執行新的硬體修改。
