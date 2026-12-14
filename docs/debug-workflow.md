# Warsaw 實機打包與調試命令

[主計畫](plan.md) · [離線流程](offline.md) · [KDNET](kdnet.md) · [Warsaw 實機記錄](records/warsaw.md)

一輪 Windows 驅動實機測試的固定步驟，腳本在 `scripts/warsaw/`。所有命令在 Linux 開發機的 `~/Project/winufs` 執行。

## 環境

| 角色 | 位置 |
|---|---|
| 手機 | ADB 序號：`$SERIAL` / `$WINUFS_SERIAL` 或 `~/.config/winufs/serial`（不進倉庫） |
| Windows 偵錯主機 | `$WINUFS_HOST` 或 `~/.config/winufs/host`（不進倉庫），工作目錄 `D:\winufs\remote\pe46`，KD 在 `D:\winufs\kd`，映像在 `F:\Warsaw45` |
| adb 授權 | AuxOS initramfs 的 `etc/adb/adb_keys` 要同時有開發機和偵錯主機的公鑰（`~/.config/winufs/adb_keys`，兩行；開發機 `adbkey.pub` 結尾沒有換行，直接 cat 會拼成一行）。重建只換 initramfs：見 `scripts/build-warsaw-p0.sh` 末尾的 adb.cpio 步驟 |
| 偵錯主機密碼 | `WINUFS_HOST_PASS` 或 `~/.config/winufs/host.pass`（權限 600，不進倉庫） |
| AuxiliaryOS 核心 | `out/warsaw-worktree/build-p0/test58.kern`（含金鑰交接頁）與同目錄 `initramfs.cpio`，由 `scripts/build-warsaw-p0.sh ~/.android/adbkey.pub` 產生 `kernel.kern` 後複製改名 |
| WinPE 基底 | 偵錯主機 `pe46\boot.wim`（停用 storufs、含 pe-sshd）、`D:\winufs\kd\kd34.img`（ESP 結構）、`pe46\bcd53`（KDNET + testsigning） |
| 簽名證書 | 偵錯主機 CurrentUser\My 的 `Warsaw WinUFS RAM Test 53` |

## 一輪測試

```bash
make test driver                                   # host 測試 + ARM64 winufs.sys（只匯入 storport.sys）
mkdir -p /tmp/pkgN && cp out/arm64/winufs.sys /tmp/pkgN/
sed 's/^DriverVer .*/DriverVer   = MM\/DD\/YYYY,1.0.0.X/' packaging/winufs.inf > /tmp/pkgN/winufs.inf
#   測試專用登錄值直接加在這份 INF 的 Parameters\Device 段，例如 CryptoProbe，不改倉庫預設 INF

scripts/warsaw/round.sh N pack /tmp/pkgN /tmp/overlayN   # 上傳、簽名、DISM 注入、疊加檔案、打包 F:\Warsaw45\ufsN.img
#   overlay 用於固定位址快速啟動，內容見 scripts/pe-ssh/README.md；目前 pe46\boot.wim 尚未內含，需每輪帶上
KEYS=1 scripts/warsaw/round.sh N kexec             # Android -> AuxiliaryOS；KEYS=1 解 metadata/DE 金鑰並交接給 Windows
scripts/warsaw/round.sh N boot                     # 等 AuxiliaryOS、推映像、efi run、放行 KD 初始斷點
scripts/warsaw/round.sh N ip                       # 舊映像：等 WinPE 回報位址（UDP 50052）；第 57 輪起固定 169.254.3.5，可略過
scripts/warsaw/round.sh N pe IP "pnputil /enum-devices /instanceid ACPI\QCOM24A5\0 /services"
scripts/warsaw/round.sh N back IP                  # wpeutil reboot 回 Android，抓 last_kmsg
```

每一步可單獨重跑。日誌在 `out/p0/`：`phone-loadN.log`、`stageN.log`、`bootN-kmsg.log`、`runN.id`。

## 常用調試命令

USB 歸屬：手機在偵錯主機上是 usbipd 的 busid 3-4，開發機的 `usbip-autoattach` 服務一旦該設備已共享就自動接上。`round.sh boot` 先 `usbipd unbind` 讓偵錯主機自己推映像、跑 KDNET；`round.sh back` 回 Android 後再 `usbipd bind --force`，開發機的 adb 幾秒內恢復。等待手機的迴圈裡每次 adb 呼叫都要加 `timeout`，usbip 重接時 adb 會一直掛著。

