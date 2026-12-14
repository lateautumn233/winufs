# WinUFS

SM8750 (Warsaw) Windows ARM64 StorPort miniport，基於 MIT 授權的 uke-ufs。
目前為唯讀實機驗證版。尚未完成 Windows 裝置測試、CAT 簽章或開機驗證。
一般 LUN 的寫入視窗強制關閉，不能用於可寫系統磁碟或休眠。

## 使用文件

- [開發計畫](docs/plan.md) · [平台交接](docs/sm8750.md) · [儲存設計](docs/storage.md)
- [AuxOS 建置與離線映像](docs/offline.md) · [KDNET 連線](docs/kdnet.md)

## 調試紀錄

- [Warsaw 實測](docs/records/warsaw.md) · [歷史進度](docs/records/progress.md) · [問題追蹤](docs/records/issues.md) · [早期 USB 排查](docs/records/kdnet-research.md)

## 目錄

- `src/` 包含 StorPort、UFSHCI、UPIU 編解碼與控制器初始化。
- `src/platform/sm8750.h` 集中定義平台資源和協商規則。
- `include/` 保留上游共用 RPMB 介面。
- `tests/` 包含可在主機執行的 C 測試。
- `packaging/` 存放 ARM64 INF，`scripts/` 存放 Windows 建置腳本。
- `out/` 存放本機產物，Git 忽略此目錄。

## Linux

```sh
make test
make driver
```

測試只需 C11 編譯器。交叉編譯使用 LLVM 21 與 ARM64 WDK。
預設讀取本機 `~/crosvm/win3d/.cache/kmd/sdk-*-arm64`。
可指定 `make driver SDK=/path/to/sdk`，目錄需包含 Include、Lib、sdk-version 和
供 Clang 使用的大小寫相容 vfs-overlay.json。產物為未簽章的
`out/arm64/winufs.sys`，建置會檢查匯入表只有 storport.sys。

## Windows

沿用上游 MSVC 14.51、WDK/SDK 10.0.26100.0 和 Python 3.11 以上的流程。
設定 UKE_MSVC_DIR 指向 MSVC 工具集，UKE_WDK_ROOT 需含
microsoft.windows.wdk.arm64/c 與 microsoft.windows.wdk.x64/c。
UKE_SDK_DIR 預設為 Windows Kits 的 10 目錄。

```powershell
python scripts/build.py
```

打包輸出位於 `out/pkg/`。實機使用前需核對 ACPI 資源並完成驅動包簽章。
詳見 [平台交接和驗證](docs/sm8750.md)。
