# 驗證進度

[主計畫](../plan.md) · [問題](issues.md) · [儲存設計](../storage.md)

## 第 28 輪測試 DWC3 KDNET TX FIFO

`1797173927` 使用增加 EP1 IN TX FIFO 設定的診斷版。EFI handoff 前記錄 `ram=3462`、`mdw=8`、`GTXFIFOSIZ(0)=0x43`、`GTXFIFOSIZ(1)=0x438105`，表示 FIFO 1 已設定。EFI service 計數仍為 11，最後一次是已返回的 service 132；ELR/LR 與第 27 輪相同，返回 RVA 為 `0x53980`。直到 USB probe 在 256.739 秒逾時，DWC3 樣本均為 `eps=0 events=0`。Windows 主機未出現 KDNET/EEM 網卡，仍只看到 Android ADB 介面；`ucx28.txt` 為空。Android 已恢復，並已回收本輪核心、Hypervisor 和 AuxOS 日誌。

IDA 對照本輪所用 `bootaa64.efi` 確認 RVA `0x53980` 是 `EfiPrintfArgList` 中 `ConsoleOut->OutputString` 間接呼叫後的返回位址。該函式在呼叫輸出前執行 `BlpArchSwitchContext(1)`，輸出返回後下一步執行 `BlpArchSwitchContext(0)`。日誌的 service 132 返回標記與這個位置相符。這使返回後的 context 切換值得優先觀測，但仍沒有直接證據證明它停滯。

這次 FIFO 修正沒有推進到 USB 端點建立或 Windows 接管，因此仍不能判定 FIFO 設定是否是有效因素或錯誤是否只在 FIFO。目前證據將診斷重點留在 EFI service 返回後的 Windows Boot Manager 路徑。尚無 ResetSystem 或 ExitBootServices 記錄，也沒有 WinPE/KDNET 成功證據。此輪程式碼仍未修復問題，無修復提交。

為了讓下一次測試能觀察 EFI service 以外的執行進度，診斷補丁現會每秒記錄最近一次 EL1 原生執行的進入 PC，以及退出原因、PC、PSTATE、ESR、FAR 和向量。此變更已套用檢查及 AuxOS 定向建置通過，產物位於 `out/warsaw/build-warsaw/kernel.kern`。尚未部署或實機驗證，不能視為修復。

後續修正將 native 進入標記移到 `efi_native_run()` 中、CPU0 綁定和 native frame 載入完成之後，排除 `EAGAIN` 重試造成的假進入計數。新的建置於 23:43 完成，符號表包含 `watchdog_p0_native_enter_sample`、`watchdog_p0_native_exit_sample` 和 `efi_native_run`。仍未部署，這是診斷改進，不是功能修復。

## 第 27 輪將 EFI caller LR 對映到 bootaa64.efi

`1797170222` 使用 Android kexec，UFS 在探測前啟用唯讀，救援映像 RAM 副本回讀驗證通過，loop0 和 ESP 唯讀。Android 已恢復，透過 `~/kexec/scripts/auxlog.sh` 取回 `~/kexec/tmp/auxlog-1213-220312/last_kmsg` 和 `aux.log`。

日誌中的 11 次 EFI service trap 最後一筆仍為已返回的 service 132（provider method）。caller LR `0x9361db980`、loaded-image base `0x936188000`，換算 RVA 為 `0x53980`。在提取的 `out/p0/bootaa64.efi` 上以 IDA 分析，映像 RVA `0x53980` 對應 `EfiPrintfArgList` 的 Console Output 間接呼叫返回位置，下一條指令是 `MOV W0,#0`，之後呼叫 `BlpArchSwitchContext(0)`。該函式會在目前 context 非 0 時進入 `ArchSwitchContext`，切到 `ApplicationExecutionContext`；其路徑會操作 EL 層級、頁表暫存器和例外狀態。這使 context transition 成為值得觀察的位置，但目前尚不能確認卡住點是否在其中。

此輪約 94 秒沒有新的 EFI service trap，未見 ResetSystem、ExitBootServices 或 Windows 接管證據；USB probe 在 213.484 秒超時，手機回到 Android。解析器對原始 `last_kmsg` 的本輪事件摘要驗證通過。

## 第 26 輪取得 EFI caller LR

