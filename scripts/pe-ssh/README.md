# Warsaw WinPE SSH

使用專用偵錯主機 169.254.3.4，僅在隔離的 KDNET 連線測試。LocalUser 是 SSH 登入名稱，命令以 WinPE SYSTEM 權限執行。每次 RAM 啟動重新產生主機金鑰。僅提供命令及簡易 shell，不支援 SFTP。

在空白建置目錄下載 [v8.2 的 main.go](https://github.com/lennyleede/winpe-rescue-desktop/blob/v8.2/sshserver/main.go) 為 upstream.go。複製本目錄的腳本並執行以下 PowerShell 命令。不要直接建置上游預設允許空密碼的版本。

```powershell
python adapt.py
go mod init warsaw/pe
go get golang.org/x/crypto/ssh@v0.45.0
$env:GOARCH='arm64'
$env:GOOS='windows'
$env:CGO_ENABLED='0'
go build -ldflags="-s -w" -o pe-sshd.exe pe52.go
go build -ldflags="-s -w" -o ip.exe ip.go
```

以已配置 Warsaw-SSH 防火牆規則、限定來源 169.254.3.4 的 WinPE 為基底。將兩個 EXE、boot52.cmd 和唯一授權的 ECDSA 公鑰 authorized_keys 放在映像的 X:\ssh。以 pe52.cmd 取代 Windows\System32\startnet.cmd。沿用原有的 KDNET BCD 和 UFS 防寫設定。

主機使用手機顯示的 WinPE IP，必要時將此目的位址的 /32 路由指向 KDNET 介面。執行單一命令時使用 ssh -n 避免等待標準輸入。

## 自動取得 WinPE 位址

同樣以 Windows ARM64 目標編譯 `go build -o announce.exe announce.go`，將 announce.exe 放到映像的 X:\ssh。boot52.cmd 啟動 SSH 後會向 169.254.3.4 的 UDP 50052 回報三分鐘。偵錯主機在 KDNET 介面就緒後以系統管理員執行 `./wait-pe.ps1`。接收端核對來源介面和 Warsaw 的鄰居 MAC，設定暫時的 /32 路由，輸出 WinPE 位址並關閉 UDP 規則。位址回報不能取代 SSH 主機金鑰驗證。

## 固定位址與快速啟動（第 57 輪起）

`pe57.cmd` 取代 startnet.cmd：`wpeinit -unattend:X:\ssh\unattend.xml` 只做 PnP 不等網路（`EnableNetwork=false`），再以 `wpeutil InitializeNetwork /NoWait` 啟動網路。`netup.exe`（`netup.go`，Windows ARM64 編譯）將 KDNET 網卡設為固定 169.254.3.5/16、關閉 DAD，可綁定 TCP 22 後寫出 `X:\pe-ip.txt`，失敗時退回原 APIPA 路徑。第 57 輪 wpeinit 開始至 pe-sshd 監聽 1.3 秒（原 93 秒）。`announce.exe` 仍照常回報，作為備援。

映像疊加目錄：`Windows\System32\startnet.cmd`（pe57.cmd，CRLF）與 `ssh\{boot57.cmd,netup.exe,unattend.xml}`，以 `scripts/warsaw/round.sh N pack PKGDIR OVERLAY` 注入。
