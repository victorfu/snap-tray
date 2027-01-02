---
last_modified_at: 2026-12-26
layout: docs
title: Recording
seo_title: "SnapTray Screen Recording: MP4, GIF and WebP Capture for macOS, Windows and Linux X11"
description: "macOS, Windows and Linux X11: record full screen sources with MP4, GIF, and WebP outputs."
permalink: /docs/recording/
lang: en
route_key: docs_recording
doc_group: workflow
doc_order: 2
---

Recording is available on macOS, Windows, and Linux X11 builds with recording
enabled. Linux uses PulseAudio or PipeWire's PulseAudio compatibility service.

On Linux, recording and editing require `ffmpeg` and `ffprobe` on your PATH.
The AppImage does not include them. On Ubuntu, run `sudo apt install ffmpeg` in
Terminal. If SnapTray prompts you, choose **Copy** to copy the command, then
**Try Again** after installation. **Cancel** leaves your recordings untouched.
Screenshots work without FFmpeg.

On Windows, Windows Graphics Capture is now the default for settings that have not explicitly selected a backend. If it is unavailable, SnapTray uses DXGI. Both paths keep still frames at a low cadence and retain capture timestamps; the selected frame rate is a maximum, not a requirement to encode an unchanged desktop repeatedly. Temporary DXGI compatibility mode and recovery appear in the tray status and recording diagnostics.

## Recording entry points

- Tray menu: Record Screen
- Recording hotkey: configure Record Screen in Settings > Hotkeys

While recording, the tray menu also offers Pause/Resume Recording and, on macOS and Windows, Show Recording Controls. Both can be given hotkeys in Settings > Hotkeys.

When Qt reports the system preference for reduced motion, the countdown shows each second without zooming, and the recording indicator and boundary stay still. The countdown timing and exported video are unchanged.

## Recording lifecycle

1. On multi-display setups, use **Identify displays** to match the numbered cards to your desktop. Select a screen by clicking its card or using the arrow keys. Enter on a card selects it.
2. Check the summary and press **Start Recording** or **Next: Select area**. Escape dismisses display numbers first. Cancelling the setup keeps your preferences. With one display and setup switched off, a key recording notice or a saved input device can still require confirmation.
3. Use the floating control bar to monitor duration, pause or resume, and stop recording. While paused, the bar shows "Paused" and the time stops. On Linux, use the tray menu to pause, resume, or stop; floating controls are hidden while recording.
4. Click Stop to open the preview in edit mode, or to save the file right away in quick mode.

## Reading a script while recording

In recording setup, expand **More options**, choose a **Teleprompter display**, then type or paste your script. Select a different screen for the recording. Both displays must have separate desktop areas. Mirrored displays and a single display cannot host the reader.

The reader shows the script when recording starts. Scroll manually and use **A−** or **A+** to change the text size. Pausing keeps your place. Stopping or cancelling closes the reader. If the display layout changes, the reader closes. On X11 this can also interrupt recording to keep the script out of captured frames. The script stays in memory for this session. The reader works offline and needs no microphone.

## Choosing an area before recording

Turn on **Choose an area before recording** in Settings > Recording (or **Choose an area first** in the recording setup) to pick what to record before it starts. It is off by default: recording starts on the whole screen, as before.

Drag to draw an area, drag inside it to move it, or choose a ratio (Free, 16:9, 4:3, 1:1, 9:16). The label shows the size in video pixels. Each side must be at least 64 pixels and the area stays on one screen. With the selection focused, use the arrow keys to move it and Shift with an arrow key to resize it. Press F6 to move the controls out of the way.

Check the recording scope and key recording notice before starting. Press Enter with the selection focused or double-click to start. In Quick mode, choosing **Full Screen** after drawing an area asks for confirmation. Escape returns to the original area. Escape from the selector cancels recording setup.

On short screens, review the recording scope and key recording notice in a separate step. **Cancel** or **Esc** returns to the selection. **Change** opens the full recording setup even if you normally skip it. If the notice cannot fit, SnapTray returns to that setup automatically. Choose the same display again to keep your selection and ratio. If the display geometry or scale changed, draw a new selection. Scroll to the end of the notice or use **Page Down** before confirming. If the teleprompter display disconnected, choose a separate display again or explicitly turn off the teleprompter.

- **Edit mode** still records the whole screen. The preview opens cropped to the area, so you can move or resize the crop, undo back to it, or reset it to see everything. A recording recovered after a crash opens with the same crop, and the recovery list says that the file holds the whole screen.
- **Quick mode** records only the area. Some encoders require even pixel dimensions. Check the adjusted frame and size after drawing. If the frame changes when you press Record, confirm the new bounds to start.

While recording, a frame around the area shows what is being recorded, amber while paused. It is left out of the recording on macOS and Windows. On Linux X11 the capture cannot leave it out, so it is shown only in quick mode, just outside the recorded area; in edit mode, where the whole screen is recorded, no frame is shown, so changing the crop later never reveals one. While the area is being chosen, screenshots, Screen Canvas and pins wait until it is done or cancelled.

The temporary recording in edit mode, and a recording waiting for recovery, contain the whole screen, including what is outside the area, until they are saved or discarded.

## Quick mode and edit mode

**After recording** in the recording setup and in Settings > Recording chooses what Stop does. Both places change the same setting.