`1797169179` 使用記錄 EFI trap ELR 與 caller LR 的診斷核心，SHA-256 `ae3691318daea8a2e3411dc4e085c609c2c01eb45517f58e1b153ebcb5240639`。AuxOS RAM staging 的 `p0-copy` 回讀驗證通過，loop0 和 ESP 都是唯讀；UFS 防寫在裝置探測前生效。使用 Android kexec，未使用 Fastboot。

`~/kexec/tmp/auxlog-1213-215222/aux.log` 顯示 EFI 開機磁碟在 528.071 秒建立。11 次 EFI service trap 的最後一筆是 service 132（provider method），已返回。ELR 為 `0x8cc141030`，caller LR 為 `0x8cc1db980`。每秒樣本直到 622.969 秒 probe 超時都保持不變，沒有 ResetSystem 或 ExitBootServices 記錄。手機自動回到 Android。

caller LR 是 EFI 映像內的返回位置候選，ELR 位於 EFI service stub。第 27 輪已補上 loaded-image base，並將 caller LR 映射至 bootaa64.efi 的 EfiPrintfArgList。後續需確認 Console Output 返回後，BlpArchSwitchContext(0) 與其 ArchSwitchContext EL transition 是否完成。

## 第 25 輪 EFI 停止發出服務呼叫

`1797168333` 使用新增 EFI service 進度樣本的診斷核心，SHA-256 `0ecbd02ef1062ba474d9fe5ca6e5f78aa44d2045a2d448e73107311eae79de32`。AuxOS ADB staging 的 `p0-copy` 回讀雜湊通過，loop0 和 FAT32 ESP 皆唯讀；核心日誌確認 UFS 防寫先於裝置探測啟用。使用 Android kexec，沒有用 Fastboot。

從 `~/kexec/tmp/auxlog-1213-213423/aux.log` 取回的日誌顯示，EFI 開機磁碟在 314.777 秒建立。接下來每秒樣本都維持在 11 次 EFI service trap，最後一個是 service 132（provider method），且該次已返回。之後約 94 秒沒有新的 service trap。這輪沒有 `ResetSystem` 記錄，也沒有 ExitBootServices 或 Windows 接管證據。P0 USB probe 在 409.629 秒超時，手機自動回到 Android。

這表示目前觀察到的停滯點在最後一次 EFI provider method 返回之後、下一次 EFI service trap 之前。service call progress 樣本已確認後續沒有 trap；第 26 輪再讀取 LR/ELR，取得映像內返回位置候選。尚未換算 RVA 或定位停滯指令。

## 第 24 輪 EFI ResetSystem 日誌回收

`1797165867` 使用加入 ResetSystem type/status/data-size 日誌的 AuxOS kernel，SHA-256 `6e3b6f05b22861b21fd91defd5912cf4b8451f52a3cf506130a16ac9be290f38`。回收的 `~/kexec/tmp/auxlog-1213-211108/aux.log` 顯示 EFI 開機磁碟在 1283.032 秒建立，之後 DWC3 host 持續運行至 1376.948 秒 USB probe 超時。沒有 `ResetSystem` 或 ExitBootServices 記錄，仍無 Windows 接管證據。先前文件所記「未回收」已更正。

## 第 23 輪 Android kexec 回到 AuxOS

`1797164067` 的 `out/p0/boot23-kmsg.log` 顯示，282.749 秒建立 EFI 開機磁碟，286.185 秒 EFI 呼叫 `ResetSystem`，286.270 秒 AuxOS 收回 DWC3，接著 ADB 重新配置。376.726 秒 USB 探測才超時。未見 ExitBootServices。使用者看到疑似 Recovery 畫面，尚無畫面錯誤碼。

`scripts/check-dbg2.py --log out/p0/boot23-kmsg.log` 驗證兩筆 URS0 的 148 位元組 OEM 資料，分別為 core 0 的 HS 和 SS，各三筆修正。未開 PHY 清除，三次取樣均為 `GUSB2PHYCFG=0x00102400`，位元 6、8 已為零。未驗證交接後狀態。

