# macOS scroll probe · overlay-aware input and early rejection

Follow-up to [#265](https://github.com/victorfu/snap-tray/issues/265) and [phase 6](scroll-probe-macos-phase6.md). Baseline `256230cf`, experiment schema 15. Release probe, macOS 27.2.1, Retina 2×, automatic overlay scrollbars, Safari 27.2 and Preview 11.0. Keep the product disabled.

## Why the W3C article stopped exporting

The [W3C article](https://www.w3.org/Provider/Style/URI.html) reported a 5964 pt document in a 620 pt viewport. In the earlier raw pairs the scrollbar thumb occupied 126 physical rows in a center column of the right strip. A 128 pt wheel input moved the page up 256 px and the thumb down about 26 px. The background exposed by the thumb matched background beyond its previous position at the content displacement. Those gray-to-white transitions contributed 26 votes in that column on the second pair. The column veto also protects against genuine clipping, so it must stay in place.

Under the existing opt-in Safari experiment and adaptive step options, the probe estimates thumb length from track length × viewport height / document height. It reserves half the reported track width for rounded ends, then divides by one plus track length / document height to account for opposite motion. This only limits input. It does not mask columns or change position, settle or overlap criteria. Missing geometry, non-overlay mode and caps that would exceed the session step ceiling retain the existing policy.

The initial 613 × 17 pt track (length × width) yielded a 50 pt limit. A second-pair input now moved content 100 px and the thumb 10 px, yielding zero votes in the same column. The final shorter step is separate from the constant-step sample. The limit is reported as `scroll.overlayStepLimitPt` and the actual amount is recorded per step.

| Run | Viewport pt | Wait per input | Raw pairs saved | Steps | Wall s | Result |
|---|---|---:|---|---:|---:|---|
| Phase 6 w3Full | 890 × 620 | 0 ms | yes | 43 | 19.23 | rejected |
| Phase 6 w3Wait | 890 × 620 | 1200 ms | yes | 43 | 72.43 | exported |
| w3 | 890 × 620 | 0 ms | yes | 107 | 45.17 | exported |
| quick | 890 × 620 | 0 ms | no | 107 | 32.34 | exported |
| taller | 890 × 825 | 0 ms | no | 56 | 19.78 | exported |
| finalW3, early rejection enabled | 890 × 825 | 0 ms | no | 56 | 20.03 | exported |

Each successful run matched the previous long-wait reference pixel for pixel across x=[15,1762) through their common output height. This covers 11,923 rows for the smaller viewport and 11,920 for the taller viewport. Outer chrome differed, including 311 pixels in the raw-saving control. The taller viewport used a 92 pt cap. The final run had 104 ms strict p95. These are single wall-time observations, not a speedup attributable to the algorithm alone across different viewport heights or raw-saving modes.

## Stop conditions and geometry

A stream tracks the minimum valid top for each candidate bottom row and column. When the current rectangle omits required moving columns, the new check asks if any majority-height rectangle could still cover their entire span. New pairs can only tighten the constraints. Failure is definitive, while success does not authorize export. The final column and continuity checks still run.

- [MDN lazy loading guide](https://developer.mozilla.org/en-US/docs/Web/Performance/Guides/Lazy_loading), 890 × 620, 62 pt cap. Before early rejection the probe sent 68 inputs over 20.49 s. It now stopped at input 27 (fraction 0.399), in 8.19 s. Both refused the crop. The earlier diagnostic record counts the last constrained pair but omits that pair's shift from the rejected total. The final build fixes that counter and tests it.
- [Wikipedia Screenshot](https://en.wikipedia.org/wiki/Screenshot), 890 × 620. Cold and pre-scrolled trials both reported a 4227 → 4222 pt height change at step 2. The origin moved 142 px and the image moved 151 px. At 1240 × 750, no majority common overlap remained at step 5. No retry or rewind took place within a capture session.
- Local fixtures rejected a wrong layer on input 1, immediate height growth on input 1, deferred growth on input 10 and clipped text at final assembly. The last case shows why the early check cannot replace final validation. The ordinary control matched phase 5.
- Preview rejected the two-page document at 960 × 642 but exported at 960 × 649. All 100 lines matched in order by OCR nearest-line comparison. The differing central pixels against the older same-width reference were at y=[0,22), [1606,1625) and [3209,3210), corresponding to outer edges and page gap. The 145-row ledger exported at 960 × 683 with all rows in order and zero common-column differences against phase 5. Only controlled test windows were resized. The product does not change window geometry.

## Additional applications and coverage

- Chrome 158 on RFC 1149 and VS Code 1.145.2 on the test text file returned only one outer area with no position at the editor and sidebar sample points. Temporary AXManualAccessibility did not expose an offset. No automatic wheel input was attempted.
- Notes returned no scroll area at both sampled points. Content was not inspected and applicability to a long note is unknown.
- System Settings sidebar diagnostics measured 13 × 76 px and a final 48 px, p95 78 ms. AX deltas agreed and fraction reached 1. The return sweep reached 0. The reported height fell from 1294 to 1237 pt in three steps, so this diagnostic is not a verified export. No raw frames or output were saved for these applications.

Using the provisional phase 6 model, the new 2× samples add 12 points of partial evidence (Chrome ordinary 4, VS Code 3.5, Notes 3, Settings 1.5). That brings partial observations to 29.5 points, leaving 70.5 unmeasured at the same level. These are not passes. No platform coverage percentage is established, in particular because independent four-edge verification and non-Retina measurements remain outstanding.

Local, ignored evidence under `build/mac265/phase7/` includes 19 automatic runs, 496 inputs, 496 strict settles and 292 raw images. Additional geometry and sidebar diagnostics are separate. See `measurements.jsonl`, `results.log`, `geometry.log`, `pixels.log`, `near.log`, `ocr.log`, `thumb.log`, `SHA256SUMS`, `debugtests.log` and `finaltests.log`. The earlier phase 6 references are in the adjacent directory.
