# Changelog

All notable SnapTray release changes are documented in this file.

This changelog is curated for release notes. GitHub Releases and the website release pages use the matching version section for release copy.

## [Unreleased]

### Fixed

- On Windows with more than one monitor, dragging a Region Capture selection along a screen edge that touches another monitor now reaches the corner instead of stopping where the other monitor ends.
- On Windows, including with a single monitor, resizing a Region Capture selection to the edge of the screen now reaches the edge when you grab a handle a few pixels outside the selection. Previously it stopped short by those few pixels.
- On macOS, a new pin keeps keyboard focus when you open and close Device Sync settings during a capture. Focus returns to your previous app when you finish a capture after cancelling a save, even if you switched apps while the save dialog was open.
- Pins opened from an image file are saved and copied at the image's full resolution instead of the size shown on screen.
- Device Sync reduces a picture that is too large to send instead of refusing it.
- Text and emoji stickers stay sharp when you enlarge them or export a pin at a higher resolution.
- On macOS, the controls that appear when you point at a pin no longer take keyboard focus from the app you are using.
- On macOS, focus returns to your previous app when you close the Library or finish a capture started from it.
- On macOS, notifications and the card shown after a capture no longer take keyboard focus from the app you are using.
- On macOS, you can keep typing in your app when a recording starts. The recording controls no longer take keyboard focus, even when you click them, and focus returns to your app after the recording setup and countdown, or when you cancel them.
- Region Capture now closes if the screen resolution or scaling changes while you are selecting, instead of staying open out of position.
- Tooltips on the recording controls and the controls shown over a pin no longer disappear when you move the pointer from one button to the next.
- On macOS, a pin no longer moves up slightly the first time you change its zoom or opacity or start Live Update.

## [1.0.76] - 2026-12-26

### Added

- On macOS and Windows, assign **Quick OCR** in Settings → Hotkeys → Capture to recognize text as soon as you finish selecting an area. Use **Select Text in Image** to highlight and copy individual passages from captures and pinned images.
- Preview and copy OCR results with the original layout, code indentation, or table formatting for spreadsheets, Markdown and HTML.
- Navigate the Region Capture toolbar with the keyboard. Press `Tab` to reach it, the arrow keys to move, `Enter` or `Space` to activate a button and `Esc` to leave it.

### Improved

- **Device Sync on macOS:** SnapTray now stores device keys in owner-only files without additional encryption and no longer accesses Keychain. If your keys were encrypted with Keychain, pair your devices again.
- Device Sync shows which device you are about to remove and asks for confirmation.
- On Windows, Region Capture opens faster and its toolbar appears sooner after you finish a selection.
- If a scrolling capture stops early, SnapTray keeps the portion it successfully stitched.
- Capture and pin toolbars suggest actions for recognized content. You can also reach these actions from the overflow menu.

### Fixed

- The Region Capture eyedropper now displays the frozen screenshot inside the selection window to avoid a blank screen. Notification toasts stay out of screenshots.
- On Windows, the Region Capture toolbar no longer covers the Magnifier or other cursor companions. At 150% display scaling, the frozen screen no longer shifts by one pixel past the middle.
- In-progress text and multi-segment arrows are included when you copy or save an image. Resizing a pin no longer leaves an outdated image in the export preview.
- Quitting during recording now follows the normal stop process. SnapTray preserves recovery information after encoding errors, and dragging a timeline split can be undone.
- QR codes now account for the UTF-8 size of non-ASCII text when checking capacity and encoding the result.
- The annotation alignment setting and hotkey categories are translated. Screen readers can use the rounded corner and aspect ratio buttons beside the size label.
- On Linux, releasing another key at the same instant no longer causes a global hotkey to be missed.
- The Windows installer now checks the Visual C++ runtime installation and cleans up shortcuts left by older versions.

## [1.0.75] - 2026-12-18

### Added

