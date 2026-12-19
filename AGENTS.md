# SnapTray Project

SnapTray is a Qt 6 screenshot and annotation application for macOS, Windows, and Ubuntu 22.04 X11 beta. It provides region capture, on-screen annotation, pin windows, and screen canvas mode across supported platforms. Linux X11 recording uses system FFmpeg and PulseAudio libraries, including audio, preview, and export. OCR remains macOS/Windows only.

## Canonical Docs

Use these as the source of truth instead of growing this file into a second README:

- Developer docs index: `docs/developer/index.md`
- Build from source: `docs/developer/build-from-source.md`
- Release and packaging: `docs/developer/release-packaging.md`
- Architecture overview: `docs/developer/architecture.md`
- User docs home: `docs/docs/index.md`

## Build Instructions

### Windows

Use `cmd.exe` or PowerShell with the MSVC developer environment loaded.

```batch
scripts\build.bat                   REM Debug build
scripts\build-release.bat           REM Release build
scripts\run-tests.bat               REM Build and run tests
scripts\build-and-run.bat           REM Debug build + run app
scripts\build-and-run-release.bat   REM Release build + run app
```

### macOS

```bash
./scripts/build.sh                  # Debug build
./scripts/build-release.sh          # Release build
./scripts/run-tests.sh              # Build and run tests
./scripts/build-and-run.sh          # Debug build + run app
./scripts/build-and-run-release.sh  # Release build + run app
```

### Linux beta

Use Ubuntu 22.04 X11 with Qt 6.12.0 for the supported Linux beta target.

```bash
./scripts/build.sh                  # Debug build
./scripts/build-release.sh          # Release build
./scripts/run-tests.sh              # Build and run tests
./scripts/build-and-run.sh          # Debug build + run app
./scripts/build-and-run-release.sh  # Release build + run app
```

For routine verification, use the build and test scripts. Running the app is only required for manual UI validation.

## Prerequisites

- Qt 6.12.0 on all supported platforms
- CMake 3.16+
- Ninja
- macOS: Xcode Command Line Tools
- Windows: Visual Studio 2022 Build Tools and Windows SDK
- Linux beta: Ubuntu 22.04 X11 plus the X11/XCB development packages listed in `docs/developer/build-from-source.md`
- Git for FetchContent dependencies

Key auto-fetched dependencies:

- QHotkey
- libspng 0.7.4
- libwebp 1.3.2
- ZXing-CPP v2.2.1
- Monocypher 4.0.2 (Device Sync cryptography)

## Repository Landmarks

- `include/` and `src/` mirror the main subsystems
- `src/qml/` contains overlays, dialogs, panels, toolbar, settings, and shared controls
- `tests/` contains Qt Test suites organized by subsystem
- `docs/` contains the website, user docs, and developer docs
- `packaging/` contains macOS, Windows, and Linux AppImage distribution scripts

For the detailed repository map and subsystem boundaries, use `docs/developer/architecture.md`.

## Architecture Rules

### Settings managers are the preferred configuration boundary

Use the subsystem manager instead of direct `QSettings` access whenever one exists.

Common examples:

- `AnnotationSettingsManager`
- `FileSettingsManager`
- `PinWindowSettingsManager`
- `OCRSettingsManager`
- `WatermarkSettingsManager`
- `RecordingSettingsManager`
- `UpdateSettingsManager`
- `BeautifySettingsManager`
- `RegionCaptureSettingsManager`
- `LanguageManager`

### Hotkeys are centralized

Use `HotkeyManager` as the entry point for global hotkey registration. Do not create `QHotkey` instances directly inside feature code.

### Tool behavior is data-driven

Use `ToolId`, `ToolDefinition`, handlers, and `ToolRegistry`. Prefer lookup tables and capability maps over repetitive `switch` statements.

### Platform abstraction is explicit

Use `PlatformFeatures` and the platform layer instead of scattering OS-specific checks through feature code.

### Recording is screen-first