診斷補丁已加上可選 `warsaw_kdnet_phy_clear=1`，對 HS/SS OEM fixup 追加 `0xc200 &= 0xfffffebf`，遮罩會清 bit 6、8；DBG2 實際序列化資料也會逐位元組記錄。離線檢查得到預期四筆 fixup。第 23、24 輪都設為 `warsaw_kdnet_phy_clear=0`，且基線取樣的兩個目標位元已為零，故硬體啟用此修正後的結果仍待測。

## Warsaw fastboot 直啟

- 第 21 輪 `1797160473` 由 fastboot 暫時啟動，核心日誌在 1.704 秒的 apps-smmu 探測中斷，隨後回到 Android。
- 第 22 輪 `1797160624` 補上 `arm_smmu.handoff=1` 後進入 AuxOS。確認 UFS 探測前防寫、kd20.img 回讀、loop0 和 ESP 唯讀。EFI 執行 bootaa64.efi，DWC3 SID 0x40 使用 context 3。停止 20 個 DMA 來源和 7 顆次要 CPU 後完成 ExitBootServices（1004 ms）。已記錄準備跳轉 EL1，尚無 WinPE 核心或桌面證據。主機枚舉 045E:064D，兩筆 Bulk IN 分別以 c0000011 和 c0010000 完成，皆零位元組。UCX 無事件遺失，UDP 50000 的 KD 未握手。Android 和 ADB 已恢復。全程未刷寫分割區或變更分割區表。

## 2026-12-13　P0 KDNET USB EEM

- 第十八次 `1797158242` 以第十六次為基準，改為 DBG2 索引 2。雙 bootdebug、核心 debug 開啟，主機 Auto，UDP 50005。ExitBootServices 981 ms。58 筆端點啟用取樣中有 5 筆待處理事件為 4 位元組，事件類型未確認。未見有效 Bulk IN，KD 未連線。
- 第十九次 `1797158558` 保留索引 2，停用兩個 bootdebug，核心 debug 保留。ExitBootServices 984 ms。交接前 11 筆取樣均為 eps=0。兩段 USB 連線共四筆 Bulk IN 完成均為零，KD 未連線。
- 第二十次 `1797158898` 使用獨立副本 kd20.img，SHA-256 `41b143bc01f1c96d23a2e08f24f0756c7a313d365ef3b2b100d59019fda4d181`。依提供的指令設定索引 1、UDP 50000、DHCP Yes、顯式 kdnet.dll 及兩處 EEM，保留雙 bootdebug 關閉。確認主機 KD 監聽 50000。ExitBootServices 996 ms，交接前 10 筆 eps=0。兩段 EEM 共四筆 Bulk IN 均零位元組，Android 恢復後的 ADB 完成事件另計。KD 等待連線。三輪均使用唯讀 RAM 映像和 UFS 防寫，Android 開機完成。

第十六次預檢時，Android 長時間執行後，`full_mem_min_pages=8192` 取得 761 MiB，降至 1024 時為 1000 MiB。卸載 kexec_lkm，經授權正常重啟後恢復 8192 門檻，切換前有 9269 MiB、78 段。

- 第十六次 `1797156716` 沿用第十二次 RAM 映像。主機 Auto 模式下四段 EEM 的八筆 Bulk IN 完成均為零位元組，UCX 無事件遺失。啟用後 74 筆取樣均為 `eps=f events=0 out=20107 in=30107`。IN 命令為 UpdateTransfer，故略過描述符讀取。ExitBootServices 耗時 986 ms，KD 未連線。

- 第十七次 `1797157673` 暫設主機標頭為 EEM。80 筆啟用後取樣均為 `in=30106`，首個 TRB 的 hwo、type、remaining 和 status 都是零。不能由此推定整個傳輸環為空。四段 EEM 的八筆 Bulk IN 完成均為零位元組，排除 Android 回來後的 ADB 流量。ExitBootServices 耗時 989 ms，KD 仍等待連線。主機已恢復 Auto，Android 開機完成。