- Device Sync: take a screenshot on one computer and paste it on another over your local network. Pair your own computers once with a six-digit code; pictures between them arrive without asking, are added to the Library, and can go straight to the clipboard. Send from the new **Send to Device** button in Region Capture and Pin Windows, the pin's **Send to** menu, or the **Send to My Devices** hotkey. Device Sync is off by default and opens no network ports until you turn it on in Settings → Device Sync. Device keys are protected by your Windows account, the macOS login Keychain or the Linux keyring. Leaving the group or removing a device asks you to confirm first.
- Receive from Others: turn on receive mode for 10, 20 or 30 minutes so someone nearby can send you a picture, like AirDrop. You accept each one; it is saved to a folder and never copied to the clipboard automatically. Transfers are end-to-end encrypted and never leave your network.
- New `Rulers` cursor companion for Region Capture: rulers along the top and left screen edges mark the cursor position and the selection range in pixels. Region Capture uses a short, open-center crosshair.
- Cursor companions are off by default. Enable Smart Focus in Settings → Capture → Cursor companion. A spotlight follows the pointer. Scroll through nested targets such as buttons, cards and windows, then click to select or drag to draw a custom region.
- Choose Magnifier in Capture settings for pixel zoom, HEX/RGB switching and color copying. The previous color swatch setting now uses Smart Focus.
- Start a Delayed Capture from the Region Capture toolbar. Choose 3, 5 or 10 seconds; the selector reopens with a fresh image and the same selection.

### Changed

- Region Capture now captures one selection at a time. Older multi-region screenshots remain available in the Library to view, copy, export or delete. Reopening one for editing uses the saved result as a single image.
- Hovering or dragging a completed selection now shows the standard arrow cursor instead of the move cursor.
- Auto Blur has been removed, together with its face detection, sensitive-text detection, review dialog, and settings in Settings > Capture. To hide faces or sensitive text, use the Mosaic tool.
- SnapTray no longer bundles OpenCV, which makes the app smaller and faster to build. The Mosaic tool's Blur mode keeps the same look.
- The tray menu groups pin actions under Pin Windows, and recordings open from the Library.

### Fixed

- In Region Capture, the move cursor no longer stays on screen after you finish a text box with `Enter` or `Esc`, and drawing tools keep their own cursor after a right-click starts a new selection.
- Region Capture keeps the size label clear of small selections, places the region controls correctly after the desktop moves the selector, and no longer leaves magnifier trails when the pointer moves to another screen.
- On Windows, the screenshot card stays anchored when dragged across displays with different scaling, and Traditional and Simplified Chinese interfaces use the matching system font.
- Windows recordings start faster, keep a still screen from inflating the file, end at the moment you stop, and release the capture session afterwards. Playback recovers after a reader failure.
- Linux recordings continue on the remaining audio device when another is disconnected. `Ctrl+Alt+F1` to `F12` can no longer be assigned as hotkeys because they switch virtual terminals.
- Copying a file in Finder and pasting it into SnapTray pins the file's image instead of its icon.
- The Measure tool finds hard edges in images that were scaled up to 2x.
- The optional OCR retry for vertical text no longer mistakes a narrow list of Latin words for a vertical column.
- Crop and Cut Out apply at the position where you release the drag, pinned text keeps its color while being edited, and arrows stay attached to their targets after layout changes.
- The Library recovers saved recording projects on first open and keeps rows and the selection in step when sorted by size.
- Settings buttons can be reached with the keyboard, macOS permissions refresh when Settings regains focus, and new profiles start with the default filename template.
- Hotkeys that use Page Up, Page Down and similar keys are saved reliably, and recorded shortcut hints handle Windows AltGr layouts.
- The Windows uninstaller preserves your files, and Microsoft Store installs are detected correctly for updates.
- The CLI reports an error when settings cannot be saved, and non-executable Linux CLI launchers are detected and repaired.

## [1.0.74] - 2026-11-21

### Fixed

