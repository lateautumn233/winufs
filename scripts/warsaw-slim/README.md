# Warsaw 26300.9457 ARM64 精簡備份

這些是分階段的實驗腳本。使用 Windows 偵錯主機管理員 PowerShell，工作目錄為 D:\winufs\remote。來源為 Windows11_Client_arm64_zh-cn_26300_9457.iso 的 Pro 索引 3。不要在已有成品的目錄重跑。

1. apps.ps1 在已套用至 zh\warsaw.vhdx 的 W 卷移除 apps.txt 所列套件。原實驗另將 Winre.wim 移至 zh 目錄，執行 StartComponentCleanup，加入首次啟動設定並卸載。登入資料不納入腳本備份。
2. 將上述來源唯讀掛載，系統卷指定 R。slim\lib 需放置 wimlib 1.14.5 Windows x64 版本。執行 capture.ps1 後卸載來源。
3. 確認 S、W 盤符空閒，執行 deploy.ps1 建立獨立動態磁碟。該步僅部署 Windows，需另以 bcdboot 產生 EFI，設定 KDNET 和新分割區上的 BCD。
4. 執行 trim.ps1 移除 capabilities.txt 所列功能。卸載並以 Optimize-VHD 回收空間。
5. pack45.py 僅供第 45 輪測試，參數為唯讀掛載後的 24 GiB VHDX 磁碟號，要求 512 位元組邏輯扇區。輸出包含首次啟動資料，需妥善保存。此格式必須搭配第 45 輪實驗核心。

原始日誌和限制見 ../../docs/records/warsaw.md。
