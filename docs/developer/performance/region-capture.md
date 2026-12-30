# Region capture performance checks

Use **Release** for comparisons. Set `SNAPTRAY_CAPTURE_PERF=1` before starting
SnapTray to enable Qt info-level diagnostics on Windows, macOS or X11.
On Windows also set `SNAPTRAY_TOOLBAR_TIMING=1` for the separate
[toolbar clock](#windows-capture-toolbar-timing).
Save Qt diagnostic output for one process per file, separating cold and warm
runs. From the repository root run the following commands.

```powershell
node scripts/capture-perf.mjs --self-test
Get-Content .\capture.log | node scripts/capture-perf.mjs
```

The output gives counts, nearest-rank p50 and p95, and maxima in milliseconds.
Missing stages have no row. A toolbar ID and stage pair counts once. Scopes can
nest, so do not sum them.

For direct region, Quick Pin and Quick OCR captures, `Capture.*` milestones
share a monotonic clock and a process-local `capture` number starting at 1.
Time zero (`elapsedMs=0`) is when CaptureManager accepts the request after
hotkey routing. Timings include
logging overhead. The parser joins only matching IDs and uses the first
occurrence of each stage. Cancelled runs with incomplete data do not
contribute to `Capture.showAndPaint`.

| Stage | Measurement |
| --- | --- |
| Capture.detectorReturned | Initial detector call returned, including any synchronous enumeration |
| Capture.windowsPrepared | Windows: hidden selector windows created while the desktop copy runs on a worker |
| Capture.snapshotReturned | Snapshot call returned, before closing transient windows |
| Capture.revealed | Selector entered the revealed state |
| Capture.showReturned | Show, activation and cursor setup returned |
| Capture.hostPaintStarted | First revealed selector paint entry |
| Capture.backgroundPainted | First background draw issued on the host or detached surface |
| Capture.showAndPaint | Latest of revealed, show returned and background drawn, a software proxy only |
| Capture.selectionPressAccepted | First new left press that starts selection or arms a pending window click |
| Capture.pressBeforeShowAndPaint | Accepted press timestamp if it precedes the combined draw milestone |
| Capture.pressAfterShowAndPaint | Accepted press timestamp if it meets or follows the combined draw milestone |
| CaptureManager.refreshWindowDetectorForCapture | Synchronous top-level enumeration on Windows, macOS and Linux |
| CaptureManager.captureScreenSnapshot | Snapshot acquisition |
| RegionSelector.initializeToFirstPaint | Selector initialization to entry into the first revealed host paint event |
| RegionSelector.mouseMoveEvent | Event handler including synchronous callbacks |
| MagnifierPanel.rebuildSample | Zoomed sample rebuild on cache miss |
| RegionSelector.elementRoundTrip | Windows accessibility dispatch to GUI callback, including discarded hits, excluding the 25 ms dwell |
| Toolbar.firstFrameSwapped | Mouse release to first toolbar frame swap |

On Windows with the default graphics backend, the first toolbar is prepared
shortly after startup. `OverlayViewPool` keeps at most two hidden windows,
one per display scale. A reused window has no `sceneGraphInitialized` row.
Report the first use of a second scale separately from subsequent alternations.
Keep the first capture of each process in the cold results. Check the actual
order of `Capture.backgroundPainted`, `Capture.hostPaintStarted` and
`Capture.showReturned`. Showing the window can return before either paint,
and clicks may pass through until the selector has painted.

On Windows the selector handles input while the frozen frame and selection
chrome share a separate top-level window. The chrome is a non-native child
of `StaticCaptureBackgroundWindow`. Keep native setup and capture exclusion
on the parent. Calling `winId()` on the child creates another native surface.
During a partial update Qt repaints the frozen pixels under the child before
the child blends the dimming outside the selection.

Use the same synthetic content, pointer path and control count for each version.
Repeat at least 30 warm captures per configuration. Measure actual input to visible
pixels separately in Release with an external frame trace. A paint callback does
not guarantee presentation.

1. Compare 1080p, 4K, 125% and 150%. Cross a mixed-DPI display boundary.
2. In Automatic, move between windows and menus. Select both immediately and
   after child enumeration. A pending refresh must not change a drag. On Linux
   `refreshWindowListAsync` enumerates synchronously on the calling thread, so
   there is no pending refresh to test.
3. Before selection press F6 on Windows. Pause on a nested control and move
   one pixel past its edge. Switch modes mid-query. Check that Window ignores
   controls, Manual clears the outline, and Automatic restores Smart Focus.
4. Move the magnifier across screen edges, then press C before repaint. Check
   the copied source pixel and compare partial and full hover redraws.
5. Cancel and immediately recapture. Check a window without accessible
   controls and verify that cached outlines remain usable.

## Measuring readiness on Windows

For [#532](https://github.com/victorfu/snap-tray/issues/532), use a static
test pattern and a fixed start point in Manual mode. Keep input and display
observations on the same external clock. Measure from the shortcut key-down.

1. Record the first frame showing the correct frozen background. Move the
   pointer along a known path and record the first matching hover update
   separately. Neither observation establishes that a drag works.
2. Send one press at a known delay, drag between two marked points and
   release. Verify both selection endpoints. Use a new capture for each
   delay. Record missed presses and wrong selections even if a later retry
   succeeds. A successful delay bounds readiness from above.
3. Report the later of background visibility and the successful press for
   that attempt. Report the delay schedule and miss counts alongside the
   distribution. Separate cold starts and group warm samples by delay,
   screen, DPI and build. For the toolbar, time from mouse release to a
   verified tool action, with hover and first frame as separate observations.

The two press groups use elapsed time since CaptureManager accepted the
request. They include the wait for input. A press without all three draw
milestones contributes only to the accepted-press row. A pending click
can still be cancelled. Never compare these rows directly to the external
hotkey-to-interaction target.

The in-tree Windows path records Qt draw calls in `RegionSelector` or
`StaticCaptureBackgroundWindow`, then the return from showing the selector
in `CaptureManager`. The parser combines those timestamps. It has no DWM
presentation or panel sensor timestamp. Keep external DWM submission data
separate from these clocks. To include scanout and pixel response, observe
the marked region on the physical display with a synchronized camera or
sensor. Offscreen tests establish ordering and behavior only.

### Alternating screens

With the same performance flag, look for `RegionHotkey.received` at entry
to the app action handler. A missing entry leaves shortcut delivery
unconfirmed. A new capture should produce a new capture ID. An active
capture instead routes to `RegionHotkey.busy` (no visible selector, e.g.
pending export or countdown), `noScreen`, `sameScreen` or `switchRequested`.
The latter records a request only. Check the resulting screen separately.
Script editing and capture guards can also block entry before an ID exists.

The Windows tests `App_RegionHotkeyAcrossScreens` and
`PinWindow_HoverBarAcrossScreens` use two virtual screens at 125% and
150%. The first dispatches app actions using synthetic snapshots. The
second checks logical bottom inset and centering after moving between
screens. The bar uses the QML content size on each placement. Recheck
native shortcut delivery, real drag events, clipboard output and window
geometry on hardware before closing [#534](https://github.com/victorfu/snap-tray/issues/534).

## Windows capture toolbar timing

Set `SNAPTRAY_TOOLBAR_TIMING=1` before launching SnapTray to trace single-region
selection toolbar latency. This opt-in trace uses `qInfo`, so it works in both
Debug and Release builds. Exit the existing instance first so the new process
receives the environment variable. For a Debug build, run from PowerShell:

```powershell
$env:SNAPTRAY_TOOLBAR_TIMING = '1'
$env:QT_FORCE_STDERR_LOGGING = '1'
& .\build\bin\SnapTray-Debug.exe 2> toolbar-timing.log
```

For Release, use the same environment variables and run:

```powershell
Start-Process .\release\bin\SnapTray.exe -Wait -RedirectStandardError toolbar-timing.log
```

Unset the timing variable after collecting traces. Record the build configuration,
GPU and driver version alongside the log, and compare the first capture after
launch with several subsequent captures.

`ToolbarTiming` records have a selection ID and monotonic `elapsedMs` measured
from the canvas mouse-release handler. Subtract timestamps with the same ID:

| Milestones | What the interval measures |
|---|---|
| `mouseRelease` → `selectionComplete.handoffPending` | Selection completion processing |
| `selectionComplete.handoffPending` → `createView.begin` | Toolbar preparation starts immediately, without waiting for the selection-border paint |
| `createView.begin` → `createView.end` | QQuickView creation, including shared QML engine initialization if needed |
| `setSource.begin` → `setSource.end` | Loading and instantiating the toolbar QML |
| `syncTransientParent.begin` → `syncTransientParent.end` | Native parent/style setup; `nativeSurface.created` marks surface creation |
| `nativeShow.begin` → `nativeShow.end` | Native show call |
| `nativeShow.end` → `show.end` | Window policy, shadow, raise and cursor setup |
| `nativeShow.begin` → `firstBeforeRendering` → `firstAfterRendering` → `firstFrameSwapped` | First render and frame submission milestones |

Render callbacks timestamp directly on the emitting thread; log lines may
interleave with GUI-thread events. `firstFrameSwapped` is a Qt frame-submission
milestone, **not proof that the desktop compositor has presented the pixels**.
Likewise, `chromePaint.callback` is a paint-event callback, not presentation.
Backend-dependent signals may be absent, and scene-graph initialization is absent
when already initialized. The trace logs the Qt graphics API enum when initialized
(Software = 1, Direct3D11 = 4, Direct3D12 = 8).
Attempts cancelled before showing the toolbar can have incomplete traces.
Logging itself adds some overhead; use this to locate large delays rather than
as a precise benchmark. It does not enable prewarming or change display ordering.
The toolbar is positioned and shown synchronously on selection completion.
The detached chrome handoff still gates the control panel, but no longer gates
the toolbar. Its later `chromePaint.callback` and `handoff.queuedCallback` stages
normally fall after the toolbar's GUI-thread timing session has ended and are absent.

### Profiling inside the toolbar QML load

For a backend A/B comparison, the `RegionSelector_StyleSync` test executable
accepts `SNAPTRAY_TEST_TOOLBAR_BACKEND=software` or `default`. Run the
`testSelectionCompletionShowsToolbarBeforeChromePaint` test in a fresh process
for each sample with `SNAPTRAY_TOOLBAR_TIMING=1`, alternate backend order, and
check the logged `graphicsApi` rather than assuming the selected policy's result.
Unset the override afterward. This override applies only to the test executable;
it does not change the application's platform policy. `QSG_INFO=1` can additionally
identify the graphics adapter in a separate diagnostic run.

The `RegionSelector_StyleSync` test supports opt-in QML profiling without enabling
debugging in the application. Build that target, then run the single handoff test
in a fresh process to capture the first toolbar load:

```powershell
$env:PATH = "C:\Qt\6.12.0\msvc2022_64\bin;$env:PATH"
$env:SNAPTRAY_TOOLBAR_TIMING = '1'
$env:SNAPTRAY_PROFILE_TOOLBAR = '1'
Start-Process C:\Qt\6.12.0\msvc2022_64\bin\qmlprofiler.exe -Wait -WindowStyle Hidden -ArgumentList '--include compiling,creating,binding -o build/toolbar-focused.qmltrace build/bin/RegionSelector_StyleSync.exe testSelectionCompletionShowsToolbarBeforeChromePaint -o build/toolbar-focused-test.txt,txt'
Remove-Item Env:SNAPTRAY_PROFILE_TOOLBAR
Remove-Item Env:SNAPTRAY_TOOLBAR_TIMING
```

Open the `.qmltrace` in Qt Creator's QML Profiler. The test enables only profiling
services and explicitly ends recording before process exit because the shared
overlay engine normally survives until process termination. Profiling mode adds
a two-second flush wait; ordinary tests do not enable debugging or wait.
Use the limited feature set above to reduce measurement overhead. Nested event
durations overlap and must not be summed. The profiler's `Compiling` category is
a QML loading/compilation interval, not proof that all that time is spent compiling
source. Compare findings against unprofiled timing runs before drawing conclusions.

## Reproducing the Release checks for #500

Build `App_DelayedCapture`, `RegionSelector_MagnifierPanel`,
`RegionSelector_StyleSync`, `RegionSelector_RegionPainterChrome` and
`Detection_WindowDetectorQueryMode` in Release. Use the matching Qt bin directory on
PATH. The startup fixture substitutes a solid pixmap for the real desktop grab
and leaves the native detector enabled. Offscreen Qt has no native window
handles, so capture exclusion warnings are expected. Use a fresh process per
screen size and keep the first sample separate.

```powershell
$env:PATH = "$env:QT_PATH\bin;$env:PATH"
$env:QT_QPA_FONTDIR = "$env:WINDIR/Fonts"
$env:SNAPTRAY_PROFILE_MAGNIFIER = '1'
release/bin/RegionSelector_MagnifierPanel.exe -platform offscreen profileMovingSample -o release/magnifier.txt,txt | Out-Null
Get-Content release/magnifier.txt
$env:SNAPTRAY_CAPTURE_PERF = '1'
$env:SNAPTRAY_PROFILE_REGION_STARTUP = '1'
$cases = @('profileRegionStartup') * 31
foreach ($width in 1920,3840) {
    $file = "release/screen-$width.json"
    $screen = @{name='synthetic'; x=0; y=0; width=$width; height=($width*9/16); logicalDpi=96; logicalBaseDpi=96; dpr=1}
    @{screens=@($screen)} | ConvertTo-Json | Set-Content $file -Encoding ascii
    $log = "release/start-$width.txt"
    release/bin/App_DelayedCapture.exe -platform "offscreen:configfile=$file" @cases -maxwarnings 10000 -o "$log,txt" | Out-Null
    if ($LASTEXITCODE) { throw "Check $log" }
    # The fixture times the entire call separately without a capture ID.
    $calls = Get-Content $log | Select-String 'CapturePerf Synthetic\.startReturned ' | ForEach-Object { $_.Line }
    $calls[0]
    $calls | Select-Object -Skip 1 | node scripts/capture-perf.mjs
    Get-Content $log | Select-String 'CapturePerf Capture\..*capture=1$'
    Get-Content $log | Where-Object { $_ -match ' capture=\d+$' -and $_ -notmatch ' capture=1$' } | node scripts/capture-perf.mjs
}
Remove-Item Env:SNAPTRAY_CAPTURE_PERF, Env:SNAPTRAY_PROFILE_REGION_STARTUP, Env:SNAPTRAY_PROFILE_MAGNIFIER
```

### Drag results

Windows 11, Intel family 6 model 165, Qt 6.12.0, MSVC x64 Release.
The offscreen test uses the same synthetic background and diagonal path
in both builds. The baseline links the `b788017e` selector, chrome, painter
and magnifier with the new test harness. Run baseline, candidate, candidate,
baseline. Each process schedules 120 moves with a 16 ms precise timer.
Regression tests ran concurrently.

Numbers below are **before / after**, in milliseconds. Latency starts at
widget move dispatch and ends at the first detached chrome `framePainted`
signal before the next tick. A missed tick means there was no matching paint
within that window. Exclude missed ticks from latency percentiles. Intervals
measure successive matched paints within each run. Offscreen Qt has no
physical refresh rate. The counts measure software paints, not display drops.

| Primary display | Missed of 240 | Move p50 | Move p95 | Move max | Paint interval p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p 100% | 0 / 0 | 5.44 / 1.64 | 9.82 / 2.72 | 14.55 / 8.40 | 19.34 / 16.81 |
| 4K 100% | 7 / 0 | 17.22 / 2.19 | 26.46 / 3.95 | 34.92 / 6.84 | 27.07 / 17.07 |
| 1080p 125%, secondary 4K 150% | 0 / 0 | 5.57 / 1.73 | 10.12 / 2.51 | 17.07 / 3.83 | 18.96 / 16.97 |
| 4K 150%, secondary 1080p 125% | 4 / 0 | 17.20 / 2.48 | 28.58 / 4.68 | 43.56 / 8.08 | 28.88 / 17.99 |

The detached window used to clear the whole display during selection.
The detached window now runs the same planner as the host with its own
geometry. It repaints only the changed dimming, handles, borders and
dimension labels. Keep conservative clears for other
scene changes, large corner radii and annotation work. A separate trial
changing just the dimming blend mode left 4K p95 above 23 ms and was dropped.
Both mixed-DPI paths stay on the primary display. Crossing a physical
boundary and verifying sustained 60 Hz presentation still require a desktop trace.

For a Windows ghosting check, run `RegionSelector_RegionPainterChrome.exe
-platform windows testCoalescedDragLeavesNoStalePixels` in fresh processes
with `QT_SCALE_FACTOR` set to 1, 1.25, 1.5 and 2. The test queues bursts
of eight updates for both free and ratio-locked selections on the standalone
transparent layer and on the shared frozen frame. It compares
the backing store at each stop against a forced full repaint, including
shrinking, reversing direction, reaching an edge and clearing the selection.
It also requires a partial paint during each drag burst so a full repaint
cannot silently mask a regression.

On Windows, run `ctest --test-dir release -C Release -R '^RegionSelector_VirtualScreenSwitch$'`
to use `tests/RegionSelector/two-screens.json`. For a custom configuration,
supply two screens named `panelA` and `panelB`, with the secondary x origin
equal to the primary pixel width.
Use logical DPI 120 and 144 respectively for 125% and 150%, with base DPI 96.
The separate `testVirtualScreenSwitchDuringDetection` case passed in both
orders. It switches screens three times with enumeration in flight and
checks the selected screen, scale and removal of the old highlight.

```powershell
$env:SNAPTRAY_PROFILE_REGION_DRAG = '1'
release/bin/RegionSelector_StyleSync.exe -platform offscreen:configfile=release/screen-3840.json profileRegionDrag -maxwarnings 10000 -o release/drag.txt,txt | Out-Null
Get-Content release/drag.txt | Select-String 'Drag moves without'
Get-Content release/drag.txt | node scripts/capture-perf.mjs
Remove-Item Env:SNAPTRAY_PROFILE_REGION_DRAG
```

### Cached window hits

Run `Detection_WindowDetectorQueryMode.exe -platform offscreen testWindowsRapidCachedCrossings`
in Release. A synthetic cache contains four adjacent windows with 50 child
rows each. The path changes windows every query, visiting each row 25 times.
All 5,000 top-level and 5,000 child results matched the expected bounds.

| Mode | p50 (µs) | p95 (µs) | Max (µs) |
| --- | ---: | ---: | ---: |
| Top level | 0.2 | 0.4 | 16.2 |
| Child controls | 0.6 | 0.9 | 14.0 |

These samples include uncontended cache locking. They exclude enumeration,
accessibility probes and painting. Keep cached hits immediate and the
existing 25 ms dwell for native probes. The selector now schedules only
once per move, including one-pixel moves below the normal lookup threshold.

### Startup and toolbar results

Windows 11, MSVC x64, Qt 6.12.0 Release, offscreen. Each row uses one
first call and 30 warm calls in one process. All values are milliseconds.
Startup compares the instrumented selector before and after removing two
redundant top-level lookups. The toolbar comparison uses `b788017e` and
the final selector with only toolbar timing enabled.

| Stage | First before / after | Warm p50 before / after | Warm p95 before / after | Warm max before / after |
| --- | ---: | ---: | ---: | ---: |
| 1080p show and paint | 186.58 / 385.71 | 19.98 / 12.54 | 26.34 / 20.70 | 26.70 / 43.23 |
| 4K show and paint | 262.00 / 195.32 | 42.84 / 32.30 | 58.92 / 50.13 | 62.14 / 51.23 |
| Toolbar first swap | 52.24 / 62.99 | 13.18 / 13.76 | 14.43 / 17.71 | 14.43 / 18.12 |

The initial hit count fell from three to one before reveal. Keep the
synchronous top-level snapshot on Windows and macOS to preserve transient
menus. Child enumeration stays asynchronous. A concurrent build affected
these runs, including the 1080p cold outlier. The individual lookup p95
was below 0.07 ms, so the larger timing differences cannot reliably be
attributed to this change. The warm toolbar figure stayed below 50 ms,
while the first call exceeded it in both runs. Keep recognition off that
path. Desktop grab cost, hotkey delivery and physical presentation are
outside these measurements.

### Magnifier results

Windows 11, MSVC x64, Qt 6.12.0 Release, offscreen. The baseline was
`b788017e` with the same fixture. Each row times one first sample after
cache invalidation and 5,000 moves on the same two-color image. In the
updated build, invalidation retains the output pixmap. Only the first row
includes its initial allocation, so the “First” values across rows measure
different startup costs. The path
advances by 37 × 17 logical pixels, wrapping at each edge. The fixture
checks each sampled color outside the timer. Values are **microseconds**.

| Source | Scale | First before / after | p50 before / after | p95 before / after | Max before / after |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1080p | 100% | 91.8 / 67.2 | 22.7 / 12.1 | 54.3 / 12.6 | 253.9 / 89.4 |
| 1080p | 125% | 21.4 / 18.7 | 15.9 / 11.9 | 33.8 / 12.3 | 74.8 / 631.9 |
| 1080p | 150% | 49.1 / 65.9 | 16.0 / 12.3 | 34.4 / 12.7 | 138.5 / 49.3 |
| 4K | 100% | 192.1 / 53.2 | 15.7 / 12.2 | 39.5 / 14.0 | 348.4 / 78.1 |
| 4K | 125% | 20.6 / 16.7 | 15.9 / 12.4 | 37.8 / 16.6 | 482.9 / 73.7 |
| 4K | 150% | 19.9 / 16.8 | 16.0 / 12.5 | 38.7 / 13.0 | 105.8 / 734.9 |

Scaling into a reusable pixmap reduced median and p95 sample time in this
run. Two maxima increased. The absolute savings are small, so keep immediate
sampling and the existing on-demand copy path. These results cover sample
construction only. They exclude text layout, the compositor and physical
monitor transitions.

## Earlier Windows measurements for #500

The following microbenchmarks used MSVC /O2, Qt 6.12.0, the offscreen Qt
platform, and a separate Win32 fixture with 200 buttons. The test suite
was running concurrently. Each cell shows the range across two runs in
baseline, candidate, candidate, baseline order. All times are milliseconds.

| Stage | n per run | c9b39f3c p50 | c9b39f3c p95 | Candidate p50 | Candidate p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Top-level dispatch | 30 | 0.101–0.124 | 0.185–0.307 | 0.018–0.020 | 0.027–0.028 |
| Top-level ready | 30 | 0.108–0.131 | 0.200–0.317 | 0.439–0.453 | 0.860–0.962 |
| Child dispatch | 30 | 3.563–3.983 | 4.266–4.297 | 0.015–0.016 | 0.022–0.027 |
| Child ready | 30 | 3.572–3.994 | 4.278–4.310 | 3.978–4.344 | 4.670–5.926 |
| Magnifier 100% | 5000 | 0.021–0.031 | 0.068–0.074 | 0.022–0.028 | 0.077–0.141 |
| Magnifier 125% | 5000 | 0.021–0.022 | 0.042–0.061 | 0.020–0.021 | 0.032–0.034 |
| Magnifier 150% | 5000 | 0.021–0.021 | 0.043–0.049 | 0.020–0.020 | 0.034–0.035 |
| Magnifier 200% | 5000 | 0.021–0.035 | 0.056–0.064 | 0.021–0.021 | 0.034–0.035 |

Alternate top-level and child requests. Time from entry into
`refreshWindowListAsync` until return (dispatch) and until the event loop
receives `windowListReady` (ready). Moving enumeration to a worker releases
the caller sooner. The extra handoff delays readiness, with a worst child
sample of 6.67 ms. Coordinate conversion still runs on the GUI thread.

For each scale, warm the magnifier at (20, 20) on a solid 3840 × 2160
pixmap, then time `preWarmCache` at (100 + i % 1500, 100 + i % 800) for
i starting at zero. Check the color after each call. Results vary with
load, particularly at 100%. Keep buffer reuse and immediate color sampling.
These timings alone do not justify throttling pointer feedback.

In a separate Debug offscreen run, repeat
`testSelectionCompletionShowsToolbarBeforeChromePaint` 31 times in one
RegionSelector_StyleSync process with both timing flags and `-maxwarnings 10000`.
The first toolbar frame swap took 756 ms cold and 171 ms p50 / 235 ms p95
warm (30 samples, max 239 ms). The warm p95 timestamp at the end of
`setSource` was 166 ms. This exceeds the provisional 50 ms budget.
Profile QML creation on a Release desktop before moving this work into
the first interactive frame. Physical presentation, multi-monitor transitions
and sustained drag frame rates remain unverified.

## Quick OCR on Windows

Build the Release target `RegionSelector_QuickOCR` and put Qt's bin directory
on PATH. Use the offscreen platform to isolate the clipboard. The benchmark
draws synthetic text, invokes native OCR and verifies the digits in the result.
Run each size in a fresh process. The font directory must contain usable fonts.

```powershell
$env:QT_QPA_FONTDIR = "$env:WINDIR/Fonts"
foreach ($size in 'small', '4K') {
    $env:SNAPTRAY_PROFILE_QUICK_OCR = $size
    $report = "release/quick-$size.txt"
    release/bin/RegionSelector_QuickOCR.exe -platform offscreen profileQuickOCR -o "$report,txt" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Check $report" }
    Get-Content $report | node scripts/capture-perf.mjs
}
Remove-Item Env:SNAPTRAY_PROFILE_QUICK_OCR
Remove-Item Env:QT_QPA_FONTDIR
```

Windows 11, Qt 6.12.0, Release. Each sample starts at `performOCR` with a
completed selection and ends at the Qt clipboard change signal. This includes
the crop, creating the selector's OCR manager and asynchronous recognition.
Every sample uses a new selector, so "warm" means the process and the system
OCR engine are warm, not the manager. It excludes the hotkey, desktop grab,
user input, toast and native clipboard overhead.

| Source | First call (ms) | Warm n | p50 (ms) | p95 (ms) | Max (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 320 × 96 | 25.31 | 30 | 11.88 | 22.11 | 23.94 |
| 3840 × 2160 | 455.32 | 30 | 438.17 | 922.16 | 993.56 |

Both images contain the same single line. Text density, language packs and
CPU load can change the results. For interactive diagnostics, set
`SNAPTRAY_CAPTURE_PERF=1` as described at the top of this
page. The stages `QuickOCR.revealed`, `QuickOCR.selectionFinished`,
`QuickOCR.recognitionStarted`, `QuickOCR.copied` and `QuickOCR.editorShown`
share one timer. It starts when CaptureManager puts the selector into Quick
OCR mode, after the desktop snapshot. The values are cumulative timestamps,
not durations, and every stage after `QuickOCR.revealed` includes the time
you take to select, so do not compare their percentiles. The editor timestamp
records the show request.

## Quick OCR on macOS (#522)

Build `RegionSelector_QuickOCR` in Release and run the same synthetic inputs
with an isolated Qt clipboard. Each process checks one first call and 30
subsequent calls. A fresh process can still reuse models cached by macOS.

```sh
for size in small 4K; do
    SNAPTRAY_CAPTURE_PERF=1 SNAPTRAY_PROFILE_QUICK_OCR="$size" \
        release/tests/RegionSelector_QuickOCR -platform offscreen profileQuickOCR \
        -o "release/quick-$size.txt,txt" || exit 1
    node scripts/capture-perf.mjs < "release/quick-$size.txt"
done
```

`Vision.native` measures request setup, worker scheduling, Vision processing
and result conversion. Vision can compile models during this interval. Use
Instruments or a process sample to identify compilation stalls.
`Vision.mainQueue` measures delivery to the Qt application thread. The
offscreen event loop can add polling delay. `QuickOCR.*.cold` and
`QuickOCR.*.warm` include both intervals and end at the clipboard change.

## Recognition suggestions (#495)

On Windows 11 with Qt 6.12.0 Release, two offscreen processes ran the toolbar
test above with only `SNAPTRAY_TOOLBAR_TIMING=1`. The first frame took 41.2
and 46.2 ms on first use. Warm p50 was 12.2 and 13.1 ms, and p95 was 15.4 and
19.4 ms (30 samples per process). These measure frame swaps before the
450 ms recognition delay. The native toolbar test also checks that the QR
button center and toolbar geometry stay fixed when suggestions arrive.

Repeating the Quick OCR procedure above through the session gave warm p95
of 12.8 ms at 320 × 96 and 429.0 ms at 3840 × 2160 (30 samples each).
This measures an explicit OCR request. Background QR and OCR can run
concurrently, so these values do not predict when both suggestions appear.

`Detection_RecognitionSession` uses controlled callbacks. Overlapping requests
for a stable selection use one snapshot, one OCR invocation and one barcode
invocation in either completion order. Ten changes during a pending OCR call
produce one replacement call. Cancellation discards results locally. The
session deadline is 15 seconds, except that macOS OCR allows 60 seconds
until Vision completes a scan for the requested language list in this
process. An empty scan counts as completion. A deadline releases the caller
but cannot stop a native engine that is already running.

## OCR copy formats (#493)

Build `Qml_OCRResultViewModel` in Release and put the matching Qt bin directory
on PATH. In PowerShell, run the opt-in format test in one process.

```powershell
$env:SNAPTRAY_PROFILE_FORMATS = '1'
$cases = @('profileFormats') * 30
release/bin/Qml_OCRResultViewModel.exe @cases -o release/format-timings.txt,txt | Out-Null
Remove-Item Env:SNAPTRAY_PROFILE_FORMATS
```

On Windows 11 with Qt 6.12.0 Release, the six-block, three-row fixture took
0.169 ms p50 and 0.560 ms p95 from setting the OCR result to receiving the
asynchronous analysis. Each batch of 300 format changes (Markdown table,
HTML table preview, plain text, repeated 100 times) took 2.295 ms p50 and
2.390 ms p95. No new OCR calls occurred. This measures the view model only.
It excludes QML painting, HTML serialization at copy time and clipboard I/O.