- When a region or full-screen screenshot finishes saving, its automatic copy now preserves anything you copied more recently in SnapTray.

## [1.0.73] - 2026-11-21

### Added

- Choose a follow-up action after capture. Copy screenshots as both pixels and a PNG file, or paste local image files from the clipboard to pin them on the current display.
- Adjust a crop before applying it, remove a strip from a pinned image or insert transparent space. On macOS, remove a pin's background with an undoable, on-device operation.
- Use the Measure tool to estimate spacing on hover, snap line endpoints to image edges or measure a box. Arrange multiple pins at their native resolution.
- Select and edit several annotations in one undo step, optionally keep arrows attached to their targets, and review sensitive regions before applying Auto Blur.
- Add an image background to a Beautify layout, adjust transparency and alignment, and reopen the same settings from the Library. Export a resized PNG or JPEG copy with a file-size preview.
- Add timed shapes, numbered steps, music and narration to recordings. Use a private teleprompter while recording and review edits in a filmstrip that respects redactions.

### Improved

- Windows and macOS recordings retain pointer shapes and mouse clicks for Auto Zoom and click highlights. Auto Zoom follows cuts and speed changes, and clip speed adjustments can preserve audio pitch.
- GIF and WebP exports have independent size, frame-rate, quality and looping controls. Unsaved recording edits can be recovered, and project thumbnails reflect saved edits.
- Saving and beautifying pins keeps the interface responsive. Closing a pin with unsaved edits now prompts for a decision.
- OCR preserves CJK spacing and offers an optional retry for a single column of vertical text.

### Fixed

- The Library detects missing or damaged annotations before reopening a screenshot, so a damaged entry cannot expose pixels hidden by a mosaic or blur.
- Scrolling captures handle sticky sidebars and changing overlaps more accurately and report rejected exports.
- Capture stops if the selected display disappears, and recording and Live Pin show localized display-selection errors.

## [1.0.72] - 2026-11-09

### Improved

- Removed the purple background behind the rightmost action buttons in the capture and pin toolbars for a cleaner appearance.

## [1.0.71] - 2026-11-09

### Fixed

- Fixed Linux AppImage release packaging failing due to a missing application icon by including the PNG icon and its desktop integration link.

## [1.0.70] - 2026-11-09

### Added

- Added a unified Library for screenshots and editable recording projects, with thumbnails and filters for finding previous captures.
- Expanded the recording editor with timeline cuts and speed changes, precise crop and trim controls, undo/redo, text and image overlays, and sensitive-area masks applied to exports.
- Added automatic and editable zoom/pan segments, cursor following, pointer effects, and opt-in shortcut-key hints for recordings.
- Added recording setup with a microphone level test, separate microphone and system-audio tracks for later mixing, pause/resume controls, and recording status in the tray.
- Added recording session recovery, disk-space monitoring, and interruption handling to preserve captured footage.
- Added an optional recording-only area selector. With preview enabled, the area becomes the initial crop of a full-screen recording; with preview disabled, only the selected area is recorded.
- Added Delayed Capture with 3, 5, and 10 second countdowns, an optional hotkey, and cancellation from the tray or hotkey.
- Added annotation drawing-order controls, alignment and equal-spacing guides, an eyedropper that samples the captured image, OCR-based marker snapping to text, and capture resize snapping to image boundaries.
- Added scriptable GUI capture destinations, geometry, and initial selections to the CLI.

### Improved

