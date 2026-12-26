---
last_modified_at: 2026-12-26
layout: docs
title: Annotation Tools
seo_title: "SnapTray Annotation Tools: Draw, Text, Mosaic and Steps"
description: Use drawing, text, mosaic, and step tools to communicate clearly.
permalink: /docs/annotation-tools/
lang: en
route_key: docs_annotation_tools
doc_group: capture
doc_order: 2
---

## Tool categories

### Drawing

- Pencil
- Marker
- Arrow (single-line and polyline modes)
- Shape (rectangle/ellipse)

### Markup and guidance

- Text
- Step Badge
- Emoji Sticker

### Privacy and correction

- Mosaic
- Eraser

## Straight pencil and marker strokes

Hold `Shift` before pressing the left mouse button, then drag with Pencil or Marker to draw a straight stroke from the starting point to the cursor. The line can follow any angle and keeps the tool’s normal style, including the marker’s transparency. Each stroke is one Undo/Redo step.

The Shift state at the start determines the mode for the entire stroke. Pressing or releasing Shift during a drag does not switch modes. Start without Shift for normal freehand drawing. This works in Region Capture, Pin Windows, and Screen Canvas.

## Snap marker strokes to text

In a single Region Capture selection on macOS or Windows with OCR available, select Marker and turn on **Snap to text** in its options bar: the icon button showing a line of text above a framed one. Hover it to see what it does; it is filled with the accent color while on. This preference starts off. Recognition runs on the original screenshot in the background. Hover over a detected horizontal line to preview its height; drag in either direction to highlight part of it. The stroke keeps your horizontal endpoints and aligns its center and width to one line. Round caps can extend visually beyond the endpoints.

The line locks during the drag, so moving toward another row does not switch lines. Ambiguous rows or columns, unavailable OCR, and strokes started before recognition finishes use the normal marker behavior, including Shift. A late OCR result only affects later strokes. Each stroke remains one Undo/Redo step, and history restores its saved geometry without OCR.

This mode does not select paragraphs, extend to word boundaries, or support vertical/rotated text. It is not available in Pin Windows, Screen Canvas, or Linux. Disable the toggle to use ordinary freehand highlighting.

## Changing an annotation you already drew

Select a text, arrow, line, or shape annotation. The style bar then says **Selected: Arrow** (or the type you picked), and color, width, and style changes apply to that annotation. Press `Ctrl/Cmd + Z` to undo a change. Dragging the width slider or clicking through colors counts as one change. A selected shape keeps its type; pick the Shape tool to draw a different one.

With nothing selected, the style bar says **New object** and changes apply to the next annotation you draw. Changing a selected annotation never changes those settings.

Moving, rotating, or resizing an annotation, dragging an arrow's ends or curve, dragging a line's points, and editing a text again are each one undo step. Press `Esc` during a drag to put the annotation back where it was.

## Selecting several annotations

Move, restyle, or delete a group of annotations, such as an arrow with its label and box, without breaking their layout. Text, shapes, arrows, lines, and emoji can be selected together.

| Action | How |
|---|---|
| Add or remove one annotation | `Shift`-click it |
| Select everything inside an area | In Region Capture with no drawing tool picked, `Shift`-drag from an empty spot inside the capture area (not from its edges or corners). Everything the box touches is added. |
| Select all annotations | `Ctrl/Cmd + A` |
| Move the group | Drag any selected annotation, or press the arrow keys (`Shift` + arrow moves 10 px) |
| Delete the group | `Delete` or `Backspace` |
| End the selection | `Esc`, or click outside the group |

A drag, a run of arrow-key presses, a deletion, and a style change are each one undo step for the whole group. Press `Esc` during a drag to put every annotation back. A group drag does not snap to other annotations.

The style bar says **Selected objects: 3** and shows only the settings every selected text, arrow, line, or shape has, for example color and width for arrows with shapes. Changing one applies it to all of them; emoji are left as they are. Settings that differ between the selected annotations are listed after **Mixed**, for example **Mixed: Color**; the swatches and slider then show the first selected annotation's value. Drawing order changes one annotation at a time, so Arrange is hidden for a group.

Step badges, pencil and marker strokes, and mosaic areas cannot be selected. A pin always has a drawing tool picked while you annotate, so a drag on an empty spot draws and there is no selection box; use `Shift`-click or `Ctrl/Cmd + A`.

## Picking a color from the screen

Click the eyedropper at the end of the color swatches, or press `I`, to take a color from the image you are annotating, for example to match a brand color or a button. A magnifier shows the pixels under the pointer and the color code.

- Click to use the color. You can also hold the button, move to fine-tune, and release.
- The arrow keys move one physical pixel at a time, even on a 2x display. Press `Enter` to use the color.
- `Esc`, a right click, or a click outside the image cancels and keeps the current color.

The color comes from the image itself, never from annotations you drew or from SnapTray's toolbars:

| Where | Picks from |
|---|---|
| Region Capture | The frozen screenshot |
| Pin Window | The pinned image, as shown (zoom, rotation, flip) |
| Screen Canvas | A snapshot of the screen under the pointer, taken with the canvas hidden when you start picking and discarded afterwards. A whiteboard or blackboard gives its own color. |

With an annotation selected, the color applies to it and `Ctrl/Cmd + Z` undoes it. With nothing selected, the color becomes the current color and is remembered for next time, like any color you choose. Screen readers announce the result, for example "Color set to #1A73E8".

`I` works whenever the color palette is shown, except while you type in a text box. With Magnifier selected, press `C` before selecting a region to copy the pixel color.

## Putting one annotation above another

Select an annotation, then change which annotations it covers:

| Command | macOS | Windows / Linux |
|---|---|---|
| Bring Forward | `⌘]` | `Ctrl+]` |
| Send Backward | `⌘[` | `Ctrl+[` |
| Bring to Front | `⌥⌘]` | `Ctrl+Shift+]` |
| Send to Back | `⌥⌘[` | `Ctrl+Shift+[` |

The same four commands are buttons at the end of the style bar for a selected text, arrow, line, or shape, and an **Arrange** submenu in a pin's right-click menu. Bring Forward and Send Backward go past the next annotation that overlaps the selected one, so each press makes a visible change; with nothing overlapping in that direction they go all the way. Pressing the same command several times in a row is one undo step. Step numbers never change when you rearrange: they follow the order you placed the badges in. Copy, Save, and Pin use the order you see.

## Keyboard navigation

In Region Capture, Pin Windows and Screen Canvas, press `Tab` once per group to visit the tool options and main toolbar. Use `Shift+Tab` in reverse. The options start at the first preset color when available. Left and right arrows move within a group, and `Home` and `End` jump to its edges. Press `Up` or `Down` on the stroke width control to change it. Press `Enter` or `Space` on a button to use it. `Esc` leaves toolbar navigation without closing the capture, pin or canvas.

## When the toolbar does not fit

On a narrow screen, use the arrows at the ends of the style strip to scroll through tool options. Less-used toolbar buttons move into **More** (⋯), starting with QR Code and OCR. Copy, Save, Pin, Undo, Redo and the current tool stay on the toolbar when space permits. If the screen is too narrow even for these buttons, **More** contains every action. Use the arrow keys and `Enter` to pick from **More**, and `Esc` to close it.

## Editing workflow

1. Draw rough annotations first.
2. Adjust color and width globally.
3. Add text and step badges for sequence.
4. Apply mosaic to sensitive areas.
5. Use Undo/Redo before export.

## Best practices

- Keep one accent color for key highlights.
- Use marker for emphasis, not for dense text.
- Prefer step badges for procedural screenshots.

## Beautify

**Beautify** on the pin toolbar puts the screenshot on a background, ready to share.

- **Style** sets padding, corners and shadow together: **Compact**, **Standard** (the default), **Spacious** or **Flat** (no shadow, square corners). The chosen style is outlined; after your own changes it reads **Custom**.
- **Background** offers eight named gradients. A style keeps the background, and a background keeps the style.
- **Customize** opens the details: background type (solid, linear or radial gradient), colors, padding, corners, shadow, shadow blur, border and aspect ratio.
- **Save style…** keeps the whole current look (background, padding, corners, shadow, border and aspect ratio) under a name you choose. On screenshots a saved style keeps its pixel sizes, whatever the screenshot's size, like the built-in styles. Saved styles are shared with the recording editor's **Canvas**: a style saved in either place can be used in both, and on a recording its sizes grow and shrink with the video (they match the screenshot's on a video 1440 px on its shorter side). Styles saved before this change look exactly as before. Saved styles appear below the built-in ones; click one to use it, rename it with its **✎** (or `F2` when it has keyboard focus), or delete it with its **×** (or `Delete`). Two saved styles cannot share a name. Saving under an existing name updates that style. You can keep up to 8.
- **Copy** and **Save** remember the look for next time.

The recording editor's **Canvas** uses the same gradients, the same names (Background, Padding, Corners, Shadow, Border, Aspect ratio) and the same saved styles.

## Export actions

- `Enter` to pin result
- `Ctrl/Cmd + C` to copy
- `Ctrl/Cmd + S` to save

## Next step

If you want annotations directly on the desktop, open [Screen Canvas](/docs/screen-canvas/).

## Aligning and spacing annotations

In Region Selector and PinWindow, dragging an unrotated rectangle, ellipse, text
box, or emoji can snap matching edges/centers or form equal gaps with nearby
objects. Pink guides show the active alignment; paired gap lines indicate equal
spacing. Release creates one Undo step, and Escape restores the starting position.

Hold **Alt/Option** to pause snapping. You can also turn off **General → Annotation
alignment assistance**, including when a Linux window manager reserves Alt-drag.
The setting is on by default. Guides are not saved or copied with the image.

This feature moves one object at a time. It excludes rotation, resizing, text
editing, arrows, freehand/mosaic strokes, step badges, and ScreenCanvas. It does
not align to screenshot pixels or selection edges; selection boundary snapping
is a separate capture interaction.
