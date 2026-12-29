# Scroll Capture Animated Spots Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A long screenshot finishes on a page whose only self-changing content is icon-sized, and says how many such spots it contains.

**Architecture:** A new shared module finds small rectangles in which two frames differ and can copy ("freeze") those rectangles from one frame into another. The controller uses it at rest (settling, before a step, no movement) and, only after a strict join has failed, to explain the failure, probe unknown rectangles at rest, freeze the known ones and run the unchanged strict join again. The assembler and the row-hash estimator are not modified.

**Tech Stack:** C++17, Qt 6.12 (QtCore, QtGui, QtConcurrent, QtTest), CMake/Ninja, Python 3 for the macOS matrix runner.

**Spec:** `docs/superpowers/specs/2026-12-29-scroll-capture-animated-spots-design.md`

## Global Constraints

- Limits, defaults copied from the spec: `maxSidePt = 48`, `maxSpots = 4`, `mergeGapPt = 8`, `paddingPx = 2`, `probeMs = 600`. They live in one struct.
- `src/scrollcapture/ScrollContentAssembler.cpp` and `src/scrollcapture/RowHashShiftEstimator.cpp` are not changed.
- Shared code in `src/scrollcapture/` has no platform calls.
- With the capability off, or on a page without spots, behaviour and output bytes are the same as today. The strict join always runs first on the frames as captured.
- Only the macOS browser backend turns the capability on. Windows is untouched.
- A rejected step leaves the verified joins untouched. Joins run on a worker thread on copies.
- New user-facing text is translated for zh_TW, zh_HK and zh_CN only, as the other scrolling capture texts are.
- Project rules: `./scripts/run-tests.sh <Module…>` with case-sensitive names, at most four build jobs, no full suite unless asked, follow `tests/AGENTS.md`.
- Commit messages end with the session's attribution lines.

## Review Focus

1. A small real change that happens once at rest (an icon that loads late) is accepted as a spot. Expected: accepted, counted in the notice. Pinned in Task 3.
2. A small difference that only appears at a join and never changes at rest. Expected: the step is rejected exactly as today, same message. Pinned in Task 5.
3. A spot that scrolls out of the frame. Expected: it is dropped and no longer counts toward `maxSpots`, so a fifth spot further down still works. Pinned in Task 4.
4. A change of 49 pt, or five spots at once. Expected: not a spot; the capture stops with today's message. Pinned in Tasks 1 and 3.
5. The page scrolls or changes during a probe. Expected: the probe ends without evidence and the step follows today's path. Pinned in Task 5.

---

## File Structure

| File | Responsibility |
|---|---|
| `include/scrollcapture/AnimatedSpots.h`, `src/scrollcapture/AnimatedSpots.cpp` (new) | Limits, at-rest difference, join examination, freezing. Pure functions on `QImage`. |
| `tests/ScrollCapture/tst_AnimatedSpots.cpp` (new) | Unit tests of the module. |
| `src/scrollcapture/debug/WindowScrollBackend.h` | Capability `animatedSpotLimits()`. |
| `src/scrollcapture/debug/WindowScrollCapture.{h,cpp}` | Spot lists, at-rest tolerance, join repair, probe, count, notice. |
| `src/scrollcapture/debug/WindowScrollBackend_mac.{h,mm}` | Turns the capability on for browsers. |
| `tests/App/tst_MainApplicationTrayMenu.cpp` | Controller tests through `FrameFedScrollBackend`; live harness log line. |
| `translations/snaptray_zh_{TW,HK,CN}.ts`, `tests/Settings/tst_QmlTranslations.cpp` | The notice sentence. |
| `docs/developer/validation/scroll-capture.md`, `docs/developer/scrolling-capture-handoff.md` | Results and current behaviour. |

---

### Task 1: At-rest difference

**Files:**
- Create: `include/scrollcapture/AnimatedSpots.h`, `src/scrollcapture/AnimatedSpots.cpp`
- Modify: `CMakeLists.txt` (add the source next to `src/scrollcapture/ScrollContentAssembler.cpp`), `tests/CMakeLists.txt` (register `ScrollCapture_AnimatedSpots` like `ScrollCapture_ScrollContentAssembler`), `scripts/affected-tests.cmake` only if it lists ScrollCapture sources by name
- Test: `tests/ScrollCapture/tst_AnimatedSpots.cpp`