- 使用[獨立偵錯映像](../kdnet.md)，來源是 Windows 11 25H2 ARM64 v2 的 WinPE 索引 1。離線檢查 `kdnet.dll` 26100.7705、`kd_8003_5143.dll` 26100.7309、`winload.efi` 26100.8036。從提交後的 WIM 取出 SYSTEM，確認 storufs Start=4。原 BYDJ 副本保持原樣。
- 第六次沒有可匹配的新日誌。第七次在 USB 交接前增加期限，取得 DWC3 停止逾時紀錄。第八次使用 `6bda573` 排空端點與事件後，成功交給 EFI。主機讀取裝置描述符失敗，AuxOS 回報 SID 0x40 的兩次 SMMU 轉譯故障。
- 第九次 `1797106995` 使用 `e3ae8a0`，Windows 主機成功枚舉 `045E:064D`，取得 169.254.3.4/16。第十次 `1797107304` 使用 `153e0c4`，確認一致性屬性與重複交接修正，已無先前的 context 49 釋放錯誤。
- 第十一次 `1797107780` 開啟 bootmgr 和 winload 的 bootdebug，核心 debug 維持開啟。USB 交出約一秒後 EEM 已枚舉。95 秒期限未觸發，交接保留 30 秒看門狗。EFI 曾回報 busy 及未識別載入器，後續重試完成裝置停止和 Runtime 啟用，ExitBootServices 耗時 977 ms。主機 RX 仍為零，kd.exe 等待連線，未驗證 Windows 核心接管。
- 第十二次 `1797108141` 另在兩個啟動項設定 `loadoptions EEM`。映像 SHA-256 為 `d805df334b5a948588a37e071e1d8de02b894205762caf93ae1a14219348dfdb`。主機在交出 USB 後約 2、37、70 秒枚舉 EEM，三段 RX 均為零。約 70 秒完成 EFI 交接，ExitBootServices 耗時 1000 ms，已記錄即將跳入 EL1。看門狗重啟後 Android ADB 恢復。
- 第十三次 `1797108509` 沿用第十二次映像，僅在主機將 USBNet 10.0.26100.9818 的標頭格式暫設為 KDNET-EEM。已確認 480 Mbps、三次枚舉、所有取樣 RX 0，kd.exe 監聽 UDP 50005 仍等待連線。USB 交出後約 56 秒完成 EFI 交接，ExitBootServices 耗時 983 ms。確認 30 秒看門狗已保留，Android 開機完成、ADB 恢復，網卡設定已還原 Auto，偵錯器已停止。兩輪皆使用唯讀 RAM 磁碟，未改動手機分割區表。
- 第十四次 `1797108953` 使用 `e7f5949` 的 UCX 工具。Android ADB 對照可見雙向非零完成。主機 Auto 模式下四段 045E:064D 各有兩筆 10240 位元組的 0x81 請求，皆到斷線才回報 0 位元組，狀態各為 c0000011 和 c0010000。0x01 共 343 筆成功，合計 50403 位元組。無 ETW 事件遺失。ExitBootServices 耗時 989 ms。尚無成功的 Bulk IN 完成可交給網卡。
- 第十五次 `1797109180` 沿用第十二次 RAM 磁碟，加入 DWC3 取樣並暫設主機標頭格式 EEM (2)。119 秒 UCX 視窗只涵蓋首段與第二段部分時間。這兩段各成功完成 14 筆 OUT，未見成功 IN。95 筆裝置取樣中，啟用後的 94 筆均為 `eps=f events=0 out=20107 in=30106`。命令低位分別為 UpdateTransfer 和 StartTransfer，無法由最後命令推斷實際傳送量。第 96 秒監督執行緒停止餵狗，第 118 秒 EFI commit 再餵一次，ExitBootServices 耗時 986 ms。已確認 Android 開機、網卡還原 Auto、KD 監聽停止。兩次皆未改手機分割區表。

## 2026-12-13　P0 第五次實機交接