- Reorganized the recording workspace, inspector, and export flow. MP4 exports now offer size, frame-rate, quality, and codec controls with a size estimate; recordings can include backgrounds, padding, rounded corners, shadows, and borders.
- Smoothed recording zoom transitions and long pans, and added lag-compensated spring pointer smoothing with click anticipation and tighter drag tracking. Pointer smoothing remains off by default; existing projects using these effects may render transitions and pointer motion differently when exported again.
- Improved native recording performance with ScreenCaptureKit surface encoding on macOS and Windows Graphics Capture with GPU encoding on Windows.
- Grouped settings by task and added search and per-setting reset controls while preserving existing preferences. Beautify now opens with named styles and backgrounds, with customization and up to eight named saved styles.
- Shared saved styles between screenshot Beautify and recording Canvas, including borders, gradients, and shadow settings. Screenshot styles retain pixel sizes; recording styles scale to the video dimensions.
- Added pin hover controls, zoom and opacity shortcuts, clearer click-through status and exit controls, and task-grouped context menus.
- Grouped capture and canvas toolbar actions with a More menu for narrow screens. The style bar can edit the selected annotation, and geometry, style, and text edits support undo; Escape cancels annotation drags.
- Expanded screen-reader names, selection states, and keyboard focus handling across toolbars, settings, the Library, recording controls, and pinned images. Updated translations, including arrow and line-style menus.
- Improved freehand drawing responsiveness, incremental mosaic previews, and large pasted-text layout performance.

### Fixed

- Fixed recording timing around pauses, cuts, variable-frame-rate sources, sparse recordings, and audio mixing. Improved paused seeking, effect selection visibility, and keyboard focus after effect removal and undo.
- Preserved sensitive-area mask coverage through timeline edits and animation exports, improved cancellable GIF/WebP exports and recovery, and protected recordings during failed or interrupted saves.
- Kept pin hover controls, hints, and recording warnings out of captures, and kept Linux pin controls above their owner.
- Fixed oversized pin placement on Windows with mixed display scales, scaled capture bounds, delayed-countdown positioning, and capture toolbar and eyedropper alignment after native window moves.
- Fixed Step Badge size cycling at its limits and restored the saved size in Region Capture. Preserved fractional annotation geometry and kept cancelled drags from applying on mouse release.
- Made pending macOS updates visible in the Dock and brought the Ready to Install window forward.
- Preserved transparent rounded corners in scripted GUI output and improved dialog placement on constrained screens.

## [1.0.69] - 2026-10-24

### Added

- Added Full Screen Capture to the tray menu, with an optional hotkey. It captures the screen under the cursor at native resolution, leaves SnapTray's own windows out, and can copy, save, or open the capture in the editor. Captures are added to History.
- Hold Shift to draw straight pencil and marker strokes.

### Improved

- Reduced selection toolbar display latency on Windows and deferred toolbar text label creation until needed.
- Mosaic now starts with the small brush preset for more precise edits.
- Updated the Qt runtime to 6.12.0 across macOS, Windows, and Linux.

### Fixed

- Restored capture exclusion for translucent SnapTray windows on Windows.
- Fixed initial pinned-window positioning on Windows and preserved native pixel colors at fractional display scales.
- Kept toolbar text labels visible after hiding and showing toolbars, made annotation red consistent, and sharpened the stroke-width preview dot.

## [1.0.68] - 2026-10-11

### Added

- Added Linux AppImage update checks and signed downloads, with restart-to-install and recovery to the previous version. Linux releases now include AppImageUpdate-compatible metadata and zsync files.
- Added Linux X11 full-screen recording with microphone/system audio, recording preview, crop/trim, and MP4, GIF, and WebP exports. Hardware encoding is available through VA-API/NVENC with software fallback, and AppImages bundle the required media libraries.
- Added recording preview cropping, including window highlighting and click-to-snap using the windows recorded at that moment.

### Improved

- Preview recordings use a high-quality intermediate when disk space permits, preserving detail during trimming and cropping before export at the selected quality. Unedited recordings that already meet the selected quality are saved directly.
- Linux recording captures frames in the background and keeps recording controls in the tray so floating controls are excluded from captures.
- Unified image copying from the graphical interface across macOS, Windows, and Linux.

### Fixed