**Interfaces:**
- Produces, in namespace `snaptray::scrollcapture`:

```cpp
struct SpotLimits {
    int maxSidePt = 48;
    int maxSpots = 4;
    int mergeGapPt = 8;
    int paddingPx = 2;
    int probeMs = 600;
};

// Rectangles, in pixels, outside `known` where a and b differ, each grown by
// paddingPx and clipped to the frame. nullopt when the frames differ in size,
// a rectangle exceeds maxSidePt * scale on either side, or known.size() plus
// the new rectangles exceeds maxSpots. Identical frames give an empty list.
std::optional<QVector<QRect>> spotDifference(const QImage& a, const QImage& b,
                                             const QVector<QRect>& known,
                                             const SpotLimits& limits, qreal scale);
```

- Grouping rule: two differing pixels belong to one rectangle when their bounding boxes are closer than `mergeGapPt * scale` pixels on both axes. Pixels inside any `known` rectangle are skipped.
- Fast path: `a == b` returns `QVector<QRect>{}` before anything else.

- [ ] **Step 1: Write the failing tests** in `tst_AnimatedSpots.cpp`. A helper `page(w, h)` fills ARGB32 with `qRgb(y % 256, y / 256, x % 256)`; `dot(image, QRect)` fills a rectangle with `qRgb(200, 30, 30)`. Scale 2 throughout.

```cpp
void identicalFramesHaveNoSpots();      // spotDifference(p, p, {}, {}, 2) == QVector<QRect>{}
void oneDotIsOneSpot();                 // dot 20x20 at (100,60): one rect == QRect(98,58,24,24)
void sizeLimit_data();                  // rows: 92 px side -> spot (92+4 == 96 == 48 pt * 2); 93 px side -> nullopt
void sizeLimit();
void nearbyDifferencesMerge();          // dots 10 px apart -> 1 rect; 40 px apart -> 2 rects
void tooManySpots();                    // 5 separate dots -> nullopt; 4 -> 4 rects
void knownSpotsAreIgnoredAndCounted();  // dot inside known -> empty list; 4 known + 1 new -> nullopt
void spreadDifferenceIsNotASpot();      // one changed pixel in each of 200 rows of one column -> nullopt
void sizeMismatch();                    // different sizes -> nullopt
```

- [ ] **Step 2: Run** `./scripts/run-tests.sh ScrollCapture`. Expected: `ScrollCapture_AnimatedSpots` fails to build (header missing).
- [ ] **Step 3: Implement** `SpotLimits` and `spotDifference`. Convert both frames with `toComparableFormat` from `FrameRowHashes.h` before comparing pixels.
- [ ] **Step 4: Run** `./scripts/run-tests.sh ScrollCapture`. Expected: all ScrollCapture suites pass.
- [ ] **Step 5: Commit** `feat(scroll-capture): find small differences between frames at rest`.

### Task 2: Join examination and freezing

**Files:**
- Modify: `include/scrollcapture/AnimatedSpots.h`, `src/scrollcapture/AnimatedSpots.cpp`
- Test: `tests/ScrollCapture/tst_AnimatedSpots.cpp`

**Interfaces:**
- Consumes: `SpotLimits`, `spotDifference` rules for grouping and limits; `computeRowHashes`, `estimateVerticalShift` (default `ShiftEstimatorOptions`).
- Produces:

```cpp
struct JoinSpot {
    QRect rect;       // In the new frame's pixels.
    bool known;       // Covered by a carried spot (moved or in place) or by a spot of the new frame.
};
struct JoinExamination {
    int shift = 0;            // Proposed only. The strict join measures the real one.
    QVector<JoinSpot> spots;  // Empty when every pixel is explained.
};

// nullopt when no shift can be proposed (status != Found, shift <= 0 or
// shift >= height / 2) or the unexplained pixels do not fit the limits.
// A pixel is explained when frame(x, y) == previous(x, y + shift) or
// frame(x, y) == previous(x, y). Rows of the new frame below height - shift
// are new content and always explained.
std::optional<JoinExamination> examineJoin(const QImage& previous, const QImage& frame,
                                           const QVector<QRect>& previousSpots,
                                           const QVector<QRect>& frameSpots,
                                           const SpotLimits& limits, qreal scale);

// Copy of `frame` in which each rect holds previous's pixels: from the same
// place when `inPlace` is true for it, else from rect moved down by `shift`.
// A rect whose source leaves `previous` is clipped to the part that has one.
QImage freezeSpots(const QImage& previous, const QImage& frame,
                   const QVector<QRect>& rects, const QVector<bool>& inPlace, int shift);

// Spots of `previous` as they lie in the next frame: rects with any row in
// [bodyTop, bodyBottom) move up by shift, others stay. Rects that leave the
// frame are dropped; partly visible ones are clipped.
QVector<QRect> carrySpots(const QVector<QRect>& spots, int shift, int bodyTop, int bodyBottom,
                          const QSize& frame);
```

- [ ] **Step 1: Write the failing tests.** `doc(w, h)` is a tall page; `view(offset)` copies 400 × 480 from it.

```cpp
void cleanScrollNeedsNothing();        // examineJoin(view(0), view(100), {}, {}, ...)->spots.isEmpty(), shift == 100
void movingDotIsUnknownThenKnown();    // dot at doc y=300 drawn in two phases: 1 spot, known == false;
                                       // with previousSpots = {its rect in view(0)}: known == true
void dotInFixedHeader();               // rows 0..39 fixed in both frames, dot at (50,10) in two phases:
                                       // 1 spot; known when previousSpots holds the same rect
void dotOnlyInNewRows();               // dot at doc y = 480 + 50 (below the overlap): spots.isEmpty()
void tooLargeIsRejected();             // 100 x 100 px unexplained block at scale 1 -> nullopt
void noShiftIsRejected();              // two unrelated pages -> nullopt
void freezeCopiesTheEarlierState();    // freezeSpots(a, b, {r}, {false}, 100).copy(r) == a.copy(r.translated(0, 100));
                                       // pixels outside r equal b
void freezeInPlace();                  // inPlace {true}: frozen.copy(r) == a.copy(r)
void carryMovesBodySpotsAndKeepsBandSpots(); // body rect moves by -shift; rect at y < bodyTop stays;
                                       // rect moved above 0 entirely is dropped
```

- [ ] **Step 2: Run** `./scripts/run-tests.sh ScrollCapture`. Expected: the new slots fail to build.
- [ ] **Step 3: Implement** the three functions. `examineJoin` builds the unexplained-pixel set and groups it with the same code as `spotDifference`.
- [ ] **Step 4: Run** `./scripts/run-tests.sh ScrollCapture`. Expected: pass.
- [ ] **Step 5: Commit** `feat(scroll-capture): explain a failed join by small animated spots`.

### Task 3: Capability and at-rest tolerance in the controller

**Files:**
- Modify: `src/scrollcapture/debug/WindowScrollBackend.h`, `src/scrollcapture/debug/WindowScrollCapture.h`, `src/scrollcapture/debug/WindowScrollCapture.cpp`
- Test: `tests/App/tst_MainApplicationTrayMenu.cpp`

**Interfaces:**
- Consumes: `spotDifference`, `SpotLimits`.
- Produces:
  - `virtual std::optional<snaptray::scrollcapture::SpotLimits> WindowScrollBackend::animatedSpotLimits() const { return std::nullopt; }`
  - Controller members: `QVector<QRect> m_spots` (spots of `m_previous`), `QVector<QRect> m_candidateSpots` (spots of `m_candidate`), `int m_spotCount = 0`.
  - `bool WindowScrollCapture::sameAtRest(const QImage& frame, const QImage& reference, QVector<QRect>& spots)`: true when the frames are identical, or the capability is on and `spotDifference(frame, reference, spots, limits, m_scale)` succeeds. New rectangles are appended to `spots`; each one appended to `m_spots` raises `m_spotCount`.
  - `FrameFedScrollBackend` gains `std::optional<snaptray::scrollcapture::SpotLimits> spots;` returned by its override.
