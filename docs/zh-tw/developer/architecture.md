---
last_modified_at: 2026-12-25
layout: docs
title: 架構總覽
seo_title: "SnapTray 架構總覽：儲存庫結構、函式庫邊界、子系統職責與平台抽象"
description: 整理專案結構、library 邊界、主要 subsystem、平台抽象與貢獻者需要遵守的開發慣例。
permalink: /zh-tw/developer/architecture/
lang: zh-tw
route_key: developer_architecture
nav_data: developer_nav
docs_copy_key: developer
---

## 技術棧

- 語言：C++17
- 框架：Qt 6
- 建置系統：CMake + Ninja
- UI 技術：Qt Widgets 搭配 QML overlays 與 settings surfaces
- 打包目標：macOS DMG、Windows NSIS、Windows MSIX、Linux AppImage beta

## 專案結構

```text
snap-tray/
├── include/                    # 公開標頭與 subsystem 介面
│   ├── annotation/             # Annotation context 與 host adapter
│   ├── annotations/            # 各種 annotation item
│   ├── beautify/               # Beautify 介面與設定
│   ├── capture/                # 擷取引擎介面
│   ├── cli/                    # CLI handler、commands、IPC protocol
│   ├── colorwidgets/           # 自訂色彩元件
│   ├── cursor/                 # 游標管理
│   ├── detection/              # Table detection, text-line and boundary snapping
│   ├── encoding/               # Video、GIF、WebP encoders
│   ├── external/               # 內含的單一標頭第三方相依
│   ├── history/                # 歷史資料模型與輔助物件
│   ├── hotkey/                 # Hotkey manager 與 action types
│   ├── pinwindow/              # 釘選視窗元件
│   ├── platform/               # 平台抽象層
│   ├── qml/                    # QML bridges 與 view models
│   ├── recording/              # 錄影計時、sidecar、編輯狀態與效果
│   ├── region/                 # Region selector 元件
│   ├── scrollcapture/          # 捲動區偵測、程式化捲動、畫面對齊（#265）
│   ├── settings/               # Settings managers
│   ├── sync/                   # Device Sync 服務、連線、配對與加密
│   ├── tools/                  # Tool registry 與 handlers
│   ├── ui/                     # 共用 UI helper 與 theme
│   ├── update/                 # Auto-update 類別
│   ├── utils/                  # 工具函式
│   ├── video/                  # 播放與錄影 UI
│   └── widgets/                # 自訂 widgets 與 dialogs
├── src/                        # 與 include/ 對應的實作
│   ├── qml/components/         # 共用 QML 區塊
│   ├── qml/controls/           # 可重用 control
│   ├── qml/dialogs/            # Dialog surfaces
│   ├── qml/panels/             # Capture overlay 面板
│   ├── qml/pin/                # 釘選視窗的懸停控制
│   ├── qml/recording/          # Recording overlays
│   ├── qml/settings/           # Settings pages
│   ├── qml/tokens/             # QML design tokens
│   └── qml/toolbar/            # Floating toolbar surfaces
├── tests/                      # 依 subsystem 分組的 Qt Test
├── tools/                      # 僅供開發使用的執行檔（probe、inspector、prototype）
├── docs/                       # 網站、使用者文件、開發者文件
├── packaging/                  # 平台打包
├── cmake/                      # CMake 範本與 patch
├── resources/                  # Icons、錄影游標與 Qt resource 檔
├── scripts/                    # build、test、release 與量測腳本
├── translations/               # 翻譯來源與輸出
└── CMakeLists.txt              # 最上層設定與依賴管理
```

## Library 架構

SnapTray 以模組化 static-library 風格組織：

1. `snaptray_core`：annotations、settings、cursor、utilities、CLI 共用邏輯
2. `snaptray_colorwidgets`：自訂色彩選擇 UI
3. `snaptray_algorithms`：偵測與影像分析
4. `snaptray_platform`：平台特定擷取、編碼、播放、安裝來源與 OS 整合
5. `snaptray_cli`：命令列解析與本機 CLI 執行
6. `snaptray_ui`：region selector、pin windows、recording workflow、toolbar、settings surfaces
7. `SnapTray`：主程式 executable

## 架構模式

### 設定邊界以 settings manager 為主

請優先使用 subsystem 專屬 settings manager，而不是零散直接存取 `QSettings`。

- `AnnotationSettingsManager`
- `AutoLaunchSettingsManager`
- `BeautifySettingsManager`
- `DeviceSyncSettingsManager`
- `FileSettingsManager`
- `OCRSettingsManager`
- `PinWindowSettingsManager`
- `RecordingSettingsManager`
- `RegionCaptureSettingsManager`
- `ScreenCanvasSettingsManager`
- `UpdateSettingsManager`
- `WatermarkSettingsManager`
- `WindowsPrintScreenSettingsManager`
- `LanguageManager`

### Hotkey 註冊集中管理

請經由 `HotkeyManager` 處理，不要在 feature code 直接 new `QHotkey`。動作分類由 `HotkeyAction` 管理。

### Tool 系統採資料驅動

工具由 `ToolId`、`ToolDefinition`、handlers 與 `ToolRegistry` 組成。能用 lookup table / capability map，就不要堆大段 `switch`。

### 平台抽象要明確

請透過 `PlatformFeatures` 與 platform-specific implementation layer 存取能力，不要把 OS 判斷灑在 feature code 裡。

### 浮動玻璃面板使用共用 renderer

請優先使用 `GlassRenderer` 與既有 toolbar style config，不要在各 widget 重寫一套面板渲染。

## 平台特定程式碼對照

