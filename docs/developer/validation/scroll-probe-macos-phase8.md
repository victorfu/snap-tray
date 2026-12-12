# macOS scroll probe · restart and Chromium diagnostics

[Issue #265](https://github.com/victorfu/snap-tray/issues/265), following [phase 7](scroll-probe-macos-phase7.md). macOS 27.2.1, 2×, automatic overlay scrollbars. The two experiments remain developer-only. No platform capability is enabled.

## Restart after a height change

A controlled Safari page initially had 52 numbered lines, 1248 pt high. Scrolling past 150 pt appended eight lines. The default mode rejected the second input. With `--restart-at-top`, the probe stopped after two inputs and discarded that stream. An external test driver returned the verified test page to the top in response to the prompt. The probe itself did not scroll back.

The updated run (`positive`) verified the same foreground AX target, AXWebArea and URL, retained the new 1440 pt height, and confirmed identical top pixels before fresh input. The second attempt started at offset 0 and reached 930 pt in eight steps with strict p95 75 ms. These eight variable steps do not constitute a ten-step qualification. The 1780 × 2875 output matched the independently captured static 60-line control over all common columns x=[15,1762). There were 4530 differences outside those columns. All accepted overlaps matched their measured offsets and nearest-line OCR matched 001–060 in order.

| Case | Observation | Output |
|---|---|---|
| rollback | At top the same page shrank from 1440 to 1248 pt | rejected before retry |
| repeat | The new attempt also grew, to 68 lines | rejected, no third attempt |
| ceiling | Four-input limit, two inputs used before restart | stopped after two more |
| swap | A same-height navigation changed the document while waiting | rejected, identity check false |
| timed | No external return during the ten-second window | rejected |
| wikiFinal | [Wikipedia Screenshot](https://en.wikipedia.org/wiki/Screenshot), 890 × 620 pt. The same document returned from 4222 to 4227 pt at offset zero | rejected before retry |

A one-time append can therefore be handled on a cooperating page. A layout that depends on scroll position still cannot be captured reliably. The original failed sequence is never spliced into the retry. No capture evidence establishes stability on arbitrary dynamic pages.

## Why the Chromium probes lack absolute position

Two test files were opened in Chrome 158 and VS Code 1.145.2. Plain launches and the existing manual accessibility boost exposed a scroll area with zero children and no vertical scrollbar under the test point. Chrome returned AX error −25205 (attribute unsupported). Code returned success without exposing a useful document at that point after two seconds. The previous manual attribute was restored. The enhanced interface was not enabled.

Separate temporary profiles launched with renderer accessibility forced exposed an AXWebArea in both apps. This separates tree visibility from geometry quality. Chrome's 960 × 633 pt web area and Code's 1200 × 800 pt web area stayed fixed at viewport size. Neither yielded a scrollbar fraction or absolute offset. The initial Code hit was inside onboarding UI. The later editor sample was taken only after the editor group was visible. No private text or images were saved for either app.

- In Chrome, a single large text node changed from y=150, height 630 to y=147, height 633 after 192 pt of travel. Clipping makes that origin unusable.
- With 200 separate paragraphs, a retained 19 pt text node moved from y=446 to y=254 over three 64 pt inputs. The image independently moved 3 × 128 px. A first probe measured 128, 0 and 256 px at visual settle. The final four-input run measured 128, 0, 0 and 128 px immediately. The two delayed AX samples reached 128 px at 383 and 479 ms after dispatch. These are relative movement observations only.
- The Code editor hit was a group, without a usable static-text anchor. Four inputs of 64 pt each produced visual shifts of 160 px, demonstrating why the requested amount alone cannot establish the actual shift.

Do not promote the anchor to an offset. Unknown endpoints, clipping and virtualization are unresolved. The next useful evidence would be independently verified document start and end signals across multiple layouts.

## Local evidence

The Git-ignored `build/mac265/phase8/` contains `measurements.jsonl`, `positive.png`, `stable.png`, raw Safari pairs, `identity.log`, `validation.log`, `results.log`, geometry traces, and Debug/Release test logs. The manifest includes exploratory binaries and repeated trials. The final Chromium diagnostic adds delayed samples without changing the Safari path. Temporary app profiles are not part of the report or intended for sharing.
