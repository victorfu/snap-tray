<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray" width="88" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <strong>Mark up a screenshot and pin it above your work.</strong><br />
  A free, open-source screenshot and screen recording tool for macOS, Windows and Linux.
</p>

<p align="center">
  <strong><a href="https://snaptray.cc/#download">Download</a></strong> ·
  <a href="docs/docs/getting-started.md">Get started</a> ·
  <a href="https://github.com/victorfu/snap-tray/releases">GitHub Releases</a> ·
  <a href="https://snaptray.cc/code-signing/">Code signing policy</a>
</p>

<p align="center">
  <img src="docs/assets/images/snaptray-demo.gif" width="840" alt="SnapTray demo on macOS. Capture a boarding pass, mark the gate, copy the flight number with OCR, then pin the pass over your notes and paste the number." />
</p>

<p align="center">
  <strong>English</strong> | <a href="README.zh-TW.md">繁體中文</a> | <a href="README.ja.md">日本語</a> | <a href="README.ko.md">한국어</a> | <a href="README.th.md">ไทย</a>
</p>

## Try it in 30 seconds

Launch SnapTray and look for its icon in the menu bar or system tray. Press <kbd>F2</kbd> and drag to select an area.

- **[Illustrate a bug report](docs/docs/tutorials/bug-report.md)** — Point to the broken button, number the steps and blur private details. Copy the result straight into an issue.
- **[Keep a reference in sight](docs/docs/pin-window.md)** — Pin a design above your editor. Adjust its opacity to compare it with your implementation.
- **[Copy text from an image](docs/docs/annotation-tools.md)** — Use OCR to copy an error message on macOS or Windows. You can also scan QR codes.
- **[Walk someone through a task](docs/docs/recording.md)** — Draw on your desktop with Screen Canvas, or start a recording from the tray and export an MP4, GIF or WebP.

**macOS 14+** · **Windows 10+** ([Microsoft Store](https://apps.microsoft.com/detail/9p38m1hx9hvc)) · **Ubuntu 22.04 X11** (AppImage beta)

Linux recording and editing require the system FFmpeg tools. On Ubuntu, run `sudo apt install ffmpeg`.

<details>
<summary>Linux: outdated AppImageLauncher</summary>

Older AppImageLauncher installations (including the 2022 Ubuntu PPA build) can prevent SnapTray's AppImage from starting, with errors such as `fuse: memory allocation failed`, `Can't open squashfs image: Bad address`, or `execv error: No such file or directory`. These messages can indicate an [AppImageLauncher compatibility issue](https://github.com/AppImage/type2-runtime/issues/121), rather than insufficient memory.

If AppImageLauncher is installed, update it using the appropriate `.deb` from the [official releases](https://github.com/TheAssassin/AppImageLauncher/releases). For Ubuntu x86_64, choose the `amd64.deb` package. The old PPA may still offer the affected version; follow the [official Ubuntu installation instructions](https://github.com/TheAssassin/AppImageLauncher/wiki/Install-on-Ubuntu-or-Debian).

After updating, if launching appears to hang, press `Ctrl+C` in that terminal and try reloading the user service without rebooting:

```bash
systemctl --user daemon-reload
systemctl --user restart appimagelauncherd.service
# Replace <version> and the path with your downloaded AppImage.
timeout 15s ./SnapTray-<version>-x86_64.AppImage --version
```

The `Created symlink ... appimagelauncherd.service` message is normal service setup output. Once the version check succeeds, launch SnapTray normally, or keep the terminal free with:

```bash
nohup ./SnapTray-<version>-x86_64.AppImage > /tmp/snaptray.log 2>&1 &
```

SnapTray runs in the system tray; look for its tray icon rather than a main window. If the service restart does not resolve the issue, see the [extraction workaround](docs/developer/release-packaging.md#linux).

</details>

## Learn More

- Releases: [GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- User docs: [Documentation Home](docs/docs/index.md)
- Tutorials: [Tutorial Hub](docs/docs/tutorials/index.md)
- CLI: [CLI Reference](docs/docs/cli.md)
- Troubleshooting: [Troubleshooting](docs/docs/troubleshooting.md)

## For Developers

If you want to build SnapTray from source or work on the codebase, start with [Developer Docs](docs/developer/index.md).

<details>
<summary>Build and test locally</summary>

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

More developer references:

- [Build from Source](docs/developer/build-from-source.md)
- [Release & Packaging](docs/developer/release-packaging.md)
- [Architecture Overview](docs/developer/architecture.md)

## License

[MIT License](LICENSE)