- Fixed MP4 trimming with audio and exports of intervals after the source audio ends; failed or cancelled exports preserve the original recording.
- Fixed small crop selections, final pointer positions, and cropped export filenames; restored the Windows preview title bar and improved frame stepping and video frame handling.
- Allowed region capture, quick pin, and screen canvas use while recording preview is open.
- Preserved live annotation edits when navigating capture history and made the eraser take priority over object selection and editing.
- Fixed aspect-ratio and rounded-size behavior when resizing regions, pinned-window controls on multiple screens, and the click-through exit button.
- Reduced Linux pinned-window drag stutter, kept canvas bounds stable while dragging toolbars, and fixed CLI installation detection and autostart for paths containing special characters.
- Fixed Windows window-title and application-name filename tokens, macOS Debug app launches, and Windows installer signing failure handling.

## [1.0.67] - 2026-09-30

### Fixed

- Fixed Linux startup on X11 environments without desktop session metadata, including Xvfb and sessions launched with startx.

## [1.0.66] - 2026-09-30

### Fixed

- Fixed Linux AppImage detection by application catalogs and desktop integration tools by preserving the standard AppImage header.

## [1.0.65] - 2026-09-28

### Improved

- Reduced region capture toolbar latency on Linux.
- Updated the bundled Qt runtime to 6.11.2 on Windows and Linux, and added a rendering check to Linux AppImage packaging.

### Fixed

- Preserved annotation pixel alignment on displays using fractional scaling.
- Fixed opening WebP and TIFF images in Windows and Linux distributions by bundling the required image format plugins.

## [1.0.64] - 2026-09-15

### Improved

- Improved recording frame-rate accuracy on Windows and support for frame-rate changes during capture on macOS and Windows.
- Reduced annotation preview cache memory use and kept pinned-image toolbar actions reachable on narrow screens.

### Fixed

- Fixed black patches and incomplete coverage in Gaussian Mosaic strokes on high-DPI displays.
- Fixed selection resizing, aspect-ratio locking, and pointer-release handling near screen edges, while preserving window metadata and cross-screen captures in history.
- Fixed gaps when erasing quickly, arrowhead placement and hit testing, overlapping annotation handles, and whitespace and layout preservation when editing text.
- Fixed custom canvas color persistence, color-wheel accuracy, step badge toggle synchronization, and copying current pinned-image information.
- Prevented uniquely named image saves from overwriting existing files, preserved normal output permissions, and corrected filename counters and long Unicode filenames on Linux.
- Fixed microphone permission timing and device-loss handling, recording audio capability checks, and recording tooltips appearing in macOS captures.
- Fixed Windows recording preview replay after seeking to the end while paused, improved preview shutdown, and removed temporary recordings when discarding previews.
- Fixed oversized Windows OCR input and capture-exclusion compatibility on older Windows versions.
- Fixed CLI pin placement and image loading, invalid capture arguments, and installation failure handling; Linux CLI clipboard images now remain available after the command exits.
- Fixed Linux cursor rendering during drags and required a compatible X11 session and Qt backend.
- Fixed dialog modality and prevented conflicting capture actions from history.

### Removed

- Removed the Share URL image-upload feature and its related controls.

## [1.0.63] - 2026-09-05

### Added

- Added three Mosaic brush-size presets for quick adjustments while annotating captures and pinned images.

### Improved

- Reduced the delay when starting a screen capture on macOS.
- Improved recording audio mixing and timestamp handling on macOS and Windows, including pause/resume and audio-source interruptions.
- Clarified silent Windows recording previews and localized recording warning titles.

### Fixed

- Fixed macOS GIF/WebP exports by extracting video frames offline, and corrected GIF frame timing and timing fallbacks.
- Fixed region resizing at screen boundaries and kept annotations aligned when arranging regions or transforming pinned images.
- Fixed Mosaic rendering across display scales, stale text after canvas transforms, and drawing gestures completed without an intermediate pointer move.
- Fixed Windows capture on rotated displays and incorrect transparency in fallback captures.
- Fixed start-on-login handling to respect system approval states, and configured macOS microphone permissions and app entitlements.
- Prevented obsolete settings from being imported from older installations.