- 第四次手動重啟後，最新核心轉存時間 03:24:56 早於 03:34:49 的切換。核心與 Hypervisor 轉存分別與第二次測試的檔案完全相同，無法判定第四次交接狀態。
- 第五次使用診斷模式，編號 `1797104931`。切換前 9680 MiB、73 段，DroidVM 已停止。AuxOS 偵測到 initrd 在可用記憶體範圍外，改用直連 ADB 將 `p0-copy` 傳到私有 tmpfs。救援磁碟回讀通過，loop 和 ESP 均唯讀。UFS 探測前已啟用唯讀防護，未修改實體分割區表。
- 首份 EFI 映射 218 段、371 個描述符。Runtime 2 辨識 bromine loader。181.107577 秒進入 EFI commit，181.116999 秒完成裝置停止，181.117408 秒確認停止 20 個 DMA 來源與 7 個次要 CPU。181.119861 秒啟用 Runtime Services，ExitBootServices 耗時 987 ms。181.120014 秒出現 `kexec-arm64: entering EL1`，地址截斷。這行由 AuxOS 在跳轉前寫入。
- 保留 Gunyah 看門狗後手機自動重啟，Android ADB 恢復。03:53:00 核心轉存含本輪編號。主機私有紀錄 `out/p0/boot5-kmsg.log` 的 SHA-256 為 `f2bfdcada23f56c71731aa267d87a26d99961a6ada22b9bf40f48dd281348fac`。Hypervisor 檔案沒有編號，不能獨立用來判定 Windows 停止位置。
- I18 尚未關閉。下一步需觀測 EL1 跳轉後的 Windows loader、Runtime 呼叫與核心入口。診斷模式會主動重啟，不能用來驗收 WinPE 桌面或持久化。

## 2026-12-13　Warsaw RAM EFI 實測

- AuxOS 基線升至 `6e7366f80`，在隔離工作樹套用 當時的 Warsaw 補丁。舊版 A0 成績保留。新版既有紀錄 `auxlog-1213-012524` 顯示 de-system 成功後開啟 `misc/vold/user_keys/de/0` 回傳 2。未證明目前的 DE 掛載，未啟用額外 KeyMint 查詢。
- 第一次記憶體掃描有 8913 段，截為 3000 段後仍超過 AuxOS 實體映射容量並 panic。第二次可進入 AuxOS，Windows ADB 未授權，監看計時器重置手機。
- 第三次使用開發機 ADB 公鑰與 Gunyah watchdog supervisor。確認唯讀防護在 UFS 探測前啟用，辨識 6 個 LU。未掛載 userdata。Windows USB 直傳 1138753536 位元組至 tmpfs，耗時 50.963 秒。`p0-copy` 回讀 SHA-256 一致，唯讀 loop0 和 FAT32 loop01 掛載成功。
- EFI Runtime 2 使用 native、4096 頁、kexec，僅選 loop0。ACPI 產生 36 個物件，bootaa64.efi 回報 I17。未證明 ExitBootServices 或 WinPE，回到 Android 後繼續診斷。無實體分割區表變更。
- 第四次使用提交 `6f41e8c` 的 EFI 映射診斷，限制 Linux 移交的連續區段並停用零碎頁回收。切換前掃描 9597 MiB、72 段，AuxOS tmpfs 顯示 8.9 GiB。Windows 腳本重傳同一份映像，回讀成功。EFI 首份映射為 216 個區段、376 個描述符，Runtime 2 的頁數由 4096 增至 268403、288271，這次未再看到 I17。約 15 秒後 USB 消失，實機畫面停在類似 BIOS 的第一屏。仍缺 Windows 啟動證據。

## 2026-12-13　指定 Windows 開發機

