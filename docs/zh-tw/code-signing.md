---
layout: page
title: 程式碼簽章政策
permalink: /zh-tw/code-signing/
lang: zh-tw
route_key: code_signing
---

Victor Fu 負責維護 SnapTray、審查貢獻及管理發布。發布流程從版本標籤對應的原始碼建置套件。啟用簽章時，專案會簽署自行建置的程式。第三方元件各有其發布者。

## 檢查 Windows 安裝檔

Windows 版 v1.0.76 安裝檔未簽章。其他版本請在執行前用下方指令檢查檔案。有效簽章可識別發布者，請與版本說明核對。若簽章無效或發布者不符，請停止安裝並回報。

```powershell
Get-AuthenticodeSignature .\SnapTray-1.0.76-Setup.exe |
    Format-List Status, SignerCertificate, TimeStamperCertificate
```

Windows EXE 安裝程式會新增或取代 **SnapTray Device Sync** 防火牆輸入規則，僅適用於私人網路，靜默安裝及升級亦同。關閉同步後規則仍會保留，解除安裝時會移除。

## 更新驗證

WinSparkle 獨立驗證 Windows 更新，其簽章無法證明 Windows 安裝檔的發布者身分。macOS 直接下載版使用 Developer ID 簽章與公證，Linux AppImage 更新使用 OpenPGP 簽章。

[版本發布](https://github.com/victorfu/snap-tray/releases) · [隱私政策](/zh-tw/privacy/) · [回報問題](https://github.com/victorfu/snap-tray/issues)