- Replace these comparisons in `observe` and `matchesLastFrame`, keeping every other line:
  - `frame != m_candidate` → `!sameAtRest(frame, m_candidate, m_candidateSpots)`; clear `m_candidateSpots` whenever `m_candidate` is replaced or cleared.
  - `frame == m_previous` (both uses) and `frame != m_previous` in `matchesLastFrame` → `sameAtRest(frame, m_previous, m_spots)`.
  - `frame == m_rejected` stays an exact comparison.
- When a candidate is accepted as the first frame (Arming), `m_spots = m_candidateSpots` and `m_spotCount = m_spots.size()`.
- `resetFrames()` clears the three members.

- [ ] **Step 1: Write the failing tests.** Build them like `scrollCaptureKeepsVerifiedSegment`: a `FrameFedScrollBackend`, frames pushed with `controller.dispatch(...)` / `observe(...)`. `pulse(frame, QRect, phase)` draws the dot in one of two colours.

```cpp
void scrollCaptureToleratesSpotBeforeStep();
// Dot 36x36 px at (300,40), scale 2, only in the first viewport. First frame accepted with phase 0.
// dispatch(first frame with phase 1): status stays "capturing", m_sent becomes true, m_spots.size() == 1.
// Capability off: the same call ends with message "The source window or its contents changed."

void scrollCaptureRejectsLargeChangeBeforeStep();
// 100x100 px block changes: fails with "The source window or its contents changed." with the capability on.

void scrollCaptureAcceptsLateIconAsSpot();
// A 24x24 icon appears once before the step and stays: accepted, m_spotCount == 1.

void scrollCaptureSettlesWithPulsingSpot();
// Arming: polls alternate phase 0/1 at one position for longer than kStableMs:
// the first frame is accepted and m_spots.size() == 1. Capability off: fails with
// "Content keeps changing. Cannot verify the overlap." after kTimeoutMs.
```

- [ ] **Step 2: Run** `./scripts/run-tests.sh App`. Expected: the four slots fail (members and capability missing).
- [ ] **Step 3: Implement** the capability, the members, `sameAtRest` and the replaced comparisons.
- [ ] **Step 4: Run** `./scripts/run-tests.sh App ScrollCapture`. Expected: pass, including every existing `scrollCapture*` slot.
- [ ] **Step 5: Commit** `feat(scroll-capture): tolerate small animated spots while the page is at rest`.

### Task 4: Join repair, carry-over and the notice

**Files:**
- Modify: `src/scrollcapture/debug/WindowScrollCapture.h`, `src/scrollcapture/debug/WindowScrollCapture.cpp`, `translations/snaptray_zh_TW.ts`, `translations/snaptray_zh_HK.ts`, `translations/snaptray_zh_CN.ts`
- Test: `tests/App/tst_MainApplicationTrayMenu.cpp`, `tests/Settings/tst_QmlTranslations.cpp`

**Interfaces:**
- Consumes: `examineJoin`, `freezeSpots`, `carrySpots`, `m_spots`, `m_candidateSpots`, `m_spotCount`.
- Produces, in the worker lambda of `acceptFrame` (it already captures by value; add `spots = m_spots`, `frameSpots = m_candidateSpots` as moved into the accepted frame, `limits = m_backend->animatedSpotLimits()`, `scale = m_scale`):
  - `Outcome` gains `QImage frozen` (null when nothing was frozen), `QVector<QRect> spots` (list for the accepted frame), `int added` (spots not carried from before) and `QVector<QRect> probe` (unknown rectangles; used by Task 5, left empty here: an examination with an unknown rectangle is treated as no repair).
  - Order inside the worker: (1) the existing `append` on the captured frame; (2) only if it failed and `limits` is set, `examineJoin` on `rectangularBody(previous, corners)` and `rectangularBody(frame, corners)` with spot rectangles translated into the body's coordinates; (3) if every spot is known, `freezeSpots` with `inPlace[i]` true when the rectangle lies wholly in the known `bands` rows, else false, then `append` again on a fresh copy of the verified stream; if that fails and bands are not yet known, once more with the opposite `inPlace`; (4) the existing rescues run with the frozen frame when one exists, else the captured frame.
  - In the finished handler, on acceptance: `m_previous = frozen.isNull() ? frame : frozen`, `m_spots = outcome.spots`, `m_spotCount += outcome.added`. `outcome.spots` is `carrySpots(spots, shift, bands.start(), height - bands.end(), size)` joined with the frozen rectangles and the new frame's own spots, without duplicates (rectangles that intersect are one spot).
  - `finalize`: when `m_spotCount > 0`, append to `m_notice`, separated by a space when it is not empty: `tr("Contains %n animated area(s) that were not verified.", nullptr, m_spotCount)`.
