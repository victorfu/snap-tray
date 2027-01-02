---
last_modified_at: 2026-12-26
layout: docs
title: Pin Window
seo_title: "SnapTray Pin Window: Keep Image References Always on Top"
description: Keep image references always visible with zoom, opacity, merge/layout controls, and inline annotation tools.
permalink: /docs/pin-window/
lang: en
route_key: docs_pin_window
doc_group: workflow
doc_order: 1
---

## Create a pin window

Press `Enter` after selecting a region, or choose **Pin Windows → Pin from Image...** from the tray menu. To pin the clipboard contents, choose **Pin Windows → Paste**.

## Core controls

### Hover controls

Rest the pointer on a pin and a small bar appears at its bottom edge:

- **Zoom 150%** and **Opacity 80%** show the current values. Click one for a slider, presets, and **Reset to 100%**.
- **● Live** / **⏸ Paused** appears while Live Update runs; click it to pause or resume.
- **Annotate** opens the annotation toolbar (same as `Space`), and **⋯** opens the full menu.

The bar fades out when the pointer leaves the pin, and stays hidden while you drag, resize, annotate, or use click-through. On a narrow pin it keeps only the two values and **⋯**. Turn it off in **Settings → Pin Windows → Show controls on hover**. Everything on the bar also has a keyboard shortcut (below).

### Mouse actions

- Drag to move
- Mouse wheel to zoom
- `Ctrl` + wheel to adjust opacity
- Drag edge to resize

### Keyboard actions

