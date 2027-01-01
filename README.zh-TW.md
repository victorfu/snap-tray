<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray" width="88" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <strong>截圖畫重點，釘在桌面上，邊看邊做。</strong><br />
  免費、開源的跨平台截圖與螢幕錄影工具，支援 macOS、Windows 和 Linux。
</p>

<p align="center">
  <strong><a href="https://snaptray.cc/#download">下載</a></strong> ·
  <a href="docs/zh-tw/docs/getting-started.md">快速入門</a> ·
  <a href="https://github.com/victorfu/snap-tray/releases">GitHub Releases</a> ·
  <a href="https://snaptray.cc/zh-tw/code-signing/">程式碼簽章政策</a>
</p>

<p align="center">
  <img src="docs/assets/images/snaptray-demo.gif" width="840" alt="SnapTray 在 macOS 上的操作示意。框選登機證，用箭頭標出登機門，透過 OCR 複製航班號碼，再把登機證釘選在筆記上方並貼上航班號碼。" />
</p>

<p align="center">
  <a href="README.md">English</a> | <strong>繁體中文</strong> | <a href="README.ja.md">日本語</a> | <a href="README.ko.md">한국어</a> | <a href="README.th.md">ไทย</a>
</p>

## 30 秒上手

啟動 SnapTray 後，在選單列或系統匣找到閃電圖示。按下 <kbd>F2</kbd>，拖曳框選畫面。

- **[回報問題](docs/zh-tw/docs/tutorials/bug-report.md)** — 用箭頭指出出錯的按鈕，標上操作順序，把私人資料打上馬賽克，再直接複製到問題回報裡。
- **[對照設計稿](docs/zh-tw/docs/pin-window.md)** — 把設計稿釘在編輯器上方，調整透明度，直接比對畫面有沒有對齊。
- **[複製圖片裡的文字](docs/zh-tw/docs/annotation-tools.md)** — 在 macOS 或 Windows 上用 OCR 複製錯誤訊息，也能掃描畫面中的 QR Code。
- **[示範操作](docs/zh-tw/docs/recording.md)** — 用螢幕畫布直接在桌面上畫重點，或從系統匣選單開始錄影，匯出 MP4、GIF 或 WebP。

**macOS 14+** · **Windows 10+** ([Microsoft Store](https://apps.microsoft.com/detail/9p38m1hx9hvc)) · **Ubuntu 22.04 X11** (AppImage beta)

Linux 的錄影與編輯功能需要系統提供的 FFmpeg 工具。請在 Ubuntu 終端機執行 `sudo apt install ffmpeg`。

<details>
<summary>Linux：AppImageLauncher 版本過舊</summary>

舊版 AppImageLauncher（包含 Ubuntu PPA 的 2022 年版本）可能導致 SnapTray AppImage 無法啟動，出現 `fuse: memory allocation failed`、`Can't open squashfs image: Bad address` 或 `execv error: No such file or directory`。這些訊息可能是 [AppImageLauncher 相容性問題](https://github.com/AppImage/type2-runtime/issues/121)，不一定代表記憶體不足。

如果已安裝 AppImageLauncher，請從[官方發佈頁面](https://github.com/TheAssassin/AppImageLauncher/releases)下載適合系統的 `.deb` 更新；Ubuntu x86_64 請選擇 `amd64.deb`。舊 PPA 可能仍提供有問題的版本，請依照[官方 Ubuntu 安裝說明](https://github.com/TheAssassin/AppImageLauncher/wiki/Install-on-Ubuntu-or-Debian)操作。

更新後若啟動看似卡住，可先在該終端機按 `Ctrl+C`，再嘗試重新載入使用者服務，不必先重新開機：

```bash
systemctl --user daemon-reload
systemctl --user restart appimagelauncherd.service
# 將 <version> 與路徑替換為實際下載的 AppImage。
timeout 15s ./SnapTray-<version>-x86_64.AppImage --version
```

`Created symlink ... appimagelauncherd.service` 是正常的服務設定訊息。版本檢查成功後，即可正常啟動 SnapTray；若不想占用終端機，可在背景執行：

```bash
nohup ./SnapTray-<version>-x86_64.AppImage > /tmp/snaptray.log 2>&1 &
```

SnapTray 啟動後會常駐系統列，請尋找托盤圖示，不會自動開啟主視窗。如果重啟服務仍無法解決，請參考[解壓後執行的替代方式](docs/developer/release-packaging.md#linux)。

</details>

## 進一步了解

- 發佈版本：[GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- 使用者文件：[文件首頁](docs/zh-tw/docs/index.md)
- 教學總覽：[教學總覽](docs/zh-tw/docs/tutorials/index.md)
- CLI 參考：[命令列](docs/zh-tw/docs/cli.md)
- 疑難排解：[疑難排解](docs/zh-tw/docs/troubleshooting.md)

## 開發者資訊

若你要從原始碼建置 SnapTray，或要直接參與開發，請從 [開發者文件](docs/zh-tw/developer/index.md) 開始。

<details>
<summary>在本機建置與測試</summary>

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

更多開發文件：

- [從原始碼建置](docs/zh-tw/developer/build-from-source.md)
- [發佈與打包](docs/zh-tw/developer/release-packaging.md)
- [架構總覽](docs/zh-tw/developer/architecture.md)

## 授權條款

[MIT License](LICENSE)
