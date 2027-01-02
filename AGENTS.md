# SnapTray

SnapTray uses Qt 6.12.0 on macOS, Windows and Ubuntu 22.04 X11 (beta). OCR is macOS/Windows only.

Use the [developer guide](docs/developer/index.md) for setup and the [user guide](docs/docs/index.md) for feature behavior. When conventions change, review these rules, remove stale guidance and link to existing docs. Keep module-specific instructions in the nearest relevant `AGENTS.md`. Place new developer documents where the [document table](docs/developer/index.md#where-new-documents-go) says, and remove finished plans and one-off records as it describes.

## Implementation

- Follow the [architecture](docs/developer/architecture.md) and its [style and logging guidelines](docs/developer/architecture.md#development-guidelines). Use named constants for magic numbers.
- Use the subsystem settings manager when available.
- Register global hotkeys through `HotkeyManager`. Never instantiate `QHotkey` in feature code.
- Define tool behavior through `ToolId`, `ToolDefinition`, handlers and `ToolRegistry`. Prefer capability maps or lookup tables over repetitive switches.
- Route OS-specific behavior through `PlatformFeatures` and the platform layer.
- Reuse `GlassRenderer` and toolbar style helpers for floating panels.
- For desktop UI changes, use [snaptray-ui-ux](.codex/skills/snaptray-ui-ux/SKILL.md) and the [UI checks](docs/developer/ui-design-guidelines.md#desktop-ui-checks). Use [snaptray-audit-ui-ux](.codex/skills/snaptray-audit-ui-ux/SKILL.md) for UI reviews.
- Start recording from the tray or recording hotkey only. Keep Region Selector screenshot-only and recording out of the CLI. For all recording changes, including UI, headers, preview and recovery, read the [recording rules](src/recording/AGENTS.md).

## Verification

Before adding or changing tests, check existing coverage and follow the [test maintenance rules](tests/AGENTS.md).

- For documentation-only edits, check the changed docs and links. Skip unrelated builds and tests.
- For code changes, follow the [local verification guide](docs/developer/build-from-source.md#local-verification) from the repo root. On Windows use the MSVC developer environment and the corresponding `.bat` scripts.
- Keep local builds at eight parallel jobs or fewer unless the user requests otherwise.
- By default, build only the test targets that cover the changed behavior and run only the relevant Qt Test functions or data rows. Use an exact CTest name only when most of the executable covers the change or the test needs its CTest environment. Never run all of a large suite such as `App_MainApplicationTrayMenu` for a few relevant cases.
- Use `--affected --dry-run` as a discovery aid. If the preview is broad or uncertain, choose cases manually. Expand to a whole module only when the change warrants that coverage or the user requests it.
- Full test runs belong to CI. Locally, run the full suite, or all of a large test executable, only when the user explicitly requests it. This applies even for shared infrastructure, broad refactors, uncertain impact, release preparation and splitting a run into parallel parts.
- Run `./scripts/build.sh` separately if selected tests omit changed app code. For changes to standalone tools or other targets outside the app, use `./scripts/build.sh --all` or `scripts\build.bat --all` to compile all default targets without running tests. Launch the app only for manual UI checks.
- On Windows prepend `%QT_PATH%\bin` to `PATH` before running CTest or Qt test binaries directly.
- Report checks, results and whether full regression testing was skipped.

## Releases

- Verify packaging, signing and release changes against the [release guide](docs/developer/release-packaging.md).
- Before tagging, update [CHANGELOG.md](CHANGELOG.md) and match `project(SnapTray VERSION ...)` in [CMakeLists.txt](CMakeLists.txt) to `vX.Y.Z`. Keep versioning in CMake. Omit Xcode and `MARKETING_VERSION` guidance.
- Create release tags locally with `git tag vX.Y.Z`. Leave pushing to the user.
