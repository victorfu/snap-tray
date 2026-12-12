# macOS scroll probe · adaptive steps and public pages

Follow-up to [#265](https://github.com/victorfu/snap-tray/issues/265) and [phase 5](scroll-probe-macos-2026-12-12.md). Baseline `ad9fad5a` (schema 13), experiment schema 14. Same Mac, macOS 27.2.1, 2×, automatic scrollbars, Safari 27.2, Preview 11.0. Keep the capability disabled.

## What changed

The macOS probe crops the Core Graphics display snapshot before allocating a Qt bitmap for it. The native display snapshot still exists. A region crossing screens is rejected. The new path exposed a color management issue. Qt compared an image with a color profile against an untagged replay, even for identical pixels. The first four attempts that reached this endpoint gate failed (`fixed`, `adaptive`, `four`, `ledgerAlt`). The fix keeps the verified profile on replay and export and rejects a profile change. No pixel or endpoint comparison was removed.

With `--auto-capture --adaptive-step`, ordinary documents can use 128 pt steps when the remaining travel and viewport allow it. A remainder under 32 pt can be combined with a document step. Every request stays within one third of the viewport. AXOutline keeps the 38 pt step. The automatic position, overlap, endpoint and timing checks are unchanged. The estimated distance never authorizes completion.

## Safari

The following are selected live runs starting at a verified top. The 890 × 620 pt viewport and continuous input were held constant except where indicated. Explicit raw frame saving was on. All pages used the opt-in Safari experiment.

| Page | Inputs | Strict p95 | Outcome |
|---|---:|---:|---|
| [RFC 1149](https://www.rfc-editor.org/rfc/rfc1149.html) | 8 | 87 ms | 1780 × 3333 PNG. The last request was 153 pt. |
| [Wikipedia Screenshot](https://en.wikipedia.org/wiki/Screenshot) | 2 | 187 ms | Stopped when AX height changed from 4227 to 4222 pt. The baseline stopped for the same change on step 3. |
| [MDN scrollHeight](https://developer.mozilla.org/en-US/docs/Web/API/Element/scrollHeight) | 71 | 93 ms | Reached fraction 1, rejected moving columns outside the crop. The 64 pt baseline stopped at the 128-input ceiling at fraction 0.9077. |
| [MDN lazy loading guide](https://developer.mozilla.org/en-US/docs/Web/Performance/Guides/Lazy_loading) | 34 | 102 ms | Reached fraction 1, rejected the side crop. This article's subject alone does not prove lazy loading occurred. |
| [W3C Cool URIs](https://www.w3.org/Provider/Style/URI.html) | 43 | 91 ms | Reached fraction 1, rejected the side crop. The 64 pt baseline also rejected after 84 inputs. |

The RFC image matched the raw observations from a second 890 × 730 pt viewport across x=[40,1740) and 3,324 rows at the recorded AX offsets. That second viewport itself failed the column veto with both zero and 1,200 ms intervals. Agreement in the center does not certify the outer edges. Wikipedia and MDN sessions restoring mid-document positions were refused before injection. Subsequent trials explicitly returned the fixture to the top before starting. A separate local IntersectionObserver fixture grew from 4518 to 4800 pt and triggered a stop at input 4.

## Provisional coverage model

There are no agreed usage weights. The following illustrative allocation was recorded before the new desktop runs. Each item is split equally across 1× and 2× with automatic scrollbars. The split is a validation plan, not telemetry.

| Scenario | Points |
|---|---:|
| Safari ordinary / sticky / nested inner / nested outer | 8 / 5 / 4 / 3 |
| Chrome ordinary / sticky / nested inner / nested outer | 8 / 5 / 4 / 3 |
| Preview PDF / Finder list | 10 / 8 |
| Mail / Notes / System Settings | 6 / 6 / 3 |
| VS Code editor / sidebar / Slack | 5 / 2 / 4 |
| Word / Excel | 5 / 4 |
| Terminal / Qt / negative control | 3 / 2 / 2 |
| Total | 100 |

Across the current development series, direct probe evidence covers portions of 17.5 points (2× Safari ordinary, sticky, inner, Preview and Finder). The remaining 82.5 points have no equivalent session validation here. None of the sampled categories has independent four-edge verification to the required 2 pt tolerance across its representative cases. Thus the verified numerator is zero so far, with 17.5 points incomplete and 82.5 unmeasured. The actual platform rate is unknown. Do not apply the 50% or 80% decision rules to the success fraction of this selected sample. Controlled refusals are separate from demonstrated unsupported applications. The earlier clipped Safari sample remains recorded in phase 5.

## Timed controls and retests

For W3C, the 43-step zero-interval run had a changing gray strip at the right edge. Its position tracked the overlay scrollbar. Keeping all checks intact and allowing 1,200 ms between inputs removed that strip's motion votes and yielded a 1780 × 11923 export (`w3Wait`, 72.43 s wall, 119 ms settle p95). At measured AX offsets the central x=[40,1740) matched the original 84-step and 43-step runs across 11,914 rows. This suggests scrollbar interference, but does not demonstrate full edge correctness. The longer interval did not rescue the taller RFC viewport. Neither the default interval nor the crop veto was changed.

The Release Preview trials used `--interval 0` with no raw frame saving. The two-page 890 × 585 pt document was captured three times per configuration, in baseline / crop / adaptive, adaptive / crop / baseline, then crop / adaptive / baseline order. Wall time and maximum resident set size are per-process medians from macOS `time -l`, excluding fixture setup.

| Configuration | Steps | Median wall time | Median peak RSS |
|---|---:|---:|---:|
| Committed executable, 64 pt | 16 | 5.63 s | 401.2 MiB |
| Native crop, 64 pt | 16 | 5.48 s | 258.3 MiB |
| Native crop, adaptive | 8 | 3.27 s | 222.2 MiB |

All three sets matched pixel for pixel across x=[14,1762) and the full 3210 rows. The color profile is now preserved, so byte-for-byte PNG identity was not required. Individual RSS measurements varied. Cropping alone primarily reduced memory. The adaptive policy accounts for most of the latency improvement.

The 960 × 716 four-page run (`large`) took 20 steps and 7.62 s, peak RSS 312.8 MiB. The corresponding phase 5 run took 39 steps and 13.43 s. The 890 × 619 ledger (`rows`) took 14 steps and 5.42 s vs 28 and 8.89 s. Both matched the phase 5 common content columns exactly. Two previously rejected geometries (960 × 642 two-page and 960 × 668 ledger) still rejected moving columns even with combined final inputs of 71 and 79 pt. A short final step alone does not explain the failure.

The local, Git-ignored `build/mac265/phase6/` holds 35 JSON records, 748 inputs, 748 strict settles, 1,028 raw PNGs and 1,042 verified checksums. The totals include exploratory attempts and refusals. See `measurements.jsonl`, `results.log`, `rfc.log`, `w3.log`, `pixels.log`, `web.log` and `SHA256SUMS`. The test harness stopped before capture on a mismatched foreground window. Only verified fixtures were used for comparisons. No live site output was published.
