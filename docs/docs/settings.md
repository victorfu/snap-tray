---
last_modified_at: 2026-12-26
layout: docs
title: Settings
seo_title: "SnapTray Settings: Capture, Pin Windows, Saving, Recording and Text Recognition"
description: Tune capture, pin windows, saving and watermarks, platform-specific recording and text recognition, hotkeys, and updates.
permalink: /docs/settings/
lang: en
route_key: docs_settings
doc_group: workflow
doc_order: 4
---

## Settings pages

Pages are grouped by task. Every page except About starts with a title and a
sentence saying what it covers. Updates and About sit below a divider.

Screen recording is available on macOS, Windows, and Ubuntu 22.04 X11. OCR requires macOS or Windows.

### General

Launch at startup, display language, app theme, and CLI install/uninstall.

On macOS, this page also shows Screen Recording and Accessibility permission status with one-click system settings shortcuts.

### Capture

- **After Capture**: what `After full screen capture` does (copy, save, or open the editor).
- **Region Selector**: the cursor companion (Off by default, Magnifier, Beaver, Rulers, or Smart Focus) and shortcut hints.

The three screenshot options start off. You can show the action card, copy each screenshot, and save each screenshot to the configured screenshot folder independently. The card shows the latest screenshot for six seconds. Hover over it to pause. Use **…** to pin it, reopen its annotations from history, or beautify it. Starting another capture dismisses the card.

**Copy screenshots as** defaults to **Image**. Choose **Image and PNG file** to paste the same finished screenshot into an image editor or a file manager. Choose **PNG file** when a receiver needs a file by itself. This setting also applies to CLI screenshot copies.

SnapTray stores a separate PNG for each file copy. Closing the pin, quitting SnapTray, and restarting keep the file available. On X11 the tray serves GUI copies while running and hands the active file copy to a background owner on normal exit. CLI copies start that owner immediately. The owner exits when another application takes ownership or the X session ends. A clipboard manager controls which formats it keeps when it takes ownership.

SnapTray checks for expired files at startup and before a file copy. It removes files older than seven days when the current clipboard no longer references them. Files retained only in a clipboard manager’s history can therefore expire. If the clipboard cannot be read, SnapTray tries cleanup again at the next startup or file copy. On X11 it also checks expired files from terminated local displays. Remote display stores are checked when that display is used again. Each store has a 512 MiB limit (per X display on Linux). When space is needed, SnapTray removes the oldest unreferenced screenshots first, even within seven days. If it cannot free enough space safely, the file copy fails and the current clipboard stays available. Use **Image** to copy without writing a PNG.

### Pin Windows

Adjust the default opacity and hover over the sample to preview **Show controls on hover**. Use − and + to set each opacity or zoom step from 1% to 20%.

### Recording

Frame rate, default output format, preview-first export behavior, audio source/device, and countdown.

### Saving

- Expand **Save Locations · Filename Format** to choose folders and edit the filename template. A warning next to the preview tells you when a template falls back to the default name.
- Auto-save and **Remember last folder**: with it on, Region, Pin, Beautify, and Library Save As dialogs reopen in the folder of the last successful manual image save. Auto-save continues to use the Screenshots folder.
- Expand **Watermark** to choose an image and preview its scale, opacity, margin and position on a sample. The two switches control whether screenshots and recordings use it.
- **Library**: how many screenshots the Library keeps. When there are more, the oldest are removed from the Library; files you saved stay where they are.

### Text Recognition

Select a language and use the arrows between the lists to add or remove it. Drag to reorder selected languages, or focus that list and use Ctrl+Up or Ctrl+Down (Command on macOS). English can move but must stay in the list. Choose whether to copy recognized text immediately or review it first.

### Hotkeys

Centralized hotkey editor by functional category. Each shortcut can be reset, and **Restore All Defaults** resets them all.

### Updates

Current version, auto-check interval, last-checked status, and manual check now.

### About

App name, version, copyright, author, and website link.

## Customize the toolbars

Open **Capture → Toolbar** or **Pin Windows → Toolbar** to preview the tools that are shown. Choose **Customize…** and click a tile to show or hide its tool. The preview and open windows update immediately. Choose **Done** or press `Esc` to close the panel. Each toolbar has its own **Reset to default** button. Hidden tools also disappear from **More**. The order stays fixed, and Screen Canvas keeps its own toolbar.

**Always shown** marks Undo, Redo, Save and Copy on both toolbars, plus Pin in Region Capture. Send Image to Device appears on the toolbar only when device sync is enabled. Only tools supported on your platform appear in the panel.

On macOS 14 or later, **Remove Background** is available on both toolbars. Hiding it leaves the Pin Window context menu action available. If removal is active in Region Capture, the button stays visible until you turn removal off.

## Find and reset settings

- **Search settings** at the top of the sidebar (`Ctrl+F`, or `Cmd+F` on macOS) finds settings by name, by section (for example "watermark"), by page, and finds hotkeys by action name. Use `Up` and `Down` to choose a result, then `Enter` to reveal it. SnapTray highlights the row and focuses its available control. Press `Space` to change a focused switch. Use Find again to edit the query or `Esc` to clear it.
- Settings save as soon as you change them. When a setting differs from its default, a **reset** button appears to the left of its name; it restores that one setting. Hotkeys keep their own **Reset** and **Restore All Defaults**. Settings that depend on your system or a choice only you can make, such as language, theme, start on login, the input device, the watermark image or the OCR languages, have no reset button.

## Recommended baseline profile

- On macOS, Windows, and Ubuntu 22.04 X11, 30 FPS MP4 for standard tutorials
- Dedicated folders for screenshots and, where available, recordings
- Auto update checks enabled daily

## Next step

Use [Troubleshooting](/docs/troubleshooting/) if any permission or output issue appears.


### Linux AppImage updates

Signed Linux AppImage builds can check for updates from the tray menu or the
Updates settings page. Review the version and release notes, choose **Download
Update**, then **Restart and Update** when ready. **Later** keeps the verified
download for a future session. Automatic checks follow your configured interval;
download and installation require confirmation.

Keep the AppImage in a writable directory with space for the download and a
backup. If an update fails, the existing version is preserved or restored; use
**Discard Download** to clear a failed pending download and check again. You can
also download a release manually. Older unsigned AppImages need one manual
upgrade to a signed build before in-app updates are available.