| | Edit mode (**Edit in the preview**) | Quick mode (**Save right away**) |
| --- | --- | --- |
| After Stop | The preview opens: trim, crop, cut, zoom, mask, add effects, then save | The save dialog opens, or the file is saved automatically when auto-save is on |
| Recorded as | MP4 at high quality, converted to your format and quality when you save | Your output format and quality directly |
| Audio | Recorded, also for GIF and WebP exports (which stay silent) | MP4 only; GIF and WebP have no sound |
| Pointer, window and key tracks | Kept with the temporary recording for editing | Not recorded |
| After saving | The preview closes (or keeps an editable project, if that is on) | Optionally **Copy the file** to paste it into a chat or folder, or **Show in folder** |

Quick mode behaves exactly like the former "Show preview" off. The tray tooltip says which mode the current recording uses. Disk space monitoring, stopping safely when the disk is nearly full, and recovering a recording after a crash work the same in both modes. On a system that records MP4 directly without a preview, recording is always in quick mode.

In the preview, the trash button, **Esc**, and the window's close button ask before deleting the recording. **Esc** or **Enter** on that question keeps the recording; press **Tab** to move to Discard. While you are drawing a crop, **Esc** only cancels the crop.

While a recording is in progress, the tray or menu bar icon shows its state with a corner badge: a ring while preparing or counting down, a red dot while recording, pause bars while paused, and three dots while the video is finishing. Hover the icon to see the state, the recorded time (pauses excluded), and the screen being recorded. If the tray sits on the recorded screen, the icon can appear in the video.

## Editing workspace

The top bar shows the recording's file name and whether it is kept as an editable project, with **Undo**, **Redo**, the primary **Export…** button, and discard. Playback controls sit directly under the preview. The timeline spans the full window below the inspector. On narrow screens, the source and export times appear on separate lines.

The right inspector starts at **Project settings**: **Canvas**, **Pointer**, **Audio**, and **Keys** affect the whole recording, each with a summary of its current state. Unavailable categories stay listed with the reason. On taller windows, switch between available categories using the tabs above the controls. Select a clip or effect on the timeline, or click a text, image, or mask on the picture, to edit its own properties; the inspector shows its type and time range, and **Return to Project settings** at the bottom goes back. At narrow window widths the inspector is a sheet over the preview, opened with the settings button in the top bar and closed with ✕ or a click outside it. Escape deselects the current effect or closes the open category and returns to Project settings; at narrow widths it also hides the inspector.

**Add effect** groups Auto Zoom, Add Zoom, Add Mask, Add Text, and Add Image beside the timeline. Effects have named lanes, including separate rows for overlapping masks and overlays. Drag a segment to move it or drag an edge to change its range. Changes apply when you release, as one undo step; Escape during a drag (of an effect, a split, or a trim handle) cancels it and nothing changes. An effect that lies only in a cut part is crossed out: it is kept but not exported. Start/end fields in the inspector remain available for precise edits and very short segments. Invalid time input must be corrected or cancelled with Escape before selecting another object.

Click or drag the video track to seek without leaving the active effect or crop edit. Double-click a clip to select it in the inspector (or focus it with Tab and press Enter). Only the effect lanes scroll; the video track and time labels stay visible.

The timeline and effect ranges use **source recording time**, including cut parts. Exported duration reflects cuts and speed changes; the player skips cut parts. Once something is trimmed, cut, or sped up, the time beside the playback controls also shows where the playhead lands in the export (**Export 0:01.500 / 0:04.000**), or **Not exported** inside a cut part. **Preview speed** (beside the playback controls) changes playback only; a clip's **Export speed** (in the clip inspector) changes it in the saved file.

**Export…**, Ctrl/Cmd+S, and Enter outside text or crop editing open the same export panel. Select MP4, GIF, or WebP there, then use **Export…** to validate pending edits and save. **Back to editing** preserves your selection. Export also updates a kept editable project; there is no separate project-only save command.

## Crop a recording

Edit mode captures the full screen, including when you pick an initial crop. To change the area to export, open the preview after you stop.

1. Click **Crop** in the preview toolbar.
2. Drag on the video to draw the area, then drag inside it to move or drag a handle to resize. Edges snap to the video edges and centre lines. Hover over a window and it lights up; click it to crop to that window as it was at the current moment of the video.
3. Press **Enter** to apply or **Esc** to cancel. The applied size appears at the top-left of the video; click ✕ to clear it.
4. Save as MP4, GIF, or WebP. MP4 exports keep their audio.

While cropping, the row under the timeline offers:

- **Aspect presets**: Free, Original, 16:9, 4:3, 1:1, and 9:16. Drawing, resizing, and clicking a window keep the chosen shape.
- **X, Y, W, H**: the crop in video pixels. Typed values are adjusted to even numbers and the minimum size, as the encoder requires, and the size label next to the selection always shows the size you will get.
- **Arrow keys** move the crop by 2 px (hold Shift for 10 px). Keys typed into a field stay in the field; **Esc** there only restores the field.

With a trim range, the start and end times under the timeline can be typed as `m:ss.mmm` (for example `0:07.250`).

