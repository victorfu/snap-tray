---
layout: page
title: コード署名ポリシー
permalink: /ja/code-signing/
lang: ja
route_key: code_signing
---

Victor Fu が SnapTray の保守、変更のレビュー、リリースを担当します。リリースはタグ付きのソースからビルドします。署名が有効な場合に自前のビルドに署名します。外部コンポーネントにはそれぞれの発行元があります。

## Windows 版の確認

v1.0.76 の Windows インストーラーは未署名です。他のバージョンも実行前に下記のコマンドで確認し、有効な署名の発行元をリリースノートと照合してください。署名が無効な場合や発行元が異なる場合は実行せず、ご報告ください。

```powershell
Get-AuthenticodeSignature .\SnapTray-1.0.76-Setup.exe |
    Format-List Status, SignerCertificate, TimeStamperCertificate
```

Windows の EXE はサイレントインストールや更新時もプライベートネットワーク専用の受信規則 **SnapTray Device Sync** を追加または置換します。同期をオフにしても規則は残り、アンインストール時に削除されます。

## 更新の検証

WinSparkle は Windows 更新を個別に検証します。この署名はインストーラーの発行元を証明しません。macOS 直接配布版は Developer ID 署名と公証、Linux AppImage 更新は OpenPGP 署名を利用します。

[リリース](https://github.com/victorfu/snap-tray/releases) · [プライバシーポリシー](/ja/privacy/) · [問題を報告](https://github.com/victorfu/snap-tray/issues)
