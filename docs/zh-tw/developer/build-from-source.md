---
last_modified_at: 2026-03-26
layout: docs
title: 從原始碼建置
seo_title: "SnapTray 從原始碼建置：設定 macOS、Windows 與 Linux beta 工具鏈"
description: 在 macOS、Windows 或 Ubuntu 22.04 X11 beta 依官方支援方式建置 SnapTray，包含腳本流程、手動 CMake 與編譯快取設定。
permalink: /zh-tw/developer/build-from-source/
lang: zh-tw
route_key: developer_build_from_source
nav_data: developer_nav
docs_copy_key: developer
---

## 支援平台

SnapTray 目前支援 macOS、Windows 與 Ubuntu 22.04 X11 beta。

### 執行目標

- macOS 14.0+
- Windows 10+
- Ubuntu 22.04 X11 beta

### 開發前置需求

- Qt 6.12.0，需包含 Widgets、Gui、Svg、Concurrent、Network、Quick、QuickControls2、QuickWidgets
- Qt Image Formats 附加元件（`qtimageformats`），用於匯入 WebP／TIFF 圖片
- CMake 3.16+
- Ninja
- Git（FetchContent 相依套件）
- macOS：Xcode Command Line Tools
- Windows：Visual Studio 2022 Build Tools 與 Windows SDK

### Linux

- Ubuntu 22.04 X11 session
- Qt 6.12.0，需包含 Widgets、Gui、Svg、Concurrent、Network、Quick、QuickControls2、QuickWidgets
- Qt Image Formats 附加元件（`qtimageformats`），用於匯入 WebP／TIFF 圖片
- CMake 3.16+
- Ninja
- Git
- Qt 與 QHotkey 所需的 X11 development libraries
- zlib 開發標頭檔（`zlib1g-dev`），libspng 產生 PNG 縮圖時使用

### 自動抓取的相依套件