Every applied crop and trim change can be undone (**Ctrl/Cmd+Z**) and redone (**Ctrl/Cmd+Shift+Z** or **Ctrl/Cmd+Y**). Use ⟲ to go back to the unedited recording (also undoable), and ◧ or **\\** to compare with the original frame. The line under the timeline shows the original and output pixel sizes, the kept duration, and whether the chosen format has audio.

## Cut parts out and change their speed

The timeline can do more than trim the ends. In the preview:

1. Move the playhead and click **Split** (or press **S**) to divide the recording there. Splits show as small bars on the timeline; drag one to move it, double-click it to join its two parts again. With the keyboard, Tab to a split, then use the arrow keys to move it (Shift: 1 s) and **Delete** to join its parts.
2. **Cut Part** (or **Delete**) leaves a part out of the export: the selected clip if one is selected, otherwise the part at the playhead. The part is crossed out on the timeline. **Keep Part** puts it back.
3. Double-click a part to select it. In the inspector, **Export speed** sets how fast it plays in the export: 0.5×, 1×, 1.5×, 2× or 4×. The speed shows on the part.

The preview plays the edit: cut parts are skipped and each part plays at its own speed. The time under the video shows the exported length. Cuts and speeds can be undone like other edits, and **Reset Crop and Trim** removes them.

The export joins the kept parts in order. Pointer smoothing, motion blur and click highlights never reach across a cut, so a click in a cut part never shows. Audio stays in sync at every seam. **Keep sound** is on by default for new parts and preserves pitch at 0.5×, 1×, 1.5×, 2× and 4×. Turn it off to silence a sped-up or slowed-down part. Older projects without this setting retain their original silence on speed-edited parts. Returning a part to 1× restores normal sound. The shared audio processor mixes recorded and imported tracks before changing speed. Preview playback supports 0.25×–2×; combinations outside that range are labeled **approximate**, while export uses the exact clip speed. Cutting only the first or last part works like a trim. Cuts and speed changes are available for MP4, GIF and WebP on all supported recording platforms.

## Disk space

SnapTray checks the free space where the recording is written before it starts and every few seconds while it runs. The limits follow the recording: room to finish the file, a few seconds of recording, and, with preview on, room for an exported copy.

- **Before starting**: if there is almost no room, the recording does not start and says how much is free.
- **Low space**: one warning with an estimate of the minutes left (or the free space when there is no estimate yet); the tray tooltip says "low disk space". Freeing space clears it.
- **Almost full**: recording stops on its own, the file is finished normally, and everything recorded so far is kept. It is not discarded.
- **Unknown**: if the free space cannot be read, SnapTray says so once and keeps recording; it is not treated as unlimited.

Exports from the preview check for room for the new file first, and saving to another drive checks the destination. If there is not enough room, nothing is deleted: free up space or choose another location and save again. Write errors (for example an unplugged drive) are still reported even when the free space looked fine.

## When a recording is interrupted

If something outside SnapTray ends a recording, it stops the same way as pressing Stop: the file is finished, the preview (or save dialog) opens, and everything recorded so far is kept. A notice says why it stopped:

- the recorded screen was disconnected;
- its resolution, scaling or orientation changed (the output keeps one fixed size, so SnapTray stops instead of distorting the video);
- screen recording was stopped from the system's own controls, the permission was revoked, or capture stopped working;
- the disk is almost full (see above).

If several of these happen at once, the recording still ends only once and the first reason is reported. If the microphone is unplugged while recording, the recording continues without it and SnapTray says so; it never switches to another microphone on its own. If the file itself cannot be finished, SnapTray says whether a playable part was kept (on Linux it can be recovered from the tray menu, see below). A recording is only deleted when you choose Discard.

## The pointer in recordings

The recorded video does not contain the mouse pointer. While a recording that opens in the preview runs, SnapTray keeps a separate record of the pointer next to it: where it was, what it looked like, and when buttons were pressed. Keyboard input is only recorded if you separately enable shortcut hints. The pointer track stays with the source recording. Saving an editable project keeps both. Otherwise SnapTray deletes the temporary recording and track when you save or discard. It is what later editing features use to show, enlarge or highlight the pointer.

On Linux (X11), Windows and macOS it includes the pointer's shape and clicks. On Windows, buttons are read with a mouse hook that only listens: clicks are never blocked or changed, and not noticeably delayed. Clicks that a program injects are left out; this includes your own clicks when a remote-control tool, button remapper or some tablet drivers deliver them that way. If the record cannot be written, the recording itself is not affected.

On macOS, mouse monitoring uses AppKit's global and local mouse monitors when Input Monitoring has not already been granted. These mouse-only monitors do not request permission; Apple restricts keyboard monitoring separately ([event monitoring documentation](https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/EventOverview/MonitoringEvents/MonitoringEvents.html)). When Input Monitoring is already granted, SnapTray uses a listen-only event tap. The fresh-install permission flow, mixed Retina displays and system button swapping still need the [Mac device checks](../developer/recording-sync-matrix.md#macos-pointer-probe-322).

SnapTray observes mouse button presses without changing or consuming them. Input Monitoring is only requested if you turn on shortcut hints. A pointer that an application hides, for example over a full-screen video or while you type, is recorded as hidden and is not drawn in the export.

