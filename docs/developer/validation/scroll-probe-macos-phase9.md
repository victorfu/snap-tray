# macOS first-version acceptance matrix and capture lifecycle

**Decision: keep the product capability off.** Five of seven tested configurations passed the four [#265](https://github.com/victorfu/snap-tray/issues/265) checks and produced verified content. Two configurations met the measurement thresholds but consistently or individually failed the exact crop check. Performance gates alone cannot authorize an image.

[Per-run measurements](scroll-probe-macos-phase9.csv) include the repeated Finder trial. The scope is macOS 27.2.1 arm64, 2× Retina, automatic overlay scrollbars, level 0, Safari 27.2, Preview 11.0 and Finder 27.2. These are controlled fixtures. No cross-application or non-Retina support is implied.

## Acceptance rules

- The reference for each outer scrolling viewport excludes application chrome, fixed sidebars and Finder column headings. Each of the four edges must agree to within 2 pt. The smaller exact overlap used to append pixels is evaluated separately.
- The target must be correct and both endpoint fractions must agree with independent observations. A stationary image cannot establish an endpoint.
- Use the first ten equal downward inputs and physically measured content displacement, with sample SD ≤1 px. Include every repeat in strict settle p95 (≤500 ms), timeout counts and elapsed time. A clipped terminal input remains in the sequence.
- A usable result also requires a complete, verified output. A refusal counts neither as an export nor as evidence of general application incompatibility. The controlled runs used the Release probe, continuous pixel input, zero added interval, raw frame saving and fixed steps. Safari required the origin experiment. Process wall time includes PNGs, JSON and final verification but excludes fixture setup and independent screenshots.

## Results

| Input and viewport (pt) | Steps | First ten shifts (px) | Strict p95 (ms) | Wall (s) | Decision |
|---|---:|---:|---:|---:|---|
| Safari local article 890 × 510 | 10 | 10 × 128 | 100 | 4.45 | pass |
| Safari 48 pt sticky web header 890 × 510 | 10 | 10 × 128 | 123 | 4.49 | pass |
| Preview two pages 890 × 585 | 16 | 10 × 128 | 299 | 8.26 | pass |
| Preview three-page ledger 890 × 619 | 28 | 10 × 128 | 55 | 13.19 | pass |
| Preview four pages 960 × 716 | 39 | 10 × 128 | 50 | 21.26 | pass |
| Preview two pages 960 × 642 | 16 | 10 × 128 | 301 | 8.19 | rejected, moving columns |
| Finder 40 files 665 × 435 | 10 twice | 10 × 76 each | 79 / 67 | 3.82 / 3.65 | both rejected, moving columns |

All eight runs had measured edge differences of 0 pt on all sides, fraction 0 → 1, first-ten SD 0 and no timeouts. Across 139 inputs every content shift had independent row evidence and synchronized position. Whole-viewport matches were 0/139. No wrong targets or false endpoints were observed in the eight runs, and no incorrect body was found in the five exports. There were three safe refusals. These denominators exclude fixture setup, earlier development builds, and separate restart and cancellation tests. A small controlled sample does not demonstrate near-zero false positives on arbitrary content.

## How the independent checks were made

- A separate Swift harness read window bounds from the window server, checked the foreground title and recorded geometry apart from the probe. The system screenshot utility captured the entire test window before injection and again after the scrollbar settled.
- Safari reported position, window size, inner size and scroll offset in the test page title. The viewport was (160,145)–(1050,655) with exclusive lower edges. The two pages ended at DOM offset 640 pt. The sticky element is inside the page. It appeared once, with the overlap starting 96 px below it. The static page used a 1 px top inset. Both first and last overlap bodies matched the independent window captures exactly. Text spans of 47 and 45 lines were checked against the corresponding non-scrolling phase 5 references.
- Preview references use the separate AXToolbar frame and window bounds, plus AXPage origins before and after. The measured travel was 1024, 1792, 2496 and 967 pt respectively. Text-bearing endpoint centers matched the system captures exactly. The outer background, page margins and scrollbar did have cross-capture differences. The two-, three- and four-page exports matched the phase 5 references in all common columns. The adverse geometry ended with a 14 px shift and failed the moving-column check.
- Finder's system capture showed a separator ending at window-relative pixel 160, the sidebar divider at x=385 pt global, and the status area beginning at global y=570 pt. The first row moved from y=140 to −240 pt. IDs 040 and 001 were visible at the respective ends. Before correction the AX viewport included the header at y=107 instead of y=135. The new locator checks a full-width AXHeader against the scrollbar track to 1 pt before adjusting the origin. The corrected runs still showed overlapping filename differences around x=95–483 px. No cropping exception was added.
- Every output was compared with each raw before/after pair inside its reported overlap at the accumulated displacement. Columns outside the body can be transparent after the first frame. Zero viewport edge error does not mean full-width opaque output.

## Lifecycle tests

The reusable ScrollCaptureSession in snaptray_core owns attempt identity, step tickets, cancellation, restart budget and the transition to atomic commit. The probe still owns the platform and PNG adapters. Cancellation during active capture and during the return-to-top wait both exited 1 and preserved the sentinel destination. A new process subsequently captured successfully. Same-process reuse, stale and duplicate results, cancellation versus commit, restart timeout, changing top pixels, destruction with outstanding work, and a late writer attempting to overwrite a new file are covered in Qt tests.

A one-time growth discarded two steps and captured eight new pairs whose common body matched the static control. Repeated growth, return to the previous height and exhaustion of the shared four-step budget all rejected without export. Returning to the top was performed by a separate harness. The capture code never reverses the scroll automatically.

## Release boundary and evidence

The seven configurations are a first-version laboratory matrix, not the full platform denominator. The earlier unagreed weights, Chrome and Electron position gaps, public-page failures, non-Retina hardware and other scroll-bar modes remain open. Keep Safari opt-in, Finder excluded from reliable exports, and Preview limited to validated combinations in testing. Do not treat 5/7 as weighted macOS coverage.

Local artifacts under `build/mac265/phase9/` include `measurements.jsonl`, `matrix-results.json`, `matrix-validation.log`, `matrix.py`, `verify.log`, `cancel2.log`, separate `.top` and `.end` references, `SHA256SUMS`, and the PNGs. The directory includes exploratory runs in addition to the formal CSV. Raw window images can include unrelated sidebar information and must be reviewed before sharing. No captures are tracked by Git.
