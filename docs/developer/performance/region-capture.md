# Region capture performance checks

Set `SNAPTRAY_CAPTURE_PERF=1` before starting a Windows or macOS build with
Qt debug output enabled. On Windows also set `SNAPTRAY_TOOLBAR_TIMING=1`.
Save Qt diagnostic output for one process per file, separating cold and warm
runs. From the repository root run the following commands.

```powershell
node scripts/capture-perf.mjs --self-test
Get-Content .\capture.log | node scripts/capture-perf.mjs
```

The output gives counts, nearest-rank p50 and p95, and maxima in milliseconds.
Missing stages have no row. A toolbar ID and stage pair counts once. Scopes can
nest, so do not sum them.

| Stage | Measurement |
| --- | --- |
| CaptureManager.refreshWindowDetectorForCapture | Synchronous top-level enumeration on Windows and macOS, dispatch only on Linux |
| CaptureManager.captureScreenSnapshot | Snapshot acquisition |
| RegionSelector.initializeToFirstPaint | Selector initialization to entry into the first revealed host paint event |
| RegionSelector.mouseMoveEvent | Event handler including synchronous callbacks |
| MagnifierPanel.rebuildSample | Zoomed sample rebuild on cache miss |
| RegionSelector.elementRoundTrip | Windows accessibility dispatch to GUI callback, including discarded hits, excluding the 25 ms dwell |
| Toolbar.firstFrameSwapped | Mouse release to first toolbar frame swap |

Use the same synthetic content, pointer path and control count for each version.
Repeat at least 30 warm captures per configuration. Measure actual input to visible
pixels separately in Release with an external frame trace. A paint callback does
not guarantee presentation.

1. Compare 1080p, 4K, 125% and 150%. Cross a mixed-DPI display boundary.
2. In Automatic, move between windows and menus. Select both immediately and
   after child enumeration. A pending refresh must not change a drag.
3. Before selection press F6 on Windows. Pause on a nested control and move
   one pixel past its edge. Switch modes mid-query. Check that Window ignores
   controls, Manual clears the outline, and Automatic restores Smart Focus.
4. Move the magnifier across screen edges, then press C before repaint. Check
   the copied source pixel and compare partial and full hover redraws.
5. Cancel and immediately recapture. Check a window without accessible
   controls and verify that cached outlines remain usable.

## Windows measurements for #500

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

Build the Release target `RegionSelector_StyleSync` and put Qt's bin directory
on PATH. Use the offscreen platform to isolate the clipboard. The benchmark
draws synthetic text, invokes native OCR and verifies the digits in the result.
Run each size in a fresh process. The font directory must contain usable fonts.

```powershell
$env:QT_QPA_FONTDIR = "$env:WINDIR/Fonts"
foreach ($size in 'small', '4K') {
    $env:SNAPTRAY_PROFILE_QUICK_OCR = $size
    $report = "release/quick-$size.txt"
    release/tests/RegionSelector_QuickOCR.exe -platform offscreen profileQuickOCR -o "$report,txt" | Out-Null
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
`SNAPTRAY_CAPTURE_PERF=1` in a Debug build as described at the top of this
page. The stages `QuickOCR.revealed`, `QuickOCR.selectionFinished`,
`QuickOCR.recognitionStarted`, `QuickOCR.copied` and `QuickOCR.editorShown`
share one timer. It starts when CaptureManager puts the selector into Quick
OCR mode, after the desktop snapshot. The values are cumulative timestamps,
not durations, and every stage after `QuickOCR.revealed` includes the time
you take to select, so do not compare their percentiles. The editor timestamp
records the show request.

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
produce one replacement call. Cancellation discards results locally. A
15-second deadline releases a waiting caller but cannot stop a native engine
that is already running.

## OCR copy formats (#493)

Build `Qml_OCRResultViewModel` in Release and put the matching Qt bin directory
on PATH. In PowerShell, run the opt-in format test in one process.

```powershell
$env:SNAPTRAY_PROFILE_FORMATS = '1'
$cases = @('profileFormats') * 30
release/tests/Qml_OCRResultViewModel.exe @cases -o release/format-timings.txt,txt | Out-Null
Remove-Item Env:SNAPTRAY_PROFILE_FORMATS
```

On Windows 11 with Qt 6.12.0 Release, the six-block, three-row fixture took
0.169 ms p50 and 0.560 ms p95 from setting the OCR result to receiving the
asynchronous analysis. Each batch of 300 format changes (Markdown table,
HTML table preview, plain text, repeated 100 times) took 2.295 ms p50 and
2.390 ms p95. No new OCR calls occurred. This measures the view model only.
It excludes QML painting, HTML serialization at copy time and clipboard I/O.
