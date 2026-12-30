<p align="center">
  <img src="resources/icons/snaptray.png" alt="SnapTray" width="88" />
</p>

<h1 align="center">SnapTray</h1>

<p align="center">
  <strong>캡처한 화면에 표시하고 작업 창 위에 고정하세요.</strong><br />
  macOS, Windows, Linux용 무료 오픈 소스 화면 캡처 및 녹화 도구입니다.
</p>

<p align="center">
  <strong><a href="https://snaptray.cc/#download">다운로드</a></strong> ·
  <a href="docs/ko/docs/getting-started.md">시작하기</a> ·
  <a href="https://github.com/victorfu/snap-tray/releases">GitHub Releases</a> ·
  <a href="https://snaptray.cc/ko/code-signing/">코드 서명 정책</a>
</p>

<p align="center">
  <img src="docs/assets/images/snaptray-demo.gif" width="840" alt="macOS에서의 SnapTray 사용 예시. 탑승권을 캡처하고 화살표로 탑승구를 표시한 뒤 OCR로 항공편 번호를 복사합니다. 탑승권을 메모 위에 고정하고 번호를 붙여넣습니다." />
</p>

<p align="center">
  <a href="README.md">English</a> | <a href="README.zh-TW.md">繁體中文</a> | <a href="README.ja.md">日本語</a> | <strong>한국어</strong> | <a href="README.th.md">ไทย</a>
</p>

## 30초 만에 시작하기

SnapTray를 실행하면 메뉴 막대나 시스템 트레이에 아이콘이 나타납니다. <kbd>F2</kbd>를 누르고 원하는 영역을 드래그하세요.

- **[버그 신고](docs/ko/docs/tutorials/bug-report.md)** — 문제가 있는 버튼을 화살표로 가리키고 순서를 표시하세요. 개인 정보를 흐리게 처리한 뒤 이슈에 바로 붙여넣을 수 있습니다.
- **[디자인 비교](docs/ko/docs/pin-window.md)** — 디자인 시안을 편집기 위에 고정하고 투명도를 조절해 구현한 화면과 비교하세요.
- **[이미지에서 텍스트 복사](docs/ko/docs/annotation-tools.md)** — macOS와 Windows에서는 OCR로 오류 메시지를 복사할 수 있습니다. QR 코드 스캔도 지원합니다.
- **[사용법 설명](docs/ko/docs/recording.md)** — 화면에 직접 그리거나 트레이 메뉴에서 녹화를 시작해 MP4, GIF 또는 WebP로 내보내세요.

**macOS 14+** · **Windows 10+** ([Microsoft Store](https://apps.microsoft.com/detail/9p38m1hx9hvc)) · **Ubuntu 22.04 X11** (AppImage beta)

<details>
<summary>Linux: 오래된 AppImageLauncher</summary>

오래된 AppImageLauncher(Ubuntu PPA의 2022년 버전 포함)가 설치되어 있으면 SnapTray AppImage가 시작되지 않고 `fuse: memory allocation failed`, `Can't open squashfs image: Bad address`, `execv error: No such file or directory` 등의 오류가 나타날 수 있습니다. 이러한 메시지는 메모리 부족이 아니라 [AppImageLauncher 호환성 문제](https://github.com/AppImage/type2-runtime/issues/121)를 나타낼 수 있습니다.

AppImageLauncher가 설치되어 있다면 [공식 릴리스](https://github.com/TheAssassin/AppImageLauncher/releases)에서 시스템에 맞는 `.deb`를 다운로드하여 업데이트하세요. Ubuntu x86_64에서는 `amd64.deb`를 선택합니다. 기존 PPA는 문제가 있는 버전을 계속 제공할 수 있으므로 [공식 Ubuntu 설치 안내](https://github.com/TheAssassin/AppImageLauncher/wiki/Install-on-Ubuntu-or-Debian)를 따르세요.

업데이트 후 실행이 멈춘 것처럼 보이면 해당 터미널에서 `Ctrl+C`를 누른 뒤, 재부팅 없이 사용자 서비스를 다시 불러와 보세요.

```bash
systemctl --user daemon-reload
systemctl --user restart appimagelauncherd.service
# <version>과 경로를 다운로드한 AppImage에 맞게 바꾸세요.
timeout 15s ./SnapTray-<version>-x86_64.AppImage --version
```

`Created symlink ... appimagelauncherd.service`는 정상적인 서비스 설정 메시지입니다. 버전 확인에 성공하면 평소처럼 SnapTray를 실행할 수 있습니다. 터미널을 계속 사용하려면 백그라운드에서 실행하세요.

```bash
nohup ./SnapTray-<version>-x86_64.AppImage > /tmp/snaptray.log 2>&1 &
```

SnapTray는 시스템 트레이에서 실행되며 기본 창을 자동으로 열지 않습니다. 트레이 아이콘을 확인하세요. 서비스를 재시작해도 해결되지 않으면 [압축을 풀어 실행하는 방법](docs/developer/release-packaging.md#linux)(영문)을 참고하세요.

</details>

## 더 알아보기

- 릴리스: [GitHub Releases](https://github.com/victorfu/snap-tray/releases)
- 사용자 문서: [문서 홈](docs/ko/docs/index.md)
- 튜토리얼: [튜토리얼 허브](docs/ko/docs/tutorials/index.md)
- CLI: [CLI 레퍼런스](docs/ko/docs/cli.md)
- 문제 해결: [문제 해결](docs/ko/docs/troubleshooting.md)

## 개발자용

SnapTray를 소스에서 빌드하거나 코드베이스에 참여하려면 [개발자 문서](docs/developer/index.md)(영문)에서 시작하세요.

<details>
<summary>로컬 빌드 및 테스트</summary>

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

추가 개발자 레퍼런스(영문):

- [소스에서 빌드](docs/developer/build-from-source.md)
- [릴리스 및 패키징](docs/developer/release-packaging.md)
- [아키텍처 개요](docs/developer/architecture.md)

## 라이선스

[MIT License](LICENSE)
