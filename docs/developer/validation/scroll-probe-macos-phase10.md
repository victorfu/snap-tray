# Finder rows and Chrome character bounds

[Issue #265](https://github.com/victorfu/snap-tray/issues/265) · following the [first-version matrix](scroll-probe-macos-phase9.md). Release probe, macOS 27.2.1, 2×, automatic overlay scrollbars, Finder 27.2 and Chrome 158. No application capability or UI change. The experimental command is documented in the [probe guide](../../tools/scroll-probe/README.md).

## Finder

The phase 9 failure recordings still reject on the first pair. Their changing filename pixels were at x=95–483, with a maximum channel difference of 2. There is no tolerance for those differences. The same 38 pt control succeeded in the new batch. Additional 32, 64 and 128 pt trials and pointer positioning over the affected filename did not reproduce the defect. A new success therefore cannot establish a fix for those old frames.

The new path checks native content displacement against three retained AXRows (first, middle, last), including row count, identity, shape and endpoint visibility. Sampled row height and spacing inform input only. For the 20 pt lists, the adaptive step was 64 pt. Timings include lossless pair saving, zero extra step wait and final export.

| Trial | Inputs and physical shifts | Strict p95 | Wall time | Result |
|---|---|---:|---:|---|
| confirm, 40 files, anchored fixed | 10 × 76 px | 70 ms | 3.90 s | 1330 × 1629 |
| rows40, anchored adaptive | 5 × 128 then 120 px | 83 ms | 2.74 s | 1330 × 1629 |
| rows80, anchored adaptive | 17 × 128 then 70 px | 89 ms | 7.22 s | 1330 × 3229 |

The 40-file adaptive run is too short to satisfy a ten-input performance test by itself. In both final adaptive runs all three anchor shifts agreed exactly with all visual shifts. Every saved overlap matched the output at its measured position. OCR found IDs 040–001 and 080–001 in order. For 40 files the common body matched the 38 pt control exactly. A separate single tall system screenshot had 1,978,620 differing pixels with maximum channel difference 1. Two 80-file runs matched exactly and the final one differed at 9,776 filename pixels in three rows, maximum channel difference 2. These differences are outside the within-run checks and remain unresolved.

## Chrome

An isolated profile was started with renderer accessibility forced. A 200-paragraph page demonstrated the distinction between the clipped AX element frame and character geometry. After scrolling 256 pt the first paragraph was reported as 1 pt tall at the viewport edge. Its first character range still had a 19 pt height and a y coordinate outside the viewport. Ordinary sessions without a usable tree remain unsupported.

A first strategy using the leading character failed. The visual shift was 256 px but its range moved 258 px as it crossed the upper viewport edge. The final strategy fixes three trailing paragraph identities before injection and uses first-character bounds, including ranges below the viewport. The character positions are not converted into page endpoints.

The 85-paragraph fixture at 960 × 633 pt exported a 1920 × 4107 **segment**. Eleven 128 pt inputs produced exactly 256 px each (first-ten SD 0). A final clipped input produced 30 px. Strict p95 was 120 ms and elapsed time 6.81 s. All three anchors agreed with the 2846 px total. The fixture independently reported DOM scrollY 0 → 1423, document height 2056 and viewport height 633 pt. The probe never consumed these fixture values.

Five independent non-scrolling pages with 17 paragraphs each supplied a reference. Across x=[40,1880), all 4080 text-body rows matched the segment exactly after the 16 px initial margin. All 85 lines matched in order by nearest-text OCR. This does not certify outer browser pixels or arbitrary sites. A separate short run stopped at DOM y=320 and was also marked incomplete. The fixed-repeat path retains the raw input limit and uses compressed replay plus an extra live endpoint check. The final successful run peaked at 487,669,760 bytes RSS.

- A page adding a paragraph on input 1 lost its anchor evidence and exported nothing.
- A single large text node had no usable three-element structure. No input was sent.
- Edge-aligned text failed independent visual evidence on the final pair. No crop exception was applied.
- Chrome automatic mode rejected before the first input because native endpoints were unavailable.

## Evidence and decision

Local Git-ignored artifacts are in `build/mac265/phase10/`. See `verified.png`, `rows40.png`, `rows80.png`, `summary.log`, `measurements.jsonl`, `replay.log`, `SHA256SUMS` and the independent `ref0.png` through `ref4.png`. The run set contains controls and intermediate implementations. The isolated browser profile and window-level reference captures are not for publication.

Keep these strategies opt-in. Finder needs repeatable tests that trigger rendering differences. Chrome needs independent start and end proof and substantially wider page coverage before automatic full-document capture can be considered.