## [1.0.62] - 2026-08-26

### Added

- Added a "Remember last folder" option for manual screenshots, beautified images, and history exports while keeping auto-save tied to the configured Screenshots folder.
- Added Japanese, Korean, and Thai README guides with localized documentation entry points.

### Improved

- Improved Settings toggles so keyboard users and assistive technologies can activate them reliably.
- Improved the website language switcher so every supported locale remains available when a page has no direct translation.

### Fixed

- Fixed manual region saves so the fullscreen selector stays hidden after choosing a file, eliminating a brief overlay flash.
- Corrected macOS website guidance to reflect Apple Silicon-only release builds and SnapTray's screen-first recording workflow.

## [1.0.61] - 2026-08-08

### Improved

- Improved Mosaic discoverability with compact popup guidance for brush-size adjustment and automatic face and credential blurring.

### Fixed

- Fixed jagged Chinese and other CJK annotation text by preserving Qt's native antialiased glyph rendering on macOS, Windows, and Linux.

## [1.0.60] - 2026-07-18

### Improved

- Improved recording, trimming, GIF/WebP conversion, and file replacement so media failures stop cleanly without overwriting or losing the original recording.
- Improved Pin auto-blur and annotation transforms so results stay aligned after resizing, rotating, or flipping an image, and stale detections are discarded when the image changes.
- Improved capture and Pin interactions so releasing the pointer over floating controls still completes active drags without triggering unintended tool actions.

### Fixed

- Fixed SnapTray occasionally hanging during shutdown, which could block relaunches and in-app updates after the menu bar icon disappeared.
- Fixed eraser and crop history so interrupted eraser strokes restore removed items and undo/redo remains consistent.
- Fixed pencil and marker hit testing and repaint bounds so erasing and redraws follow the visible curved stroke accurately.
- Fixed capture and recording reliability across mixed-scale displays and during macOS and Windows capture or audio thread shutdown.
- Fixed Windows recording previews so playback can restart after reaching the end, while preserving window-type detection fallbacks.
- Fixed QR code scanning for RGB images and hid unsupported Pin click-through controls on Linux.

### Removed

- Removed CLI recording commands; recordings now start only from the tray menu or recording hotkey.

## [1.0.59] - 2026-07-15

### Improved

- Refreshed the v1.0.58 release page and macOS/Windows update feeds so release and download metadata stay aligned.

### Fixed

- Fixed Region Capture occasionally remaining stuck as a transparent overlay instead of appearing.
- Fixed region capture copy on macOS so the selector waits for the clipboard write to finish before closing, preventing an immediate paste from using the previous clipboard image.
- Fixed website page titles and shared-link previews so ampersands and other special characters display correctly.

## [1.0.58] - 2026-06-20

### Improved

- Hid unfinished image-sharing actions from the region capture and Pin toolbars so only supported sharing flows appear in the app.
- Updated English, Traditional Chinese, Japanese, Korean, and Thai documentation and navigation to match the current sharing feature set.
- Refreshed v1.0.57 release-page and appcast metadata so update feeds stay aligned.

## [1.0.57] - 2026-06-15

### Added

- Added Japanese, Korean, and Thai website localization, including translated user docs, marketing pages, navigation labels, release/download strings, and hreflang metadata.

### Improved

- Improved the website language switcher with a data-driven dropdown that works better on mobile layouts.
- Improved Linux cursor theming by resolving Xcursor environment settings from X resources.
- Refreshed download fallbacks, appcast metadata, and website page titles so release pages stay current and clearer in search results.

### Fixed

- Fixed Windows OCR build compatibility with newer MSVC toolchains by removing obsolete coroutine flags.
- Fixed top-edge region selections so compact dimension labels appear correctly.
- Fixed Japanese comparison-table translation coverage.

## [1.0.56] - 2026-06-03

### Fixed

