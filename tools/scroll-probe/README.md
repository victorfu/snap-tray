# scroll-probe

Developer tool for [#265](https://github.com/victorfu/snap-tray/issues/265). It shows the scroll area that the
system accessibility API reports under the cursor (macOS AX, Windows UI Automation) and measures
programmatic scrolling against lossless captures. It is not part of the product: it only drives the
`scrollcapture` modules (`ScrollAreaLocator`, `ScrollInjector`, `FrameSettleDetector`,
`RowHashShiftEstimator`, `ScrollContentAssembler`) that a future long-screenshot feature would use. The product feature stays
off (`PlatformCapabilities::supportsScrollCapture`).

Keep results and release decisions in the [scrolling capture acceptance record](../../docs/developer/validation/scroll-capture.md).

## Build

The app build scripts build only SnapTray and its dependencies. With `BUILD_TESTING` on
(the default), build the probe separately after configuring the app.

```bash
./scripts/build.sh
cmake --build build --target SnapTrayScrollProbe
```

On Windows, run `scripts\build.bat` first, then the same `cmake --build` line in an x64 MSVC developer shell.

The binary is `build/bin/SnapTrayScrollProbe` (`build\bin\SnapTrayScrollProbe.exe` on Windows), next to
`SnapTray-Debug`. If `cmake --build` reports an unknown target, reconfigure with
`cmake -S . -B build -DBUILD_TESTING=ON`.

Permissions:

- macOS: the terminal that runs the probe needs Accessibility (reading AX and posting scroll events)
  and Screen Recording (captures). The `environment` field of each record shows
  `accessibilityTrusted`, `postEventAccess` and `screenCaptureAccess`.
- Windows: none. Windows of elevated applications report `blocked` unless the probe is elevated too.
  `wheel-delta` needs "Scroll inactive windows when I hover over them" (the default) or the target
  focused; otherwise the repeat fails with that reason instead of scrolling the focused terminal.
- Linux: not implemented; every query reports `unsupported`.

## Inspect

```bash
build/bin/SnapTrayScrollProbe inspect [--level N] [--ax-boost manual|enhanced|both]
```

Draws a border around the scroll area under the cursor with its role, nesting level, and position. The
overlay label follows position changes; the terminal gets a line only when the area itself (process,
role, level or bounds) changes, so inspecting the terminal that runs the probe does not loop. `--level 1`
selects the next scroll area outward.

Inspect registers session-only global shortcuts through `HotkeyManager`:

- `Ctrl+Alt+Shift+Up` / `Down`: cycle outward / inward, wrapping at the end.
- `Ctrl+Alt+Shift+M`: measure once at the cursor after releasing all modifiers.
  It uses the selected level and CLI measurement options, with zero countdown
  and one repeat. Pass `--scroll wheel-delta --amount 120` to include scrolling;
  without `--scroll`, it records detection/position only. `--output` appends JSON.
- `Ctrl+Alt+Shift+Q`: stop (including a pending or active measurement).

Keep the cursor over the intended area until the measurement starts. A held
Ctrl/Alt/Shift/Meta modifier cancels the request after three seconds. On Windows,
the guard uses physical `GetAsyncKeyState` state even while the probe is in the
background. Keypad/layout flags are excluded. A timeout logs the limit and
reported modifiers; an explicit stop has its own cancellation message.
While a request is pending or running, additional measure/level shortcuts are
ignored with a reason on stderr. Non-scrollable gaps preserve the selected level;
finding an area with fewer nested levels resets selection to level 0.
Unavailable Up/Down/M shortcuts are reported and disabled individually. Failure
to register the mandatory Q stop shortcut exits. Registration errors do not
assume another application caused a conflict.
These shortcuts do not initialize or persist the product's hotkey settings.

### Chromium and Electron (macOS)

Chrome and Electron apps build the accessibility tree of their web content only for assistive clients,
so by default they may report just an outer `AXScrollArea` with no position. `--ax-boost` asks the
target to build it, once per process, the way macshot's element snapping does:

| Mode | Sets |
|---|---|
| `manual` | `AXManualAccessibility` (Electron's switch) |
| `enhanced` | `AXEnhancedUserInterface` (what VoiceOver sets) |
| `both` | both |
| `all` (measure only) | each of the above in turn, restoring in between |

The previous values are restored when the probe exits, including on Ctrl+C. If `AXEnhancedUserInterface`
was already on (VoiceOver), it is left alone. Chromium can return an error and still build the tree, so
the AXError codes are only logged; whether a mode works is decided by locating again. `--ax-wait`
(default 1000 ms) is the pause after each request. `AXEnhancedUserInterface` can make some apps animate
window changes oddly while it is on.

Without the probe, `chrome://accessibility` ("Native accessibility API support") or launching Chrome with
`--force-renderer-accessibility` gives the same comparison.

## Measure

```bash
# Phase 1: detection and position only
build/bin/SnapTrayScrollProbe measure --app-label "Safari article" --output results.jsonl

# Phase 2: also scroll 10 times by 120 px and measure each scroll
build/bin/SnapTrayScrollProbe measure --scroll wheel-pixels --amount 120 --repeats 10 \
    --app-label "Safari article" --output results.jsonl
```

After `--delay` seconds (default 3), the probe measures the scroll area under the cursor and appends one
JSON line to `--output` (and stdout). Keep the mouse still during a measurement.
On Windows, level 0 sends wheel input at the selected point after confirming the
same UIA target is still there. An explicit outer level may probe alternate
points to bypass a nested area. Composite split-view layout containers are
excluded from target selection. Windows content exports move the pointer away
from the captured area between injections when there is enough clearance, to
avoid hover effects and cursor highlights. The phase records the parking point
when one is available, and restores the original point at the end.

Scroll methods:

| Method | Platform | `--amount` |
|---|---|---|
| `wheel-pixels` | macOS | pixels (points) per scroll |
| `wheel-pixels-continuous` | macOS | the same, flagged continuous (handled like a trackpad) |
| `wheel-delta` | Windows | wheel units, 120 = one notch; try 40 as well |
| `pattern-small-increment` | Windows | ScrollPattern small increments |
| `pattern-set-percent` | Windows | uses `--percent` instead |

Other options: `--level`, `--attempts` (accessibility queries before giving up, default 3),
`--ax-boost` (see above; `--enable-ax` is `--ax-boost all`), `--ax-wait`, `--post-to-process` (macOS: `CGEventPostToPid` without moving the cursor), `--timeout`
(settle timeout, default 1500 ms), `--strict-pairs`, `--search-radius`, `--interval`, `--note`.

Use `--frames-dir DIRECTORY` to save the original lossless before/after PNG pairs
for diagnosis. Saving happens after settle timing; paths are included in each
repeat's `frames` field (or `frameSaveError` on failure). These captures may include
application content, so review them before sharing.

Row matching excludes a narrow horizontal perimeter of 2 logical pixels on each
side (rounded up to physical pixels, recorded as `hashHorizontalInsetPx`). UIA
bounds and fractional DPI rounding can include a fixed window-frame gradient;
hashing it as scrolling content otherwise invalidates full-row equality. Full
captures, reported bounds and settle detection remain unchanged.

### Band matching

Displacement is measured in eight equal-width vertical bands, using the exact-row
estimator with unchanged thresholds in each band. Each repeat reports:

- `dominantShift`: the displacement that at least five of all eight bands
  independently accept. Blank or failing bands do not reduce that denominator,
  and stationary bands cannot turn moving frames into a zero-shift success. Its
  row counts come from one supporting band, not the whole image. This does not
  identify a stitchable content rectangle or remove a sticky header/sidebar.
- `shift`: the conservative whole-viewport alignment result derived from
  `dominantShift`. It is `non_uniform_motion` when another textured band
  measurably moved differently (for example a sticky sidebar) and `not_found`
  when a textured band could not be resolved. Conflict detection searches
  without the prior, so a narrow prior cannot hide different sidebar motion.
  Unchanged, low-detail blank bands (margins) count neither as a conflict nor
  as a displacement. `shiftPx` on a non-found result is diagnostic, never an
  accepted alignment.
- Without a five-band majority, both are `ambiguous` when textured bands
  measured different displacements, `insufficient_detail` when no band could
  measure anything and none mismatched, and `not_found` otherwise.
- `shift.rejectedBy` and `shift.measuredStatus`: present when the frames were
  measured but the repeat did not settle or synchronize (`settle_<outcome>` or
  `position_sync_<outcome>`). `shift.status` is then `not_found`, and
  `measuredStatus` keeps what the frames themselves showed.
- `bandMatching`: `bands` (the eight prior-constrained estimates),
  `observedBands` (the eight unconstrained estimates used for conflict
  detection), `supportingBands`, zero-based `conflictingBands` and
  `unresolvedBands`, and `nonUniformMotion` (textured bands measured more than
  one displacement, with or without a majority).
- `shiftMethod` is `consistent_vertical_bands`. `fullRowShift` is the full-width
  estimate for direct comparison, and `shiftWithoutPrior` is the band-majority
  result searched without the platform prior.

`scroll.stats.shiftsFound` and the displacement statistics count only repeats
whose `shift.status` is `found`, never `dominantShift`. This is a displacement
check, not a promise that accessibility bounds exclude all header/sidebar content.

### Position synchronization

After visual settling, the probe computes an unconstrained estimate for the
scrolling content. It uses the whole-viewport band majority when available.
Otherwise, a displacement needs a majority among bands with independent
nonzero motion evidence. This allows a narrow text column to supply a candidate
while preserving the conservative whole-viewport statistics. Exact assembly
still has to verify the candidate across every captured pair.

The position check compares that independent candidate with the platform offset
and its direction. A stale offset of zero cannot confirm nonzero visual motion,
and nonzero offset motion cannot confirm a still frame. The platform offset is
approximate, especially for Windows providers that report percentages and view
sizes for a differently sized content area. The probe logs the signed
`apiShiftErrorPx` when both measurements are available.

The probe polls every 50 ms for up to `--timeout` additional milliseconds,
servicing the application event queue. A late repaint starts a fresh strict
settle within the same budget and without another scroll. Confirmation requires
the same independently supported displacement relative to the original frame.
`positionSync.outcome` records:

- `within_search_window`: the visually settled displacement is consistent
  with the API's reported direction and `--search-radius`.
- `timed_out`, `frame_changed`, `position_missing`: the wait expired, a late
  repaint did not converge to the same displacement or geometry, or the offset
  disappeared. The measured repeat is rejected.
- `not_available`: the initial settle failed, an offset was unavailable, or no
  independent content displacement was found. The export remains unavailable.
  `positionSync.unavailableReason` carries the corresponding cause.

`afterAtVisualSettle` is the initial position query and `after` is the final
one. `positionSync` records retry samples, frame restarts, the wait duration,
the search tolerance, and confirmation time from dispatch.

### Content export

`--content-output` is an opt-in lossless content export:

```text
SnapTrayScrollProbe measure --scroll wheel-delta --amount 120 --repeats 10 --content-output content.png --frames-dir frames --output results.jsonl
```

The scroll viewport and position come from accessibility. The product core
`assembleScrollContent` finds one common physical-pixel rectangle whose overlaps
are **exactly equal across every pair and between consecutive pairs**, using
the independent content displacements confirmed by position. A changing
scrollbar at a seam may be left outside this rectangle. It rejects crops smaller than a majority of either dimension,
blank/repeated evidence, changing capture geometry, missing/unsynchronized priors,
failed injection/settle, reverse/zero motion, a displacement of half the viewport
or more, and discontinuous frame sequences. No scale, interpolation, seam
blending, guessed displacement, or per-frame crop is used. Retained frames
(before and after of every repeat) and the output image are each limited to
64 × 1024 × 1024 pixels; lower `--repeats` on large viewports.

The first frame prefix retains full width, preserving titles spanning above a
sidebar. Only newly revealed content strips are appended afterward; excluded
columns are transparent, so the sidebar appears once. The assembler rejects
a crop when repeatedly measured motion in discarded columns follows the same
displacement as the retained body. Repeated rows can veto a crop even when
only the last step breaks their periodicity. They cannot establish a shift.
If the largest rectangle would lose moving columns, a wider exact overlap
is sought at the same bottom edge first. If none exists, the assembler
can keep the top edge and raise the seam. Both searches must retain all
original columns and pass the first-pair and discarded-column checks at
both heights. A raised seam preserves the full initial prefix and takes
the remaining tail once from the last frame. All observations overlapping
either endpoint body must match that endpoint exactly. The final live
image check includes the tail. A disagreement rejects the export. `contentExport.viewportPx`
is the common content rectangle in physical pixels relative to the captured
viewport; its x/width are the columns appended after the first frame.
`contentExport.stats` uses the independently measured displacements of the exported pairs, so
it can report success while the whole-viewport statistics report a sidebar
conflict.

A repeat that scrolls nothing ends the exported segment only after successful
settling, unchanged viewport geometry and successful position synchronization.
Its settled frame must be pixel-identical to the start frame; a timed-out repeat
never counts as an endpoint. This is needed because accessibility does not always report
`atBottom`; `contentExport.endedAtNoMotionRepeat` records its index. If a later
repeat moves again, the stall was a lost input and the export is rejected with
`motion_after_no_motion_repeat`.

Check `contentExport.status == "exported"`. A rejected run has a `reason`,
writes no image, prints the reason to stderr and exits with code 3 after writing
its record. The PNG is written atomically, so a rejected or failed run leaves
any file already at that path untouched; `staleFileAtPath` reports whether one
exists. `--frames-dir` and `--output` writes are not atomic. This is an explicit
probe export, not an enabled product UI/capability. The region is geometric, not
semantic: inspect the PNG before claiming all desired document content is
included. It exports the captured segment only, not necessarily the entire
document.

The common rectangle validates each pair over its own overlap length. A short
last scroll therefore preserves the same content height as earlier larger
scrolls, including when a sticky footer bounds the rectangle. Every output row
still comes directly from a captured image.

A non-positive `--amount` with content export is rejected before capture (exit
2); `pattern-set-percent` uses `--percent` instead and its actual displacement is
validated afterward. The destination must have an existing writable parent and
must not be a directory. A temporary sibling checks writability without
modifying an existing image. Invalid destinations also exit 2 before scrolling.

Content export rejection diagnostics:

| `reason` | Meaning |
| --- | --- |
| `capture_failed`, `capture_failed_while_settling`, `injection_failed` | Capture or input failed. |
| `settle_<outcome>` | The detector did not settle, including `settle_timed_out`. |
| `geometry_changed` | The viewport bounds or image dimensions changed. |
| `position_sync_<outcome>` | Synchronization failed or was unavailable. |
| `dominant_shift_<status>` | No usable dominant displacement was found. |
| `non_positive_shift`, `shift_too_large` | Reverse/zero motion, or motion of at least half the viewport height. |
| `no_scroll_motion`, `motion_after_no_motion_repeat` | No initial motion, or motion resumed after an endpoint. |
| `capture_budget_exceeded`, `pixel_budget_exceeded` | Retained frames or assembly exceed the pixel limit. |
| `invalid_input`, `invalid_geometry`, `invalid_content_repeat` | Missing input, incompatible frame geometry, or an incomplete repeat. |
| `no_common_content_region`, `insufficient_content_evidence`, `discontinuous_capture` | No majority rectangle, weak row evidence, or a gap between pairs. |
| `moving_content_outside_crop` | Discarded columns have repeated evidence of moving with the kept content. |
| `allocation_failed` | Image conversion, copying, output or scratch allocation failed. |
| `save_failed` | PNG writing failed; `stage` is `open`, `encode` or `commit`, and `detail` contains the underlying error. |
| `no_scroll_area`, `interrupted` | No target was found, or the run was interrupted. |

Repeat-level failures carry the zero-based `repeatIndex` of the first failing
repeat. Assembly-wide and saving failures do not attribute a failure to an
arbitrary repeat. Rejection still reports `path` and `staleFileAtPath`.

### Experimental macOS automatic capture

```bash
build/bin/SnapTrayScrollProbe measure --auto-capture --content-output full.png \
    --output auto.jsonl --delay 3
```

Start at the top and place the pointer over the intended native scroll area.
The probe never rewinds or switches targets. Keep the window unobscured and
do not scroll manually. This mode requires both AXContents offset and native
scrollbar fraction. A fraction-only web area is rejected before input.
Do not combine it with explicit method, amount, percent, accessibility boost,
or process posting. Optional `--repeats` is a safety limit (1–128, default 128).
The default step is 38 pt for AXOutline and 64 pt otherwise, capped at one
third of viewport height. Each repeat records the selected amount.

Use `--adaptive-step` with `--auto-capture` to try 128 pt document steps
when both remaining distance and viewport size allow. A final remainder
below 32 pt can be folded into the preceding document step, still capped
at one third of viewport height. Lists retain the 38 pt cadence. The
remaining distance guides input only. Endpoint and exact image checks
are unchanged. A larger step can make sparse overlap harder to verify.
The probe now crops the native display image before conversion on macOS.
Only a viewport wholly contained on one screen is eligible. A change of
color profile across a pair or at a seam rejects the capture.

The session requires exact endpoint fractions, stable bounds and height,
continuous position between inputs, and visual agreement with both step
and cumulative offsets to half a device pixel. It rechecks bottom geometry,
position and the last visible body against the assembled image before saving.
Running out of steps, a stall or missing evidence cannot produce a partial
PNG. Ctrl+C stops the probe. A cancellation observed before atomic commit
leaves the prior destination untouched. `contentExport.complete` denotes
these checks on the observed content, not certification of the source
application's boundaries or support for arbitrary pages.

The incremental assembler accumulates pixel constraints while capturing.
It retains compressed ARGB after-frames and exact patches for each before-frame.
The first before-frame is stored in full. Later patches cover every pixel
that changed since the previous after-frame. Identical frames need no patch.
The compressed data, last frame and constraint map together
(`retainedBytes`) are capped at 256 MiB.
Scratch images, the separately capped 64 Mi-pixel output, Qt and capture
buffers also contribute to RSS. No disk spool is used. Explicit
`--frames-dir` still saves raw captures. Fixed-repeat segment export keeps
its original uncompressed frame cap.

For latency measurements, build the probe with CMake Release and omit
`--frames-dir`. Use `--interval 0` to remove the extra wait between repeats.
This leaves the strict settle and position checks in place. The normal
interval remains 300 ms.

### Safari origin experiment (macOS only)

```bash
build/bin/SnapTrayScrollProbe measure --auto-capture --safari-experiment \
  --content-output safari.png --output safari.jsonl
```

This option is limited to Safari with one AX scroll level. The document
must be taller than the viewport and share its x and width. The probe
uses the observed vertical displacement of the AXWebArea origin as an
experimental absolute position. It never derives a pixel shift from the
scrollbar fraction. The fraction must agree at both ends of each pair,
and independently measured visual displacement must agree to half a
physical pixel. Normal automatic capture and platform position reporting
stay unchanged.

With `--adaptive-step` and macOS overlay scrollbars, the Safari experiment
can cap wheel travel using the initial track and viewport sizes. This keeps
a moving thumb from resembling shifted page pixels. The estimate never
removes pixels, authorizes export or changes the repeat ceiling. If the cap
would require too many inputs, normal adaptive planning stays in effect.
The phase reports `overlayStepLimitPt` when a cap is available. The actual
step can be smaller.

The probe also tracks individual columns whose changing pixels follow
the verified motion. If a crop drops such a column, it rejects the image
with `web_content_outside_crop`, even when a window border interferes
with strip matching. This extra veto cannot establish motion on its own.
When no majority-height exact overlap can include the full span of moving
columns, the probe stops before another input. A possible overlap still
requires all final checks. Public-page validation remains limited. Preserve failure records and
independently check the first and last lines before trusting new pages.

### One restart after a Safari height change

```bash
build/bin/SnapTrayScrollProbe measure --auto-capture --safari-experiment \
    --restart-at-top --adaptive-step --content-output retry.png --output retry.jsonl
```

This optional mode requires a readable Safari AXWebArea and document URL.
The probe compares them in memory and logs only a verification flag. If a
settled downward input changes the document height while both origin and
scrollbar advance, the failed stream is released. When prompted on stderr,
return the same document to the top within ten seconds. The probe sends
no reverse input. It checks the foreground hit, original element, URL,
bounds, new height, exact top, and a pixel-identical run lasting at least
300 ms. The first capture of the retry must match the verified top.

There is at most one new attempt. It shares the original input ceiling and
uses none of the previous pixels. `scroll.discardedAttempt` retains the
failed record, including any raw frame paths. `scroll.restartStatus` and
`restartWaitMs` describe the restart. Statistics for the successful attempt
exclude the discarded one. A page that changes height again or returns to
its original height remains unsupported. Without this flag, behavior on a
height change is unchanged.

### Chromium text anchor diagnostics

For Google Chrome and VS Code on macOS, an initial AXStaticText hit can
supply `textAnchorEvidence`. The probe retains the element and records
geometry only. Both boxes must remain interior, equal in size, and at the
same horizontal position. If the position initially disagrees with a settled
visual shift and no offset is available, up to six additional samples are
logged at 50 ms intervals within the measurement timeout. These observations
never provide a shift prior, absolute position, endpoint or export approval.

### Structural anchors for Finder and Chrome (macOS experiment)

```bash
# Finder list at the top, with native position and row corroboration
build/bin/SnapTrayScrollProbe measure --auto-capture --ax-anchors --adaptive-step \
    --interval 0 --content-output finder.png --output finder.jsonl
# Chrome segment only, on a page exposing an accessible paragraph tree
build/bin/SnapTrayScrollProbe measure --ax-anchors --scroll wheel-pixels-continuous \
    --amount 128 --repeats 5 --interval 0 --content-output segment.png --output segment.jsonl
```

`--ax-anchors` is separate from `--safari-experiment`. The probe retains three
AX objects and checks identity, item count, geometry and individual and
cumulative displacements against independently measured image motion.
The comparison limit is half a physical pixel. No text is read. The CLI
refuses a missing structure before input and stops on contradictory evidence.
All normal settle, exact overlap, continuity, crop and budget checks apply.

For Finder the anchors are the first, middle and last AXRows of an AXOutline.
Native offsets, scrollbar endpoints and visible terminal rows are required
for automatic export. With adaptive steps, a uniform sampled layout can
use a 64 pt input when that fits the viewport and is not an exact multiple
of the measured row pitch. The normal list step stays at 38 pt.

For Chrome the probe requires a single scroll level and three separated
trailing text elements. It inspects up to 64 direct children from the end,
accepting static text or a group containing one static text child. It queries
`AXBoundsForRange` for their first characters. The probe-local offset is
relative to the last character anchor, **not the document origin**. It can
be negative. The source is `experimental.AXBoundsForRange`. No fraction
or endpoint is invented. Chrome auto-capture remains unavailable.
Segment exports report `scope=segment` and `complete=false`, even when
the selected input count happens to reach the end. The final visible
body and anchor positions are rechecked before the atomic write.

The Chrome experiment was verified on an isolated renderer-accessible
test profile, not an ordinary browser session. See the
[Chrome measurements](../../docs/developer/validation/scroll-capture.md#character-anchors-and-accessibility).

### Chrome visible-block experiment (macOS, segments only)

```bash
build/bin/SnapTrayScrollProbe measure --chrome-visible --delay 3 \
    --scroll wheel-pixels-continuous --amount 128 --repeats 5 \
    --content-output visible.png --output visible.jsonl
```

Use this alternative when Chrome exposes paragraph boxes but returns empty
character ranges. Do not combine it with `--ax-anchors`, `--auto-capture`
or the Safari experiment. It does not change browser settings. Only a
single level is eligible. If a new tab exposes an empty tree, the probe
retries lookup within the requested attempt budget and returns
`chrome_tree_unavailable` before sending input if the tree stays empty.
A later explicit measurement may work once Chrome exposes the tree.

The native reader retains the ordered identities of up to 256 direct
AXWebArea children. Every sample must have the same sequence. The probe
tracks fully visible, non-overlapping groups or static text. At least three
shared blocks spanning half the viewport must retain their widths, heights
and horizontal positions and agree exactly on vertical travel. The next
measurement uses the last confirmed frame as its reference. Image motion
is checked both per pair and cumulatively to half a physical pixel.
A change of target, missing overlap, disagreement or unsafe crop prevents
output. No paragraph text is recorded by the AX reader.

The resulting coordinate is local to this segment. The browser supplies
neither a verified page height nor endpoints. The output always reports
`scope=segment` and `complete=false`. In particular, a page title used as
an external test reference is never an input to the probe. The initial
macOS tests used a local 85-paragraph fixture in isolated Chrome profiles
without forced renderer accessibility. Fresh launches still failed initial
tree lookup. Successful retries followed an external focus and hit check.
There is no general website compatibility claim.

### Controlled Chrome document geometry (macOS, research only)

With Node and Playwright available to the script, use a **trusted local HTML
fixture** and a fresh output stem. The controller launches the installed
Chrome in a disposable profile and closes it afterwards. Keep the fixture
foreground and put the pointer over its text during the five-second delay.
Use a test desktop with screen capture and Accessibility permission.
The controller writes raw frames and a PNG in the working directory.

```bash
node tools/scroll-probe/chrome-fixture.cjs build/scroll-release/SnapTrayScrollProbe \
    /path/to/verified.html full > full.json
```

The controller invokes `measure --delay 5 --attempts 6 --chrome-geometry
--auto-capture --adaptive-step --interval 0 --frames-dir full --content-output full.png`.
The probe sends a fresh request ID on stderr and expects a matching,
newline-delimited JSON reply on stdin within 500 ms. The controller is
trusted test instrumentation. The ID correlates replies and provides no
authentication. Never pipe arbitrary web content into this mode.

The root scroller supplies an absolute coordinate. Its fraction is derived
from that same measurement. Independent evidence comes from native AX block
identities, first and last visible blocks, and lossless before/after images.
The controller checks focus, visibility, horizontal overflow and viewport
scale, and invalidates navigation. Missing or contradictory evidence blocks
publication. The probe requires the same document, PID, window, viewport,
height and scale through the final read. A successful `complete` describes
verified travel and content within the retained crop. Inspect the margins
separately under the [acceptance rules](../../docs/developer/validation/scroll-capture.md#acceptance-rules).
This test supplies no endpoint data for an ordinary existing Chrome tab.

### Optional Chrome Native Messaging experiment (macOS)

Use a **disposable developer profile**. This prototype works with a
user-initiated action in an existing HTTP(S) tab. The verified setup uses
Chrome for Testing 159 with the extension loaded from
[`chrome/`](chrome/manifest.json). Stable Chrome 158 was tested with the
fixture controller only. No installation or permission changes occur when
building SnapTray.

1. Build `build/scroll-release/SnapTrayScrollProbe` and load the unpacked
   extension in the test profile. Copy its ID from the extensions page.
2. Generate a host manifest with `tools/scroll-probe/chrome-host.py --manifest EXTENSION_ID`.
   It binds one extension origin to the absolute path of the executable
   Python 3 script. For the tested Chrome for Testing setup place the JSON
   at `<temporary-user-data-dir>/NativeMessagingHosts/org.snaptray.scroll_probe.json`.
   Keep registration confined to that disposable profile.
3. Run `tools/scroll-probe/chrome-host.py --listen` in the checkout from a
   terminal with screen recording and Accessibility permissions. It arms
   one local capture for 60 seconds. A private Unix socket under
   `build/scroll-bridge/` connects the two processes. Use a trusted local
   account and checkout. Socket permissions do not authenticate other
   processes running as the same user.
4. At the top of a test article, click the extension action and move the
   pointer into the page within five seconds. Click again to cancel.
   `RUN` indicates a pending measurement, `TOP` a failed scroll preflight,
   `STOP` a cancelled or invalidated session, `ERR` a rejected measurement
   or disconnected host, and `OK` a saved local PNG. Check the printed
   private output directory for `result.json` and, on success, `page.png`.
   A cancelled run may leave an empty report. No raw pairs are requested.

The extension requests activeTab, scripting and nativeMessaging only.
It uses the isolated world of the granted main document. Navigation,
replacement, switching tabs or loss of focus invalidates the sample.
No tab text, URL or screenshot is sent over the bridge. The local probe
captures actual screen pixels, including any visible private content.
The host derives the browser PID from its parent, never a page field.
Chrome only relays messages. The developer-started process owns input,
screen capture, permission checks and file output. Neither component
accepts a destination path or command from the page.

Run `node --test tests/ScrollCapture/chrome-worker.test.cjs` for worker
lifecycle checks. Use the [evidence record](../../docs/developer/validation/scroll-capture.md#chrome-native-messaging)
for observed outcomes and current limitations.

### Separate CDP root document experiment

Use [chrome-cdp](chrome-cdp/manifest.json) in a **new disposable Chrome Stable
or Chrome for Testing profile**. Unlike [the geometry observer](chrome/manifest.json)
this extension has the powerful debugger permission and sends PNG bytes
to the local listener. It is a developer experiment for non-sensitive
HTTP(S) test pages. It does not ship with SnapTray. No debugging port,
C++ probe, physical scrolling or AX permissions are needed for this path.

1. Load only the unpacked `tools/scroll-probe/chrome-cdp` directory. Use
   its own extension ID with `tools/scroll-probe/chrome-host.py --manifest EXTENSION_ID`.
   Place that JSON at `<temporary-user-data-dir>/NativeMessagingHosts/org.snaptray.scroll_probe.json`
   as in the observer experiment. Do not replace a personal registration.
2. Run `tools/scroll-probe/chrome-host.py --listen-cdp` and click the action
   on an already loaded tab within 60 seconds. A second click cancels
   pending work. The listener serves one request. Only one listener can
   be armed in a checkout. Keep the test account and checkout trusted.
3. Check `result.json` in the printed private `build/cdp-*` directory.
   `PNG` means a local `candidate.png` was written. `complete` stays false.
   `ERR` or `STOP` indicates rejection or interruption. A disconnect after
   the final commit acknowledgement cannot undo a completed local write.

On Stable 158 use the Extensions page in the disposable profile to
enable developer mode and load the unpacked directory. The command-line
extension flags used for Chrome for Testing did not load it on Stable.
Reload the worker on the Extensions page after updating the checkout.

For a trusted test page, `--listen-cdp --preload-images` explicitly allows
the initial sample to request up to 32 pending native lazy images. This
makes network requests and can trigger page scripts. It temporarily sets
`loading=eager`, waits up to five seconds for decode and restores each
unchanged attribute in a finally block. The requests cannot be undone.
A layout change, failed decode, unresolved image or lost focus prevents
publication. Leave this option off for passive measurements. The probe
does not auto-scroll, unhide elements or load virtualized lists.

Reports include the preloaded count and counts of rendered fixed, sticky
and vertically scrollable descendants. These are review hints. No layer
is removed and no pixels are masked. The scan covers at most 30,000
light-DOM descendants and does not certify iframe or shadow content.

The debugger attaches only after the native handshake. Its notification
may resize the viewport. The probe checks main-document identity, focus,
root geometry, position, pending images and fonts before capture, then
compares DOM and CDP bounds and requires identical successive PNGs.
Only 1× or 2× root documents without horizontal overflow are eligible.
Each clip uses `Page.captureScreenshot` with `captureBeyondViewport`.
Above 16,384 physical rows, the worker captures overlapping 3,072-row
clips, advancing by at most 1,472 rows. Each overlap needs exact pixels
and at least eight distinct row hashes. The tiled path is bounded to
48 Mi pixels and 32,767 rows. The general budget is 64 Mi pixels and
64 MiB of base64. No fallback silently promotes an inner pane to a page.

The host pulls ordered 256 KiB base64 chunks, checks PNG dimensions,
chunk CRCs and decompressed length, then rechecks live geometry before
renaming the temporary file. The geometry-only protocol retains its
2 KiB limit. No browser message supplies a file path or executable.
A stable PNG can still have incorrect sticky layers, missing lazy content
or rendering defects. See [measured outcomes](../../docs/developer/validation/scroll-capture.md#chrome-cdp-root-document).

```bash
node --test tests/ScrollCapture/chrome*.test.cjs
python3 -B tests/ScrollCapture/test_chrome_host.py
```

### Visible viewport experiment without debugger permission

For a **non-sensitive test page in a disposable profile**, follow the
[Stable setup](#separate-cdp-root-document-experiment) with the unpacked
[chrome-viewport](chrome-viewport/manifest.json) folder and its own
extension ID. It requests activeTab, scripting and nativeMessaging. Do
not reuse the CDP registration. This mode sends screen content to the
local listener. It visibly scrolls down and leaves the tab where it stops.
Do not use it for a page with side effects on scroll.

1. Open a finite root document at the top. Keep the browser focused.
2. Run `tools/scroll-probe/chrome-host.py --listen-viewport` and click the
   action. The matching listener must be armed before any scroll.
3. Click again to stop. A tab change, navigation, lost focus or unexpected
   position interrupts capture. The 100-second session budget covers up
   to 32 downward steps. The native side checks the corresponding count.
4. Inspect `result.json` in the printed private `build/viewport-*` folder.
   Only a successful transfer publishes a `candidate.png`. The badge
   `PNG` and `status=candidate` do not imply acceptance.

The worker waits 1.25 seconds for overlay scrollbars to fade, then requires
two identical visible-tab PNGs at least 550 ms apart. A wait is never a
settle measurement. Each shift must be independently unambiguous, smaller
than half a viewport, and exact across the full overlapping width with at
least eight distinct rows. Chrome clamps the terminal jump and the probe
checks its actual offset against the plan. It checks the last live PNG
again before publication. An unresolved fractional endpoint, fixed layer
conflict or weak overlap fails closed. Existing CDP and AX strategies
are separate. No failed attempt automatically invokes another strategy.

#### Independent review evidence

The offline [checker](check-viewport.py) needs Pillow. It compares the
candidate to first and last viewport screenshots and a separate set of
lossless overlapping screenshots covering every row. It never edits the
images or changes the report. Given `name.png`, place `name.json`,
`name-first.png` and `name-last.png` beside it. The second argument
is a separate reference run. For example, `ref.json` contains an ordered
`frames` array. Each entry records a constant nonempty document `id`,
`width`, `view`, `h` (document height), `y` in CSS pixels, `dpr`, and
`missing` (unloaded image count). Name its images `ref-0.png`,
`ref-1.png` and so on. Compare only controlled matching layouts.
Capture the last reference at the browser's true clamped bottom.

```bash
python3 tools/scroll-probe/check-viewport.py name.png ref.json
```

A zero exit code supplies a fixture hash for [design review](../../docs/developer/validation/scroll-capture.md#visible-viewport-review).
It says nothing about other URLs or release eligibility.

### Capture lifecycle

`ScrollCaptureSession` is the reusable coordinator in `snaptray_core`.
The owner serializes lifecycle calls and issues one step ticket at a time.
A worker can retain an attempt handle to request cancellation. Old step
results cannot attach to a reopened session. A restart requires a fresh
generation, the verified top image and the remaining input budget.
Cancellation can win until the atomic commit transition. Once the writer
claims commit, its outcome determines the result. A late stop cannot
withdraw a committed file or suppress the success record.

Finder list detection checks a full-width fixed column header against the
scrollbar track and excludes it from the selected viewport. A hit inside
the header or conflicting header geometry is rejected. See the
[controlled acceptance matrix](../../docs/developer/validation/scroll-capture.md#controlled-matrix).

### Schema history

| Schema | Change |
| --- | --- |
| 2 | Band-majority displacement, `bandMatching`, `fullRowShift`, `afterAtVisualSettle`, `positionSync`. |
| 3 | `dominantShift` separated from the conservative `shift`; `conflictingBands` and `unresolvedBands`. |
| 4 | `bandMatching.observedBands`; conflicting displacements report `non_uniform_motion`. |
| 5 | `--content-output` and `scroll.contentExport`. |
| 6 | `shift.rejectedBy` and `shift.measuredStatus`; blank bands no longer count as a displacement without a majority; `insufficient_detail` for band results; a rejected export exits with code 3 and reports `path`, `staleFileAtPath`; `endedAtNoMotionRepeat`. |
| 7 | Specific rejection reasons and `repeatIndex`; save `stage`/`detail`; validated no-motion endpoints; full overlap validation for variable shifts. |
| 8 | `positionSync.unavailableReason` records the actual gate's cause; export preserves missing-offset or unconstrained `visual_shift_<status>` reasons instead of inferring them from the constrained dominant estimate. Acceptance gates unchanged. |
| 9 | Adds `contentShift`, `apiShiftErrorPx`, cursor parking information and bounded late-frame settling. Whole-viewport and content displacement retain separate acceptance criteria. |
| 10 | AXWebArea frame diagnostics and early stop on conflicting target evidence. |
| 11 | Optional macOS automatic session with per-step amounts, verified completion and retained payload size. |
| 12 | Adds diagnostic web frame and scrollbar consistency checks via `webPositionEvidence`. |
| 13 | Adds `bundleIdentifier` on macOS and the opt-in `scroll.safariExperiment` with source `experimental.AXWebArea.origin`. |
| 14 | `scroll.adaptiveStep` records the automatic step policy. The stream preserves a single verified color profile. |
| 15 | Adds the optional Safari overlay step cap and early rejection of impossible column coverage. |
| 16 | Adds opt-in Safari restart records and geometry-only text anchor observations. |
| 17 | Finder list diagnostics retain `outerScrollFrame` and `fixedHeaderFrame` when a header is available. |
| 18 | Opt-in `structuralAnchors`, `anchorFramesBefore` and `anchorFramesAfter`, with partial output explicitly marked for fixed-repeat anchored segments. |
| 19 | Adds `--chrome-visible`, indexed AX block geometry and the `experimental_visible_blocks` segment prior. |
| 20 | Adds controlled `--chrome-geometry`, `scroll.chromeGeometry=test_controller` and `experimental.chromeRootScroller`. |
| 21 | Adds `--chrome-native` source labeling, Chrome block failure diagnostics, an overlay input cap and optional `endpointMarginPx` in final viewport coordinates. |

## Record fields

- `environment`: settings that change scrolling — macOS `appleShowScrollBars`, `preferredScrollerStyle`,
  `naturalScrolling`; Windows `wheelScrollLines`, `mouseWheelRouting`, integrity level.
- `screen.devicePixelRatio`: scaling of the screen under the cursor (record 100% and 150% on Windows,
  Retina and non-Retina on macOS).
- `locate`: `status`, `attempts` (how many queries it took), and `area` with `bounds`, `role`,
  `level`/`availableLevels`, `appName`/`appVersion`, `position` (`fraction`, `viewportRatio`,
  `contentHeight`, `offset`, `atTop`, `atBottom`, and the `sources` they came from) and raw
  `diagnostics` (AX role path, scroll bar value, AXContents frame; UIA class name, framework ID,
  scroll percent and view size).
- `accessibilityBoost.attempts[]`: per `--ax-boost` mode, what was set (`AXManualAccessibility` /
  `AXEnhancedUserInterface` with their AXError, or `already_on`, and `enhancedUserInterfaceWasOn`) and
  the `locate` result after it. With `--scroll`, `scrollAccessibilityBoost` is the mode kept on while
  scrolling (`both` for `all`).
- `scroll.repeats[]`: for each scroll, `inject` (`ok`, `detail`, and `preparationMs`, the time spent
  finding a target point before dispatch; settle times count from dispatch), the position before and after, `apiShiftPx` (the shift the
  platform reports, in device pixels), `settle` (`strictSettleMs`, `relaxedSettleMs`,
  `motionObserved`, frame count and capture time), `positionSync`, and the shift results described
  under [Band matching](#band-matching): `shift` (the conservative alignment result, searched around
  `apiShiftPx`), `dominantShift`, `shiftWithoutPrior`, `fullRowShift` and `bandMatching`.
  `hashHorizontalInsetPx` is the perimeter excluded from row matching, and `frames` holds the saved
  PNG paths when `--frames-dir` is set.
  Each shift result also has the searched range (`searchLowPx`..`searchHighPx`) and the runner-up shift
  with its votes. `expectedShiftSource` is `platform_offset`, `experimental_web_origin`, `experimental_character_origin`, `experimental_visible_blocks` or `none` (with `expectedShiftMissing`);
  the prior never comes from earlier repeats. A timed-out settle has a `timeoutReason`:
  `no_scroll_motion_minor_changes_only`, `minor_changes_persisted_after_motion` or
  `content_kept_changing`. An unchanged area alone does not mean the end was reached; read it together
  with `inject` and the `atBottom` positions.
- `scroll.stats`: mean and standard deviation of the measured shift, p50/p95 strict settle time.
  No confidence percentage is reported: the estimator has no calibrated one.
- `scroll.contentExport`: present with `--content-output`; see [Content export](#content-export).

Shift statuses: `found`, `ambiguous` (two shifts tie within a band, or textured bands disagree and
none has a five-band majority), `non_uniform_motion` (a majority displacement exists but another
textured band measurably moved differently, e.g. a sticky sidebar), `insufficient_detail` (blank or
repeating content), `not_found` (no exact row match, e.g. fractional scaling re-rasterised the text;
no band majority; or the repeat was rejected, see `shift.rejectedBy`), `invalid_input`.

For macOS web areas, compare each repeat's `webFrameBefore` and
`webFrameAfter` with the independently measured `contentShift`. A changed
role or bounds, a change in reported web height, or fraction progress that
contradicts visual motion sets `targetConflict`. The phase records the
zero-based repeat in `stoppedOnTargetConflict` and sends no further wheel
input. A delayed fraction may also trigger this conservative stop. Direction
agreement never authorizes export. `webPositionEvidence` compares the
observed web origin with the scrollbar fraction times the apparent scroll
range at both ends, and the origin delta with the independent visual shift.
Disagreement over half a physical pixel stops injection. `consistent` is
diagnostic only and cannot supply the absolute offset required by export.

By default on macOS, an `AXWebArea` frame is not treated as document geometry. Chrome can report the
viewport frame even for a long page. Without independent scroll-bar data, its position and
endpoint fields stay unknown; `diagnostics.contentsGeometryIgnored` records why. Absent a target conflict, the probe
still runs the requested repeats and measures image displacement without a platform prior.
This does not establish reliable system position or end detection for the application's
acceptance criteria.

Collect the lines from every application in the #265 matrix and judge each one against the
thresholds in the issue.
