---
last_modified_at: 2026-12-25
layout: docs
title: Build from Source
seo_title: "Build SnapTray from Source: macOS, Windows and Linux Beta Toolchain"
description: Build SnapTray locally on macOS, Windows, or Ubuntu 22.04 X11 beta with the supported scripts, toolchains, and manual CMake flows.
permalink: /developer/build-from-source/
lang: en
route_key: developer_build_from_source
nav_data: developer_nav
docs_copy_key: developer
---

## Supported platforms

SnapTray currently supports macOS, Windows, and Ubuntu 22.04 X11 beta.

### Runtime targets

- macOS 14.0+
- Windows 10+
  - Live Update requires Windows 10 version 2004 (build 19041) or later.
- Ubuntu 22.04 X11 beta

### Development prerequisites

- Qt 6.12.0 on all supported platforms, with Widgets, Gui, Svg, Concurrent, Network, Quick, QuickControls2, and QuickWidgets
- Qt Image Formats add-on (`qtimageformats`) for WebP/TIFF image import
- CMake 3.16+
- Ninja
- Git for FetchContent dependencies
- macOS: Xcode Command Line Tools
- Windows: Visual Studio 2022 Build Tools and Windows SDK

### Linux

- Ubuntu 22.04 X11 session
- Qt 6.12.0 with Widgets, Gui, Svg, Concurrent, Network, Quick, QuickControls2, and QuickWidgets
- Qt Image Formats add-on (`qtimageformats`) for WebP/TIFF image import
- CMake 3.16+
- Ninja
- Git
- X11 development libraries required by Qt and QHotkey
- zlib development headers (`zlib1g-dev`), used by libspng for PNG thumbnails
- FFmpeg, PulseAudio, and XCB shared-memory development packages (see Linux recording below)

### Auto-fetched dependencies

