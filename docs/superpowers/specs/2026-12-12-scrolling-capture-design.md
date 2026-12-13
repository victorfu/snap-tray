# Scrolling Capture · first release interaction design

Updated 2026-12-13 for [#265](https://github.com/victorfu/snap-tray/issues/265).
[Open the interactive prototype](2026-12-12-scrolling-capture.html) locally.
This design follows the [SnapTray UI guidelines](../../developer/ui-design-guidelines.md).
It supersedes the earlier browser-first proposal for the first release.

## Scope and decisions

Start with **手動捲動** in a selected region of a desktop application.
The user chooses the starting position, scrolls down and decides where
to finish. The intended output is the verified range. This flow requires
no browser extension, browser settings changes, browser account, tab
connection or debugger permission. Browser research stays separate.

The [technical acceptance record](../../developer/validation/scroll-capture.md)
documents how the four reference images were obtained. These images are
useful for design review. They do not establish that a native manual
capture engine works in the corresponding applications. Keep
`supportsScrollCapture=false`. The [standalone QML review tool](../../developer/validation/scroll-capture.md#offline-qml-review)
implements offline selection, manual replay, cancellation, original-image
and segment preview, overview navigation, zoom and appearance changes.
Its toolbar is docked inside the developer window. The HTML scenarios
below still cover proposed states beyond the native review tool.
The [macOS Debug application](../../developer/validation/scroll-capture.md#macos-debug-application)
has a separate live manual picker, toolbar, segment preview, copy, save
and pin actions. It does not enable automatic capture or whole-page
status. The product Release build remains disabled.

| Available evidence | Presentation | Completion |
|---|---|---|
| User-selected rectangle, independent downward motion and exact joins | 手動捲動 · 開始擷取 | 完成 checks the range. Preview says 片段 · 未確認首尾 |
| Reliable native target, verified top and supported automatic input | Offer 自動捲動 as an explicit choice | Only corroborated bottom, all seams and a fresh endpoint can unlock a whole-page result |
| No reliable automatic bounds | 手動框選 or 區域截圖 | No automatic input |
| Lost target, wrong direction, inconsistent pixels or limits reached | Stop and explain the cause | No delivery, history entry or silent conversion to a segment |

An exhausted viewport, identical frames or elapsed time never prove a
page boundary. Manual capture keeps its scope even when the user scrolls
all the way down. Never infer support from the application name.

## Entry and selection

1. Place **長截圖** after Full Screen Capture in the tray menu. Propose an
   unassigned action through `HotkeyManager`. Settings handles duplicate,
   reserved or unavailable shortcuts. Restore the previous foreground
   application. Reuse existing mutual exclusion with capture, delayed
   capture, recording and Screen Canvas. Do not add recording controls.
2. Outline the detected scrollable content under the pointer. Use a
   high-contrast double edge, violet accent, layer name and dimensions.
   Dim only the outside. One click locks the region without activating
   a link. If detection fails, allow a drag from any corner. Exclude
   static navigation and sidebars where practicable. Show a precise
   reason if the rectangle is too small.
3. Offer **切換層級** only for independently identified candidates.
   Keep the selected inner area locked. Never redirect input to its
   parent. Re-selection clears the previous outline and measurements.
   A custom rectangle always starts in manual mode.
4. Explain missing OS permissions before capture. Screen recording is
   needed to read screen pixels on macOS. Request Accessibility only for
   operations that need it. If native auto input is unavailable, offer
   manual selection without requiring that additional grant. Return from
   settings to a fresh preflight. Never assume authorization succeeded.
5. Show where capture will start and whether the source will move.
   Manual starts at the current position. Auto requires a verified top.
   Offer a manual alternative or wait for a confirmed return to the top.
   No automatic reverse scroll or forced restoration.

## Capture toolbar

Place the floating toolbar below the selected area on the same display.
Try above and then the sides if necessary. Keep the preview strip outside
the crop. If neither fits, require tested capture exclusion or use tray
status with a session-only cancel action. A control visible in an output
frame blocks acceptance. Never move focus away from the application to
announce progress.

| State | Information | Actions |
|---|---|---|
| Ready | Mode, target, initial selected size | 取消 · 重新選取 · 開始擷取 |
| Waiting | 請在選取範圍內向下捲動 | Cancel. Finish disabled until one accepted pair |
| Manual | Verified height in physical px and growing thumbnail, no percentage | Cancel or Finish |
| Automatic | Corroborated scroll position, warning that focus must stay put | Cancel |
| Checking | 正在核對接縫與末幀, no completion actions | Cancel through verification |
| Rejected | Reason, discarded attempt, next safe action | Re-select, ordinary capture or exit |

Keep the running height monotonic. Repeated stationary frames add no
height. When a new frame is uncertain, hold the last confirmed thumbnail.
Check position, scale, direction, uniqueness, overlap, budget and final
pixels before offering a result. Use `ScrollCaptureSession` attempt
identity to suppress stale callbacks. Cancel discards pending frames
and must not publish an image. Once a writer owns an atomic commit,
report its actual outcome.

The prototype's **向下捲動** is a keyboard and mouse demonstration aid.
It advances only the sample article. The displayed dimensions simulate
a 2× viewport. Simulated motion is not an estimator or a new acceptance
threshold. The product must derive preview pixels and height exclusively
from the capture engine.

## Preview, editing and delivery

Use a solid resizable window. Keep a persistent scope badge, a central
scrollable image and a narrow right-hand overview. Drag or click the
overview to move the viewport. Its outline reflects both axes. Use
**頂端**, **底端**, **符合寬度** and ±25% zoom steps from 100% of fit to
300%. Preserve vertical position on zoom and reset horizontal displacement
on fit. Keep original image colors and aspect ratio. Use a bounded
thumbnail in the native viewer, without a second full-size allocation.

- Show exactly the captured crop, including a start partway down.
  Top and bottom trimming is non-destructive until Apply. Cancel
  restores the original range. A shortened full result becomes a segment.
- Reuse the existing annotation editor for the current image and crop.
  Preserve the review session on cancellation or handoff failure.
- Keep Close separate from Crop and Annotate. Group Pin, Save and Copy
  at the trailing edge with Copy as the single primary action. Keep
  **複製片段**, **儲存片段** and **釘選片段** explicit for partial images.
  Confirm discarding an unsaved result. A failed save preserves the
  preview and offers another destination.
- Do not write, pin, copy or add history on entry to preview. Reuse
  existing delivery and history policy only after explicit user intent.
  Real sample files in the prototype are strictly read-only.

## Appearance and layout

| Role | Light | Dark |
|---|---|---|
| Workspace | Near-white gray | Charcoal |
| Main preview | White with a pale neutral image well | Elevated charcoal with a darker well |
| Capture controls | Frosted light surface | Frosted dark surface |
| Text and separators | Dark ink and subtle gray rules | Off-white text and light gray hierarchy |
| Accent | Violet primary, darker active text | Violet primary, lavender active text |
| Error | Dark red heading and written reason | Light red heading and written reason |

**系統** follows the live OS preference. **淺色** and **深色** override it
for the design session. Switching appearances changes only the controls,
chrome, background, dialogs, focus and overview frame. Never invert or
retint the source, preview, thumbnail or export. Do not restart an
attempt or change its crop, progress, zoom, focus target or scroll
position. The appearance and scenario selectors are review controls.
Native surfaces inherit SnapTray's existing theme settings.

Use `SemanticTokens`, `ComponentTokens`, `GlassRenderer` and shared toolbar
helpers in QML. Follow the existing #6C5CE7 violet accent. Preserve the
theme-independent dimming treatment for desktop selection. Use solid
fallbacks for reduced transparency. The offline CSS approximates these
tokens and embeds existing repository icons unchanged.

Keep a minimum 36 pt target and 42 pt primary controls. At narrow widths
put the status before actions and wrap action groups. Keep the overview
and scope label visible. Never shrink or stretch source pixels to force
a layout. A source area resize during capture invalidates the attempt.
A resize in review only refits the viewer.

Tab follows visual order, Enter activates focused controls, Escape
dismisses the innermost dialog first, then cancels or requests close.
Keep keyboard focus visible, support ordinary keyboard scrolling and
Home/End in review. Use text as well as color for scope, errors and
progress. In production, announce state transitions without repeatedly
reading every pixel update or stealing source focus.

## Interactive review checklist

The offline HTML opens directly without a server or package install.
The twelve scenarios and theme controls reset no system preferences.

| Scenario | Try | Expected |
|---|---|---|
| 手動捲動 | Start, wheel down, Finish | Progress by height, checked segment |
| 選單與快捷鍵 | Set a test chord, activate it, drag a box | Lock selection without opening the content |
| 可自動捲動 | Start auto, then repeat manually | Only auto can reach the simulated whole-page state |
| 從中段開始 | Finish after a short scroll | No jump to the article title |
| 內外層選取 | Switch layers | Name and selection change together |
| 缺少螢幕錄製權限 | Open the permission explanation and recheck | Selection only after simulated grant |
| 缺少輔助使用權限 | Choose manual | No automatic scroll permission needed |
| 無法辨識區域 | Draw a rectangle or choose region capture | Revert to a known user-selected scope |
| 捲動過快 | Scroll once | No output. Re-select and retry slowly |
| 內容改變 | Scroll once | Stop and discard the old attempt |
| 末幀不符 | Finish, then wait for checking | No copy, save or pin |
| 儲存失敗 | Save a segment and retry | Same preview survives the error |

Use **開啟驗證長圖** with the original `article.png`, `rfc.png`,
`w3.png` or `debian.png` from local `build/mac265/phase15/checked/`.
The file chooser matches SHA-256 against the four independently checked
outputs. A renamed valid file works. An unknown, altered or oversized
file does not replace the view. The prototype reads selected files only
in memory. No screenshots or user paths are bundled.

The scenario picker, sample article, test shortcut, automatic steps,
permission changes, annotation handoff and output confirmations are
simulated. Real desktop picking, capture exclusion, global shortcuts,
screen-reader behavior, high-DPI multi-monitor placement and human
usability remain native validation work. This design review does not
change the technical acceptance decision.
