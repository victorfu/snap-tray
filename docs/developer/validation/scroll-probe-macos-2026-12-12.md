# macOS scroll probe, 2026-12-12

[Issue #265](https://github.com/victorfu/snap-tray/issues/265) · baseline `1448b2d2` vs local assembler changes. **Keep the product disabled.** This run isolates three applications. It cannot establish macOS weighted coverage, a false-positive rate for the matrix, or the 2 pt boundary requirement. The original #428 PNGs were unavailable in this checkout. Findings below describe new native captures only.

macOS 27.2.1 arm64, Qt 6.12.1, 1920 × 1080 logical, Retina 2×, automatic overlay scrollbars. Native Finder 27.2 list of 80 numbered text files, Preview 11.0 continuous four-page PDF from 200 numbered hash lines, Safari 27.2 local HTML. Each hit was level 0 on the first query. The probe used `measure --delay 0 --scroll wheel-pixels-continuous --amount N --repeats K --frames-dir DIR --content-output FILE`. Input is in points. No change to the offset gate, timing, pixel or geometry thresholds.

## Measurements

Values are baseline → patched fresh runs. Strict p95 is in milliseconds over all actual repeats, excluding injection preparation and export. All 134 attempts settled. Each constant ten-step content series had sample SD 0 px. The last clipped Finder input is separate from that statistic. Whole-area acceptance stayed at 0/10 except Preview at 128 pt (3/10).

| App and input | Local run IDs | Content displacement in physical px | Strict p95 | Export |
|---|---|---|---|---|
| Finder 57 pt | finder → icons | 10 × 114 | 160 → 135 | clipped icons → full icon column on fresh frames |
| Finder 112 pt | list → full | 10 × 224 then 6 | 134 → 138 | both 1330 × 3285 |
| Preview 72 pt | preview → small | 10 × 144 | 83 → 72 | both rejected |
| Preview 128 pt | stride → retest | 10 × 256 | 79 → 109 | rejected → 1780 × 3653 segment |
| Safari 72 pt | safari → plain | 10 × 144 | 160 → 157 | both rejected |

## Same-frame checks and independent evidence

- **Finder.** On the original 57 pt run, the first pair differs at x=56–79 inside the icons after alignment. The maximum-area rectangle starts at x=80. Repeating rows lack unique votes, so the previous side-strip check missed this loss. The new veto uses exact alignment of changing rows at an independently established shift solely to reject a crop. Replaying the original sequence now rejects from pair 1. Fresh 57 pt frames did not reproduce the same icon differences. The two 112 pt exports match pixel for pixel. AX fraction ran from 0 to 1, including the last 6 px. An independent 128 pt sweep (verify, 8 × 256 + 198 px) has the same 80 OCR row IDs, 080 through 001, and identical OCR text. The two PNGs differ at 1,934 pixels in row 026, maximum channel delta 2. This remains an unresolved cross-run difference. The raw AX bounds include the column header, and initial offset is −27 pt.
- **Preview.** All native offset deltas match visual shifts. At 72 pt, page-gap differences enter the central overlap on pair 4 and move up 144 px per pair. The first rejected prefix has 8 pairs. At 128 pt the broad gap differences disappear. In the interior excluding 60 top, 10 bottom, 10 left and 20 right pixels, pairs 4 and 5 have 23 and 3 mismatches respectively, all at x=262. The old maximum-area choice loses moving columns and first rejects at prefix 5. On these same frames the new search retains the original seam and columns, finds a wider exact rectangle (19,298,1742,795), rechecks the first overlap and discarded sides, then applies the normal continuity and evidence checks. The native retest matches the baseline raw frames pixel for pixel within this rectangle at their AX offsets. OCR of the 141 visible lines matched source rows 001–141 in order by nearest text similarity. Fraction 0.00394 → 0.48442. This is a segment. Neither the rendering mechanism nor a universally safe stride was established.
- **Safari.** No absolute offset on any of seven runs. All rejected at pair 1. A known 1230 pt page with 510 pt viewport (end) reported fractions 0 through 1 in tenths and 10 × 144 px, p95 170 ms. A 50 pt sticky header (sticky) gave 3 × 144 px. A 400 pt inner scroller (nested) moved 3 × 144 px with a single AX level and outer fraction fixed at 0. Do not retarget the outer page. Adding 200 pt per scroll (growth) gave fractions 0.01603, 0.03068, 0.04412, 0.05649 at constant 144 px. The first exploratory dynamic fixture (dynamic) used an invalid DOM append expression and is excluded from height-change conclusions. Fraction alone cannot corroborate displacement. Delayed positions, the historical off-screen hit and real public pages still require separate checks.

## Evidence and decision

Local artifacts under `build/mac265/` are ignored by Git. See `measurements.jsonl` (16 records), each run ID directory (268 before/after PNGs total), `comparison.log` (baseline then patched prefix replays), `full.png`, `retest.png`, and `tests.log`. Replays isolate the assembler after checking the recorded content and position status. They do not repeat injection or settle detection. The raw captures and app metadata should be reviewed before sharing.

Continue controlled native experiments only. Require independent bounds and full-page checks, stable cross-run content, more documents and display modes, and reliable rejection of ambiguous targets before planning UI. No Safari fraction fallback. Non-Retina, other applications, and platform-wide weighting remain open.

## Follow-up with independent references

The next 12 runs used the same machine and automatic scrollbars. There were 105 injections, 105 strict settles and 210 lossless frames. Schema 9 here includes the first-round assembler changes. Schema 10 adds a veto for periodic discarded strips and stops the probe on contradictory web evidence. The following artifacts are local to `build/mac265/phase2/`. The run labels below match the JSON filenames.

### Finder

A separate non-scrolling 900 pt viewport showed all 40 numbered files at once. A native single capture (`tall.png`) provided the reference, independent of the stitching code. Compare x=[0,1312), y=[57,1685) on the 1330 × 1685 exports, excluding header and scrollbar. The comparison is exact RGBA, with no scaling or search for a favorable alignment.

- `short` (40 pt, 9 × 80 px then 66 px) exported with 62,880 missing pixels in the appended icon column. The shift coincided with the row pattern until the last input. A majority-of-pairs motion test alone missed it. The revised assembler rejects this exact recording with `moving_content_outside_crop`. An exact shifted overlap throughout a strip plus sufficient changing rows in at least one pair can veto discarding it. It never supplies the measured displacement.
- `exact` and `fresh` (38 pt, viewport height 463 pt) both measured 10 × 76 px, SD 0, strict p95 121 ms and fraction 0 → 1. Both had zero differences across the 2,135,936 reference pixels. This confirms the tested body, including the icons and seams. The original AX area still contains a 27 pt column header. The 2 pt boundary test is unresolved.

### Preview

Used a two-page PDF from 100 numbered lines and explicitly scrolled up before measuring. Opening the PDF alone had started 10.5 pt below the top (`book`). A viewport 585 pt high gave a range of 1024 pt, exactly divisible by both test steps.

| Run | Step | Measured shifts | Strict p95 | Result |
|---|---:|---:|---:|---|
| second | 128 pt | 8 × 256 px | 332 ms | top to bottom |
| half | 64 pt | 16 × 128 px | 342 ms | top to bottom |
| final | 64 pt | 16 × 128 px | 360 ms | top to bottom |
| first, viewport 457 pt | 128 pt | 9 × 256 px | 321 ms | insufficient unique evidence at pair 9 |

The three successful 1780 × 3215 exports have zero differences throughout x=[19,1761). Comparing the full final PNG against second and half gives 369 and 38 differing pixels respectively outside those columns. Source-line matching of OCR text from second found all 100 lines in order. As an independent capture check, every raw frame from first matches final in x=[278,1502) at its AX offset after excluding 6 top and 3 bottom pixels per frame, covering 3,209 output rows. This is a cross-viewport check, not an independent full PDF renderer. Eight steps alone cannot establish the ten-step criterion. A smaller step succeeded on this document, while the original 72 pt failure remains reproducible on replay. No universal stride has been established.

### Safari

The local fixtures independently exposed scroll positions in their window titles. All four runs remained ineligible for export. Raw web frames are logged for diagnosis only.

- `inner` moved the inner element 72 pt and outer document 0 pt. The image moved 144 px, AX fraction and web frame origin stayed fixed. Schema 10 stopped on input 1 of 4 with `web_progress_conflict`.
- `grow` changed AX height from 4800 to 5002 pt while the image moved 144 px. Stopped on input 1 of 4 with `web_height_changed`. The title's height was sampled before the DOM insertion and is not a post-layout reference.
- `fixed` was a fixed-height ordinary document. DOM offset reached 720 pt at a 510 pt viewport, fraction 0 → 1. The ten image shifts and web frame deltas were all 144 px, strict p95 146 ms. `header` retained its sticky header and moved 4 × 144 px, DOM offset 288 pt, strict p95 160 ms. Neither case supplied an accepted absolute offset. Delayed progress was tested synthetically only.

Local evidence includes `measurements.jsonl`, `SHA256SUMS`, `results.txt`, `cross-check.txt`, `evidence.txt`, DOM title logs, the fixtures and the raw pairs. Keep the feature disabled. The remaining decision needs varied content, independent four-edge measurements, non-Retina evidence, and the broader weighted matrix.

## Automatic session experiment (schema 11)

The developer-only `measure --auto-capture --content-output FILE` path starts on a native AX target already at the top. It chooses the step from the role and viewport height, stops at the first contradictory position or capture failure, and treats the repeat count as a ceiling. It rechecks the endpoint image and native position after replay. A successful export means the observed sequence passed the session checks. Independent ground truth is still necessary to validate each application.

The stream accumulates exact pixel constraints as each pair arrives. A valid rectangle is cached until a new mismatch touches it. The final render checks the global crop, discarded moving columns, continuity and distinct row evidence using the same code as segment export. Compressed ARGB pair payloads, the previous ARGB frame and the constraint map have a combined 256 MiB limit. Output remains limited to 64 × 1024 × 1024 pixels. Retained payload excludes allocator overhead, capture buffers, compression and replay scratch space, PNG encoding and the final image. Budget exhaustion is a rejection. This is bounded replay, not constant-space rendering of arbitrary-length documents.

Local evidence is in `build/mac265/phase3/`. Timings below include the probe process, per-step waits and explicit raw PNG saving, excluding fixture setup. These are Debug runs with automatic overlay scrollbars at 2×. Peak RSS is from macOS `/usr/bin/time -l`.

- **Finder** initially restored fraction 0.85 (`list`), so the session refused before injection. After manually positioning the fixture at the top, SIGINT after the first pair exited 1 and preserved a sentinel destination (`cancel.log`). A fresh session (`finder`) exported 1330 × 1685 after 10 × 76 px, SD 0, p95 121 ms. The same 2,135,936 reference body pixels from phase 2 matched exactly. Total 8.89 s, retained 16,778,341 bytes, peak RSS 274,628,608 bytes.
- **Preview, two pages** (`pdf`) exported 1780 × 3215 after 16 × 128 px, SD 0, p95 302 ms. All common columns matched the phase 2 reference and all captured bodies matched at their measured offsets. Total 19.72 s, retained 40,188,081 bytes, peak RSS 407,420,928 bytes. The earlier `duo` run predates the final body recheck.
- **Preview, four pages, 588 pt viewport** (`long`) reached the bottom in 41 inputs. The 686,595,840 raw ARGB bytes would exceed the old segment budget at pair 17. The stream retained 76,125,858 bytes. Replay rejected pair 37 with zero distinct votes in the common region (19,512,1742,661). No PNG was written. This early build predates the rectangle cache and the final endpoint recheck. The 177.15 s wall time includes desktop slowdown and cannot isolate an algorithm speedup.
- **Safari** (`web`) provided no absolute offset. Automatic capture refused before any wheel event. The diagnostic fixed-repeat mode remains available for the web measurements above.
- **Preview, four pages, 908 pt viewport** (`complete`) reached the bottom after 36 inputs. The largest rectangle started at x=263, discarding moving columns. No valid wider candidate preserved the seam. The final build rejected the crop. Total 103.80 s, retained 108,110,442 bytes, peak RSS 417,382,400 bytes. See `diagnosis.log` for both four-page replays.
- **Preview, wider two-page view** (`widerpdf`) exported 1920 × 3213 after 16 × 128 px, p95 307 ms. Raw ARGB equivalent 287,539,200 bytes, retained 41,770,965 bytes, peak RSS 363,626,496 bytes, total 19.27 s. Each common body matched its raw frames exactly at the AX offsets. OCR nearest-line matching found all 100 source lines in order. Compared with the narrower export at the same document x coordinates, there were 94,474 differing pixels (maximum channel delta 8), confined to y=[0,22), [1460,1625), [3209,3213). No comparison tolerances are used by the assembler. The initial wide run collided with a file at the diagnostic frames path. That run is excluded from the manifest and was repeated with a fresh path. Automatic mode now rejects an existing non-directory frames path before injection.
- **Finder, 80 files** (`files80`) exported 1330 × 3285 after 29 × 76 px and a clipped 42 px final step, p95 150 ms. Raw equivalent 331,968,000 bytes, retained 33,939,388 bytes, peak RSS 498,991,104 bytes, total 26.74 s. All 80 visible IDs were in order. All captured body pixels matched within the run. The original phase 1 export at a different stride still differs at 1,934 body pixels, maximum channel delta 2.

The 10 records in `measurements.jsonl` cover 165 injections and 330 raw images, including rejected sequences and three preflight stops with zero inputs. See `proof.log`, `compare.log`, `SHA256SUMS`, the individual timing logs and `test-final.log`. The interrupted run is separate. The experiment confirms that the previous raw retention limit can be exceeded without relaxing overlap checks. Neither output success nor a low settle p95 guarantees low wall time or low process RSS. Further work should address sparse final pages, cross-run differences and replay cost before product integration.

## Follow-up to 6807be72 (schema 12)

### Four-page document

All runs used the same 200-line PDF, 2×, continuous 64 pt steps, automatic scrollbars and Preview 11.0. Width and height below describe the AX viewport in points. The different window sizes were controlled test inputs. Automatic capture does not resize a user's window.

- The previous 890 × 588 and 890 × 908 recordings remain rejected. In both, interior discrepancies were concentrated at device x=262, exactly at the left AX content edge. This observation does not identify the underlying rendering mechanism.
- At 960 × 588 (`optimized`), replay still lacked unique row evidence. At 960 × 908 (`four`), the new endpoint check found a discrepancy and refused to export.
- At 960 × 716 (`small`), the original area-maximizing crop started at x=341 and discarded moving columns. With the bottom fixed, no sufficiently tall exact wider candidate was available. The new search preserves the original top, checks the wider overlap (19,6,1882,1053), preserves the original full-width prefix and appends 370 trailing rows from the final frame. Every observation of the two endpoint bodies must agree exactly. A synthetic variant moving the same obstruction into an endpoint is rejected. All original match thresholds, side-strip checks and output limits remain in force.
- The same `small` frames went from rejection to a 1920 × 6421 replay output. OCR nearest-text comparison found source lines 001–200 in order. A separate 960 × 908 capture (`four`) matched the replay at its own measured AX offsets throughout x=[348,1572), covering 6,412 rows. At 890 pt width, 235,596 aligned pixels differed by up to 8 channel values in the top, page gaps and bottom edge. No difference tolerance is applied in assembly.

### Resource use

For an isolated storage comparison, two optimized replay binaries processed eight saved sequences in alternating order three times each. Median wall time including input PNG decoding fell from 14.28 to 9.65 s. Median maximum RSS fell from 229,376,000 to 164,642,816 bytes. The comparison isolates exact patch storage before the subsequent raised-seam change. It does not estimate interactive latency. The final implementation kept all four successful output pixel SHA-256 values and all four rejection causes in that set. The new four-page fixture is separate.

Each after-frame remains independently decodable. Only the changed bounding rectangle of a subsequent before-frame is compressed. Inter-pair mismatch constraints still use the original frames. The cached previous image is optional for replay and a restarted pass can read the preceding after-frame directly.

### Safari

Schema 12 checks the AX web frame origin against both fraction-derived positions and the independent visual displacement. It never promotes these observations to a platform offset. A discrepancy over half a physical pixel stops further input. Fixed-height HTML gave 10/10 consistent steps (DOM 720 pt, p95 159 ms), sticky-header HTML 4/4 (DOM 288 pt, p95 135 ms). Nested scrolling stopped after one input with the inner DOM at 72 pt and outer at zero. Changing height also stopped after one input. All four exports were rejected. The results are limited to local fixtures.

Local evidence is in `build/mac265/phase4/`, including `original.results`, `replay.results`, `old.hash`, `final.hash`, raw PNG pairs, JSON records and page title logs. No product UI or capability change.

### Live export and limitations

The first updated run (`final`) timed out at pair 38 with two settle samples averaging 735 ms per capture. No partial PNG was written. The retry (`repeat`) used the same 960 × 716 pt viewport and unchanged timeout. All 39 steps were 128 physical pixels, SD 0, p95 144 ms. It exported 1920 × 6421 with 57,860,903 bytes retained, peak RSS 418,250,752 bytes and wall time 96.82 s including raw PNG saving. OCR matched all 200 source lines in order. Its body matched the different-height reference across 6,412 rows. Compared with `small-replay.png`, the output differed at 368 pixels outside the common columns and zero within them. This validates the fixture only. The source rendering at other widths, settle timeout and high end-to-end cost still block broad support.

The nine phase 4 records total 209 inputs, 208 strict settles, and 418 lossless before/after captures. See `repeat.png`, `small-replay.png`, `measurements.jsonl`, `proof.log`, `SHA256SUMS` and `checktests.log`. Entries comparing different widths in `proof.log` count repeated observations, while the 235,596 count above uses unique output coordinates.

## Follow-up to 66c9acec (schema 13)

The local phase 5 directory under `build/mac265/` contains 27 runs across development iterations (406 wheel inputs, 406 strict settles). These include negative tests and an intentionally retained incorrect early export. The counts do not estimate support coverage. Timings use macOS `time -l` from process startup through PNG export and JSON emission, excluding fixture setup. Release used CMake Release with `-O3 -DNDEBUG`. The viewport sizes below are in points.

### Preview performance and document variation

| Document and viewport | Mode | Trial times, seconds | Outcome |
|---|---|---|---|
| Two pages, 890 × 585 | Debug, 300 ms interval, no raw frames | 14.51 | 16 steps |
| Same | Release, 300 ms interval, save raw pairs | 13.46 | 16 steps |
| Same | Release, 300 ms interval, no raw frames | 10.81, 10.85, 10.97 | median 10.85 |
| Same | Release, zero interval, no raw frames | 5.53, 5.51, 5.61 | median 5.53 |
| Four pages, 960 × 716 | Release, 300 ms / zero interval, no raw frames | 27.10 / 13.43 | 39 steps each |
| Three-page 145-row ledger, 890 / 960 × 619 | Release, zero interval, no raw frames | 8.89 / 9.64 | 28 steps each |

The zero interval removes the idle wait between steps. It does not alter any settle or acceptance test. The six two-page Release runs without raw PNGs used the interval order 300, 0, 0, 300, 300, 0. All common columns matched exactly, including the Debug and raw-saving controls. The two four-page runs also matched each other exactly within their common columns. The previous phase's four-page capture had a different background and page gaps, so it is not a controlled timing baseline. Peak RSS for the two-page zero-interval trials was 421,806,080–504,840,192 bytes. No memory improvement is claimed.

Nearest-line OCR comparison recovered all 200 lines of the four-page document (`quick.png`) and all 145 ledger rows (`narrow.png`) in order. The two ledger widths differed at 199,509 central pixels, all at the outer edges or page gaps, with maximum channel difference 4. Two cases still rejected moving columns outside the crop. The ledger at 960 × 668 had a 30 px final step, and the two-page document at 960 × 642 had a 14 px final step. These observations do not establish the clipped step as the cause.

### Safari experiment

With the experiment off, the ordinary page stopped before injection (`base`). Only an explicitly selected Safari origin experiment can use the observed AXWebArea origin as an absolute position. The underlying platform position stays unchanged. The experimental path requires a single matching Safari scroll area, non-viewport web geometry, independent vertical scrollbar progress, per-step and cumulative image displacement, stable geometry, verified endpoints, exact overlaps and the live final body check.

The initial edge-aligned fixture (`fixed2.png`) is a **known incorrect export**. The 17 px left crop lost part of the first digit. A border spoiled the strip hash even though individual glyph columns moved. The added column veto rejected the same HTML at both 300 ms and zero interval (`edge`, `flush`). No output was written for either. Both had consistent geometry on all 12 steps, demonstrating why position checks alone are insufficient. The nested case stopped after one input (inner DOM 64 pt, outer 0 pt), as did the growing page (height change).

A 51-line local page with margins and a 48 pt sticky-header variant both exported. Three separate non-scrolling 17-line pages provided independent rendered references. After removing the header once, both outputs matched x=[40,1740) over all 2,448 reference rows, including all text columns. All raw body overlaps matched too. DOM offsets ended at 720 and 768 pt respectively. The final zero-interval ordinary run (`normal.png`) took 5.60 s with raw frames, 12 inputs, p95 127 ms. These checks cover the body rather than every edge of the browser chrome. No public website, zoom variation or non-Retina device was validated.

Evidence files include `measurements.jsonl`, `results.log`, `verified.log`, `compare.log`, `text.log`, `SHA256SUMS`, `last-tests.log` and `debug-tests.log`. Earlier development records label the experimental prior as platform_offset. The final build uses experimental_web_origin. Retain the existing 300 ms default pending broader testing. Keep the product capability off.
