# Scrolling capture handoff

**Next milestone — Windows Debug.** Implement automatic window capture in
the SnapTray application, starting with Chrome and Edge. The shared
controller and macOS backend landed in [`cdcadbd6`](https://github.com/victorfu/snap-tray/commit/cdcadbd641a88e8ef5922abc79f5be9b5a2ea245).
This is a minimum baseline. Continue from the current branch if it
already contains that work.

## Start a session on a new machine

Read the checkout's `AGENTS.md`, [issue #265](https://github.com/victorfu/snap-tray/issues/265),
the [acceptance record](validation/scroll-capture.md) and the
[current interaction design](../superpowers/specs/2026-12-12-scrolling-capture-design.md).
Check the repository, branch and local changes before editing.

```bat
git remote -v
git status --short --branch
git log -1 --oneline
git merge-base --is-ancestor cdcadbd6 HEAD
```

Exit code 0 on the last command confirms ancestry. If the commit is
missing, fetch the latest refs and inspect divergence or shallow history.
On a clean tracking branch, fast-forward where appropriate. Preserve
local commits and edits. Do not reset a checkout to the baseline.
Check which milestones below are already present before implementing them.

### Prompt for Windows Codex

> 請閱讀本文件、AGENTS.md、GitHub issue #265 和技術驗收文件的 Windows 章節。
> 核對目前分支後，從尚未完成的 Windows 里程碑接手，直接實作到 Debug 主程式可操作。
> 優先驗證 Chrome、Edge 和記事本，使用原生自動捲動，保留所有安全檢查。
> 每個已驗證的里程碑可以本機 commit，不要 push。請用繁體中文回報實測、失敗案例、
> 長圖位置、環境限制和下一步，並更新這兩份文件。

## Platform status at handoff

| Platform | Available now | Next work |
|---|---|---|
| macOS | Debug tray action, optional shortcut, automatic down/up capture, segment preview, copy/save/pin | Preserve behavior. Test other apps, display scales, focus changes and rendering differences. |
| Windows | UI Automation (UIA) locator and scroll injector, physical/logical coordinate helpers, probe evidence | Implement the application backend, wire Debug gates and run the [Windows matrix](validation/scroll-capture.md#windows). |
| Linux X11 beta | Shared image code and an unsupported scroll backend | Later evaluate native target identification and input delivery on X11. Keep unsupported detection explicit. No Wayland claim. |

No platform has release approval. Keep `PlatformCapabilities::supportsScrollCapture`
false. The experimental entry is gated separately. The historical HTML
prototype and offline viewer still demonstrate manual rectangles. Neither
defines the live product workflow.

## Behavior to preserve

- Start through the tray or an optional unassigned shortcut registered by
  `HotkeyManager`. Respect mutually exclusive capture, canvas and recording work.
- Highlight a window. Click its content to capture down from the current
  position. Shift-click to capture up. Keep the final image in reading order.
  No rectangle drawing, manual wheel timing, extension, browser debugger,
  CDP or browser setting changes.
- Bind to the clicked window and innermost scrollable pane. Confirm focus,
  geometry, identity and visibility before input. Stop if the binding is
  lost. Never redirect to another pane or interact with an elevated target.
- Keep controls outside the capture. Advance one step at a time. Expose
  accepted height, a thumbnail, early finish and cancellation. A stationary
  frame can stop input but cannot prove the document end.
- Recheck the live endpoint before and after assembly. Label results as
  **segments**. Reject unsafe joins and do not deliver rejected pixels.
  Copy, save and pin each require an explicit action. Keep Light/Dark support.

## Code map

All paths below are relative to the repository root.

| Responsibility | Implementation |
|---|---|
| Interface and target identity | [WindowScrollBackend.h](../../src/scrollcapture/debug/WindowScrollBackend.h) |
| Platform example | [WindowScrollBackend_mac.mm](../../src/scrollcapture/debug/WindowScrollBackend_mac.mm) |
| Shared lifecycle and delivery | [WindowScrollCapture.cpp](../../src/scrollcapture/debug/WindowScrollCapture.cpp) and [ScrollCaptureSession](../../include/scrollcapture/ScrollCaptureSession.h) |
| Windows primitives | [ScrollCapturePlatform_win.cpp](../../src/scrollcapture/ScrollCapturePlatform_win.cpp), [ScrollAreaLocator](../../include/scrollcapture/ScrollAreaLocator.h), [ScrollInjector](../../include/scrollcapture/ScrollInjector.h) |
| Motion and assembly | [RowHashShiftEstimator](../../src/scrollcapture/RowHashShiftEstimator.cpp), [ScrollContentAssembler](../../src/scrollcapture/ScrollContentAssembler.cpp) |
| Shared UI | [Select.qml](../../src/scrollcapture/debug/Select.qml), [Controls.qml](../../src/scrollcapture/debug/Controls.qml), [Preview.qml](../../src/scrollcapture/debug/Preview.qml) |
| Entry and build gates | [MainApplication.cpp](../../src/MainApplication.cpp), [HotkeyTypes.h](../../include/hotkey/HotkeyTypes.h), [root CMake](../../CMakeLists.txt), [backend CMake](../../src/scrollcapture/debug/CMakeLists.txt), [test CMake](../../tests/CMakeLists.txt) |
| Test entry points | [Tray and lifecycle](../../tests/App/tst_MainApplicationTrayMenu.cpp), [hotkey categories](../../tests/Hotkey/tst_HotkeyManager.cpp), [scroll tests](../../tests/ScrollCapture), [probe guide](../../tools/scroll-probe/README.md) |

## Windows implementation sequence

### 1. Establish a native baseline

Use [Windows build instructions](build-from-source.md) and an interactive,
unlocked test desktop. Run in `cmd.exe` from the repo root. Use the matching
MSVC Qt installation. The batch scripts load the compiler environment.

```bat
scripts\build.bat
cmake --build build --target SnapTrayScrollProbe
build\bin\SnapTrayScrollProbe.exe inspect
```

Check the targeted pane before injection. Stop inspect with
`Ctrl+Alt+Shift+Q`. For a first measurement, use a disposable long page
and a fresh output folder. Focus the page and move the pointer over the
body during the countdown. The following command scrolls the target.

```bat
mkdir build\scroll-win-01
build\bin\SnapTrayScrollProbe.exe measure --delay 5 --scroll wheel-delta --amount 120 --repeats 10 --frames-dir build\scroll-win-01\frames --content-output build\scroll-win-01\content.png --output build\scroll-win-01\results.jsonl
```

Use fresh output names for delta 40 and UIA methods. Record failures
and keep the original frames. The probe's
`--auto-capture` flag is currently macOS-only. A successful probe export
does not establish that the Windows tray command exists.

### 2. Implement the Windows backend

- Add a Windows implementation under `src/scrollcapture/debug/`, for
  example `WindowScrollBackend_win.cpp`. Supply exactly one platform
  definition of `WindowScrollBackend::create()` per build. Keep Win32
  and COM dependencies local. Reuse the existing locator and injector.
- Implement `permissionError()`, `openPermissions()`, `targetAt()`,
  `activate()`, `attach()`, `position()` and `scroll(bool upward)`.
  Handle unavailable UIA and UIPI failures explicitly. Never elevate
  automatically or change the user's wheel routing preferences.
- Track HWND, PID, root bounds and the original UIA element. Ignore only
  the specified overlay in hit testing. Distinguish pending discovery
  from invalid attachment. Check cold Chromium retries and bound waits.
  Keep COM initialization, object lifetime and calls on compatible threads.
- The interface uses **global Qt logical coordinates**. Preserve physical
  UIA bounds for diagnostics. Convert relative to the correct monitor.
  Do not reuse macOS toolbar margins, step lengths or pixel-wheel units.
- Distinguish a lost target (`std::nullopt`) from a valid target with
  unknown position. UIA percentages and view sizes can yield approximate
  offsets. Treat `UIA_ScrollPatternNoScroll` explicitly. Investigate
  discrepancies with independent frames. Do not discard contradictory
  data to satisfy the shared half-pixel check.
- Compare `WheelDelta`, `PatternSmallIncrement` and `PatternSetPercent`
  where supported. Validate direction and routing with the actual target.
  Release UIA references and restore any parked pointer safely on every exit.

### 3. Wire the Debug application

Extend the existing Apple-only CMake conditions for the app and tray
tests to Windows Debug. Select platform sources and libraries in the
backend CMake file. Keep AppKit and ARC confined to Apple. Check
`SNAPTRAY_DEBUG_SCROLL_CAPTURE` propagation, the separate hotkey enum
and metadata guards, and the category-count tests. Reuse the controller
and QML rather than duplicating the capture workflow. Audit the macOS
live smoke test and its fixture assumptions before running it on Windows.

### 4. Verify before handing off

```bat
scripts\build.bat
scripts\run-tests.bat
scripts\build-release.bat
```

When running CTest directly from the Debug build, first set `QT_PATH` to the matching Qt tree
and prepend `%QT_PATH%\bin` to `PATH`. The scripts use local environments.

```bat
set "PATH=%QT_PATH%\bin;%PATH%"
ctest --test-dir build -R "^(ScrollCapture_.*|App_MainApplicationTrayMenu|App_ScrollCaptureClipboard|Hotkey_HotkeyManager)$" --output-on-failure
```

Check which tests actually registered and which skipped. Exercise
`build\bin\SnapTray-Debug.exe` from the tray, including both directions,
early finish, cancellation, retry, target replacement, focus loss,
moving windows, overlay exclusion and explicit delivery. Verify that
`release\bin\SnapTray.exe` exposes neither command nor shortcut.
Do not claim macOS runtime parity from a Windows build.

### Completion criteria

A Windows milestone is ready for review when a user can start from the
Debug tray, select a real window, capture a checked segment, inspect and
deliver it, then start again without a stale session. Demonstrate safe
refusal on an unsuitable pane. Record unsupported cases, environment
gaps and remaining failures even if the positive path works. Provide
local artifact paths, build and test results, and commit IDs in the
session summary. Keep the [platform decision](validation/scroll-capture.md#platform-decision)
separate from this engineering milestone.

## Keeping machines in sync

1. Record the source revision, tested platform, commands, results, rejected
   cases and untested environments in [the acceptance record](validation/scroll-capture.md#updating-this-document).
   Keep raw images, logs, profiles and private data local. Use public or
   controlled content and isolated settings and clipboard tests.
2. Update this handoff's status table and next milestone when they change.
   Preserve results from other platforms. If two machines worked in
   parallel, reconcile their evidence by revision and platform.
3. Stage explicit files and run `git diff --cached --check`. Commit verified
   milestones locally. Do not push unless explicitly requested. The next
   machine can fetch only published commits.
