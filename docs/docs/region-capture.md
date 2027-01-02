---
last_modified_at: 2026-12-26
layout: docs
title: Region Capture
seo_title: "SnapTray Region Capture: Precise Screenshots and Magnifier"
description: Precision region selection with magnifier, window detection, and quick export actions.
permalink: /docs/region-capture/
lang: en
route_key: docs_region_capture
doc_group: capture
doc_order: 1
---

## Start capture

Press `F2` (default) to enter Region Capture. The cursor switches to a short crosshair with an open center so you can see the pixel you are aiming at. The cursor companion is off by default.

To enable Smart Focus, choose Settings → Capture → Cursor companion → Smart Focus. A soft spotlight follows the cursor. Pause over a button or card to preview the area at its original brightness. The highlight stays in place while the pointer moves within the visible target. Scroll up to focus a smaller item under the pointer, or down to include a larger area, up to the entire screen. Click to select the highlighted area, or drag from any point to draw a custom region.

For pixel zoom and color sampling, choose Magnifier in Settings → Capture → Cursor companion. Rulers, Beaver and Off are also available.

## Full screen capture

Use `Full Screen Capture` from the tray menu, or bind it in Settings > Hotkeys, to capture the screen under the cursor without selecting a region. The output keeps the screen's native resolution on every monitor, including fractional scaling such as 125% or 150%. SnapTray's own windows, such as pins and notifications, are left out of the capture.

Choose what happens next in Settings > Capture > `After full screen capture`:

- `Copy to clipboard` (default)
- `Save to file`, using your Saving settings
- `Open editor`, which opens the capture with the whole screen selected so you can annotate before copying or saving