- Translations: zh_TW `包含 %n 處未驗證的動畫區。`, zh_HK the same, zh_CN `包含 %n 处未验证的动画区。`. Add the source to `testScrollingCaptureInChinese`.

- [ ] **Step 1: Write the failing tests.**

```cpp
void scrollCaptureJoinsThroughKnownSpot();
// Page 400 wide, 480 high frames, step 100. Dot at doc (300, 200), drawn with phase = step index % 2.
// Spot learned before the first step (as in Task 3). Run to the end of a 1500-row document.
// Result: image height 1500; the image equals the document with the dot in phase 0 everywhere;
// notice ends with "Contains 1 animated area(s) that were not verified."; coverage unchanged from
// the same run without a dot.

void scrollCaptureJoinsWithSpotInFixedHeader();
// backend.changing = true; rows 0..39 fixed with a dot at (50,10) alternating phase; the dot is
// learned before the first step. Result: capture reaches the end, header exported as first shown.

void scrollCaptureDropsSpotsThatLeave();
// Five dots at doc y = 100, 700, 1300, 1900, 2500, each learned at rest when it is in view
// (dispatch with the other phase before the step). The capture reaches the end and
// m_spotCount == 5, with m_spots.size() never above 4.

void scrollCaptureWithoutSpotsIsByteIdentical();
// The clean 1500-row document, once with backend.spots set and once without:
// the two result images are equal and the notices are equal.
```

- [ ] **Step 2: Run** `./scripts/run-tests.sh App`. Expected: the first three fail at the first join with "Checking this step again…" then a failure message; the fourth passes already.
- [ ] **Step 3: Implement** the worker changes, the handler changes and the notice.
- [ ] **Step 4: Add the translations** and extend `testScrollingCaptureInChinese`.
- [ ] **Step 5: Run** `./scripts/run-tests.sh App ScrollCapture Settings`. Expected: pass.
- [ ] **Step 6: Commit** `feat(scroll-capture): join frames through known animated spots`.

### Task 5: Probe for spots first seen at a join

**Files:**
- Modify: `src/scrollcapture/debug/WindowScrollCapture.h`, `src/scrollcapture/debug/WindowScrollCapture.cpp`
- Test: `tests/App/tst_MainApplicationTrayMenu.cpp`

**Interfaces:**
- Consumes: `Outcome::probe`, `spotDifference`, `SpotLimits::probeMs`.
- Produces:
  - `acceptFrame(QImage frame)` splits into `acceptFrame` (begins the step, as today) and `judge(QImage frame, Session::Step step, bool repair)` (starts the worker). With `repair == false` the worker skips step (2)–(3) of Task 4.
  - Worker: when the examination has an unknown rectangle and `repair` is true, return at once with `probe` set to the unknown rectangles in frame coordinates. The stream is untouched.
  - Controller member `struct Probe { QImage frame; QVector<QRect> rects; QVector<bool> seen; QElapsedTimer clock; std::optional<Session::Step> step; } m_probe;`. Active when `m_probe.step` is set. `m_busy` stays true while it is active.
  - `poll()`: when a probe is active, call `probe(grab())` and return, before the `m_busy` test.
  - `void probe(const QImage& now)`: the backend position must equal the position read when the probe began, and `now` may differ from `m_probe.frame` only inside `m_probe.rects` and `m_candidateSpots`; otherwise end the probe without evidence. Mark each rectangle in which `now` differs. When all are marked: add them to `m_candidateSpots`, clear the probe and call `judge(frame, step, true)`; that second judgement returns no probe (a step gets one probe: pass a flag so an unknown rectangle is then treated as no repair). After `probeMs` without full evidence, or on ending without evidence: clear the probe and call `judge(frame, step, false)`.
  - `cancel()`, `fail()` and `resetFrames()` clear the probe.