Recording entry is driven by the tray menu or recording hotkey and always records a full screen source. The CLI does not support recording. Region Selector remains screenshot-only and must not regain region-recording semantics. Linux recording is enabled by `SNAPTRAY_ENABLE_LINUX_RECORDING`; X11 keeps active recording controls in the tray so floating controls are not captured.

Choosing a region happens after recording, by cropping in the Recording Preview; capture itself stays full screen. The one exception is opt-in (#194, off by default): an area chosen before recording with the recording-only `QmlRecordingAreaSelector` (never Region Selector). In edit mode (preview on) capture still stays full screen and the area only becomes the preview's initial crop, kept in the session manifest for recovery. In quick mode (preview off) there is no preview to crop in, so the area itself is the recorded region.

### Shared glass UI stays shared

Use `GlassRenderer` and existing toolbar style helpers for floating panels instead of inventing new local visual systems.

## Verification Expectations

- For local edits, preview the suggested modules with `scripts/run-tests.sh --affected --dry-run` or `scripts\run-tests.bat --affected --dry-run`. Omit `--dry-run` to run them. Include any additional dependents you identify.
- For routine changes, build affected targets and run tests for the changed modules and their dependents. Use `scripts/run-tests.sh PinWindow Qml` or `scripts\run-tests.bat PinWindow Qml` with the relevant CTest prefixes. Build the app separately if the selected targets do not compile the changed code.
- Run the full suite (omit module arguments) for shared infrastructure changes, broad refactors, uncertain impact, release preparation, or explicit requests. CI also runs full regression tests.
- For documentation-only edits, run relevant documentation checks and skip unrelated builds and tests.
- Report which checks ran, their results, and whether full regression testing was skipped.
- On Windows, if you invoke `ctest` or a Qt test binary directly, prepend `%QT_PATH%\bin` to `PATH` first so `Qt6Testd.dll` and other debug Qt DLLs resolve; `scripts/run-tests.bat` is the canonical example
- If a change touches packaging, signing, or release behavior, verify against `docs/developer/release-packaging.md`

## Release Workflow

- `CHANGELOG.md` is the source of truth for curated release notes. Add or update the matching version section before preparing or pushing a release tag.
- Keep `project(SnapTray VERSION ...)` in `CMakeLists.txt` in sync with the tag name `vX.Y.Z`. The release workflow fails if the tag version and CMake version do not match.
- For release tags, create the local tag with `git tag vX.Y.Z`. Leave pushing the tag to manual execution.
- GitHub Actions handles the rest: macOS, Windows, and Linux AppImage builds, signing/notarization where applicable, GitHub Release creation, appcast updates, and website release page generation.
- Do not add Xcode or `MARKETING_VERSION` guidance. SnapTray release versioning is CMake-driven.
- For the full release procedure, use `docs/developer/release-packaging.md`.

## Logging and Style

### Logging

- `qDebug()`: development diagnostics, suppressed in release
- `qWarning()`: hardware or API failures
- `qCritical()`: critical errors

### Style

- Use C++17 features where they improve clarity
- Prefer `auto` for complex types and explicit types for simple primitives
- Use `nullptr` instead of `NULL`
- Prefer `QPoint` and `QRect` over loose coordinate tuples

## Testing Guidance

- Tests live under `tests/<Component>/tst_<Name>.cpp`
- The suite uses Qt Test with helpers such as `QCOMPARE` and `QVERIFY`
- Important test areas include CLI, Cursor, Detection, Encoding, Hotkey, PinWindow, Qml, RecordingManager, RegionSelector, ScreenCanvas, Settings, Tools, Update, and Utils

## Patterns to Avoid

- Direct `QSettings` access where a settings manager already exists
- Repetitive `switch` statements that should be lookup tables
- Inline magic numbers without named constants

## When You Need More Detail

Do not re-expand this file with long project inventories unless the information is agent-critical and cannot live elsewhere.

- Build and toolchain detail: `docs/developer/build-from-source.md`
- Packaging and signing: `docs/developer/release-packaging.md`
- Repository structure and subsystem ownership: `docs/developer/architecture.md`
