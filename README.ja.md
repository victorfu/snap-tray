<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray" width="88" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <strong>スクリーンショットに書き込んで、手元にピン留め。</strong><br />
  macOS、Windows、Linux 向けの無料でオープンソースのスクリーンショット・画面録画ツール。
</p>

<p align="center">
  <strong><a href="https://snaptray.cc/#download">ダウンロード</a></strong> ·
  <a href="docs/ja/docs/getting-started.md">使い始める</a> ·
  <a href="https://github.com/victorfu/snap-tray/releases">GitHub Releases</a> ·
  <a href="https://snaptray.cc/ja/code-signing/">コード署名ポリシー</a>
</p>

<p align="center">
  <img src="docs/assets/images/snaptray-demo.gif" width="840" alt="macOS での操作イメージ。搭乗券をキャプチャし、搭乗口に矢印を付け、OCR で便名をコピー。搭乗券をメモの上にピン留めし、便名を貼り付けます。" />
</p>

<p align="center">
  <a href="README.md">English</a> | <a href="README.zh-TW.md">繁體中文</a> | <strong>日本語</strong> | <a href="README.ko.md">한국어</a> | <a href="README.th.md">ไทย</a>
</p>

## 30 秒で試す

SnapTray を起動すると、メニューバーまたはシステムトレイにアイコンが表示されます。<kbd>F2</kbd> を押して範囲をドラッグします。

- **[不具合を報告する](docs/ja/docs/tutorials/bug-report.md)** — 問題のボタンを矢印で示し、手順に番号を付け、個人情報をぼかしてから報告に貼り付けます。
- **[資料を手元に置く](docs/ja/docs/pin-window.md)** — デザインをエディターの上にピン留めし、透明度を変えて実装と見比べられます。
- **[画像から文字をコピーする](docs/ja/docs/annotation-tools.md)** — macOS と Windows では OCR でエラー文をコピーできます。QR コードの読み取りにも対応しています。
- **[操作を説明する](docs/ja/docs/recording.md)** — 画面に直接描き込んだり、トレイメニューから録画して MP4、GIF、WebP に書き出したりできます。

**macOS 14+** · **Windows 10+** ([Microsoft Store](https://apps.microsoft.com/detail/9p38m1hx9hvc)) · **Ubuntu 22.04 X11** (AppImage beta)

<details>
<summary>Linux：古い AppImageLauncher</summary>

古い AppImageLauncher（Ubuntu PPA の 2022 年版を含む）がインストールされていると、SnapTray の AppImage が起動せず、`fuse: memory allocation failed`、`Can't open squashfs image: Bad address`、`execv error: No such file or directory` などが表示されることがあります。これらはメモリ不足ではなく、[AppImageLauncher の互換性の問題](https://github.com/AppImage/type2-runtime/issues/121)を示している場合があります。

AppImageLauncher を使用している場合は、[公式リリース](https://github.com/TheAssassin/AppImageLauncher/releases)からシステムに合った `.deb` をダウンロードして更新してください。Ubuntu x86_64 では `amd64.deb` を選びます。古い PPA では問題のあるバージョンが提供される場合があるため、[公式の Ubuntu インストール手順](https://github.com/TheAssassin/AppImageLauncher/wiki/Install-on-Ubuntu-or-Debian)に従ってください。

更新後に起動が止まったように見える場合は、その端末で `Ctrl+C` を押し、再起動せずにユーザーサービスを再読み込みしてみてください。

```bash
systemctl --user daemon-reload
systemctl --user restart appimagelauncherd.service
# <version> とパスを、ダウンロードした AppImage に合わせて置き換えてください。
timeout 15s ./SnapTray-<version>-x86_64.AppImage --version
```

`Created symlink ... appimagelauncherd.service` は正常なサービス設定メッセージです。バージョン確認が成功したら、通常どおり起動できます。端末を使い続けたい場合は、バックグラウンドで起動します。

```bash
nohup ./SnapTray-<version>-x86_64.AppImage > /tmp/snaptray.log 2>&1 &
```

SnapTray はシステムトレイに常駐し、メインウィンドウは自動で開きません。トレイアイコンを確認してください。サービスを再起動しても解決しない場合は、[展開して実行する方法](docs/developer/release-packaging.md#linux)（英語）を参照してください。

</details>

## さらに詳しく

- リリース：[GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- ユーザードキュメント：[ドキュメントホーム](docs/ja/docs/index.md)
- チュートリアル：[チュートリアル一覧](docs/ja/docs/tutorials/index.md)
- CLI：[CLI リファレンス](docs/ja/docs/cli.md)
- トラブルシューティング：[トラブルシューティング](docs/ja/docs/troubleshooting.md)

## 開発者向け

SnapTray をソースからビルドしたい場合やコードベースに関わりたい場合は、[開発者ドキュメント](docs/developer/index.md)（英語）から始めてください。

<details>
<summary>ローカルでのビルドとテスト</summary>

```bash
# macOS/Linux beta
./scripts/build.sh
./scripts/run-tests.sh
```

```batch
REM Windows
scripts\build.bat
scripts\run-tests.bat
```

</details>

その他の開発者向けリファレンス（英語）：

- [ソースからビルド](docs/developer/build-from-source.md)
- [リリースとパッケージング](docs/developer/release-packaging.md)
- [アーキテクチャ概要](docs/developer/architecture.md)

## ライセンス

[MIT License](LICENSE)