Clicks on SnapTray's recording controls, tray icon (when its geometry is available), and open tray menus are excluded from click highlights and Auto Zoom. A drag that starts in another application keeps its release even if it ends over SnapTray. The click and its release are excluded together; click-through recording borders and pinned images do not block clicks on the content beneath them. Recording diagnostics and the pointer report include the number of presses skipped on SnapTray UI.

### Pointer effects in the preview

When a recording has this record, open **Pointer** in the inspector's Project settings. What you see in the preview is what the export draws, through the same crop and trim:

- **Pointer**: show or hide the mouse pointer in the exported video.
- **Size** (1×, 1.5×, 2×, 3×): draw the pointer larger.
- **Smooth** (Off, Low, Medium, High): smooth out a shaky path with a spring that anticipates movement and clicks, with tighter tracking during drags. Clicks stay at their recorded positions and times. Off preserves the recorded path and remains the default. Seeking and exporting use the same precomputed path; smoothing never reaches across a cut. Existing projects with smoothing enabled also use this improved model when reopened and exported, so their pointer paths can differ from earlier exports.
- **Clicks**: choose Off, Ring (the original highlight), Ripple (two expanding rings), Spotlight (a soft glow with a slightly darker surround), or Burst (outward rays). Effects stay at the actual click position and never cross a cut. Needs recorded clicks (Linux, Windows and macOS).
- **Click color**: use the default white with a dark outline, yellow, red, blue, or a custom `#RRGGBB` color. Turn on **Different right-click color** to give right clicks their own color; otherwise all buttons share one color.
- **Press bounce** (Off, Low, High): briefly shrink the pointer around its tip, hold it slightly smaller while dragging, and restore its size on release. It combines with Pointer size; motion-blur trails keep their original size. Off is the default. Older recipes retain their original Ring or Off setting, default colors, and no bounce.
- **Pointer** also includes these effects, all off by default:
  - **Hide When Idle** (1 s, 2 s, 5 s): fade the pointer out once it has not moved for that long. It fades back in just before it moves or clicks, so it is always visible at a click, and click rings are never hidden.
  - **Motion Blur** (Low, Medium, High): a short trail behind a fast-moving pointer. A resting pointer is drawn sharp.
  - **Still End** (0.5 s, 1 s, 2 s): hold the pointer still for the last moments of the exported clip, so moving to the stop button is not shown. It follows the trim end.
  - **Hide Pointer Here** hides the pointer (and click rings) for two seconds from the playhead. Hidden ranges are shown on named pointer lanes; click one to type its start and end, or delete it.

Your last choices are remembered (hidden ranges belong to one recording and are not), and they can be undone like crop and trim (**Reset Crop and Trim** keeps them). Drawing the pointer means the video is re-encoded when saved; with the pointer hidden and no other edits, an unedited recording is still saved without re-encoding. Pointer effects are available for MP4, GIF and WebP on all supported recording platforms.

### Pointer cleanup and looping

**Pointer style** offers **Recorded** (the default) and **Crisp**. Crisp redraws recognized standard pointers from SnapTray's own vector artwork when enlarged beyond 1.25×; custom or unrecognized pointers keep their recorded bitmap and hotspot.

**Steady pointer shape** hides shape changes shorter than 250 ms, except near a click. **Straighten path** (Off, Low, High) reduces small bends before smoothing; it requires smoothing and preserves clicks, shape boundaries and dragging. Both options are off by default and restart at each kept clip.

For GIF and WebP, **Loop back** returns the camera and pointer toward the first frame during the final 700 ms, including a final 120 ms hold. It stays within the last kept clip, so a short clip may use a shorter return. The pointer returns only if both ends are visible inside the crop; hidden ranges prevent a return; **Still ending** freezes the departure position before the loop return. This setting does not affect MP4.

### Shortcut hints

SnapTray can show the shortcuts you pressed while recording, for tutorials ("Ctrl + C", "Ctrl + Shift + T"). Keys are **never recorded unless you switch it on** before the recording: in the setup shown before recording (**Record shortcut keys**), or in Settings > Recording (**Record keys**). While keys are recorded, the tray status says so.

- **Shortcuts only** (the default once switched on) keeps keys held with Ctrl, Alt or the logo key (Win on Windows, Super on Linux), and keys such as Enter, Esc, Tab, the arrows and F-keys. Plain typing, Shift+letter included, is not kept.
- **All keys, including typed text** is a separate choice. Do not use it while entering passwords.

The key track contains no window titles or application names. An editable project keeps this track alongside the original recording, including after another export. Without a project, saving or discarding deletes the temporary recording and key track. The exported video shows any shortcut hints you chose to display. Keys pressed while the recording is paused are not kept. Keys are read passively on Linux X11, macOS and Windows. macOS asks for Input Monitoring permission only after you opt in; secure input suspends key recording. Windows suppresses keys when the focused control reports a password field, and when that check fails or focus changes during the check; a shortcut that moves the focus itself, such as Alt+Tab or Alt+F4, is still kept when it was pressed outside a password field. With All keys on Windows, keys an input method is composing (Chinese, Japanese, Korean and similar) are not kept where the input method reports its state, since they are not the text typed; shortcuts and keys such as Enter still are. Some input methods do not report it, so keep All keys off when that matters. If the probe cannot start, a warning explains that key hints are unavailable and the recording continues. Applications that do not expose protected fields cannot always be detected; keep All keys off when entering sensitive text.