- Fixed toolbar copy-to-clipboard flows so large images no longer stall the UI before toast feedback appears.
- Fixed rapid successive copy actions on macOS so an older, slower image encode can no longer overwrite a newer clipboard copy.
- Fixed selection-completion toolbar placement so floating controls stay synchronized as capture selections finish, including Windows toolbar handoff.
- Fixed Windows Print Screen setup prompts and localized guidance so applying the shortcut setting is clearer and more reliable.

## [1.0.55] - 2026-05-28

### Improved

- Improved Windows CI and release-build reliability by keeping sccache configuration inside the workspace and allowing slower server startup.
- Refreshed release and update metadata after v1.0.54 so the website and in-app update feeds stay aligned.

### Fixed

- Fixed Windows Print Screen capture binding so the shortcut can be registered reliably as a global hotkey.
- Fixed hidden toast windows so they no longer intercept input when notifications are not visible.

## [1.0.54] - 2026-05-27

### Added

- Added the Ubuntu 22.04 X11 Linux beta with AppImage packaging, Linux-specific platform capability gating, and CI build coverage.

### Improved

- Improved Linux capture, Screen Canvas, pin toolbar focus, AppImage launch handling, and initial selection-toolbar responsiveness.
- Improved Linux feature availability so unsupported recording and OCR entry points stay hidden across the tray, CLI, tools, and settings.

### Fixed

- Fixed Capture Mode copy so the selected image is written to the clipboard before the selector closes, avoiding first-copy failures.
- Fixed Windows Print Screen shortcut conflict handling and compatibility with Snipping Tool-related settings.
- Fixed Linux AppImage packaging fallbacks and X11 capture overlay behavior.

## [1.0.53] - 2026-05-18

### Added

- Added visible hotkey registration status in UI menus so unavailable shortcuts are easier to diagnose.

### Fixed

- Fixed Windows `Print Screen` hotkey binding and conflict detection, including compatibility for older `Native:0x2C` settings and clearer Snipping Tool guidance.

## [1.0.52] - 2026-05-07

### Improved

- Improved macOS build and release reliability by pinning the active SDK path and refreshing cached CMake dependencies when the SDK changes.
- Moved macOS CI builds back to GitHub-hosted runners for more consistent release validation.

### Fixed

- Fixed annotation color persistence to store portable ARGB strings, keeping saved custom colors readable across machines and Qt settings backends.
- Fixed the toolbar width preview so the dot stays centered as stroke width changes.

## [1.0.51] - 2026-04-23

### Improved

- Refined the macOS menu bar icon sizing so SnapTray better matches native status item proportions.
- Refreshed the QR code toolbar icon to align with the shared Lucide-style icon set.

### Fixed

- Fixed macOS capture copying by writing PNG data eagerly, avoiding delayed pasteboard fulfillment crashes.

## [1.0.50] - 2026-04-12

### Improved

- Improved marker drawing so dense strokes render more cleanly and avoid unnecessary point noise.
- Improved shortcut-hint overlay repainting so anti-aliased edges stay clean while capture hints update.

### Fixed

- Fixed a macOS recording-preview crash that could happen when saving from the preview opened the native file dialog.

## [1.0.49] - 2026-04-10

### Improved

- Improved Windows download guidance with a clearer warning when using the unsigned executable package.

### Fixed

- Fixed Windows window-detection handling so SnapTray builds cleanly again and avoids unstable refresh behavior tied to GUI-thread-only APIs.

## [1.0.48] - 2026-04-10

### Improved

- Improved Beautify panel close-target layout so the dismiss control remains easier to hit in QML-driven flows.

### Fixed

- Fixed a detected-window refresh lifetime bug that could crash macOS while SnapTray updated the available window list asynchronously.

## [1.0.47] - 2026-04-09

### Improved

- Improved detected-window refresh handling so transient top-level windows stay targetable more reliably while SnapTray updates the available window list.

### Fixed

