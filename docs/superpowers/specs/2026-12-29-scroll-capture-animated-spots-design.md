# Scroll capture: tolerate small animated spots

Date: 2026-12-29. Status: design, not built. Part of [#265](https://github.com/victorfu/snap-tray/issues/265).

## Intent

A long screenshot stops today when anything on the page changes by itself. On the Wikipedia test page a pulsing dot of about 18 pt under the bookmark icon ends the capture after one step with "The source window or its contents changed." Chrome stopped there in 3 of 3 trials and Safari in 5 of 6 ([record](../../developer/validation/scroll-capture.md#macos-public-page-matrix)).

Small looping animations (a pulsing dot, a spinner, a blinking caret) are common on web pages and in applications. The capture should finish on such pages. It must still refuse to deliver an image it cannot stand behind.

## Goals

- A page whose only self-changing content is icon-sized finishes its capture.
- Every tolerated difference is backed by evidence: the spot was seen to change while the page was at rest.
- The result says how many animated spots it contains.
- The size limit is one named setting that can be raised later.

## Non-goals

- Medium or large changing regions: carousels, GIFs, countdown banners, video.
- An animated element that floats over the scrolling body without moving with it.
- Tolerance for differences spread over the frame, such as subpixel rendering changes.
- A user-facing setting. The limits are constants in code.
- Windows. The rule sits in shared code behind a backend capability, and only the macOS browser backend turns it on. Windows keeps the strict rules until it is measured there.

## Anti-goals

- Accepting a difference that was never seen to change at rest.
- Making a page without animation slower, or changing its output. The existing fixtures must export the same PNG bytes as before.
- Letting ignored pixels decide the scroll distance.

## How the capture compares frames today

`WindowScrollCapture` (`src/scrollcapture/debug/WindowScrollCapture.cpp`) requires identical pixels in these places:

| Place | Code | Today |
|---|---|---|
| Settling | `observe`: `frame != m_candidate` | Two polls must be identical for `kStableMs` |
| No movement after input | `observe`: `frame == m_previous` | Identical means the page did not move |
| Before the next step | `matchesLastFrame` | The frame must equal the last accepted frame. Wikipedia stops here |
| Join | `append` | Row hashes vote for the shift with `minMatchRatio = 1.0`, then the whole overlap must be identical and no second shift may fit |
| Fixed bands and corners | `append`, `fixedBands`, `looseBands`, `cornerRowsMatch`, `movingColumns` | Band rows must be identical on the first join |
| Assembly | `ScrollContentStream::add` and `finish` (`src/scrollcapture/ScrollContentAssembler.cpp`) | Re-estimates each shift and requires each pair to continue the previous one exactly |

## Approaches

Three ways were considered. The user chose the first.

1. **Ignore a spot only after it was seen to change at rest.** Chosen. Every tolerated difference has evidence, pages without animation pay nothing, and an animation that first appears mid-page can still be handled. It is the most work: spots must be tracked and the shift estimate must skip them.
2. **A fixed tolerance.** Allow a few small boxes to differ at every comparison. Simple, but a real change that happens to be small passes without evidence.
3. **Watch the page for a second before the first step.** Clear, but it only learns animations in the first viewport and it delays every capture.

## Design

### What a spot is

A spot is a rectangle in one frame's pixel coordinates in which pixels may be ignored.

Two frames taken at the same scroll position give evidence for spots when all of this holds:

- Their differing pixels group into at most `maxSpots` rectangles. Differing pixels closer than `mergeGapPt` belong to one rectangle.
- Each rectangle, grown by `paddingPx` on every side, is at most `maxSidePt` wide and high.
- Every pixel outside the rectangles is identical.

If the differences do not fit, there is no evidence and the frames simply differ, as today.

| Limit | Default | Meaning |
|---|---|---|
| `maxSidePt` | 48 | Largest width and height of one spot, in points |
| `maxSpots` | 4 | Most spots in one frame |
| `mergeGapPt` | 8 | Differences closer than this form one spot |
| `paddingPx` | 2 | Margin for anti-aliased edges |

The limits live in one struct with these defaults. The backend capability hands it to the controller, so a backend can later choose other values. These numbers are a first proposal by the author of this design; the live checks below decide whether they stay.

### One comparison for all places

One function in shared code answers: "are these two frames identical outside these known spots, and if not, do the remaining differences fit the limits as new spots?" It returns either "different" or the list of rectangles. With no known spots and identical frames it returns an empty list after one `memcmp`-style comparison, so a page without animation takes the same path and time as today.

Each accepted frame carries its own spot list. New rectangles enter a list only from pairs of frames at the same scroll position:

- **Settling.** Two polls count as the same frame when they differ only in spots. The rectangles found are added to the candidate frame's list. The stable time still runs on the pixels outside the spots.
- **No movement after input.** The frame counts as unmoved when it differs from the last accepted frame only in that frame's known spots or in new ones that fit.
- **Before the next step.** The same test against the last accepted frame. New rectangles are added to that frame's list and the step goes ahead. This is the Wikipedia case. The position check that follows is unchanged.

"Same scroll position" is the existing `samePosition` test against the backend. Where the code compares two polls during settling without reading the position, the position is read once when the candidate is accepted, as today, and the join's position checks still apply.

### Joins

The strict join runs first, exactly as today, on the frames as captured. A page without animation never leaves this path.

When the strict join fails and the backend allows spots, the step is examined before any of today's rescues:

1. **Candidate shift.** The estimator's ordinary vote, without the exact-match requirement, proposes a shift. It is only a proposal.
2. **Unexplained pixels.** A pixel of the new frame is explained when it equals the previous frame at the proposed shift (it moved with the content) or at the same place (it is part of a fixed band). The unexplained pixels are grouped into rectangles under the limits above. If they do not fit the limits, nothing more is done here and the step goes on to today's rescues.
3. **Known or unknown.** A rectangle is known when it lies inside a spot of the previous frame, taken either as moved by the shift or as left in place, or inside a spot already found on the new frame.
4. **Unknown rectangles are probed.** The controller keeps the new frame and watches the page at rest for up to `probeMs` (proposed 600). A rectangle becomes known when a later frame at the same position differs from the kept frame inside it. If any rectangle shows no change in that time, the step goes on to today's rescues with the frame as captured, as if this feature were off.
5. **Freeze and verify.** When every rectangle is known, the new frame's pixels inside the rectangles are replaced by the previous frame's pixels of the same element. The strict join then runs again on that frame, unchanged, with its exact overlap and uniqueness checks. Only if it passes is the step accepted, and the frozen frame becomes the last accepted frame.

Whether the same element sits at the shifted place or at the same place in the previous frame is decided by the known bands when there are any, otherwise by trying the shifted place first. A wrong choice cannot slip through: the strict join that follows fails, and the other choice is tried once.

The proposed shift never decides anything by itself. The shift that is used is the one the strict join measures on the frozen frame, where the rows outside the spots must match exactly.

**Spots carry over.** A spot is one element on the page, so its evidence holds for as long as that element is in view. After an accepted join, the previous frame's spots are moved by the shift, or kept in place inside a fixed band, and added to the new frame's list; those that leave the frame are dropped. The user's choice of approach included this: once a spot is known, later comparisons skip it. A slow animation therefore costs one probe at most, not one per step. `maxSpots` counts carried and new spots together.

**Order against the existing rescues.** The examination above comes before the loose band split, the late bar, the side columns and the recheck: an explanation with evidence is preferred to a structural guess. Those rescues then see the frozen frame, or the captured frame when nothing was frozen, so a page that is rescued today gives the same image and waits `probeMs` at most once per step. These are the design author's calls:

- The probe does not use a step or the recheck. A step gets one probe.
- A step whose frozen frame still fails the strict join is handled by today's rescues and recheck.
- The settle timeout does not run during the probe.

Known limit: on the first join of a page whose fixed bar shades the rows next to it, the shaded rows are unexplained too and usually exceed the limits. Such a page with a spot in its first two frames stops as today.

### Assembly and output

`ScrollContentStream` and the row-hash estimator are not changed. They receive frames that already agree, so a capture without spots goes through the same code with the same bytes as today.

Inside a spot the output shows the animation as it was first captured. Nothing is blended and nothing is drawn: the pixels are real pixels of that element from an earlier frame.

### What the user sees

When the finished capture contains at least one spot, the preview's notice gains one sentence: "Contains %n animated area(s) that were not verified." The coverage label ("Full scroll range verified", "Reached the bottom · partial capture", "Stopped early") is about scroll range and does not change. The count is the number of spots that were tracked during the capture. Like the other scrolling capture texts, the sentence is translated for zh_TW, zh_HK and zh_CN and covered by `testScrollingCaptureInChinese`.

Messages for stops are unchanged.

### Platform switch

`WindowScrollBackend` gains a capability, in the manner of `supportsChangingBands`, that returns the limits or nothing. The default is nothing, which keeps today's behaviour on every path. The macOS browser backend returns the defaults.

## Constraints

- Shared code in `src/scrollcapture/` must stay free of platform calls.
- Joins run on a worker thread on copies. Spot lists travel with the frames by value.
- A rejected step must leave the verified joins untouched, as today.
- The retained-frame and pixel budgets are unchanged.

## Verification

Offline, with generated frames:

- The comparison: identical frames, one spot, spots at the size limit and just over it, too many spots, differences that merge, a difference spread over a row.
- The join examination with a spot in the body, in a fixed header, at the top edge of the overlap, and with a spot appearing only in the new frame.
- A small difference that never changes at rest is rejected.
- Controller level, through the frame-fed backend in `tests/App/tst_MainApplicationTrayMenu.cpp`: a page with a pulsing dot finishes with the notice; the same page with the capability off stops as today; a page without animation produces the same image bytes with the capability on and off.
- Existing ScrollCapture and App suites pass unchanged.

Live on macOS, Retina 2×:

- Wikipedia in Chrome and Safari, three trials each: reaches the bottom with the notice. In Chrome the final `scrollY` equals the page maximum.
- The other pages of the matrix that delivered an image on 2026-12-29: same outcome and image height as recorded, and `mac_matrix.py check` passes.
- The live harness's `stationary` mode logs the spot count.

## Left to the builder

- How differing pixels are grouped into rectangles.
- Where the spot lists are stored on the controller.
- The exact wording of code comments and log lines.