把工具傳進 WinPE：WinPE 沒有 PowerShell、certutil，pe-sshd 也不支援 SFTP。偵錯主機有唯讀共享 `\\169.254.3.4\peshare`（`D:\winufs\peshare`，防火牆只放行 169.254.3.5 → 169.254.3.4:445），WinPE 內 `net use Z: \\169.254.3.4\peshare /user:<主機名>\<使用者> 密碼` 後直接執行。密碼在命令列裡從 `~/.config/winufs/host.pass` 讀出，不要寫進腳本。

```bash
# 讀 userdata 開頭（rawread.c 在 scripts/pe-ssh/，llvm-mingw 編譯，6 KiB 無 CRT）
P=$(cat ~/.config/winufs/host.pass)
scripts/warsaw/round.sh N pe 169.254.3.5 "net use Z: \\\\169.254.3.4\\peshare /user:<主機名>\\<使用者> \"$P\" >nul 2>&1 & Z:\\rawread.exe \\\\.\\PhysicalDrive0 14411628544 16384"
```

```bash
# 偵錯主機上任意 PowerShell（stdin），或本地腳本帶參數
scripts/warsaw/host.py ps <<< 'Get-ChildItem F:\Warsaw45 -Filter *.img'
scripts/warsaw/host.py run scripts/warsaw/kd.ps1 status      # KD 監聽是否在跑、最後幾行
scripts/warsaw/host.py run scripts/warsaw/kd.ps1 start       # 監聽沒跑時啟動
scripts/warsaw/host.py run scripts/warsaw/kd.ps1 cmd "!process 0 0"
scripts/warsaw/host.py run scripts/warsaw/kd.ps1 tail 40
scripts/warsaw/host.py put /tmp/file --to D:/winufs/remote/pe46/

# WinPE 內（SYSTEM 權限，cmd.exe 語法，單次非互動命令）
scripts/warsaw/round.sh N pe IP "reg query HKLM\SYSTEM\CurrentControlSet\Services\winufs\Parameters\Device"
scripts/warsaw/round.sh N pe IP "echo list disk | diskpart"
```

金鑰交接狀態：`Parameters\Device` 下的 `UkeUfsKeyHandoff`（`src/uke_ufs_cryptoinit.c` 的 `UKE_UFS_KEY_HANDOFF_STATUS`，16 個 ULONG：解析結果、金鑰數、role 位圖、LUN、userdata 起點與長度（4 KiB 塊）、ICE 啟用、CGE、綁定、裝載結果、KmStatus、HWKM 版本），不含金鑰字節。

winufs 遙測：`Parameters\Device` 下的 `UkeUfsTelemetry`（32 個 ULONG，結構見 `src/uke_ufs.h`）與選用的 `UkeUfsCryptoProbe`（`src/uke_ufs_cryptoinit.c`）。

長步驟（pack、kexec+boot）放後台跑、輸出寫 `/tmp/roundN.log`，每次查看不超過 1–2 分鐘，不要一個命令阻塞十幾分鐘。

診斷：`scsiq.exe \\.\Scsi0: diag` 讀 winufs 的 UKEDIAG0（交接結果、ICE、綁定、裝載、虛擬 LUN 是否啟用與總塊數、REPORT LUNS 與虛擬 LUN 請求計數、最後的 opcode）；`scsiq.exe \\.\PhysicalDrive0 a00000000000000004000000 1024` 發 REPORT LUNS。KD 需要時在初始斷點先下 `bu`（winufs 要帶 PDB）。

## 注意

- 全程 UFS 唯讀：AuxiliaryOS 命令列帶 `qcom_ufs.readonly=1`，RAM loop 與 ESP 唯讀，驅動 `ReadOnlyMode=1`。不得修改任何實體分割區或 GPT。
- 不要在 KD 裡掃描 SMMU MMIO（第 42 輪曾觸發藍屏）。
- 回 Android 優先用 `wpeutil reboot`（已驗證三次）；不行再長按電源鍵。
- WinPE 每次 RAM 啟動都換主機金鑰，位址又固定，`pe.ps1` 遇到 ssh 退出碼 255 就刪掉該位址的 known_hosts 重試一次。`pe.ps1` 裡不要用 `$out = ssh ... 2>&1` 捕獲輸出，在 host.py 的 stdin 引導下會卡死。
- `kd.ps1 go` 只在目標停在初始斷點（`DebugService2`）時送 `g`。
- kexec 前讓 Android 開機滿 2 分鐘。記憶體碎片時 AuxiliaryOS 只拿到約 756 MB，/run 放不下 742 MB 映像（第 56 輪首次嘗試）；`phone-loadN.log` 的核心位址在 0xc8000000 附近即屬此情況，重啟 Android 再試。
- Linux 與偵錯主機的 adb server 不能同時連手機：`round.sh boot` 前停本地 server，`back` 前停主機端 server。