| Action | Key |
|---|---|
| Rotate clockwise | `1` |
| Rotate counter-clockwise | `2` |
| Flip horizontal | `3` |
| Flip vertical | `4` |
| Zoom in / out | `Ctrl/Cmd` + `=` / `Ctrl/Cmd` + `-` |
| Reset zoom to 100% | `Ctrl/Cmd` + `0` |
| Opacity up / down | `]` / `[` |
| Reset opacity to 100% | `Ctrl/Cmd` + `]` (Bring Forward while an annotation is selected) |
| Start / stop Live Update | `L` |
| Pause / resume Live Update | `P` |
| Pick a color from the pinned image (while annotating) | `I` |
| Show toolbar | `Space` |
| Navigate [annotation controls](/docs/annotation-tools/#keyboard-navigation) | `Tab` and arrow keys |
| Close | `Esc` |

A short badge names each change, for example "Zoom 150%" or "Opacity 80%".

## Context menu actions

The right-click menu (also **⋯** on the hover bar) is grouped by task:

- Arrange (only while an annotation is selected): Bring Forward, Send Backward, Bring to Front, Send to Back
- View: Show Toolbar, Show Border, Zoom (in/out, presets, Reset to 100%, smoothing), Opacity (up/down, Reset to 100%), Image processing (rotate, flip, crop, remove background on macOS)
- Output: Copy, Save, Export As, Watermark, Info, Open History Folder
- Modes: Click-through, Live Update (start/stop, pause/resume, frame rate), Adjust Region Layout
- Pins: Move to Screen, Merge Pins, Close All Pins
- Close

Live Update requires macOS or Windows 10 version 2004 (build 19041) or later.
Windows 10 22H2 and Windows 11 support it. Earlier Windows 10 versions retain
normal pin windows, but Live Update is disabled because those versions cannot
exclude the pin itself from screen capture. Linux beta does not support Live Update.
Changing the frame rate while Live Update is running also updates the capture engine.

If you stretched the pin by dragging an edge, reset the zoom **before** drawing mosaics. Once the stretched image or its undo history contains a mosaic, SnapTray blocks Live Update and zoom resets to keep the same pixels covered. To start over, pin the source again at its original proportions and redraw the mosaics.

### Click-through

With click-through on, clicks pass through the pin to the window below, and a **Click-through · Turn off ✕** label sits at the pin's top-right corner. Click that label to turn it off, or use **Pin Windows → Turn Off Click-through for All Pins** in the tray menu. Click-through is available on macOS and Windows.

### Arrange merged images

**Merge Pins** keeps its existing original-size, wrapped layout. On the merged pin, choose **Adjust Region Layout** to preview original sizes, a horizontal row with equal heights, or a vertical column with equal widths. Change spacing and use **Earlier / Later** to change image order. Numbers identify the same source image throughout the edit.

**Do not enlarge source pixels** is on by default. Equal-height/width modes use the smallest source dimension as the shared limit at the output DPR, preserving aspect ratios within pixel rounding. The dialog shows the saved image's pixel dimensions; screen size and display zoom do not select output quality. Turning the option off uses the largest source's natural logical height/width. Spacing is measured in logical output units.

Choose **Manual** to restore the free layout you had before trying automatic arrangements in this editing session, then drag or resize on the canvas. **Cancel** restores the layout from before entering the editor. **Apply** commits one image undo step; open the annotation toolbar to Undo or Redo it. Source annotations and redactions are included in merged pixels. Annotations added to the merged pin retain the existing layout behavior: their centers follow their source region while their visual size stays fixed.

Layouts support up to 20 images, 10,000 logical units per canvas dimension, and 64 megapixels of output. Invalid or oversized layouts are rejected before composition. Saved images and history continue using the existing output pipeline.

### Choose a screenshot background

Open the annotation toolbar and choose **Beautify** to try a frame on the pin itself. Use the style name to browse built-in and saved styles. Choose the wand again while the quick strip is visible to turn the frame off. The frame stays on when you switch to an annotation tool or finish annotating.

**Customize** temporarily hides the original pin while you work. **Apply to Pin** updates the same pin. The back arrow or **Esc** returns without applying the new draft. The editor has a separate undo history for appearance changes. **Compare** shows the original with your annotations. The preview zoom does not change the output dimensions.

In **Beautify → Customize**, choose **Transparent** for a clear canvas or **Image** to fill it with a centered crop of a local PNG or JPEG. With a fixed aspect ratio, **Alignment** places the screenshot within the extra space and keeps the chosen padding. PNG keeps transparency. Opaque formats such as JPEG, BMP and PPM fill it with white.

A Library entry keeps its own copy of the background used for that screenshot. Saved styles reference the local image file. If the file becomes unavailable, choose a replacement before copying or exporting. Applying a screenshot image or transparent style to a recording keeps the recording’s background and centered placement.

### Export a smaller copy

In Beautify, click the arrow beside **Save** and choose **Export...**. The main **Save** button still saves directly. You can also open the same dialog from **More → Export...** for a screenshot in the Library or **Export As...** in the pin’s context menu. It writes a derived file and leaves the pin, its annotations and the Library item at full resolution.

- **Size**: Original size, Scale by percent, or Limit long edge. The aspect ratio is kept and the image is never enlarged. Sizes are pixels of the image, so a 1280-point-wide capture from a 2x display counts as 2560 px.
- **Format**: PNG (lossless) or JPEG (lossy). **JPEG quality** appears only for JPEG; PNG has no quality setting to mislead you.
- **File size** is the real size of the file that will be written, encoded in the background with the current settings. **Export...** is available once it is known, and the file saved is exactly the one measured.

JPEG is lossy: a smaller JPEG is not an equivalent of the PNG, and it cannot keep transparent areas, which are filled with white. The dialog exports the image as it was when opened; changing the pin closes it. If saving fails the dialog stays open so you can try again. The last settings used for a successful export are remembered. Annotations and Beautify styling are composed first, at the pin's [saved resolution](#resolution-of-saved-and-copied-pins), and then scaled.

On a live pin, **Export As** and **Beautify → Export** pause Live Update to keep the current frame stable. Press `P` on the pin to resume after saving or cancelling.

## Resolution of saved and copied pins

A pin opened from an image file, with **Pin from Image...**, `snaptray pin -f` or by pasting a copied image file, is saved and copied at the image's own resolution, whatever its zoom. Export As, Beautify and Send Image to Device use the same resolution. Stretching the pin by one edge does not change the saved proportions, and its watermark keeps the proportion shown on the pin. At 100% zoom, one image pixel takes one screen unit, so an `@2x` file opens at 50% or less.

Merged pins also keep their full resolution until you crop or cut them. Other pins, including screenshots and images pinned from the Library, are saved and copied at the size shown on screen.

## Annotation in pin window

Choose tools under **Settings → Pin Windows → Toolbar**. Hiding Crop also hides it in the Image processing menu. Hiding a recognition tool removes its suggestions. If you hide the tool you were using, the pin returns to selection and forgets that tool. Hiding Beautify leaves an open draft intact and keeps the screenshot action card shortcut available.


The OCR editor offers the same [copy formats](./region-capture.md#choose-a-copy-format)
as region capture, including editable code and spreadsheet tables.

With the toolbar visible on a static pin, right-click a marked **OCR** or
**QR Code** button for [suggested actions](./region-capture.md#suggested-actions).
The scan uses native image resolution and includes annotations, rotation and
mirroring. Live updates do not start automatic scans. Invoking OCR or barcode
scanning on a live pin pauses it to keep the selected frame stable. Resume
live updates when you are ready.

Press `Space`, or click **Annotate** on the hover bar, to open a lightweight annotation toolbar dedicated to the current pinned image. Beautify is on that toolbar too.

- Drawing tools: Pencil, Marker, Arrow, Shape, Text, Mosaic, Step Badge, Emoji, Eraser
- Utility tools: Crop, Cut Out, Measure
- Action tools: OCR and Select Text in Image (macOS/Windows only; hidden in Linux beta), QR Code Scan, Save, Copy

Use [Select Text in Image](./region-capture.md#select-text-in-an-image)
to copy words directly from a pin. While selecting text, **Copy to Clipboard**
in the pin’s context menu copies only the selected text. Press `Esc` to return
to image copying.

Selecting text pauses a live pin. You can zoom a pin
without annotations while selecting. Zooming or resizing a pin that has
annotations, or changing the image, ends the selection.

### Crop

Choose **Crop** on the annotation toolbar, or **Image processing > Crop** in the context menu, then drag over the part to keep. Releasing the mouse leaves a draft selection: nothing is cropped until you apply it.

- Drag inside the draft to move it, or drag one of its eight handles to resize it. Dragging outside starts a new selection.
- Pick an aspect ratio in the options strip: Free, Original, 1:1, 16:9, 9:16, 4:3 or 3:2. The draft is re-fitted at once and stays inside the image. On a rotated pin the ratio applies to the image as you see it.
- Arrow keys move the draft by one pixel of the image, `Shift` + arrow by ten.
- `Enter`, **Apply**, or a double-click inside the draft crops. `Esc` or **Cancel** discards the draft; a second `Esc` hides the toolbar as before. While Crop is active a double-click outside the draft does nothing; it does not close the pin as it otherwise would. Choosing Crop again keeps a draft that is waiting.

The size shown next to the draft and in the options strip is in pixels of the image itself, not of the zoomed pin, so a pin from a 2x display reports twice its on-screen size. Positions move pixel by pixel; sizes are whole logical pixels, or the full width or height. At 1x that is any size and at 2x even sizes, which the pin shows without resampling; at a fractional scale such as 1.5x it is the closest fit. When the pin has annotations the draft moves in steps that shift them exactly (two pixels at 2x, for example), so a redaction stays on what it covers.

Applying adds one undo step, like before. Adjusting the draft adds none. Switching to another tool, hiding the toolbar or undoing to another image discards the draft. Crop needs a still image: pause Live Update first.

Crop, Cut Out, Remove Background and layout changes share up to ten Undo and Redo steps per pin. Large images can leave fewer steps available. SnapTray drops the oldest steps first when the stored images and current canvas exceed 512 MiB. You can still undo the latest image edit even if it alone exceeds that budget.

### Cut out a strip or insert space

**Cut Out** on the annotation toolbar works on a band that runs across the whole image. Unlike Crop, which keeps one rectangle, it joins what lies on both sides: use it to drop an irrelevant middle part of a long screenshot, or to open a transparent gap for a note.

- Pick **Remove** or **Insert**, and **Horizontal** or **Vertical**, in the options strip, then drag across the image to mark the band. The direction is the one you see, also on a rotated pin.
- Drag inside the band to move it, drag an edge to resize it, or use the arrow keys (one image pixel, `Shift` for ten). The strip shows what changes and the resulting size in image pixels, for example `−120 px → 800 × 480 px`.
- `Enter`, **Apply**, or a double-click inside the band applies. `Esc` or **Cancel** discards the band; a second `Esc` leaves the toolbar as before.

The band's length moves in steps that keep every pixel and annotation exactly aligned: 1 px on a 1x image at 100% zoom, 2 px at 2x, 5 px at 1.25x, 3 px at 1.5x, and larger steps at other zoom levels. At a zoom level where no exact step exists the tool asks you to reset the zoom to 100%.

An inserted band is transparent. The whole image cannot be removed, and an insertion is limited to 32,767 px per side and 64 megapixels in total. If the strip cannot be applied nothing changes.

Annotations entirely on one side keep their place or move with the pixels, and a mosaic keeps hiding the same pixels. An annotation that touches the band (or spans the insertion line, even one you have undone and could redo) blocks the operation with a message: move or delete it first. This is deliberate, because shifting a redaction as a whole could uncover what it hides.

Applying is one undo step that restores the image, its size, the annotations and the region layout together. Cut Out is not available during Live Update.

### Measure

**Measure** on the annotation toolbar has two modes in the options strip:

- **Manual** (the default): drag a line to see `dx`, `dy` and its length. Hold `Shift` to keep it horizontal or vertical; `Esc` cancels the drag or clears the line.
- **Auto**: hover over the image to see the horizontal and vertical span around the pointer, for example the width and height of a button or the gap between two elements. Edges come from the pixels of the image under your annotations. A hover span needs a clear edge on both sides. The mode you choose is remembered. Pause Live Update to use edge detection.

In Auto mode, drag a line to snap its endpoints to nearby edges. Hold `Ctrl` (`⌘` on macOS) when you start dragging to measure a box with independently snapping sides. Where no clear edge is nearby, the measurement uses your drag position. `Shift` constrains lines to one axis and `Esc` cancels or clears the measurement.

Values use the underlying image's pixels at any zoom. Screenshots from a high-DPI display also show logical units (`pt`), for example `80 px · 40 pt` at 2x. Hovered spans and measurements adjusted by snapping show `≈` to identify estimates from the screenshot.

### Remove the background (macOS)

**Remove Background** on the annotation toolbar or **Image processing > Remove Background** in the context menu keeps the subjects of the image (people, animals, objects) and makes everything else transparent. It uses the on-device foreground segmentation of macOS 14 and later; nothing is uploaded. Windows and Linux have no supported backend yet, so the item is not shown there.

- Beautify is unavailable during removal. If its panel is open, it hides once processing starts. Press `Esc` once to cancel and restore the draft. A failed or discarded result also restores it with the current image. If the pin is hidden, the draft reopens when you show the pin again. Only a successful change discards the draft. Starting removal leaves your saved Beautify settings intact.
- A spinner shows while it runs; `Esc` cancels it and leaves the pin as it was. If the image changes in the meantime (a crop, an undo, Live Update), the result is discarded.
- The canvas keeps its size, so nothing moves. Annotations stay editable on top of the image. A mosaic over the removed background has no original pixels left to sample, so nothing it hid comes back.
- The result replaces the image in one undo step. The annotation toolbar opens only if the pin is visible. For a hidden pin, show the pin and press `Space` to open the toolbar and undo the change. On a merged pin, Save and Copy keep the full resolution, but Adjust Region Layout is unavailable until you undo the removal, because the regions still hold the old background.
- When no subject is found, or the whole image is the subject, a message says so and nothing changes.
- Save, copy and PNG export keep the transparency; JPEG export fills it with the export background as usual.

It is not available during Live Update or while you are drawing; if one of these starts before it finishes, the result is discarded. Images are limited to 40 megapixels (a full 8K screen).

## Beautify a pin

In **Beautify**, choose a style and background, then expand **Customize** for borders, aspect ratio and alignment. The preview stays in place while the controls scroll. Use the arrow beside **Save** to export at a different size.

Save up to eight styles. **Update** replaces a style after confirmation. Use **F2** to rename or **Delete** to remove a selected style. A background from Library history can still be copied or exported. To reuse it in a saved style, choose an image file and confirm the preview.

Each pin remembers its look when it accepts Copy, Save or Export, even if you later cancel the file picker. Closing the panel without requesting output discards unsubmitted adjustments.

## Protect edited pins when closing

Enable **Confirm before closing edited pins** in **Settings → Pin Windows** to choose Save, Discard, or Cancel before closing a pin with unsaved edits. The setting is off by default. Moving or zooming a pin does not require saving. Save and Beautify Save protect the snapshot written to disk. Copying or exporting a derived image leaves the pin's edit state intact.

If you rearrange or resize regions in **Adjust Region Layout**, closing the pin, choosing **Close All**, or exiting SnapTray also prompts before you lose those changes. **Cancel** keeps the layout open for editing. **Save** applies the layout and writes the rearranged image before closing the pin.

To check the behavior on your desktop:

1. Annotate a pin, merge it with an untouched pin, then close the result. Only the merged pin should ask. Choose Cancel to keep it.
2. Hide the edited pin and choose Exit from the tray. Cancel should keep SnapTray running. Show the pins again to continue editing.
3. Save a large edited pin and immediately close it. The pin should close after the write succeeds. If you edit again during the write, the pin should stay open. To check cancellation, turn off automatic screenshot saving, choose Save in the close prompt, and cancel the file picker.

## Next step

Use [Hotkeys](/docs/hotkeys/) to bind pin actions for faster workflows.