In the preview, **Keys** in Project settings (enabled when the recording has keys) draws them into the export: **Keys: On/Off**, **Place** (bottom, bottom left, bottom right, top), **Size**, **Dark/Light**, and how long a hint stays (1, 1.5 or 2.5 s). Keys pressed close together show together, and a repeated shortcut shows once with a count ("Ctrl + Z ×3"). Hints follow cuts (#185): keys in a cut part never show. Hints are drawn for MP4, GIF and WebP.

### Zoom and pan

Full-screen recordings often make buttons and text small once shared. The preview can zoom in on parts of the recording:

- **Auto Zoom** zooms in where you clicked or dragged: nearby clicks share one steady zoom, a far-away action pans across, and the view goes back to the whole picture when nothing happens. It needs recorded clicks (Linux, Windows and macOS); the camera follows actions spread across the screen while retaining magnification. Running it again replaces the automatic zooms but keeps the ones you added or changed.
- Auto Zoom ignores clicks in deleted clips and starts a separate group at every cut. Lead-in and hold times follow the exported speed. Clicking a text field keeps the view close while the pointer stays there (up to six seconds); menu interactions can keep the next click in the same group. When keys were recorded, continuous typing can extend a hold up to fifteen seconds. **All keys** provides more typing information than **Shortcuts only**, but the recording privacy defaults are unchanged.
- **Automatically add zooms to new recordings**, in Settings > Recording and the recording setup, is off by default. When enabled, the first preview of a new recording adds zooms using its initial crop. Undo removes them in one step; reopening a project or recovered recording never applies them again. The notice can turn off the setting for future recordings while keeping the current zooms. Applying effects requires re-encoding on export.
- **Add Zoom** adds a two-second, 2× zoom at the playhead, centred on the pointer when it is known.
- Zooms appear in the Zoom lane. Click one to edit it: choose 1.5×, 2×, 2.5× or 3×, type its start and end, or click the video to move its centre. **Less motion** makes all zooms smaller and slower without direct pans, **Zoom effects** turns them all off without deleting them, and **Delete zoom** removes one.

Zooming in and out changes the size evenly from start to finish, and a pan between zooms far apart pulls back a little on the way so you can see where it goes. The preview shows exactly what the export draws, and zooms can be undone like other edits. A zoom never shows anything outside the recording or the crop. Recorded keys can extend an existing click-generated zoom while you type; they never create a zoom by themselves. **All keys** provides more timing information than **Shortcuts only**, without changing the default privacy setting. Scrolling does not trigger automatic zooms. Zooms are available for MP4, GIF and WebP.

**Camera motion blur** offers Off, Low and High. It softens camera motion using nearby output times inside the same kept clip. Masks are applied first, while the pointer, keys and screen overlays stay sharp. **Less motion** disables camera blur. The default is Off.

### Follow cursor during zoom

New automatic zoom segments follow the recorded cursor while retaining their zoom amount. Select a zoom segment and enable **Follow cursor** to use this for a manual segment. Small movements inside the central area leave the camera still; larger movements pan smoothly, with edge alignment and click visibility taking priority. The camera follows the same smoothed pointer position used by cursor effects.

The option requires cursor sidecar data. **Less motion** disables following and keeps each segment at its initial focus. Existing saved recipes retain their fixed focus until following is enabled. Changing this option marks the segment as manual, so regenerating automatic zooms preserves it. Cuts restart the camera in the next kept part, and seeking uses the same precomputed path as export.

### Masking sensitive areas

Before sharing, cover account names, chats, notifications or other private content with **Add Mask**. A mask starts over the middle of the picture for the whole recording; drag it to move it and drag its corner to resize it. While it is selected you can choose:

- **Solid**: covers the area with black. This is the default and the only style that removes the content.
- **Pixelate** or **Blur**: weaken the detail. They do not guarantee that text or faces cannot be recognised or recovered; use Solid for anything that must not be seen.
- **Whole Recording**, or a start and end time for the mask.

Masks are burned into the exported MP4, GIF or WebP, and the preview shows them on the real picture, before any crop or zoom, so a zoom never uncovers what a mask hides. Each mask starts a fraction of a second early so no frame shows the content as it begins. Masks can be undone like other edits; **Reset Crop and Trim** keeps them.

**Masks are only in the exported file.** Editable projects keep the unmasked source, including after another export. Without an editable project, SnapTray deletes the temporary source after a successful save. Canceling or a failed save leaves it available in the preview. SnapTray never uploads recordings. If the selected format cannot draw masks on your system, SnapTray refuses to export and says so, instead of saving a file without the masks. Masks are not tracked automatically: if the content moves, add masks for each time range.

### Text and images

**Add Text** puts a title or caption on the video for three seconds from the playhead; **Add Image** adds a picture file (PNG, SVG, JPEG, WebP), such as a logo, for the whole recording. Overlays appear as bars at the bottom of the timeline; click one to edit it:

- Text: type it in the box (several lines are fine), choose a font (Default uses the system font), make it smaller or larger, pick a colour, a dark or light box behind it, and the alignment.
- Image: smaller or larger, and its opacity.
- Both: drag it on the video to move it, drag its corner to resize it, show it for the whole recording or type a start and end time, or delete it. Overlays fade in and out.

Overlays sit on the exported picture: they keep their place through a crop and do not zoom with it, and masks never cover them. An image is read once when you add it, so deleting or moving the file afterwards does not affect the export. Overlays can be undone like other edits; **Reset Crop and Trim** keeps them. They are drawn for MP4, GIF and WebP. The font family is saved with editable projects; if it is unavailable on another computer, Qt uses a fallback font. The watermark from Settings is still added while recording, as before; overlays do not replace it.

### Shapes and numbered steps

Choose Arrow, Rectangle, Ellipse, Line, Highlight or Step number from **Add effect**, then drag on the preview. Select the shape to move it, adjust its endpoints, color, line width, arrow style or number, and set its time range and fades. A completed drag is one undo step; Escape cancels an unfinished drag. Shapes have their own timeline lanes and can overlap.

**Content — follows zoom** anchors a shape to source pixels, so crop and camera motion affect it. **Screen — fixed position** keeps it over the final picture. Changing coordinate space preserves the shape's current visible placement. Content shapes are drawn after masks and before camera effects; screen shapes are drawn with the other overlays. Both appear in MP4, GIF and WebP exports and are kept in editable projects.

### A frame around the video

**Canvas** in the preview puts the exported video on a background, like Beautify does for screenshots. The first time it starts from your screenshot Beautify look (switched off); after that, your last frame for recordings is remembered. It can be undone like other edits, and **Reset Crop and Trim** keeps it.

- **Background**: one of the gradient presets, white, black, **Blurred Video** (the video itself, blurred, behind it) or **Image…** (a picture file).
- **Saved styles**: the styles you saved in screenshot Beautify, and any saved here with **Save style…**, are one list. Click one to use it; **Rename** and **Delete** act on the style the frame matches, and are shown only then. Applying a style keeps a **Blurred Video** or **Image…** background, which belong to recordings only; the style's color or gradient is kept beneath it. A style's sizes follow the video: a style from Beautify has the pixel sizes it has on screenshots on a video 1440 px on its shorter side, and grows or shrinks with larger or smaller videos.
- **Padding**, **Corners** (None, Small, Medium, Large), **Shadow** and **Border**. Sizes follow the video, so a frame looks the same on a small or a 4K recording. A saved style with other sizes shows **Custom**.
- **Ratio**: Auto, or 1:1, 16:9, 4:3, 9:16, 2:1. The background fills the extra space.

The frame makes the exported file larger than the cropped picture by the padding (and the ratio); MP4 export options then scale the framed video. It is drawn last, around a picture that already has its masks, zoom and pointer, and a blurred background is made from the masked picture, so nothing a mask hides shows around it. The preview shows the frame except while you edit the crop or compare with the original. The frame is available for MP4, GIF and WebP.

## Recovering unsaved recordings

SnapTray keeps a small record next to each recording until it is saved or discarded. If SnapTray stops before that (a crash, power loss, or quitting with an unsaved preview open), the next start shows a notice, and **Recover Recordings** in the tray menu lists what was left. Each entry shows when it was recorded, how much of it can be played, and whether audio that should be there is missing. **Recover** opens it in the preview so you can save it; **Discard** deletes it; **Later** keeps it for next time. Files waiting here are never removed by SnapTray's routine clean-up of old temporary files.

On Linux, you can save recovered GIF and WebP recordings or discard any entry without installing FFmpeg. For MP4, choose **Set Up** if the tools are missing.

If checking a recording times out on Linux, choose **Retry** to scan again. SnapTray keeps the file while you wait.

On Linux, recordings are written in fragments, so an interrupted recording can usually be recovered up to its last fragment (about every two seconds of video). This depends on the disk and when the system last wrote to it, so it is not a guarantee. On macOS and Windows an interrupted recording cannot be played yet and is listed only so you can discard it; a recording that finished normally but was never saved can be recovered on every platform.

## Recovering unsaved edits

Recording Preview saves a local draft after about 750 ms without an edit. This covers new recordings and changes to existing projects, including masks, cuts, crop, audio, appearance and export choices. The draft keeps its own background image and uses the recording’s local audio assets. A normal application quit flushes pending edits. A crash during the delay or during a write can lose the latest changes.

When you reopen the recording, choose **Restore** to resume editing, **Discard Draft** to open the last saved version, or **Cancel** to keep the draft and leave the recording closed. The preview waits for your choice before showing the video. An incompatible or damaged draft, or one associated with a different source, can be kept or discarded. Explicitly saving or discarding clears the draft. A write error leaves the current edits in the preview and offers **Try Again**.

## Editable projects

Normally the recording is deleted once its file is saved. Turn on **Keep editable projects** in Settings > Recording (off by default) to keep it with your edits instead: crop, trim, cut parts and speeds, pointer, zoom, masks, frame, shortcut hints, text and images, the audio mix, and the export format and MP4 options. From the tray menu, open [Library](/docs/region-capture/#library) and select **Recordings** to see the kept projects with a thumbnail, length, size, date and the file saved from each. **Open in Editor** brings one back into the preview with every edit as you left it; saving again exports a new file and updates the project. Closing a project without saving keeps it as it was last saved. Projects are kept when you save from the preview, so the setting needs **Show preview**. An active image background must be readable and is copied into the project, so moving or deleting the original image does not change the saved project. A previously selected image is not required when the image background is disabled. If a project cannot be kept or updated (for example, the disk is full), the saved file stays and the recording stays open in the preview, so nothing is lost; save again to retry. Saving a new project uses hard links on supported filesystems to avoid copying the recording. Across volumes or on filesystems without hard links, it temporarily needs space for another copy. Interrupted cleanup of a failed save is retried the next time a new project is saved. If the message says the image could not be read, select a different background image or disable the image background before retrying. Failed project updates retain the previous saved edits and background. Saving into the projects' own folder is refused.

A project holds the **full screen recording**, including anything you blurred, masked or cropped out, plus its pointer, keys and separate audio tracks, so it uses disk space and contains what the saved file leaves out. It stays on this computer in SnapTray's app data folder and is never uploaded. **Delete Project...** in the Library asks first, then removes a project (the file you saved from it stays). The Recordings section repeats that projects keep the full recording, and how long unchanged ones are kept, and **Delete projects not changed for** removes old ones automatically after 7, 30 or 90 days. Projects are separate from recordings waiting for recovery; neither one ever removes the other's files.

Projects retain one previous valid manifest as `manifest.prev.json`. If the current manifest is missing or corrupt, the Library opens the previous saved edits and labels the recovery. Read-permission or other I/O failures do not trigger a fallback. If both copies are unusable, the folder remains visible. You can show the folder or delete it. When the recording can be read, choose **Recover** to review the source before making a separate copy. The original stays in place. SnapTray cannot verify the ownership of adjacent files from a damaged manifest, so this copies only the video and embedded audio. It excludes separate key, pointer and audio files. An existing recovery copy can be reopened with its edits when the source and copy match and neither has unverified attachments.

Automatic cleanup skips unreadable projects, projects opened from a backup, projects without a trusted modification date, open projects and projects with pending drafts. Newer manifest versions are left untouched.

The backup includes embedded overlay images, so that portion of a project's storage can double. The previous recipe's background image is also kept until it is no longer needed by either manifest.

## When recording can't keep up

If the computer cannot encode frames as fast as they are captured for several seconds in a row, the tray tooltip says "dropping frames" until it recovers. A short hiccup or an unchanging screen does not count. Lowering the frame rate in Settings > Recording usually helps.

Recording warnings never appear on screen while you record, so they cannot end up in the video. The latest one is shown in the tray tooltip, and all of them appear in one notification when the recording stops.

After a recording, **Copy Recording Diagnostics** in the tray menu copies a short text summary (frames captured, encoded and dropped with the reason, queue and encode times). It contains no images, audio, window titles or file names, and nothing is sent anywhere.

## Saving and cancelling

In quick mode, cancelling the save dialog or declining to replace a file keeps the finished recording. Open **Recover Recordings** from the tray menu to save it later or discard it.

While MP4, GIF, or WebP is being exported, the preview shows what it is doing: converting (with a percentage), writing the file, or saving. **Cancel** stops any of them between frames. Your recording, its crop, and its trim stay, so you can change them or pick another format and save again.

The recording is only removed once the file is saved. If you cancel the save dialog, or the file cannot be saved, the preview stays open with everything you had. Use **Try Again** or **Export…** to save again. If you close the preview window or quit SnapTray from the tray menu during an export, SnapTray asks whether to keep exporting or cancel it.

## Output formats

| Format | Typical use |
|---|---|
| MP4 (H.264) | Tutorials, long recordings |
| GIF | Short looping demos |
| WebP | Lightweight animated snippets |

### MP4 export options

With MP4 selected, the **Export…** panel sets the exported file, with its size, frame rate and an estimated file size below the choices and beside **Export…**:

- **Size**: Original, 1080p, 720p or a custom width. The aspect ratio is kept, and the video is never made larger than it was recorded (or cropped).
- **Frame rate**: Original, 60, 30 or 15 fps, never above the recording's own rate.
- **Quality**: Default (the quality from Settings > Recording), Low, Medium or High.
- **Codec**: Windows exports H.264, without requiring an additional codec purchase. On macOS and Linux, HEVC is also offered when the system can encode it; it makes smaller files at the same quality but does not open in some older players. If the HEVC check fails on Linux, choose H.264 or select **Check HEVC support again**.

The estimate is the target bitrate over the exported length, so the real file is usually a little smaller. Your last choices are remembered. Choices that change nothing for a recording (for example 1080p for a 720p recording) keep an unedited recording on the fast path, saved without re-encoding. Pointer effects, zooms and masks are drawn on the full-size picture before it is scaled, so they stay in place in a smaller video. Size, frame rate and quality options are available on macOS, Windows and Linux. Previously saved HEVC export choices use H.264 on Windows.

### GIF and WebP export options

GIF and WebP remember their own **Size**, **Frame rate**, **Quality** and **Loop forever** settings. Keep the original dimensions, limit the longest edge to 1280/960/640/480 pixels, or enter a custom width; exports never enlarge the picture. Frame rate can follow the source or use 30/20/15/10 fps. **Smaller file (slower)** enables additional WebP compression. GIF always coalesces repeated frames; its holds are bounded to five seconds per encoded frame, preserving the overall duration.

The actual file size is shown after export, with sharing advice above 10 MB and a stronger warning above 25 MB for either format. These controls apply to the editor. Quick mode continues to record directly at the configured recording dimensions, frame rate and quality. Both formats are silent.

## Audio options

Audio capture is available for MP4 recordings when supported by the current platform and source:

- Microphone
- System audio
- Mixed capture

GIF and WebP exports are silent.

### Microphone and system audio after recording

When a recording that opens in the preview has both the microphone and system audio, SnapTray also keeps each of them on its own next to the temporary recording, on the same timeline as the video. The video still has the usual mixed sound, so nothing changes unless you want it to.

In the preview, **Audio** (MP4) sets each one for the export:

- **Microphone** and **System Audio** volume in 6 dB steps from −24 to +12 dB, and **Mute** for either.
- **Reduce Noise** turns down hiss, hum and room noise between words on the microphone (a high-pass filter and a soft noise gate). It uses very little processor time.

The preview plays the new mix as you change it. With everything at 0 dB and nothing muted, the recording is saved as recorded. A changed mix re-encodes the sound, and stays in sync with the video, cuts and speed changes included (with pitch preserved when **Keep sound** is on). Editable projects and crash recovery keep the two tracks alongside the recording. Otherwise the tracks are deleted with the temporary recording. Recordings with only one source, or made before this, have just the mixed sound; the Audio category explains why separate-track controls are unavailable. GIF and WebP have no sound, so Audio is available only with MP4. Separate tracks are supported on macOS, Windows and Linux. Older recordings with only a mixed track prepare a local audio cache when imported audio or clip speed changes need the shared preview mixer.

### Add music or narration

With MP4 selected, **Add Audio…** imports an MP3, M4A/AAC, WAV, FLAC or Ogg file when the platform decoder supports it. Unsupported files show an error without adding an empty clip. Each file is limited to 30 minutes and 512 MB; a project can contain up to 128 clips and 4 GB of imported PCM assets.

The new clip starts at the playhead. Move or resize it on the audio lane, or set exact start/end times in the inspector. Adjust volume, source offset, fade in/out and **Loop audio** there. Multiple clips mix with the recording and follow cuts and speed changes. Brief fades soften loop boundaries. GIF/WebP keep the clip edits but cannot play or export them.

Imported files are decoded into an owned local sidecar, so moving or deleting the original file does not break the recording. Editable projects and crash recovery keep these assets; deleting a clip is undoable, so its cached data stays until the project or recording is discarded. Automatic background-music ducking is not included.

### Check audio before you record

Turn on **Show setup before recording** in Settings > Recording to see a short setup each time you record. On setups with more than one display it appears anyway when you pick the screen. It shows the screen, the microphone and its input device, system audio, and a summary of the output format, preview, and countdown. Changes are saved, so later quick recordings use them.

Click **Test Microphone** to see a live input level. The microphone is only opened while the test runs and is released when you stop the test, start recording, or cancel. Nothing is played back. Silence shows as an empty meter and does not stop the recording.

If a saved microphone is disconnected, it is listed as "Not connected". Reconnect it and click **Retry**, choose another input or turn the microphone off. Select **System Default** explicitly to use the default microphone. Denying microphone permission cancels startup, including when system audio is also selected.

### Audio status while recording

On macOS and Windows, drag the grip or the space beside the timer to move the control bar. The timer stays in the same place when you pause. The red square on the right stops recording. Hover over the audio indicator for separate microphone and system audio details. An amber warning identifies a partial loss. A clock means the audio status is still pending. The crossed-out speaker means audio was switched off.

When space allows, the bar shows the recording area in logical screen units and the target frame rate. In edit mode this area includes the full screen even when a starting crop is selected. The audio indicator describes the recording. GIF and WebP exports have no sound.

The tray or menu bar tooltip lists the microphone and system audio separately for the whole recording: Recording, Starting, Off, Permission denied, Device not found, Unavailable, or Not supported by GIF/WebP. If audio falls back during a recording (for example to system audio only), the tooltip keeps showing it after the notification is gone.

On Windows, WASAPI starts asynchronously and uses event notifications with a timeout for silent sources. A restored source fades in over 5 ms. Invalid packet timestamps are appended contiguously for up to two seconds before a recorded realignment. **Copy Recording Diagnostics** includes per-source gaps, trimmed frames, timestamp errors and realignments, without audio content. Changing the system's default output device during a recording does not automatically move capture to the new device.

## Export and project retention

In **Export**, check the output size, duration and project retention. If retention changes while the panel is open, review the updated notice and press Export again. A retained project contains the original, including content hidden by masks or cropping. Choose a destination separate from the project and its source.

If the file was saved but the project could not be created or updated, the editor stays open with your changes. The message shows the saved file location. A cleanup warning lists any remaining temporary files. Retrying cleanup does not export the video again.

## Quality tuning

Open Settings > Recording and adjust frame rate, quality, countdown, and preview behavior.

The quality slider sets the quality of the saved video. When preview is on, the recording itself is captured at high quality so trims and crops do not lose detail; saving converts it to the selected quality, or keeps the file as is when it is already small enough. If the drive holding temporary recordings has less than about ten minutes of high-quality space free, SnapTray records at the selected quality instead and shows a warning. With preview off, recordings are written directly at the selected quality.
