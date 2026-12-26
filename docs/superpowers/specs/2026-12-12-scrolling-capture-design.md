# Scrolling Capture · first release interaction design

Updated 2026-12-13 for [#265](https://github.com/victorfu/snap-tray/issues/265).
The [earlier interactive prototype](2026-12-12-scrolling-capture.html) remains a reference for theme and preview design.
This design follows the [SnapTray UI guidelines](../../developer/ui-design-guidelines.md).
It supersedes the earlier browser-first proposal for the first release.

## Scope and decisions

The [macOS Debug application](../../developer/validation/scroll-capture.md#macos-debug-application)
uses automatic window attachment. The user never needs to frame a
rectangle, choose a wheel increment or time individual steps. The source
is a native desktop window. No extension, debugger, browser account,
browser settings change or scripting permission is needed. The offline
viewer and HTML demo retain the older manual interaction for reference.
Release remains disabled with `supportsScrollCapture=false`.

## Entry and selection

1. Choose **長截圖（Debug）** in the tray or assign a shortcut through
   Settings → Hotkeys → Capture. If macOS screen recording or
   Accessibility access is missing, explain it and offer System Settings.
2. Hover to highlight a window. Click inside the intended article or
   conversation to start downward from the current position. Shift-click
   to capture upward from a conversation's bottom. The browser remains
   at the final position. Never automatically reverse direction.
3. Resolve the innermost accessible scrolling element at the click point.
   Stay attached to this window and element. If the target cannot be
   confirmed, offer re-selection or cancellation. Never silently redirect
   input to a different pane. The output is the scrolling body with
   reserved frame and scrollbar margins, not a screenshot of the entire
   window frame.

## Capture toolbar

Use the shared glass controls and inherited app appearance. Keep the
toolbar outside the measured viewport while frames are captured. If
there is insufficient space, ask the user to shrink the source window.
Keep Cancel available while resolving, capturing and verifying.

| State | What the user sees | Behavior |
|---|---|---|
| Attaching | 正在辨識捲動區域 | Wait for a confirmed target before any scroll |
| Arming | 準備中，請稍候 | Establish a stable first frame |
| Capturing | Direction, accepted height and thumbnail | One input per verified step. Enable 提前完成 after the first successful join |
| Finishing | 正在核對畫面 or 正在核對末幀 | Drain the pending step and recheck before preview |
| Stopped early | Preview with the cause and the edge where it stopped | Judge a rejected step once more. Then deliver only the joins that passed every check |
| Rejected | Cause and 重新選取 | No verified join. No delivery or fallback to unverified pixels |

When native position is unknown, a stationary response can stop input
but cannot prove the boundary. Always label the result a **片段**.
Use attempt identity to ignore stale callbacks. The upward result must
read top to bottom. Crop and annotation below are still design goals.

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

## Historical HTML review checklist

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
