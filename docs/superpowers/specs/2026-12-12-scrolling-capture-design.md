# Scrolling Capture · browser-first design proposal

Draft for [#265](https://github.com/victorfu/snap-tray/issues/265). Review alongside the [interactive Traditional Chinese prototype](2026-12-12-scrolling-capture.html) and [UI guidelines](../../developer/ui-design-guidelines.md). Open the prototype locally in a browser. It simulates interaction only. No product command, permission, clipboard operation, file write or capability is enabled by this draft.

## Decision

Start with reading and sharing a browser article, help page or documentation pane. Prioritize Chrome and Safari. Keep Preview as a regression control. Defer Finder and other desktop apps. Never advertise support based on the browser name alone. Determine the available operation from evidence for this window and scroll level.

| Capability at the pointer | What the user sees | Allowed outcome |
|---|---|---|
| Single stable area, absolute position and verified top | 整頁擷取 · 從頂端開始 | Full preview only after bottom, continuity and final frame checks |
| Same evidence, away from the top | 請先回到網頁頂端 | Wait for the user to return, then check again |
| Independently measurable movement, no trustworthy endpoints | 只擷取片段 · 未確認頁尾 | Explicit segment only. Never silently downgrade a whole-page request |
| Missing tree, ambiguous target, denied permission | Reason and next safe action | No wheel input, export, history entry or clipboard change |

The current macOS Safari experiment is a candidate for the first two rows. Chrome's character ranges and visible blocks are segment experiments. A segment may contain every line of a test fixture and still lack endpoint proof. The controlled Chrome observer demonstrates the first two rows only in a disposable test browser. Keep that capability out of ordinary Chrome until independent evidence exists for the active tab.

## Entry and target selection

1. Proposed menu item **Scrolling Capture / 長截圖**, below Full Screen Capture in `MainApplication`. Offer an unassigned shortcut through `HotkeyManager`. Reuse the existing capture, delayed-capture, recording and Screen Canvas exclusion checks. No default shortcut collision.
2. Restore the previously active browser. Hit-test the live page under the pointer. Outline the chosen scroll area in violet with a textual label such as “Safari · 網頁正文” or “Chrome · 內層清單”. Dim only the area outside. No arbitrary rectangle or forced browser relaunch.
3. Pointer movement updates the candidate. Click locks the target without following a page link. When the OS actually exposes multiple levels, show a labeled level picker and ↑/↓ controls. Never switch to an outer page because the inner candidate failed. Tab traverses actions. Enter confirms the focused action. Escape backs out before input.
4. Show the operation and expected effect before Start. Explain that the page will move and stay at the final position. Give explicit permission guidance only for a genuinely missing permission. If Chrome's tree is pending, use a bounded check and offer **重新偵測** or **區域截圖**. Do not instruct users to install an extension or change launch flags by default.

## During capture

Use the existing toolbar surface, `SemanticTokens`, `ComponentTokens` and glass helpers. Keep a labeled Cancel action visible, with a minimum 36 pt hit area and visible keyboard focus. Dock outside the target on the same screen. If there is no space, require tested capture exclusion or fall back to tray status and a session-only escape shortcut. Do not render a floating control over content that could capture it. Never steal browser focus to refresh progress.

- **整頁** shows scroll position only when independently corroborated. Label 100% as “正在核對接縫與末幀” until validation finishes.
- **片段** shows captured steps or verified height without a percentage. Offer “結束並檢查片段” only after one valid pair. This is a future UI contract. The current CLI uses a fixed repeat budget. Cancel always discards pending output.
- **頁面高度改變** ends the current attempt. When identity and progress qualify, discard its frames, show a ten-second return-to-top prompt and allow one restart sharing the remaining budget. No reverse wheel injection. Reversion, second change, timeout or a different document ends the session without an image.
- **中斷** on target change, moving content outside the crop, uncertain overlap, budget exhaustion or missing position. Name the reason. Offer a new selection or an ordinary screenshot. Never present partial pixels from a rejected attempt as a successful segment.
- **取消** remains available through verification and encoding. A commit already claimed by the writer must finish consistently. Ignore stale callbacks. Restore focus and cursor where the system permits.

## Review and delivery

Open a solid, resizable preview with a fit-width view, zoom, vertical scrollbar and jump-to-top/bottom actions. Keep a small overview rail for long documents. Keep the scope label visible even when zoomed. A segment uses “未確認頁尾” in the title and “複製片段 / 儲存片段” in the primary actions. Use the existing Copy, Save, Pin order and history policy. Do not automatically publish, save raw pairs or copy on entering preview. Cancel before delivery leaves the previous clipboard and file untouched. Explain save errors and keep the verified result available for retry.

## Implementation sequence

1. Introduce a browser target view model and a result type carrying scope, progress availability, endpoint evidence and a localized failure code. Adapt `ScrollCaptureSession` with attempt tickets. Separate verification from PNG publication so preview can precede delivery.
2. Build a developer-only chooser and capture HUD. Verify pointer routing, correct level, session-only shortcuts, exclusion from captured frames, screen edges and cancellation. No production menu while `supportsScrollCapture=false`.
3. Add review and delivery adapters to the existing clipboard, file, pin and library boundaries. Ensure the long image can be inspected without allocating another full-resolution copy for a thumbnail.
4. Require independent browser acceptance for ordinary pages, sticky headers, nested panes, slow content and zoom. Include both cold and warm Chrome, keyboard-only use, 1×/2×, light/dark and long translations. Keep unsupported cases and unknown weights visible under #265.

## Prototype review script

Use the scenario picker to test whole page, segment, cold Chrome, mid-page entry, changed height, wrong layer and permissions. Try Escape during capture, switch scenarios mid-run, wait out the restart prompt, and compare the two result labels. The scenario picker and simulated authorization/return controls belong only to the review harness. Native target picking, overlay exclusion, actual page movement, the overview rail and delivery are outside this prototype.

## Prototype review · 2026-12-12

Use the [interactive prototype](2026-12-12-scrolling-capture.html) as the
review baseline. Compare its simulated outcomes with the [measured cases](../../developer/validation/scroll-capture.md#controlled-chrome-observer).

| Priority | Reproduction and risk | Review decision |
|---|---|---|
| P0 | Choose Chrome · 末端驗證失敗. Reaching the bottom can look like success even when the last read disappears. | Switch directly to checking, then block delivery. Offer another selection or a region capture. Never downgrade automatically. |
| P0 | Choose Chrome · 已驗證片段 and start partway down. The earlier demo jumped to the title and rebuilt an arbitrary number of paragraphs. | Preserve the starting position and clip the simulated preview to the observed range. Label copy, save and pin as segment actions. |
| P1 | Scroll the preview article before starting a full attempt. A silent jump to the top hides the effect of Start. | Require an explicit return to the top. Only the experimental scenario describes browser-provided geometry. |
| P1 | Compare the two successful previews. Reviewers still need to see how much of a real page was cropped. | Before product UI, test a retained-area preview with actual images, zoom and top/bottom navigation. Withhold full-page claims when margins fail acceptance. |

Playwright exercised all nine scenarios, including the assisted result and
lost endpoint at 390 × 750, the single restart, re-detection and Escape.
The failure screen exposed no copy, save or pin action. This is a flow review.
Native focus, overlay exclusion, assistive technology and human recognition
of the two scopes still require separate evaluation.

## Review decisions · 2026-12-13

The prototype is the baseline for the capture toolbar and review controls.
Keep the toolbar below the selected area with status on the left, actions
on the right and a wrapped action row on narrow screens. During checks,
show **驗證中** and Cancel. Remove progress before offering delivery.
For an assisted page, disclose the final scroll position before Start
and call out transparent margins in the preview. Do not imply that every
Chrome tab can provide the independent position evidence.

The preview keeps the scope badge visible while scrolling. Use **頂端** and
**底端** for quick inspection. **符合寬度** resets horizontal displacement.
Zoom runs from 100% of fitted width to 300% in 25% steps and preserves the
vertical scroll fraction. In the 390 × 750 walkthrough, a segment retained
its warning at 125% and at the bottom, then returned to 100%. All nine
scenarios ran in Playwright. This HTML demo still uses simulated content.
Native overlay exclusion, actual-image scaling, the overview rail and
human usability testing remain open before production.

## Developer review scope after the Stable trials

Proceed with interaction design against the four [independently checked
images](../../developer/validation/scroll-capture.md#visible-viewport-review).
Keep the existing interactive prototype as the baseline. Start with an
offline viewer and simulated session states. Production capture and
delivery stay disabled. A PNG alone cannot establish completion.

- Before Start, distinguish a visible scroll from a debugger-assisted capture.
  The visible path requires the top, moves the page and leaves it at the
  stopping position. Make the choice explicit. Do not silently request
  debugger access or network preloading.
- Use the 10–38 second measured cases to test button placement, progress
  and second-click cancellation. Show verified progress only, with a
  separate final check. Do not promise time remaining from one run.
- Rehearse SQLite's fractional bottom, changed sticky content and an
  interrupted session. Show the failure and recovery action without a
  deliverable partial image. Preserve the distinction between a
  deliberate segment and an unsuccessful whole-page attempt.
- Compare fit-width and zoomed views at the first line, seams and last
  line. Record keyboard navigation and focus recovery separately.