已指定 偵錯主機（`$WINUFS_HOST`）的 `D:\winufs` 作為 Windows 開發目錄，詳見[開發機設定](../offline.md#windows-開發機)。後續已確認可透過 SSH 使用 DISM。

## 2026-12-13　P0 救援映像已暫存，尚未進入實機 WinPE

- Windows 開發機在 `D:\winufs\p0` 使用 BYDJ PE V4.0.3-VI、ARM64 10.0.28000.1450、索引 1。ISO 提供 EFI、BCD 和 SDI，WIM 來自同套件的外部檔案。來源保持原樣。
- I12 仍開放。DISM 移除內建 `storufs.inf` 回傳錯誤 50。重新唯讀掛載工作副本後確認 `storufs` Start=4、未注入 winufs、winload.efi 存在且 startnet.cmd 與專案一致。實際 PnP 綁定待驗。
- 主機完成 GPT 和 FAT 檢查，回讀比對 EFI、BCD、SDI、WIM。Android 已存放 `/data/winufs/rescue.img`，長度 1138753536 位元組，重新計算 SHA-256 與主機一致。手機分割區表僅讀取，沒有變更。檔案 lsattr 未見 E，不能當作 DE 檔案驗收證據。
- `scripts/build-p0-copy.sh --test` 通過 Linux tmpfs 全映像回讀、既有檔案保護、裝置檔拒絕、非 tmpfs 拒絕與摘要失敗清理。ARM64 工具已連結，附加工具的 initramfs 約 691 KiB。此階段僅驗證本機產物。
- 查閱的 AuxOS HEAD 為 `6e7366f80`，既有 Warsaw 建置標記為 `4022c9c1d-dirty`。實機前應對齊建置版本，確認 I15，再複驗 I11、I16。I14 仍只有 RAM 內的日誌入口。

## 2026-12-13　補充離線調試驗收

新增[離線映像與日誌流程](../offline.md)和 I12–I14。此項為驗收規劃，實際結果見上方 P0 紀錄。

## 2026-12-13　AuxOS 只讀解密已完成

`~/kexec/src/AuxiliaryOS` 檢查版本為 `wip/fbe-upstream` 的 `dded7bb93`。以下為原始碼變更。

- `541492a09` 只讀掛載 Android DE，將 CE 延後到受信任使用者請求。
- `a5d7ec9a4` 保留 CE 解鎖後的 Android inode 權限與 owner。
- `d7c705f87` 透過安全數字介面取得 PIN。
- `018bc3bd6` 修正 Weaver GP writable buffer 和回應驗證。
- `2ab17c6f4` 限定 Weaver GP 呼叫的共享 RAM 與 DMA 同步。
- `43f99ecb9` 保留 F2FS 讀取的 ICE key identity 和 inode。

### 實機已驗收

- UFS 使用 `qcom_ufs.readonly=1`，RO audit 多次顯示所有 LUN `WRITE=0`、`UNMAP=0`、`SYNC=0`。
- metadata 和 DE `system/user0` 解密成功。
- CE user0 經 Weaver、Synthetic Password、KeyMint、KeyStorage、ICE 和 fscrypt v2 解密成功。
- `system_ce/0` 能列出明文項目，`data/com.android.settings` 可定位。
- `system_ce/0/accounts_ce.db` 讀取內容為 `SQLite format 3`。
- `auxlog-1212-220545/aux.log` 有 `magic_ok=1` 和 `continuation r=0`。`auxlog-1213-010304/aux.log` 可核對 LUN 0 至 5 的零寫入審計。

主要日誌位於 `~/kexec/tmp/auxlog-1212-*` 和 `~/kexec/tmp/auxlog-1213-*`，包括 run `204849`、`211449`、`214145`、`215642` 和 `220545`。

這些歷史探針結果未覆蓋新版常駐掛載與互動介面。此次查閱的 12 月 13 日日誌未找到新版 DE 掛載成功訊息，需補驗 I11。

### 階段狀態

| 階段 | 狀態 | 尚未證明 |
|---|---|---|
| A0 AuxOS DE/CE/F2FS 只讀 | 舊版已完成 | 新版 I11 待複驗 |
| P0 RAM WinPE | 已到 EL1 跳轉前，I18 開放 | Windows 核心接手、WinPE 啟動和日誌 |
| P1 Windows 唯讀 UFS | 控制器與六個 LUN 已啟動；依使用者指示略過剩餘 I/O 驗收，階段未通過 | 重複讀、並行、逾時、重設及拒寫未測 |
| P2 Windows 唯讀解密 F2FS | 尚未實作，已開始源碼盤點 | Windows fscrypt、UFS ICE 與 DUN 讀取上下文 |
| P3 winf2fs 受限讀寫 | 待驗收 | 授權介面與失效處理 |
| P4 `/data/win.vhdx` 持久化 | 待驗收 | F2FS 一致性與重啟保留 |
| P5 VHDX 開機 | 待驗收 | Windows 系統卷和跨重啟資料 |

`~/Project/winufs` 的 `winufs` ARM64 交叉建置和 253 項主機測試不代表 P1 已通過。Windows 實機簽章、ACPI、DMA 和 UFS I/O 尚未驗證。

### 既有 VM 參考

`~/Project/kexec-win/docs/progress.md` 記錄 crosvm 的 EFI 交接。 `~/winf2fs/docs/vhdx-boot-plan.md` 記錄 VM 上的平鋪 WinPE。下一個 Warsaw 驗收點為 P0。
