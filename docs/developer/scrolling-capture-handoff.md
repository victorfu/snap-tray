# Scrolling capture handoff

Start with the [Chrome article limits](validation/scroll-capture.md#chrome-article-limits-at-150),
the [Chrome reading columns](validation/scroll-capture.md#chrome-reading-columns-at-150),
the [13 Chrome refusals](validation/scroll-capture.md#chrome-public-page-refusals-at-150),
the [Chrome 150% bottom and corner measurements](validation/scroll-capture.md#chrome-document-edges-at-150),
the [Edge 150% frame measurements](validation/scroll-capture.md#edge-rounded-documents-at-150)
and the [Windows live rerun after #540](validation/scroll-capture.md#windows-live-rerun-after-540)
for historical step sizes and independent references. The earlier
[public site results](validation/scroll-capture.md#public-page-smoke-test)
used a different first step.

**Phase one is browsers only.** Edge and Chrome on Windows, Safari and
Chrome on macOS. See the [scope and completion criteria](validation/scroll-capture.md#phase-one-scope).
Other applications are in [issue #542](https://github.com/victorfu/snap-tray/issues/542). See [outside phase one](#outside-phase-one).

**Windows browser handoff.** Track native verification in
[#567](https://github.com/victorfu/snap-tray/issues/567) alongside
[product integration](https://github.com/victorfu/snap-tray/issues/569).
[macOS acceptance](https://github.com/victorfu/snap-tray/issues/568) is independent.
Review the public trials at
[100%](validation/scroll-capture.md#windows-public-pages-at-100),
[125%](validation/scroll-capture.md#windows-public-pages-at-125) and
[150%](validation/scroll-capture.md#windows-public-pages-at-150).
Chrome and Edge have independent full-pane proof on the numbered fixture and [verified MDN segments](validation/scroll-capture.md#windows-article-and-list-segments)
for the article and filter list. Keep Windows and macOS acceptance and
release decisions separate. Read the
[100%](validation/scroll-capture.md#windows-controls-at-100) and
[125%](validation/scroll-capture.md#windows-controls-at-125)
controls before changing the frame rules. Prioritize round-corner outer windows,
responsive layouts and independent whole-document references. The
[Notepad follow-up](validation/scroll-capture.md#notepad-follow-up) traced
W12–W14 to Notepad's rendering and UIA range. The
[new two-display runs](validation/scroll-capture.md#notepad-on-two-displays)
used a different fixture. Notepad is the first phase two candidate. The shared
controller and macOS backend landed in [`cdcadbd6`](https://github.com/victorfu/snap-tray/commit/cdcadbd641a88e8ef5922abc79f5be9b5a2ea245).
This is a minimum baseline. Continue from the current branch if it
already contains that work.

## Start a session on a new machine

Read the checkout's `AGENTS.md`, [issue #265](https://github.com/victorfu/snap-tray/issues/265),
the [acceptance record](validation/scroll-capture.md) and the
[current Debug workflow](longshot-debug.md).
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
> 核對目前分支及 100%、125%、150% 實測紀錄。第一階段只驗證 Chrome 和 Edge，記事本與其他應用在 #542。
> 150% 已量測 Chrome 底列與左下圓角、Edge 圓角框。保留部分擷取標示與裁切警告。
> 150% 最大化 Chrome 和 Edge 各跑完 20 站。兩者各有 7 站到文件底部、12 站到正文界線、1 站需手動續接，全部標示部分擷取。
> 保留 Git 的單一像素差異、GitHub Docs 的跨次載入差異、NumPy 的獨立位置比對，以及 Wikipedia 和 Apple 的失敗與重測紀錄。
> 保留原點擊位置、正文邊界和部分擷取標示。正文到達可捲動極限時，不得宣稱文件已到底。
> 保留第一步頁首檢查。NumPy 在同一位置重新選取後可以接續，兩段共用的列必須逐像素相同。
> 100% 的 Chrome 固定頁首已重拍，雙向與獨立參考完全一致。Playwright 在最大化時正文已可見，改用較矮視窗才需要捲動。
> 100%、125% 的 Chrome 和 Edge 各 20 站都有比對相符的結果。只有 100% 的 Chrome 有 7 站能證明整頁。200% 只跑受控頁，Chrome 整頁、Edge 圓角遮罩後為部分擷取。
> 125% 的 Chrome 和 Edge 都少了底部一列。Edge 左側與頂端各有三個像素受邊框影響。不可把這些結果升級為整頁。
> 點擊正文文字，將游標移出內容。保留按鈕提示框的錯圖紀錄，驗證新版本會在送出捲動之前拒絕。
> 使用原生自動捲動，保留所有安全檢查。
> 每個已驗證的里程碑可以本機 commit，不要 push。請用繁體中文回報實測、失敗案例、
> 長圖位置、環境限制和下一步，並更新這兩份文件。

## Platform status at handoff

| Platform | Available now | Next work |
|---|---|---|
| macOS | Debug tray action, optional shortcut, automatic down/up capture, segment preview, copy/save/pin | Validate [retained AX motion and desktop references](validation/scroll-capture.md#retained-ax-motion-and-desktop-references) in Safari and Chrome. Run the [public-page matrix](validation/scroll-capture.md#macos-public-page-matrix) on an unlocked desktop and record a verdict per trial. Explain the four historical differences with fresh evidence, measure all edges against 2 pt and repeat the live controls after #540. |
| Windows | Debug tray and optional shortcut, UIA-bound automatic down/up segments, shared controls and preview. Numbered documents and conversation panes at 100%, 125% and 150%. | Preserve the partial labels, track mixed-DPI and negative-origin safety runs and follow the [Windows matrix](validation/scroll-capture.md#next-windows-matrix). |
| Linux X11 beta | Shared image code and an unsupported scroll backend | Later evaluate native target identification and input delivery on X11. Keep unsupported detection explicit. No Wayland claim. |

No platform has release approval. Keep `PlatformCapabilities::supportsScrollCapture`
false. Debug builds on Windows and macOS expose the developer command.
Use the [LongShot Debug guide](longshot-debug.md) on both platforms.
Only Debug links the desktop controller. Other configurations omit its QML,
tray command and hotkey, even if a shortcut was previously saved.
Both backends enable regional recovery and bounded animation handling for
confirmed browser documents. Windows requires a validated Chromium renderer.
A document eligible for full coverage keeps strict pinned-header checks.
Partial browser targets can also track changing headers and footers.
Results with unverified animated areas remain partial.

The historical HTML
prototype and offline viewer still demonstrate manual rectangles. Neither
defines the live product workflow.

## Behavior to preserve

- Start through the tray or an optional unassigned shortcut registered by
  `HotkeyManager`. Respect mutually exclusive capture, canvas and recording work.
- Every selection starts in Auto down. Click the page text once.
  To change direction or scroll manually, select Auto up or Manual first. Shift-click
  forces Auto up. Option-click on macOS or Alt-click on Windows forces
  Manual. Keep the final image in reading order.
  No rectangle drawing, extension, browser debugger,
  CDP or browser setting changes.
- Bind to the clicked window and innermost scrollable pane. Confirm focus,
  geometry, identity and visibility before input. Stop if the binding is
  lost. Never redirect to another pane or interact with an elevated target.
- Keep controls outside the capture. Advance one step at a time. Expose
  accepted height, a thumbnail, early finish and cancellation. A stationary
  frame can stop input but cannot prove the document end.
- Recheck the live endpoint before and after assembly. Label results as
  **segments**. Distinguish early stops, reaching one endpoint and verifying
  the selected scroll range. Only the last requires both exact endpoints,
  a complete viewport, stable height and matching total rows and travel.
  Reject unsafe joins and do not deliver rejected pixels.
  Judge a rejected step once more, then stop. Joins verified before the
  stop still reach the preview, which names the cause and the edge where
  the segment ends. Without a verified join there is no image.
  Copy, save and pin each require an explicit action. Keep Light/Dark support.
- In confirmed browser documents, tolerate small animated areas. An area
  counts only after it was seen changing while the page was at rest, is at
  most 48 pt a side, and at most four are known at a time. While the page
  settles, a small change in a new place must last longer than 600 ms,
  timed for each place by itself. A shorter one is a transition, and the
  frame must come to rest exactly. A small difference first seen at a join
  is watched at rest for up to 600 ms, once per step, and what that showed
  holds for the second check only at the same measured pixel shift.
  Keep the evidence from settling and probing together. A probe must
  see a change on an unexplained pixel, not just in a padded margin.
  Check the reported position before counting changes in the last frame.
  Without an offset, relative offset or fraction, require identical pixels
  before sending more input. Time growth outside a spot independently,
  and merge confirmed areas only after the frame settles.
  A difference outside an area's bounds needs its own evidence, even
  inside the merge gap. Each area has one expected position. It moves
  with the page unless it belongs to a fixed band. Before the first join,
  only a spot above the shift with stationary surrounding rows can stay
  in place. Check for floating controls at the old position in both
  the overlap and newly exposed rows. Inside the overlap, a match
  with the scrolling page explains the background of a blink. In new
  rows, check the pre-input sample at the shifted destination. A blank
  destination alone cannot prove that the control travelled.
  Try the strict join and then an exact repair before inferring loose
  bands. After freezing known spots, allow the split only when the remaining
  small differences fall in new body rows. Where the source is a proposed footer,
  require a bounded stationary patch with moving neighbours on each visible
  side. A local mismatch cannot justify cropping an entire side column.
  Freeze only the overlap. Newly exposed rows keep the captured pixels,
  so an icon crossing the seam may show two animation phases. A repair that would
  exceed the limits fails the step. The notice counts the areas. They are
  unverified. Native lists still require exact comparisons. See the [design](../superpowers/specs/2026-12-29-scroll-capture-animated-spots-design.md).

## Manual scrolling in Debug

[Manual capture](longshot-debug.md#manual-scrolling) uses the same selection,
attachment, visibility checks and segment preview as automatic capture.
Windows leaves the pointer over the target. On macOS the browser backend
can move an idle pointer to a verified edge and relinquishes control when
the user moves it. The timer requests a sample every 80 ms at rest and
32 ms during motion, with at most one join in flight. The worker samples the thumbnail directly from accepted rows.
An unmatched viewport freezes the preview and disables Finish until the user
returns to overlapping content. Discard missed live observations so an
arbitrarily long overshoot can be retraced. Offline evaluation still tracks
all missed frames. See [manual controller validation](validation/scroll-capture.md#manual-controller-validation).

### Matcher history

The [offline replay](validation/scroll-capture.md#manual-scroll-replay)
tests downward scrolling with backtracking independently of the automatic
Debug workflow. The [matcher comparison](validation/scroll-capture.md#manual-matcher-comparison)
and [automated browser follow-up](validation/scroll-capture.md#automated-browser-follow-up)
cover Chrome rounding noise and a late Edge repaint. The [fixed sidebar
replay](validation/scroll-capture.md#fixed-sidebar-replay) recovered all six
outline runs with one static edge panel. [Fixed header and footer replay](validation/scroll-capture.md#fixed-header-and-footer-replay)
also covers panels between full-width bars. [Blank and repeated content replay](validation/scroll-capture.md#blank-and-repeated-content-replay)
uses an optional synchronized absolute scroll position. Without that signal
the six PDF tails still stop at a verified prefix. [Dynamic content replay](validation/scroll-capture.md#dynamic-content-replay)
also needs synchronized offsets. It freezes local motion during a scroll
and can refresh a fully visible patch at rest. Treat flagged regions as
heuristic and request more overlap after reflow. Validate native offset
availability and synchronization before relying on this path in live capture.
Keep physical input and Windows validation separate.

## Regional browser recovery

The [desktop controller](../../src/scrollcapture/debug/WindowScrollCapture.cpp)
limits the first input on regional targets to one eighth of the moving
body. An exact join is a checkpoint. If the next input triggers reflow,
only verified rows may reach the preview. A rejected frame is rechecked at the same position.
Regional recovery requires matching AX or UIA motion and an unchanged
target and scroll range. Native lists do not opt in.

- A few low-amplitude differences at unchanged raster edges may reuse the
  earlier pixels only after a stable recheck, regional agreement and another
  exact join. New rows cannot be repaired. Results remain partial.
- A failed join can supply an intermediate observation for a bounded
  forward step. The [regional verifier](../../include/scrollcapture/RegionalSeam.h)
  uses independent row votes, checks both substeps and compares the full
  intermediate observation outside confirmed stationary pixels. A control
  may be removed only where the scrolling document is visible in another
  frame. A covered edge stays trimmed until two new views reveal the
  same pixels. Keep earlier visible samples under the next obstruction
  until both new views also agree with them. Skip extra input when
  multiple obstructions make recovery impossible. A previous
  mask can excuse a new difference only if that control pixel remains fixed.
  A changing shadow may require another observation within the same travel
  budget. For both the first join and every recovery, stop at the first
  row outside the witness or under a control in that witness. The rows
  withheld from output can exceed the scroll needed to expose the control.
  Only restore them after two clean views agree.
  Reserve room for both views before scrolling, including the
  remaining UIA and article ranges. Targets with masked corners stay on
  the corner-aware exact path. Each advance consumes the session's step
  and pixel budgets.
- Only before the first commit, a relative-position browser may identify
  a sidebar that stays fixed across all three views. The exact two-frame
  path may remove less than 24 logical pixels per side, keeping more than
  half the viewport width. Every excluded pixel must stay fixed through
  any retry, with no motion conflict. Check motion on the full-width
  grid for the whole move and both substeps before narrowing the view.
  Keep the clicked column and label the
  output partial. Absolute UIA crops remain bound to their
  original selection. A column or regional output cannot certify a full page.
- The controller verifies the raw screen again before each input. Finish,
  loss of focus, cancellation, an endpoint or insufficient budget prevents
  further sampling. The original platform entry and release gates still apply.

To replay settled viewport PNGs through the controller, run the Qt test
`App_MainApplicationTrayMenu scrollCaptureRegionalFrames` in a native
desktop session. Set `SNAPTRAY_REGIONAL_SEQUENCE` to a text file with one
physical offset and absolute PNG path per line separated by a space, starting
at zero. Keep every input at the original viewport size. The replay applies
the selected column to each new frame. Use `SNAPTRAY_REGIONAL_SCALE` for
the integer display scale and
`SNAPTRAY_REGIONAL_REFERENCE` for the full-width expected prefix. The test
checks the requested maximum movement for every step and compares the
preview with the reference. This replay does not exercise native injection.

In live runs, `SCROLL_TEST_INPUT` records the input number, physical row
limit, native method, wheel amount and target percentage. `SCROLL_TEST_MOVE`
records measured displacement and `SCROLL_TEST_SETTLE` records stable and
confirmed times in milliseconds for each settled input, including a
witness. A join may use multiple inputs. `SCROLL_TEST_GEOMETRY` reports cumulative travel and leading and
trailing trims in capture order, all in pixels. `SCROLL_TEST_ROWS` records
the output height. Use the [shared parser](../../tests/ScrollCapture/scroll_evidence.py)
for trimmed captures. Independent desktop strips must cover the whole
export after exclusion of the fixed edges. `SCROLL_TEST_OVERLAY` records
a viewport rectangle (x, y, width, height) in capture order. Each pixel
under that rectangle needs an independent observation at another offset.
Only legacy, untrimmed logs can infer one input per join.

For the opt-in 64 Mi-pixel cancellation and restart check, set
`SNAPTRAY_SCROLL_TEST_REGIONAL_MEMORY=2` and run
`App_MainApplicationTrayMenu scrollCaptureRepeatedMemory`. This exercises
the transition from an exact stream to a regional join, cancellation
during assembly and release after closing the preview.

## Code map

All paths below are relative to the repository root.

| Responsibility | Implementation |
|---|---|
| Interface and target identity | [WindowScrollBackend.h](../../src/scrollcapture/debug/WindowScrollBackend.h) |
| Platform example | [WindowScrollBackend_mac.mm](../../src/scrollcapture/debug/WindowScrollBackend_mac.mm) |
| Shared lifecycle and delivery | [WindowScrollCapture.cpp](../../src/scrollcapture/debug/WindowScrollCapture.cpp) and [ScrollCaptureSession](../../include/scrollcapture/ScrollCaptureSession.h) |
| Windows primitives | [ScrollCapturePlatform_win.cpp](../../src/scrollcapture/ScrollCapturePlatform_win.cpp), [ScrollAreaLocator](../../include/scrollcapture/ScrollAreaLocator.h), [ScrollInjector](../../include/scrollcapture/ScrollInjector.h) |
| Motion and assembly | [RowHashShiftEstimator](../../src/scrollcapture/RowHashShiftEstimator.cpp), [ScrollContentAssembler](../../src/scrollcapture/ScrollContentAssembler.cpp) |
| Animated areas | [AnimatedSpots](../../src/scrollcapture/AnimatedSpots.cpp) |
| Shared UI | [Select.qml](../../src/scrollcapture/debug/Select.qml), [Controls.qml](../../src/scrollcapture/debug/Controls.qml), [Preview.qml](../../src/scrollcapture/debug/Preview.qml) |
| Entry and build gates | [HotkeyTypes.h](../../include/hotkey/HotkeyTypes.h), [MainApplication.cpp](../../src/MainApplication.cpp), [HotkeyManager.cpp](../../src/hotkey/HotkeyManager.cpp), [root CMake](../../CMakeLists.txt), [backend CMake](../../src/scrollcapture/debug/CMakeLists.txt), [test CMake](../../tests/CMakeLists.txt) |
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

### 2. Review the Windows backend

[WindowScrollBackend_win.cpp](../../src/scrollcapture/debug/WindowScrollBackend_win.cpp)
retains the original innermost UIA element on the GUI thread. Each input
uses `PatternSetPercent` on that element, with the step sizes described
below. It neither moves the pointer nor falls
back to the wheel. See [WinScrollTarget.h](../../src/scrollcapture/WinScrollTarget.h)
for the shared integrity and hit checks. Preserve the distinction between
cold discovery, invalid attachment and lost identity. Release the area
before the locator uninitializes COM.

Use raw UIA view for hit testing and the descendant veto. Edge can expose
a scrollable Group with IsControlElement=false. Ordinary control queries
missed it even after repeated lookups. Never send a trial scroll to learn
which pane moves. Test both sides of the pane boundary.

Windows checks for stationary headers and footers on the first pair with
position data. Full viewports require repeating bars. Partial documents
with a validated renderer can use the shared changing-band checks. The moving
body must still pass the unique shift, overlap, UIA and endpoint checks.
The one-eighth first-step cap applies to regional targets. An embedded
Windows Group without regional capture can take up to one quarter of the body.
Later ordinary Windows steps use up to 37.5% of the moving body. The verifiers
measure steps 2–11. On the 150% long inner pane the sequence is
156 px, 58 × 234 px and 42 px.
Reassemble once in reading order. A changing header or unidentified
fixed sidebar can still cause refusal. Do not mask mismatching pixels.
See [regional browser recovery](#regional-browser-recovery) and the animated-area
evidence rules above for the bounded browser exceptions.

For a maximized Chrome document with a verified renderer, the fallback
after the original flanking-pane check uses cached UIA landmarks at
attachment. Keep the original article or main and any right-hand
contents boundary. Never reacquire them during scrolling. Use the
[reading-column comparison](validation/scroll-capture.md#chrome-reading-columns-at-150)
with independently measured edges. A checked column is a partial result.

All four controlled inner crops now match. The four stationary header
up/down pairs produced identical PNGs within each browser and scale.
The new [Chrome 100% comparison](validation/scroll-capture.md#windows-controls-at-100)
matched both desktop endpoints. On MDN,
test the left pane at the top and after Page Down separately. At the
top it can extend outside the browser. After Page Down, move the
pointer to the HUD when prompted. The application retains the original
hit and checks the filter header and list geometry. For the article,
click inside the right margin of the main text column. A click above
an embedded editor can lose the original hit when the editor scrolls
under it. Never redirect to the editor. The
[physical pane proof](validation/scroll-capture.md#windows-physical-pane-proof)
now covers four edges, the complete 60-row reference and strict p95 on
the two controlled browser panes at both scales. Use the updated logical
crops there. All eight MDN article/list segment reruns matched independent
wheel references at both scales. Run the two Python verifiers separately
with Pillow. Keep the initial failures, early finish and full-pane
results separate. Neither verifier authorizes a whole-site claim.

The viewport height for UIA math comes from the physical rectangle before
outward rounding. Keep Qt coordinates relative to the hit screen's origin.
Test fractional scaling. Negative origins need a safety run only. Retain the half-pixel check
and the UIA NoScroll refusal. Investigate discrepancies with raw frames.
The fixed pre-capture insets need further evaluation on edge-aligned text.

#### Windows browser milestones

Decide Windows browser delivery independently of macOS. M3 has full
inner-pane proof at both scales in both browsers (`7ec0c1e3`). M4 has
eight verified MDN segments (`5ac6b25e`) and eight post-input refusals.
Keep both milestones open for general use. The
[maximized browser checks](validation/scroll-capture.md#windows-maximized-browser-edges)
explain why full documents still need work. At 150% maximized Chrome
can hide the last physical row. Preserve the preview warning and segment
label. Never invent pixels or include the taskbar. Restored Chrome at
150% can hide one or two rows. Check the renderer against the native
client area on every step. The controller
reserves corner bands before input, masks the uncertain left corner pixels
and preserves full-width interior rows. Use `?mode=inner&long` and the
inner verifier's `--long` option for ten equal steps. Validate dynamic
layouts beyond MDN and retain the original hit throughout capture.

Phase one work for Windows, in order.

1. The [150% rerun](validation/scroll-capture.md#windows-live-rerun-after-540)
   exercised the half-pixel position and endpoint checks and the shorter
   first step. The numbered document and conversation repeats now
   cover native 100% and 125%. Check that the numbered
   rows have painted before saving the first desktop reference.
2. Measure whole pages against independent whole-page references within
   2 pt. This covers the restored-window corner bands, the rounded Edge
   content frame and the hidden last row at 150% maximized. Retake the
   Chrome 100% sticky-header end reference when changing the capture path.
   On rounded Edge documents
   at 150%, the [wheel comparison](validation/scroll-capture.md#edge-rounded-documents-at-150)
   confirmed a blended top row and left column. Reserve both before input
   and keep the bottom row. The three previous refusals now yield checked
   segments. The [Chrome reference](validation/scroll-capture.md#chrome-document-edges-at-150)
   uses an extra `&reference` End sample to expose the entire last row
   and left corner. Keep the partial label and exact overlap check.
   Confirm the boundary decision separately from full coverage. Follow the
   separate 100% and 125% calibration above. At 125% three physical
   pixels exceed the 2 DIP target.
3. Both browsers have [20-site segment evidence at 150%](validation/scroll-capture.md#windows-public-pages-at-150).
   Keep the first-step header check, the native offset check on Mozilla
   and the retained article geometry checks before input and at each
   acceptance, including when document height stays constant. Use
   `?mode=landmark` and `?mode=landmark-drift` on the
   [numbered fixture](../../tests/ScrollCapture/fixtures/windows-article.html)
   to compare a stable article against an independent four-CSS-pixel
   shift. At 125% the initial crop of a retained article can move
   inward by up to four rows to land on its final row. Check this with
   `--exact-bottom` and an independently measured `--body-bottom`.
   This requires the document start, a clear rectangular column and
   enough travel. Edge still loses three top pixels in the maximized
   fixture. Preserve failed comparisons alongside matching repeats. Use
   `SNAPTRAY_SCROLL_TEST_STOP=public` for automatic runs with raw evidence
   and `classify` for the older prefix and refusal experiment. Repeat at
   new scales using freshly measured bounds and desktop references.
4. Test dynamic and responsive layouts, a sidebar at the top of the page
   and a controlled conversation page.
5. Confirm cold attachment and nested pane identity in the Debug app.
6. The [200% safety run](validation/scroll-capture.md#windows-interruption-and-200-checks)
   matched the numbered fixture in both browsers. Repeat on mixed-DPI
   displays and on a negative-origin display. Record whether the result is correct,
   partial or refused. An incorrect image blocks phase one. Support on
   those displays does not.
7. Check the 512-step limit for confirmed browser documents and the
   128-step limit for other targets. Both retain the 64 Mi-pixel cap.
   Rechecking a rejected frame after the same input consumes no extra
   step. The controller divides the remaining pixel budget into whole
   physical rows before requesting input. Confirm that a shortened
   request stays on the platform's scroll grid. A document endpoint
   with full evidence takes precedence over a budget stop.
   Use `?mode=inner&limit` for the step limit and `?mode=inner&pixels`
   for the pixel limit. Follow the [125% Windows procedure](validation/scroll-capture.md#windows-article-bottom-and-pixel-budget-at-125)
   and compare all accepted frames with upward wheel references.
   NumPy exceeded both budgets for one capture. Restart at the same
   position to save a second segment. A different delivery policy is
   still an owner decision in [issue #265](https://github.com/victorfu/snap-tray/issues/265).

### 3. Exercise the Debug application

Launch `build\bin\SnapTray-Debug.exe` normally. Right-click the tray icon,
choose **Scrolling Capture (Debug)** and scroll the article manually. Repeat
with **Auto down** for the automatic checks. Try Shift-click
from the bottom. Leave space for the HUD outside the viewport. Select an
address bar to exercise refusal, then retry on the article. The optional
shortcut starts unassigned. Check the shared entry policy, hotkey metadata and
category counts when changing the build. Keep AppKit and ARC on Apple.

At the minimum preview size, check that all four delivery controls fit
with long translations. With Save focused, use Page Down and Page Up to
move by 90% of the viewport without activating Save. Press Enter once
and try closing the window during the write. A failed save must leave
the original preview available for another attempt, with any existing
clipping warning still visible.

The live test uses a disposable window covering logical (180,240,850,400),
on the primary display by default. Set `SNAPTRAY_SCROLL_TEST_SCREEN` to
the zero-based Qt screen index for a different display. Set
`SNAPTRAY_SCROLL_TEST_FULL=1` to require the full scroll range. Use the [Windows commands](validation/scroll-capture.md#windows)
and keep native clipboard opt-in unset on a shared desktop.
Use `SNAPTRAY_SCROLL_TEST_STOP=cover` or `focus` to test loss of the
binding after a verified join. Confirm that the foreground actually
changes for the focus control. The test requires a preview of the
verified rows with a stop notice. `reject` requires no image and a clean
retry when the capture stops before any join. All three controls passed
on Chrome and Edge at 150% after #540. Repeat on macOS.

### 4. Verify before handing off

```bat
scripts\run-tests.bat --affected --dry-run
scripts\run-tests.bat ScrollCapture App Hotkey Platform RegionSelector
```

Follow the [local verification guide](build-from-source.md#local-verification)
for additional modules and build checks. When running CTest directly from
the Debug build, first set `QT_PATH` to the matching Qt tree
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

## Outside phase one

The [acceptance record](validation/scroll-capture.md#outside-phase-one)
holds the list. Do not spend a session on it before the phase one
decision. [Issue #542](https://github.com/victorfu/snap-tray/issues/542)
tracks the phase two candidates, which are Notepad, PDF, File Explorer,
Display Settings and Finder. VS Code, terminals, Qt apps and similar
targets are declared unsupported and need one negative control each.
Linux is unsupported. Record a result when a browser run happens to
cover one of these.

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