- [QHotkey](https://github.com/Skycoder42/QHotkey) for global hotkeys
- [libspng 0.7.4](https://github.com/randy408/libspng) for streaming PNG thumbnails
- [Monocypher 4.0.2](https://monocypher.org/) for Device Sync encryption (X25519, ChaCha20-Poly1305, BLAKE2b)
- [libwebp 1.3.2](https://github.com/webmproject/libwebp) for WebP animation encoding
- [ZXing-CPP v2.2.1](https://github.com/zxing-cpp/zxing-cpp) for QR and barcode processing

## Recommended build scripts

Use the repository scripts for day-to-day development. They encode the supported build shape and are the default verification path for agents and contributors.

On all three platforms, the Debug and Release build and build-and-run scripts
build only the `SnapTray` target and its dependencies by default. To enable
tests and developer tools and compile all default Debug targets, use
`./scripts/build.sh --all` or `scripts\build.bat --all`. For a configured
Release tree with testing enabled, run
`cmake --build release --target all --parallel 8` in an x64 MSVC
developer shell on Windows or your usual shell on macOS and Linux.
Building test executables does not run them.

The Debug and Release app scripts and `run-tests.sh` / `run-tests.bat`
compare the first `ninja` or `ninja-build` found on `PATH` with the
one cached in the build directory. They use the newer version and keep the
cached path on a tie. A change of executable triggers a one-time CMake
reconfiguration. Use `cmake --build` for manual builds so the same Ninja
reads and writes the incremental build log.

### macOS

CI and release packaging use the Qt 6.12.0 `clang_64` SDK with `qtimageformats`.
For local builds, set `QT_ROOT_DIR` to that SDK (for example,
`$HOME/Qt/6.12.0/macos`). Without it, local scripts use `brew --prefix qt`,
which is not version-pinned. When changing SDKs, use a fresh build directory
so existing CMake package caches cannot retain the previous Qt.

```bash
export QT_ROOT_DIR="$HOME/Qt/6.12.0/macos"
./scripts/build.sh                  # Debug build
./scripts/build-release.sh          # Release build
./scripts/run-tests.sh              # Build and run tests
./scripts/build-and-run.sh          # Debug build + run app
./scripts/build-and-run-release.sh  # Release build + run app
```

### Linux

Ubuntu 22.04 X11 beta uses the Qt 6.12.0 `linux_gcc_64` SDK with
`qtimageformats`, matching Linux CI and AppImage packaging. Select it explicitly:

```bash
export QT_ROOT_DIR="$HOME/Qt/6.12.0/gcc_64"
./scripts/build.sh
./scripts/build-release.sh
./scripts/run-tests.sh
```

When switching Qt versions, move aside or remove `build`, `release`, and
`release-linux` before building. The local scripts can otherwise retain cached
Qt package paths. For a clean verification build, also set `CCACHE_DISABLE=1`
to compile without reusing compiler-cache results.

#### Run Linux tests in Docker

On a Linux x86-64 host with a local Docker Engine, run the suite on a private
Xvfb desktop. The container mounts the checkout and the Linux Qt SDK read-only.
The media tests use their own PulseAudio server with generated audio.

```bash
export QT_ROOT_DIR="$HOME/Qt/6.12.0/gcc_64"
./scripts/run-tests-docker.sh
./scripts/run-tests-docker.sh -R '^Encoding_LinuxMedia$'  # Run one CTest suite
```

The first run downloads the Ubuntu 22.04 image dependencies and builds the
Release targets. Later runs reuse the image layers and the separate
`cmake-build-docker/build/` directory. The build and test container defaults
to four CPUs and 8 GiB of memory, with four parallel build jobs. Override these
with `SNAPTRAY_DOCKER_CPUS`, `SNAPTRAY_DOCKER_MEMORY`, and
`CMAKE_BUILD_PARALLEL_LEVEL`.

Each run prints its host directory under `cmake-build-docker/results/`.
Open `test-results.xml` for JUnit results or `LastTest.log` for CTest output.
Failed runs retain the available reports, and the script returns the failure
status. If setup or compilation fails before CTest starts, see
`image-build.log` or `run.log` in the same directory.

### Windows

```batch
scripts\build.bat                   REM Debug build
scripts\build-release.bat           REM Release build
scripts\run-tests.bat               REM Build and run tests
scripts\build-and-run.bat           REM Debug build + run app
scripts\build-and-run-release.bat   REM Release build + run app
```

`scripts\run-tests.bat` prepends `%QT_PATH%\bin` to `PATH` before `ctest`. If you run Windows debug tests manually, do the same first so `Qt6Testd.dll` and other Qt debug DLLs can be found.

The local deployment helper also refreshes Qt Test and the offscreen platform
plugin from the selected SDK. Tests that set `QT_QPA_PLATFORM=offscreen` need
`build\bin\platforms\qoffscreend.dll` in a Debug build; `windeployqt` alone
deploys the application's Windows platform plugin and can leave this test-only
plugin missing.

The Windows scripts reconfigure an existing build directory when its cached Qt installation differs from `QT_PATH` or its build type differs from the script's Debug/Release mode. They preserve unrelated CMake options, refresh cached Qt package paths, and redeploy the selected Qt runtime before running the app or tests. Failed configuration, builds, or deployment stop the script; the next run retries the pending update.

For validation, prefer `build.sh` / `build.bat` and the test scripts. Running the app is useful for manual QA but not required for every change.

The native build and test scripts default to eight parallel jobs. Set `CMAKE_BUILD_PARALLEL_LEVEL` to override the default, for example `CMAKE_BUILD_PARALLEL_LEVEL=2 ./scripts/build.sh` on Linux or macOS, or `$env:CMAKE_BUILD_PARALLEL_LEVEL = '2'` before running the script in PowerShell.

## PowerShell with MSVC

The Windows build and test scripts load the x64 MSVC developer environment automatically using Visual Studio Installer's `vswhere`, preserving an existing x64 developer environment. This supplies the standard C++ headers and Windows SDK libraries even when CMake reuses a cached compiler path. Missing headers such as `optional` or `type_traits` usually indicate that this environment was not loaded.

For manual CMake commands from PowerShell, load the Visual Studio developer shell first (adjust the installation path for your machine):

```powershell
Import-Module "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools" -DevCmdArguments '-arch=x64' -SkipAutomaticLocation
```

## Manual CMake flows

Use manual configure/build only when you need custom flags or when debugging the build itself.

### macOS (Debug)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR"
cmake --build build --parallel 8
# Output: build/bin/SnapTray-Debug.app
```

### macOS (Release)

```bash
cmake -S . -B release -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR"
cmake --build release --parallel 8
# Output: release/bin/SnapTray.app
```

### Windows (Debug)

```batch
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64
cmake --build build --parallel 8
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe build\bin\SnapTray-Debug.exe
```

### Windows (Release)

```batch
cmake -S . -B release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.12.0/msvc2022_64
cmake --build release --parallel 8
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe --release release\bin\SnapTray.exe
```

## Build outputs and build modes

- `Debug` builds use the display name `SnapTray-Debug` and a debug bundle identifier on macOS
- `Release` builds use the shipping app name `SnapTray`

## Linux recording with system FFmpeg

Linux X11 builds enable `SNAPTRAY_ENABLE_LINUX_RECORDING` by default. The backend
links the distribution's FFmpeg and PulseAudio libraries directly; it does not
launch the `ffmpeg` executable. Windows and macOS retain their native backends.
Existing `SNAPTRAY_ENABLE_FFMPEG_PROTOTYPE` build caches migrate to the new option.

```bash
sudo apt install zlib1g-dev pkg-config libavcodec-dev libavformat-dev libavutil-dev \
  libswscale-dev libswresample-dev libpulse-dev libxcb-shm0-dev libxcb-randr0-dev \
  libxfixes-dev libxi-dev libsecret-1-dev
./scripts/build-and-run.sh
```

`libsecret-1-dev` lets Device Sync keep the key for its saved files in the
user's keyring (GNOME Keyring, KWallet). It is required by default; configure
with `-DSNAPTRAY_USE_LIBSECRET=OFF` to build without it, in which case those
files are protected by file permissions only.

`libxfixes-dev` and `libxi-dev` let recordings keep the pointer's shape and clicks
for editing after recording; without them only its position is kept.

Select **Record Screen** in the tray and choose a screen. Recording uses a
background X11 connection with MIT-SHM when available, falling back to XCB image
transfers. Completed frames go directly to the encoding queue, independently of
GUI event delivery. The floating preparation/countdown UI is hidden before recording;
use the tray's **Pause Recording**, **Resume Recording**, and **Stop Recording**
actions or the recording hotkey. X11 captures the composed desktop, so menus and
other visible applications can still appear. Live pin updates remain disabled.

Microphone and system audio use PulseAudio, including PipeWire's PulseAudio
compatibility server. System audio is the default output device's monitor;
**Both** mixes that monitor with the selected microphone at 48 kHz stereo.
Recordings encode H.264 video and optional AAC audio. Recording Preview supports
playback with audio, seeking, cropping, trimming, MP4 export with AAC passthrough,
and GIF/WebP conversion through the FFmpeg frame reader.

The encoder attempts VA-API on available render nodes, then NVIDIA NVENC, then
software H.264 (`libx264` or `libopenh264`). A listed encoder is not considered
usable until initialization succeeds. GPU drivers must be supplied by the host.
For diagnosis, `SNAPTRAY_FFMPEG_ENCODER=software` forces CPU encoding;
`h264_vaapi` or `h264_nvenc` selects that hardware attempt with software fallback.
Debug logs report the selected encoder and mean capture/conversion/encoding
costs. Actual frame rate still depends on screen resolution, CPU/GPU, and load.

```bash
# Canonical suite; audio integration tests use an isolated PulseAudio server.
sudo apt install pulseaudio pulseaudio-utils xvfb xauth
./scripts/run-tests.sh
# Generated media only; no screen or microphone access:
QT_QPA_PLATFORM=offscreen ./build/bin/SnapTray --internal-recording-smoke-check
# Optional 4K throughput check, generated scene on an isolated display:
SNAPTRAY_TEST_ISOLATED_X11=1 SNAPTRAY_TEST_BENCHMARK_4K=1 \
  SNAPTRAY_FFMPEG_ENCODER=software QT_QUICK_BACKEND=software XDG_SESSION_TYPE=x11 \
  xvfb-run -a -s '-screen 0 3840x2160x24' \
  ./build/bin/Encoding_LinuxRecordingPrototype benchmark4K
# Optional standalone silent-recording diagnostic window:
cmake --build build --target SnapTrayRecordingPrototype
```

Unpackaged binaries need the FFmpeg ABI used at build time. An Ubuntu 22.04 build
linked to `libavcodec.so.58` cannot substitute another distribution's newer
SONAME. AppImage packaging bundles the build distribution's shared media
libraries as a matching set and verifies encoding, decoding, and crop export
inside the extracted artifact. The host still supplies its audio server and GPU
drivers. Disable recording for a minimal build with
`cmake -S . -B build -DSNAPTRAY_ENABLE_LINUX_RECORDING=OFF`.

## Build optimization

The build system automatically uses compiler caching when available.

### Local cache tools

#### macOS

```bash
brew install ccache
```

#### Windows

```bash
scoop install sccache
```

### Current optimization strategy

| Optimization | Where | Effect |
|---|---|---|
| `ccache` / `sccache` auto-detection | `CMakeLists.txt` | Reuses eligible compilations across builds |
| `/Z7` debug info for MSVC | `CMakeLists.txt` | Improves cacheability for Windows debug builds |
| FetchContent dependency caching | CI | Reduces repeated third-party rebuild cost |

### Precompiled headers

The `snaptray_core`, `snaptray_ui` and `snaptray_qml` libraries each precompile
a private set of Qt headers. Keep direct includes in source files so they
also compile without the precompiled headers (PCH). On macOS, Objective-C++
sources skip the C++ PCH.

PCH can reduce compiler cache hits. On Windows, sccache marks MSVC
commands using `/Yc` or `/Fp` as non-cacheable. Depending on the compiler and
configuration, ccache can also bypass PCH compilations. If you frequently
rebuild from a warm compiler cache, compare build times with PCH on and off.

Windows and macOS CI first build and test without PCH to check direct includes.
They then rebuild `snaptray_core`, `snaptray_ui` and `snaptray_qml` with PCH
enabled. Linux CI and local builds keep PCH enabled by default.

To check for missing includes, configure with
`-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON` and build the same target. Use
`-DCMAKE_DISABLE_PRECOMPILE_HEADERS=OFF` to restore PCH in that build directory.
Switching modes recompiles affected sources. On Windows, use the x64 MSVC
developer shell for these manual CMake commands.

## Local verification

For a focused change, build the closest test target in a test-enabled build
directory and run the Qt Test functions or data rows covering the change.
For example, on macOS or Linux:

```bash
cmake --build build --target RegionSelector_RegionInputHandler --parallel 8
./build/tests/RegionSelector_RegionInputHandler testIdleHoverRepaintsOnlyOnceWithoutCompanion
```

When the entire executable is relevant or needs the environment set by CTest,
select its exact registered name:

```bash
ctest --test-dir build -R '^RegionSelector_RegionInputHandler$' --output-on-failure
```

For module-wide coverage, pass one or more case-sensitive CTest module names (the prefix before the first
underscore) to build their executables and dependencies and run matching tests.
For example, `PinWindow` selects `PinWindow_*`. Include related modules explicitly.

```bash
./scripts/run-tests.sh PinWindow Qml
```

```batch
scripts\run-tests.bat PinWindow Qml
```

An unknown or unavailable module fails the command. Run targeted tests by default.
Omit all arguments to build everything and run the full suite only when the user
explicitly requests it. Run the application build separately if the
selected tests do not compile your app changes. For standalone developer tools
or other targets outside the app, use the Debug build script with `--all`.
Open the app for manual UI checks
when needed.

On macOS, start native UI and capture tests with the display awake and the
desktop unlocked. `run-tests.sh` uses `caffeinate -d` to prevent idle display
sleep during the build and test run. A dry run leaves display sleep unchanged.

Use `scripts/run-tests.sh --affected --dry-run` or
`scripts\run-tests.bat --affected --dry-run` to preview the selection for
local changes. Use this list to find relevant tests.
The preview may configure
the build directory. The selector checks staged, unstaged and non-ignored
untracked files. It does not compare committed branches. On a clean checkout, select tests explicitly.

The mapping in `scripts/affected-tests.cmake` includes related modules for
known source paths. Unmapped files, shared code, missing modules and Git
errors select the full suite. If the preview is too broad, manually select the cases
that exercise the changed behavior. Keep this mapping in sync with new dependencies.

On Windows debug builds, manual `ctest` runs should inherit a `PATH` that starts with `%QT_PATH%\bin`, matching `scripts\run-tests.bat`.

## Build troubleshooting

### macOS: app blocked by Gatekeeper

For official signed and notarized releases, Gatekeeper warnings should not appear. For local ad-hoc builds, you can clear quarantine attributes if needed:

```bash
xattr -cr /Applications/SnapTray.app
```

### Windows: missing DLL or Qt platform plugin

If you see errors such as `Qt6Core.dll was not found` or `no Qt platform plugin could be initialized`, deploy Qt dependencies with `windeployqt`:

```batch
C:\Qt\6.12.0\msvc2022_64\bin\windeployqt.exe build\bin\SnapTray-Debug.exe
```

Replace the Qt path if your installation lives elsewhere.

## Next step

- Go to [Release & Packaging](release-packaging.md) when you need distributable artifacts
- Go to [Architecture Overview](architecture.md) when you need repository structure or subsystem guidance
- Go to [Region capture performance checks](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/region-capture.md) when you need capture or toolbar timing traces