- Fixed Beautify panel dismissal so the close control remains clickable.
- Fixed repeat-badge feedback so auto-hidden badges can appear again on the next action instead of getting stuck suppressed.
- Fixed macOS Settings shutdown warnings triggered by input-method teardown during window close.

## [1.0.46] - 2026-04-08

### Added

- Added a screen picker dialog before recording starts so full-screen recordings can target the intended display explicitly.

### Improved

- Improved recording flows to use a consistent screen-first workflow, keeping tray and hotkey recording entry points aligned around full-screen capture.
- Improved macOS detected-window targeting by ranking accessibility matches in tiers so automatic selection is more likely to lock onto the intended window.
- Removed an unsupported automation surface from the app settings so unsupported controls no longer appear in the UI.

### Fixed

- Fixed OCR copy feedback to use the shared toast path so repeated copy actions no longer stack duplicate notifications.
- Fixed a macOS cursor-restore crash when the floating toolbar brings back the move cursor after capture interactions.

## [1.0.45] - 2026-04-04

### Improved

- Improved narrow-region capture layout with a compact size label and automatic control-panel hiding so small selections stay readable instead of overlapping the capture chrome.
- Updated the capture selection accent to follow the shared design-system palette for more consistent selection visuals across capture and pin workflows.

### Fixed

- Fixed shortcut-hint overlay rendering and made its labels translatable so capture help stays cleaner and localized across supported languages.
- Fixed macOS snapshot color preservation so captures, saved PNGs, and Pin windows better match the source display.
- Fixed a macOS toast overlay shutdown crash and restored proper enabled-state propagation for shared dialog and settings buttons.

## [1.0.44] - 2026-04-02

### Added

- Added a richer History window with smart-folder sidebar filters, sorting, and grid/list browsing so recent captures are easier to find.
- Added Beautify as a Pin toolbar action and expanded toolbar fallback placement so controls can stay attached to the selection even when outside positions are blocked.

### Improved

- Improved floating toolbar placement and attachment anchoring so region capture controls stay aligned to the active selection without covering as much working space.
- Declared the supported app localizations in the macOS bundle so system surfaces can present SnapTray in the languages the app ships.

### Fixed

- Fixed PinWindow initialization timing and reduced Windows pin drift so pinned captures open more reliably in the intended region.
- Fixed translation coverage for shared PinWindow actions, detected-window selection completion, and OCR copy cleanup to keep capture flows consistent across locales.
- Fixed a toast teardown crash caused by QQuickView destruction during static shutdown.

## [1.0.43] - 2026-03-30

### Improved

- Improved region capture toolbar placement and hover behavior so detached controls stay out of the way while selection movement remains predictable.

### Fixed

- Fixed the macOS move cursor to use a dedicated Size All cursor during region adjustments.
- Fixed the tray menu translation for `Check for Updates`.

## [1.0.42] - 2026-03-28

### Added

- Added `Paste from Clipboard` and `Check for Updates` actions to the tray menu so both flows are reachable directly from the menu.

### Improved

- Simplified the update-check path to rely on the platform update coordinator, reducing duplicate updater logic and keeping tray-triggered checks aligned with the existing settings backend.

## [1.0.41] - 2026-03-26

### Added

- Added copy-to-clipboard support in Screen Canvas exports.
- Added tray tooltip hotkey summaries.
- Made Beaver the default cursor companion for region capture.

### Improved

- Reworked region selection and annotation repaint paths to reduce full-screen overlay work and keep high-DPI interactions responsive.
- Improved Screen Canvas capture behavior by hiding active surfaces during copy and export capture.
- Consolidated developer documentation into the docs site and linked the canonical references from the repository root guidance.

### Fixed

- Fixed marker stroke gaps and multiple fractional-DPR seams, hover artifacts, and selection border issues across region capture workflows.
- Fixed magnifier tracking, detached floating UI restoration, and size readout alignment during capture transitions.
- Fixed Screen Canvas copy and export stability without native overlay handles, plus cursor companion alignment during fast movement.