| 功能 | Windows | macOS | Linux beta |
|---|---|---|---|
| 螢幕擷取 | `DXGICaptureEngine_win.cpp` | `SCKCaptureEngine_mac.mm` | X11 且啟用 `SNAPTRAY_ENABLE_LINUX_RECORDING` 時使用 `X11CaptureEngine_linux.cpp`，否則使用 `QtCaptureEngine.cpp` |
| 影片編碼 | `MediaFoundationEncoder.cpp` | `AVFoundationEncoder.mm` | `FFmpegEncoder_linux.cpp` |
| 音訊擷取 | `WASAPIAudioCaptureEngine_win.cpp` | `CoreAudioCaptureEngine_mac.mm` | `PulseAudioCaptureEngine_linux.cpp` |
| 影片播放 | `MediaFoundationPlayer_win.cpp` | `AVFoundationPlayer_mac.mm` | `FFmpegPlayer_linux.cpp` |
| 視窗偵測 | `WindowDetector_win.cpp` | `WindowDetector.mm` | `WindowDetector_linux.cpp`（X11） |
| 捲動區偵測（#265，僅開發探測工具） | `ScrollCapturePlatform_win.cpp`（UI Automation） | `ScrollCapturePlatform_mac.mm`（Accessibility） | `ScrollCapturePlatform_stub.cpp`（不支援） |
| OCR | `OCRManager_win.cpp` | `OCRManager.mm` | 不支援（`OCRManager_linux.cpp` 為 stub） |
| Window level | `WindowLevel_win.cpp` | `WindowLevel_mac.mm` | `WindowLevel_linux.cpp` |
| Platform features | `PlatformFeatures_win.cpp` | `PlatformFeatures_mac.mm` | `PlatformFeatures_linux.cpp` |
| Auto-launch | `AutoLaunchManager_win.cpp` | `AutoLaunchManager_mac.mm` | `AutoLaunchManager_linux.cpp` |
| Install source | `InstallSourceDetector_win.cpp` | `InstallSourceDetector_mac.mm` | `InstallSourceDetector_linux.cpp` |
| PATH utilities | `PathEnvUtils_win.cpp` | N/A | N/A |
| Image color space | N/A | `ImageColorSpaceHelper_mac.mm` | N/A |

Linux X11 透過 Matroska 串流把帶有時間戳的 BGRA 畫面與 PCM 音訊送到系統的 `ffmpeg` 程序。關閉標準輸入後，程序會完成 MP4 封裝。系統的 `ffprobe` 提供串流資訊。暫停與繼續沿用原本的擷取時鐘。

## 主要元件

### Core managers

- `CaptureManager`：區域擷取工作流入口
- `PinWindowManager`：釘選視窗生命週期
- `ScreenCanvasManager`：全螢幕標註 session
- `RecordingManager`：錄影 state machine
- `SingleInstanceGuard`：single-instance 保護
- `HotkeyManager`：全域熱鍵註冊
- `CLIHandler`：指令解析與 IPC 分派
- `UpdateCoordinator`：原生更新流程協調器

### Region selector subsystem

`src/region/` 內的重要抽取元件：

- `SelectionStateManager`
- `MagnifierPanel`
- `UpdateThrottler`
- `TextAnnotationEditor`
- `ShapeAnnotationEditor`
- `RegionExportManager`
- `RegionInputHandler`
- `RegionPainter`
- `RegionToolbarHandler`
- `RegionSettingsHelper`
- `SelectionDirtyRegionPlanner`
- `SelectionResizeHelper`
- `CaptureShortcutHintsOverlay`

### Pin window subsystem

`src/pinwindow/` 內的重要抽取元件：

- `ResizeHandler`
- `UIIndicators`
- `ClickThroughExitButton`
- `PinWindowPlacement`
- `RegionLayoutManager`
- `RegionLayoutRenderer`
- `PinMergeHelper`

擷取歷史由 `RegionSelector` 透過 `src/history/` 下的 `HistoryRecorder` 與 `HistoryStore` 寫入。透過 `PinWindowManager::createPinWindow` 建立釘選視窗不會儲存歷史紀錄。

### Recording subsystem

- `QmlRecordingControlBar`
- `QmlCountdownOverlay`
- `RecordingInitTask`
- `RecordingRegionNormalizer`

### CLI subsystem

`include/cli/commands/` 內的主要 commands：

- `FullCommand`
- `ScreenCommand`
- `RegionCommand`
- `GuiCommand`
- `CanvasCommand`
- `PinCommand`
- `ConfigCommand`

## 開發規範

### Logging

| 函式 | 用途 | Release 行為 |
|---|---|---|
| `qDebug()` | 開發診斷訊息 | 抑制 |
| `qWarning()` | 硬體或 API 失敗 | 會輸出 |
| `qCritical()` | 致命錯誤 | 會輸出 |

### Code style

- 適度使用 C++17 特性提升可讀性
- 複雜型別用 `auto`，簡單 primitive 保持顯式型別
- 使用 `nullptr`，不要用 `NULL`
- 優先使用 `QPoint` / `QRect`，避免鬆散座標組

### 測試

- 測試檔命名為 `tests/<Component>/tst_<Name>.cpp`
- 測試框架使用 Qt Test，例如 `QCOMPARE`、`QVERIFY`
- 測試依 subsystem 分資料夾放在 `tests/` 下（例如 `Annotations`、`RegionSelector`、`RecordingManager`、`Qml`），CTest 註冊集中在 `tests/CMakeLists.txt`

### 避免的模式

- 已有 settings manager 卻直接存取 `QSettings`
- 大量重複 `switch`
- 沒有命名常數的 magic numbers

## 相關文件

- [從原始碼建置](build-from-source.md)
- [發佈與打包](release-packaging.md)
- [命令列](../docs/cli.md)