- [QHotkey](https://github.com/Skycoder42/QHotkey)：全域熱鍵
- [libspng 0.7.4](https://github.com/randy408/libspng)：串流解碼 PNG 縮圖
- [Monocypher 4.0.2](https://monocypher.org/)：裝置同步加密（X25519、ChaCha20-Poly1305、BLAKE2b）
- [libwebp 1.3.2](https://github.com/webmproject/libwebp)：WebP 動畫編碼
- [ZXing-CPP v2.2.1](https://github.com/zxing-cpp/zxing-cpp)：QR / 條碼處理

## 建議使用的建置腳本

日常開發請優先使用 repo 內建腳本，這是目前最受支援的建置與驗證流程。

三個平台的本機建置與測試腳本預設使用 8 個平行工作，可設定
`CMAKE_BUILD_PARALLEL_LEVEL` 覆寫。Debug 與 Release 的建置和啟動腳本
預設只編譯 `SnapTray` 及其相依目標。修改獨立開發工具等主程式未涵蓋的目標時，
請執行 `./scripts/build.sh --all` 或 `scripts\build.bat --all`，啟用並編譯
Debug 測試與開發工具，不會執行測試。若 Release 建置目錄已啟用測試，可執行
`cmake --build release --target all --parallel 8`。Windows 手動建置請使用 x64 MSVC 開發環境。

若要改用 2 個平行工作，在 macOS 或 Linux 執行
`CMAKE_BUILD_PARALLEL_LEVEL=2 ./scripts/build.sh`，在 Windows PowerShell
則先執行 `$env:CMAKE_BUILD_PARALLEL_LEVEL = '2'` 再執行腳本。

Debug 和 Release 主程式腳本，以及 `run-tests.sh` 和 `run-tests.bat`，
會比較 `PATH` 上最先找到的 `ninja` 或 `ninja-build` 與建置目錄中 CMake 記錄的 Ninja，
選用較新的版本。版本相同時沿用原路徑。若執行檔變更，腳本會重新執行一次
CMake 設定。手動建置時請使用 `cmake --build`，確保同一個 Ninja 讀寫增量建置紀錄。

### macOS

CI 與發行打包固定使用 Qt 6.12.0 `clang_64` SDK（含 `qtimageformats`）。
本機請指定 `QT_ROOT_DIR`；未指定時腳本會使用 Homebrew Qt，其版本並未固定。
切換 SDK 時請使用全新的建置目錄，避免沿用舊 Qt 的 CMake 快取。

```bash
export QT_ROOT_DIR="$HOME/Qt/6.12.0/macos"
./scripts/build.sh                  # Debug 建置
./scripts/build-release.sh          # Release 建置
./scripts/run-tests.sh              # 建置並執行測試
./scripts/build-and-run.sh          # Debug 建置 + 執行 app
./scripts/build-and-run-release.sh  # Release 建置 + 執行 app
```

### Linux

Ubuntu 22.04 X11 beta 使用 Qt 6.12.0 `linux_gcc_64` SDK（含 `qtimageformats`），
與 Linux CI 和 AppImage 打包一致：

```bash
export QT_ROOT_DIR="$HOME/Qt/6.12.0/gcc_64"
./scripts/build.sh
./scripts/build-release.sh
./scripts/run-tests.sh
```

切換 Qt 版本前，請移走或移除 `build`、`release`、`release-linux`，避免沿用
舊 Qt 的 CMake 快取。驗證 clean build 時另設 `CCACHE_DISABLE=1`，停用編譯快取。

### Windows

```batch
scripts\build.bat                   REM Debug 建置
scripts\build-release.bat           REM Release 建置
scripts\run-tests.bat               REM 建置並執行測試
scripts\build-and-run.bat           REM Debug 建置 + 執行 app
scripts\build-and-run-release.bat   REM Release 建置 + 執行 app
```

`scripts\run-tests.bat` 會在執行 `ctest` 前先把 `%QT_PATH%\bin` 加到 `PATH` 前面。若你要在 Windows 的 debug build 手動跑測試，也要先做同樣設定，否則 `Qt6Testd.dll` 與其他 Qt debug DLL 可能找不到。

當既有建置目錄快取的 Qt 安裝位置與 `QT_PATH` 不同，或建置類型與腳本指定的 Debug／Release 模式不同時，Windows 腳本會重新設定 CMake。這個流程會保留其他 CMake 選項、更新 Qt 套件路徑，並在執行 app 或測試前重新部署所選的 Qt runtime。設定、建置或部署失敗時，腳本會立即停止，下次執行時會重試尚未完成的更新。

日常驗證以 `build.sh` / `build.bat` 與測試腳本為主；只有在需要手動 UI 驗證時才一定要執行 app。

## PowerShell 與 MSVC

如果你在 Windows 用 PowerShell 建置，先載入 Visual Studio developer shell：

```powershell
Import-Module "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools" -DevCmdArguments '-arch=x64' -SkipAutomaticLocation
```

## 手動 CMake 流程

只有在需要自訂旗標或排查建置問題時，才建議改用手動 configure/build。

### macOS（Debug）

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build --parallel 8
# 產物：build/bin/SnapTray-Debug.app
```

### macOS（Release）

```bash
cmake -S . -B release -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build release --parallel 8
# 產物：release/bin/SnapTray.app
```

### Windows（Debug）

```batch
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64
cmake --build build --parallel 8
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe build\bin\SnapTray-Debug.exe
```

### Windows（Release）

```batch
cmake -S . -B release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64
cmake --build release --parallel 8
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe --release release\bin\SnapTray.exe
```

## 建置模式與輸出

- `Debug` build 在 macOS 會使用 `SnapTray-Debug` 顯示名稱與 debug bundle identifier
- `Release` build 使用正式名稱 `SnapTray`

## 建置優化

建置系統會在工具存在時自動啟用編譯器快取。

### 本地快取工具

#### macOS

```bash
brew install ccache
```

#### Windows

```bash
scoop install sccache
```

### 目前的優化策略

| 優化 | 位置 | 效果 |
|---|---|---|
| `ccache` / `sccache` 自動偵測 | `CMakeLists.txt` | 重用可快取的編譯結果 |
| MSVC 使用 `/Z7` | `CMakeLists.txt` | 提升 Windows debug build 的快取命中 |
| FetchContent 快取 | CI | 降低第三方依賴重建成本 |

### 預編譯標頭

`snaptray_core`、`snaptray_ui` 和 `snaptray_qml` 各自預編譯常用的 Qt 標頭。
macOS 的 Objective-C++ 檔案會跳過 C++ 預編譯標頭（PCH）。
原始檔仍須直接引入自己使用的標頭。

PCH 可能降低編譯快取命中率。在 Windows 上，sccache 會將使用 `/Yc`
或 `/Fp` 的 MSVC 指令標為無法快取。依編譯器與設定而定，ccache 也可能
略過使用 PCH 的編譯工作。若經常利用既有快取重建，建議比較開關 PCH 時的耗時。

Windows 和 macOS CI 先停用 PCH 進行建置與測試，檢查原始檔是否漏掉必要的標頭，
再啟用 PCH 重新編譯 `snaptray_core`、`snaptray_ui` 與 `snaptray_qml`。
Linux CI 和本機建置預設啟用 PCH。

檢查是否漏掉必要的標頭時，在 CMake 設定指令加上
`-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON`，然後重新建置同一目標。
使用 `-DCMAKE_DISABLE_PRECOMPILE_HEADERS=OFF` 即可恢復 PCH。
切換模式會重新編譯受影響的檔案。Windows 請在 x64 MSVC 開發環境執行上述指令。

## 本地驗證建議

推薦流程：

1. 跑平台對應 build script
2. 跑平台對應 test script
3. 只有在 UI 或 runtime 需要人工確認時才開 app

在 Windows debug build 上若手動執行 `ctest`，請讓 `PATH` 以 `%QT_PATH%\bin` 開頭，做法與 `scripts\run-tests.bat` 一致。

## 建置排錯

### macOS：Gatekeeper 擋住 app

正式簽章與公證完成的版本理論上不會有 Gatekeeper 警告。若是本地 ad-hoc build，可在必要時清除 quarantine：

```bash
xattr -cr /Applications/SnapTray.app
```

### Windows：缺少 DLL 或 Qt platform plugin

若出現 `Qt6Core.dll was not found` 或 `no Qt platform plugin could be initialized`，請執行 `windeployqt`：

```batch
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe build\bin\SnapTray-Debug.exe
```

若 Qt 安裝在其他位置，請改成你的實際路徑。

## 下一步

- 需要產出安裝檔時，前往[發佈與打包](release-packaging.md)
- 需要了解專案結構與 subsystem 時，前往[架構總覽](architecture.md)
