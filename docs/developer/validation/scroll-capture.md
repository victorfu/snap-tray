# Scrolling capture acceptance

**Decision: allow automatic window segments in the [macOS](#macos-debug-application) and [Windows](#windows) [Debug apps](../longshot-debug.md) only. Keep `supportsScrollCapture=false` and the normal Release entry disabled.** Browser capture is the priority. Safari can export selected stable pages. Chrome Stable CDP produced 12 candidates in a 20-site trial. Only RFC 1149 matched both viewport references exactly. The [visible viewport trial](#visible-viewport-review) independently reproduced three selected public pages without debugger permission. Unassisted Chrome remains segment-only. Neither platform meets release criteria.

**Phase one covers browsers only: Edge and Chrome on Windows, Safari and Chrome on macOS.** It is complete when those four combinations meet the [phase one criteria](#phase-one-scope). Other applications are tracked in [issue #542](https://github.com/victorfu/snap-tray/issues/542) and listed under [outside phase one](#outside-phase-one). Their existing evidence stays in this record.

Last evidence review **2026-12-28** · [Cross-machine handoff](../scrolling-capture-handoff.md) · [Windows evidence](#windows) · [Issue #265](https://github.com/victorfu/snap-tray/issues/265) · [Probe commands and schema](../../../tools/scroll-probe/README.md) · [Controlled matrix](#controlled-matrix) · [Evidence index](#evidence-index) · [Updating this document](#updating-this-document)

This is the single acceptance record for the native scrolling screenshot experiment. Revision `437d4b64` records results through schema 18. The [visible-block trial](#chrome-visible-blocks) used schema 19 and the [controlled Chrome observer](#controlled-chrome-observer) used schema 20 in the working tree based on that revision. Revision `05ca4732` contains schema 20. The [Native Messaging trial](#chrome-native-messaging) uses schema 21 from the working tree on that base. The [CDP trial](#chrome-cdp-root-document) uses a separate experimental transport on `18c5da48`. The macOS Debug product has a separate experimental entry. Release has none. Earlier recording-based Longshot plans are separate.

## Phase one scope

Scope agreed in [issue #265](https://github.com/victorfu/snap-tray/issues/265)
on 2026-12-26. No measurement was rerun for this change.

| Platform | Browsers | Main gaps |
|---|---|---|
| Windows | Edge, Chrome | The [100%](#windows-public-pages-at-100), [125%](#windows-public-pages-at-125) and [150%](#windows-public-pages-at-150) trials distinguish whole documents from partial results. Edge at 125% exceeds the 2 DIP target. Rounded corners, clipped edges and cross-run rendering differences limit coverage. |
| macOS | Safari, Chrome | Both browsers [export the ordinary fixture](#live-runs-with-edge-margins) in the Debug app. Sticky pages export too. Nested panes are refused or composite. Pixel differences against the references are unexplained. The capture is inset beyond 2 pt at the sides. Chrome does not verify its endpoint |

Phase one is complete when all of the following hold.

- Each platform and browser combination passes the four gates and the
  output check in the [acceptance rules](#acceptance-rules) on an ordinary
  page, a sticky-header page and a nested scroll pane.
- Every result labelled as the full scroll range matches an independent
  whole-page reference, with zero incorrect images. An unsupported page
  is refused or labelled partial.
- The public site list has outcome classes and denominators on both
  platforms, so that browser coverage can be calculated.
- On 200%, mixed-DPI, negative-origin and non-Retina displays a browser
  capture is correct, labelled partial or refused. Support on those
  displays is not required in this phase.
- The browser rows of the [platform decision](#platform-decision) are
  filled in. Opening Release and the capability is a separate decision
  after that.

Confirmed browser documents on both platforms use a 512-step backstop.
Other targets retain the 128-step limit. Both enforce the 64 Mi-pixel image
limit and report "Capture limit reached." See
[bars that change](#live-runs-with-edge-margins).

Edge on macOS is outside phase one.

### Outside phase one

Do not start these before the phase one decision. Keep recording results
when a run happens to cover one.

- **Phase two candidates** in [issue #542](https://github.com/victorfu/snap-tray/issues/542),
  nearest first. Notepad, PDF in Edge and Preview, File Explorer and
  Display Settings, then Finder and the System Settings sidebar.
- **Declared unsupported.** VS Code, terminals, Qt apps, JetBrains,
  Flutter, Slack, Notes, Mail, Word and elevated windows. Each needs one
  negative control in the Debug app that shows a reliable refusal with
  no image. #542 tracks those runs.
- **Environments for phase two targets.** 200%, mixed-DPI, negative-origin
  and non-Retina displays, the first TCC permission flow, remaining
  scrollbar modes and peak memory on long runs.
- **Linux.** Unsupported. The platform layer reports unsupported.
- **Unrelated.** The `Hotkey_HotkeyManager` CTest timeout is
  [issue #543](https://github.com/victorfu/snap-tray/issues/543).

## Current macOS scope

| Target | What the evidence supports | Release blocker |
|---|---|---|
| Chrome | Separate CDP and visible viewport candidates on Stable. AX-only segments remain separate | Debugger permission, rendering differences, reflow after loading, inner panes and broader Stable validation |
| Safari | Selected ordinary and sticky-header pages, including public-site examples | Dynamic layout, nested targets, moving edges and viewport sensitivity |
| Preview | Two-, three- and four-page continuous PDFs in tested configurations | Phase two. Other window sizes lose unique overlap or would crop moving content |
| Finder | Anchored list exports on fresh 40- and 80-file fixtures | Phase two. Historical failures still reproduce |
| Other applications | Partial detection and motion evidence only | Declared unsupported. Negative controls only |

**Next decision.** Phase one needs Safari and Chrome only. Resolve the
cross-source pixel differences first, using independent desktop screenshots
taken through the same path as the capture. Do this before changing the
product capability. Then run Safari in the Debug app on ordinary,
sticky-header and nested pages. Find position evidence for both browsers,
bring the fixed insets within 2 pt and rerun the three end states and the
cover, focus and reject controls after #540. Keep the historical browser
probes separate from the automatic desktop path.

## Windows

**Windows Debug integrated in `877facd1` (base `b885a467`).**
Chrome and Edge have a matching result for each of the 20 public
URLs at each of 100%, 125% and 150%, including alternate references,
window sizes and the 150% NumPy restart. Only seven public results
at 100% in Chrome were full documents. Review the exceptions below
before interpreting the counts. The 200% check covers a numbered
fixture only. The production capability remains off. Windows coverage and unknown
weights remain unquantified. Keep the [handoff](../scrolling-capture-handoff.md#windows-implementation-sequence)
and macOS evidence separate. [Phase one](#phase-one-scope) needs Chrome
and Edge only.

### Windows first attempts and resource checks

Run from the repository root with Python 3 and Pillow 10 or newer.
The [schedule and report](../../../tests/ScrollCapture/windows_acceptance.py)
use the [20 planned URLs](../../../tests/ScrollCapture/windows_sites.csv).
Keep one folder per candidate. Omit `--init` to report an existing
schedule. Never replace a first attempt with a replay.

```powershell
$root = "build/acceptance-$(git rev-parse --short HEAD)"
python tests/ScrollCapture/windows_acceptance.py $root --init (git rev-parse --short HEAD)
python -m unittest discover -s tests/ScrollCapture -p 'test_*windows*.py'
```

For each scheduled row, open a fresh disposable Guest session at the
specified URL, default zoom, maximized on a clear primary display at
the scheduled scale. Set `QT_PATH` to the candidate's Qt installation.
Pass the browser process ID and the matching test binary to the
[live runner](../../../tests/ScrollCapture/run_windows_attempt.ps1).
Focus the browser during the countdown. The runner checks the foreground
window and DPI. Verify the URL and first frame separately. Use only
on an unlocked test desktop free of private data.

```powershell
$runner = 'tests/ScrollCapture/run_windows_attempt.ps1'
& $runner -Root $root -AttemptId 125-Chrome-00-1 -BrowserId $browserId -TestBinary build/bin/App_MainApplicationTrayMenu.exe
python tests/ScrollCapture/windows_acceptance.py $root
```

Use `-Retry 1`, then `-Retry 2` and so on in fresh sessions. The runner
reserves separate directories, records process memory every 200 ms and
keeps the Qt log, frames, run metadata and failures. A preflight failure
before launching Qt does not consume a trial. Once launched, missing
evidence counts as unverified and blocks eligibility.

Collect an independent wheel series in each run's `reference/` folder
using the [public verifier](../../../tests/ScrollCapture/verify_windows_public.py)
conventions. Add a reviewed `review.json` next to `run.json`. This is
an example of a partial first attempt with unknown technical coverage.

```json
{
  "revision": "e026ba04", "first_id": "125-Chrome-00-1",
  "attempt_id": "125-Chrome-00-1", "result": "partial", "errors": [],
  "technical": {"bounds": null, "position": null, "displacement": null, "settle": null}
}
```

For retries set `attempt_id` to the child folder name, such as `retry-1`.
Record each [technical gate](#acceptance-rules) as true, false or null.
Only results passing all four gates count as usable. A null gate marks
the review incomplete and blocks eligibility, including on retries.
Use `partial`, `refused`, `failed`, `timeout`, `manual` or `cancelled` for
unsuccessful attempts. List any `wrong_image`, `wrong_target`,
`wrong_endpoint`, `false_complete` or `crash` in `errors`, including retries.
For `complete` or `article`, confirm both endpoints and the full planned width
independently before setting `independent_extent` to true. Add a
`verification` object containing `bounds` (left, top, exclusive right and
bottom), `work_area` (width and height), `wheel_shift` and any fixed
`header` or `footer` heights in physical pixels. An article also requires
`body_bottom`, the initial exclusive bottom in desktop coordinates.
The report rechecks the raw images and UIA evidence for every success.

The 360 slots have equal weight. Each site contributes 18 slots.
The first-attempt denominator includes only executed slots. Coverage
and unknown weight use all slots. Record the candidate `revision` and
reviewed booleans for `cancel`, `interrupt`, `core_pages`, `displays`,
`delivery` and `resources` in `controls.json` at the schedule root.
Eligibility requires all attempts, at least 90% usable first attempts,
all controls, one test binary, no unresolved evidence and zero safety
errors. Platform approval remains a separate decision.

### Windows offline checks

From a test-enabled Windows checkout with Qt, MSVC and Node.js, run
`scripts\test-capture-offline.bat` for focused synthetic scroll, cursor,
input, [capture timing and virtual display](../performance/region-capture.md)
checks. The script uses the offscreen Qt platform. It does not start a
browser. The Qt Test logs are in `build/offline-*.txt`.

Add `--stress` to include three assembler exports and three controller
captures per limit. Allow several minutes in Debug. Each controller run
uses a frame-fed backend, verifies every output row and requires a partial
preview with the limit notice. The cases cover 128 steps, exactly 64 Mi
pixels (2048 × 32768) and the compressed payload budget. After cancellation
the preview must be empty. For each case compare private commit after
release with the first cycle. A growth of 64 MiB or more fails the check.
The working-set peak is cumulative across the process. Neither a cached
allocation nor a high lifetime peak alone proves a leak.

Windows 11 x64, Qt 6.12.0, MSVC Debug, working tree based on `6533b2c5`.
All nine frame-fed captures matched every expected row. These counters
are in MiB, truncated to whole numbers. The peak includes earlier cases.

| Stop | Output | Joins | Private commit after cancel (three runs) | Peak working set |
|---|---|---:|---|---:|
| Step count | 400 × 2528 | 128 | 32, 33, 33 | 137 |
| Output pixels | 2048 × 32768 | 64 | 33, 33, 33 | 405 |
| Retained payload | 2048 × 11392 | 81 | 33, 33, 33 | 475 |

The controller took about 11 minutes. The separate assembler test peaked
at 326152192 working-set bytes and returned to 20070400, 20201472 and
20135936 bytes. These measurements exclude native window capture, browser
behavior and PNG delivery. Keep the installed application check open.

To run just the assembler stress test in a default Ninja Debug build,
build `ScrollCapture_ScrollContentAssembler` and use a fresh PowerShell
session. For a custom runtime output directory, use the executable path
recorded in `build/capture-offline-Debug.cmake`.

```powershell
$env:PATH = "$env:QT_PATH\bin;$env:PATH"
$env:SNAPTRAY_SCROLL_STRESS = '1'
build/tests/ScrollCapture_ScrollContentAssembler.exe repeatedLongPage -o build/scroll-stress.txt,txt
```

The test checks all pixels in three 128-step exports of 1024 × 65536
pixels and rejects one extra row per cycle. Windows `SCROLL_MEMORY`
records cycle, phase, working set, lifetime peak working set and private
bytes. The Debug run on the e026ba04 working tree peaked at 326725632
bytes and returned to 21532672, 21540864 and 21540864 working-set bytes.
For installed App evidence run `& $runner -Root $root -MonitorId $appId -Seconds 600`
while repeatedly capturing and closing long-page previews in that same
process. Record the baseline, preview and post-close times alongside
the memory CSV. The offline run cannot establish App memory use.

### Windows internal candidate at 125%

This section records the retired installer. Commands below use the current
Debug binary for repeat runs. Keep its evidence separate from the historical results.

2026-12-28, working tree on `7edb0912`, Windows 11 build 26300, MSVC
Release configuration with the internal beta option, Qt 6.12.0,
1920 × 1200 at 120 DPI and 1920 × 1140 work area. Each run used a new
maximized Guest window at default zoom with classic scrollbars in Chrome
159.0.8154.113 or Edge 159.0.4402.78, except the restored inner panes.
The first installed application had SHA-256
`F8F6D466601CCDFC7998E4A9A267E964295967576C537F12CA68514D1E502E6A`.

| Browser | Case | Native crop x,y,w,h | PNG px | Joins | Strict / confirmed p95 ms | Result |
|---|---|---|---|---:|---|---|
| Chrome | Ordinary | 0,109,1901,1031 | 1901 × 2399 | 4 | 169 / 340 | Partial |
| Edge | Ordinary | 8,103,1888,1031 | 1888 × 2396 | 5 | 186 / 356 | Partial |
| Chrome | Sticky down | 0,109,1901,1031 | 1901 × 2459 | 5 | 176 / 368 | Partial |
| Chrome | Sticky up | 0,109,1901,1031 | 1901 × 2459 | 5 | 185 / 387 | Partial |
| Edge | Sticky down | 8,103,1888,1031 | 1888 × 2456 | 5 | 153 / 334 | Partial |
| Edge | Sticky up | 8,103,1888,1031 | 1888 × 2456 | 5 | 156 / 338 | Partial |
| Chrome | Inner | 234,204,931,525 | 931 × 2400 | 10 | 181 / 366 | Full pane |
| Edge | Inner | 239,195,931,525 | 931 × 2400 | 10 | 190 / 367 | Full pane |

All eight exports and accepted frames matched independent wheel references.
Both documents lose a bottom pixel, with three additional blended top
pixels excluded in Edge. The short inner panes moved 130 px, eight
times 195 px and finally 185 px. Their UIA endpoints and absolute
positions agreed. Neither supplies ten equal steps.

The live harness also finished two maximized outer panes early, cancelled
two restored inner panes with no output and rejected both maximized
button hits. Two earlier restored button attempts missed the button
at the fixed test coordinate. They reached arming and failed the test.
A restored Chrome outer pane finished early. Restored Edge rejected
the first pair without output. At 185 px displacement the mismatch
outside the corners was confined to three rows and columns along
the top and left.

| Browser | Public page | Native crop x,y,w,h | PNG px | Steps px | Strict / confirmed p95 ms |
|---|---|---|---|---|---|
| Chrome | [Wikipedia](https://en.wikipedia.org/wiki/Scroll_bar) | 330,221,1215,919 | 1215 × 1484 | 225,340 | 148 / 345 |
| Edge | Wikipedia | 335,212,1215,922 | 1215 × 1497 | 230,345 | 165 / 349 |
| Chrome | [Python](https://docs.python.org/3/tutorial/introduction.html) | 458,233,1024,907 | 1024 × 1472 | 225,340 | 151 / 334 |
| Edge | Python | 463,224,1024,910 | 1024 × 1475 | 225,340 | 151 / 335 |
| Chrome | [MDN](https://developer.mozilla.org/en-US/docs/Web/API/Window/scrollY) | 470,345,1000,793 | 1000 × 1283 | 195,295 | 224 / 421 |
| Edge | MDN | 470,336,1000,797 | 1000 × 1287 | 195,295 | 156 / 340 |
| Chrome | [W3C](https://www.w3.org/Provider/Style/URI.html) | 0,109,1901,1031 | 1901 × 1671 | 255,385 | 98 / 287 |
| Edge | W3C | 8,103,1888,1031 | 1888 × 1651 | 250,370 | 180 / 364 |

All eight first attempts matched the three-step independent desktop
series within the recorded crop. Each used **Finish now**. These
checks establish agreement of the exported prefix with the reference.
They do not measure whole-site coverage, prove that the crop includes
all relevant columns or authorize a public beta.

Use the [internal build procedure](../scrolling-capture-handoff.md#platform-status-at-handoff)
and the [controller settings](#windows-controller-checks-at-125) with raw
frames, 25% then 37.5% requests and 80 ms polling with 150 ms confirmation.
Use `?mode=article` or `?mode=sticky` with a six-step downward 240-unit
reference and a separate padded End view. For the 60-row `?mode=inner`
use nine upward 240-unit samples after export. For public pages park at
`title` and set `SNAPTRAY_SCROLL_TEST_STOP=finish`. In a fresh Guest
record start and three 240-unit downward wheel samples, parking over the
title bar. Supply the crop as left, top, exclusive right and bottom.
Append `--rounded` only for the Edge W3C case. Omit `--chrome maximized`
for Edge and append `--up` for upward fixture runs.

```bat
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive > "%SNAPTRAY_SCROLL_TEST_EVIDENCE%\log" 2>&1
python tests/ScrollCapture/verify_windows_document.py "%REF%" "%RUN%" sticky --scale 125 --chrome maximized
python tests/ScrollCapture/verify_windows_inner.py "%INNER%"
python tests/ScrollCapture/verify_windows_public.py "%RUN%" --automatic --early-finish --scale 125 --work-area 1920 1140 --column %LEFT% %TOP% %RIGHT% %BOTTOM% --wheel-shift 250 --reference "%REF%"
```

In the installed application, a temporary F24 shortcut and Traditional
Chinese preferences exercised three consecutive Chrome captures without
restarting. Ordinary, sticky and inner PNGs matched the tested exports
pixel for pixel. An initial attempt to finish early targeted the toolbar's
old position. Reacquiring it after attachment allowed early finish, cancel
and button refusal. Only the early finish wrote a file. F3 and Shift+F2
were already in use on this machine.

#### Windows x64 internal installer 1.0.76.0

The follow-up build uses the same environment and scale. Identify this
candidate by SHA-256 because the earlier trial used the same version.

| Artifact | SHA-256 |
|---|---|
| Unsigned per-user installer | `D356E6F55726466F0577753378C2DD8DC21A3863FC68492D5A956AA5ACD40C45` |
| Installed SnapTray-Longshot-Beta.exe | `307ADED6E948FB39009B537E18F0AE7F7A8FFF8FFD26929ACD1F92AAC1181B0C` |
| App_MainApplicationTrayMenu.exe | `FD46951E1F34C1A2E77B8175DB1AE9585816824103FF7BF494D3FFD3F9411AAC` |

This historical Windows installer has been retired. Its installed executable
matched the built binary. Use the [Debug app](../longshot-debug.md) for new runs.

The installed app ran six consecutive Chrome cases via F24 with Traditional
Chinese UI. Ordinary, sticky, inner and early finish each saved one PNG.
Cancel and clicking a button produced no output. The separate standard
Release build kept the tray entry and hotkey hidden. The candidate's
tray test hit CTest's 60 s timeout. A direct run passed 48 cases with
19 skips in 59.57 s. Clipboard and live cases ran separately.

The first three installed PNGs matched the corresponding controller
exports in every RGBA pixel. Early finish saved 1901 × 2826 px and
matched all 1671 rows shared with the shorter controller run.
Both browsers rejected the button and cancelled without output.

| Browser and case | Native crop x,y,w,h | PNG px | Added rows per join | Strict / confirmed p95 ms |
|---|---|---|---|---|
| Chrome inner | 234,204,931,525 | 931 × 2400 | 130,8 × 195,185 | 91 / 278 |
| Chrome ordinary | 0,109,1901,1031 | 1901 × 2399 | 255,385,385,343 | 126 / 291 |
| Chrome MDN | 470,345,1000,793 | 1000 × 1283 | 195,295 | 173 / 356 |
| Chrome outer | 0,109,1901,1031 | 1901 × 1671 | 255,385 | 133 / 332 |
| Chrome Python | 458,233,1024,907 | 1024 × 1472 | 225,340 | 160 / 357 |
| Chrome sticky | 0,109,1901,1031 | 1901 × 2459 | 255,360,360,360,93 | 124 / 309 |
| Chrome sticky up | 0,109,1901,1031 | 1901 × 2459 | 255,360,360,360,93 | 124 / 338 |
| Chrome W3C | 0,109,1901,1031 | 1901 × 1671 | 255,385 | 90 / 273 |
| Chrome Wikipedia | 330,221,1215,919 | 1215 × 1484 | 225,340 | 176 / 358 |
| Chrome Wikipedia settled | 330,221,1215,919 | 1215 × 1484 | 225,340 | 163 / 326 |
| Edge inner | 239,195,931,525 | 931 × 2400 | 130,8 × 195,185 | 143 / 329 |
| Edge ordinary | 8,103,1888,1031 | 1888 × 2396 | 250,370,370,370,5 | 138 / 375 |
| Edge MDN | 470,336,1000,797 | 1000 × 1287 | 195,295 | 143 / 343 |
| Edge outer | 8,103,1888,1031 | 1888 × 1651 | 250,370 | 85 / 268 |
| Edge Python | 463,224,1024,910 | 1024 × 1475 | 225,340 | 154 / 357 |
| Edge sticky | 8,103,1888,1031 | 1888 × 2456 | 250,360,360,360,95 | 108 / 293 |
| Edge sticky up | 8,103,1888,1031 | 1888 × 2456 | 250,360,360,360,95 | 97 / 300 |
| Edge W3C | 8,103,1888,1031 | 1888 × 1651 | 250,370 | 102 / 273 |
| Edge Wikipedia | 335,212,1215,922 | 1215 × 1497 | 230,345 | 174 / 357 |
| Edge restored outer | 67,133,1351,758 | 1351 × 1213 | 180,275 | 103 / 289 |

All eight ordinary, sticky (both directions) and inner cases passed the
independent comparisons above. Only the inner panes verified the full
range. Document losses were unchanged. Outer panes stopped early.
Restored Edge advanced by 180 and 275 px after excluding three top
and left pixels and one bottom pixel. Its desktop start differed from
the export near the inner scrollbar at (1256,84)–(1268,120) in crop
coordinates in addition to the rounded corners. Keep this case partial.

Seven of eight public prefixes passed on first attempt. In Chrome the
Wikipedia desktop start differed from the PNG at (1125,80)–(1146,101).
The PNG's initial viewport matched the independent start. A fresh Guest
retry stopped on source change after the initial frame without output.
Waiting seven seconds instead of two before sampling in another fresh
Guest passed against the same independent reference. Count this as a
retry. The public sample covers only two joins per export.

### Windows article bottom and pixel budget at 125%

2026-12-28, working tree on `7edb0912`, Qt 6.12.0 MSVC Debug.
`App_MainApplicationTrayMenu.exe` SHA-256
`DE7BFB82569C4F5A0DAE43A2EA479471D7CA4C670C6ED9E0FEB17469E17170DC`.
Windows 11 build 26300, 1920 × 1200 at 120 DPI, 1920 × 1140 work area,
Chrome 159.0.8154.113 and Edge 159.0.4402.78. Each maximized
[fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
started in a fresh Guest at default zoom with classic scrollbars.

| Browser | Case | Native crop x,y,w,h | PNG px | Joins | Strict / confirmed p95 ms | Result |
|---|---|---|---|---:|---|---|
| Chrome | Article | 250,109,1125,1030 | 1125 × 2400 | 4 | 123 / 324 | Partial |
| Edge | Article | 255,103,1125,1027 | 1125 × 2397 | 4 | 144 / 323 | Partial |
| Chrome | Article shifts after input | 250,109,1125,1030 | None | 0 | — | Refused |
| Edge | Article shifts after input | 255,103,1125,1027 | None | 0 | — | Refused |
| Chrome | Inner down, 1000 rows | 50,174,1781,925 | 1781 × 37680 | 107 | 224 / 420 | Partial |

At the document start, aligning the crop bottom before capture let both
browsers reach the final article row in 255, 385, 385 and 345 px steps.
The [earlier independent wheel series](#windows-article-and-input-limits-at-125)
matched all accepted frames and both exports. Requiring an exact bottom
rejected both earlier exports as expected. Chrome recovered four rows
and Edge recovered one. Edge still excludes three blended pixels at
the top. Both results retain the document clipping warning. Neither
proves complete coverage of a public page. Both four-CSS-pixel shifts
stopped before the first join with no export.

The Chrome inner pane contained 1000 numbered rows (40000 px).
After 230 px and 105 steps of 345 px, the last input shortened to
300 px. This left 784 pixels of capacity, less than one full row,
and 2320 px of uncaptured height. The preview identified the limit
and last verified edge. All 108 UIA samples matched measured travel.
The accepted frames and saved PNG matched the independent reverse
wheel series. The ten-step SD was 0 px.

The test took 101.01 s including evidence collection, PNG save,
readback and pin. The observed test-process peak working set was
805 MiB (Windows PeakWorkingSetSize sampled every 400 ms). Taking
ownership of the assembled image avoids a full copy when setting
device scale. The harness released its PNG readback before pinning.
This single Debug run cannot quantify the memory improvement or
establish production memory requirements across repeated captures.

Follow the [preceding trial procedure](#windows-article-and-input-limits-at-125)
for the article and drift runs, including the same 25% then 37.5% step
requests, 80 ms sampling, 150 ms confirmation and raw frames. For
`?mode=inner&pixels` set `SNAPTRAY_SCROLL_TEST_STOP=pixels`. Save
`end.png` and 51 upward 720-unit wheel samples in the inner pane
as `ref0.png` through `ref50.png`. Set the run and reference directories
separately and use Qt bin first on PATH and Pillow 13.

```bat
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive > "%SNAPTRAY_SCROLL_TEST_EVIDENCE%\log" 2>&1
python tests/ScrollCapture/verify_windows_public.py "%CHROME%" --reference "%CHROME_REF%" --automatic --exact-bottom --work-area 1920 1140 --scale 125 --wheel-shift 250 --column 250 109 1375 1139 --body-bottom 2509
python tests/ScrollCapture/verify_windows_public.py "%EDGE%" --reference "%EDGE_REF%" --automatic --exact-bottom --work-area 1920 1140 --scale 125 --wheel-shift 250 --column 255 103 1380 1130 --body-bottom 2500
python tests/ScrollCapture/verify_windows_inner.py --pixels "%INNER%"
```

Separately, `scripts\run-tests.bat App ScrollCapture` passed 14/14.
Release remains disabled.

### Windows article and input limits at 125%

2026-12-28, working tree on `7edb0912`, Windows 11 build 26300,
1920 × 1200 at 120 DPI, work area 1920 × 1140, Qt 6.12.0 MSVC Debug.
The SHA-256 of `App_MainApplicationTrayMenu.exe` was
`433AB332025D365F2A0D8779359A9E961563369B59A94BF8A5C5C3D1B78CF00D`.
Each trial started in a fresh Guest at default zoom with classic scrollbars
in Chrome 159.0.8154.113 or Edge 159.0.4402.78. These are controlled
[fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
runs through the tray action. Release remains disabled.

| Browser | Case | Native crop x,y,w,h | PNG px | Joins | Strict / confirmed p95 ms | Result |
|---|---|---|---|---:|---|---|
| Chrome | Maximized article | 250,109,1125,1031 | 1125 × 2396 | 4 | 142 / 342 | Partial |
| Edge | Maximized article | 255,103,1125,1031 | 1125 × 2396 | 4 | 103 / 306 | Partial |
| Chrome | Article shifts after input | 250,109,1125,1031 | None | 0 | — | Refused |
| Edge | Article shifts after input | 255,103,1125,1031 | None | 0 | — | Refused |
| Chrome | Inner down, 650 rows | 234,204,931,525 | 931 × 25420 | 128 | 207 / 399 | Partial |

Both stable articles matched independent wheel references over the exported
area, including each accepted frame. Steps were 255, 385, 385 and 340 px.
Chrome omitted four bottom pixels. Edge excluded three blended top pixels
and missed one bottom pixel. Both previews warned about bottom clipping.
Moving the article up four CSS pixels while keeping the document height
fixed triggered a geometry rejection in both browsers before the first join.

Chrome stopped at the input limit with 580 px remaining out of 26000.
The first step was 130 px followed by 127 steps of 195 px (ten-step SD
0 px). All 129 UIA positions agreed with measured travel. The accepted
frames and PNG matched the upward wheel reference. The preview identified
the last verified edge and the limit. The test took 81.64 s including
evidence, save and pin. The observed test-process peak working set was
488 MiB (PeakWorkingSet64 sampled every 600 ms). This single run does
not establish production memory use.

Use the [controller setup](#windows-controller-checks-at-125) with the
same log, PID, parking and evidence settings, starting at the top. Set
`SNAPTRAY_SCROLL_TEST_STOP` to `article-limit` for `?mode=landmark`,
`reject` for `?mode=landmark-drift` and `public` for `?mode=inner&limit`.
Retain all accepted frames. Request 25% then 37.5% of the viewport,
sampling every 80 ms with 150 ms stability confirmation. For each stable
article save a separate Guest reference at the top and after each of six
downward 240-unit wheel inputs. For the inner pane record the final view
and 68 upward 360-unit inputs. Set the three run directories below
and use the `.measure` suffix for article references.

```bat
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive > "%SNAPTRAY_SCROLL_TEST_EVIDENCE%\log" 2>&1
python tests/ScrollCapture/verify_windows_public.py "%CHROME%" --reference "%CHROME%.measure" --automatic --work-area 1920 1140 --scale 125 --wheel-shift 250 --column 250 109 1375 1140 --body-bottom 2509
python tests/ScrollCapture/verify_windows_public.py "%EDGE%" --reference "%EDGE%.measure" --automatic --work-area 1920 1140 --scale 125 --wheel-shift 250 --column 255 103 1380 1134 --body-bottom 2500
python tests/ScrollCapture/verify_windows_inner.py --limit "%INNER%"
```

Separately, `scripts\run-tests.bat App ScrollCapture` passed 14/14 after
integrating #572. The [later pixel budget run](#windows-article-bottom-and-pixel-budget-at-125)
adds a live 64 Mi-pixel trial. Repeated captures, other scales and public
sites still need candidate validation.

### Windows controller checks at 125%

2026-12-28, working tree based on `dfa92c1b`, Windows 11 build 26300,
Qt 6.12.0 MSVC Debug, 1920 × 1200, 120 DPI, work area 1920 × 1140.
The `App_MainApplicationTrayMenu.exe` SHA-256 was
`053EF219CCEAA14EB5BF44D0FE77D0B91CF272398043566AF1F16D004FAF724D`.
Each trial used a new Guest window, default zoom and classic scrollbars
in Chrome 159.0.8154.113 or Edge 159.0.4402.78. The
[numbered fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
was driven through the Debug tray action by the live Qt test. These
controlled trials do not estimate public-site first-attempt success.

| Browser | Case | Native crop x,y,w,h | PNG px | Joins | Strict / confirmed p95 ms | Result |
|---|---|---|---|---:|---|---|
| Chrome | Sticky down | 0,109,1901,1031 | 1901 × 2459 | 5 | 157 / 342 | Partial |
| Chrome | Sticky up | 0,109,1901,1031 | 1901 × 2459 | 5 | 143 / 338 | Partial |
| Edge | Sticky down | 8,103,1888,1031 | 1888 × 2456 | 5 | 165 / 340 | Partial |
| Edge | Sticky up | 8,103,1888,1031 | 1888 × 2456 | 5 | 159 / 345 | Partial |
| Chrome | Inner down, 300 rows | 234,204,931,525 | 931 × 12000 | 60 | 213 / 398 | Full |
| Edge | Inner down, 300 rows | 239,195,931,525 | 931 × 12000 | 60 | 208 / 397 | Full |

For each maximized sticky page, both directions matched the independent
desktop wheel series, including every accepted frame. The two PNGs per
browser were byte-identical. A second reference with `&reference` and End
confirmed a hidden bottom row in both browsers. The preview still showed
the clipping warning after saving. Edge also excluded three blended pixels
at the top and left (2.4 DIP). Keep the partial label and the boundary
exception. Five joins cannot establish ten equal steps.

Each browser refused a button hit before input with no preview. Cancelling
a restored inner pane after one verified join discarded the result in both
browsers. For the long inner pane, use the restored physical window
(50,30,1400,875), 80 ms polling, 150 ms stability, a quarter step then
37.5% of the moving area. Each export and all 61 frames matched the
independent wheel reference. The first step moved 130 px, the next 58
moved 195 px each and the last moved 35 px. The ten-step sample SD was
0 px. All 61 UIA positions per browser agreed with the absolute travel.
The Qt tests took 40.16 s in Chrome and 42.75 s in Edge, including
evidence collection, saving and pinning. Observed test-process peak
working sets were 394 and 396 MiB respectively (Windows PeakWorkingSet64
sampled every 600 ms during the run). These are single Debug runs.
The later [input limit trial](#windows-article-and-input-limits-at-125)
adds one Chrome run at 128 steps.

Reproduce with the [live Windows procedure](#windows-live-rerun-after-540)
and a separate evidence directory per run. Set `QT_LOGGING_TO_CONSOLE=1`, `SNAPTRAY_SCROLL_TEST_PID`,
`SNAPTRAY_SCROLL_TEST_EVIDENCE` and `SNAPTRAY_SCROLL_TEST_PARK=1`.
For `?mode=sticky` start at the top, or press End and set
`SNAPTRAY_SCROLL_TEST_UP=1`. Use `SNAPTRAY_SCROLL_TEST_STOP=button`
on `?mode=button` or `cancel` on `?mode=inner`. For `?mode=inner&long`
set `SNAPTRAY_SCROLL_TEST_FULL=1`. Save all accepted frames and the Qt log.
Capture desktop references with six downward 240-unit wheel inputs in
a separate Guest for sticky, or 47 upward 240-unit inputs from the bottom
after the inner export. With Qt bin first on PATH and Pillow 13 available,
use the following commands from the repository root. Set `REF`, `RUN` and
`INNER` to the appropriate directories. Omit `--chrome maximized` for Edge
and append `--up` for upward sticky runs.

```bat
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive > "%SNAPTRAY_SCROLL_TEST_EVIDENCE%\log" 2>&1
python tests/ScrollCapture/verify_windows_document.py "%REF%" "%RUN%" sticky --scale 125 --chrome maximized
python tests/ScrollCapture/verify_windows_inner.py --long "%INNER%"
```

### Windows controls at 100%

On 2026-12-27 use the [150% environment](#windows-public-pages-at-150)
at native 96 DPI, work area 2560 × 1392. The numbered fixture uses
60 rows of 32 px and fixed bars of 48 px. Start each maximized case
in a new Guest. In separate Guests take the initial desktop and
ten 240-unit downward wheel samples. Compare every accepted frame
and the exported PNG with the independent sequence using the
[document checker](../../../tests/ScrollCapture/verify_windows_document.py).
The `96-<browser>-max-<case>.b` evidence uses the corresponding
`.b.measure` reference under `build/matrix-265`. Use the sticky
reference for both directions. The Debug binary on `8dbffc79` plus
the 100% Edge frame change had SHA-256
`63e162be902cfb99eb3f4e6f7b685b9e3d07bca71f7f00a50a6eacc3474c7cb2`.

| Browser | Case | Crop x,y,w,h | Output px | Shifts px | Strict / confirmed p95 ms | Coverage |
|---|---|---|---|---|---|---|
| Chrome | article | 0,87,2545,1305 | 2545 × 1920 | 326,289 | 181 / 359 | Full |
| Chrome | sticky / up | same | 2545 × 1968 | 326,337 | 193 / 382 and 142 / 438 | Full |
| Chrome | footer | same | 2545 × 1968 | 326,337 | 110 / 297 | Full |
| Edge | article | 4,80,2537,1308 | 2537 × 1920 | 320,292 | 196 / 388 | Partial |
| Edge | sticky / up | same | 2537 × 1968 | 320,340 | 188 / 360 and 179 / 443 | Partial |
| Edge | footer | same | 2537 × 1968 | 320,340 | 127 / 282 | Partial |

Three initial trials encountered an overlay before input. Repeat on a
clear desktop. Both Chrome sticky directions now match the fresh desktop
endpoints and each other. The first Edge sticky runs omitted one visible
bottom row. Both UIA and the visible child renderer measured
(4,80,2552,1308). The outer row and column are opaque outside the two
8 × 8 left corners. Preserve them only on that verified frame. The four
Edge repeats matched with both corner masks. All eight document runs
had two joins, too few for ten-step SD.

Repeat the [conversation check](#windows-conversation-and-sidebar-controls-at-150)
at (40,24,1120,700). Chrome selected (188,163,745,420) and Edge
(192,156,745,420). Each cold downward and warm upward result matched
the independent 745 × 2560 reference in full. The four sequences were
105, 12 × 157, 151 px, SD 0. Strict p95 was 155–182 ms and confirmed
p95 was 339–365 ms. These trials preceded the Edge document change.

### Windows public pages at 100%

Use the [same URLs and equipment](#windows-public-pages-at-150) and
the [96 DPI desktop](#windows-controls-at-100). Run Chrome then Edge.
For each fresh Guest, inspect UIA landmarks before selection and retain
the desktop, app frames and PNG. Dismiss the preview, press Home and
collect independent desktop frames with 480-unit wheel inputs (400 px).
Use 360 units (300 px) on Qt, Chrome Developers, Playwright and GitHub
Docs. Measure the displacements independently and check End on full
documents. The reference driver never reads the app's requested steps.

The first batch used the controls build above, a hit at (1029,439)
and the pointer on the HUD. The retry set
`SNAPTRAY_SCROLL_TEST_PARK=title` and `SNAPTRAY_SCROLL_TEST_X=1272`
(1100 for Python, NumPy and the text selection on Chrome Developers).
The test moves the pointer off the link before discovery. The app
does not move it. A hover can change link pixels or open a temporary
status window at the lower edge. Retain both refusal and preview
outcomes. Go scrolled to its endpoint in a single step. The original
test timed out waiting for Finish after automatic finalization.
Both repeats matched, including a fixed footer of 73 px.

* Playwright's 960 px article was already visible in a maximized
  Guest. Both attempts refused the first join. At (0,0,2560,900)
  both browsers matched the visible native renderer and UIA exactly.
  Limit the crop to an interior, retained article. Both results
  measured 959 × 960 px after two joins. Count the alternate window
  separately from maximized success.
* The Chrome Developers selection at x=1272 landed on a Save button.
  A 64 × 22 tooltip survived in the first outgoing rows of the
  Chrome PNG. Both independent desktop starts disagreed. This is a
  failed output. The new check refuses a button in the original
  document hit path before input. Use `SNAPTRAY_SCROLL_TEST_STOP=button`
  to check the refusal, then select body text instead. Do not apply
  this check to new rows moving under the original hit.
* Fresh 300 px wheel series matched the original Chrome Git and
  GNU PNGs. The same Guest after Home disagreed by one green level
  at isolated pixels. Keep both comparisons. The first Edge GNU
  launch had no page title and received no input. The original Edge
  PNG differed by one green level at (1339,542) after Home and against
  both new 300 px sequences. The second PNG differed at (1599,6385)
  against both 300 px sequences but matched the first Guest's 400 px
  sequence. The discrepancy across samples remains unresolved.
* On NumPy, wheel frame 3 differed at (43,2676) through (105,2691)
  on both browsers. A 360 px fixed UIA sequence stopped short of the
  exported bottom on both. Chrome's 450 px reference repeated position
  34650 on input 78. Independent 410 px Chrome and 450 px Edge series
  matched all 41,632 rows, including the final article row. Both ran
  92 joins in a single capture. The Edge Wikipedia repeat matched
  after an earlier refusal during a pulsing indicator.

The Chrome retries through NumPy used SHA-256
`4900eea2d74972809ce8d5a2ff851fa697eeec9498398297472164d6da0bd955`.
The Edge retries and the later button and text checks used
`79fadc7879a72257b2a148e57afd5bddcf1217811a17269fdf709f5f2767837f`.
In the [100% log](scroll-windows-100.csv), revision means the first
eight digits of the executable hash. A second row for the same PNG
records a separate comparison. Each browser had a matching export
for 19 of 20 sites maximized and one in the shorter window. The seven
Chrome document results were full. The seven Edge documents were
partial. All 13 article results per browser were partial. Keep the
pre-fix tooltip failure and the alternative comparisons above in the
denominator when reviewing reliability.

| Matching 100% runs | Joins | Runs with ten equal shifts | SD px | Strict p95 ms | Confirmed p95 ms |
|---|---:|---:|---:|---:|---:|
| Chrome | 305 | 10 | 0 | 142–222 | 337–417 |
| Edge | 306 | 10 | 0 | 95–226 | 298–451 |

### Windows controls at 125%

Repeat the [numbered document checks](#windows-controls-at-100) at
native 120 DPI, work area 2560 × 1380. Use the `120-` prefix instead
of `96-`. Each numbered row occupies 40 px and each fixed bar 60 px.
Add a separate End sample with `&reference` for both browsers, including
for the fixed footer. Save that desktop as `extended.png` beside the
wheel frames. This leaves a 20 px strip of white below the whole
last row or footer. Compare the full overlap outside the corner
masks. The Debug binary for these documents had SHA-256
`d45b3e9c5d5f21591de4fa4e08b0b2ce976dd38d33e093b63a4ddee8bc54cc98`.

Chrome's renderer began at y=108. UIA measured y=109 through 1380
inclusive. The desktop ended at 1379. Edge's renderer and UIA
agreed at (5,100,2550,1275). Its first three rows, left three
columns and last row included frame color. On the first article
desktop, only 213 of the 1246 tested interior pixels in the third
column differed from the row background. A sample at mid-height
would have missed it. Exclude all three columns before scrolling.
Keep the two 10 × 10 transparent corner masks. This excludes more
than 2 DIP on the top and left. All eight results were partial, with
the bottom warning. The padded references confirmed one missing
bottom row in every case.

| Browser | Crop x,y,w,h | Plain / fixed height px | Plain shifts px | Header down, up and footer shifts px | Strict / confirmed p95 ms |
|---|---|---|---|---|---|
| Chrome | 0,109,2541,1271 | 2399 / 2459 | 315,475,338 | 315,450,423 | 176–189 / 349–381 |
| Edge | 8,103,2528,1271 | 2396 / 2456 | 310,460,355 | 310,450,425 | 173–212 / 360–384 |

Before that change, the `79fadc78` binary passed four conversation
comparisons at (50,30,1400,875). Chrome selected (234,204,931,525)
and Edge (239,195,931,525). All four full 931 × 3200 images matched.
Steps were 130, 13 × 195, 10 px with SD 0, strict p95 162–175 ms and
confirmed p95 345–363 ms. The two maximized `?mode=button` trials
at (604,439) logical refused before the first frame as expected.

### Windows public pages at 125%

Repeat the [100% method](#windows-public-pages-at-100) on the
[120 DPI desktop](#windows-controls-at-125), always maximized.
Use `SNAPTRAY_SCROLL_TEST_PARK=title` with x=1018 logical (880 for
Python, Linux kernel, Chrome Developers and NumPy), y=439.
The wheel series used 500 px shifts, or 375 px for MDN, Git, GNU,
Qt, Chrome Developers, Playwright, GitHub Docs and NumPy. Go's
stationary footer measured 90 px. Playwright needed one join in
both browsers. The controller floors ordinary requests to multiples
of 5 px. Rounded full-width Edge steps use 10 px bands. Actual
endpoint travel can be shorter.

The initial Chrome run used the `d45b3e9c` controls binary. It
matched 15 sites directly. Keep all five exceptions.

* Python and Linux kernel included the same physical column in the
  navigation and the main rectangle. On Python the gray divider
  occupied x=457, with white main padding starting at 458. The first
  attempts refused their first document join. Only exclude a shared
  column before input if the navigation runs the full height of the
  visible main. Retain and recheck both UIA elements.
* Chrome Developers added content during scrolling. At step 25 both
  article and enclosing main had grown by 100 px and moved by 9620 px.
  The scroll range had grown by 101 px. The first attempt stopped with
  a partial preview after 24 joins. At 125% require two retained nested
  rectangles to corroborate a one-pixel difference in reported growth.
  Keep the half-pixel motion tolerance, exact RGB comparison and
  unchanged horizontal bounds. A disagreement between the rectangles
  still stops the run.
* On MDN, Home painted a divider one row lower than on first load,
  across the top of the column. Both browsers exhibited the change.
  On NumPy, Chrome's wheel frame 5 differed at (54,3343) through
  (131,3363). Preserve these comparisons separately.

The Edge batch and subsequent Chrome application runs used SHA-256
`fd849e8de05f8769ad9ee613f1fe45e06c94168e86668a9fa89ad954c7d0e6e8`.
Both browsers matched fresh 375 px MDN wheel series without pressing
Home. The original Chrome NumPy PNG matched a separate Guest at
independent 425 px UIA intervals. Edge matched the 375 px wheel
series. Chrome took 123 joins for 51,973 rows and Edge took 122
for 51,971 rows. Both stopped inside the article in one invocation.
Both browsers also matched the separate wheel sequence through
34 joins on Chrome Developers. Python and Linux kernel matched on
the first Edge trial and on the Chrome rerun.

In the [125% log](scroll-windows-125.csv) each reference has a separate
row, with the executable hash prefix under revision. Across the first
20 application attempts per browser, 15 Chrome and 19 Edge results
matched directly. After the three Chrome reruns and three independent
reference repeats, all 20 sites per browser had matching results in
maximized windows. All are partial, seven document endpoints and
13 retained article limits per browser. No wrong target, false full
label or incorrect endpoint was observed in the 40 matching runs.

| Matching 125% runs | Joins | Runs with ten equal shifts | SD px | Strict p95 ms | Confirmed p95 ms |
|---|---:|---:|---:|---:|---:|
| Chrome | 412 | 10 | 0 | 124–223 | 326–435 |
| Edge | 414 | 11 | 0 | 128–222 | 282–450 |

Example checks for the two lower scales, with the [checker](../../../tests/ScrollCapture/verify_windows_public.py)
and Python with Pillow 10 or later installed.

```bat
set "D=build\matrix-265"
set "CHECK=tests\ScrollCapture\verify_windows_public.py"
python %CHECK% --automatic %D%\site07.chrome.96.fix.paired --reference %D%\site07.chrome.96.fix.paired.home --column 0 87 2545 1392 --scale 100 --wheel-shift 400 --full --footer 73
python %CHECK% --automatic %D%\site13.edge.96.shorter.paired --reference %D%\site13.edge.96.shorter.paired.home --column 778 156 1737 888 --scale 100 --window-height 900 --body-bottom 1116 --wheel-shift 300
python %CHECK% --automatic %D%\site19.chrome.120.slow.paired --reference %D%\site19.chrome.120.cross.independent.ref --column 850 262 1791 1380 --scale 125 --offset-step 425 --body-bottom 52237
python %CHECK% --automatic %D%\site07.edge.120.paired --reference %D%\site07.edge.120.paired.home --column 8 103 2536 1374 --scale 125 --wheel-shift 500 --rounded --footer 90
```

### Windows interruption and 200% checks

Repeat the [live controls](#windows-live-rerun-after-540) on `fd849e8d`
at 96 and 120 DPI with Chrome and Edge. Use the original hit at
(604,439), `SNAPTRAY_SCROLL_TEST_PARK=1` and the same tray harness.
All 20 trials passed. The evidence keys below are relative to
`build/matrix-265/<dpi>-<browser>-`. No PNG was exported.

| Key | Mode / STOP | Four results per row |
|---|---|---|
| cover | inner / cover | An interior 32 × 32 obstruction after the first join stopped capture. The preview retained 525 rows at 100% or 655 at 125%. |
| focus | inner / focus | The test confirmed a foreground change outside the pane. Same partial previews with an interruption warning. |
| cancel | inner / cancel | Cancelled after the first join. No result. |
| max-change | change / reject | Changed header rejected after input, no accepted join. |
| max-drift | drift / reject | Sidebar movement rejected after input, no accepted join. |

At native 192 DPI, work area 2560 × 1344, repeat only the maximized
article with 64 px rows and ten 240-unit downward wheel samples
in separate Guests. Use the document checker with `--scale 200`
and add `--chrome maximized` for Chrome. The reference keys end
in `.b.measure`. Both browsers needed five UIA queries.

| Key | Visible crop x,y,w,h | Shifts px | Strict / confirmed p95 ms | Qt ms | Outcome |
|---|---|---|---|---:|---|
| 192-chrome-max-article.b | 0,174,2530,1170 | 292, 5 × 438, 188 | 167 / 356 | 16996 | Full 2530 × 3840, exact |
| 192-edge-max-article.b | 8,160,2514,1175 | 284, 5 × 428, 240 | 183 / 372 | 17061 | Partial 2514 × 3839, omitted one visible row |
| 192-edge-max-article.c | 8,160,2514,1176 | 272, 5 × 416, 312 | 156 / 342 | 15796 | Partial 2514 × 3840, exact outside both 16 × 16 corner masks |

The first two runs used `fd849e8d`. Edge's UIA document and renderer
both measured (8,160,2544,1176). The repeat used SHA-256
`2de800bec34424d316455ca0518831e815333b8c912536f413625efb603e5beb`
with the integral frame rule enabled for that verified geometry.
Windows was restored to 144 DPI after testing. Mixed-DPI and
negative-origin safety checks still need a second display.

At `d81f5513` the Windows affected-test preview selected App, Docs,
RegionSelector and ScrollCapture. After restoring 150%,
`scripts\run-tests.bat ScrollCapture App RegionSelector Docs` passed
44/44 in 224.12 s. With the Qt bin directory first on PATH,
`ctest --test-dir build -R ScrollCapture --output-on-failure` passed
9/9 in 15.27 s. These test selections overlap. The full suite was
not run. The live evidence above spans multiple builds, with targeted
repeats after each fix.

### Windows public pages at 150%

2026-12-27, Windows 11 build 26300, Qt 6.12.0 MSVC Debug, one
2560 × 1440 display, 2560 × 1368 work area, default zoom, classic right
scrollbar, medium integrity, wheel routing 2 and three lines per notch.
Use the [20 URLs](#twenty-site-cdp-trial) in order, numbered 00–19.
These are native app trials without CDP, preload or a probe schema.
The [tray harness](#windows-application-evidence) triggers the actual
action, selects (604,439) logical, parks the pointer on the HUD, saves
the PNG, compares every saved byte and pins the result. Leave the
clipboard opt-in unset. No Finish click.

**Method.** Run each site in a separate maximized Guest. Save the desktop
before selection and after dismissal. Keep the first-image check separate
from a comparison after Home. Scroll the original UIA element using
SetPercent from the current position. The first request is 25% of the
body, later requests 37.5% excluding fixed bands, rounded down to a
multiple of three physical pixels. Poll every 80 ms and require 150 ms of
stable pixels. Preserve raw frames and both desktop endpoints locally.

In another Guest record the desktop and UIA landmarks at the top.
Collect downward wheel frames at 240 units (300 px) per input, parking
the pointer outside the document after each wheel event. Save a repeat
at the bottom and a separate End sample. Measure displacements from
unique desktop overlaps. Compare the PNG against all accepted frames,
both live endpoints and every independently visible row through the
export. Check alpha and RGB under any corner masks. An article limit
is the last reachable row inside the retained body. A document endpoint
can still have a clipped last row or masked corners. Neither qualifies
as full coverage.

The [run table](scroll-windows-public.csv) separates the baseline, fixes,
candidate and extra controls. Run and reference keys map to
`build/matrix-265/site<key>` unless a path under `build/` is given.
An empty timing or size means the sample or export was unavailable.
Fractions and viewport ratios are on a 0–1 scale, from the first and
last accepted positions. Mozilla reports positions relative to main.
The capture still checks displacement against the native document.
For a repeated shift, `10x462` means ten joins of 462 physical pixels.
The SD uses the first ten steps after the initial short step and excludes
the terminal step. Timings include neither the independent reference
run nor the browser launch.

For an uninterrupted run set `SNAPTRAY_SCROLL_TEST_STOP=public`,
`SNAPTRAY_SCROLL_TEST_PARK=1` and the Guest PID and evidence directory
as in the [live command](#windows-application-evidence). Keep the desktop
samples in the corresponding directories. Examples using the
[Pillow checker](../../../tests/ScrollCapture/verify_windows_public.py)
from the repository root follow.

```bat
set "D=build\matrix-265"
set "CHECK=tests\ScrollCapture\verify_windows_public.py"
python %CHECK% --automatic %D%\site07.f --reference %D%\site07.c.ref2 --column 0 131 2538 1368 --footer 108
python %CHECK% --automatic %D%\site12.f --reference %D%\site12.c.ref --column 567 396 1971 1368 --body-bottom 17408
python %CHECK% --automatic %D%\site19.d.parts --reference %D%\site19.ref.independent2 --column 765 315 1893 1368 --offset-step 360 --step-limit 128
python %CHECK% --automatic %D%\site19.d.parts.continued --reference %D%\site19.d.resume.ref450 --column 765 322 1893 1368 --wheel-shift 450 --body-bottom 12455
```

**Chrome 159.0.8154.113 baseline.** At `8a8f3ff9`, 15 of 20 runs saved
PNGs. Wikipedia changed before input in a 54 × 54 box. MDN and IETF
lost their column checks after eight and one joins. Chrome Developers
grew by 12 px during step 12. NumPy reached the 128-step limit. The
last four had partial previews. The old uninterrupted test rejected
their notices before saving. Preserve the separate
[Git reference disagreement](#chrome-article-limits-at-150).

Nine Chrome reference attempts stopped on an obscured desktop.
Python had 46 wheel samples. The other eight had none. The replacement
series carry the `.ref2` suffix. No app output was judged against an
incomplete reference.

**Historical follow-up.** That build allowed the first frame to settle
again after a repaint. The current controller rejects a changed seed before
input because a delayed tooltip can leave the overlap on the first step. MDN's last
step was 15 px. Its two-rail check still requires the full UIA rectangle,
three rows taller than the exported crop. IETF's short navigation left
the screen at the same position relative to main. Chrome Developers'
document and article both grew by 168 px. Its article top moved by
16,038 px, matching the native document offset. The 17,010-row result
matched the independent desktop sequence, leaving two rows in the
article. Keep the raw offset, exact overlap, direction, unchanged
viewport and retained article checks on every supported change.

**Chrome candidate.** All 20 URLs used the same Debug executable at
`42d561bc` (SHA-256
`63bd28607d9da6cb6cfd76fd6cbf510deac07cd9297bcd6f35796d57105a8a41`).
The 21 PNGs include one manual continuation, with 535 accepted joins.
The 13 runs with ten equal requests after the first step had sample
SD 0 px. The other eight ended too soon for that measurement. Per-run
strict p95 was 111–231 ms and confirmation p95 was 306–442 ms. The
Qt tests took 615.711 s in total, including raw evidence and export.
Seven document captures reached the bottom. Twelve other pages stopped
at the retained body limit. NumPy required two invocations. All results
were marked partial. No full-page claims were tested by this batch.

- MDN had five changed pixels between the desktop before selection
  and the first accepted frame in `02.b`. Keep that failed check.
  The warm repeat `02.d.warm` matched both desktop series.
- Git's pixel at (363,12817) varied across profiles with either driver.
  The 130 variant in `06.c` matched both new wheel series. The 129
  variant in `06.f` matched the earlier separate series, but differed
  from the new series. In the extra `06.confirm.paired` control both
  app frames and the PNG had red 129. All four covering wheel frames
  after Home had 130. That comparison remains a failure.
- On GitHub Docs, embedded images differed between Guest profiles.
  The application run `16.f.paired` matched the full independent
  wheel sequence from Home in the same Guest. This checks the visible
  source, without establishing reproducibility across page loads.
- NumPy reached the 128-step limit at offset 50,172 px. A fresh
  selection there originally included a 96 px banner and nine more
  rows of shadow. It rejected the first join. On the repeat, the
  original article, banner and separate right rail gave a start at
  y=322 before input. Both the banner and rail must stay in place.
  The first 51,225-row PNG and the next 12,131-row PNG shared 1,046
  identical rows. Together they cover 62,310 distinct rows, ending
  two rows before the article boundary. The first matched a separate
  Guest driven by fixed 360 px UIA offsets, checking both its native
  readbacks and unique desktop overlaps. The 300 px and 450 px wheel
  series disagreed internally around row 4009. The 300 px series also
  disagreed around row 6140. Keep these failed wheel comparisons.
  The second run matched a
  different Guest placed at the same offset, then driven by 450 px
  wheel inputs. This is a manual restart at the retained position.
  A single 1128 × 62310 image exceeds the existing 64 Mi-pixel limit.
  Keep the stop warning and both limits for this trial.

**Edge 159.0.4402.78.** The same 20 URLs use separate desktop measurements.
Three initial Guest windows (Mozilla, Wikipedia and Python) were missed
by the reference launcher. No input was sent. Repeat with the window
handle and process ID checked together. Use the [measured frame](#edge-rounded-documents-at-150)
only when the maximized renderer is a visible child of the same process
and agrees with the UIA rectangle at attachment and on every position
check. A full-width reading selection still has to clear the blended
left column. IETF and Mozilla begin below the top corner, so only the
lower left corner has a 12 × 12 mask. Go's stationary footer measures
109 px on Edge and 108 px on Chrome. Git's initial hit remains in the
gutter between the rail and its sibling. Both a fresh Guest and the
post-Home wheel series in the same Guest matched the 15,780-row output.

The first Edge build on `42d561bc` (SHA-256
`d8401b5659377f713ac72259d4926f7423809ba2c8703ccafa3a291967dea2ac`)
saved segments on 18 of 20 sites. Keep the following cases separate.

- Wikipedia timed out before any movement in `01.e`. Desktop samples
  120 ms apart showed the watchlist icon pulsing in a 54 × 54 box.
  The repeat matched the original independent series. No animation
  was disabled and the 2.4 s arming deadline stayed in force.
- Apple stopped after two joins in both `15.e` and `15.e.retry`.
  The third step moved 456 px as requested. At cumulative offset 1215,
  four pixels near an illustration differed by one per RGB channel.
  Both rejected frames were identical. A separate UIA scan reproduced
  the difference against the 1200 px wheel sample at offsets 1215
  and 1224. It matched at 1209, 1212, 1218 and 1221.
- GitHub Docs matched the same-Guest Home series. The fresh Guest
  differed in an embedded image starting at output row 4186.
- NumPy's two exports share 1051 identical rows, covering all 62,312
  article rows. The first 51,614 rows match a separate Guest with
  360 px UIA requests and independent overlap checks. Two earlier
  reference runs read the prior offset on requests 50 and 72.
  Discard both incomplete series. The successful run reacquired the
  document for every absolute request. The second 11,749 rows match
  a 450 px wheel series starting at offset 50,556 in another Guest.

**Rounded document rerun.** For confirmed maximized Edge frames at
150% with both left corners, round nonterminal document requests down
to whole corner bands (12 px). The first move on this display is
300 px instead of 303. The next two moves on Apple reach 756 and
1212 px. This changes where the browser paints each frame. It cannot
guarantee stable rasterization, as the 1224 px control shows. Keep all
pixel, position and terminal checks. The smaller article quantum is
unchanged. Repeat all seven affected documents, including Go's fixed
footer. The rerun executable has SHA-256
`c78e37246650ce1fbd2d4b80d63f9dcda20ba941b05d1d88bea394ca3915a2ed`.

All seven reruns at `8dbffc79` passed. Count these once alongside
the 13 unaffected sites from the preceding build, using the repeat
for Wikipedia. Edge had 537 joins in 21 partial PNGs, SD 0 px in
13 eligible runs, strict p95 161–230 ms and confirmed p95 345–421 ms.
Total Qt time was 610.014 s. Deliberately changing a single pixel
in memory at the top, the first unmasked corner row, the fixed footer
or under a transparent mask failed the checker in all five controls.

| Windows 150% outcome | Chrome | Edge |
|---|---:|---:|
| Distinct sites in the candidate batch | 20 | 20 |
| Visible document to bottom, partial | 7 | 7 |
| Article limit in one capture, partial | 12 | 12 |
| Manual restart needed, two partial exports | 1 | 1 |
| Verified as full scroll range | 0 | 0 |
| Wrong target or false full claim observed | 0 | 0 |

All 42 PNGs have a matching independent sequence under the qualifications
above. The earlier failures and alternate references remain in the
record. These counts measure segment delivery at one display scale.
They do not establish whole-page support or usage-weighted coverage.

```bat
python %CHECK% --automatic %D%\site14.e --reference %D%\site14.e.ref2 --column 7 270 2532 1362 --rounded --body-bottom 10178
python %CHECK% --automatic %D%\site07.e --reference %D%\site07.e.ref --column 7 121 2532 1362 --rounded --footer 109
python %CHECK% --automatic %D%\site02.e.warm --reference %D%\site02.e.ref --column 693 403 1893 1360 --body-bottom 4109
python %CHECK% --automatic %D%\site15.g --reference %D%\site15.e.ref --column 7 121 2532 1362 --rounded
python %CHECK% --automatic %D%\site19.e.parts --reference %D%\site19.e.absolute.ref --column 765 304 1893 1362 --offset-step 360 --step-limit 128
python %CHECK% --automatic %D%\site19.e.parts.continued --reference %D%\site19.e.resume.ref450 --column 765 311 1893 1362 --wheel-shift 450 --body-bottom 12060
```

### Windows conversation and sidebar controls at 150%

Use the [public trial environment and command](#windows-public-pages-at-150)
with the Debug binary from `8dbffc79` and the updated
[numbered fixture](../../../tests/ScrollCapture/fixtures/windows-article.html).
The conversation uses `?mode=conversation` in a restored Guest at
(60,36,1680,1050) physical x,y,width,height. Keep the click at (604,439)
logical and set `SNAPTRAY_SCROLL_TEST_FULL=1`. The first run starts at
message 1 without a UIA preflight. After delivery take 11 wheel samples
of 240 units upward, 650 ms apart. In a second Guest scroll down with
the opposite wheel inputs, inspect UIA and set `SNAPTRAY_SCROLL_TEST_UP=1`.
The outer numbered article below the log stayed put. Both directions
matched every pixel of the independent 80-message reference, including
the ends of alternating left and right messages.

All four runs selected level 2, view ratio 0.1640625 and position
0 ↔ 100%. Each sequence was 156, 13 × 234, 12 physical pixels, SD 0.
Chrome captured (281,245,1117,630) and Edge (287,234,1117,630).
The two maximized controls use `?mode=sidebar` and `?mode=grow`.
Both have a fixed 200 CSS px sidebar and start with 60 rows. The latter
appends ten rows on the first scroll. The retained article and document
grew by exactly 480 px. Chrome's (300,131,2238,1237) crop stopped two
rows short. Edge's (306,121,2226,1241) reached the bottom with one
blended top row excluded. Both controls kept the partial label.

| Key under `build/matrix-265` | UIA queries | Shifts px | Strict / confirmed p95 ms | Qt ms | Verified PNG |
|---|---:|---|---:|---:|---|
| chrome-chat | 5 | Down ×15 | 174 / 367 | 14062 | Full 1117 × 3840 |
| chrome-chatup.warm | 5 | Up ×15 | 148 / 350 | 13501 | Full 1117 × 3840 |
| edge-chat | 5 | Down ×15 | 168 / 367 | 13888 | Full 1117 × 3840 |
| edge-chatup.warm | 4 | Up ×15 | 178 / 366 | 13391 | Full 1117 × 3840 |
| site20.chrome.cold | 5 | 309, 2 × 462, 408 | 162 / 384 | 13690 | Partial 2238 × 2878 |
| site21.chrome.cold | 4 | 309, 3 × 462, 426 | 182 / 357 | 14401 | Partial 2238 × 3358 |
| site20.edge.cold | 5 | 309, 2 × 465, 399 | 173 / 373 | 12892 | Partial 2226 × 2879 |
| site21.edge.cold | 4 | 309, 3 × 465, 414 | 176 / 363 | 13561 | Partial 2226 × 3359 |

```bat
set "D=build\matrix-265"
set "CHECK=tests\ScrollCapture\verify_windows_public.py"
python tests/ScrollCapture/verify_windows_inner.py --conversation %D%\chrome-chatup.warm %D%\chrome-chat
python tests/ScrollCapture/verify_windows_inner.py --conversation %D%\edge-chatup.warm %D%\edge-chat
python %CHECK% --automatic %D%\site20.chrome.cold --reference %D%\site20.chrome.ref --column 300 131 2538 1368 --body-bottom 3011
python %CHECK% --automatic %D%\site21.chrome.cold --reference %D%\site21.chrome.ref --column 300 131 2538 1368 --body-bottom 3491
python %CHECK% --automatic %D%\site20.edge.cold --reference %D%\site20.edge.ref --column 306 121 2532 1362
python %CHECK% --automatic %D%\site21.edge.cold --reference %D%\site21.edge.ref --column 306 121 2532 1362
```

### Chrome article limits at 150%

2026-12-27, working tree on `a1371c20`. Use the same Windows 11
build 26300, Chrome 159.0.8154.113, Qt 6.12.0 MSVC Debug, maximized
Guest, 150% desktop, default zoom, right scrollbar, original hit and
[desktop comparison](#chrome-reading-columns-at-150). No CDP or probe
schema. These are the other three sites from the
[13 earlier refusals](#chrome-public-page-refusals-at-150).

**Selection.** Git exposed no main or article. The hit at (906,659)
was in the gap between a complementary rail ending at x=891 and its
only sibling beginning at x=921. Keep the gap, use the shared group's
right edge and recheck both elements. Playwright's article ended
before the document. Clamp every request to the remaining body travel
in whole DIP and pixel steps. At 150% one step unit is 3 px. Finish
when less than one unit remains. Never assert a document endpoint.
Mozilla had full-width navigation above main. Its first heading began
at y=311 but the heading text extended up to y=281. Bind the earlier
edge before the first input. Keep the first-step overlap checks.

**Automatic stops.** The last three application runs used no Finish
click. Each reached the final representable step, retained the clipping
warning and reported `Stopped early`. Coordinates are physical, right
and bottom exclusive. All crops end at desktop y=1368. Remaining rows
refer only to the selected body. These images exclude other content.

| Site and local run | Left, top, right | Initial body bottom | Input shifts in px | PNG px | Remaining rows |
|---|---|---:|---|---|---:|
| Git `06.auto.cold` | 891, 248, 1974 | 16028 | 279, 34 × 420, 99 | 1083 × 15778 | 2 |
| Playwright `13.auto.cold` | 528, 245, 1965 | 1684 | 279, 36 | 1437 × 1438 | 1 |
| Mozilla `14.long.auto.b` | 0, 281, 2538 | 10189 | 270, 21 × 405, 45 | 2538 × 9907 | 1 |

**Reference results.** The earlier Git and Mozilla runs ended on
request after 11 joins. Their 5599 and 5407 row PNGs passed the
independent 300 px wheel comparison. Playwright stopped automatically
after two joins and passed. Its two subsequent exports were identical.
Git and Playwright also ran without preloading the accessibility tree.
Their cold exports matched the preceding automatic exports byte for byte.

Git's longer PNG differed from both 49-step wheel series at exactly
one zero-based pixel (363,12817). The app recorded RGB (130,132,96)
in both overlapping frames. Both wheel series gave (129,132,96).
A fresh Guest jumping directly into this region also gave 129 at
offset 12039. A separate UIA driver without SnapTray advanced from the
top using the table's step schedule, reading back each offset. It gave
130 at offsets 12039 and 12459. All 37 independent desktop frames,
overlaps and the reassembled PNG matched exactly on that path. Retain
the different-step failure. No color tolerance or mask was applied.

The first automatic Mozilla run stopped after 19 joins. On step 20
the document grew by four physical pixels while the body moved 405 px.
An independent Guest showed the footer changing height, main staying
9974 px tall and the rejected frame matching the wheel reference.
The revised backend uses the selected main's extent for verification
on this layout. Its size and horizontal position must stay fixed and
its movement must agree with the native document offset within half
a pixel. Input still uses the actual document range. The repeat passed
both the Home and separate first-load 30-step wheel comparisons.

Across nine application trials there were eight saved results and one
interrupted Mozilla trial with a partial preview. No pre-input stops,
wrong targets or false document endpoints were observed. Keep the
same-step result separate from different-step verification. Across the
three batches all 13 earlier refusals have at least one independently
checked segment. This does not measure whole-page coverage.

**Reproduction.** Follow the [reading-column setup](#chrome-reading-columns-at-150)
and [Windows harness](#windows-application-evidence) with a new evidence
directory per attempt. Keep the raw accepted frames, desktop endpoints,
preview and PNG. Poll at 80 ms and require 150 ms stable pixels. In a
separate Guest save the top desktop and three 300 px wheel frames for
each site. In the longer series save `start.png` and `wheel0.png`
onward (49, 3 and 30 steps respectively). For the Git replay save
`start.png` and `check0.png` through `check35.png` from the desktop,
after independent UIA SetPercent requests at the offsets above.

```bat
set "SNAPTRAY_SCROLL_TEST_PARK=1"
set "SNAPTRAY_SCROLL_TEST_STOP=article-limit"
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive
set "D=build\remaining-265"
set "R=build\scroll-research-265"
set "V=tests\ScrollCapture\verify_windows_public.py"
python %V% %D%\site06.long --reference %R%\site06 --column 891 248 1974 1368
python %V% %D%\site06.auto.cold --reference %R%\site06 --column 891 248 1974 1368 --body-bottom 16028 --uia-replay %D%\site06.replay
python %V% %D%\site13.long.auto --reference %R%\site13 --column 528 245 1965 1368 --body-bottom 1684
python %V% %D%\site14.long.auto.b --reference %R%\site14 --column 0 281 2538 1368 --body-bottom 10189 --column-series %D%\site14.long.ref
```

To reproduce the Git discrepancy replace `--uia-replay %D%\site06.replay`
with `--column-series %D%\site06.long.ref`. The checker must reject it.
It also rejected an incorrect Playwright body bottom of 1687.
`scripts\run-tests.bat ScrollCapture App RegionSelector` passed 42/42.
With Qt bin first on PATH, `ctest --test-dir build -R ScrollCapture --output-on-failure`
passed 9/9 overlapping tests. Live trials were separate.

### Chrome reading columns at 150%

2026-12-27, working tree on `87f3f0f8`. Windows 11 build 26300,
Chrome 159.0.8154.113, Qt 6.12.0 MSVC Debug. Eight of the eleven
[remaining refusals](#chrome-public-page-refusals-at-150), selected
after independent UIA and wheel measurements. Same maximized Guest
environment, zoom, scrollbar and desktop. No probe schema or CDP.

When the existing flanking-pane check finds no column, maximized
Chrome with a verified renderer can use a unique article or main
at the hit. Require evidence of side navigation. A short table of
contents inside main can delimit the right side. Keep the selected
rectangle fixed and recheck the retained elements, original scroll
target and position at each step. A column never qualifies for full
viewport coverage. The bottom clipping warning remains visible.

**First pass.** All eight cold runs exported after two joins with
`SNAPTRAY_SCROLL_TEST_STOP=classify`. Seven passed all desktop comparisons. On Wikipedia
the pre-selection desktop differed from the first accepted frame in
a 34 × 34 box. Its accepted frames and PNG matched the separate
profile and the wheel series from Home. Keep the pre-selection
discrepancy. The subsequent revision retains the original border
reserve for legacy columns and rejects ambiguous or moving contents
boundaries.

**Longer runs.** Use UIA SetPercent on the original document, a quarter
of the selected height for the first step and 37.5% thereafter, rounded
down to the shared physical and logical pixel grid. Use the standard
80 ms poll and 150 ms stability requirement. Stop after asking for ten
joins (seven for the shorter Rust page). One input can already be in
flight. Save every accepted frame, the preview and the actual PNG with
the application harness. Record landmarks before starting these runs.
The table gives physical screen coordinates. Every lower edge is 1368
exclusive. These are segments of the chosen body only.

| Site | Left, top, right | First / later step | Joins | PNG px |
|---|---|---|---:|---|
| Wikipedia 01 | 558, 266, 2016 | 273 / 411 | 11 | 1458 × 5485 |
| Python 04 | 549, 235, 1778 | 282 / 423 | 11 | 1229 × 5645 |
| Rust 05 | 706, 297, 1832 | 267 / 399 | 8 | 1126 × 4131 |
| Linux kernel 10 | 375, 161, 2523 | 300 / 450 | 11 | 2148 × 6007 |
| Qt 11 | 480, 462, 1948 | 225 / 339 | 11 | 1468 × 4521 |
| Chrome Developers 12 | 567, 396, 1971 | 243 / 363 | 11 | 1404 × 4845 |
| GitHub Docs 16 | 489, 294, 2086 | 267 / 402 | 11 | 1597 × 5361 |
| NumPy 19 | 765, 315, 1893 | 261 / 393 | 11 | 1128 × 5244 |

In the first eight long runs five passed all comparisons. Wikipedia
again changed before selection in a 28 × 28 box. A desktop occlusion
interrupted the independent Rust sample after only two wheel steps.
Qt's sample stopped after 13 wheel steps, enough to cover the entire
export. NumPy's wheel samples differed at the right edge of code blocks
starting at wheel10. Keep these attempts separate from the repeats.

For the repeats (`.long.b`), start from a stable desktop and move the
pointer away 50 ms after each reference input. Allow 1050 ms to settle
and wait for any occlusion to clear. Rust and NumPy now passed. On
Wikipedia the first desktop matched, but a 26 × 26 box changed on Home.
All three repeat PNGs were byte-identical to their first long runs.
Wikipedia `.long.c` waited another ten seconds and required two equal
desktop shots one second apart at Home. Its Home comparison still
failed in an 18 × 18 box. A fresh Guest without SnapTray or Home
independently captured the first desktop and 17 wheel steps. That
series matched the initial desktop, all accepted frames, final desktop
and entire PNG of `.long.c`. All three Wikipedia PNGs were identical.

**Result.** Twelve long application trials exported, with zero wrong
targets, false endpoints or pre-input stops observed. Seven trials
passed the Home comparison, one passed the independent first-load
comparison only and four lacked a passing full reference in that run.
The eight selected exports cover 85 joins with no incorrect pixels
observed within the selected rectangles. Use `.long.c` for Wikipedia,
`.long.b` for Rust and NumPy and `.long` for the others. These
selected results do not measure general site coverage or certify
an entire article. Keep the original 20-site denominator separate.
The Go and GNU controls retained the 2538 px document width. Their
1969 and 2008 row exports passed the original independent wheel
references, including Go's 108 px stationary footer.

`scripts\run-tests.bat ScrollCapture App RegionSelector` passed 42/42.
With Qt bin first on PATH, `ctest --test-dir build -R ScrollCapture --output-on-failure`
passed 9/9 overlapping tests. Neither command visits the websites.

**Reproduction.** Use the [Windows harness](#windows-application-evidence)
with a fresh Guest per site. Start at the top, point (906,659) in
physical pixels. The harness parks the pointer on the HUD after
attachment. The app never moves it. In a separate Guest record
`frame0.png` through `frame3.png` at the top and after each of three
240-unit downward wheel inputs. Record the UIA bounds before input.
For the application run, save the entire 2560 × 1368 desktop before
selection (`start.png`), after dismissal (`end.png`) and after Home
(`home.png`). From Home save `wheel0.png` onward at 300 px intervals
until the reference covers the output. Move the pointer away from the
page before each screenshot.

```bat
set "SNAPTRAY_SCROLL_TEST_PARK=1"
set "SNAPTRAY_SCROLL_TEST_STOP=column"
set "SNAPTRAY_SCROLL_TEST_JOINS=10"
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive
python tests\ScrollCapture\verify_windows_public.py build\columns-265\site04.long --reference build\scroll-research-265\site04 --column 549 235 1778 1368
python tests\ScrollCapture\verify_windows_public.py build\columns-265\site01.long.c --reference build\scroll-research-265\site01 --column 558 266 2016 1368 --column-series build\columns-265\site01.long.reference
```

The [checker](../../../tests/ScrollCapture/verify_windows_public.py)
uses independently measured screen edges, exclusive right and bottom.
It requires an unambiguous exact overlap for every wheel step. Compare
the separate profile's four frames, every accepted frame, the desktop
end and every exported pixel against the wheel reference. Eight
single-pixel changes to the Python sample were each rejected in memory
(start, Home, two wheel frames, separate profile, end, accepted frame
and PNG).

### Chrome public-page refusals at 150%

2026-12-27 on `d268ae1d` with test instrumentation. Revisit the 13
[earlier refusals](#public-page-smoke-test), using the same site numbers
(zero-based), Chrome 159.0.8154.113 and the [post-#540 Windows setup](#windows-live-rerun-after-540).
Fresh maximized Guest per URL, default zoom and right scrollbar. No CDP
or preload. The document crop was (0,131,2538,1237) physical pixels on
the 2560 × 1368 work area. All 13 selected runs started at UIA 0%.
The first step was 309 px. The old 462 px first step and 2537 px width
belong to the earlier sample.

**Decision.** Keep rejecting a header that changes on the first step.
In all 11 refusals a unique interior patch moved the requested distance,
but some pixels outside it disagreed. All 11 also had differences on
later independent wheel steps. Five had side differences only, five had
both top and side differences, and Mozilla had top differences only.
Mozilla's middle differed at y=18–100 on the first step and y=0–7 on
each of three subsequent steps. Relaxing only the first comparison would
leave the later seams unverified. A fixed header alone also cannot explain
a mismatch halfway down the side of the page. Keep exact comparisons and
identify any article bounds from the target before input. No change to
product behavior or the UIA timeout.

**Results.** Two verified prefixes, 11 post-input refusals with no image
and a successful return to selection. No wrong target, false endpoint,
incorrect export or timeout in those 13 runs. These are selected runs
with the additional attempts listed below. Keep the original 7/20
first-pass result separate. The seven original successes and Edge were
outside this rerun.

For each refusal compare the initial accepted frame with the actual
rejected frame. Locate the middle quarter of the new image between
one-quarter and one-half of its height exactly once in the old image.
Use that displacement to compare the full overlap. The table gives
inclusive physical pixel ranges in the overlap. Middle y covers the
central third. Side x gives the outer limits of differences in each
half below y=308. Gaps inside a range can match. These are diagnostic
probes only. Qt elapsed times include evidence writes.

| Site and local key | Queries / view ratio | Qt ms | Middle y | Left / right x | Outcome |
|---|---|---:|---|---|---|
| Wikipedia `01.park` | 4 / 0.0992146 | 7089 | — | 132–521 / 2016–2386 | Both sides |
| Python `04` | 5 / 0.0762926 | 5755 | — | 39–545 / — | Left |
| Rust `05` | 5 / 0.244181 | 5201 | — | 65–91 / 2436–2462 | Both sides |
| Git `06` | 5 / 0.0771724 | 6214 | 169–798 | 564–878 / — | Left strip extends into middle third |
| Go `07` | 4 / 0.532473 | 10954 | — | — | Verified prefix, 2538 × 1969 |
| GNU `09` | 5 / 0.0698606 | 11747 | — | — | Verified prefix, 2538 × 2008 |
| Linux kernel `10` | 5 / 0.1074 | 5625 | — | 24–369 / — | Left |
| Qt `11` | 4 / 0.0723765 | 6039 | 0–8 | 98–429 / 2193–2516 | Top and sides |
| Chrome Developers `12` | 5 / 0.0697033 | 5885 | 0–72 | 0–403 / 2007–2409 | 73 stationary rows and sides |
| Playwright `13` | 4 / 0.552925 | 5757 | 90–94 | 30–446 / 2013 | Top and sides |
| Mozilla `14` | 4 / 0.109441 | 5712 | 18–100 | — | Top only |
| GitHub Docs `16.park` | 5 / 0.108998 | 6390 | 24–162 | 24–483 / 2131–2443 | Top and sides |
| NumPy `19` | 5 / 0.0197272 | 6124 | 0–104 | 236–735 / 1965–2320 | Top and sides |

Go's 108 px stationary footer accounted for all mismatches in its old
pair. With footer support its new shifts were 309 and 423 px, strict /
confirmed p95 138 / 317 ms. GNU shifted 309 and 462 px, p95 175 / 361 ms.
The old GNU run has no second frame, a view ratio of 0.279901 and an
untitled window. The new position check passed on a different measured
document height. The old mismatch remains unexplained.

Both exports stopped early by request. Compare every accepted frame,
the PNG, the desktop endpoints and three wheel samples with a separate
desktop run from the top through End. Go matched the corresponding
prefix of 2324 visible rows (4 wheel joins). GNU matched the prefix of
17,720 rows (55 joins). Neither establishes a complete app export or
ten equal app steps. The checker rejected single-pixel changes to the
PNG, an accepted frame, wheel overlap, End, fixed footer and rejected
frame in six separate in-memory controls. Separately,
`scripts\run-tests.bat ScrollCapture App` passed 14/14 and
`ctest --test-dir build -R ScrollCapture --output-on-failure` passed
9/9 overlapping checks. These tests do not visit the public sites.

**Additional attempts.** Wikipedia `01` and `01.b` stopped before
input after attachment (4 and 5 queries, 3421 and 3730 ms). The second
reported a source change. GitHub `16`, `16.b` and `16.esc` stopped
before Qt because a lower-left overlay covered the window. The last
check identified the same browser process. Clearing the hover before
the desktop shot allowed capture. Both `.park` trials moved the pointer
to the HUD after attachment without changing the hit. Wikipedia's start
changed in an 18 × 18 box before the first accepted frame. Playwright's
changed in a 48 × 48 box on both runs. For these refusals use the actual
accepted frame. Every rejected frame matched the post-test desktop.
Playwright `13.b` (4 queries, 5841 ms) and Mozilla `14.b` (5 queries,
5795 ms) reproduced the same first-step ranges and post-input refusals.
Playwright's third wheel displacement was 92 px near the end. All other
follow-up wheel displacements were 300 px.

**Reproduction.** Use the [live command](#windows-application-evidence)
with `SNAPTRAY_SCROLL_TEST_STOP=classify` and a fresh evidence directory.
Use logical (604,439) and `SNAPTRAY_SCROLL_TEST_PARK=1` for the two
`.park` runs only. Wait for the page title and painting. Save the work
area as `start.png` before selection and `end.png` after dismissal.
On export, press Home and save `home.png`. From there, or from the
rejected position, save `wheel0.png` through `wheel2.png` after separate
downward wheel inputs of 240 units with 650 ms to settle. For each
export, repeat in a fresh Guest from the top. Save `start.png` and
continue the wheel series until the last frame repeats, then press End
and save `end.png`. Run the [Pillow checker](../../../tests/ScrollCapture/verify_windows_public.py)
from the repo root.

```bat
set "D=build\public-265"
set "V=tests\ScrollCapture\verify_windows_public.py"
python %V% %D%\site01.park %D%\site04 %D%\site05 %D%\site06 %D%\site10 %D%\site11 %D%\site12 %D%\site13 %D%\site14 %D%\site16.park %D%\site19
python %V% %D%\site07 --reference %D%\site07.reference --footer 108
python %V% %D%\site09 --reference %D%\site09.reference
```

### Chrome document edges at 150%

2026-12-26, working tree on `287689ad`, Chrome 159.0.8154.113.
Use the [post-#540 environment and timing policy](#windows-live-rerun-after-540)
and [live Qt command](#windows-application-evidence). Same desktop,
Guest profiles, numbered fixture and evidence writes. These runs use
the Debug tray test with QML, Save and Pin. No standalone tray,
clipboard, CDP or probe schema.

**Native bounds.** Compare the direct renderer, UIA and client area
with the painted row colors before sending input. At ten restored
positions and sizes the page began one physical pixel below the
renderer top, at its left edge, and ended at the client bottom.
The UIA bottom was zero to two pixels below that limit. The old
one-row trim could include a window border or drop a visible row.
Verify the same-owner child and client bounds throughout capture.
Reserve the 23 px classic scrollbar from the renderer width before
clipping to the visible area. This recovers column 2537 (zero-based)
on the 2560 px work area without sampling the taskbar.

The default restored crop is (71,167,1636,908) in physical x,y,width,height.
Maximized it is (0,131,2538,1237). In both cases the last numbered row
has 47 of 48 px on article and sticky. With a fixed footer all 60 rows
are intact and the footer has 71 of 72 px. The straight edges are
within 2 pt, with a bottom loss of 0.67 pt and no other straight-edge
loss. Keep the warning and partial label. This measures the boundary
tolerance separately from full coverage.

**Independent reference.** Follow the [Edge wheel procedure](#edge-rounded-documents-at-150)
with the matching Chrome window, saving the full desktop window to
`chrome-<key>.measure`. For each size and mode also open the
[numbered page](../../../tests/ScrollCapture/fixtures/windows-article.html)
in a separate Guest with `&reference` appended. Press End, wait for
painting and save the window as `extended.png` in the wheel directory.
The 16 CSS px spacer lifts the bottom edge 24 physical pixels clear
of the frame. This sample exposes the last line and corner at the
same width. Use the unmodified page for all live exports.

```bat
set "D=build\chrome-265"
set "V=tests\ScrollCapture\verify_windows_document.py"
python %V% %D%\chrome-article.measure %D%\chrome-article article --chrome restored
python %V% %D%\chrome-sticky.measure %D%\chrome-up sticky --chrome restored --up
python %V% %D%\chrome-max-footer.measure %D%\chrome-max-footer footer --chrome maximized
```

For `*up` start at End with `SNAPTRAY_SCROLL_TEST_UP=1` and reuse the
corresponding downward reference. Initial UIA position was 100% up,
0% down. Use `SNAPTRAY_SCROLL_TEST_STOP=reject` for change and drift.
Times are ms. All successful endpoint runs checked the clipping warning.

| Local key | Queries / view ratio | Shifts px | Strict / confirmed p95 | Qt ms | Result |
|---|---|---|---|---|---|
| chrome-article | 5 / 0.315625 | 222 + 5 × 336 + 69 | 174 / 361 | 13181 | Partial bottom, 1636 × 2879 |
| chrome-articleup | 4 / 0.315625 | 222 + 5 × 336 + 69 | 165 / 418 | 12458 | Partial top, 1636 × 2879 |
| chrome-sticky | 4 / 0.307927 | 222 + 5 × 309 + 276 | 173 / 369 | 12664 | Partial bottom, 1636 × 2951 |
| chrome-up | 4 / 0.307927 | 222 + 5 × 309 + 276 | 185 / 394 | 14211 | Partial top, 1636 × 2951 |
| chrome-footer | 5 / 0.307927 | 222 + 5 × 312 + 261 | 177 / 357 | 12649 | Partial bottom, 1636 × 2951 |
| chrome-footerup | 4 / 0.307927 | 222 + 5 × 312 + 261 | 205 / 474 | 18690 | Partial top, 1636 × 2951 |
| chrome-max-article | 5 / 0.429861 | 309 + 2 × 462 + 409 | 194 / 480 | 17048 | Partial bottom, 2538 × 2879 |
| chrome-max-articleup | 5 / 0.429861 | 309 + 2 × 462 + 409 | 156 / 419 | 14384 | Partial top, 2538 × 2879 |
| chrome-max-sticky | 5 / 0.419377 | 309 + 3 × 435 + 100 | 184 / 391 | 15901 | Partial bottom, 2538 × 2951 |
| chrome-max-up | 5 / 0.419377 | 309 + 3 × 435 + 100 | 191 / 487 | 18905 | Partial top, 2538 × 2951 |
| chrome-max-footer | 5 / 0.419377 | 309 + 3 × 435 + 100 | 209 / 402 | 15339 | Partial bottom, 2538 × 2951 |
| chrome-max-footerup | 4 / 0.419377 | 309 + 3 × 435 + 100 | 256 / 464 | 25900 | Partial top, 2538 × 2951 |
| chrome-change | 4 / 0.307927 | — | — | 6776 | Refused after input, retry passed |
| chrome-drift | 5 / 0.307927 | — | — | 4284 | Refused after input, retry passed |
| chrome-article.two | 5 / 0.316319 | 222 + 5 × 336 + 67 | 195 / 368 | 14977 | Partial bottom, 1636 × 2878 |
| chrome-article.last | 5 / 0.316319 | 222 + 5 × 336 + 67 | 231 / 412 | 15642 | Partial bottom, 1638 × 2879 |

The two additional restored windows use physical x,y,width,height.
At (61,37,1681,1051) the crop (72,168,1636,909) avoids a border row
and loses two page rows (1.33 pt). At (62,38,1682,1052) the crop
(73,169,1638,910) keeps a visible final UIA row and corrects the
horizontal offset. Use the same `article` command with the matching
`.two` or `.last` suffix on both directory keys before `.measure`.
One local driver syntax error stopped before any extra guest launched.

**Corner calibration.** In 44 restored desktop images (17 geometry
samples and 27 standard wheel frames), compare each lower-left 20 × 20
square to the same row's solid padding at x=26 inside the crop. From the
bottom upward the affected widths were 10, 6, 4, 3, 2, 2, 1, 1, 1, 1 px.
The 21 maximized frames showed none. Keep the restored 12 × 12 transparent
mask. It hides some visible content and cannot prove the entire corner.
There are no interior holes or top masks. The padded End comparison checks
the overlap through the last visible row outside the mask.

All 14 exports and their accepted frames matched every unmasked reference
pixel across 84 joins. All six direction pairs were byte-identical.
Zero wrong targets, wrong images, false endpoints, timeouts or zero-input
refusals in 16 live runs. Both negative controls refused after input with
no image. No run had ten equal nonterminal steps. Repeat at native 100%
and 125%, including the outstanding 100% sticky end reference.
The checker rejected six separate one-pixel changes to the padded sample,
the top-right pixel, mask alpha, RGB beneath the transparent mask, an
accepted frame and the bottom row next to the mask. All seven archived
Edge document exports also passed the stricter RGBA check. All eight
ScrollCapture tests passed separately.

Rechecking the [100% sticky pair](#chromium-at-100-and-150) offline
reproduced the 111,755 mismatches in the downward end sample. Their
bounding box starts at (448,70) within the 1071 × 601 crop. The start
of the opposite run matched the same accepted frame exactly. The
single 150% display cannot supply a new native 100% sample.

### Edge rounded documents at 150%

2026-12-26, working tree on `fc7f1e5a`, Edge 159.0.4402.78, same
[Windows desktop, Qt tray harness and SetPercent settings](#windows-live-rerun-after-540).
The [three first-join refusals](#document-and-interruption-controls)
now deliver checked segments. Keep the earlier failures for comparison.

**Frame measurement.** Before changing the crop, capture a separate
Guest window using the [numbered fixture](../../../tests/ScrollCapture/fixtures/windows-article.html).
The visible direct renderer child and UIA agreed on (77,156,1647,914)
restored and (6,120,2549,1242) maximized, in physical x,y,width,height.
On the article the first background was RGB (201,249,226). The top row
read (203,247,226) and the left column (202,246,225) away from the
corner. Both changed to the expected color one pixel inward. The final
row matched the overlapping wheel sample outside the corner. Moving and
resizing the window to (73,47,1691,1063) reproduced the top-row difference
at a renderer origin of (90,167). One initial blank article preflight
stopped before Qt. Maximize and restore the guest if needed and wait
for painted rows before saving the start.

For rounded Edge documents at 150%, reserve the blended top row and left
column before input and keep the bottom row. After excluding the 23 px
scrollbar, the physical crops are (78,157,1623,913) and (7,121,2525,1241).
The top and left loss is 1 physical px each (0.67 pt).

Across 32 desktop frames, compare each left 20 × 20 corner against
the same row's solid padding at x=20 within the crop. The altered
pixels fit inside 11 × 11 at the top and 12 × 12 at the bottom.
The two 12 × 12 transparent masks also hide some visible pixels.
Keep the partial label even when both endpoints are reached. The
comparison checks the exact masks and every pixel outside them.
It does not certify the missing content or a radius for other scales.

**Reproduction.** Use the [live command](#windows-application-evidence)
and the fixture modes below. For each document take a separate desktop
series from the top in a window of the same size. Save `start.png`, then
`ref0.png`, `ref1.png` and so on after downward wheel inputs of 240 units
at (604,439), waiting 650 ms before each shot. Use eight samples restored
and six maximized. Run the [Pillow verifier](../../../tests/ScrollCapture/verify_windows_document.py)
from the repo root. It finds the four visible edges from the fixture
colors and places the wheel frames using numbered row transitions,
independently of the app's geometry, offsets and output.

```bat
set "D=build\edge-265"
python tests/ScrollCapture/verify_windows_document.py %D%\edge-article.b.measure %D%\edge-article article
python tests/ScrollCapture/verify_windows_document.py %D%\edge-max-footer.measure %D%\edge-max-footer footer
python tests/ScrollCapture/verify_windows_document.py %D%\edge-sticky.measure %D%\edge-sticky sticky
python tests/ScrollCapture/verify_windows_document.py %D%\edge-max-many.measure %D%\edge-max-many many
```

For upward runs press End, set `SNAPTRAY_SCROLL_TEST_UP=1`, substitute
the corresponding live key and append `--up` to the checker. Use
`?mode=many&long` with `SNAPTRAY_SCROLL_TEST_STOP=finish` for the
80-element control. Use the [interruption settings](#document-and-interruption-controls)
for `change` and `drift`, and `SNAPTRAY_SCROLL_TEST_FULL=1` for the
60-row inner pane. Initial UIA position was 100% for upward runs and
0% otherwise. Times are in ms. No run had ten equal nonterminal steps.

| Local key | UIA queries / view ratio | Accepted shifts px | Strict / confirmed p95 | Qt ms | Result |
|---|---|---|---|---|---|
| edge-article | 4 / 0.317361 | 222 + 5 × 333 + 79 | 178 / 360 | 11214 | Partial bottom, 1623 × 2879 |
| edge-articleup | 5 / 0.317361 | 222 + 5 × 333 + 79 | 176 / 358 | 11471 | Partial top, 1623 × 2879 |
| edge-sticky | 5 / 0.309621 | 222 + 5 × 309 + 271 | 179 / 358 | 11265 | Partial bottom, 1623 × 2951 |
| edge-up | 5 / 0.309621 | 222 + 5 × 309 + 271 | 177 / 362 | 11714 | Partial top, 1623 × 2951 |
| edge-max-footer | 5 / 0.420732 | 303 + 3 × 432 + 111 | 178 / 355 | 13672 | Partial bottom, 2525 × 2951 |
| edge-max-footerup | 4 / 0.420732 | 303 + 3 × 432 + 111 | 141 / 331 | 13241 | Partial top, 2525 × 2951 |
| edge-max-many | 5 / 0.08625 | 303 + 456 | 168 / 356 | 10819 | Early finish, 2525 × 2000 |
| edge-change | 5 / 0.309621 | — | — | 4987 | Refusal after input, retry passed |
| edge-drift | 4 / 0.309621 | — | — | 3694 | Refusal after input, retry passed |
| edge-inner | 5 / 0.21875 | 156 + 8 × 234 + 222 | 181 / 377 | 12809 | Full pane, 1117 × 2880 |

All seven document PNGs and their accepted frames matched every unmasked
reference pixel across 40 joins. The three direction pairs were byte-identical.
The many-element comparison covers the exported prefix only. No wrong target
in ten trials, no false endpoint in seven endpoint runs, no incorrect image
in eight exports and no timeout. The inner result matched its desktop
endpoints and the first 2880 rows of the [verified long pane](#long-inner-panes).
These results cover only this 150% Edge setup. Repeat independently on
other scales and on Chrome before extending the geometry rule.

The two new Edge 150% geometry rows failed with the previous crop.
After the change, `scripts\run-tests.bat ScrollCapture` passed 8/8 and
`scripts\run-tests.bat App RegionSelector` passed 34/34. In memory,
altering one pixel in the first row, last row, a middle frame or the
corner mask made the verifier fail in each of four independent checks.

### Windows live rerun after #540

2026-12-26, `23c5e3a9` (same Windows code as `bb2309b4`), Windows 11
build 26300, Qt 6.12.0 MSVC Debug, medium integrity. Chrome 159.0.8154.113
and Edge 159.0.4402.78 used fresh Guest profiles, default zoom and a
right scrollbar. One 2560 × 1440 screen at 150%, wheel routing 2 and
three lines per notch. The [Qt tray harness](#windows-application-evidence)
exercised the Debug controller and QML, with PNG save and pin on export.
No probe schema, clipboard opt-in or separate manual tray run.

Use the [numbered fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
in a logical (40,24,1120,700) window, maximized for `max-*`. Select
(604,439). UIA SetPercent targets the original hit. The first request
uses 25% of the body before fixed bars are known. Later requests use
37.5% after excluding them. Requests round down to multiples of three
physical pixels at 150%. Position agreement and remaining travel at
an endpoint each allow at most 0.5 physical px. Poll every 80 ms and
require 150 ms of identical frames. The tables report nearest-rank
strict / confirmed p95 over accepted moves and Qt elapsed time in ms,
including evidence writes but excluding independent wheel collection.

#### Long inner panes

Open `?mode=inner&long`, set `SNAPTRAY_SCROLL_TEST_FULL=1` and run
`build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive` with the
guest PID and a fresh evidence directory as in the linked harness.
Capture the guest window before selection and after delivery. Follow the
[physical pane procedure](#windows-physical-pane-proof) with 47 upward
wheel samples of 240 units each, waiting 650 ms before each capture.
Use Pillow and the checked-in verifier from the repository root.

```bat
python tests/ScrollCapture/verify_windows_inner.py --long build/phase1-265/chrome-long.ready build/phase1-265/edge-long
```

| Local key | Physical crop (x,y,w,h) | Strict / confirmed p95 | Qt ms | Independent check |
|---|---|---|---|---|
| chrome-long | 281,245,1117,630 | 175 / 356 | 39632 | Discarded blank desktop start |
| chrome-long.ready | 281,245,1117,630 | 181 / 368 | 39761 | Exact |
| edge-long | 287,234,1117,630 | 162 / 348 | 38381 | Exact |

Each attached to the inner Group in five UIA queries at 0%, view ratio
0.04375, and reported the full range at the bottom. The first move was
156 px, followed by 58 × 234 px and a final 42 px. All three PNGs were
byte-identical to the earlier Chrome `inner-9cm_kq7h` despite the new
step sequence. The first Chrome desktop capture preceded page paint.
A readiness check stopped `chrome-long.retry` before launching Qt.
Maximizing and restoring the guest window produced a painted start for
`chrome-long.ready`. Two earlier focus preflights also stopped before Qt.

For the two complete reference sets, steps 2–11 had sample SD 0 px.
Both 1117 × 14400 exports matched all four physical edges, all 60 joins
and every reference pixel. No wrong target, false endpoint or incorrect
image in 2 independently checked runs. No timeout. This proves the
controlled pane only. The live runs did not force a position error
exactly at the 0.5 px threshold.

#### Document and interruption controls

The local key is the browser plus the case below. `max-many` uses
`?mode=many&long` and `SNAPTRAY_SCROLL_TEST_STOP=finish` with 80 overflow
elements. `article` uses the default page. `up` uses `?mode=sticky`, End
and `SNAPTRAY_SCROLL_TEST_UP=1`. For `change` and `drift` use the matching
fixture mode and `SNAPTRAY_SCROLL_TEST_STOP=reject`.
For `cover` and `focus` use `?mode=inner`
and the corresponding stop value. Other names indicate the fixture mode.
All start at UIA 0% except `up` at 100%. The tables use physical pixels.
A dash indicates no accepted move. Short runs have no ten-step SD.

| Local key | UIA queries / view ratio | Accepted shifts | Strict / confirmed p95 | Qt ms | Outcome |
|---|---|---|---|---|---|
| chrome-max-many | 5 / 0.0859722 | 309 + 462 | 168 / 354 | 11199 | Early finish, 2537 × 2008 |
| edge-max-many | 5 / 0.08625 | — | — | 8893 | Overlap refusal |
| chrome-max-sticky | 4 / 0.419377 | 309 + 3 × 435 + 100 | 175 / 376 | 13536 | Partial bottom, 2537 × 2951 |
| edge-max-sticky | 5 / 0.420732 | 303 + 3 × 432 + 111 | 137 / 340 | 13948 | Partial bottom, 2526 × 2951 |
| chrome-max-footer | 5 / 0.419377 | 309 + 3 × 435 + 100 | 172 / 414 | 14926 | Partial bottom, 2537 × 2951 |
| edge-max-footer | 4 / 0.420732 | — | — | 8519 | Overlap refusal |
| chrome-sticky | 5 / 0.307927 | 222 + 5 × 309 + 276 | 177 / 365 | 11691 | Partial bottom, 1636 × 2951 |
| edge-sticky | 5 / 0.309621 | 222 + 5 × 309 + 271 | 109 / 310 | 11220 | Partial bottom, 1624 × 2951 |
| chrome-up | 4 / 0.307927 | 222 + 5 × 309 + 276 | 147 / 325 | 11493 | Partial top, 1636 × 2951 |
| edge-up | 5 / 0.309621 | 222 + 5 × 309 + 271 | 155 / 372 | 11504 | Partial top, 1624 × 2951 |
| chrome-article | 5 / 0.315625 | 222 + 5 × 336 + 69 | 143 / 344 | 11865 | Partial bottom, 1636 × 2879 |
| edge-article | 5 / 0.317361 | — | — | 6732 | Overlap refusal |
| chrome-change | 4 / 0.307927 | — | — | 5021 | Rejected after input, retry passed |
| edge-change | 5 / 0.309621 | — | — | 4758 | Rejected after input, retry passed |
| chrome-cover | 5 / 0.21875 | 156 | 106 / 273 | 4722 | Warning, 1117 × 786 preview |
| edge-cover | 5 / 0.21875 | 156 | 152 / 320 | 5098 | Warning, 1117 × 786 preview |
| chrome-focus | 5 / 0.21875 | 156 | 119 / 277 | 4802 | Warning, 1117 × 786 preview |
| edge-focus | 5 / 0.21875 | 156 | 131 / 378 | 4808 | Warning, 1117 × 786 preview |
| chrome-drift | 5 / 0.307927 | — | — | 4007 | Rejected after input, retry passed |
| edge-drift | 4 / 0.309621 | — | — | 3652 | Rejected after input, retry passed |

The maximized document crops were (0,131,2537,1237) in Chrome and
(6,120,2526,1241) in Edge. Restored article and header crops were
(71,167,1636,908) and (77,156,1624,913) respectively. The drift
columns were (311,239,1156,835) and (317,228,1144,840). The sticky
down/up PNGs were byte-identical within each browser. The partial
results were one row short of the fixture height. All nine document
exports matched the visible, unmasked pixels of every accepted frame,
accounting for the stationary bar and the reversed upward frames.
A console encoding error after the eight partial saves prevented the
local driver from taking their post-preview desktop images. For the four
restored sticky runs, each final frame matched the independent desktop
start of the opposite direction outside the corner masks.

The other four partial runs were repeated with console output fixed.
Each repeat matched both desktop endpoints outside the corner masks
and produced a byte-identical PNG to its original. These repeats are
separate from the initial trial counts.

| Repeat key | UIA queries / view ratio | Accepted shifts | Strict / confirmed p95 | Qt ms |
|---|---|---|---|---|
| chrome-max-sticky.end | 5 / 0.419377 | 309 + 3 × 435 + 100 | 152 / 355 | 13877 |
| edge-max-sticky.end | 5 / 0.420732 | 303 + 3 × 432 + 111 | 169 / 388 | 14104 |
| chrome-max-footer.end | 5 / 0.419377 | 309 + 3 × 435 + 100 | 190 / 369 | 14064 |
| chrome-article.end | 5 / 0.315625 | 222 + 5 × 336 + 69 | 154 / 356 | 11453 |

Three of the 12 initial positive document trials failed the live assertion
after input. Edge accepted zero joins and delivered no image for the
restored article and maximized many-element and footer pages. Comparing
`before.png` and `after.png` at 222, 303 and 303 px respectively, the
only differing unmasked moving pixels were on physical row 0 of the
overlap. At x=90 the initial row was RGB (203,247,226), while row 1
was the expected (201,249,226). The [Edge follow-up](#edge-rounded-documents-at-150)
measured the frame before changing the crop.

All eight interruption and rejection controls passed. Cover or actual
foreground loss preserved only the first verified join with a notice.
The changing header and drifting sidebar stopped after input without
a preview, and retry returned to selection. No timeouts. The document
checks do not establish a whole-page error rate. Native 100% and 125%
were unavailable in this session.

`scripts\run-tests.bat ScrollCapture` passed 8/8. In the MSVC environment
`cmake --build build --target App_MainApplicationTrayMenu` succeeded.
With Qt bin first on PATH, `scrollCaptureGuards`, `scrollBackendLifecycle`
and `scrollCaptureKeepsVerifiedSegment` passed in that binary. Full
regression and Release builds were outside this rerun.

### Windows Debug follow-up, 2026-12-26

These earlier measurements predate the shorter first step. Use the
[rerun after #540](#windows-live-rerun-after-540) for current distances.

Working tree based on `c7e0caa0`, Windows 11, Qt 6.12.0 MSVC Debug,
Chrome 159.0.8154.113, default zoom, live Qt harness and disposable
profiles. The primary display was 2560 × 1440 at 150%. Logs, accepted
frames and references are local under `build/longshot/`. The results below
are per run. Keep the earlier failed comparisons in this record.

- [Inner fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
  with `?mode=inner&long` in a restored 1120 × 700 logical window at
  (40,24). The delivered 1117 × 14400 PNG, all four edges and all 59
  joins matched independent desktop wheel references pixel for pixel.
  The first 58 shifts were 234 px, then 198 px. First-ten SD 0 px,
  strict p95 191 ms, confirmation p95 437 ms. The live test took
  47.999 s including saving evidence. Run
  `python tests/ScrollCapture/verify_windows_inner.py --long build/longshot/inner-9cm_kq7h`
  with Pillow. The verifier uses the initial and final desktop images
  and 47 reverse wheel samples. The 60-row control also reached 2880 px,
  with only nine nonterminal steps. After the fixed footer change a
  second full run (`inner-vdozvv3t`) passed the same independent check,
  produced byte-identical PNGs and took 44.885 s. SD 0 px, strict p95
  198 ms, confirmation p95 376 ms.
- Maximized Chrome reported a 2561 px renderer and UIA width. Restrict
  the rightmost column to the work area before reserving the scrollbar.
  With `?mode=many&long` (80 overflow elements) the main document
  attached and two 462 px joins reached a 2537 × 2161 early finish.
  The stationary header and footer fixtures each reached 2537 × 2951.
  One bottom row
  remained invisible. The preview classified the result as partial.
- On restored Chrome the initial untrimmed attempt hit a window border
  on the last physical row. With that row reserved before capture,
  the sticky header produced a 1636 × 2951 partial result. The left
  bottom 12 × 12 corner was masked. Independent edge calibration is
  still outstanding. A changing header failed after input with zero
  joins. Covering the inner pane or changing foreground after a verified
  join preserved the verified segment and displayed a warning.
- The W14 request calculation was replayed using 679/982, 849 physical
  rows and 125% scale in both directions. This is synthetic evidence.
  The [Notepad investigation](https://github.com/victorfu/snap-tray/issues/265#issuecomment-8069154811)
  found that Ctrl+End can extend beyond UIA 100%. Keep the clicked
  starting frame and reject inconsistent motion, including at an endpoint.

#### Notepad on two displays

A disposable 70-line file containing numbered English lines and digits
was captured down, then up from the resulting UIA position. Activate via
the title bar. Do not use Ctrl+End. The live test checked PNG save and
pin. Both directions produced byte-identical PNGs at each scale.

| Display | Physical window | Output px | Down / up shifts px | Local directory |
|---|---|---|---|---|
| Secondary 125% | (495,1480) 1350 × 990 | 1307 × 1204 | 139,140,82 / 139,140,82 | `note-ql2ef9dj` |
| Primary 150% | (60,36) 1620 × 1188 | 1570 × 1558 | 216,216,113 / 215,216,114 | `note-vyka2kes` |

At 150% the logical screen was 1707 columns wide. Computing the raster
scale from 2560/1707 failed the device ratio check before the first
frame. Using native pixel coordinates removed that error. A subsequent
378 px image shift was reported as 378/545 of a 546 px UIA range
(`note-45u_ltko`). Limiting those requests to 40% of travel kept the
observed errors under half a pixel. Runs that placed the caret inside
the document also saw a changed frame and two live harness timeouts
after one accepted join. The cause of those timeouts remains open.

These are segments. The two positions and symmetric output do not prove
the keyboard endpoint, the original W12 spelling marks, or ten-step
repeatability. Independent desktop references, 100% and Ctrl+End still
need verification. Notepad is the first phase two candidate.

#### Public page smoke test

Use the URLs in the [twenty-site list](#twenty-site-cdp-trial) in order,
each in a new maximized Chrome profile. This batch used the native Debug
controller with `SNAPTRAY_SCROLL_TEST_STOP=finish` at logical (604,439).
No browser debugger or preload. The first pass preceded the fixed footer
change. Each delivered segment passed the app's overlap checks and a PNG
save/readback. No independent whole-page reference was taken.

| First pass | Sites |
|---|---|
| Segment delivered (7) | RFC 1149, MDN, W3C, SQLite, Apple, IETF, Debian |
| No verifiable shift (12) | Wikipedia, Python, Rust, Git, Go, Linux kernel, Qt, Chrome, Playwright, Mozilla, GitHub, NumPy |
| Position mismatch (1) | GNU |

The Go mismatch occupied the bottom 108 rows of the shifted overlap.
A separate rerun with stationary footer handling delivered 2537 × 2161.
In the Wikipedia and Python samples the middle half matched at 462 px
while the flanks disagreed. A middle-only match cannot authorize trimming
the original area. Mozilla had an eight-row discrepancy at the top.
Keep first-step changes and moving sidebars as refusals.

These observations measure whether a short segment can be produced.
No reference was taken for this first pass. The [separate refusal rerun](#chrome-public-page-refusals-at-150)
checks Go and GNU against independent references. There is no
usage-weighted platform score or Release approval.

### Historical Windows evidence

This summary comes from [issue #265](https://github.com/victorfu/snap-tray/issues/265)
through 2026-11-27, including [#427](https://github.com/victorfu/snap-tray/issues/427)
and [#437](https://github.com/victorfu/snap-tray/pull/437). It has not been
rerun for this handoff. The merged Windows baseline was `1be013ba`,
probe schema 9, with 6/6 focused CTest suites passing. The probe at
`cdcadbd6` declares schema 21. Record the schema emitted by each new run.

| Evidence | Result | Remaining question |
|---|---|---|
| Native 100% exports | Eleven exports across Chrome, Edge, Notepad, File Explorer and Display Settings passed sampled pixel comparisons. | Verify every output row against independent whole-document references. |
| Edge MDN outer pane, 100% | Whole-region alignment succeeded 0/10 times. Content moved 40 physical px on each of ten steps, SD 0 px, strict settle p95 153 ms. | Keep fixed UI and scrolling content distinct. Verify Chrome's outer target independently. |
| Native boundaries and endpoints | RFC in Chrome and Edge had zero observed edge error at 100%. The MDN inner edge error was at most 0.5 px. The tested Edge PDF had endpoint evidence. | Complete missing edge and endpoint checks at both required scales. |
| 150% | Earlier native captures exist. Replay rejected a Chrome line-ending crop and cursor-halo cases. | Obtain fresh native frames on the current revision. Replay cannot certify current desktop behavior. |
| Negative controls | After #437 the tested VS Code cases stopped safely. Terminal and Qt Assistant reported unsupported for specific targets. UIPI refusal and overlay exclusion were exercised. | Check again in the integrated app, including focus loss and nested panes. |
| Cold start | Three Chrome cold launches and three isolated Edge launches first returned position on query two. | Record all retries and failures. Do not assume a fixed retry count. |

The original Windows machine may still have `build/issue427-merged-validation/`
and `build/issue427-fix-final/`. Check provenance before replaying them.
If missing, regenerate the data. A remote desktop locked to 100% cannot
supply a native 150% result. Mark that gap and continue other cases.

### Next Windows matrix

| Priority | Targets | Required comparisons |
|---|---|---|
| Phase one | Chrome and Edge article, sticky header and footer, nested inner and outer panes | Cold and warm discovery, actual tray command, both directions, first/last lines, all seams and independent whole-page references |
| Phase one | Browser fixed sidebar, MDN inner and outer panes, controlled conversation, dynamic and responsive layouts | Correct target or safe refusal, no wheel leakage, line endings and independent endpoint proof |
| Phase one | The [public site list](#public-page-smoke-test) in Chrome and Edge | Outcome class per site, refusal causes and independent references for delivered results |
| Phase one | One controlled browser page at 200%, on mixed-DPI displays and on a negative-origin display | Safety only. Record whether the result is correct, partial or refused |
| Phase two | Notepad, Edge PDF, File Explorer and Display Settings | Compare UIA and visual motion, hover effects and independent references |
| Unsupported | Windows Terminal, VS Code, a Qt app, JetBrains or Flutter and elevated windows | One negative control each. Reliable refusal and no image |

Measure each phase one case at 100%, 125% and 150%. Repeat the
[post-#540 controls](#windows-live-rerun-after-540) at 100% and 125%.
200%, mixed-DPI and negative-origin displays get the safety
run above only.
Record Windows
build, Qt and app versions, window geometry, scaling, wheel routing,
`SPI_GETWHEELSCROLLLINES`, UIA query count and integrity-level constraints.
Record unavailable Slack, Teams or Acrobat environments. Per #265,
exclude Word and Excel from the Windows denominator.

Apply the [acceptance rules](#acceptance-rules). Record UIA percentage,
view size and the actual input unit separately from physical pixel travel.
For each new run append a row below, using an explicit outcome such as
verified segment, safe refusal, wrong target, incorrect output or untested.
Do not merge the historical samples into a new success rate.

| Run / revision / schema | App, pane, scale | Method and input count | Bounds and endpoints | Shift SD / strict p95 / total | Output check or rejection | Local evidence key |
|---|---|---|---|---|---|---|
| W1 / b885a467 + changes / app | Chrome 125% | SetPercent down ×10 | top → bottom | 9 × 160 + 87 px / unmeasured / 20.861 s | 1293 × 2396 exact | chrome-down |
| W2 / same | Chrome 125% | SetPercent up ×10 | bottom → top | 9 × 160 + 87 px / unmeasured / 20.596 s | 1293 × 2396 exact | chrome-up |
| W3 / same | Edge 125% | SetPercent down ×10 | top → bottom | 9 × 160 + 83 px / unmeasured / 16.143 s | 1283 × 2396 exact | edge-down2 |
| W4 / same | Edge 125% | SetPercent up ×10 | bottom → top | 9 × 160 + 83 px / unmeasured / 15.736 s | 1283 × 2396 exact | edge-up2 |
| W5 / same | Chrome 125% | Early finish | top → 320 px | 2 × 160 / unmeasured / 13.531 s | 1293 × 1189 exact | chrome-finish |
| W6 / same | Edge 125% | Cancel | first join accepted | ≥1 × 160 / unmeasured / 7.259 s | No preview or result | edge-cancel2 |
| W7 / 877facd1 + test changes | Chrome 125% | Down ×11 | top → bottom | SD 0 / — / 11.894 s | 1293 × 2396 identical to W1 | ten-chrome |
| W8 / same | Edge 125% | Down ×11 | top → bottom | SD 0 / — / 12.483 s | 1283 × 2396 identical to W3 | ten-edge |
| W9 / same | Edge 125% | Up, partial cover | first join | — / — / 4.305 s | Rejected, retry passed | cover2 |
| W10 / same | Edge 125% | Up, foreground change | first join | — / — / 4.507 s | Rejected, retry passed | focus2 |
| W11 / same | Edge 125% | Up, move 25 px right | first join | — / — / 4.135 s | Rejected, no preview | move2 |
| W12 / same | Notepad 125% | Down ×3 | 001 → 070 | 160, 160, 58 / — / 7.862 s | 1294 × 1223, 399 differing pixels | note2 |
| W13 / same | Notepad 125% | Up | changed frame | — / — / 2.490 s | Rejected | note-up |
| W14 / same | Notepad 125% | Up | position mismatch | 158 px / — / 3.983 s | Rejected | note-up2 |

### Windows application evidence

Windows 11 26H2 build 26300, Qt 6.12.0 MSVC Debug, 1920 × 1200,
125% display scale, default browser zoom, visible right scrollbar, medium
integrity, routing 2 and three wheel lines. Chrome 158.0.8127.108 and
Edge 159.0.4402.55 (Guest) used a disposable local 60-row HTML page.
The [reproduction fixture](../../../tests/ScrollCapture/fixtures/windows-article.html)
generates the same rows as the static test pages.
Each row has 32 CSS px line height, 18 px Consolas, 32 px side padding,
a numbered sentence and a right-floated matching END number. Unique
background colors encode row identity. Native window (80,40,1350,990)
in physical pixels. One UIA lookup per attached trial. Chrome UIA bounds
(89,149) to (1422,1022) exclusive, view 36.375%. Edge (94,140) to
(1417,1017) exclusive, view 36.54167%. The 2400 px document and
independent endpoint offsets agree with those heights. UIA percentages
0 ↔ 100 describe these controls. No general endpoint claim.

Run from the repository root with Qt bin first on PATH. Set the PID to
the disposable root window owner and use a fresh evidence directory per
run. Keep the fixture in front covering logical (180,240,850,400).
Use `SNAPTRAY_SCROLL_TEST_UP=1` only for W2/W4 and
`SNAPTRAY_SCROLL_TEST_STOP=finish` or `cancel` for W5/W6 respectively.

```bat
set "PATH=%QT_PATH%\bin;%PATH%"
set "SNAPTRAY_SCROLL_TEST_PID=<fixture PID>"
set "SNAPTRAY_SCROLL_TEST_EVIDENCE=<private run directory>"
build\bin\App_MainApplicationTrayMenu.exe scrollCaptureLive
```

The test triggers the tray action, selects via QML, checks HUD separation,
saves via the preview, compares the PNG to memory and pins it. Only the
first pair, HUD, result and preview were retained for W1–W14.
Times include initialization and delivery. The controller polls at 80 ms
and requires 150 ms stable pixels plus live endpoint checks. SetPercent
targets the retained element directly. The last step is clipped, leaving
nine equal inputs, insufficient for the ten-step gate. No app strict p95
was measured. Never substitute probe latency.

Independent Home, Page Down, Page Down and End screenshots gave Chrome
offsets 0/763/1526/1527 and Edge 0/767/1523/1523 using the colored rows.
Interior references overlap by more than 100 rows. Comparing their common
interiors after excluding six frame-edge rows at internal joins gave
zero differences. The initial Edge reference used a two-row inset and
differed on two rows at the top shadow. Both rows matched the preceding
reference exactly. No output pixels were excluded from comparison.
Chrome output spans document y=[2,2398), Edge [3,2399), both starting
10 px from the UIA left edge. Every RGB pixel in all five saved segments
matched the corresponding reference, including both line labels and seams.
All six first pairs matched at 160 px. Both frames of each of the five
exported first pairs also matched their assembled positions, with the
upward captures reversed for this comparison.
The right gutter and frame are reserved **before** input. Edge-aligned
content outside the crop remains a risk. The output is a segment.
Observed wrong targets 0/6, wrong saved segments 0/5. These counts apply
only to W1–W6. Earlier 8 logical px vertical insets left text close to
the edges. The final inset is 2. An early finish test previously clicked
before any join due to fractional rounding and now waits for canFinish.

In the actual Debug executable the tray menu opened selection. Edge
produced a 1283 × 2076 segment from an intermediate offset. The first
preview required showing the native window after a hidden process launch.
Selecting the address bar stopped without a result. Retry and Shift-click
on the article produced a visible upward preview and an explicit pin.
On a normal launch, Shift-click in Chrome from the real tray produced
a visible 1293 × 2396 preview with row 001 first. The native system
clipboard was left untouched. Offscreen copy passed.

W7–W8 used the same SetPercent method in a shorter 1350 × 850 window.
Chrome viewport height 733 px, Edge 737 px. The first ten image shifts
were all 160 physical px, followed by 67 px and 63 px respectively.
Each saved PNG was byte-identical to its taller window control. One UIA
lookup per run. App strict p95 and full raw-pair retention remain open.

W9–W11 used the upward test on Edge. W9 and W11 used the shorter window.
Set `SNAPTRAY_SCROLL_TEST_STOP=cover` to cover a 32 × 32 logical square
near the corner without taking focus. Use `focus` for an activating
window outside the capture. Click that test window if Windows declines
activation. The initial request alone did not establish focus loss and
the test reached preview (`focus1`). W10 verified the actual foreground
HWND before counting a refusal. Both tests require no image, a released
backend and a successful retry to selection. W11 moved the disposable
window externally after the first join. The positive smoke assertion
failed as expected with a changed-source error. An earlier move trial
started at the bottom and stopped before the planned movement.

A later controller change keeps the joins verified before an interruption.
`cover` and `focus` now require a preview of those rows with a stop
notice, and a completed run requires no notice. See the
[Windows follow-up](#windows-debug-follow-up-2026-12-26) for the cover
and focus runs. The macOS runs still need verification.

Notepad 11.2609.11.0 used a 70-line numbered text file with matching
END labels. UIA rectangle (88,133) to (1422,982), one lookup each.
All labels appeared in order in W12. The initial 845 rows matched an
independent desktop capture. Comparing the bottom 845 rows at offset
378 found 399 differing pixels within x=83–151 near spelling marks.
This output is unverified. W13 and W14 produced no image. The W14 raw
pair had an exact 158 px displacement and failed the position check.
Investigate provider rounding, changing spellcheck rendering and caret
timing before considering support. No position tolerance changed.

### Notepad follow-up

2026-12-25, `273cb21b`, no product code change. Notepad 11.2609.11.0
with the same 70-line file, native window (495,1480,1350,990) on a
125% display beside a 150% primary. A standalone UIA script, not
SnapTray, set ScrollPattern percentages with the app's step formula,
waited 700 ms and captured the window. Image position is the exact
vertical match of the app's 1294 × 845 crop against the top capture.
Treat this as one session, not a reliability estimate.

- **W13.** The stored desktop captures show the content 1 px lower
  after the refusal, 378 → 377 px. The app stopped before sending any
  input. The shift did not recur here across a wait and a focus change.

- **Position.** The Document rectangle measured 1334 × 849 px and the
  view size 69.1446%. That derives 378.86 px of travel. The image moved
  378 px. Across 11 distinct percentages the image position minus the
  UIA-derived position ranged from −1.00 to +0.14 px. Each percentage
  gave the same pixel position from either direction.
- **Steps.** Down measured 159, 160 and 59 px against W12's 160, 160
  and 58. Up from 100% measured 159, 160 and 59 px. The first 160 px
  step from either endpoint missed UIA by 1.00 px and fails the
  half-pixel gate. W14's 158 px equals 377 → 219, the same landing
  position. The refusal follows position and session, not direction.
- **Keyboard end.** Ctrl+End rested at 394 px, 16 px beyond the 378 px
  reached by SetPercent 100, while UIA still reported 100%. The next
  upward step moved 175 px against 160 px by UIA. An upward capture
  started after Ctrl+End must stop under the current gate.
- **Spelling underline.** Consecutive pairs matched at every pixel in
  both directions. The top view after one round trip differed from the
  first top capture at 272 pixels in x=83–151 on 15 lines, 263 of them
  reddish. Notepad repaints the underline of the flagged fixture word
  at a different intensity. All 399 W12 pixels sit in the same columns
  on two rows of each underline. The W12 end reference was captured
  after the run. This points to reference timing, not a seam.

W12 stays unverified until a rerun compares exactly. Use a fixture
without flagged words and capture the end reference before focus moves.
Repeat at 100% and 150%. Decide whether Notepad stays unsupported at
fractional scales. No tolerance changed.

### Chromium at 100 and 150

2026-12-14, working tree on `fe87802f`, Debug application harness,
no probe schema. Same machine, Qt, browsers, integrity and wheel settings
as W1–W6. Windows display scale 100% or 150% (96 or 144 DPI), default
browser zoom. Guest windows at logical (40,24,1120,700), native right
scrollbar. Use the [application command](#windows-application-evidence)
with a fresh evidence directory and click (604,439). No CDP or wheel
input. The Qt test drives the tray action and QML in the test executable.
These runs do not count as separate manual main-executable trials.

- Open [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.html) or
  [MDN overflow](https://developer.mozilla.org/en-US/docs/Web/CSS/Reference/Properties/overflow).
  Use `SNAPTRAY_SCROLL_TEST_STOP=finish` for MDN and the outer control.
  Set `SNAPTRAY_SCROLL_TEST_LEFT_PANE=1` only for the MDN sidebar
  trials. This moves the click to (180,439) and checks that the selected
  pane contains the point and ends before the centre of the test region.
- Append `?mode=sticky`, `?mode=change`, `?mode=inner` or `?mode=outer`
  to the local [fixture](../../../tests/ScrollCapture/fixtures/windows-article.html).
  The 48 CSS px header is stationary or changes on the first scroll.
  For `up`, use sticky, press End and set `SNAPTRAY_SCROLL_TEST_UP=1`.
  Clear optional variables between runs. The two nested controls put
  the same click inside or beside an overflow region above a long article.
- For inner, set `SNAPTRAY_SCROLL_TEST_REGION=x,y,width,height` to the
  expected logical crop below. Assert that selection before the first input.
  The outer document and inner pane have different scroll ranges.

| Browser / scale | Document UIA physical edges (exclusive right/bottom) | Inner UIA physical edges | Expected inner logical crop |
|---|---|---|---|
| Chrome 100% | 48,111,1152,716 | 188,163,948,583 | 196,165,727,416 |
| Edge 100% | 52,104,1148,712 | 192,156,952,576 | 200,158,727,416 |
| Chrome 150% | 71,167,1730,1076 | 281,245,1421,875 | 195,165,727,417 |
| Edge 150% | 77,156,1724,1070 | 287,234,1427,864 | 199,158,727,416 |

**Superseded failures.** Before header handling, the stationary band broke
the full-frame seam. Chrome lost the original inner hit after the first
input. In both `fix1` and `fix2`, Edge 100% selected the document and
exported the **wrong target** (1063 × 2388) on the inner control.
At 150% it moved the outer page and stopped without export, also a
wrong target. Repeated discovery and control-view subtree checks alone
did not fix this. Raw UIA inspection showed a scrollable Group with
`IsControlElement=false`. Use raw-view hits, retained identity and a
separate raw descendant check before sending SetPercent. Keep the
earlier launcher/focus failures and accidental horizontal overflow in
`base` separate from the reruns.

**Reading the runs.** SetPercent started at 0% (100% for up), at most
one quarter viewport or 160 physical px per input, 80 ms poll and
150 ms stable period. Save each accepted frame as `accepted-<rows>.png`.
Match the complete moving overlap in those PNGs at each possible shift
under half the body height. Require one match and check every frame at
its accumulated offset against the export, including the repeated header
against its single output copy. Compare independent desktop crops before
and after the run to the first and last frames. Counts below are differing
pixels at start/end. H is the fixed band in physical pixels after insets.
SD is the first ten equal downward commands only, excluding a clipped
last step. Times include PNG writes and preview delivery.

| Local run | Discovery queries / UIA view ratio | Measured shift px × count | Sample SD px | Total ms | Output px, endpoint differences, header |
|---|---|---|---|---|---|
| live-100-chrome-change | 5 / 0.307419 | 1 attempted | — | 3205 | Refused, no export |
| live-100-chrome-mdn | 5 / 0.0334994 | 1 attempted | — | 3531 | Refused, no export |
| live-100-chrome-outer | 5 / 0.252926 | 151 | — | 5277 | 1071 × 752, 0/0, H=0 |
| live-100-chrome-rfc | 5 / 0.362493 | 151 × 7 + 7 | — | 8675 | 1071 × 1665, 0/0, H=0 |
| live-100-chrome-sticky | 4 / 0.307419 | 151 × 9 + 4 | — | 9870 | 1071 × 1964, 0/111755, H=46 |
| live-100-chrome-up | 5 / 0.307419 | 151 × 9 + 4 | — | 9984 | 1071 × 1964, 0/0, H=46 |
| live-100-edge-change | 5 / 0.308943 | 1 attempted | — | 3082 | Refused, no export |
| live-100-edge-mdn | 5 / 0.0335726 | 1 attempted | — | 3675 | Refused, no export |
| live-100-edge-outer | 5 / 0.254181 | 152 × 2 | — | 5552 | 1063 × 908, 0/0, H=0 |
| live-100-edge-rfc | 5 / 0.36429 | 152 × 6 + 149 | — | 8400 | 1063 × 1665, 0/0, H=0 |
| live-100-edge-sticky | 5 / 0.308943 | 152 × 8 + 144 | — | 9810 | 1063 × 1964, 0/0, H=46 |
| live-100-edge-up | 5 / 0.308943 | 152 × 8 + 144 | — | 10303 | 1063 × 1964, 0/0, H=46 |
| live-150-chrome-change | 5 / 0.307927 | 1 attempted | — | 3245 | Refused, no export |
| live-150-chrome-mdn | 4 / 0.0337579 | 1 attempted | — | 4316 | Refused, no export |
| live-150-chrome-outer | 5 / 0.253344 | 160 × 2 | — | 7246 | 1610 × 1225, 0/0, H=0 |
| live-150-chrome-rfc | 5 / 0.355495 | 160 × 10 + 48 | 0.000 | 12900 | 1610 × 2553, 0/0, H=0 |
| live-150-chrome-sticky | 5 / 0.307927 | 160 × 12 + 123 | 0.000 | 14586 | 1610 × 2948, 0/0, H=69 |
| live-150-chrome-up | 5 / 0.307927 | 160 × 12 + 123 | — | 14531 | 1610 × 2948, 0/0, H=69 |
| live-150-edge-change | 4 / 0.309621 | 1 attempted | — | 3480 | Refused, no export |
| live-150-edge-mdn | 5 / 0.0339021 | 1 attempted | — | 3723 | Refused, no export |
| live-150-edge-outer | 5 / 0.254738 | 160 × 2 | — | 7315 | 1598 × 1229, 0/0, H=0 |
| live-150-edge-rfc | 5 / 0.35745 | 160 × 10 + 43 | 0.000 | 13036 | 1598 × 2552, 0/0, H=0 |
| live-150-edge-sticky | 5 / 0.309621 | 160 × 12 + 118 | 0.000 | 14385 | 1598 × 2947, 0/0, H=69 |
| live-150-edge-up | 5 / 0.309621 | 160 × 12 + 118 | — | 14724 | 1598 × 2947, 0/0, H=69 |
| raw-100-chrome-inner | 4 / 0.21875 | 105 × 14 + 30 | 0.000 | 15872 | 727 × 1916, 0/0, H=0 |
| raw-100-edge-inner | 5 / 0.21875 | 105 × 14 + 30 | 0.000 | 15689 | 727 × 1916, 0/0, H=0 |
| raw-150-chrome-inner | 4 / 0.21875 | 157–158 × 14 + 40 | 0.422 | 19145 | 1091 × 2876, 0/0, H=0 |
| raw-150-edge-inner | 5 / 0.21875 | 157–158 × 14 + 40 | 0.422 | 19055 | 1091 × 2874, 0/0, H=0 |

In the 28 raw and live reruns, all four inner selections matched their
expected crop. The outer controls stopped early. All 20 exports matched
every accepted frame. Each inner and sticky image contained rows 001–060
in order. Four changing headers and four MDN main views failed the shift
check after one input. The positive smoke assertion fails on these
refusals. No image was delivered. MDN includes two side columns and
changing top content. A stationary top band alone cannot model this view.

The four sticky pairs (same browser and scale, opposite directions)
produced byte-identical PNGs. The immediate Chrome 100% downward
desktop end reference differed at 111,755 pixels. Keep this as a failed
comparison. A separate window at End before the upward run matched that
same last frame at every pixel. No tolerance was applied.

**MDN left pane.** At the page top all four runs stopped during
attachment, before the first input or preview. No UIA rectangle or
query count was logged for these refusals. The combined bounds and
visibility error does not identify a specific failed check. Compare with
the separate `inset` trials after pressing Page Down once in the document
before invoking the test. Keep the same target and guards.

| Run | Inputs | Total ms | Result |
|---|---|---|---|
| sidebar-100-chrome-left | 0 | 1944 | Attachment refused |
| sidebar-100-edge-left | 0 | 1936 | Attachment refused |
| sidebar-150-chrome-left | 0 | 1883 | Attachment refused |
| sidebar-150-edge-left | 0 | 1931 | Attachment refused |
| inset-100-chrome-left | 1 | 3476 | Group (48,209)–(304,716), 4 queries, ratio 0.0499212, shift refused |
| inset-100-edge-left | 1 | 3094 | Group (52,202)–(308,712), 5 queries, ratio 0.0502166, shift refused |
| inset-150-chrome-left | 1 | 3414 | Group (71,314)–(455,1076), 5 queries, ratio 0.0500263, shift refused |
| inset-150-edge-left | 1 | 3210 | Group (77,303)–(461,1070), 5 queries, ratio 0.0503545, shift refused |

All four inset trials found two levels and targeted the inner one at
0%. The central article sample (window-relative logical x=305–797,
y=235–675, exclusive ends) was unchanged across the input. Chrome 100%
shows a hover background changing rows and text fading under the filter.
No verified shift or export. Do not remove those pixels to force a match.

Strict settle p95 was not measured. The existing horizontal insets,
scrollbar reservation and outward-rounded bounds still require independent
four-edge verification within 2 pt. Neither matched crops nor 60 ordered
row colors certify an uncropped document. Keep the release gate closed.

### Windows physical pane proof

Working tree on `ce0c17e7`, same desktop, versions, guest launch, UIA
SetPercent, polling and live harness as above. Windows only. The old
8 pt frame reserve discarded real content inside rectangular panes.
For a nested Chromium Group, reserve the classic 15 CSS px scrollbar
before capture, preserving physical edges inside an enclosing logical
occlusion check. Custom, overlay and left scrollbars are unverified.
Keep the previous conservative margins for rounded browser documents.

Use `?mode=inner` and the same command above, replacing the expected
logical crop with the value below. After preview delivery, capture the
same guest window at rest as `end.png`. With the pointer still inside the
pane, take 11 independent desktop captures `ref0.png` through `ref10.png`
at 650 ms intervals after upward wheel inputs of 240 units each. No UIA
position or app pixels are used to construct this reference. With Pillow
installed, run `python tests/ScrollCapture/verify_windows_inner.py <run-directory>`.
The [checker](../../../tests/ScrollCapture/verify_windows_inner.py)
uses both colored edges and row transitions to locate the pane, proves
continuous reference coverage, checks every accepted frame, and compares
the full PNG including the first and last rows and END markers.

| Run | Logical crop | Queries | Output | First ten shift SD px | Strict / confirmed p95 ms | Total ms |
|---|---|---|---|---|---|---|
| proof-100-chrome-inner | 188,163,745,420 | 4 | 745 × 1920 | 0 | 160 / 355 | 12609 |
| proof-100-edge-inner | 192,156,745,420 | 5 | 745 × 1920 | 0 | 156 / 355 | 11337 |
| proof-150-chrome-inner | 187,163,745,421 | 5 | 1117 × 2880 | 0.422 | 130 / 310 | 13312 |
| proof-150-edge-inner | 191,156,745,420 | 5 | 1117 × 2880 | 0.422 | 178 / 377 | 13453 |

All four runs matched all four edges and every reference pixel. All
started at 0%, view ratio 0.21875. At 100% the shifts were 14 × 105
then 30. At 150% steps 5 and 10 were 157, the other twelve were 158
and the last was 40. Nearest-rank p95 includes all 15 accepted moves
per run, with no timeouts. The clock starts before the backend call,
including its preflight. Strict measures the first frame in the final
identical run, confirmed includes the 150 ms stability check. Count only
accepted joins and report refusals separately. These results certify
this fixture only. The app still labels output as a segment.

### Windows article and list segments

Windows-only working tree on `7ec0c1e3`. Use the same desktop, Qt,
browser versions, visible classic scrollbars, guest window geometry,
SetPercent and application harness as the physical pane proof. No probe
schema. Scope is checked segments. macOS has a separate release decision.

The Windows backend inspects the document and main landmark's direct
children before input. A main region flanked by two aligned navigation
or complementary regions can supply a fixed body column. Recheck the
retained elements before capture and input. The first crop must stay
inside the unobstructed column even when the site header collapses.
Reserve one logical pixel at the document bottom before sampling. The
125% development trial `col1` exposed a browser border across one entire
physical row. No overlap mismatch is removed after input.

In a nested navigation pane with a separate filter header, bind both
the stationary header and its scrolling parent. Use the list bounds,
preserving the anchor and full pane checks. Move the pointer out of the
list when prompted. SnapTray never moves it. The earlier `col3` side
trials excluded the filter and parked the pointer but still included
the window corner. At Chrome 100% eleven pixels disagreed. All four
were refused. The later list rectangle is fixed by UIA before sampling.

#### Structural controls

Use the command above with `?mode=rails` for a sticky header and side
regions, or `?mode=drift` to move the right rail inward on the first
scroll. Clear the previous expected inner crop. Start at the top.
All four rails reruns matched every accepted frame and both independent
desktop endpoints. The output excludes the site header and rails.
At 100% there are fewer than ten equal steps before the clipped step.
At 150% the first ten were all 160 px. These exports exclude the
reserved bottom strip. They do not certify every document pixel.
The independently observed colored body began at the exact left, top
and right crop edges. Bottom errors in the order below were 1, 1, ⅔
and 1⅓ logical points. All 60 background runs retained their order.

| Run | Inputs and measured px | Strict / confirmed p95 ms | Total ms | Result |
|---|---|---|---|---|
| col3-100-chrome-rails | 9 × 151 + 4 | 141 / 341 | 9099 | 769 × 1919 |
| col3-100-edge-rails | 8 × 152 + 144 | 174 / 343 | 9229 | 761 × 1919 |
| col3-150-chrome-rails | 12 × 160 + 123 | 153 / 334 | 12929 | 1156 × 2878 |
| col3-150-edge-rails | 12 × 160 + 118 | 109 / 292 | 12425 | 1144 × 2878 |
| col2-100-chrome-drift | 1 attempted | — | 2910 | Lost binding, no output |
| col2-100-edge-drift | 1 attempted | — | 2858 | Lost binding, no output |
| col2-150-chrome-drift | 1 attempted | — | 3129 | Lost binding, no output |
| col2-150-edge-drift | 1 attempted | — | 3633 | Lost binding, no output |

An earlier Chrome 150% rails trial had a desktop notification across
the raw overlap and stopped. Two Edge 150% launches had ambiguous guest
PIDs and made no app input. Reruns used the new guest window's owner.
Keep these separate from capture attempts.

#### MDN public page

Open [MDN overflow](https://developer.mozilla.org/en-US/docs/Web/CSS/Reference/Properties/overflow).
Use `SNAPTRAY_SCROLL_TEST_STOP=sequence` and
`SNAPTRAY_SCROLL_TEST_JOINS=11` for an explicit early finish after at
least eleven joins. For the main article set `SNAPTRAY_SCROLL_TEST_X=860`
at the top. For the side list, clear X, press Page Down once in the main
article first and set `SNAPTRAY_SCROLL_TEST_LEFT_PANE=1` and
`SNAPTRAY_SCROLL_TEST_PARK=1` to simulate the user moving to the HUD.
Keep the original click as the hit-test point. The page-top sidebar
extending outside the visible viewport remains unsupported.

The initial centre click (604,439) in `col2` at 100% reached a nested
editor on the second step in both browsers. Both stopped without an
image. At 150% both delivered one-step segments. The right margin click
stays within the measured main column on this layout. No automatic
retargeting. Recheck on responsive layouts or after site changes.

Record independent start/end desktop screenshots and step back with
240-unit wheel inputs over the same target, moving off the list after
each input to remove hover. Save nine settled window captures as
`ref0.png` through `ref8.png`. Run
`python tests/ScrollCapture/verify_windows_segment.py <run-directory>`
with Pillow. The [checker](../../../tests/ScrollCapture/verify_windows_segment.py)
requires unique exact matches for full-width app frames, both desktop
endpoints and overlapping independent wheel views spanning every row.
Measure shift from the resulting frame positions. Log confirmation
separately from strict settle. An independent crop comparison cannot
certify an entire website or establish universal layout support.

| Local run | Queries / view ratio | Window-local physical x,y,w,h | Shift px × count | SD px | Strict / confirmed p95 ms | Total ms | PNG px |
|---|---|---|---|---|---|---|---|
| cert-100-chrome-mdn | 5 / 0.0334994 | 296,276,545,415 | 151 × 12 | 0 | 317 / 636 | 16010 | 545 × 2227 |
| cert-100-edge-mdn | 4 / 0.0335726 | 300,269,537,418 | 152 × 12 | 0 | 323 / 513 | 17015 | 537 × 2242 |
| cert-150-chrome-mdn | 4 / 0.0337579 | 443,414,820,624 | 160 × 12 | 0 | 290 / 635 | 17846 | 820 × 2544 |
| cert-150-edge-mdn | 5 / 0.0339021 | 449,403,808,629 | 160 × 12 | 0 | 269 / 478 | 13733 | 808 × 2549 |
| cert-100-chrome-left | 5 / 0.0499212 | 24,261,209,430 | 127 × 12 | 0 | 166 / 366 | 9549 | 209 × 1954 |
| cert-100-edge-left | 5 / 0.0502166 | 28,254,209,433 | 127–128 × 12 | 0.483 | 215 / 466 | 12639 | 209 × 1965 |
| cert-150-chrome-left | 5 / 0.0500263 | 35,391,313,647 | 160 × 12 | 0 | 204 / 466 | 13581 | 313 × 2567 |
| cert-150-edge-left | 5 / 0.0503545 | 41,380,313,652 | 160 × 12 | 0 | 227 / 486 | 13810 | 313 × 2572 |

All eight started at 0% in the selected pane. Finish drained a pending
step. Every exported pixel matched the independent wheel sequence and
all 96 joins were checked. No timeouts. Strict p95 and first-ten SD
passed separately per run. Confirmation exceeded 500 ms on three runs.
This is segment evidence only. The full articles, other responsive
layouts and arbitrary dynamic lists are unverified. Builds ran alongside
part of this batch. All desktop samples and profiles stay local.

### Windows maximized browser edges

2026-12-14, working tree on `5ac6b25e`, same live Debug setup as above,
default page zoom. Windows display scale varies. Require a visible direct
renderer child of the maximized root, same process, spanning the monitor
work area horizontally and reaching its bottom. Recheck it throughout.
Only identical UIA geometry or a one-pixel downward translation qualifies.
Use the intersection. Both initial Chrome 150% trials refused before input.
After the change the renderer starts at y=130 and ends at 1128 exclusive,
while UIA reports 131 to 1129. The visible crop starts at (0,131) and
measures 1897 × 997. At 100% it starts at (0,87) and measures 1905 × 1065.

Run `tests/ScrollCapture/verify_windows_segment.py --maximized` on each
`maxproof2` directory, adding `--sticky` for the fixed 48 CSS px header.
All four visible outputs matched overlapping independent desktop frames
from the bottom back to the start (240 wheel units per step). No timeout.
**None passed all whole-page gates.** Times are milliseconds.

| Chrome | UIA queries | Output px | Shifts px | Strict / confirmed p95 | Qt run | Failed gate |
|---|---:|---|---|---|---:|---|
| 100% sticky | 5 | 1905 × 1968 | 5 × 160 + 103 | 180 / 389 | 17329 | Short sample |
| 100% RFC 1149 | 4 | 1905 × 1669 | 3 × 160 + 124 | 173 / 399 | 14583 | Short sample |
| 150% sticky | 4 | 1897 × 2951 | 12 × 160 + 34 | 174 / 375 | 21495 | Incomplete last row |
| 150% RFC 1149 | 5 | 1897 × 2556 | 9 × 160 + 119 | 189 / 380 | 20241 | Short sample |

Only 150% sticky had ten equal nonterminal steps (SD 0). The 72 px
header appeared once, then 59 rows of 48 px and one of 47 px. Expected
height was 2952. The warning rerun checked the preview message and
produced an identical PNG SHA-256. Keep this a segment. Maximized Edge
still showed inset rounded bounds (4,80)–(1901,1148) and
(7,120)–(1891,1122). Its conservative 8 pt side margins and those of
restored Chrome remain outside the 2 pt gate.

With `SNAPTRAY_SCROLL_TEST_STOP=reject`, run both `drift` (moving side
column) and `change` (changing header) in both browsers at both scales.
All eight checks observed input, zero accepted joins, backend teardown,
no image and no preview. A file lock prevented the initial Chrome 100%
change launch. Its separate retry passed. A preflight refusal cannot
satisfy this test.

### Windows build checks

On `5ac6b25e` plus the maximized renderer changes, both build scripts
succeeded. The final Debug warning build and focused 12/12 (29.28 s)
passed, as did both Release offscreen checks. No full-suite rerun.

The working tree on `7ec0c1e3` passed both Windows build scripts and
the two Release offscreen checks below. With Qt bin first on PATH,
`ctest --test-dir build -R "^(ScrollCapture_.*|App_MainApplicationTrayMenu|App_ScrollCaptureClipboard|Docs_.*)$" --output-on-failure`
passed 12/12 in 29.43 s. The preceding physical pane milestone passed
the same selection in 27.23 s. This subset does not include the separate
hotkey suite timeout below.

For the 2026-12-14 working tree, both Windows build scripts succeeded.
With Qt bin first on PATH, `ctest --test-dir build -R ScrollCapture --output-on-failure`
passed 9/9 in 9.42 s. The Release tray and hotkey checks below passed
again with the offscreen platform. The 285-suite results below predate
the raw-view and stationary header changes.

The focused command with both Docs suites passed 12/13. Hotkey_HotkeyManager
exceeded 60 s twice, including an isolated CTest retry. Running
`build\bin\Hotkey_HotkeyManager.exe -o build/w265/keyfull.log,txt`
directly took 136.026 s with 38 passes, zero failures and one Linux-only
skip. The CTest timeout remains unresolved and unchanged. The rebuilt
Debug executable launched normally after restoring 125% display scale.

**Previous baseline**

`scripts\build.bat` and `scripts\build-release.bat` succeeded. After
prepending Qt bin to PATH, the [focused command](../scrolling-capture-handoff.md#4-verify-before-handing-off)
passed eight ScrollCapture tests plus the tray and clipboard suites.
Hotkey_HotkeyManager timed out during concurrent builds and passed alone
in 22.96 s under the same 60 s timeout. The desktop live test is opt-in
and was run separately above. Release passed both
`App_MainApplicationTrayMenu.exe -platform offscreen initialize_addsDelayedCaptureMenuAfterFullScreenCapture`
and `Hotkey_HotkeyManager.exe testGetConfigsByCategory_FilterCorrectly`.
The Release executable contains translated strings but no scroll shortcut
key, QML module or controller. Do not infer exposure from string matches.

On this host `scripts\run-tests.bat` reported no tests at its registration
check. With Qt bin first on PATH, `ctest --test-dir build -N` listed 285.
`ctest --test-dir build --interactive-debug-mode 0 --output-on-failure`
passed 284 in 1218.28 s, including the hotkey suite. Docs_SiteAnalytics
could not start due to an obsolete cached Node path. Reconfiguring with
`-DNODE_EXECUTABLE:FILEPATH=<installed node.exe>` and rerunning
`ctest --test-dir build -R "^Docs_" --output-on-failure` passed both docs
tests. All 285 suites passed across runs. The tray suite skips live capture
and native clipboard by default. The separate clipboard suite uses Qt
offscreen. W9 and W10 exercised the additional opt-in rejection checks
after rebuilding the tray test.

### Windows probe controls

Pre-integration schema 21 under `build/w265/`. Run
`build\bin\SnapTrayScrollProbe.exe measure --delay 1 --frames-dir <run>\frames --output <run>\results.jsonl --content-output <run>\content.png`
with the following flags. Default timing, raw pairs enabled.

- Chrome `wheel120` overhung the screen and failed before input.
  `wheel2` with `--scroll wheel-delta --amount 120 --repeats 10` timed
  out on seven steps including the clipped last one. `pct` with
  `--scroll pattern-set-percent --percent 0 --repeats 1` returned to
  the top. `small` with `--scroll pattern-small-increment --amount 1 --repeats 2`
  moved approximately 50 px per step. Neither yielded a strict settle.
- Edge `edge40` encountered a first-run dialog and found no target in
  three lookups. Guest `guest40` with `--scroll wheel-delta --amount 40 --repeats 10`
  found a target on query one. Whole-region matches 0/10, content
  83–84 px, SD 0.483 px, strict p95 312 ms. The seventh UIA reading
  implied 77.04 px against 83 px visually. The probe exported under its
  search window. This discrepancy fails the app's half-pixel check.
  The app uses no wheel fallback.

## Linux X11 beta

`ScrollCapturePlatform_stub.cpp` reports unavailable detection and injection.
No native scrolling trial is recorded. Keep Linux separate from the
Windows and macOS evidence. Record X11 and Wayland independently if
either is implemented.

## macOS Debug application

### Retained AX motion and desktop references

**2026-12-27, local changes on PR #555. Debug only.** The current Safari
and Chrome backend samples at least two distinct AX elements in the
selected area. It holds them across one input and renews them only after
checking the previous displacement. The signed relative displacement must
match the exact image shift within 0.5 physical pixel both for each step
and for total travel since the first accepted frame. A scrollbar fraction,
when present, must move in the same direction and stay consistent with
previous travel. Relative motion alone establishes neither endpoint.
The first usable AX hit stays bound across cursor parking and asynchronous
window measurement. An inner area without its own fraction is refused
to avoid chaining wheel events to the outer document. A stale inner AX frame cannot select a
different ancestor. A changed seed before input fails without output.

The AX viewport replaces the historical fixed insets. A reported permanent
scrollbar track is excluded. With overlay scrollbars the capture leaves
out the system scroller width on both sides, 17 pt on the test machine.
One point is always left out at the top and bottom. See the
[live runs](#live-runs-with-edge-margins) for the reasons.
ScreenCaptureKit supplies a separate shadowless window
image to measure translucent corners at the screen scale. Corner masks
remain at the ends only. Masked segments cannot qualify as complete.
A shadow, animated overlay or missing AX evidence can still cause a refusal.

**Offline checks.** Controller tests cover stale and delayed anchors,
disagreement with an outer fraction, range changes, retained partial
results, two-sided corner masks in both directions and rejection of a
late pixel on row 18 before a 125-row step. The controller rejects two
successive half-pixel errors in the same direction when the total error
reaches one pixel. The desktop verifier also checks the converse on
synthetic strips, where opposite rounding errors can hide a one-pixel
step error. No live browser result is inferred from these checks.

**Independent desktop procedure.** Use a fresh disposable window, the same
screen, zoom, viewport and scroll bar mode, and a separate run from
the export. Measure the viewport independently in global points and
the scroll offsets in physical pixels. Do not derive either from the
export. With the browser positioned at each measured offset, run the
following from the project root. Set the shell variables to the disposable
PID, measured rectangle, private reference directory and measured offset.
Use a new file for each sample. Only the target window may cover the crop.

```bash
SNAPTRAY_SCROLL_TEST_PID="$pid" SNAPTRAY_SCROLL_TEST_REGION="$x,$y,$w,$h" \
  SNAPTRAY_SCROLL_TEST_REFERENCE="$refs/$offset.png" \
  build/bin/App_MainApplicationTrayMenu scrollCaptureDesktopReference
```

The reference test checks the window identity and two equal grabs through
the same desktop capture path. It writes the independently supplied
rectangle and measured scale to a matching `<offset>.png.json` file.
It does not invoke the scroll controller.
Start at zero in reading order and cover the entire segment with overlapping
strips, including the final viewport. In another session run
`scrollCaptureLive` as described below, saving stdout and stderr to
`log` beside `segment.png`. Use `SNAPTRAY_SCROLL_TEST_STOP=stationary`
only for an expected unverified stationary stop. With Pillow 10 or later run
[the verifier](../../../tests/ScrollCapture/verify_mac_segment.py).

```bash
python3 tests/ScrollCapture/verify_mac_segment.py "$run" "$refs" --scale 2
python3 -B tests/ScrollCapture/test_verify_mac_segment.py
```

Pass `--up` for upward travel, independently measured fixed bands with
`--header` and `--footer`, and measured mask dimensions with
`--corners WIDTH TOP BOTTOM` in physical pixels. Preserve failed comparisons.
The verifier checks each rectangle against the logged target and reports
signed left, top, right and bottom deltas in points on a mismatch. The
pixel comparison requires identical rectangles. Record any nonzero
deltas separately against the 2 pt criterion. Different ICC profiles
fail even if the raw channels agree. Two untagged images are reported
as such. A match verifies only the given segment. Record endpoint evidence
separately. Compare the same desktop strips against
the original browser references before attributing differences to colour
conversion, rendering or reflow.

**Still open.** The original local evidence was unavailable and the test
desktop was locked. The four historical Chrome differences remain
unexplained. Safari and Chrome need references for sticky and nested
pages, cover and focus controls that work on macOS, first-permission
controls, references and full-length runs for the public sites and
non-Retina safety coverage. No Beta decision or reliability estimate.

### Live runs with edge margins

**2026-12-28, working tree on `1436908b`. Debug only.** macOS 27.2.1 arm64,
Retina 2×, automatic overlay scrollbars, Qt 6.12.1, unlocked desktop.
Safari and a Chrome Stable instance with a fresh profile, each in a
960 × 720 pt window at (100, 80) showing the ordinary mode of
[the article fixture](../../../tests/ScrollCapture/fixtures/windows-article.html).
`App_MainApplicationTrayMenu scrollCaptureLive` drove every capture.

**Before the change.** Both browsers refused the first step with
"Scrolling stopped. Cannot verify the scroll distance." Chrome did so
in 4 of 4 runs and Safari in 1 of 1. Chrome had scrolled 128 pt each
time, read through CDP. Comparing the frame pairs at the true 256 px
shift located the rows and columns that did not move with the content.

| Stationary pixels | Location at 2× | Cause |
|---|---|---|
| Overlay scroller thumb | Columns 1902–1915 of 1920 in Chrome, 1902–1913 in Safari | Drawn after each step. It was still visible when the frame became stable |
| Safari left strip | Columns 0–13 | Appears when the pointer rests 5 pt inside the left edge, which is where the backend parks it. Absent with the pointer in the middle |
| Top row | Row 0 in Safari | Row under the toolbar |
| Bottom rows | Last 2 rows in Safari, last row in Chrome | Window stroke |

The margins above remove these from the capture and from the output.
The left and right margins exceed the 2 pt bounds criterion by design.
Before the change the frames carried masked blocks about 24 pt wide in
both bottom corners. The narrower frames showed none in these runs.

**After the change.** Every run joined 12 steps and exported 1852 × 3836 px,
the 1920 pt document less one point at each end.

| Browser | Direction | Runs | Coverage label | Output |
|---|---|---:|---|---|
| Chrome | Down | 3 | Stopped early, endpoint unverified | Byte-identical PNGs |
| Chrome | Up | 1 | Stopped early, endpoint unverified | Identical to the downward PNG |
| Safari | Down | 2 | Reached the bottom · partial capture | Byte-identical PNGs |
| Safari | Up | 1 | Reached the top · partial capture | Identical to the downward PNG |

Chrome needed `SNAPTRAY_SCROLL_TEST_STOP=stationary`. Its retained AX
frames did not report the final 7 pt step, so the endpoint stays
unverified. Chrome also logged one or two "position mismatch" retries
per run where the AX offset had not yet changed. Each retry passed.
Chrome ended at `scrollY` 1287 after downward runs and 0 after the
upward run.

`./scripts/run-tests.sh App ScrollCapture` passed 12 of 12. The full
suite was not run.

**Sticky and nested modes, same day and setup.** One run per row unless
noted. Chrome positions were read through CDP before and after.

| Browser | Fixture mode | Direction | Result |
|---|---|---|---|
| Chrome | `sticky` | Down | 12 joins, 1852 × 3932 px. Header band once, rows 0–93. Endpoint unverified |
| Chrome | `sticky` | Up | Identical to the downward PNG |
| Safari | `sticky` | Down | 13 joins, 1852 × 3932 px. Header band once. Reached the bottom · partial capture |
| Safari | `sticky` | Up | Identical to the downward PNG |
| Chrome | `inner` | Down | 15 joins, then "Scrolling stopped. Cannot verify the scroll distance." The pane went 0 → 1500 and the document stayed at 0 |
| Safari | `inner` | Down | Refused after one step: "Scroll position does not match the capture." No image |
| Chrome | `outer` | Down | Refused at attachment: "The area is too small, spans screens, or is obstructed." |
| Safari | `outer` | Down | 16 joins, 1852 × 4780 px. Reached the bottom · partial capture |
| Chrome | `conversation` | Down | Refused at attachment, same message |
| Safari | `conversation` | Down | Refused at attachment, same message |

- **Chrome inner pane.** The capture area was the whole web view,
  `QRect(117,168 926x631)`, not the pane. The header above the pane and
  the outer rows below it were kept as fixed bands and the pane rows
  were joined between them. The test stops on the final notice, so no
  PNG was saved. Decided on 2026-12-28: this composite is an acceptable
  partial result. It need not be refused like Safari's.
- **Unchanged refusals.** Chrome `outer`, Chrome `conversation` and the
  15-join Chrome `inner` run behave the same on `1436908b` without the
  margins.
- **Cut content.** The fixture's header text starts at the left edge.
  The 17 pt margin cuts its first letter. Pages with content flush to
  an edge lose it. Decided on 2026-12-28: this cost is accepted.
- **Cursor window.** In one series every run stopped before selection
  because `targetAt` returned no target. A Window Server window named
  `Cursor`, 28 × 40 pt at the top layer, lay inside the test area under
  the resting pointer. It disappeared when the pointer moved away.
  Not investigated further.
- Safari drops the query string of a `file:` URL opened from the
  command line. Its modes were run from copies of the fixture with the
  mode fixed in the script. Safari positions were not read independently.

**Independent desktop references, same day, `main` with the margins.**
Ordinary mode. Each export and its references came from separate
browser sessions, following the procedure above. Pillow 13.0.0 ran
[the verifier](../../../tests/ScrollCapture/verify_mac_segment.py)
with `--scale 2`.

| Browser | Export | Capture rectangle (pt) | Reference offsets (px) | Verifier |
|---|---|---|---|---|
| Chrome | 1852 × 3836 px, 12 joins | 117,168 926 × 631 | 0, 512, 1024, 1536, 2048, 2560, 2574 | Exact segment, ICC matched |
| Safari | 1852 × 3836 px, 12 joins | 117,251 926 × 548 | 0, 512, 1024, 1536, 2048, 2560, 2740 | Exact segment, ICC matched |

- Strict settle p95 was 133 ms in Chrome and 83 ms in Safari.
  Confirmation p95 was 304 ms and 248 ms.
- The verifier reports the ten-step SD as insufficient. The 60-row
  fixture gives 12 joins, and the last one is shorter.
- Chrome offsets were set through CDP and read back before each
  reference. Chrome used `SNAPTRAY_SCROLL_TEST_STOP=stationary`.
- Safari offsets were set, not measured: the first six by a `scrollTo`
  on load in a copy of the fixture, the last with the End key.
  A first attempt at the last offset by `scrollTo` on load stopped at
  2580 px. That image was replaced. It also equals the export at 2580 px.
- A match verifies the segment only. Neither endpoint is established.

**Interruption controls, same day, `main` at `540941ca`.** Same window
and fixture. One run per cell.

| Control | Chrome | Safari |
|---|---|---|
| `STOP=finish` after the first join | 1852 × 1774 px, Stopped early | 1852 × 1608 px, Stopped early |
| `STOP=cancel` | No image, no preview | No image, no preview |
| `STOP=reject`, `change` mode | Refused after input, no image | Refused after input, no image |
| `STOP=reject`, `drift` mode | Refused after input, no image | Refused after input, no image |
| Another application opened 6 s into the `long` fixture | Stopped after 3 frames: "Scrolling stopped because the source changed." | Stopped after 8 frames: "The window is obstructed, moved, or unreadable." |

- Both refusals read "Scrolling stopped. Cannot verify the scroll distance."
- The application switch used `open -a` on a terminal that covers the
  screen. It tests loss of focus and cover together. The verified joins
  stayed in the preview. The default test mode then fails on the notice,
  so no PNG was saved.
- `STOP=cover` and `STOP=focus` gave no result on macOS. The capture
  ran to the end of the page in both. The harness's blocker window never
  became active, and nothing shows that it was on screen while another
  application was in front. This is a limit of the test on macOS.
- `STOP=reject` with `grow` mode did not refuse in Chrome. The page
  added ten rows on the first scroll and the capture went on to a
  preview after 13 joins, ending at `scrollY` 1607. Whether a refusal
  is expected here on macOS is not established.

**Public pages, same day.** The [twenty URLs](#twenty-site-cdp-trial) in
order, 960 × 720 pt window at (100, 80), not maximized, test point
(605, 440), `SNAPTRAY_SCROLL_TEST_STOP=classify`. Chrome used one fresh
profile for all sites. Safari was restarted for each site. One run each.
No independent reference was taken, so a delivered segment is not a
verified image.

| Outcome | Chrome | Safari |
|---|---|---|
| Segment delivered | 5: Rust, SQLite, GNU, IETF, Debian | 3: W3C, SQLite, IETF |
| Refused after input, no image | 4: Python, Linux kernel, Qt, NumPy | 9: MDN, Python, Git, GNU, Qt, Chrome, Playwright, Debian, NumPy |
| Refused at attachment | 9: RFC 1149, MDN, Git, Go, Chrome, Playwright, Mozilla, Apple, GitHub | 3: RFC 1149, Mozilla, GitHub |
| Refused before input | 1: W3C, "Cannot scroll this area." | 0 |
| Not classified | 1: Wikipedia | 5: Wikipedia, Rust, Go, Linux kernel, Apple |

- Delivered segments were 1852 × 1774 px in Chrome and 1852 × 1608 px in
  Safari, all labelled Stopped early.
- Refusals at attachment read "The area is too small, spans screens, or
  is obstructed.", except Chrome's own site: "No scrollable area found."
- Refusals after input read "Cannot verify the scroll distance", or
  "the source changed" for the Linux kernel page in Chrome and for Git,
  Chrome and NumPy in Safari.
- Not classified: one join was accepted and the capture was then neither
  finishable nor failed within the harness's 6.5 s (Wikipedia in Chrome;
  Rust, Go and Apple in Safari). Safari's Wikipedia run kept one join
  and stopped with "the source changed". Safari's Linux kernel run
  stopped in the harness before selection because the window under the
  test area was not Safari's.
- The same sites were not run on the revision before the margins, so
  the effect of the margins on these refusals is unknown.

**Pages without AX anchors, same day.** Five of the nine Chrome refusals
at attachment came from one check: fewer than two AX text frames could
be bound as anchors. Git and Apple bound them at the start and lost them
after the first step. A browser page without anchors is now captured
from pixels alone, as other applications are, and anchors that cannot be
rebound are released. While anchors are reported they must still agree
with every step. A page without anchors gets no fixed bands, so a sticky
header is refused. The controller change is shared with Windows and was
not run there.

| Chrome outcome, one run each | Before | After |
|---|---|---|
| Segment delivered | 5 | 7: adds RFC 1149 and W3C |
| Refused at attachment | 9 | 2: MDN, Chrome |
| Refused before input | 1 | 0 |
| Refused after input, no image | 4 | 10 |
| Not classified | 1 | 1: Wikipedia |

- MDN is refused because the test point is on a document button. The
  Chrome site finds no scroll area before the timeout. Cause unknown.
- Eight of the ten refusals after input read "Cannot verify the scroll
  distance". Their causes were not examined.
- Safari was not rerun.

**Fixed bands from pixels, same day.** Fixed bands no longer need a
reported position. Up to 48 px beside a band may be shaded by it: those
rows are left out of every comparison and appear once in the export. A
row there that did not change between the two frames is still treated as
a changed bar and refused. Both changes are in the shared controller and
were not run on Windows.

| Chrome outcome, one run each | Without anchors | With pixel bands |
|---|---|---|
| Segment delivered | 7 | 12: adds Python, Go, Playwright, Mozilla, GitHub |
| Refused at attachment | 2 | 2: MDN, Chrome |
| Refused after input, no image | 10 | 5: Git, Linux kernel, Qt, Apple, NumPy |
| Not classified | 1 | 1: Wikipedia |

- Before the change Python, Playwright and Mozilla differed only in the
  5, 6 and 21 rows under a sticky header. Go and GitHub matched fully
  outside their bands.
- Git and NumPy have a fixed side column. Qt has a floating button and
  Apple a region that changes mid-page. These stay refused.
- Runs to the end with `STOP=stationary`: Python 67 joins,
  1852 × 17905 px, `scrollY` 8322 of 8321. Go 9 joins, 1852 × 3181 px.
  Mozilla and GitHub stopped after 3 joins with "A fixed header or
  footer changed." and kept the verified rows.
- The ordinary and sticky fixtures still export 1852 × 3836 px and
  1852 × 3932 px in 12 joins. The `change` mode is still refused.
- No independent reference was taken for the public pages. The top and
  bottom of the Python export were inspected by eye only.
- Safari was not rerun.

**Side columns, same day.** When the first step fails twice, the
controller estimates travel in 16 vertical strips, keeps the longest run
that agrees, and cuts off each edge up to its last pixel that did not
travel with that run. Later frames are cropped to the same columns. Blank
margins are kept. The export is then narrower than the capture rectangle,
and a header above the cut column is cut with it. In the shared
controller, not run on Windows.

| Chrome outcome, one run each | With pixel bands | With side columns |
|---|---|---|
| Segment delivered | 12 | 14: adds Git, NumPy |
| Refused at attachment | 2 | 2: MDN, Chrome |
| Refused after input, no image | 5 | 3: Linux kernel, Qt, Apple |
| Not classified | 1 | 1: Wikipedia |

- The side columns of Git and NumPy were not stationary. Every column
  changed between the two frames, so a search for unchanged columns
  found nothing. The strips did.
- Git: 406 px cut on the left. To the end with `STOP=stationary`:
  80 joins, 1446 × 21455 px, `scrollY` 10097 of 10096. The top was
  inspected by eye. The site header is cut at the left edge.
- NumPy: 494 px cut on the left and 56 px on the right. A run to the end
  stopped after 3 joins with "the source changed" and kept those rows.
- Qt and Apple are cropped and still refused.
- The `drift` fixture mode is no longer refused. Its drifting column is
  cut off (140 px left, 334 px right) and the article is captured in 12
  joins. `change` is still refused. The ordinary, sticky and sidebar
  fixtures export the same sizes as before.
- No independent reference was taken. Safari was not rerun.

**Safari with the three changes, same day, `main` at `7edb0912`.** Same
twenty URLs and settings as the first Safari batch. One run each.

| Safari outcome | Before | After |
|---|---|---|
| Segment delivered | 3 | 9: RFC 1149, W3C, Rust, Go, SQLite, Playwright, Mozilla, GitHub, IETF |
| Refused at attachment | 3 | 0 |
| Refused after input, no image | 9 | 8: MDN, Git, GNU, Linux kernel, Qt, Chrome, Debian, NumPy |
| Not classified | 5 | 3: Wikipedia, Python, Apple |

- Git, Linux kernel, Chrome and NumPy read "the source changed". That
  comes from reading the position, not from pixels. Chrome has one such
  page.
- MDN, GNU, Qt and Debian read "Cannot verify the scroll distance". MDN
  (343 px left) and Qt (138 px right) were cropped first. GNU and Debian
  are delivered in Chrome.
- Wikipedia and Apple kept one join and stopped. Python kept two and
  ended with "The view changed after the last verified frame."
- No independent reference was taken.

**Anchors that disagree, same day.** "The source changed" on the four
Safari pages was not a change of source. Each page has a fixed side
column. Anchors bound in both the column and the article stopped
agreeing after a step, so no relative offset could be read. The macOS
backend now releases such anchors and the pixel checks carry the
remaining steps. Only those pages were rerun.

| Page | Safari before | Safari after |
|---|---|---|
| Git | The source changed | Delivered, 406 px cut on the left |
| Linux kernel | The source changed | Delivered, 453 px cut on the left |
| NumPy | The source changed | Delivered, 494 px left and 56 px right |
| Chrome | The source changed | 506 px cut, then "Cannot verify the scroll distance" |

- Counting these, Safari delivers 12 of 20. The other sixteen pages were
  not rerun.
- The Linux kernel page is delivered in Chrome too, which makes 15.
- Chrome's ordinary and sticky fixture exports are byte-identical to the
  earlier ones. `change` is still refused.

**Safari, all twenty pages again, same day, `main` at `322c78de`.**
One run each.

| Safari outcome | First batch | After the first three changes | Now |
|---|---|---|---|
| Segment delivered | 3 | 9 | 12: adds Git, Linux kernel, NumPy |
| Refused at attachment | 3 | 0 | 0 |
| Refused after input, no image | 9 | 8 | 5: MDN, GNU, Qt, Chrome, Debian |
| Not classified | 5 | 3 | 3: Wikipedia, Python, Apple |

- All five refusals read "Cannot verify the scroll distance". "The
  source changed" no longer appears.
- Wikipedia kept one join. Python and Apple kept two and ended with
  "The view changed after the last verified frame."
- GNU and Debian are delivered in Chrome and refused here. Cause not
  examined.
- No independent reference was taken.

**Safari hover after a wheel event, same day.** GNU and Debian differed
from Chrome in one block of 64 and 44 rows at the clicked position: a
menu item and a link row drawn in their hover style. Safari takes the
location of the wheel event as the pointer and restyles whatever scrolls
under it. The macOS backend now posts a pointer move at the parked
position after each wheel event. All twenty pages were rerun, once each.

| Safari outcome | Before | After |
|---|---|---|
| Segment delivered | 12 | 16: adds Python, GNU, Apple, Debian |
| Refused after input, no image | 5 | 3: MDN, Qt, Chrome |
| Not classified | 3 | 1: Wikipedia |

- Sending the wheel event at the left edge instead did not work. That
  point does not reach the scroll area in Safari.
- The move is posted only while the pointer is still where the backend
  parked it. A pointer moved by the user during the capture is not
  covered.
- Chrome's ordinary and sticky fixture exports are byte-identical to the
  earlier ones. `change` is still refused.
- No independent reference was taken.

**Chrome, all twenty pages again, same day, `main` at `b0e556f0`.**
One run each, after the Safari hover change.

| Chrome outcome | First batch | Now |
|---|---|---|
| Segment delivered | 5 | 15 |
| Refused at attachment | 9 | 2: MDN, Chrome |
| Refused before input | 1 | 0 |
| Refused after input, no image | 4 | 2: Qt, Apple |
| Not classified | 1 | 1: Wikipedia |

- Delivered: RFC 1149, W3C, Python, Rust, Git, Go, SQLite, GNU, Linux
  kernel, Playwright, Mozilla, GitHub, IETF, Debian, NumPy.
- Safari delivers 16 and Chrome 15. MDN, Qt, the Chrome site and
  Wikipedia fail in both. Apple is delivered in Safari only.
- These are classifications after one or two steps. Only Python, Go and
  Git were run to the end, in Chrome. No independent reference was taken.

**Runs to the end, same day, `main` at `b0e556f0`.** Every page that
delivered a segment was run once with `STOP=stationary` until it stopped.

| Outcome | Chrome, 15 pages | Safari, 16 pages |
|---|---|---|
| Reached the end of the page | 12 | 13 |
| Stopped early, verified rows kept | 3 | 3 |

- Chrome: the final `scrollY` equalled the page maximum on the 12 pages.
  The longest were GNU at 88 joins and 1852 × 23576 px, Git at 79 joins
  and Linux kernel at 76. A run took 8 to 56 s.
- Safari: the app labelled the 13 pages "Reached the bottom · partial
  capture". No independent position was read. The harness expected
  "Stopped early" and saved no PNG for them.
- Mozilla in Chrome and GitHub in both browsers stopped after 2 joins
  with "A fixed header or footer changed." Mozilla's header slides away
  on the way down. GitHub's header shows the current section name.
- NumPy stopped at the 128-step limit in both browsers, in Chrome at
  `scrollY` 15628 of 41660.
- Playwright stopped after 7 joins in Safari with "The source window or
  its contents changed." The cause was not found.

**Bars that change, same day, working tree on `9426d891`.** Only the macOS
browser backend reported `supportsChangingBands` in that revision.
Windows kept the strict rules and was not run.

- A band only has to be stationary on the first join. Later it may
  change or leave. The export shows the leading band as it first
  appeared and the trailing band as it last appeared.
- When the strict split fails on the first join, the longest run of rows
  that travelled together becomes the body if it covers half the frame.
  The rows above and below become bands. This takes in a progress strip
  or a floating button.
- A bar that arrives after the first join narrows the body. Rows
  verified before it are kept and the bar is left out.
- The body is still compared pixel for pixel on every join.
- The step limit is 512. The 64 Mi-pixel image limit now ends a long
  page with "Capture limit reached."

| Chrome, one run each to the end | Before | After |
|---|---|---|
| Reached the end of the page | 12 | 15: adds Qt, Mozilla, GitHub |
| Stopped early, verified rows kept | 3 | 3: Wikipedia, Apple, NumPy |
| No image | 5 | 2: MDN, Chrome |

- Qt took 86 joins to 1852 × 20404 px, Mozilla 57 joins to
  1852 × 15664 px and GitHub 60 joins to 1852 × 15596 px. Each ended at
  the page maximum `scrollY`.
- NumPy took 202 joins and 51366 rows before the image limit, at
  `scrollY` 25176 of 41660.
- Wikipedia and Apple stopped after 1 join with "Scrolling stopped.
  Cannot verify the scroll distance." Wikipedia gains a sticky header
  and a sticky side panel after the first step. Apple has a region that
  changes mid-page.
- MDN fails at attachment with the test point on a button. The Chrome
  site exposes no scroll area at the test point.
- IETF, Debian and NumPy were last run before the late-bar and loose
  split were added. IETF reached the end in 37 joins and Debian in 30.
  Their rerun was blocked by a locked screen.
- The ordinary and sticky fixtures still export the same PNG bytes,
  1852 × 3836 px and 1852 × 3932 px. The `change` mode is now delivered
  at 1852 × 3932 px with the header as first shown. It was refused
  before.
- Safari was not rerun with these changes.
- No independent reference was taken. Only the top and bottom of the
  `change` export were inspected by eye.

**Not covered.** Sticky and nested references,
the ten-step motion sample, public site references, permanent scrollbars,
right-to-left pages, other window sizes and non-Retina displays.
The evidence is local under `build/mac265/live-20261228/`.

### Recorded runs checked offline

**2026-12-28, tools from the working tree on `e026ba04`.** The screen was
locked, so nothing was captured. The 400 run folders of the day's live
sessions were copied to `build/mac265/live-20261228/runs/`. They come
from several builds between `1436908b` and the #578 branch, so they are
regression material and not a same-revision acceptance run.

`mac_matrix.py check` compared every accepted frame with the saved
segment in each of the 197 folders that hold an image.

| Result | Runs | Meaning |
|---|---:|---|
| Exact | 132 | Every accepted frame equals the segment at its rows |
| Bands | 65 | Frames differ from the segment only in rows at the top or bottom of the frame |
| Repeated content | 0 | No varied block of 24 rows or more repeats at the step distance |
| Unreadable | 0 | |

The band heights are constant per page across builds: 83 px at the top
for Python, 124 px for Playwright, 132 px for Mozilla, 266 px for NumPy,
298 px for GitHub, 198 px at the top and 162 px at the bottom for Qt,
145 px at the bottom for Go, and 94 px for the sticky fixture on the
leading edge in both directions. These are the rows the controller
treated as fixed bars. The check does not say whether that was right.

The top, middle and bottom 1500 rows of the Qt, Mozilla and GitHub
exports from the last Chrome batch were inspected by eye. Each shows the
page header once at the top, body text in the middle and the page footer
at the end. The rows between those three samples were not inspected.

**Not covered.** No independent reference, so no run is classified as
complete or article. Frames of refused runs were not analysed. The four
historical Chrome differences in
[automatic window evidence](#automatic-window-evidence) could not be
traced because `build/mac265/auto/` is no longer on the machine.

### macOS public-page matrix

[`mac_matrix.py`](../../../tests/ScrollCapture/mac_matrix.py) runs the
20 pages in [`public-sites.csv`](../../../tests/ScrollCapture/fixtures/public-sites.csv)
in Chrome and Safari, three trials each, 120 captures per display
setting. Every trial starts a new browser session in a 960 × 720 pt
window at (100, 80) and saves the harness log, accepted frames, segment
and a `run.json` with revision, browser version, scale and timings.
Chrome also records `scrollY` and its maximum through the debugging
port after the capture. Safari is quit before and after each trial.

```bash
python3 tests/ScrollCapture/mac_matrix.py run build/mac265/matrix-<revision> --quit-safari
python3 tests/ScrollCapture/mac_matrix.py run build/mac265/matrix-<revision> --site 01 --retry --quit-safari
python3 tests/ScrollCapture/mac_matrix.py check build/mac265/matrix-<revision>/chrome/00-RFC-1149/1
python3 tests/ScrollCapture/mac_matrix.py summarize build/mac265/matrix-<revision> --frames --csv runs.csv
python3 -B tests/ScrollCapture/test_mac_matrix.py
```

- `run` refuses a locked screen and never overwrites a trial. Running
  it again continues an interrupted matrix. `--retry` adds a numbered
  retry beside the first attempt.
- `check` and `--frames` need Pillow 10 or later.
- Compare each image with an independent reference, then write one of
  `complete`, `article`, `partial`, `wrong-image`, `wrong-target` or
  `wrong-endpoint` to `verdict.txt` in the trial folder.
- `summarize` counts first attempts only. Usable means a `complete` or
  `article` verdict. Images without a verdict, refusals and timeouts
  stay in the denominator. The weighted rate gives each site the same
  weight. Retries are counted apart.

The offline parts are tested: log parsing, the frame check, the
accounting, the dry run, the locked-screen refusal and the
debugging-port reader against headless Chrome.

**Chrome, 2026-12-29, `main` at `81cd90e1` plus the harness fix below.**
MacBook Air M3, macOS 27.2.1, built-in display at 2×, Chrome
159.0.8154.113. 60 first attempts, no retries. The three trials of a
site gave the same outcome, and the same image size where an image was
saved.

| Outcome | Sites | Trials |
|---|---|---|
| Reached the end of the page | 15 | 45 |
| Stopped at the image limit | 1: NumPy | 3 |
| Stopped early, no PNG saved by the harness | 2: Wikipedia, Apple | 6 |
| Refused before input | 2: MDN, Chrome Developers | 6 |

- On the 15 pages the final `scrollY` equalled the page maximum, give or
  take one CSS pixel. The image height was 2 × (maximum `scrollY` +
  631 pt viewport), within one row. The longest were GNU at 88 joins and
  1852 × 23576 px, Qt at 86 and Git at 79. A run took 11.5 to 51.4 s.
- `check` passed on all 48 images, with no repeated run of rows. 27
  were `exact` and 21 `bands`: Python 83 rows at the top, Playwright
  124, Mozilla 132, NumPy 266, GitHub 298 top and 94 bottom, Qt 198 top
  and 162 bottom, Go 145 bottom.
- NumPy stopped after 203 joins at 1852 × 51542 px with "Capture limit
  reached.", at `scrollY` 25140 of 41660, in 86 s.
- Wikipedia stopped after 1 join with "The source window or its
  contents changed." Apple stopped after 5 joins in one trial and 1 in
  the other two, at `scrollY` 746 and 223, with "Scrolling stopped.
  Cannot verify the scroll distance." The app keeps the verified rows.
  The `stationary` harness mode accepts only the two expected endings
  and saved no PNG.
- MDN was refused with "The area is too small, spans screens, or is
  obstructed." and the Chrome site with "No scrollable area found."
- No image was compared with an independent pixel reference, so no
  `verdict.txt` was written and the usable rate is not filled in. The
  page height from Chrome is the only independent measure.

**Safari, same day, branch at `a1f2c0d6`.** Same machine and display,
Safari 27.2, quit before and after each trial. 60 first attempts, no
retries. Safari exposes no page position to the runner, so the end of
the page rests on the app's own label.

| Outcome | Sites with this outcome in all three trials | Trials |
|---|---|---|
| "Reached the bottom · partial capture" | 15 | 49 |
| Stopped at the image limit | 1: NumPy | 3 |
| Stopped early, no PNG saved by the harness | 1: MDN | 6 |
| Failed with no rows kept | none | 2 |

- Three sites changed between trials. Wikipedia reached the bottom once
  (102 joins, 1852 × 16947 px) and twice stopped after 1 join with "The
  source window or its contents changed." GNU reached the bottom once
  (88 joins) and twice failed before the first join with "Scrolling
  stopped. Cannot verify the scroll distance." Qt reached the bottom
  twice (95 joins) and once stopped after 1 join with "The source
  window or its contents changed." The causes were looked into the
  same day:
  - Wikipedia shows a pulsing blue dot under the bookmark icon, about
    18 pt wide, 28 pt below the top of the captured area. A frame can
    hold still for the settle time and then differ before the next
    step. Three more trials stopped the same way, each with the changed
    pixels inside that dot. Chrome's three stops on this page carry the
    same message. The dot leaves the view after the first step, which
    is why a run that gets past it reaches the bottom.
  - gnu.org stopped answering during the matrix. Safari showed an empty
    page, which is what the two failed trials captured. They are tool
    failures, not product results. `run` now waits until Safari reports
    the page's URL and a loaded web area, and records a site that does
    not answer as a setup error.
  - Qt reached the bottom in 14 further trials and the stop did not
    recur. Cause not found.
- MDN stopped after 10 joins in every trial with "Scrolling stopped.
  Cannot verify the scroll distance."
- The Chrome site and Apple reached the bottom in Safari (99 and 34
  joins). Neither delivered a full image in Chrome.
- `check` passed on all 52 images, with no repeated run of rows.
  Playwright keeps 532 rows at the top here against 124 in Chrome.
  Not inspected by eye.
- Image heights equal Chrome's on RFC 1149, Playwright, GitHub and
  NumPy, and are within 9 rows on Python, Rust, Go, Linux kernel, Qt,
  IETF and Debian. W3C, Git, SQLite, GNU and Mozilla differ by 36 to
  198 rows.
  The browsers lay these pages out differently, so this is no proof
  either way.
- A run to the bottom took 8.1 to 50.2 s. NumPy took 223 joins and 96 s
  to the image limit.
- No image was compared with an independent pixel reference.

The Safari evidence is local under `build/mac265/matrix-a1f2c0d6/`.

Two faults in the tooling showed up on the first live run and are fixed:

- The harness grabbed the controls window for `hud.png` after a
  one-join capture had already closed it, and crashed on Wikipedia. The
  system's crash dialog then covered the test window, so 35 trials of
  that first run found no target. That run is discarded.
- `mac_window place` took a 161 × 22 pt status bubble for the browser
  window on one Go trial. It now takes a standard window.

The Chrome evidence is local under `build/mac265/matrix-62562e2d/`.

**Animated areas, both browsers, same day, branch at `e1ab3762`.** Same
machine, display and browser versions. 120 first attempts, no retries.
The capture now tolerates small animated areas in Chrome and Safari as
the [design](../../superpowers/specs/2026-12-29-scroll-capture-animated-spots-design.md)
describes. The log line `SCROLL_TEST_SPOTS` and the `spots` column give
the number of areas a capture counted.

| Page | Before | Now |
|---|---|---|
| Safari Wikipedia | 1 of 3 reached the bottom | 2 of 3, 1852 × 16947 px, 102 joins, one area in the notice |
| Safari Qt | 2 of 3 | 3 of 3 |
| Chrome Wikipedia | 0 of 3, no join | 0 of 3, one join, one area counted |
| GNU, both browsers | Chrome 3 of 3, Safari 1 of 3 | not measured: gnu.org did not answer |
| Safari Git, trial 2 | 21408 rows | 21306 rows |

- The other 18 Chrome pages and 16 Safari pages gave the same outcome,
  coverage label and image height as in the two blocks above, in all
  three trials. Only the two Wikipedia pages counted an area.
- Chrome Wikipedia passes the pulsing dot and then stops on the second
  step with "Scrolling stopped. Cannot verify the scroll distance." A
  contents button of about 39 × 44 pt appears at the top left after the
  first scroll and stays, and the text of a figure caption on the right
  is drawn slightly differently. Neither changes while the page rests,
  so neither is an animated area. Not fixed.
- The first Safari Wikipedia trial stopped after six joins with "The
  window is obstructed, moved, or unreadable." Cause not found. Three
  trials of the same page at `8e028854` all reached the bottom.
- Safari Git trial 2 is the first 21306 rows of the other two images,
  apart from the site's random tagline in the first 59. The scroll bar
  reported the bottom there, and its fraction one step earlier fits a
  document 102 rows shorter. The missing rows are empty space below
  the footer. Cause not found.
- gnu.org timed out for `curl` from this machine twice at 25 s. Chrome
  showed its error page, which has no scrollable area. Safari was a
  setup error.
- `check` passed on all 98 images, with no repeated run of rows. Not
  inspected by eye. No image was compared with an independent pixel
  reference.
- A run to the end took 11.5 to 48.2 s in Chrome and 8.1 to 50.2 s in
  Safari. NumPy took 87 and 98 s to the image limit.

The review of the pull request changed the code after this matrix: each
place is timed by itself while a frame settles, an area is expected in
one place only after the first join, a known area may change during a
probe, a probe's result holds for the second check of a step, and a
repair beyond the limits fails the step. No page was captured again
with those changes. The numbers above describe `e1ab3762`.

The later changes to position retries, sparse sidebars and fixed controls
still need a live macOS check. Repeat Git, NumPy, Qt and Wikipedia in
Safari and Chrome on the same revision. Record the revision, browser,
display scale, outcome, image width and height, and the rows and columns
cropped from each edge. Compare the first and last visible content with
independent screenshots.

A first matrix at `5db42db0` found a regression, fixed in `8e028854`.
Safari Playwright went from 3 of 3 to 0 of 3 with "The source window or
its contents changed." and five areas counted. The pointer rests on the
page, and the copy button of a code block and the link mark of a heading
fade in under it. Each fade was taken for an animated area. A small
change in a new place must now last longer than 600 ms. Safari
Playwright is back at 3 of 3 with 17 joins and 532 rows kept at the top.

The evidence is local under `build/mac265/matrix-e1ab3762/`.

### Historical Debug entry

**2026-12-13, working tree on `4c531c4e`.** Window attachment and
automatic scrolling replace manual rectangle capture in the Debug tray.
Neither browser extension nor debugger is used.

```bash
./scripts/build.sh
open build/bin/SnapTray-Debug.app
```

Quit an older Debug instance first. Allow Screen Recording and Accessibility
for SnapTray-Debug in macOS settings. Choose **Scrolling Capture (Debug)**
or **長截圖（Debug）** in the tray. The optional hotkey is unassigned.

- For the automatic checks, select **Auto down** and click inside the article or message
  list. Shift-click to capture upward. Start at the desired position.
  Keep the window visible on a single screen. Do not scroll or switch
  windows during capture.
- A click locks the PID, window ID and bounds. After activating that
  window, resolve the innermost AX scroll area under the click, including
  an explicitly identified AXApplicationLog. Poll up to 4.5 s on cold
  launch. If Chrome initially exposes only a placeholder, temporarily
  request its enhanced accessibility tree. Release that request on
  completion, cancellation or failure. Track AX document identity and
  URL when available without recording the URL.
- Keep the toolbar outside the viewport. The pointer can be parked at
  the source margin to avoid hover popups and is restored only if still
  parked. Wheel events target the original AX hit point. Each event
  requires a new hit identifying the retained element. The step is at
  most 128 pt or a quarter of the measured crop. A different window,
  changed position evidence or a broken seam stops the attempt.
- Wait for the automatic stop, choose **提前完成** after the first verified
  join, or cancel with the toolbar, tray action or Escape if registered.
  A pending step must settle before early completion. The attempt limit
  is 128 accepted pairs. After 1.4 s without motion, only an existing
  verified segment may enter final checks. No movement alone is never
  endpoint proof. A result retains the partial-range label.
- Preview in reading order and explicitly copy, save or pin. The source
  remains at the last position. Native input never auto-reverses.

### Automatic window evidence

macOS 27.2.1 arm64, Chrome Stable 158, Qt 6.12.1, 2×, isolated 960 × 720 pt
window. The native tray integration test clicks once at a verified point.
Playwright opens the controlled tab and reads the final position. Only
SnapTray sends scroll events. The opt-in live test checks PNG reload
against the preview and creates a real pin.

Direct process delivery left Chrome at y=0. A continuous pixel wheel
routed to the original point moved it by 128 pt. Two raw first-pair
comparisons each failed at 25,877 pixels concentrated in the first
14 and last two physical rows. That build excluded
7 pt at the top of a full-width view, reserved 8 pt at window edges
and 16 pt on the right for scrollbars. This intentionally captures an
inset segment. Text at those edges may be omitted. It does not meet
the four-edge full-page criterion. All pixels inside the crop still
have to agree. Normalizing upward frames vertically before assembly and
flipping the final result back preserves reading order.

Cold AX lookups while the picker owned focus failed on both the article
and chat fixture. Retaining the outer scroll area alone caused one inner
chat movement followed by a rejected join. Activation, bounded AX warm-up
and retaining the log itself are required for the successful chat runs.
An unmarked or virtualized web chat is not qualified by that fixture.
The initial Debian trial was blocked before dispatch. Rechecking
occlusion and moving the pointer away from hover targets allowed a retry.

Evidence was local under `build/mac265/auto/`. That directory was no
longer on the measurement machine on 2026-12-28. Run the opt-in
`App_MainApplicationTrayMenu scrollCaptureLive` only with a disposable
window identified by `SNAPTRAY_SCROLL_TEST_PID` over the test coordinates.
`SNAPTRAY_SCROLL_TEST_UP=1` selects upward input.
`SNAPTRAY_SCROLL_TEST_STOP=finish` or `cancel` exercises interruption.
Set `SNAPTRAY_SCROLL_TEST_EVIDENCE` only to a private test directory.
The test driver and images are not distributed.

The final six controlled runs all saved and pinned an image. They did
not demonstrate whole-page pixel acceptance. Times are Qt test totals,
including activation, capture, save and pin. Steps count accepted pairs,
excluding a stationary terminal probe.

| Case | Steps | Output px | Test time | Observations |
|---|---:|---|---:|---|
| Article | 12 | 1872 × 4082 | 13.46 s | y=0 → 1479 pt, 546460 differing pixels |
| Conversation down | 14 | 1468 × 4080 | 12.29 s | Log y=0 → 1583, outer y=0 |
| Conversation up | 14 | 1468 × 4080 | 14.15 s | Log y=1583 → 0, outer y=0, same PNG hash as down |
| RFC 1149 | 9 | 1872 × 3308 | 11.69 s | y=1092, 166150 differing pixels |
| W3C | 40 | 1872 × 11340 | 26.83 s | y=5108, 1054008 differing pixels |
| Debian | 30 | 1872 × 8690 | 22.33 s | y=3783, 3185293 differing pixels |

The comparison uses matching crops of historical phase 15 browser PNGs,
excluding only the margins outside the captured area. Maximum channel
differences were 11, 22, 32 and 36 respectively. The source of those
differences is unresolved. No tolerance was applied to seams. There is
no independent full reference for the simulated conversation. In separate
runs early completion delivered a 1872 × 1380 segment after the first
128 pt input and cancellation delivered nothing. No strict p95, signed-in
conversation, virtualized feed or cross-application coverage is claimed.

In the local evidence directory, `bash test debian-park verified-park chat-park`,
`SNAPTRAY_SCROLL_TEST_UP=1 bash test chat-parkup` and
`bash test w3-park rfc-park` exercised fresh Chrome profiles. See
`measurements.jsonl`, `final-report.log` and per-case logs. The focused
Debug and Release runs passed 11/11 and 10/10 suites, respectively. The
Release executable has no WindowScrollCapture symbols.

### Window capture backend boundary

The [controller](../../../src/scrollcapture/debug/WindowScrollCapture.cpp)
owns selection and toolbar state, frame timing, screen and scale checks,
pixel validation, assembly, preview and delivery. Each attempt obtains
a [WindowScrollBackend](../../../src/scrollcapture/debug/WindowScrollBackend.h).
The [macOS implementation](../../../src/scrollcapture/debug/WindowScrollBackend_mac.mm)
owns permission handling, window identity and focus, AX lookup, Chromium
warm-up, cursor parking, viewport margins and wheel dispatch. Discarding
the backend releases the selected element and temporary accessibility
and cursor state. A lost target is distinct from a valid target without
an absolute offset. Both cases still require the existing pixel gates.

Regression against `c417ad4e` used the same isolated Chrome fixtures
under `build/mac265/auto/`. Article down, conversation down and up, and
early completion produced byte-identical PNGs to their pre-refactor
counterparts. Cancellation produced no segment. See `verified-refactor`,
`chat-refactor`, `chat-refactorup`, `verified-refactorearly` and
`verified-refactorcancel`. A test backend also exercises pending and
invalid attachments, cancellation, permission handoff and loss of the
target before input. These checks confirm parity only. The application
entry remains limited to macOS Debug.

### Historical manual evidence at `4c531c4e`

The prior manual implementation required screen recording access, a
dragged rectangle and small downward wheel inputs. The following results
and reproduction steps apply to that revision only.

macOS 27.2.1, Qt 6.12.1, Chrome Stable 158 in a disposable profile, 2×.
Qt Test initialized the real MainApplication and triggered its tray
QAction, dragged the native picker and clicked the QML controls. A
Playwright driver waited for each ready marker before one 128 pt wheel
event in the browser. The chosen desktop rectangle was (180, 240),
850 × 400 pt. Ten measured shifts of 256 physical pixels each (SD 0)
produced a 1700 × 3360 segment. No extension, browser screenshot or
DOM coordinate was used by the application. Success required a PNG
save/reload matching the memory image and a pin window. Copy was tested
separately on the isolated offscreen Qt clipboard.

| Target | Observed result |
|---|---|
| Controlled article | Both final runs matched every pixel of the corresponding area of five independent phase 10 references. Identical PNG SHA-256. |
| W3C Cool URIs | Two exports had identical bytes. 2,802 pixels differed from the browser reference, confined to its colored header artwork. |
| Debian introduction | Pointer over content stopped at step four. Moving the pointer to a blank edge allowed both retries to finish. 68,512 pixels differed from the browser reference. |

Desktop PNGs carry the display profile. Color conversion did not eliminate
the public-page differences. Neither public page counts as a full pixel
acceptance pass. An earlier run read the target too soon after hiding the
picker. Two runs with a narrower toolbar margin and native shadow failed
the first step. Disabling that shadow at the same margin restored the
two exact fixture runs. No overlap pixels were exempted.

Local-only evidence lives under `build/mac265/live/`. `solid1/`, `solid2/`,
`w3/`, `w3-margin/` and `debian-margin/` hold segment and UI snapshots.
The comparison uses the independent reference crop at x=60, y=58 for
the article and x=60, y=74 for the browser samples. See `pixels.log`
in each solid directory and `public-pixels.log`. The opt-in
`App_MainApplicationTrayMenu scrollCaptureLive` test requires
`SNAPTRAY_SCROLL_TEST_PID` for a controlled external source covering that
rectangle. Set `SNAPTRAY_SCROLL_TEST_EVIDENCE` only to a private test
directory. On the original machine `bash batch solid1 solid2` in that
directory drives the fixture. Keep raw images out of Git.

Focused Debug tests passed 11/11, including the isolated clipboard
test. Release passed 10/10. The Release executable contained no
ManualScrollCapture symbols. No automatic or whole-page acceptance,
Windows/Linux support or native system clipboard verification is implied.

## Manual scroll replay

Offline replay tests the matcher used by the default manual mode in Debug.
Automatic capture keeps its separate acceptance checks. On working tree base `e350ffa2` (macOS 27.2.1 arm64, Qt 6.12.1
Debug), the [Qt test](../../../tests/ScrollCapture/tst_ManualReplay.cpp)
replayed 15 trajectories at 1× and 2×. The four [synthetic PNGs](../../../tests/ScrollCapture/fixtures/scrollsnap/)
come from [ScrollSnap's CaptureBaseline fixtures](https://github.com/Brkgng/ScrollSnap/tree/74a613b4cbbfaa689ad3fd80043d5be79b7bc99a/Tests/CaptureBaseline)
by Berker Gungor ([MIT license](../../../tests/ScrollCapture/fixtures/scrollsnap/LICENSE)).
They freeze the source pixels so the test needs neither Swift nor a browser.

Each row specifies scale, surface, viewport tops in points, expected missed
frame indices, last verified extent and final gap flag. The document viewport
is 480 × 400 pt, optionally with an 80 pt fixed gray header (RGB 181 on all
channels). Chat uses 789 × 539 pt. Only the viewport pixels enter the matcher.
After every frame the test checks the response, position, gap state, height
and all output pixels against the known source. There is no probe schema,
app, scrollbar, timed input or raw desktop capture in this run.

| Extended replay set | Reached requested extent | Flagged gap | Wrong output |
|---|---:|---:|---:|
| 16 previously unflagged wrong joins in our ScrollSnap experiment | 4 | 12 | 0 |
| 14 controls | 12 | 2 | 0 |

At both scales, `past341` retained 59 pt of overlap and `gap-return` recovered
after backtracking through the skipped area. Eight remaining gap cases kept a
multi-frame prefix. Four fixed-header jumps kept only the first viewport.
Both `chat-gap` controls lacked overlap. A verified prefix says nothing about
the end of a page. The 1× sweep tested steps of 1–800 px with and without the
header. It accepted 350 steps without the header and 270 with it. All 620
outputs were pixel-exact. The other 980 steps were withheld. These synthetic results cannot
establish live capture success rates.

```sh
cmake --build build --target ScrollCapture_ManualReplay --parallel 8
ctest --test-dir build -R '^ScrollCapture_ManualReplay$' --output-on-failure
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software ctest --test-dir build -R ScrollCapture --output-on-failure
```

The focused test passed. With the module targets built, the separate
ScrollCapture check passed 11/11.

### Browser wheel replay

Working tree on `e350ffa2`, macOS 27.2.1 arm64, Qt 6.12.1, Safari 27.2 and
Chrome 159.0.8154.113. These runs used injected macOS pixel wheel events
on a local static list with 60 rows, hidden scrollbars and no snapping.
No human gestures were measured. ScreenCaptureKit sampled each browser
window at up to 30 Hz with the cursor hidden. The local raw format stores a
timestamp and 1312 × 800 BGRA pixels per changed viewport at 2×. A 32 px
gutter encodes row numbers and vertical phase. The offline matcher sees
only the remaining 1280 × 800 pixels. Full success requires the 1280 × 4800
reference pixels and no pending gap. The Debug app was not involved.

| Input in points | Safari frames | Safari outcome | Chrome frames | Chrome outcome |
|---|---:|---|---:|---|
| 22 × 100 | 21 | Full | 22 | Exact output, false gap after repaint |
| 55 × 42 at 16 ms | 29 | Full | 29 | Full |
| 3 × 200, −150, −200, 150, 8 × 200 | 15 | Full | 15 | Full |
| 5 × 500 | 5 | Gap, initial viewport only | 5 | Gap, initial viewport only |
| 100, 500, −300, 9 × 200 | 13 | Full after recovery | 13 | Full after recovery |

The other intervals were 180 ms. Across 167 frames and ten runs, eight
outputs were complete and pixel-exact, seven also cleared the gap flag.
No accepted frame had an incorrect position or prefix. The two jumps
without overlap retained only the first 800 px. This small controlled set
does not estimate success on public sites or physical trackpads.

Reference construction placed frames at decoded offsets and required
identical overlap. Safari used nine frames spaced 250 pt apart. Chrome's
initial 12-frame calibration had inconsistent repaints and was discarded.
The replacement used the first 17 frames of a 125 pt control through the
first bottom frame. Its 18th frame repainted at the same position and
reproduced the false gap. Safari's 17-frame control matched. Two initial
process-directed event trials had no movement. Controls and setup attempts
are excluded from the ten runs.

Local commands from `build/ls3/` with the fixture open in each browser
and the corresponding browser active for calibration were
`./grab com.apple.Safari s-ref2 ref 0.6`,
`./grab com.google.Chrome c-ref2 ref 0.6`, `bash batch.sh` and `bash more.sh`.
Replay with `./check s-ref2 s-slow s-burst s-return s-fast s-recover` and
`./check c-reference c-slow c-burst c-return c-fast c-recover`.
The separate module result above applies to the same matcher.

### Manual matcher comparison

Working tree on `e350ffa2`, macOS 27.2.1 arm64 and Qt 6.12.1. Phase 3A used
[ScrollSnap](https://github.com/Brkgng/ScrollSnap/tree/74a613b4cbbfaa689ad3fd80043d5be79b7bc99a)
(`StitchingManager`, default Vision estimator) and
[Shotori](https://github.com/shotori-screenshot/shotori/blob/62ea8bad9e082ad7649d5772e844c02b6948ea47/crates/stitch/src/lib.rs)
(`ScrollSheet::new`, vertical, default display-scaled limits). The table
uses the updated SnapTray matcher. All engines saw the same ordered RGBA8
frames. Only validation saw the reference. Each cell reports **full /
exact prefix only / different**. The last category includes different
rendering and layout choices as well as incorrect joins. A full image
can still have a warning. Shotori's per-frame refusal count is not a
session-level warning.

| Input | SnapTray | ScrollSnap | Shotori |
|---|---:|---:|---:|
| Original 30 | 16 / 14 / 0 | 12 / 2 / 16 | 7 / 22 / 1 |
| Previously failed 16 (subset) | 4 / 12 / 0 | 0 / 0 / 16 | 1 / 14 / 1 |
| 1,600 single steps | 620 / 980 / 0 | 512 / 596 / 492 | 372 / 1,227 / 1 |
| Ten browser runs, 167 frames | 8 / 2 / 0 | 7 / 2 / 1 | 2 / 8 / 0 |
| Two sidebars and two transient patches | 2 / 2 / 0 | 2 / 0 / 2 | 1 / 1 / 2 |

The sweep deliberately includes impossible jumps. Do not combine its rate
with end-to-end trials. The extra fixtures use 80 pt steps to 400 pt at
both scales. A 100 pt left column stays at the top with white space below,
or one frame at 160 pt has an 80 × 40 pt patch in previously captured
content. Both SnapTray patch outputs retained the gap flag.

Shotori's [matcher](https://github.com/shotori-screenshot/shotori/blob/62ea8bad9e082ad7649d5772e844c02b6948ea47/crates/stitch/src/matcher.rs)
ranks luminance profiles, trims stationary edges and checks candidate cost
and ambiguity. Its [composition code](https://github.com/shotori-screenshot/shotori/blob/62ea8bad9e082ad7649d5772e844c02b6948ea47/crates/stitch/src/composition.rs)
handles stationary column updates separately. With this corpus its log
reported no admissible candidate on the first slow Safari step. In the
413 px fixed-header jump the moving body was only 320 px tall, yet it
appended 120 px. The 2× short return also committed an incorrect 480 px
step. Keep exact seam verification in SnapTray.

Median of three batch means in ms per input frame, including initialization
and finalization. Optimized C++ (`-O3`), Swift and Rust (`-O`) ran locally.
Timing excludes file I/O, input preparation, validation, rendering the
preview and capture. Each API uses its own native image representation.
The sandbox denied Vision pixel buffers. The reported Swift runs were
repeated outside it after a registration control measured 84 px correctly.

| Batch | SnapTray before | SnapTray final | ScrollSnap | Shotori |
|---|---:|---:|---:|---:|
| Original 30 | 9.68 | 0.68 | 11.91 | 24.70 |
| Ten browser runs | 17.39 | 1.35 | 18.30 | 18.96 |
| Two recovery runs (subset) | 103.98 | 1.31 | 17.38 | 18.05 |

Phase 3B checks only new row boundaries when recovering a missed frame.
The entire body must still match. Up to 2% of pixels changing by at most
one level per RGB channel can be ignored at rest. This leaves the anchor
unchanged and cannot clear an earlier gap. Both Chrome bottom repaints
changed 10,802 of 1,024,000 pixels by at most one level. The ten-run result
without a warning rose from seven to eight. Very subtle real changes can
also be ignored. The matcher remains test-only.

### Automated browser follow-up

Phase 3C used the same Mac, working tree, capture format, marker exclusion
and browsers as the wheel replay plus Edge 159.0.4402.72 for macOS in a
temporary profile. Edge's first launch had no matching window. The retry
found the named fixture. Only the controlled runs below are scored.
ScreenCaptureKit sampled at up to 30 Hz. Each browser ran a 125 pt
calibration every 130 ms, a variable-speed input sequence every 24 ms
including reversals, and the 500 pt jump with recovery every 130 ms.
The 12 calibration runs all agreed exactly in the scrolling overlap.
The 24 scored sequences had 584 frames. No hardware input, live account,
public website, native PDF viewer or Windows session was tested.

Each browser contributed two runs per local page. Content included synthetic
chat, SnapTray C++ source, three rasterized PDF pages made from the README,
and code beside a stationary 140 pt outline. The reference keeps one copy
of the outline with white below it. The same full / prefix / different
scoring applies. A different sidebar layout alone can fail this comparison.

| Browser | Frames | SnapTray | ScrollSnap | Shotori |
|---|---:|---:|---:|---:|
| Safari | 192 | 4 / 4 / 0 | 3 / 2 / 3 | 1 / 5 / 2 |
| Chrome | 194 | 4 / 4 / 0 | 3 / 2 / 3 | 2 / 4 / 2 |
| Edge | 198 | 4 / 4 / 0 | 3 / 2 / 3 | 2 / 4 / 2 |
| Total | 584 | 12 / 12 / 0 | 9 / 6 / 9 | 5 / 13 / 6 |

Initially SnapTray had 11 full outputs, 12 exact prefixes and one
different output. At offset 3800 px in Edge chat recovery, the bottom
27 rows changed on repaint. SnapTray had already appended the transient
pixels. The final matcher can repair the last append's bottom eighth of
a viewport when a stationary correction and a subsequent moving frame
agree exactly. A conflicting observation leaves the gap open. The rerun
changed only that Edge result across the 1,674 inputs. This is a
development set, not independent validation.

All six PDF runs retained every nonblank row but lacked evidence of the
exact blank tail length. The six outline runs stopped at the first frame.
Replaying just the known 1000 px moving region gave six exact results for
SnapTray and ScrollSnap, zero for Shotori. This separate diagnostic does
not demonstrate automatic sidebar detection.

Local capture commands from `build/ls3/compare/` were
`bash live.sh chat code pdf side` and `bash edge.sh chat code pdf side`.
The Edge package and profile were removed. For the saved inputs, use
`python3 restore.py live.list`, then run each of `./hybrid`, `./swifttrial`
and `./rusttrial` with `< live.list`. Substitute `all` for the earlier
1,644 cases. `results.csv` contains single-pass timings. `performance.csv`
contains the three timed repetitions of the 44 non-sweep comparison cases.
The separate offscreen ScrollCapture module check passed 11/11.

### Fixed sidebar replay

Phase 4A replayed the six original full-width outline runs from the
[automated browser follow-up](#automated-browser-follow-up) on the same
macOS 27.2.1 arm64 machine with Qt 6.12.1, working tree on `e350ffa2`.
The earlier table records the pre-change baseline. This offline test used
the same 2× pixels, input sequences and references without new captures.
The matcher received neither the known crop nor the gutter markers.

| Browser | Variable speed | Jump and recovery | Frames | Complete before → after |
|---|---|---|---:|---:|
| Safari | Full | Full | 49 | 0/2 → 2/2 |
| Chrome | Full | Full | 47 | 0/2 → 2/2 |
| Edge | Full | Full | 49 | 0/2 → 2/2 |

In every run the first verified movement identified the 280 px right
panel at x = 1000. The 1280 × 4800 output retains the original panel once
with white below. At every step the prefix matched the reference and
accepted positions matched the independent markers. Three jumps from
200 to 1200 px kept the anchor until backtracking restored overlap.
The six-run median of three batch means was 1.46 ms per frame in the
optimized C++ harness. This excludes capture, input conversion and UI.

All 1,674 input hashes matched. Only those six runs and the two synthetic
left panels changed height, prefix correctness or gap status. All eight
became complete. On the original 24 full-width cases, 18 now finish
exactly and six retain correct PDF prefixes. No cropped controls count
toward that total.

The detector tries a single stationary, textured edge with a persistent
divider before accepting a full-width join. Checking the entire width
first duplicated periodic panels when the step was a multiple of the item
spacing. An accepted split requires a verified body advance. A subsequent
change inside the locked panel marks the capture incomplete. Multiple
panels, animated sidebars and weak dividers remain unvalidated.

From local `build/ls3/compare/`, run `python3 restore.py full4.list`,
`sh build4.sh`, `./phase4 < full4.list > phase4.final2` and
`./oracle < steps4 > steps4.csv`. The oracle checks the saved positions
after each observation. The focused Qt executable passed 43 checks
including setup and cleanup. The separate offscreen ScrollCapture run
passed 11/11 using the commands under [manual scroll replay](#manual-scroll-replay).

### Fixed header and footer replay

Phase 4B used the manual test harness on working tree base `e350ffa2`
(macOS 27.2.1 arm64, Qt 6.12.1). Only a verified first advance can lock
stationary bands. The matcher checks overlap inside the moving body and
keeps the header at the top. Each append moves one footer to the new end.
The sidebar divider is scored over the moving rows because full-width bars
can hide its ends. The panel still has to remain stationary over its entire
height. In the full-width layout, the hidden part of the sidebar behind the
original footer remains white when the footer moves. The reference was
corrected to exclude those unseen pixels. A footer confined to the body
leaves the full-height panel in place.

| Layout | Controlled replays | New Chrome sequences | Earlier matcher complete | Phase 4B complete |
|---|---:|---:|---:|---:|
| Header | 6 | 1 | 0/7 | 7/7 |
| Footer | 6 | 1 | 0/7 | 7/7 |
| Both bands | 6 | 1 | 0/7 | 7/7 |
| Both bands and right panel | 6 | 1 | 0/7 | 7/7 |

The controlled inputs added 56 px top and/or 44 px bottom overlays to the
six [sidebar runs](#fixed-sidebar-replay), using the 1000 px body alone
for the first three layouts and all 1280 px for the fourth. The 580 frames
reuse previously captured Safari, Chrome and Edge pixels and trajectories.
These measurements do not establish a success rate on public sites.

Chrome 159.0.8154.113 rendered four local HTML fixtures at 2× with hidden
scrollbars. JavaScript set the scroll position every 180 ms. ScreenCaptureKit
sampled the 1280 × 800 content area plus the marker gutter in the original
raw format. Each run used one complete 22-frame cycle from 0 to 4000 px,
excluding leading partial cycles. The moving pixels matched independent
calibration images from the earlier code and outline pages at all decoded
positions. Each exported image measured 1280 × 4800. Earlier wheel attempts
yielded no usable sequences. Safari retries did not yield a complete cycle.
There was no new Edge capture. No human gestures were measured.

The independent check compared all 668 intermediate outputs to the
expected prefix with the footer at its current end. All 16 jumps without
overlap were withheld and recovered. Replaying the 1,674 previous inputs
preserved height, prefix correctness, gap state and sidebar geometry.
The wider bars in two Qt cases initially broke sidebar detection when the
divider covered less than 75% of the full height. Scoring just the moving
region fixed both. The focused executable passed 50 checks including
setup and cleanup. The offscreen ScrollCapture module passed 11/11.

Local commands under `build/ls3/compare/` include `bash autoB.sh` for
capture and `python3 restore.py allB.list`, `sh compileB.sh`,
`./replayB < allB.list`, `sh checkB.sh` and `./oracleB < inputB`
for offline verification. The two bands are each limited to a third of
the viewport. Changing, translucent or collapsing bars remain unvalidated.

### Blank and repeated content replay

Phase 4C used the same `e350ffa2` working tree, macOS 27.2.1 arm64 and
Qt 6.12.1. The test-only matcher accepts an optional absolute
`ScrollPosition::offset` in logical pixels. Capture the seed offset too,
use the same viewport throughout and synchronize samples with the images.
The matcher scales travel from the origin by the image DPR. It still checks
overlap and rejects conflicting visual motion. Wheel deltas, a bottom flag
or a changing content height cannot establish displacement. An incorrect
but plausible offset inside a uniform region cannot be ruled out visually.
No position provider was added to the application.

The six [browser PDF sequences](#automated-browser-follow-up) contain
149 frames. The last nonwhite row is at y = 3431. No synchronized platform
offsets were recorded in the original runs. For a separate assisted replay,
headless Chrome repeated the two input schedules on the same static HTML
fixture. Only the first and final measured DOM offsets (0 and 2000 CSS px)
were supplied with the archived 2× images. The reference, row markers and
intermediate positions stayed outside the matcher. This tests a repeatable
layout and does not prove availability of native offsets in those browsers.

| Archived runs | Image-only height | Excessive jump control | Reproduced offsets |
|---|---:|---:|---:|
| Safari, Chrome, Edge glide | 4212 px | 4212 px, gap | 4800 px, exact 3/3 |
| Safari, Chrome, Edge recovery | 4200 px | 4200 px, gap | 4800 px, exact 3/3 |

The separate WebKit trial measured `scrollTop`, viewport and document size
before and after every snapshot of the same 640 × 400 pt local PDF fixture.
An initial calibration included a 1 px strip of the locator above the area
and failed overlap verification. Both runs were repeated at an integer
origin with hidden scrollbars. After a 150 ms wait at each scripted position,
14 frames included a skipped section, backtracking and a duplicate bottom
sample. The final 1280 × 4800 output matched an independent 17-frame
calibration at 125 pt steps. The last duplicate added zero rows.

Three additional local WebKit fixtures used 480 × 320 pt viewports at 2×,
hidden scrollbars, 160 pt steps and 100 ms waits. All 43 snapshots were
checked at their measured positions.

| Scenario | Observations | Result |
|---|---:|---|
| 1440 pt blank middle followed by text | 11 | Exact 960 × 3840 output including the final text |
| Two paragraphs repeating every 160 pt | 11 | Exact 960 × 3840 output even with identical views |
| Two new items per step | 21 | Exact 960 × 5760 prefix, then four pixel-limit results without growth |

The growing feed uses a deliberately small budget. Reaching it does not
mean the document ended. No image-only result changed across the previous
1,702 inputs. The focused Qt run passed 58 checks including setup and
cleanup. The separate offscreen ScrollCapture check passed 11/11.

From local `build/ls3/compare/`, replay using `python3 restore.py pdfC.list`,
`sh phaseC/build.sh` and `phaseC/replay < phaseC/pdf.list`. For the paired
snapshots run `phaseC/wk` and `phaseC/pages-trial`. The local lists record
frame index, offset, content height, viewport height, pixel width and pixel
height. These are offline inputs without an application probe schema.

### Dynamic content replay

Phase 4D used the `e350ffa2` working tree on macOS 27.2.1 arm64 with
Qt 6.12.1. A local WebKit page rendered a 480 × 320 pt viewport at 2×.
The harness checked scroll position and document height before and after
each snapshot. Only the measured offset and the pixels entered the matcher.
The GIF and MP4 inputs were decoded at 3 fps from the repository's
`editor-218-selection` assets. The two ChatGPT-style answers were scripted
DOM updates. These runs do not exercise a live service or video compositor.

A pass requires every sampled position, no unresolved gap and pixel equality
with a separate, frozen-state sweep of the same page at 0, 160, 320 and
480 pt. The reference uses the last stationary state before scrolling away.
The earlier matcher left gaps in all seven runs, even though the GIF output
already matched the reference.

| Local fixture | Frames | Earlier differing or missing pixels | Phase 4D differing or missing pixels |
| --- | ---: | ---: | ---: |
| GIF starting during movement | 12 | 0 | 0 |
| MP4 | 12 | 685 | 0 |
| Blinking caret | 12 | 544 | 0 |
| Rotating ad | 12 | 149 | 0 |
| Reserved image placeholder | 12 | 100352 | 0 |
| Streamed answer | 12 | 6775 | 0 |
| Streamed answer with three auto-follow steps | 13 | 928468 | 0 |

All seven outputs reached 960 × 1600 px without gaps. A separate 90 pt
layout expansion returned `NeedOverlap` and preserved the previous prefix.
The focused Qt run passed 69 checks and the offscreen ScrollCapture run
passed 11/11. The 1,702 earlier image-only results were unchanged excluding
timing. The six assisted PDF cases still matched at 4800 px.

After an exact join fails, the fallback requires synchronized displacement,
an unbroken prefix and distinct unchanged rows. It bounds the changed
rectangle to a quarter of the shared body area and half its height, with
at least eight unchanged rows before the seam. Forward motion must also
match the raw visual shift. Movement preserves committed pixels, while a
stationary view can refresh a local patch. A recognized top-clipped patch
stays frozen. `hasDynamicContent()` flags heuristic decisions. Local edits
can resemble animation. Changes outside the viewport cannot be recovered
and continuous scrolling can leave an earlier answer visible until a
stationary sample arrives. Large players, simultaneous distant changes,
reflow and reverse motion are outside this fallback's coverage.

From local `build/ls3/compare/` run `zsh phaseD/build.sh`, `phaseD/check after`,
`zsh phaseD/follow.sh` and `phaseD/follow after`. The last command also
checks the reflow control. Use `ScrollCapture_ManualReplay` for the tracked
regressions without the local frame archive.

### Manual controller validation

Phase 4E connects the matcher to the macOS and Windows Debug controller.
Native positions must agree across the grab before an offset can be used.
Moving frames can fall back to visual overlap. Finish takes another sample
and exports a segment. It makes no document endpoint claim. On windows with
rounded corners the manual path trims the affected side strips.

On macOS 27.2.1 arm64 with Qt 6.12.1, run the Debug
`App_MainApplicationTrayMenu` functions `scrollCaptureModePicker`, `scrollCaptureManualSelection`,
`scrollCaptureManual` and `scrollCaptureToolbar`. They exercise selector
modifiers, frame delivery at 1×, 1.5× and 2×, multiple rejected views,
backtracking, finishing during pending work, cancellation and narrow hints.
The offscreen backend supplies pixels and position without physical input.

A separate local controller replay processed 138 archived WebKit frames.
All eleven preview images matched the earlier references pixel for pixel.
Seven dynamic cases used the [Phase 4D results](#dynamic-content-replay).
The others covered blank space, repeated paragraphs, a growing feed and the
PDF fixture. The jump from 100 to 600 pt held the preview at 1000 px and
disabled Finish. Returning to 300 pt allowed growth to resume and the
final image matched the independent 1280 × 4800 reference.

For the opt-in `scrollCaptureLive` check, set `SNAPTRAY_SCROLL_TEST_PID`
to a disposable browser PID and `SNAPTRAY_SCROLL_TEST_MANUAL_TRAVEL` to the
expected logical travel. The fixture must advance, jump past overlap,
rewind and resume on its own. The macOS desktop was locked, so the native
Chrome attempt stopped at target visibility preflight. See the later [native browser checks](#native-manual-browser-verification) for the unlocked desktop.

### Manual browser input and recovery

Phase 4F on macOS 27.2.1 arm64 with Qt 6.12.1 exercised the Debug
controller and offscreen QML controls. Chrome 159.0.8154.113 ran headless
with a disposable profile and a local numbered document. Each run sent
wheel events to Chrome and delivered 34 viewport images through a test
frame source while the controller's 80 ms timer ran. The toolbar showed
the accepted thumbnail. Finish was disabled on a gap. The test clicked
Finish after recovery and compared the final preview against a separate
1280 × 4800 single-render reference. These tests exclude native screen
sampling, focus and accessibility queries.

Both runs grew to 1440 px, held there for six out-of-overlap observations,
then resumed at 1760 px and finished pixel-exactly. The first run used
visual overlap alone. The second supplied measured DOM positions and
jumped from 320 to 30000 CSS px in a 42000 px document. Previously that
jump finalized the 1440 px prefix as if it had exhausted the 64 Mi-pixel
budget. Live replay now checks reachability before charging measured
travel against the budget. A reachable append still stops at the limit.
Run `scrollCaptureManual` and `growingDocumentStopsAtBudget` to cover both.

Separately, the 167 archived Safari and Chrome frames from the earlier
browser trials ran through the same QML controls. For each browser,
slow, burst, return and recovery produced exact 4800 px outputs. The
unrecoverable fast run held the initial 800 px and disabled Finish.
The desktop was locked and SafariDriver reported remote automation
disabled. The [subsequent native runs](#native-manual-browser-verification) used the unlocked desktop without SafariDriver.

### Native manual browser verification

After desktop unlock, the Debug controller ran on macOS 27.2.1 arm64,
Qt 6.12.1, a 1470 × 956 display at 2×, Safari 27.2 and Chrome 159.0.8154.113.
The opt-in `scrollCaptureLive` check used a disposable local numbered page.
It selected the browser with Option-click through the tray workflow,
sampled native screen pixels, exercised the toolbar and clicked Finish.
The target window remained frontmost and the pointer stayed at the hit.

Before the fix, both browsers rejected the first 80 pt advance. Fourteen
bottom-corner pixels differed on the last shared row. Safari also shaded
four physical rows at the top. For manual browser viewports ending at the
window bottom, the capture now omits two logical points at the bottom
and three at the top in Safari, one at the top in Chrome. The same crop
is checked on every position read. Automatic capture retains its original
geometry. The manual preview now uses smooth scaling at display density.

The timed page and macOS pixel wheel events both advanced in 80 pt steps
to 320 pt, jumped to 1480 pt, returned to 240 pt and continued to 1200 pt.
The wheel driver checked the active fixture window before each event.
The warning kept the last accepted thumbnail and disabled Finish.
After recovery the instruction cleared, the thumbnail changed and
Finish became available. Each diagnostic output matched all 18 expected
viewports in order at independently specified offsets. Observations during
the jump were excluded. The final runs without frame logging reproduced
the timed-page results pixel for pixel.

| Browser | Native crop in pixels | Height held during warning | Final segment |
| --- | --- | ---: | --- |
| Safari | 1992 × 1346 | 1986 | 1992 × 3746 |
| Chrome | 1992 × 1360 | 2000 | 1992 × 3760 |

The wheel events were automated. These checks do not measure physical
trackpad inertia, public sites, other display scales or other platforms.

### Public manual browser trials

Phase 4G used the same Mac, display, browser versions and Debug tray path.
A temporary local driver sent native wheel events to the foreground test
window. It compared the toolbar image with the controller thumbnail, checked
instruction truncation and Finish availability, and saved the preview after
Finish. A normal run advanced to 240 pt, requested a jump to 1170 pt,
returned to 160 pt and continued to 800 pt. Actual travel can differ when
a page reflows or reaches the bottom before more rows load.

Selected completed runs below show growth in physical pixels. Each held
the previous height with Finish disabled at the jump, resumed growth after
rewinding and produced an image. These are examples across development
iterations. They do not estimate the success rate for a site.

| Page | Safari | Chrome | Conditions |
| --- | ---: | ---: | --- |
| GitHub git/git | 1600 | 1600 | Repository file list, pointer clear of link previews |
| English Wikipedia, Screenshot | 1609 | 1609 | Floating contents menu and title reflow |
| ChatGPT | 1600 | 1600 | Public shared conversation, fixed composer, no live generation |
| YouTube, Google Developers videos | 1600 | 1600 | Pointer between thumbnails, no playback test |
| NPR text homepage | 1280 | 1280 | Shorter window to leave enough travel for a gap |
| Quotes to Scrape, scrolling feed | 3950 | 3940 | Extended wheel sequence to 2080 pt |

The image check compared a body rectangle from one third to five sixths
of the viewport width and 60% to 80% of its height at the reported growth
offset. It sampled the seed and accepted increases. Of 141 samples, 139 matched exactly.
Two Chrome Wikipedia samples differed during reflow. This check cannot establish complete page
coverage, verify every seam or detect every frozen overlay.

The browser fallback requires visual motion evidence for growth. It freezes
local repaints away from a verified join and marks the result for review.
A stationary textured footer in a pane with a fixed sidebar can be replaced
after a verified run of moving rows. Late thumbnails can update only the
last append after two identical observations with an unchanged body.

Earlier attempts hit link previews, transient obstructions, late video
thumbnails and extra warnings. Chrome YouTube briefly warned again after
recovery. BBC News remained unreliable with advertising and changing
layout. Hacker News did not complete the same gap test. The standard NPR
window reached the end with valid overlap. A first extended Chrome feed run
stopped early. No physical trackpad, Windows, signed-in chat or site-wide
reliability claim follows from these macOS trials.

### Dynamic browser content and momentum

Phase 4H repeated the native Debug workflow on the same Mac. A completed
run needed initial growth, a warning with Finish disabled on the large
jump, renewed growth after backtracking, and an exported segment after
the last step. Retests used different pointer positions and included
earlier engine revisions. The local archive keeps failed trials too.

| Scenario | Safari | Chrome | Scope |
| --- | --- | --- | --- |
| BBC News | Done | Done | Select the article outside the embedded ad, then move the pointer to the window edge |
| YouTube video grid | Done | Done | Hover over a thumbnail twice and move away before the next step |
| Muted video and changing promotion | Done | Done | Local page using the project editor clip and a rotating banner |
| Streaming text with fixed composer | Done | Done | Local DOM fixture adding characters during capture |
| Wikipedia with decelerating input | Done | Done | Native pixel wheel bursts with a quadratic decay, an abrupt jump and a return |

On the local playback page, a full-height strip from 55% to 96% of the
viewport width matched exactly at all 11 sampled positions in each browser.
That strip covers the article beside the video and banner. The local
streaming exports included text appended after capture began. The Wikipedia
exports grew by 1609 physical rows and differed from the earlier slow runs
only in a small upper-right region. During a rewind the preview height can
reflect an intermediate frame farther down than the current viewport.

The matcher can move a join above a localized repaint when a textured run
matches byte for byte and an unchanged side strip continues through the
repaint. A settled late thumbnail requires two identical observations.
Manual Safari capture skips transient vertical AX displacement and requires
the original crop before sampling again. Brief browser obstructions defer
capture. Earlier Chrome hover runs stopped early and a repeat issued an
extra warning before recovering. A persistent popup or a change of document can still stop it.

Chrome's isolated profile reached the ChatGPT sign-in screen. Safari did
not start a verified live ChatGPT run. The local fixture exercises growing
text only. Physical trackpad gestures, signed-in responses and continuous
YouTube playback were not verified. Actual hover playback depends on the
site. The synthetic wheel bursts reproduce the input timing approximately.
These trials do not measure whole-page fidelity or a general success rate.

### Manual browser hover handling

Phase 4I used Safari and Chrome on macOS with the Debug tray controller.
In Manual mode, click a GitHub repository file link, a YouTube channel video card
or a BBC News ad. Leave the pointer alone. The wheel driver checks the
front window and sends pixel scroll events at the actual pointer location
after attachment. LongShot can park the idle pointer at a verified edge
of the same scroll area. Safari may expose the ad as a small embedded
document. Check that the retained viewport covers the containing page.

Scroll down in 80-point steps to 240, jump to 1170, rewind to 160 and
continue to 800. Compare the live thumbnail with the controller, check
that Finish is disabled across the gap and verify the exported segment.
The local archive keeps unsuccessful attempts, including transient warnings
during thumbnail loading. Its pixel checks sample the middle of newly
accepted views away from fixed strips. They do not establish completeness
of an entire page or verify actual video playback.

For the moving-pointer variant, move between links, video cards and ads
before every wheel event, including the jump and rewind. Send events at
the actual pointer location and stop if the test window loses focus.
Check that hovering without scrolling cannot grow the output. Verify that
a Chrome link bubble never enters the image, unrelated occlusion still
blocks sampling, and cancellation during a window grab discards its result.
After moving off the parked edge and back, check that closing the capture
leaves the pointer alone. Record extra warnings separately from actual gaps.
Offline frame replay cannot exercise window stacking or cursor ownership.

For sustained wheel input, start with three 80-point steps, jump to 1170,
then rewind to 160 and return to 240. Confirm the jump blocks Finish and
the rewind clears the warning. Continue to 2040 in three 600-point bursts
or one uninterrupted burst. Move between cards before each burst. Record
the event size and cadence separately from the observed frame rate.
At 2× scale the expected growth is 4080 pixels. On a static numbered page,
compare each output row against the corresponding viewport at known offsets.
On a video grid, also retain intermediate frames. A matching height alone
cannot rule out a missing or repeated section. Count stopped captures and
extra warnings even when another run succeeds.

For a repeated dynamic-page comparison, use fresh browser windows and
the same input schedule on each build. Include a live video grid and a
numbered control page with animated cards. Move the pointer between targets.
Check after 80, 160, 240, 640, 1040 and 1440 logical points of cumulative
travel. Deliver each 400-point burst as 25 pixel-wheel events, requesting
16 ms between events. Sample 550 ms after each step and keep all attempts.
Use a separate jump-and-recovery run so deliberate gaps do not inflate the
warning count.

- Count warnings at checkpoints. Flag a possible false warning only when
  the previous checkpoint and the last accepted frame both retain visual
  overlap with the new view at the expected displacement.
- Record short live prefixes separately from omissions in exported images.
  Compare the expected positions with the saved image. On the numbered
  page, also compare row markers across the entire export.
- Divide full-height exports by all attempts. Report unverified regions
  and trials that failed before export. An export that recovered after a
  warning still counts as a warning-bearing trial.

## Offline QML review

The standalone `SnapTrayScrollReview` target is built only with
`BUILD_TESTING=ON`. It has no tray entry, global hotkey, browser dependency,
desktop capture, clipboard or export action. Its theme uses
the shared design system and a private temporary settings store. The
development window renders only the current viewport and compact overview.

From a configured Debug checkout on macOS:

```bash
cmake --build build --parallel 6 --target SnapTrayScrollReview ScrollCapture_Review
build/bin/SnapTrayScrollReview build/mac265/phase15/checked/w3.png
```

Only the original four [checked fixtures](#visible-viewport-review) are
accepted, by SHA-256 before decoding. Without an argument the tool tries
the local W3C image relative to the Debug executable. On a clean checkout
the images are absent. The viewer offers a file chooser. No test
screenshot or user-specific directory is packaged.

1. Scroll to the desired start, then drag a box with **框選** or keep the
   entire viewport. **檢視原圖** opens the complete sample for inspection.
2. Click **開始擷取**. Scroll down in short movements with a pause between
   them or use **向下捲動**. Finish becomes available after a confirmed
   pair. Escape cancels the attempt. Resize during capture also cancels.
3. The model samples physical-pixel crops of the immutable local image.
   It compares unconstrained row-hash motion with the known displacement
   and requires exact assembly. It checks the entire output against the
   corresponding source rectangle on a worker before in-memory review.
   Manual results always carry the partial-range label.
4. Drag the overview, try Home/End, zoom between fit and 300%, and switch
   System/Light/Dark without retinting the image. Re-select to start over.

This is deterministic replay. The 120 ms input debounce is not a desktop
settle measurement. The toolbar is inside the review window and outside
the sampled image. Delivery, independent live endpoints and exclusion of
a separate native HUD have not been qualified.

### Verification on macOS

```bash
SNAPTRAY_SCROLL_REVIEW_FIXTURES="$PWD/build/mac265/phase15/checked" \
  ctest --test-dir build -R '^ScrollCapture_' --output-on-failure
```

Without the fixture variable, the file-based integration case skips.
The input rejection, session, cancellation, layout and interaction tests
still run with deterministic test pixels. Set
`SNAPTRAY_SCROLL_REVIEW_EVIDENCE` to an existing local directory to
opt in to test-window snapshots. This writes fixed filenames.

On macOS 27.2.1 arm64 with Qt 6.12.1, the Debug application built and
both Debug and Release passed 8/8 focused suites with the fixtures.
The Cocoa run of `ScrollCapture_Review` passed 9 Qt Test entries including
setup and cleanup, with zero skips. One-step segments on all four samples
matched the source exactly. The selected W3C preview interior was
identical between themes at 1× offscreen and 2× on Cocoa. Local logs
and UI captures are in `build/mac265/qml/`, including `native/`.
This evidence does not change the application support matrix.

## Acceptance rules

Evaluate each application, content type, scroll level and display configuration separately. Use logical coordinates for geometry, platform-specific units for input and physical pixels for image displacement. Record the OS, application and Qt versions, build, probe schema, display scale, scrollbar style, permissions, AX or UIA query count, injection mode and starting position.

1. **Bounds.** Compare all four edges with an independent reference. Maximum error is 2 pt. Exclude application chrome, fixed sidebars and list headings. Record a sticky web header separately from the outer viewport.
2. **Position.** Confirm the actual scrolling target and independently check top and bottom against the displayed content. A stationary image cannot establish an endpoint. A changed target or contradictory position stops the run.
3. **Motion.** Use the first ten equal downward inputs and independently measured content shifts. Sample SD must be ≤1 px. Keep a clipped terminal step in the sequence and distinguish it from the constant-input sample.
4. **Settle.** Strict settle p95 must be ≤500 ms. Report confirmation latency when available, timeouts and end-to-end duration separately. Never count an undelivered input as a fast settle.
5. **Output check.** The four gates alone cannot certify a long image. Check seams, first and last lines, line endings and moving columns against raw pairs and independent references. A segment stays a segment. Report incorrect images separately from safe refusals. Cross-run pixel differences below are observations, never tolerance allowances.

### Controlled matrix

Phase 9, schema 17, macOS 27.2.1 arm64, Retina 2×, automatic overlay scrollbars, level 0, Release, continuous fixed steps, zero extra interval, raw PNG saving enabled. Wall time includes the probe, PNG export and record writing. See the [eight per-run rows](scroll-probe-macos-phase9.csv) for exact rectangles, input amounts and terminal steps.

| Configuration and viewport (pt) | Inputs | First ten shifts | Strict p95 (ms) | Wall (s) | Verified output |
|---|---:|---:|---:|---:|---|
| Safari 27.2 article, 890 × 510 | 10 | 10 × 128 | 100 | 4.45 | 1780 × 2295 |
| Safari 48 pt sticky header, 890 × 510 | 10 | 10 × 128 | 123 | 4.49 | 1780 × 2295 |
| Preview 11.0 two pages, 890 × 585 | 16 | 10 × 128 | 299 | 8.26 | 1780 × 3210 |
| Preview three-page ledger, 890 × 619 | 28 | 10 × 128 | 55 | 13.19 | 1780 × 4814 |
| Preview four pages, 960 × 716 | 39 | 10 × 128 | 50 | 21.26 | 1920 × 6416 |
| Preview two pages, 960 × 642 | 16 | 10 × 128 | 301 | 8.19 | Refused moving-column crop |
| Finder 27.2 list, 665 × 435 | 10 twice | 10 × 76 each | 79 / 67 | 3.82 / 3.65 | Both refused moving-column crop |

**Five of seven configurations exported.** All eight trials had zero measured edge error, fraction 0 → 1, first-ten SD 0 and no timeouts. All 139 content shifts synchronized with position, although whole-viewport matches were 0/139. Observed wrong targets and false endpoints were each 0/8. Incorrect verified bodies were 0/5. Three refusals produced no partial PNG. Earlier incorrect exports remain documented below. These small-sample counts do not estimate platform reliability.

- Safari references combined window-server geometry, DOM viewport and offset reporting, independent system screenshots and non-scrolling reference pages. Both documents travelled 640 pt. The 47- and 45-line bodies matched, and the sticky header appeared once.
- Preview references used separate toolbar frames, page origins and system captures. Travel was 1024, 1792, 2496 and 967 pt. Text-bearing endpoint centers matched. Common columns matched phase 5 for all three exports. Outer backgrounds, margins and scrollbars could differ.
- Finder's top separator and sidebar divider located the body at (385,135)–(1050,570), exclusive lower edges. The first row moved 140 → −240 pt. IDs 040 and 001 were visible at the endpoints. The original 28 pt header error was fixed by checking AXHeader against the scrollbar track. The filename region still failed exact assembly.
- All exported overlaps matched the original frames at accumulated offsets. The overlap can be narrower than the selected viewport. Excluded columns can be transparent after the initial prefix.

### Platform decision

The provisional 100-point plan splits each item equally between 1× and 2× with automatic scrollbars. These weights are proposals, not usage telemetry or an agreed release denominator.

| Scenario | Points |
|---|---:|
| Safari ordinary / sticky / nested inner / nested outer | 8 / 5 / 4 / 3 |
| Chrome ordinary / sticky / nested inner / nested outer | 8 / 5 / 4 / 3 |
| Preview PDF / Finder list | 10 / 8 |
| Mail / Notes / System Settings | 6 / 6 / 3 |
| VS Code editor / sidebar / Slack | 5 / 2 / 4 |
| Word / Excel | 5 / 4 |
| Terminal / Qt / negative control | 3 / 2 / 2 |

Phase one counts the Safari and Chrome rows only, 40 of the 100
provisional points. Windows uses the same four scenarios for Chrome and
Edge. Its weights are not agreed yet. The other rows stay as a proposal
for later phases.

Phase 6 had partial observations for 17.5 points. Phase 7 raised this to 29.5, leaving 70.5 without comparable observations at that checkpoint. Later fixture passes do not qualify entire application categories. **Current weighted coverage is unknown.** Neither 5/7 nor 29.5% is a platform pass rate.

Under #265, divide the weight of qualifying cases by the entire agreed scope, including unknowns. Continue at ≥80% only with near-zero false positives and reliable unsupported detection. Conditional continuation covers 50% to below 80% or a concentrated gap with a testable remedy. Stop below 50%, for persistent false positives or for generally unpredictable motion. Never offset known wrong images with coverage.

## Chrome

The following browser trials ran on macOS. See [Windows](#windows) for the separate UIA baseline.

### Visible viewport review

**Phase 16, 2026-12-13, working tree on `5f4c3d08`.** This is a narrow
design milestone. No release gate or platform percentage changes. Use
the four checked images below for a developer preview, with copy, save,
history, pin and production entry points disabled. Never route an
arbitrary candidate to a verified state based on its engine or URL.

Chrome Stable 158.0.8127.109, isolated profile, 960 × 577 pt content at
2× on macOS 27.2.1. The [viewport extension](../../../tools/scroll-probe/README.md#visible-viewport-experiment-without-debugger-permission)
has activeTab, scripting and nativeMessaging permissions. It scrolls a
finite document from the top in steps of 287 pt or less. Each viewport
is captured twice and compared in full. The final live image is checked
once more before commit. Strict majority overlap, exact pixels, distinct
rows, unambiguous displacement, target identity, budget and geometry
checks are mandatory. The output remains a local candidate.

| Checked case | PNG pixels | Viewports | Listener time | Cross-run result |
|---|---|---:|---:|---|
| Controlled article | 1920 × 4112 | 7 | 14574 ms | Exact |
| RFC 1149 | 1920 × 3338 | 5 | 10306 ms | Exact |
| W3C Cool URIs | 1920 × 11370 | 19 | 37729 ms | Exact |
| Debian introduction | 1920 × 8720 | 15 | 29792 ms | Exact |
| SQLite | — | — | 32293 ms | Fractional bottom, refused |
| Sticky header and MDN | — | — | — | Overlap changed, refused |
| Second-click cancellation | — | — | — | Disconnected, no PNG |

Verification uses a separate foreground session and two endpoints from
the test harness. Compare every original RGBA pixel in each overlapping
reference strip, covering all rows including the edges. No trimming or
alignment search is allowed. The three public examples matched all 39
independent viewports. W3C and Debian had previously failed by three
and seven endpoint pixels respectively under CDP. This was a targeted
follow-up, not a second 20-site survey.

The original viewport prototype stopped at 4438 pt on SQLite. All
17 matching-position samples agreed, but a separately clamped final
viewport at 4438.5 pt differed by 162,718 pixels. That earlier export
is invalid. The updated last jump requests the document height so
Chrome clamps the position. It rejects an inexact readback. Never round
away a remaining physical pixel. The fixed waits for scrollbar fade
and repeat capture do not establish a strict settle p95. Total time,
coverage, other display scales, repeated-row pages and interruption
recovery remain open for product work.

Evidence under local `build/mac265/phase15/` includes `visible2.log`
and `low-*` for the independent sequence, `strict/` for the intermediate
build and `checked/` for the final run. From that directory the original
machine ran `RELOAD=1 bash checkrun rfc w3 debian sqlite article sticky mdn cancel`.
Run `bash proof checked` to repeat the offline comparison. Only the
checked hashes listed by the [offline checker](../../../tools/scroll-probe/README.md#independent-review-evidence)
are suitable for the prototype. No PNG or browser profile belongs in Git.

### Chrome Stable and lazy images

**Phase 15, 2026-12-13, working tree on `7943baac`.** Chrome Stable
158.0.8127.109 on macOS 27.2.1 at 2×, 960 × 720 pt window, 960 × 577 pt
viewport. The load-extension flag did not install the worker. Loading
the unpacked extension in the isolated profile through the Extensions
page worked. Native Messaging was registered only in the temporary
profile. Playwright activated the action on existing HTTP tabs. The
test did not use a personal profile or signed-in sites.

| Stable control | Evidence |
|---|---|
| Article | 1920 × 4112, 922 ms listener time. Exact top, bottom and five independent body references. Starting at y=350 retained that offset and produced identical PNG bytes. |
| Lazy image | Default probe rejected the pending image. Explicit preload decoded one image and restored its lazy attribute. 1920 × 9232, 1010 ms. Byte-identical to the eager control with both viewport comparisons exact. Broken image still rejected. |
| Sticky header | One sticky block detected. The complete PNG matched the static in-flow header control byte-for-byte. The actual scrolled reference still differed by 29,956 pixels. |
| Fixed header | One fixed block detected. Exact initial viewport and 4,768 different bottom pixels. |
| Refusals | Inner-only scroller, excessive dimensions, reflow and second-click cancellation produced no PNG. |

From local `build/mac265/phase15/` the harness ran `RELOAD=1 bash matrix article nopreload image eager sticky plain fixed lazy mid nested huge dynamic cancel`.
See `controls.log` and `control-results.log`. Use the
[probe instructions](../../../tools/scroll-probe/README.md#separate-cdp-root-document-experiment)
for the explicit preload permission and its side effects. Untouched
sticky/fixed layers may differ between full-document and scrolled
renderings. Retain those differences in the acceptance record.


#### Twenty-site CDP trial

Same Chrome Stable setup as the controls, with explicit image preload.
Each public page was opened in an isolated test profile and measured once.
The references are full-width viewport PNGs at the top and after an
independent scroll to the bottom. All pixel differences count. Listener
time excludes page load and the external reference capture. A refusal is
included even if no PNG was transferred. Numbers are per-run observations.

| Site | PNG height at 1920 px width | Listener ms | Top / bottom differing pixels or refusal |
|---|---:|---:|---|
| [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.html) | 3338 | 717 | 0 / 0 |
| [Wikipedia](https://en.wikipedia.org/wiki/Scroll_bar) | 16904 | 5085 | 165 / 26,961 |
| [MDN](https://developer.mozilla.org/en-US/docs/Web/API/Window/scrollY) | 6956 | 1040 | 1,102 / 199,542 |
| [W3C](https://www.w3.org/Provider/Style/URI.html) | 11370 | 1340 | 1 / 2 |
| [Python](https://docs.python.org/3/tutorial/introduction.html) | — | 1406 | raster_changed |
| [Rust](https://doc.rust-lang.org/book/ch01-01-installation.html) | 6932 | 876 | 0 / 88,886 |
| [Git](https://git-scm.com/docs/git-status) | — | 683 | geometry_changed |
| [Go](https://go.dev/doc/install) | 3184 | 957 | 38 / 322,915 |
| [SQLite](https://www.sqlite.org/whentouse.html) | 10030 | 1257 | 8 / 162,718 |
| [GNU](https://www.gnu.org/philosophy/free-sw.html) | — | 3835 | raster_changed |
| [Linux kernel](https://docs.kernel.org/process/howto.html) | 20606 | 4796 | 0 / 181,159 |
| [Qt](https://doc.qt.io/qt-6/qpoint.html) | — | 2 | unsupported_root |
| [Chrome](https://developer.chrome.com/docs/extensions/reference/api/debugger) | — | 486 | tile_budget |
| [Playwright](https://playwright.dev/docs/screenshots) | 4034 | 709 | 0 / 239,222 |
| [Mozilla](https://www.mozilla.org/en-US/about/manifesto/) | — | 72 | preload_reflow |
| [Apple](https://support.apple.com/en-us/102646) | 10252 | 1764 | 26,652 / 36 |
| [GitHub](https://docs.github.com/en/get-started/start-your-journey/hello-world) | — | 1439 | raster_changed |
| [IETF](https://www.ietf.org/about/introduction/) | 10508 | 1163 | 96 / 31,425 |
| [Debian](https://www.debian.org/intro/about) | 8720 | 1064 | 1 / 6 |
| [NumPy](https://numpy.org/doc/stable/user/absolute_beginners.html) | — | 2 | scale_or_budget |

Twelve candidates, eight refusals, one exact endpoint pair. This sample
does not measure usage-weighted coverage. Wikipedia loaded four images
but the document measured 8452 pt during capture and 8447 pt after the
external scroll. MDN had two sticky nodes and one scrollable pane. SQLite
reported a 4438.5 pt final offset for a 5015 pt document with a 577 pt
viewport. A one-physical-pixel displacement explained interior differences
in a diagnostic comparison. Neither shifted nor cropped comparisons count
as passes. W3C missed by just three pixels across two references.

The fixture tests and this matrix used the worker and host from
`1eac6037`. In `build/mac265/phase15/`, `bash sites` invokes the
isolated browser harness with the URLs in `urls.json`. `sites.log`,
`public.jsonl`, `report.log` and `summary.py` preserve the comparisons.
Earlier phases below describe the evidence at their respective revisions.

### Chrome CDP root document

**Phase 14, 2026-12-13.** The [separate prototype](../../../tools/scroll-probe/README.md#separate-cdp-root-document-experiment)
attaches to an existing test tab through Native Messaging and the extension
debugger API. Chrome for Testing 159.0.8154.6, headed, macOS 27.2.1,
960 × 720 pt window, 2×. No personal profile or persistent debugging port.
Playwright opened the pages and triggered the extension action. The
extension issued the screenshot commands. During capture no wheel or page
scroll was requested. The harness independently scrolled to the bottom
**after** capture to obtain the second viewport reference.

The debugger notice reduced the initial 633 pt viewport to 577 pt.
An early capture failed during that transition. Wait for stable geometry,
require the original document width, height and scroll offset and verify
the viewport again before commit. Scroll positions 0 and 350 pt on the
controlled page produced byte-identical PNGs, preserving the original
position in each case. All CDP results retain `complete=false`.
Wheel SD and settle p95 are inapplicable to this path. The figures below
are single-run observations, not substitutions for those gates.

| Case | Candidate px | First raster ms | Listener ms | Different pixels at top / bottom |
|---|---|---:|---:|---|
| 85 paragraphs | 1920 × 4112 | 207 | 904 | 0 / 0, also zero across five independent body references |
| RFC 1149 | 1920 × 3338 | 107 | 680 | 0 / 0 |
| W3C Cool URIs | 1920 × 11370 | 436 | 1356 | 1 / 2 |
| MDN scrollY | 1920 × 6956 | 260 | 986 | 1102 / 199542 |
| Wikipedia Scrollbar | Rejected | — | 3 | Pending image |
| Sticky header | 1920 × 4184 | 215 | 908 | 0 / 29956 |
| Six copies of the article | 1920 × 24512 | 2315 | 5959 | 0 / 0, zero across the repeated body |

First raster sums the first screenshot command for each clip. Listener
time includes attachment, stabilization, repeat capture, local transfer
and validation, excluding page load and external references. Each reference
is 1920 × 1154 px. The earlier headless size-only check was insufficient.
MDN also failed an earlier repeat-raster comparison. The sticky fixture
shows why a scrolled viewport can differ from a root rendering. No pixels
are exempted from comparison. The public-page differences remain open.

**Long documents.** Two identical 24,512-row single captures still
duplicated content around row 16,394, displacing later rows by 64 px.
The first single-raster result is invalid. A conservative local switch
above 16,384 rows now selects overlapping clips. This is an empirical
guard, not a universal Chrome limit. The 16-clip run matched all six
repetitions and both endpoint references. The non-scrolling root with a
scrollable inner pane, pending lazy image, excessive height and changing
height were rejected. A second click cancelled the active session
without publishing a PNG.

**Lower permission comparison.** A separate temporary activeTab and
scripting harness used actual DOM scrolling and `captureVisibleTab`.
A 633 pt viewport advanced by at most 315 pt. No output was certified.
Times cover the sampling loop, excluding assembly. The middle-column
comparison below is diagnostic only. All full-width overlap checks still
apply.

| Case | Frames | Sampling ms | Observation |
|---|---:|---:|---|
| Article | 6 | 3503 | Every pair had differences in the outer 40 px strips only |
| RFC 1149 | 5 | 2715 | Same edge issue |
| W3C | 18 | 10910 | Same edge issue |
| MDN | 11 | 6585 | All ten pairs also differed in the interior |
| Wikipedia | 1 retained | 893 | Geometry changed, stopped |

**Decision.** Continue CDP as an opt-in research path. Keep the existing
observer free of debugger permission. Do not ship a default extension or
enable a menu. Require four-edge, complete body and sticky/lazy validation
on representative Stable Chrome tabs and an explicit permissions decision
first. The current prototype does not capture the hidden contents of
nested scrollers or automatically force lazy resources to load.

**Local evidence.** Under `build/mac265/phase14`, `final/test` ran the 13
final cases, including the mid-page control and cancellation. From
`final/` run `bash test` on the original machine with a fresh output
directory. `run.log`, `measurements.jsonl`, `verify.log` and `SHA256SUMS`
describe that run. `single/` retains the failed long capture, `initial/`
the first developer run. A cached earlier worker also failed against
newer host metadata. Subsequent runs used fresh profiles. The low-permission
control lives in `lowrun`, `low.log`, `low-results.log` and `inner.log`.
No captures or browser profiles are tracked in Git.

### Chrome Native Messaging

**Phase 13, schema 21, 2026-12-13.** An extension action on an already open
test tab supplied live document coordinates without a page title or an
automation controller in the evidence path. A direct Chrome-launched
probe had no macOS capture or AX permission and stopped before input.
In the [one-shot configuration](../../../tools/scroll-probe/README.md#optional-chrome-native-messaging-experiment-macos)
a separately started, permission-checked probe captures the screen. Chrome
only relays measurements. No personal Chrome profile was registered.

| Run | View height (pt) | Inputs | Strict p95 (ms) | Result |
|---|---:|---:|---:|---|
| Schema 20 controller | 633 | 11 | 107 / 94 | 1920 × 4107, missing five bottom rows |
| Schema 21 controller `tall` | 633 | 12 | 92 | 1920 × 4112 |
| Schema 20 controller `third` | 577 | 4 | — | Overlay hit moving-column veto |
| Schema 21 controller `compact2` | 577 | 13 | 91 | 1920 × 4112 after a rejected attempt |
| Extension `assisted`, `second`, `final` | 633 | 12 each | 100 / 98 / 115 | Three 1920 × 4112 exports on the same local article |
| Extension `cancelTest` | 633 | Interrupted | — | Second action at observed y=256 pt. STOP, no PNG |
| Controller `dynamic` | 633 | 1 | 89 | Rejected changed geometry |

The first ten equal inputs measured 256 px each at 633 pt and 236 px at
577 pt (SD 0 px). Maximum extension confirmation time was 240 ms. All
five listed positive schema 21 images matched the five phase 10 references
at x=40–1879, y=16–4095 with zero differing pixels. Controller exports
also matched all recorded body pairs. The extension saved no raw pairs.
The first two extension PNG hashes matched. The final build differed at
35 pixels inside x=1917–1919, y=1222–1246 in the full-width first frame.
The reason for this edge variation is unverified. Do not claim four-edge
acceptance, full-width fidelity or general Chrome support.

**Bottom and overlay.** The area-maximizing overlap rectangle excluded
five rows near rounded corners. Recover only rows unique to the final
shift below the last visible block. Require a majority-width blank strip
covering that block and all measured moving columns, inside the common
horizontal span, identical to a fresh capture. The recovered strip was
1760 × 5 px at x=80. Sides remain transparent. A conservative thumb travel
estimate limits input size without changing validation. The first attempt
(`full`) left just 4 px of travel and correctly rejected the 5 px extension.
Splitting the last two inputs avoided that case. The intermediate `short`
succeeded, while `compact` failed with `web_target_changed` after one input.
Do not remove either result from the record.

**Public pages.** Zero of four pages qualified. All seven measurements
stopped before the first wheel event. Reported child counts describe the
AX observation and do not establish the actual DOM structure.

| Target | Attempts | Observed blocker |
|---|---:|---|
| [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.html) | 2 controller | Zero AX items, including an HTTP 200 retry |
| [Wikipedia Scrollbar](https://en.wikipedia.org/wiki/Scroll_bar) | 1 controller | Zero AX items |
| [MDN scrollY](https://developer.mozilla.org/en-US/docs/Web/API/Window/scrollY) | 1 controller, 1 extension | Six direct items, fewer than three eligible visible blocks on extension recheck |
| [W3C Cool URIs](https://www.w3.org/Provider/Style/URI.html) | 2 extension | 88 direct items, visible AXSplitter rejected on diagnostic recheck |

**Reproduction.** macOS 27.2.1, 2× overlay, Release, 960 pt wide.
Stable 158.0.8127.109 used the phase 12 fixture command with 776 or
720 pt window height. Chrome for Testing 159.0.8154.6 used a 960 × 720 pt
window and an isolated temporary profile. From `build/mac265/phase13`,
`bash bridge final` starts `../../../tools/scroll-probe/chrome-host.py --listen`
and the local harness. Playwright opens the loopback copy of `verified.html`,
checks the target PID and title, warms AX at the pointer and triggers
the extension action. The browser observer uses the isolated main document.
The probe uses continuous adaptive wheel input from the top, zero interval
and six allowed locate attempts. Cold launch and wall time remain unqualified.
The evidence index counts completed scroll records, excluding the
permission preflight and interrupted session. Debug and Release passed
7/7 focused suites each. Worker lifecycle tests passed 3/3.

### Controlled Chrome observer

**Phase 12, schema 20, 2026-12-12.** The same 85-paragraph fixture that
yielded only a segment in phase 11 now has measured endpoints. A disposable
Chrome instance supplies live root geometry through a private pipe. No page
title, wheel count or stationary image determines completion. This is a
trusted-fixture experiment. The AX-only mode still cannot authorize a full page.

Use the [controller](../../../tools/scroll-probe/README.md#controlled-chrome-document-geometry-macos-research-only)
with `build/mac265/phase12/verified.html`. From that directory run
`node ../../../tools/scroll-probe/chrome-fixture.cjs ../../scroll-release/SnapTrayScrollProbe verified.html full > full.json`
with a fresh stem. The measured harness also activated the test PID and
hit-tested the fixture with `./param <pid> verified.html` during countdown.
This warms AX. The title check only guards the test driver. macOS 27.2.1,
Chrome 158.0.8127.109, 2× overlay, Release, raw pairs on, continuous wheel,
0 ms interval, one locate attempt in each successful final run. The controller
window was 960 × 776 pt. The AX and browser viewports both measured 960 × 633 pt.

| Run | Inputs | Strict p95 | Decision |
|---|---:|---:|---|
| Phase 11 `recorded` | 12 | 94 ms | 1920 × 4105 segment, absolute endpoints unavailable |
| `full` | 11 | 107 ms | 1920 × 4107, verified travel, exact body |
| `full2` | 11 | 94 ms | Same PNG SHA-256 as `full` |
| `mid2` | 0 | — | Started at 200 pt, rejected before input |
| `dynamic` | 1 | — | Added paragraph changed geometry, rejected |
| `withdrawn` | 11 | — | Fault injection withheld the second bottom reply. All 11 pairs accepted, final read rejected, no PNG |

Both final positive runs measured 0 → 1423 pt on a 2056 pt document.
Ten 128 pt inputs yielded 256 px each (sample SD 0 px), followed by 143 pt
and 286 px. Maximum reported position confirmation was 229 ms. Each output
matched all 22 retained body regions and five independent non-scrolling
references (x 40–1879, y 16–4095) with zero differing pixels. The assembler
retained a 1887 × 1247 px overlap viewport at (15, 14). The output omits
5 bottom pixels versus 4112 px and has transparent side strips after the
initial frame. The missing margin alone is 2.5 pt. **Do not claim the 2 pt
boundary gate, full-bleed fidelity or general website acceptance.** Wall
time and independent four-edge acceptance remain unmeasured for this batch.

Intermediate builds exposed three failures. `first` and `second` read old AX
coordinates after pixels moved. `match` mixed two offsets in one enumeration.
Re-read the same document without injecting another wheel event, then require
all original AX and image checks. `third` at 577 pt viewport height triggered
the moving-column veto near the overlay scrollbar. It remains a failed
configuration. `repeat` was an intermediate success. `middle` and `growth`
were earlier negative controls. Debug and Release passed 7/7 focused suites.
Keep ordinary Chrome, controlled Chrome and simulated UI results separate.

### Chrome visible blocks

**Phase 11, schema 19, experimental.** On Chrome 158.0.8127.109 without forced renderer accessibility, the tree could expose 85 paragraph boxes while character queries returned empty rectangles. `--chrome-visible` tracks the original ordered set of at most 256 direct web children. Every shared fully visible block must agree on travel, with at least three shared blocks spanning half the viewport. The coordinate is local to the segment. Both per-step and cumulative displacement must agree with the image within half a physical pixel.

In `recorded`, 20–25 blocks overlapped per step. Eleven 256 px shifts and a final 30 px shift produced a 1920 × 4105 segment in 6.67 s, strict p95 94 ms. DOM y moved 0 → 1423 pt for a 2056 pt document and a 633 pt viewport. The probe did not consume the DOM values. The body matched all 4080 rows of five independent references and every retained pair. **The result remains `complete=false`.**

Six initial empty-tree trials sent no input, including one with 45 lookups. Successful retries followed external focus and hit checks. A retry must revalidate the target. Appended content, edge-aligned text and a single large node were refused. Two development runs (`visible`, `last`) had frame-directory collisions. Exclude them from raw-pair claims. The final recorded run has all 12 pairs. No general website or automatic endpoint claim is justified.

### Character anchors and accessibility

Phases 7–10 tested ordinary and isolated Chrome sessions. Manual accessibility returned −25205 (attribute unsupported). Renderer accessibility exposed an AXWebArea, but its frame stayed at the viewport size. A single clipped text box changed from y=150, height 630 to y=147, height 633 after 192 pt of travel. Separate paragraphs were more useful. In four 128 px steps, immediate AX readings were 128, 0, 0 and 128 px. The middle readings caught up at 383 and 479 ms after dispatch.

With forced renderer accessibility, `AXBoundsForRange` could retain offscreen coordinates. A leading glyph gave 258 px against an observed 256 px. The fixed-anchor strategy therefore selects three separated trailing elements before input and never exchanges them during capture. The 85-paragraph fixture exported a 1920 × 4107 segment in 6.81 s, p95 120 ms, peak RSS 487,669,760 bytes. All 85 lines and x=[40,1880) across 4080 reference rows matched. A separate short run stopped at DOM y=320. Changing the child count or losing visual evidence rejected export. A single node and automatic mode were refused before input.

### False endpoints on 2026-11-10

At `2e9dcca6`, Chrome 156.0.8078.81 on macOS 27.0.1 arm64, 1470 × 956 logical at 2×, reported an AXWebArea identical to the 1470 × 836 viewport on the sticky GitHub issue page. No vertical scrollbar was exposed. Assuming native document geometry incorrectly set both endpoints true and stopped before any of ten requested inputs. Manual scrolling proved the page moved. No settle or SD statistic can be derived from that aborted run.

The local fix left unsupported web geometry unknown. All five retest records had empty position sources. For 120 pt wheel and continuous wheel, 10/10 inputs moved in each run but no nonzero shift passed. The 240 px candidates matched only 20.2–31.5% and 20.4–29.1% of moving rows, below 50%. Settle / confirmation p95 was 239 / 329 and 136 / 220 ms respectively. Posting to PID produced 10 unchanged frames, then ordinary input moved the page again. The exact PID failure remains unknown. Starting positions differed. Wrong-window harness attempts were excluded. The historical post-fix host suite passed 247/247 after sandbox GUI failures.

Tracked [original records](scroll-probe-2026-11-10/chrome.jsonl), [post-fix records](scroll-probe-2026-11-10/chrome-fixed.jsonl) and [computed summary](scroll-probe-2026-11-10/chrome-fixed-summary.json) preserve the original controls.

## Safari

The default path rejects a fraction without an offset. Early controls measured 10 × 144 px with SD 0 yet refused export. A 1230 pt page in a 510 pt viewport advanced in tenths, while a nested scroller moved 144 px with the outer fraction fixed at zero. Growing content changed the fractions at constant image motion. The original `dynamic` fixture contained a faulty append expression. Only the corrected `growth` run supports the height-change conclusion.

Schema 10 stopped conflicting targets after one input. Schema 12 compared web origin, fraction and visual shift diagnostically. Schema 13 added an explicit origin experiment for one matching Safari level. It still requires stable geometry, strict settle, independent visual agreement, endpoint and live final-body checks. **Known wrong export:** `fixed2` lost part of the first digit at a 17 px left crop. Individual moving columns now veto that crop at both 300 and 0 ms intervals. The 51-line ordinary and sticky controls matched 2448 non-scrolling reference rows, with final DOM offsets 720 and 768 pt.

### Public pages and recovery

| Page | Evidence and remaining limits |
|---|---|
| [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.html) | 890 × 620, eight inputs, p95 87 ms, 1780 × 3333 export. Central 3324 rows matched a 730 pt tall viewport. The latter still rejected a side crop at both tested waits. |
| [Wikipedia Screenshot](https://en.wikipedia.org/wiki/Screenshot) | Height 4227 → 4222 pt. At step 2 the origin moved 142 px and the image 151 px, including after pre-scrolling. Returning to the top restored 4227 pt, blocking restart. At 1240 × 750 no common overlap remained after five steps. |
| [MDN scrollHeight](https://developer.mozilla.org/en-US/docs/Web/API/Element/scrollHeight) | 71 adaptive inputs reached fraction 1, p95 93 ms. Moving columns prevented export. The fixed-step control hit 128 inputs at fraction 0.9077. |
| [MDN lazy loading guide](https://developer.mozilla.org/en-US/docs/Web/Performance/Guides/Lazy_loading) | A 34-input run reached the bottom but failed the crop check. With a 62 pt cap, early rejection cut 68 inputs to 27 and 20.49 s to 8.19 s. A separate local deferred-load fixture demonstrated actual height growth. |
| [W3C Cool URIs](https://www.w3.org/Provider/Style/URI.html) | The 126 px overlay thumb moved opposite the content. A 256 px content shift generated 26 false motion votes in a right-edge column. Limiting input to 50 pt removed the conflict without masking pixels. |

W3C comparisons used the same 5964 pt article. All successful runs matched the long-wait body in common columns x=[15,1762). Outer chrome differed. The final shorter input is separate from the constant-step sample.

| Viewport (pt) | Extra wait (ms) | Raw pairs | Inputs | Wall (s) | Result |
|---|---:|---|---:|---:|---|
| 890 × 620 | 0 | saved | 43 | 19.23 | rejected |
| 890 × 620 | 1200 | saved | 43 | 72.43 | 11914 central rows matched other captures |
| 890 × 620 | 0 | saved | 107 | 45.17 | 50 pt cap, exported |
| 890 × 620 | 0 | omitted | 107 | 32.34 | exported |
| 890 × 825 | 0 | omitted | 56 | 19.78 / 20.03 | 92 pt cap, final p95 104 ms |

The overlay estimate only limits input when the step budget permits. Geometry, elapsed wait and frame saving all affect time. Do not attribute the whole difference to one change.

### Session safety

Cancellation during capture or while waiting for the top preserved an existing file. Attempt identities prevent stale callbacks, duplicate steps and a late writer from replacing a new result. Cancellation competes with the atomic commit transition. A committed file retains its success record.

A controlled 52-line page grew from 1248 to 1440 pt. With explicit restart enabled, two failed steps were discarded. After an external return to the top, the same foreground element, URL, height, bounds and identical pixels had to remain valid for at least 300 ms. Eight new steps reached offset 930 pt, p95 75 ms. The 1780 × 2875 result matched all 60 lines and all common columns of the static control. The retry shares the original budget. Navigation, a second change, height reversion, timeout after ten seconds or exhaustion of four total steps all prevented output. The probe never injects reverse input.

## Initial baseline and native applications

### Initial comparison

Phase 1 used 2× lossless captures and continuous wheel input. Every constant ten-step series had SD 0 px. Whole-viewport matching accepted 0/10 except Preview at 128 pt (3/10). The table compares fresh runs. The same-frame replays below isolate the assembler.

| Target | Input (pt) | Content shift (px) | Strict p95 before → after (ms) | Result |
|---|---:|---|---:|---|
| Finder, 80 files | 57 | 10 × 114 | 160 → 135 | clipped icons → fresh run retained icons |
| Finder, 80 files | 112 | 10 × 224 then 6 | 134 → 138 | both 1330 × 3285 |
| Preview, four pages | 72 | 10 × 144 | 83 → 72 | both rejected |
| Preview, four pages | 128 | 10 × 256 | 79 → 109 | refused → 1780 × 3653 segment |
| Safari, local article | 72 | 10 × 144 | 160 → 157 | both lacked an accepted offset |

### Preview geometry

- At 72 pt, page-gap discrepancies entered the overlap on pair 4 and eliminated the common region at pair 8. At 128 pt, two pairs differed only at x=262 in the measured interior. A wider exact rectangle (19,298,1742,795) preserved the seam and all moving columns. The original failed at prefix 5. Replay and retest recovered 141 ordered lines, fraction 0.00394 → 0.48442, a segment only.
- On two pages, 64 and 128 pt steps at 585 pt viewport height agreed across x=[19,1761) and 3209 independently captured rows. The 457 pt viewport failed at pair 9. Changing width can change the background and page gaps. No comparison tolerance is applied during assembly.
- Four pages failed at 890 × 588 (pair 37, no unique votes), 890 × 908 (lost moving columns), 960 × 588 (weak evidence) and 960 × 908 (endpoint disagreement). At 960 × 716 a raised seam preserved the full prefix and appended 370 final rows once. All overlapping observations of both ends had to agree. The first live run timed out at pair 38. An unchanged retry produced 1920 × 6421, 39 × 128 px, p95 144 ms and 200 ordered lines. The body matched 6412 rows at another height. A different width changed 235,596 aligned pixels by up to 8 channel values.
- The 145-row ledger passed at 890 and 960 × 619 but failed at 960 × 668. The two-page PDF passed at 960 × 649 but failed at 960 × 642. Combining short final inputs did not resolve either refusal. Never resize a user's window to force a passing case.

### Finder rows

- **Known wrong exports.** The early 57 pt run dropped the first 80 px of icons. The 40 pt run aligned with a repeating pattern until the 66 px final shift and lost 62,880 pixels. Replays now reject both. Repeating columns can veto a crop but never establish displacement.
- At 38 pt, ten 76 px shifts matched all 2,135,936 body pixels in a single tall reference. On 80 files, different earlier strides differed at 1,934 pixels in row 026, maximum channel delta 2. Later phase 9 refusals still reproduce from pair 1.
- Three retained AXRows now corroborate native offsets and terminal row visibility. On 40 files the 38 pt control took 3.90 s and the adaptive run took 2.74 s (five 128 px shifts and a final 120 px). The common bodies agreed. A tall system capture differed by one channel value at 1,978,620 pixels. The 80-file run took 7.22 s, 17 × 128 plus 70 px, p95 89 ms. All IDs were present. Three rows still differed across runs at 9,776 pixels, maximum delta 2. Fresh successes did not establish a rendering fix.

### Other macOS targets

System Settings reported 13 × 76 px plus a final 48 px, p95 78 ms and both endpoints. Its height changed from 1294 to 1237 pt, so the diagnostic sweep is not a verified export. Notes yielded no area at two points with unknown content. VS Code 1.145.2 exposed no position under manual accessibility. Forced accessibility exposed a fixed web viewport, and four 64 pt requests moved 160 px each without a usable text anchor. These cases remain outside the browser-first release claim.

## Performance controls

Wall times include process startup, configured waits and export, excluding fixture setup. Use within-batch controls. Retained payload and peak RSS measure different things.

| Change | Comparison | Result |
|---|---|---|
| Compressed replay, phase 3 | 80 files / wide two-page / four-page failure | Raw ARGB 331,968,000 / 287,539,200 / 686,595,840 bytes. Retained 33,939,388 / 41,770,965 / 76,125,858 bytes. The four-page refusal remained mandatory. |
| Exact patches, phase 4 | Eight sequences, three alternating runs per binary, including PNG decode | Median 14.28 → 9.65 s, peak RSS 229,376,000 → 164,642,816 bytes. Four successful pixel hashes and four rejection causes unchanged. |
| Release and interval, phase 5 | Two pages, 890 × 585 | Debug without raw pairs 14.51 s. Release with raw pairs 13.46 s. Without raw pairs, medians 10.85 → 5.53 s for 300 → 0 ms. Three trials per setting, identical body. |
| Idle wait only, phase 5 | Four pages, 960 × 716 | 27.10 → 13.43 s. Both runs matched in common columns. |
| Crop before Qt conversion, phase 6 | Two pages, three runs per configuration, zero interval, no raw pairs | Baseline 5.63 s / 401.2 MiB median peak RSS. Native crop 5.48 s / 258.3 MiB. Adaptive 3.27 s / 222.2 MiB. All common columns matched. |
| Adaptive steps, phase 6 | Four pages / three-page ledger | 20 steps in 7.62 s / 14 steps in 5.42 s. Each matched its phase 5 control. |

**Repeated captures in one process, 2026-12-28.** macOS 27.2.1 arm64,
Qt 6.12.1, Debug, working tree on `e026ba04`. The controller ran on
synthetic frames from a test backend, three captures per case, with no
window capture or PNG encoding.

```bash
QTEST_FUNCTION_TIMEOUT=1200000 SNAPTRAY_SCROLL_TEST_MEMORY=3 \
  build/bin/App_MainApplicationTrayMenu scrollCaptureRepeatedMemory
```

| Case | Frame, step and budget | Stopped at | Output px | Allocated at preview | Allocated after cancel | Footprint at preview | Time |
|---|---|---|---|---:|---:|---:|---:|
| Steps | 400 × 480, 16 px, 128 steps | Step limit, 128 joins | 400 × 2528 | 17–27 MiB | 13–14 MiB | 78–193 MiB | 26.5–38.9 s |
| Pixels | 1852 × 1262, 256 px, 512 steps, flat content | Output pixel limit, 136 joins | 1852 × 36078 | 270–280 MiB | 15 MiB | 388–509 MiB | 47.0–47.1 s |
| Payload | Same frame, content that barely compresses | Retained-frame limit, 71 joins | 1852 × 19438 | 272–283 MiB | 16 MiB | 528–639 MiB | 29.6–29.7 s |

- Every output equals the generated document row for row, and each case
  ended with "Capture limit reached."
- Allocated bytes returned to 13–16 MiB after every cancel, so a later
  capture keeps nothing from an earlier one.
- The footprint stayed at 382–525 MiB after the large captures. `vmmap`
  attributes it to empty large allocator regions, 342 MiB after one
  pixel-limit capture, and it did not grow with further captures.
- The process peak footprint was 832 MiB over the nine captures.
- The payload case shows that a page of photographs can stop near
  36 megapixels, well before the 64 Mi-pixel output limit.

The compressed payload, previous frame and constraint map share a 256 MiB limit. The output has its own 64 × 1024 × 1024 pixel limit. Neither includes all capture, decoding and encoding buffers. The four-page phase 4 retry reached 418,250,752 bytes RSS and took 96.82 s in Debug with raw pairs. The 177.15 s earlier failure included unrelated desktop slowdown. A low settle p95 alone does not guarantee interactive performance.

## Evidence index

| Manual experiment | Tracked evidence |
|---|---|
| [Manual scroll replay](#manual-scroll-replay) | [Trajectories and assertions](../../../tests/ScrollCapture/tst_ManualReplay.cpp) and [source images](../../../tests/ScrollCapture/fixtures/scrollsnap/) |
| [Browser wheel replay](#browser-wheel-replay) | Local-only `build/ls3/` with `test.html`, `grab.swift`, `check.cpp`, raw frames, `safari.log` and `chrome.log` |
| [Manual matcher comparison](#manual-matcher-comparison) | Local-only `build/ls3/compare/` with `all`, `SHA256SUMS`, `trial.cpp`, `trial.swift`, `trial.rs`, `diag.txt`, `metrics.py` and `results.csv` |
| [Automated browser follow-up](#automated-browser-follow-up) | Same local directory with `live.list`, `checks`, `edge.check`, `initial.csv`, `performance.csv` and compressed inputs under `data/` |
| [Fixed sidebar replay](#fixed-sidebar-replay) | Local `build/ls3/compare/LongShot-Phase4A.zip` with comparison rows, per-frame checks, timings and input hashes |
| [Fixed header and footer replay](#fixed-header-and-footer-replay) | Local `build/ls3/compare/LongShot-Phase4B.zip` with 28 results, per-frame checks, input hashes and four Chrome outputs |
| [Blank and repeated content replay](#blank-and-repeated-content-replay) | Local `build/ls3/compare/phaseC/LongShot-Phase4C.zip` with the three archived modes, synchronized WebKit results and output PNGs |
| [Dynamic content replay](#dynamic-content-replay) | Local `build/ls3/compare/phaseD/LongShot-Phase4D.zip` with WebKit frames, references, replay tools and output comparisons |
| [Manual controller validation](#manual-controller-validation) | Local `build/ls3/compare/phaseE/` with the archived replay harness, log, preview outputs and timed browser fixture |
| [Manual browser input and recovery](#manual-browser-input-and-recovery) | Local `build/ls3/compare/phaseF/LongShot-Phase4F.zip` with controller traces, toolbar snapshots, outputs and reference renders |
| [Native manual browser verification](#native-manual-browser-verification) | Local `build/ls3/compare/phaseF/native/LongShot-Phase4F-Native.zip` with native logs, previews, comparisons and final images |
| [Public manual browser trials](#public-manual-browser-trials) | Local `build/ls3/compare/phaseG/LongShot-Phase4G.zip` with run history, selected images and sampled comparisons |
| [Manual browser hover handling](#manual-browser-hover-handling) | Local `build/ls3/compare/phaseI/LongShot-Phase4I.zip` with per-run results, previews, selected exports and region comparisons |
| [Dynamic browser content and momentum](#dynamic-browser-content-and-momentum) | Local `build/ls3/compare/phaseH/LongShot-Phase4H.zip` with test outcomes, previews, selected segments and comparisons |

The November records and phase 9 CSV linked above are tracked. December runs used macOS 27.2.1 arm64, Retina 2×, automatic overlay scrollbars and Qt 6.12.1 in the initial series. December baseline `1448b2d2` used new fixtures because the original #428 PNGs were unavailable. Do not treat these as replays of #428.

Windows batches W1–W14 use local-only `build/w265/` with the run keys above,
`cref/`, `eref4/`, `trial.py`, `ref.py` and `compare.py`. Keep profiles and
desktop captures private. See [Windows](#windows) for pre-integration controls.

| Windows application batch | Local evidence under `build/w265/` unless noted |
|---|---|
| [Windows internal candidate at 125%](#windows-internal-candidate-at-125) | `build/beta-live/` for controlled and public runs, `.measure` wheel samples, installed-app trials and theme checks. Installer and binaries under `build/longshot-beta/` |
| [Windows article bottom and pixel budget at 125%](#windows-article-bottom-and-pixel-budget-at-125) | `build/longshot-r3/<browser>-max-landmark*` with the earlier independent article references, plus `chrome-max-pixels/` with wheel samples, frames, UIA log and memory samples |
| [Windows article and input limits at 125%](#windows-article-and-input-limits-at-125) | `build/longshot-r2/<browser>-max-landmark*` including separate wheel references and drift refusals, plus `chrome-limit/` with frames, UIA log and working set samples |
| [Windows controller checks at 125%](#windows-controller-checks-at-125) | `build/longshot-win-567/<browser>-*` for sticky, up, button, cancel and long trials, with separate sticky wheel and extended references |
| [Windows public pages](#windows-public-pages-at-150) | `build/matrix-265/site*` for application logs, accepted frames, saved PNGs, UIA landmarks and independent desktop wheel series |
| Windows [100%](#windows-controls-at-100) and [125%](#windows-controls-at-125) | `build/matrix-265/96-*`, `120-*`, `site*.<browser>.96.*` and `site*.<browser>.120.*` for the controls, paired public runs and alternate references |
| [Windows safety checks](#windows-interruption-and-200-checks) | `build/matrix-265/guards96.log`, `guards120.log` and `192-*` for interruption controls and 200% desktop samples |
| [Conversation and sidebar controls](#windows-conversation-and-sidebar-controls-at-150) | `build/matrix-265/*chat*` and `site2[01].*` for both directions and the separate desktop references |
| [Chrome article limits](#chrome-article-limits-at-150) | `build/remaining-265/site*` for raw landmarks, Qt logs, desktop frames, saved PNGs and independent wheel and UIA series |
| [Chrome reading columns](#chrome-reading-columns-at-150) | `build/columns-265/site*` for live Qt logs, frames, PNGs and wheel references. `build/scroll-research-265/site*` for independent initial geometry and wheel steps |
| [Chrome public-page refusals](#chrome-public-page-refusals-at-150) | `build/public-265/site*` with Qt logs, rejected and accepted frames, desktop samples, PNGs and separate `*.reference` series. Old `siteNN-*` runs in the earlier worktree's `build/longshot/` |
| [Chrome document edges](#chrome-document-edges-at-150) | `build/chrome-265/` with the live keys above, `*.sweep` geometry, `*.measure` wheel samples, padded `extended.png`, Qt logs, frames and exports |
| [Edge rounded documents](#edge-rounded-documents-at-150) | `build/edge-265/` with the live keys above, `*.measure` desktop wheel samples, `edge-article.offset`, geometry, Qt logs, frames and exports |
| [Live rerun after #540](#windows-live-rerun-after-540) | `build/phase1-265/` with the keys above, Qt logs, accepted frames, exports and long-pane wheel references |
| [Notepad follow-up](#notepad-follow-up) | `note-uia-20261225/` with `probe.ps1`, window captures, `positions.log` and the comparison scripts |
| [Maximized edges and refusals](#windows-maximized-browser-edges) | `maxcheck-*`, `maxinfo-*`, `maxproof-*`, `maxproof2-*`, `maxwarn-*`, `reject-*`, `reject2-*`, `outer-*.log`, `warn.log`, `last-tests.log`, `finaltray.log`, `finalkey.log` |
| [Article and list segments](#windows-article-and-list-segments) | `col1-*`, `col2-*`, `col3-*`, `cert-*`, desktop wheel frames and app logs |
| [Physical pane proof](#windows-physical-pane-proof) | `proof-*`, independent desktop wheel references, live logs, accepted frames and exports |
| [Chromium 100% and 150%](#chromium-at-100-and-150) | `raw-*`, `live-*`, `sidebar-*`, `inset-*`, `matrix.py`, `report.py`, `sidecheck.py`, accepted frames, desktop endpoints, HUD, preview and PNG. Superseded runs in `base-*`, `fix1-*` and `fix2-*`. |

The 2026-12-28 live runs and the scripts that drove them are under
`build/mac265/live-20261228/`, without a manifest. See
[recorded runs checked offline](#recorded-runs-checked-offline).

The following paths are **local only** under Git-ignored `build/mac265/`. Each directory has a `measurements.jsonl` manifest. Counts include controls, preflight refusals and intermediate builds, so do not combine them into a success rate. For full historical prose, inspect the pre-consolidation tree with `git ls-tree -r --name-only 437d4b64 -- docs/developer/validation` and `git show 437d4b64:<path>` in Git.

| Phase | Directory | Schema | Records | Inputs | Strict settles | Raw PNGs | Evidence to inspect |
|---|---|---|---:|---:|---:|---:|---|
| 1 | root | 9 | 16 | 134 | 134 | 268 | `comparison.log`, `finder`, `icons`, `stride`, `retest`, `preview`, `small` |
| 2 | `phase2/` | 9–10 | 12 | 105 | 105 | 210 | `tall.png`, `short`, `fresh`, `second`, `half`, `final` |
| 3 | `phase3/` | 11 | 10 | 165 | 165 | 330 | `cancel.log`, `diagnosis.log`, `proof.log`, `compare.log` |
| 4 | `phase4/` | 11–12 | 9 | 209 | 208 | 418 | `original.results`, `replay.results`, `proof.log`, `repeat` |
| 5 | `phase5/` | 13 | 27 | 406 | 406 | 232 | `verified.log`, `compare.log`, `text.log`, `fixed2`, `edge`, `flush` |
| 6 | `phase6/` | 13–14 | 35 | 748 | 748 | 1028 | `results.log`, `w3.log`, `rfc.log`, `pixels.log`, `SHA256SUMS` |
| 7 | `phase7/` | 15 | 19 | 496 | 496 | 292 | `geometry.log`, `pixels.log`, `thumb.log`, `mdnEarly` |
| 8 | `phase8/` | 15–16 | 21 | 81 | 81 | 116 | `identity.log`, `validation.log`, `results.log` |
| 9 | `phase9/` | 16–17 | 21 | 261 | 261 | 522 | `matrix-results.json`, `matrix.py`, `verify.log`, `cancel2.log`. Only the eight CSV rows are formal trials. |
| 10 | `phase10/` | 17–18 | 30 | 232 | 232 | 400 | `summary.log`, `replay.log`, `verified`, `ref0.png` through `ref4.png` |
| 11 | `phase11/` | 19 | 16 | 87 | 87 | 146 | Working tree. `report.log`, `pixels.log`, `recorded`, `unready`, `changed`, `edge` |
| 12 | `phase12/` | 20 | 12 | 64 | 64 | 128 | Working tree. `full`, `full2`, `withdrawn`, `dynamic`, `mid2`, `pixels.log`, `SHA256SUMS` |
| 13 | `phase13/` | 21 | 16 | 88 | 88 | 104 | Working tree. `summary.log`, `pixels.log`, `diff.log`, `SHA256SUMS`, `final.png`, `w3final.json`, `mdnfinal.json` |
| 14 | `phase14/final/` | CDP | 13 | 0 | — | 0 | Separate candidate protocol. Seven candidates, twelve viewport references, six refusals or cancellations. No wheel pairs. |
| 15 | `phase15/` | Stable CDP | 33 | 0 | — | 0 | 13 controls and 20 public sites, 19 candidates. Independent reference images are outside the wheel-pair counts. |
| 16 | `phase15/checked/` | Stable viewport | 8 | 0 wheel | — | 0 | 4 candidates, 4 stops. Separate DOM jumps and 46 independent reference frames for the four candidates. See `proof.log`. |

The automatic application trial is indexed separately in [automatic window evidence](#automatic-window-evidence). Inputs include discarded attempts recorded inside a session. Raw PNGs count the paths in the records, excluding separate window references and cancelled runs without a record. A disabled or failed frame save leaves fewer PNGs than twice the number of inputs.

## Updating this document

1. Update the decision and the relevant platform and application sections in place. Update the [handoff](../scrolling-capture-handoff.md) when the next milestone changes. Add one evidence-index row for a new batch. Keep contrary results, superseded defects and the revision that changed the conclusion. Do not create a new phase report.
2. Record the revision or working-tree base, schema, fixture, OS, app version, scale, scrollbar mode, viewport, step policy, interval, raw-saving mode and exact command. Follow the [probe guide](../../../tools/scroll-probe/README.md) for build, permissions and options. Run `ctest --test-dir build -R ScrollCapture --output-on-failure` and record the result separately from native trials.
3. Keep raw captures, window titles, browser profiles and machine-specific logs local. Track only reviewed summaries and sanitized fixture data. The validation directory is not excluded by the documentation site configuration.
4. Use separate per-run rows for new formal trials. Keep the original phase 9 CSV immutable. Report zero-input stops, discarded attempts, incorrect targets, false endpoints, wrong images and verified exports with separate denominators. Recalculate coverage only with an agreed scope and complete accounting for unknowns.