Captures are added to the [Library](#library).

## Delayed capture

Use `Delayed Capture` from the tray menu and pick `3 seconds`, `5 seconds`, or `10 seconds` to capture UI that disappears as soon as you press a key, such as hover states, dropdown menus, context menus, and tooltips. A small countdown pill appears at the top of the screen. It is click-through, so you can open the menu or hover the control you want while it counts down.

When the countdown ends, SnapTray hides the pill, freezes the screen under the cursor, and opens Region Capture on that frozen frame. From there the flow is the same as a normal region capture, and the countdown pill never appears in the result.

If you know the area in advance, select it in Region Capture and click the **Delayed Capture** timer on the toolbar before annotating. Choose 3, 5, or 10 seconds. The selector disappears during the countdown, then reopens with a fresh image and the same selection on the original display. You can adjust the selection, annotate, or export as usual. The timer is unavailable while editing annotations or reviewing a saved screenshot.

- The tray remembers the last delay you picked. Bind `Delayed Capture` in Settings > Hotkeys to start a countdown with that delay from the keyboard.
- To cancel, choose `Cancel Delayed Capture` from the tray menu or press the `Delayed Capture` hotkey again. Starting another capture during the countdown is ignored.

## Selection behavior

### Precision targeting

- Magnifier mode provides pixel-level feedback
- Smart Focus combines rectangular image boundaries with available system control and window bounds. Faint borders, text and photos may not yield a separate target. The spotlight and outline disappear after selection and are excluded from the screenshot.
- Rulers along the top and left screen edges mark the cursor position and the selection range in pixels
- Width and height are shown near the selection
- Hold `Shift` to constrain aspect ratio

### Snap a resized edge to image content

After making a single selection, drag an edge or corner handle and hold `Alt` (`Option` on macOS) to align it with a nearby horizontal or vertical image boundary. You can instead hold plain `S` (without Ctrl/Cmd/Shift) **after starting the handle drag**, including when a Linux window manager reserves Alt-drag. A short accent line marks each successful snap. Releasing the key restores the raw drag position immediately, even without moving the pointer; releasing the mouse commits the current position. `Esc` during a live single-selection resize restores the selection from before the drag.

Snapping looks for sustained contrast along the selected side. It does not recognize whole objects, and short lines, low-contrast borders or photo textures may not give the intended result. It is disabled for initial selection, whole-selection moves, history editing and locked aspect ratios. Arrow-key adjustments keep their existing behavior.

Only boundaries that the final screenshot crop can represent are eligible. At fractional scaling or Retina resolution, some physical pixel boundaries cannot be represented by the integer selection rectangle and are skipped. If analysis exceeds its budget, that update uses ordinary dragging. Guides are never included in saved, copied or history images.

### Window-aware selection

When window detection is available, SnapTray can detect the window under the cursor so you can select it with one click.

On Windows, press `F6` before starting a selection to cycle through **UI element**, **Window**, **Manual**, and **Automatic**. In UI element mode, pause over a control to refine the outline. If the app provides no usable control bounds, the cached outline remains. Manual mode turns off automatic outlines. Each new capture starts in Automatic mode with your usual cursor companion. Holding `Alt` while resizing still controls edge snapping.

### Cancel and retry

Right-click cancels the current selection. During a live single-selection handle drag, `Esc` cancels only the resize and restores the pre-drag rectangle, even without Alt/Option or S held. In Quick Pin, releasing the mouse after this cancellation does not create a pin. Outside this gesture, including history replay, Esc retains the normal capture cancellation behavior.

## Beautify a selection

After selecting an area, choose **Beautify** on the toolbar or in **More**. The quick strip lets you choose a style, change the background, adjust padding and corners, and toggle the shadow. Choose another annotation tool to keep drawing over the framed preview. The filled wand stays on while the second row switches to that tool. Choose the wand again to return to the quick strip, or use **×** on the strip to turn the effect off.

The frame fits the available display area. Its size label describes the output and preview scale. Your original selection is unchanged. **Copy**, **Save** and **Pin** include the frame.

Choose **Customize** to compare the original, undo appearance changes, adjust the background and alignment, or manage saved styles. **Done** applies the changes to the selection. **Esc** returns to the previous look after any open menus or dialogs have closed. Selecting a toolbar tool in the editor applies the look and returns to the capture for that action.

A pin made from a framed selection retains the frame separately. For a cutout, mosaic or rounded source crop, SnapTray combines the foreground and its annotations to keep hidden pixels out of the pin. The frame remains adjustable.

## Remove the background on macOS 14 or later

After selecting a fresh capture, choose **Remove Background** on the toolbar or in **More**. Processing runs locally. Press `Esc` once while the spinner is visible to cancel. A checkerboard shows transparent areas when processing finishes. Choose the same button again to restore the original background. The next capture starts with removal off.

- While processing, drawing, undo, redo and output are unavailable. Once the subject appears you can annotate, round the corners, pin, copy, save or send the result.
- Turn removal off before moving or resizing the selection, changing displays, browsing history or using Delayed Capture. Right-click to clear the selection and discard the mask.
- Mosaic and removal cannot be combined here. To use both, pin the original capture and remove its background in Pin Window. OCR, QR Code Scan, Select Text in Image and Marker’s Snap to text still read the original capture as before. Background removal is a visual effect and should not be used to redact sensitive information.
- PNG preserves transparency. JPEG and BMP fill transparent areas with the export background.
- **Library saves only the finished picture.** You can pin it with Return or a double-click, but you cannot reopen its annotations for editing. Removal is unavailable when editing a history item.

## Suggested actions

Use **Settings → Capture → Toolbar** to choose which tools appear. Hiding Recognize Text or QR Code Scan also removes its suggestions from the menu and `Shift+F10`. Hiding both Recognize Text and Select Text in Image stops background text scans. Hiding QR Code Scan stops background barcode scans. Quick OCR, Quick Pin and Marker’s Snap to text remain available.


After you finish a selection, leave the toolbar visible for a moment. SnapTray
checks the selected image locally for barcodes and, on Windows and macOS,
text. The toolbar stays usable while recognition runs.

A dot on **OCR** or **QR Code** means there are suggestions. Right-click
either marked button to copy text, an email address, a link, a barcode value
or a detected table as tab-separated cells. Choose **Open** to visit an
HTTP or HTTPS link. Recognition alone never opens a link or writes to the
clipboard. Left-click still runs the usual tool.

Changing the selection or its annotations clears old suggestions. Recognition
uses the image with annotations applied. A blur or mosaic may still leave
readable characters. Use an opaque fill when you need to cover text.

## Select text in an image

On Windows and macOS with OCR available, choose **Select Text in Image**
on the capture or pin toolbar. Click a word or drag in either direction
across lines. Right-to-left lines, such as Arabic or Hebrew, keep their
reading order. Where the system only provides a text block, SnapTray selects
the whole block. `Ctrl/Cmd` + `A` selects all recognized text.

Use **Copy** or `Ctrl/Cmd` + `C` to copy the selected text. A notice shows
how many characters were copied. While this tool is active, **Copy** copies
only the selected text and keeps the capture open.
With nothing selected it shows **Select text to copy** instead of copying the
screenshot.

If recognition finds no text, the tool closes and shows **No selectable text
found**. If OCR fails, for example when a Windows OCR language pack is
missing, it shows **Failed to process selected region** instead.

Press `Esc`, click outside the selection, or click **Select Text in Image** or
your previous tool to resume that tool. While selecting text, Delete,
Backspace and arrow keys leave existing annotations in place.
Highlights stay out of saved images.
Choose **OCR** to use the full OCR workflow, including the editor when enabled.

## Quick OCR

On Windows and macOS, assign **Quick OCR** under **Settings → Hotkeys → Capture**.
There is no default shortcut. Invoke it and drag around the text. Release to
recognize the selection without opening the annotation toolbar. Press `Esc`
to cancel while recognition is running.

A single click works too. Clicking a highlighted window recognizes that whole
window. Clicking where no window is detected recognizes the whole screen. If
you wait a moment before selecting, a short hint names what the release will
do.

Quick OCR uses your OCR languages and the **After OCR Recognition** setting.
With **Copy text directly to clipboard**, you return to your desktop and a
message shows the character count. If recognition fails or finds no text, an
error message appears and the clipboard stays unchanged. With **Show editor
to review and edit text**, you can review the result or retry vertical text
before copying.

The shortcut is not offered when OCR is unavailable, for example on Windows
without an OCR language pack. A shortcut you assigned earlier stays listed so
you can clear it, and pressing it shows that OCR is unavailable.

## Post-selection actions

After the selection is complete, the toolbar supports:

- Annotation + edit tools (Arrow/Pencil/Marker/Shape/Text/Mosaic/Step Badge/Emoji/Eraser)
- `OCR` and `Select Text in Image` (macOS/Windows only; hidden on Linux beta), and `QR Code Scan`
- `Pin`, `Save`, and `Copy`

Press `Tab` to visit the tool options, toolbar and region controls, then return to the selection. Hidden groups are skipped. On the rounded corners button, press `Space` to enable it, then `Up` or `Down` to adjust the radius. `Shift+Tab` reverses the order. Use the left and right arrows within each group, `Home` or `End` to jump to an edge and `Enter` or `Space` to activate a button. On the stroke width control, press `Up` or `Down` to adjust the width. `Esc` returns to the selection.

When OCR is set to show the editor, the result window also offers **Retry as Vertical Text** for one column of upright Chinese or Japanese characters read top to bottom. The window opens even when OCR finds no text, because that often happens with vertical text. SnapTray lays the characters out in one row and recognizes them again. **Show Original** brings back the first result, with any edits you made to it. A selection that is not a single vertical column, such as horizontal text, a list, code or several columns, is not retried, and the first result stays. The retry gives text only, so **Copy as TSV** is off while its result is shown. The same window opens from a pin's OCR.

### Choose a copy format

Set OCR to open the editor, then choose **Copy format** in the result window.
The same editor opens from Quick OCR, a regular capture or a pin. You can
copy the plain text immediately. Additional formats appear when the layout
analysis finishes. Changing formats reuses the recognized text.

| Format | What you get |
| --- | --- |
| Plain text | The recognized text or your edits |
| Preserve layout | Spaces and blank lines estimated from the positions of the text |
| Code with indentation | Editable lines with estimated leading spaces. Check indentation before using the code |
| Excel (TSV) | Tab-separated columns, including empty cells. **Copy as TSV** is also available directly |
| Markdown table | A table using the first row as headers, with vertical bars escaped |
| HTML table | Rich table data with the tab-separated preview as a plain-text fallback |
| HTML text | Preformatted rich text with the editor contents as a plain-text fallback |

Table previews are read-only. Switch to **Plain text** to edit. After you
edit, the editor keeps your changes and hides formats that depend on the
original coordinates. Undo your edits to use those formats again. Vertical
retry results support plain text and HTML text only.

## Useful shortcuts

| Action | Shortcut |
|---|---|
| Start Region Capture | `F2` |
| Choose a smaller or larger Smart Focus target before selecting | Scroll up or down |
| Copy the color under Magnifier before selecting | `C` |
| Switch that color code between HEX and RGB | `Shift` |
| Constrain ratio | Hold `Shift` |
| Pick a color from the screenshot (after selecting a region) | `I` |
| Restore pre-drag selection during a live single-selection resize; otherwise normal cancellation | `Esc` |

## Library

**Library** in the tray menu opens one window for what SnapTray keeps: the screenshots in its history and the recordings kept as editable projects.

- The top tabs show counts for **All Captures**, **Screenshots** and **Recordings**. In Screenshots, use **Smart Folders** to filter by Last 7 Days, Large Files or Replayable. The **+** button starts a region capture. Press Esc to cancel and return to the Library.
- Date sorts group items by day. Projects use their creation date. Recovery copies with no original date appear last. Sorting by size removes date headings.
- Use the arrow keys to move through the grid or list. `Home` and `End` jump to the first and last items, and `Page Up` and `Page Down` move by a screen. Switching views keeps your selection.
- Press `Space` for a larger preview of the saved thumbnail, including a still image for recordings. Browse with the arrow keys and press `Space` or `Esc` to close the preview.
- Press `Shift+F10` or the Menu key on a selected capture to open its actions. Use the arrows and `Enter` to choose an action or `Esc` to close the menu.
- Select a capture, then use the actions below the details or results, the right-click menu or the keys. `Return` opens it: **Edit** for a screenshot, **Open in Editor** for a project. `Delete` asks to delete it.
- Each card says what it is: **Screenshot** or **Editable project**. A project also says whether it has been saved, and under which name.
- Deleting always asks first with **Cancel** focused and says what stays. Deleting a screenshot removes SnapTray's copy; files you saved from it stay. Deleting a project removes its full recording and edits; the file you saved from it stays.
- The panel button toggles details in wide windows. At intermediate widths details open over the grid. Press Esc to dismiss them. On small windows the button opens the large preview.

## Next step

Go to [Annotation Tools](/docs/annotation-tools/) to edit captures before save/copy.
For full-screen recording on macOS, Windows, and Ubuntu 22.04 X11, use [Recording](/docs/recording/).
