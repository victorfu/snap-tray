---
layout: page
title: 隱私政策
seo_title: "SnapTray 隱私政策"
permalink: /zh-tw/privacy/
description: "桌面版不會蒐集使用統計。只有在你允許後，snaptray.cc 才會使用 Google Analytics 4 統計造訪與連結點擊。你可以在頁尾的統計設定變更選擇。"
lang: zh-tw
route_key: privacy
---

<p><strong>最後更新：</strong> 2026 年 12 月</p>

## 概述

SnapTray 預設在本機儲存擷取內容。桌面版會連網檢查更新，啟用裝置同步後也會透過區域網路與其他裝置通訊。

本政策說明 SnapTray 桌面 App 的資料處理。snaptray.cc 網站另見[網站（snaptray.cc）](#website)。

## 資料蒐集

- 不使用遙測或使用者行為分析
- 不上傳崩潰報告到外部伺服器
- 桌面版不追蹤你的使用行為。

## 資料儲存

| 資料類型 | 儲存位置 | 用途 |
|-----------|-----------|------|
| 截圖 | 使用者指定資料夾（預設：圖片） | 儲存截圖 |
| 錄影 | 使用者指定資料夾（預設：下載） | 使用者匯出的螢幕錄影 |
| 設定 | 作業系統設定儲存區* | 儲存偏好 |

*設定儲存位置：
- **macOS:** `~/Library/Preferences/cc.snaptray.plist`
- **Windows:** `HKEY_CURRENT_USER\Software\SnapTray`
- **Linux beta:** 使用 Qt/Linux 的使用者設定儲存區，位於使用者設定目錄下，常見形式為 `~/.config/<organization>/<application>.conf`
- 在 macOS 上，`cc.snaptray` 之前的舊版偏好設定檔會於清理時直接移除，不會匯入；Windows 舊版設定則會在清理前先行移轉。

## 權限需求

SnapTray 會依功能向系統請求必要權限：

### macOS

| 權限 | 用途 |
|------------|------|
| Screen Recording | 截圖與錄影核心功能 |
| Accessibility | 視窗偵測等進階擷取功能 |

### Windows

| 權限 | 用途 |
|------------|------|
| Full Trust | 支援 DXGI 擷取、WASAPI 音訊與 OCR 能力 |

**可選權限：**
- 麥克風僅在你啟用錄音時才會使用。

## 網路通訊

### [裝置同步](/zh-tw/docs/device-sync/)

裝置同步預設關閉。啟用後，SnapTray 會透過多播、已知位址及子網路探索尋找附近裝置。其他裝置可能看見裝置名稱和網路位址。自己的裝置透過六位數代碼配對，配對金鑰儲存在本機。

你可以選擇要傳送的圖片，傳輸採端對端加密。已配對裝置會自動將收到的圖片加入圖庫。開放限時接收附近裝置的圖片時，你可以預覽並逐張接受或拒絕。接受的圖片會存入指定資料夾。關閉同步會停止接聽連線，接收方已儲存的副本仍會保留。

Windows EXE 安裝程式會新增或取代 **SnapTray Device Sync** 防火牆輸入規則，僅適用於私人網路，靜默安裝及升級亦同。關閉同步後規則仍會保留，解除安裝時會移除。

### 更新檢查 {#updates}

自動檢查更新預設開啟，可在設定中關閉。Windows 與 macOS 直接下載版會連線至 snaptray.cc，Linux AppImage 會查詢 api.github.com。下載時可能連線至 GitHub。服務端可看見 IP 位址及請求標頭，例如應用程式版本。更新檢查不會傳送擷取內容。商店版由商店管理更新。

### SnapTray 不會做的事

- 不嵌入追蹤 SDK 或分析工具
- 不使用 cookies 或類似技術
- 不傳送遙測或崩潰報告

## 網站（snaptray.cc） {#website}

本節僅適用於網站。

網站會先詢問你是否同意使用統計。只有在你於網站統計提示中選擇**允許**後，網站才會載入 Google Analytics 4（由 Google 提供），用於統計造訪與下載意願。若你選擇**拒絕**、未回應提示，或瀏覽器送出 Global Privacy Control 或 Do Not Track 訊號，網站不會載入 Google Analytics。

你允許後，網站會傳送：

- 頁面瀏覽包含頁面網址與語言。網址僅保留通過檢查的活動參數。
- 從外站進入時，只傳送來源網站的通訊協定、網域及連接埠。站內連結另包含來源頁面的路徑。
- 你點進來的連結所帶的活動標記（`utm_source`、`utm_medium`、`utm_campaign`、`utm_content`），僅限符合網站預先定義清單的值；其他值一律記為「other」
- 下載、Microsoft Store 與 GitHub 連結的點擊：平台、版本號，以及連結在頁面上的位置

為提供服務，Google 也會收到你的 IP 位址與瀏覽器資訊；Google Analytics 4 不會記錄或儲存 IP 位址。Google 信號與廣告個人化功能皆已關閉。網站不會傳送表單輸入、完整查詢字串、Email 或任何來自 SnapTray App 的內容。

Cookie 與瀏覽器儲存：

| 名稱 | 類型 | 設定時機 | 用途 | 保存期間 |
|------|------|----------|------|----------|
| `_ga`、`_ga_<ID>` | Cookie（Google Analytics） | 你允許統計後 | 區分重複造訪與工作階段 | 最長 2 年，或直到你拒絕 |
| `snaptray.analyticsConsent` | Local storage | 你選擇允許或拒絕時 | 記住你的選擇 | 12 個月 |
| `snaptray.attribution` | Session storage | 你允許統計後 | 瀏覽期間保留你的來源活動 | 分頁關閉，或 30 分鐘內未瀏覽新頁面時清除 |

GA4 的使用者與事件資料保留 2 個月。新的活動不會重新起算使用者資料的保留期限。彙總報表可能保留較久。

若要變更選擇，請使用任一頁面底部的**網站統計設定**。允許後再改為拒絕，會停止統計並刪除該瀏覽器中本網站的 Google Analytics Cookie。

統計數字僅為概估：廣告阻擋器、未同意的訪客與網路問題，都會使部分造訪未被計入。

## 開源與可驗證性

SnapTray 以 MIT 授權開源，你可以直接檢閱原始碼來驗證本政策：

- [GitHub Repository](https://github.com/victorfu/snap-tray)

## 政策更新

若本政策內容調整，會更新本頁「最後更新」日期。你可以定期查看本頁、檢閱版本資訊，或在設定中啟用更新通知以獲得最新資訊。

## 聯絡方式

若你對隱私政策有疑問，請至 [GitHub issues](https://github.com/victorfu/snap-tray/issues) 反映。

---

## 快速摘要

| 問題 | 答案 |
|----------|------|
| [裝置同步](/zh-tw/docs/device-sync/) | 預設關閉。已配對裝置會自動接收圖片。 |
| SnapTray 會追蹤使用行為嗎？ | 不會 |
| SnapTray 含分析 SDK 嗎？ | 不含 |
| [更新檢查](#updates) | 預設開啟，可在設定中關閉。 |
| 檔案儲存在哪裡？ | 本機及你傳送圖片的接收裝置 |
| 可以自行驗證嗎？ | 可以，原始碼公開 |
| snaptray.cc 網站會使用分析工具嗎？ | 僅在你於網站提示中允許後使用 Google Analytics 4，詳見[網站](#website) |