- [ ] **Step 1: Write the failing tests.**

```cpp
void scrollCaptureProbesSpotFirstSeenAtJoin();
// Dot at doc y = 700 (first visible in the second frame's new rows, so first compared at the
// second join) alternating phase per frame, never changed at rest before that join.
// After the second frame settles: m_probe.step is set and the stream count is unchanged.
// Feed observe-free polls via probe(frame with other phase): the join is accepted,
// m_spotCount == 1, and the capture reaches the end.

void scrollCaptureRejectsStaticDifferenceAfterProbe();
// One 20x20 block differs in the overlap and never changes. After probeMs of identical polls the
// step shows "Checking this step again…" and then fails with
// "Overlap mismatch. Check for fixed headers or moving content." exactly as with the capability off.
// m_spotCount == 0.

void scrollCaptureEndsProbeWhenPageMoves();
// During the probe a poll shows the page 10 rows further: the probe ends, and the step follows the
// capability-off path (same final message as that run).

void scrollCaptureProbesOncePerStep();
// Two unknown rectangles, only one ever changes: after probeMs the step is judged without repair.
```

Use a short `probeMs` (for example 50) through `backend.spots` so the tests do not wait 600 ms.

- [ ] **Step 2: Run** `./scripts/run-tests.sh App`. Expected: the four slots fail.
- [ ] **Step 3: Implement** the split, the probe member, `probe()` and the `poll()` routing.
- [ ] **Step 4: Run** `./scripts/run-tests.sh App ScrollCapture`. Expected: pass.
- [ ] **Step 5: Commit** `feat(scroll-capture): probe a small join difference at rest before giving up`.

### Task 6: Turn it on for macOS browsers and verify live

**Files:**
- Modify: `src/scrollcapture/debug/WindowScrollBackend_mac.h`, `src/scrollcapture/debug/WindowScrollBackend_mac.mm`, `tests/App/tst_MainApplicationTrayMenu.cpp` (live harness), `docs/developer/validation/scroll-capture.md`, `docs/developer/scrolling-capture-handoff.md`

**Interfaces:**
- Consumes: `animatedSpotLimits()`.
- Produces:
  - `MacWindowScrollBackend::animatedSpotLimits()` returns `SpotLimits{}` when `m_browser`, else `std::nullopt`.
  - `scrollCaptureLive`, in the `stationary` branch after the preview is found: `qInfo() << "SCROLL_TEST_SPOTS" << scroll->m_spotCount;`. In that branch a notice that ends with the animated-area sentence is checked with that sentence removed, so the two accepted endings still match.

- [ ] **Step 1: Implement** the backend override and the harness lines.
- [ ] **Step 2: Run** `./scripts/run-tests.sh App ScrollCapture Settings`. Expected: pass.
- [ ] **Step 3: Live, screen unlocked, Retina 2×.** `python3 tests/ScrollCapture/mac_matrix.py run build/mac265/matrix-<revision> --site 01 --browser chrome safari --quit-safari`. Expected: Wikipedia reaches the bottom in 3 of 3 trials per browser with `SCROLL_TEST_SPOTS` ≥ 1; in Chrome `page_y` equals `page_max`.
- [ ] **Step 4: Live matrix.** The same command without `--site`. Expected for every site that delivered an image on 2026-12-29: same outcome and image height as in the validation record, `mac_matrix.py check` passes on every image, and `SCROLL_TEST_SPOTS 0` unless the page animates. Any difference is reported, not explained away.
- [ ] **Step 5: Record** the results under "macOS public-page matrix" in the validation record, and describe the behaviour and its limits in the handoff. Run `./scripts/run-tests.sh Docs`. Expected: pass.
- [ ] **Step 6: Commit** `feat(scroll-capture): tolerate animated spots in macOS browsers`.
