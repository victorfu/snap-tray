# Design System 2.0 acceptance (#516)

## Reproducing the visual checks

Use Qt 6.12 and a test-enabled build. Keep generated images, logs and font
files outside version control. The fixtures use synthetic text and local test
settings. On Windows, run from the repository root with Qt on PATH.

```powershell
$env:PATH = "$env:QT_PATH\bin;$env:PATH"
$env:SNAPTRAY_REVISION = git rev-parse --short HEAD
$env:QT_QPA_PLATFORM = "offscreen"
$env:QT_QUICK_BACKEND = "software"
foreach ($scale in "1","1.25","1.5","2") {
    $env:QT_SCALE_FACTOR = $scale
    $env:SNAPTRAY_BASELINE_DIR = "$PWD\build\visual-$scale"
    release\tests\Qml_VisualBaseline.exe -o "build/dpi-$scale.log,txt"
}
```

Use a fresh shell for native tests. The Windows offscreen fixture loads
Segoe UI, Segoe UI Symbol and Microsoft JhengHei from the local system.
`SNAPTRAY_TEST_FONT` overrides the requested family. Check the resolved
family, the reported Unicode values for any missing glyphs, DPR, backend
and Qt version before comparing PNGs. Each locale and theme runs twice.
The test checks rendered content and key control geometry and state.
Review the PNGs manually because animations can vary between captures.
Set `SNAPTRAY_STRICT_GLYPHS=1` to fail on missing fixture fonts or glyphs.

Use `SNAPTRAY_TOOLBAR_DESIGN_DIR` with `Qml_ToolbarEvidence` for selected,
normal and narrow layouts. Use `SNAPTRAY_SETTINGS_MATRIX=1` with
`SNAPTRAY_SETTINGS_DESIGN_DIR` and `Qml_SettingsEvidence` for available
settings pages at 860 × 560 and 1100 × 720. Matrix mode skips the default
screenshots. Unset the flag to capture those separately. Create the output directories
first. Set the corresponding `SNAPTRAY_TOOLBAR_TRANSLATION` or
`SNAPTRAY_SETTINGS_TRANSLATION` to an absolute path to a built .qm file
for German or Traditional Chinese. Leave it unset for English.

## Windows Release timing

The synthetic click probe runs only on Windows. Read `ReleaseToCopyMs`
for Copy delivery and the `show.end` and `firstFrameSwapped` stages of
`ToolbarTiming` for the other two rows in each build.

The fixture supplies a black pixmap and selects a 140 × 110 region.
It disconnects Copy from the selector before sending a synthetic click to
the button center. The test times delivery of the Copy signal and verifies
that it fired once. The real clipboard is untouched by this probe.

```powershell
$env:PATH = "$env:QT_PATH\bin;$env:PATH"
$env:SNAPTRAY_TOOLBAR_TIMING = "1"
$env:SNAPTRAY_PROBE_TOOLBAR_CLICK = "1"
$cases = @("testSelectionCompletionShowsToolbarBeforeChromePaint") * 11
foreach ($run in 1..5) {
    release\tests\RegionSelector_StyleSync.exe @cases -o "build/toolbar-$run.log,txt"
}
```

For comparison, alternate the starting build on successive pairs of runs.
Take the first measurement in each process as cold and the other ten as
warm. Every measurement creates a new selector. Use nearest-rank percentiles.

Windows 11, Qt 6.12.0, native platform, 125% display scale. The comparison
executable was present before the work began. Its exact source revision
is unknown and it lacks the synthetic click probe. Some measurements
overlapped other build activity. Repeat on an idle machine before drawing
conclusions about performance differences.

| Release to event (ms) | Cold p50 (5) | Cold p95 (5) | Warm p50 (50) | Warm p95 (50) |
| --- | ---: | ---: | ---: | ---: |
| Prior build, show.end | 66.66 | 91.63 | 15.33 | 27.06 |
| Candidate, show.end | 50.91 | 93.82 | 19.35 | 44.31 |
| Candidate, Copy signal | 54.55 | 101.23 | 21.33 | 46.62 |
| Prior build, firstFrameSwapped | 322.91 | 351.96 | 216.17 | 286.36 |
| Candidate, firstFrameSwapped | 282.63 | 428.67 | 214.09 | 317.63 |

Warm synthetic delivery met the provisional 50 ms target. The first
swap was much later. Qt event injection bypasses physical input latency
and frame swap does not measure physical display presentation.

## Windows visual coverage

- Offscreen software rendering passed at 100%, 125%, 150% and 200% in
  English and Traditional Chinese, light and dark. This includes synthetic
  OCR, paused pins and recording controls. Stop stayed within one logical
  pixel across preparing, recording, paused and resumed states. Resumed
  restores the recording properties after a pause. The QR test
  generates a local preview, then invalidates it on edit.
- The native settings fixture captured nine available pages in English,
  Traditional Chinese and German at both sizes and both themes (108 images).
  It checks page loading and horizontal content bounds. The hotkey row
  layout test uses a populated fake separately. Screenshots were sampled
  manually, so these checks cannot rule out every clipped string.
- The narrow toolbar evidence exposed a clipped style strip. The strip now
  scrolls within the available screen width. The accessibility test checks
  keyboard focus and activation for each preset at a width of 180 pixels.
- The tray integration suite exercises menu structure and recording states.
  This does not cover native tray presentation or physical capture exclusion.

## Remaining acceptance work

- Check native Windows mixed-DPI transitions, screen corners, nonactivating
  windows, keyboard routing and actual screen-reader output. Check macOS
  and Ubuntu X11 separately, including tray-only recording on X11.
- Compare the 578 × 36 icon layout with the proposed 644 × 36 text variant.
  Only the equal-width design is implemented here.
- Counterbalance the order of copying, drawing an arrow then copying, and
  finding recognition actions for at least five new users. Record unaided
  completion, misclicks, steps and elapsed time per task. Report experienced
  users separately. No participant results have been collected.
