---
last_modified_at: 2027-01-01
layout: docs
title: UI Design Guidelines
description: Shared visual direction and interaction rules for SnapTray capture tools, editing windows, and libraries.
permalink: /developer/ui-design-guidelines/
lang: en
route_key: developer_ui_design
nav_data: developer_nav
docs_copy_key: developer
---

## Direction and status

The agreed direction is **lightweight capture, focused editing, and one visual language**. SnapTray should feel quiet, precise, and fast. Floating desktop tools remain compact; editing and management windows use stable layouts and predominantly solid surfaces.

This document records the design direction accepted on November 4, 2026, followed by the contract, acceptance results and evidence for each surface built from it: the [recording editor](#recording-editor) ([#214](https://github.com/victorfu/snap-tray/issues/214)), the [capture toolbar](#capture-toolbar) (#224), the [pin window](#pin-window) (#225), the [Library](#library) (#226), and [Settings and Beautify](#settings-and-beautify) (#227). Those issues are closed. The direction sections state intent; each surface's **Contract** section describes shipped behavior. The generated concept board is illustrative: its labels, sample content, decorative details, and controls do not define backend capabilities. Existing behavior remains authoritative until a scoped change is implemented and verified.

Further product-wide changes require their own implementation scope.

## Surface families

| Surface | Treatment | Layout priority |
| --- | --- | --- |
| Capture and pin toolbars | Restrained translucent surface through shared glass helpers, with reliable contrast over arbitrary content | Stay near the task without covering the active edit; keep common actions reachable |
| Editor, library, and settings | Solid neutral surfaces, subtle separators, limited elevation | Stable navigation, large content area, predictable settings location |
| Menus and dialogs | Shared controls and platform-appropriate window behavior | Clear purpose, concise choices, predictable dismissal and focus restoration |

Light and dark appearances should express the same hierarchy. Do not make editing windows translucent merely to match floating tools. Respect platform keyboard and window conventions while preserving shared product terminology and components.

## Visual language

- Use neutral backgrounds and strong text contrast. Reserve the existing violet accent for the main action, selection, and focus; avoid filling every active control with violet.
- Use spacing, typography, and grouping before adding boxes around controls. Keep borders and shadows subtle, and corner radii consistent with shared tokens.
- Establish clear title, section, label, value, and supporting-text levels. Supporting text must remain readable in both appearances.
- Keep icon size, stroke weight, and alignment consistent with the existing icon system. Provide visible labels for important completion actions; tooltips supplement labels and expose shortcuts.
- Floating tools may be denser than settings windows. Verify their actual hit areas, spacing, overflow, and high-DPI behavior rather than shrinking controls to fit more tools.
- Use short, purposeful motion for state changes. Panel switching must not reset content, steal focus, or introduce unnecessary layout movement.
- Implement through `SemanticTokens`, `ComponentTokens`, existing shared controls, and `GlassRenderer` / toolbar style helpers. Change shared definitions deliberately instead of introducing local visual systems.

## Capture and annotation

Separate drawing tools, contextual style controls, and completion actions. Keep Copy, Save, and Pin in a predictable action group; do not give every action primary emphasis. Less-used tools may use a labelled group or overflow menu.

Show tool-specific options in a stable location. Make it clear whether a change applies to selected annotations or to the next annotation. Preserve selection, input, and undo behavior when switching tools. Selecting an existing object should make its relevant editing controls discoverable.

Toolbars must avoid covering the active region or selected object where practical, remain inside the available screen, and provide usable overflow. Pin controls should expose zoom, opacity, annotation, and additional actions when needed while leaving the image prominent at rest. Special modes such as click-through and Live Update need recognizable status and a discoverable exit.

## Library direction

Use a common browsing language for screenshots and recordings: navigation, search, sorting, thumbnails, selection, preview, and contextual actions. A proposed shared entry point can distinguish All captures, Screenshots, and Recordings without requiring their storage models to merge.

Distinguish editable projects from exported media with understandable labels. Clarify what opening, saving, or deleting an item affects. Avoid placing a full row of action buttons on every thumbnail. Search, favorites, renaming, and batch operations are candidate work, not assumed existing capabilities.

## Recording area selection

Keep the scope, key recording and retention notice visible before accepting a selection. Edit records the screen and sets an initial crop. Quick records the area and requires confirmation before widening a drawn selection to full screen. Cancel if the display set or disclosed mode changes. For compact selection, preserve a draft only for the original display, geometry and scale. A return to full setup bypasses the single-display skip rule. Never start on the return event. Run `RecordingManager_RecordingSetup areaDisclosure compactDisclosure areaSelectorChoosesAnAreaOfOneScreen setupFitsAShortScreen` and `App_MainApplicationTrayMenu areaReturnsToSetup`. Set `SNAPTRAY_AREA_EVIDENCE` to an existing directory for light and dark Qt captures. The transparent overlay captures exclude desktop content.

`Qml_VisualBaseline render` samples Settings toggles and sliders after animation. `Qml_RecordingEditor exportProgressSitsOnPanel` samples the filled and remaining track during export. Keep at least 3:1 contrast in both themes.

## Recording editor

Use a top bar for project identity and the primary Export action, a large central preview, a stable right inspector, playback controls below the preview, and a bottom timeline. Increase preview space before adding decorative whitespace.

- Without an object selection, expose project-wide canvas, pointer, audio, and key-hint settings.
- Selecting a clip or effect shows its type, time range, and relevant properties in the inspector. Provide an explicit route back to project settings.
- Keep export format, dimensions, frame rate, quality, codec, and estimated size in the export panel.
- Separate preview playback speed from exported clip speed in naming and placement.
- Keep split, delete, and effect creation near the timeline. Distinguish video and effect lanes without relying on color alone.
- At narrow widths, use a collapsible inspector rather than wrapping a long mixed toolbar into the preview area. Determine breakpoints through real-window testing.

Implementation ownership:

| Issue | Responsibility |
| --- | --- |
| [#215](https://github.com/victorfu/snap-tray/issues/215) | Window structure, responsive behavior, and component boundaries |
| [#216](https://github.com/victorfu/snap-tray/issues/216) | Export panel and protected export entry points |
| [#217](https://github.com/victorfu/snap-tray/issues/217) | Project-wide settings and appropriate controls |
| [#218](https://github.com/victorfu/snap-tray/issues/218) | Selection lifecycle and contextual inspector |
| [#219](https://github.com/victorfu/snap-tray/issues/219) | Timeline lanes and direct segment manipulation |
| [#220](https://github.com/victorfu/snap-tray/issues/220) | Integrated visual, keyboard, and platform verification |

## Recording control bar

Keep the 44-pixel control bar passive, with two 32-pixel actions and an 8-pixel gap. Reserve separate status and timer slots. The summary between dividers drops logical dimensions and target FPS before shortening audio details. Only explicitly disabled sources use a mute icon. Read the current session through `RecordingManager::audioStatus()` and keep the full source descriptions available to assistive technology and the tooltip. A pause keeps that source snapshot. X11 retains tray controls during capture.

Run `RecordingManager_Startup controlBarAudioMatrix controlBarBoundsAndDrag audioDeadline` for geometry, source combinations and deadline behavior. Set `SNAPTRAY_BAR_EVIDENCE` to an existing folder and optionally `SNAPTRAY_BAR_QM` to a translation file when running `controlBarEvidence` in that executable. The fixture captures test windows with simulated source states. Use `RecordingManager_CaptureExclusion` separately on macOS to check real frame exclusion.

## Controls and feedback

| Intent | Preferred control or behavior |
| --- | --- |
| Enable a setting | Labelled switch with an unambiguous state |
| Choose among a few values | Segmented selector with visible alternatives |
| Choose among many values | Labelled dropdown |
| Adjust a numeric value | Numeric input and, where appropriate, a slider using the supported range and steps |
| Choose a visual style | Preview swatches or thumbnails with accessible names |
| Complete an operation | Clear action label and feedback identifying the result |

Avoid cycling through hidden choices by repeatedly clicking a button. Do not imply continuous precision where the backend supports only discrete presets. Explain unavailable capabilities at the point of use, distinguishing missing source data from platform or format limitations.

Copy, Save, Export, Apply, and Close must describe distinct outcomes. Successful file operations should make the destination discoverable. Errors should retain work and offer a practical next step. Destructive actions should state what is removed; use undo where it is actually supported, and confirmation where needed.

## Desktop UI checks

Start with the user action and its visible result. Pick the rows that apply to that interaction. The checks below adapt [Modern Web Guidance's outcome-based approach](https://github.com/GoogleChrome/modern-web-guidance-src/blob/c51a67c728c91a5ae30a541af1c99cfc36ed8673/guides/CONTRIBUTING.md) to native Qt windows. Sizes are Qt logical pixels unless a check refers to the captured image. These are review criteria. The dated evidence below covers the revisions and platforms named there.

| ID | Design decision | Observable check |
| --- | --- | --- |
| UX-01 Hierarchy | Reserve emphasis for the main action and current selection. | At a fixed width, wait for recognition results. Copy, Save and Pin keep their positions. In the menu-only layout they remain available in **More**. |
| UX-02 Contrast | Use `SemanticTokens` text colors for small labels and `textOnSuccess` on the success fill. | Check normal text at 4.5:1 or higher and focus indicators at 3:1 or higher against their actual surroundings. Check both themes and light and dark content under glass. Swap foreground and background together on state changes. |
| UX-03 Typography | Let labels and messages grow with their contents. | At minimum width and larger text settings, required information wraps or is available in full on focus. A longer status or duration leaves the action reachable. |
| UX-04 Targets | Separate the size of a painted glyph from the clickable area. | Aim for at least 24×24 for compact pointer targets. Press opposite corners of adjacent controls and verify one intended action per click. Keep the visible glyph centered. |
| UX-05 States | Distinguish hover, press, focus, selection, busy and unavailable states. | Compare pointer down with hover, then release outside. A press alone must not commit a click action. A disabled action rejects keyboard and assistive activation too. |
| UX-06 Keyboard | Route keys through the widget that owns focus for nonactivating windows. | Traverse groups in both directions, change one option, resize through overflow and dismiss with Esc. Verify that the selection stays put and that typing still reaches the editor. |
| UX-07 Feedback | Match the prominence and duration of feedback to its consequence. | Replace a notification during dismissal. Only the latest message should be announced. A send to three devices with one failure reports two successes and a reason. |
| UX-08 Recovery | Give a safe action initial focus and preserve the object being confirmed. | Press Enter immediately after requesting Library deletion. The file survives. Changing selection cancels the question. Explicit confirmation affects only the identified item. |
| UX-09 Layout | Respond to the available viewport and display scale. | Narrow and widen the surface at 100%, 125%, 150% and 200% where supported. Check that overflow hints disappear at the ends and any focused control remains completely visible. |
| UX-10 Accessibility | Expose a name, role, state and action through Qt accessibility. | Inspect `QAccessibleInterface`, invoke its action once and compare the result with a click. Check high-contrast focus and spot-check spoken output with a native reader when available. |
| UX-11 Motion | Follow Qt's motion preference for spatial effects. | With reduced motion, verify a still recording indicator, a readable countdown and completion at the same time. Busy or indeterminate work must still be recognizable. |
| UX-12 Localization | Keep full translated labels and respect input method composition. | Test a long translation and a CJK locale. An Enter that confirms a candidate must leave Settings search in place. The next Enter can open a result. |
| UX-13 Floating windows | Resolve the anchor screen before showing a popup. | At screen edges and across displays, check wrapping, flipping, focus and input transparency. Leave, scroll, drag or close the host before a pending tooltip opens. It must stay hidden. |
| UX-14 Responsiveness | Measure input, processing and frame submission separately. | Compare cold and warm runs with [capture timing](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/region-capture.md). Report the stage and p50/p95. A frame swap alone cannot prove correct visible pixels. |
| UX-15 Content | Keep the capture and the user's work visible and intact. | Check the actual frame while picking a color, then cancel. Verify the selection and annotations survive. Inspect saved pixels for leaked controls, tooltips or toasts. |

### Shared behavior

- **Colors.** `DesignSystem` supplies theme colors. `SemanticTokens` gives them meaning and `ComponentTokens` defines control sizes and states. Use `textSuccess`, `textWarning` and `textError` for text on neutral surfaces. Keep status fills for markers and backgrounds. Use a symbol or label as a second cue.
- **Notifications.** `QmlToast` defaults to 1.8 seconds for a short title-only success, 2.5 seconds for other routine feedback, 4.5 seconds for warnings and 5.5 seconds for errors. Longer messages get up to 9.5 seconds. Explicit durations take precedence. Keep toasts input-transparent and out of captures. Device Sync aggregates results per send and keeps failure details in Settings until another transfer completes or sync stops.
- **Focus and preferences.** Qt reports motion and contrast through `Application.styleHints.accessibility`. A visible focus ring follows keyboard navigation. Keep the owner active while a nonactivating toolbar is in use. Defer only work whose receiver still exists and avoid transferring focus after a newer interaction.
- **Independent windows.** Supply each recording preview's backend through its own initial properties. Verify that closing a second editor leaves the first editor bound to its original project.

### Where to verify changes

| Interaction | Focused checks in the repository |
| --- | --- |
| Contrast and transient feedback | `Qml_VisualBaseline`, `Qml_PlacementHelpers`, `RegionSelector_QuickOCR`, `Sync_SyncService` |
| Tool groups, targets and popup geometry | `Qml_ToolbarOverflow`, `Qml_ColorPaletteSectionQml`, `Qml_ToolOptionsAccessibility`, `Qml_FloatingSubToolbarTooltip` and the affected host's `StyleSync` test |
| Settings and Library | `Qml_SettingsWindowFeatureGating`, `Qml_LibraryWindow`, `Qml_LibraryModel`, `Settings_QmlTranslations` |
| Recording controls and editor | `Qml_RecordingControlBarIndicator`, `RecordingManager_RecordingSetup`, `Qml_RecordingEditor`, `Qml_RecordingPreviewExport` |

Use [local verification](build-from-source.md#local-verification) for module selection. The table names individual CTest entries. For visual evidence, use the existing fixtures with an absolute output directory in `SNAPTRAY_BASELINE_DIR`, `SNAPTRAY_TOOLBAR_DESIGN_DIR`, `SNAPTRAY_LIBRARY_DESIGN_DIR` or `SNAPTRAY_SETTINGS_DESIGN_DIR`. Check that files were produced and inspect them. Prefer fixture captures over screenshots of personal data.

## Interaction quality and verification

Every component must implement appropriate hover, pressed, selected, keyboard-focus, disabled, busy, and error states. Focus must be visible, move predictably, and return sensibly after a menu or dialog closes. Text editing must not trigger playback or drawing shortcuts.

Before completing a UI change:

- Verify ordinary and minimum supported window sizes, long translated text, light/dark appearance, and high-DPI layouts.
- Exercise relevant multi-screen placement and screen-edge behavior for floating surfaces.
- Verify keyboard-only paths, accessible names, and state cues beyond color.
- Preserve pending-input validation, undo/redo, project reopening, cancellation, and close guards where applicable.
- Run the repository build/test scripts for substantive implementation changes, with focused regression coverage for changed behavior.
- Attach actual screenshots or interaction recordings. Identify the platform and any untested capabilities; a concept image is not validation evidence.

Keep the user documentation aligned with actual platform capabilities and the delivered workflow.

## Rollout boundaries

The first implementation introduces neutral editor surface tokens, a stable editor shell, a scrollable inspector, a separate export popup, explicit choices, mutually exclusive effect selection, named effect lanes, and release-to-commit range dragging. Shared dialog buttons gain keyboard activation and visible focus. This editor change does not claim to redesign other surfaces. The capture/annotation toolbars follow [Capture toolbar](#capture-toolbar) (#224), pins [Pin window](#pin-window) (#225), the Library [Library](#library) (#226), and settings and Beautify [Settings and Beautify](#settings-and-beautify) (#227).

The remaining product work was tracked by [#221](https://github.com/victorfu/snap-tray/issues/221): capture/annotation action grouping and overflow; pin mode visibility and reset controls; library browsing and project/output distinction; settings information architecture; and shared Beautify presets. Follow-up implementation was delivered in [#224](https://github.com/victorfu/snap-tray/issues/224) (capture/annotation), [#225](https://github.com/victorfu/snap-tray/issues/225) (pin windows), [#226](https://github.com/victorfu/snap-tray/issues/226) (library), and [#227](https://github.com/victorfu/snap-tray/issues/227) (settings/Beautify). Search, favorites, renaming, and batch actions remain candidates.

### Editor interaction contract

- The 52-pixel header and 44-pixel transport frame the preview. The timeline spans the full window below the docked inspector. Canvas, Pointer, Audio and Keys share project navigation. The playhead label and outlined line use the same source-time mapping as the ruler and trims.
- A preview save owns a unique transaction ID. Check destination safety after extension normalization. Publish the result only after project disposition and cleanup. Retry cleanup by original file identity and draft generation. A retry must never export again or remove a replacement. Quick saves keep their own notification path.
- To capture both themes, set `SNAPTRAY_EDITOR_DESIGN_DIR` to an existing output folder and run `Qml_RecordingEditor designEvidence designEvidenceError designEvidenceStates`. Set `SNAPTRAY_EDITOR_TRANSLATION` to a compiled translation to exercise longer text.

- The same player survives category changes and opening export. At widths below 980 logical pixels, the inspector is a sheet over the preview only, opened from the top bar and closed with ✕ or a click outside; playback controls and the timeline remain uncovered.
- The timeline keeps a fixed height (a ruler, the video lane and a fixed number of visible effect lanes); adding effects never resizes the preview, and further lanes scroll. A selected effect is scrolled into view.
- Two to four alternatives use a full-width segmented selector; longer lists use a drop-down with a single chevron (#230).
- Effect selection is exclusive, and the picture, the timeline and the inspector show the same object: clicking a text, image or mask on the picture selects it like its timeline block (#218). Switching commits valid time input; invalid input keeps its object selected and exposes correction or Escape-to-revert. Escape clears the selection or closes the open category and returns to Project settings; in a narrow window it also hides the inspector before asking to close the recording. Rebuilding segments (Auto Zoom) never leaves an index on a different object.
- A category that the format or the recording cannot use stays listed with its real reason (for example "GIF and WebP have no sound" for Audio). The reason shows only for that cause; a whole editor disabled during an export keeps the summaries.
- Effects use source milliseconds, not concatenated output time. Clip cuts and speeds retain the existing backend mapping. Drag drafts mutate the backend only on release, as one undo step; Escape drops an effect, split or trim-handle draft, and a lost grab restores the trim. Split markers are keyboard reachable (arrows move, Delete joins). Once the edit trims, cuts or changes speed, the playback bar also shows the exported time and length, or "Not exported" in a cut part; an effect lying only in cut parts is crossed out. Exact range fields remain available for short segments. Clicking or dragging the video track only seeks and preserves the active effect/crop edit; double-clicking explicitly selects a clip. The video track stays fixed while effect rows scroll.
- Export entry points open the same panel. The final Export action validates pending ranges, custom width, trim, and crop drafts before calling the existing guarded backend. Export cancellation, errors, project retention, and fast-path encoding remain backend responsibilities.

### Acceptance matrix

Record actual environment, results, and evidence for each implementation; a blank or pending cell is not a pass.

| Check | macOS | Windows | Ubuntu 22.04 X11 beta |
| --- | --- | --- | --- |
| Build and repository tests | `scripts/run-tests.sh`, all suites (#214 follow-up PR) | Local Windows build passed; focused UI regression 7/7; earlier full baseline and reruns documented in #210; separate [Windows 11 rebased run](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/windows-ui-acceptance-238.md): November 9 rebase and unlocked-desktop rechecks; detailed full-suite and native results in the report | `scripts/run-tests.sh` on a 2× desktop: 231 of 233; see [Ubuntu pass](#ubuntu-2204-x11-pass-238) |
| Wide/narrow, light/dark, selection/export | QML screenshot fixtures | 1200x800/640x480 fixtures passed; representative images inspected (see Windows follow-up and images below) | The same fixtures rendered on Ubuntu at 2×, light and dark |
| Pending input, drag/undo, close/cancel | Automated preview suites; operation videos; exporting, close-while-exporting and cancelled screenshots | Preview regression and operation scripts passed; QTest-driven | Preview suites and operation videos pass locally; closing during a real export asks Keep/Cancel, Keep finishes it |
| New recording end-to-end (trim → split/speed → canvas → text/mask/zoom → export) | Scripted real-input session, `editor-220-flow` | Fresh native capture loaded into scripted editor; trim, 2x, canvas, text/mask/zoom, real GIF and H.264 outputs passed; tray handoff not exercised | Real-input session (XTest): split, 2×, mask, text, zoom, undo/redo, MP4 export; trim and canvas not exercised; see [Ubuntu pass](#ubuntu-2204-x11-pass-238) |
| Reopened project (reopen → change → undo/redo → save → reopen) | Scripted real-input session, `editor-220-reopen`; `tst_RecordingPreviewExport::projectsKeepTheRecordingAndItsEdits`, `tst_RecordingEditor::redoAndReopenKeepSelectionHonest` | QTest-driven native-recording project reopen/change/undo/redo/export/reopen passed; Library click navigation pending | `operationVideoReopen` passes locally; no real reopen session |
| Long translations | de, fi, ru, el at 1200 × 800 and 640 × 480 | de/fi/ru/el fixtures passed and representative wide/narrow/export images inspected; exhaustive control walkthrough pending | de, fi, ru, el at 1200 × 800 and 640 × 480 rendered on Ubuntu at 2×; every control reachable |
| Multiple DPI scales | 1×, 1.5× and 2× renderings (`QT_SCALE_FACTOR` on a Retina display); no physical 1× display | 1x/1.5x/2x renderings passed; physical 150%/250% window move exposed a Qt/Windows size jump (see follow-up) | Physical 2× (Xft.dpi 192); 1× and 1.5× rendered with `QT_ENABLE_HIGHDPI_SCALING=0` and `QT_SCALE_FACTOR=0.75`. GNOME on X11 offers no 150 %; one display, so no mixed DPI |
| Screen reader names | AX audit passed after #238 fixes ([audit](#macos-accessibility-audit)); no VoiceOver speech session; `inspectorControlsAreNamed`, `choicesReadTheirStateToScreenReaders` | Pending (Narrator) | AT-SPI tree of the live editor (what Orca reads): buttons, combo boxes, timeline parts and inspector rows named, shortcuts in descriptions; the export panel's dialog has no name (#253). No spoken Orca session |
| Floating tools at screen edges/multiple displays | Outside this editor change | Pending follow-up | Pending follow-up (one display) |

#220 was closed on the macOS evidence above. The pending Windows, Ubuntu 22.04 X11 beta, physical-DPI and screen reader passes are tracked in [#238](https://github.com/victorfu/snap-tray/issues/238); update this matrix with their results.

### Windows follow-up (2026-11-06–07, #238)

Windows 10 Pro 22H2 (19045), Qt 6.12.0/MSVC Debug, GTX 1650; physical
150% ROG PG279Q and 250% UHD HDR displays. Results use QTest-driven real Qt
windows and native media; they do not constitute a Narrator speech session.
Evidence is retained locally in `build/issue-238-windows-20261106/`.

- Seventeen corrected evidence groups passed: editor states, source-recording
  flow/reopen, toolbar/pin renderings at 1x/1.5x/2x, de/fi/ru/el editor text,
  and German toolbar/pin text. Representative images were visually inspected.
  On the primary 1.5x display, `QT_SCALE_FACTOR=2/3` and `4/3` simulate 1x and
  2x; these are not physical Windows scaling changes.
- A new 6.054-second native DXGI/MF capture was loaded into the editor test.
  UI operations trimmed it, split it, selected 2x, and added canvas, text,
  mask and zoom effects. Real GIF and H.264 exports were retained; MP4 was
  2790x1670 and 2.822 seconds, matching the edit state. File-dialog completion
  is replaced by controlled file retention in this fixture.
- Project export/reopen, mask deletion, Undo/Redo, another export and another
  reopen passed. The fixture calls the same project-opening API as Library;
  it does not click through Library navigation.
- Native pin checks passed: actual QTest clicks, slider position stability,
  zoom presets 33/50/100/200%, opacity presets and 10–100% reset, shortcuts,
  Escape, and closing the panel before a non-Escape key changes geometry.
  With a separate process foreground, Win32 visibility and Z-order confirmed
  that the bar/panel remained visible above the pin.
- The software-grab DPR metadata bug in #260 also reproduced on Windows.
  The evidence tools now use source-window dimensions/DPR for composition,
  including the editor video's drawn pointer. Corrected 1x/1.5x/2x captures
  passed. These are evidence-tool changes, not a pin placement product fix.
- Physical mixed-DPI movement remains **not passed**. A 640x480 window moves
  from 150% to 250% as 636x467, then returns as 1073x821. A plain Qt window
  without the editor reproduces it, both with and without QtTest's 96-DPI
  font attribute. This points to Qt/Windows geometry handling; the editor's
  large size jump is not treated as a passed layout check.
- Focused regression: seven related CTest suites passed. Narrator speech,
  exhaustive physical Tab traversal, three-host annotation walkthroughs,
  and all pin Live/click-through scenarios remain pending.

Reproduce the opt-in hardware checks with `Qml_RecordingEditor
mixedDpiWindowMove` and `SNAPTRAY_EDITOR_MIXED_DPI_DIR=<evidence-dir>` (two
screens with distinct DPRs required). Use `SNAPTRAY_EDITOR_SCREEN=primary`
for deterministic evidence placement. `SNAPTRAY_EDITOR_RECORDING=<mp4>` with
`SNAPTRAY_EDITOR_VIDEO_DIR` supplies real media to operation fixtures.
`PinWindow_Evidence nativeControlsAndZOrder` uses `SNAPTRAY_PIN_NATIVE_DIR`
and `SNAPTRAY_FOCUS_HELPER` for the controlled second-process focus check.

### Separate single-monitor Windows 11 session

The [Windows 11 session record](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/windows-ui-acceptance-238.md) includes a
November 9 rebase to main `40357abb`, Qt 6.12.0, and native desktop input at
125% on one monitor. The earlier four desktop-sensitive suites and the
coordinate helper passed 5/5 after correcting the fractional-origin capture
expectation. Full-suite results and their exact revision are in that record.

A fresh desktop recording completed trim, split/2×, canvas, text/mask/zoom,
GIF and MP4 export through native Windows dialogs, and actual Library
reopen/delete-mask/undo/redo/export/reopen. Closing during export exercised
both Keep Exporting and Cancel Export, retaining edits. Native checks exposed
two repaired bugs: decoded sparse-frame timestamps hid selected overlays,
and deleting a focused effect prevented Ctrl+Z. Paused presentation time and
editor focus are now retained. The final build and four affected suites passed
4/4; the earlier full run was 247/248 with an isolated focus assertion failure
that passed on rerun. Exact revisions, logs and native screenshots are in the
session record.

The earlier generated-media QTest flows, screenshots at effective
100/150/200%, light/dark and de/fi/ru/el, toolbar geometry/restyle and pin
fixtures remain separately labeled as November 7 evidence. Native results
are not inferred from those fixtures. Physical mixed-monitor DPI and Narrator
speech remain unavailable, and incomplete manual checklist rows stay marked
untested. This session supplements the Windows 10 run above.

### macOS accessibility audit

The macOS screen reader check for #238 read the accessibility (AX) tree of the running debug app — the names, roles and states VoiceOver announces — with a small AXUIElement dump tool, for Settings (every page), the Library, the recording editor (inspector, timeline, export panel, Canvas), the capture toolbar and More menu, and pin windows (hover bar, zoom panel, click-through pill). VoiceOver itself was not run, so speech order and verbosity are unverified.

Fixed (each with a regression test that fails before the fix):

- Capture toolbar buttons and More rows had no accessible information at all. Buttons are named by their tooltip; the active drawing tool reads as selected; More rows are named, pressable menu items (`tst_ToolbarOverflow::buttonsAndMoreRowsAreNamedForScreenReaders`).
- The Settings sidebar was a list of menu items without a selected state, and VoiceOver's press did nothing. It is a tab list now (`sidebarPagesArePageTabsForScreenReaders`).
- Drop-downs (Settings, Library sort and smart folders, editor Preview speed and Aspect ratio) read only their label; they now read the label and the current choice.
- Repeated buttons could not be told apart: two "Open Settings" (now with the permission and its status), two "Browse..." (now with the folder and path), and Edit/Clear/Reset on every hotkey row (now with the action; Edit also reads the shortcut and its status). The filename template field is named (`settingsControlsHaveDistinctNames`).
- Exclusive editor choices built from buttons (codec, Blurred Video/Image background, zoom scale, crop aspect) are radio buttons with a selected state (`choicesReadTheirStateToScreenReaders`).
- Pin windows were unnamed dialogs; they are named "Pinned image" with the image size (for example "Pinned image, 800 × 600 px"), so several pins can be told apart (#253).

The gaps that audit left were fixed in [#248](https://github.com/victorfu/snap-tray/issues/248), again checked in the AX tree of the running app:

- The style strip below the capture toolbar: sizes and colors are named choices (the custom color button reads the current color); the stroke width is a slider with increase and decrease, and Mosaic's widths are choices; the arrow and line style buttons read the current style; shapes are choices and Filled is a checkbox; Bold, Italic and Underline are checkboxes; font size and font read their value (`Qml_ToolOptionsAccessibility`). The arrow and line style names are now translated, in the menus too, where they were English-only.
- A toolbar button drawn as disabled (Undo with nothing to undo) is reported as unavailable; a hover layer keeps its tooltip (`tst_ToolbarOverflow::disabledButtonsReadAsUnavailableButKeepTooltips`).
- Library results read as one-of-many choices with a selected state, sections and smart folders as tabs, and Grid/List as a choice (`tst_LibraryWindow::itemsAndSectionsReadTheirSelection`).
- The macOS tray icon has an accessibility label: "SnapTray - Screenshot Utility", followed by the tray's recording status (state, elapsed time, mode, audio and warnings) from the start of a recording until it is finished (`Platform_MacTrayAccessibility`).
- While the modal export panel is open, the editor behind it is disabled, so screen readers cannot operate it there either; it is usable again when the panel closes (`tst_RecordingEditor::exportPanelKeepsTheEditorOutOfReach`).
- Sliders read their value with its unit, for example "Default opacity, 100%" (`tst_SettingsCombo::slidersReadTheirUnit`, `Qml_PinHoverBarQml`).

### Ubuntu 22.04 X11 pass (#238)

Ubuntu 22.04.5 on X11 under GNOME (mutter), Qt 6.12.0, debug build of `747e15df`. One 3840 × 2160 display at Xft.dpi 192, so Qt runs at 2×. The app ran with its own `XDG_CONFIG_HOME` and `XDG_DATA_HOME`. Input came from XTest (real X pointer and key events), pictures from `import -window root` and `ffmpeg -f x11grab`. Accessible names were read from the AT-SPI tree with pyatspi, the same tree Orca reads; no spoken Orca session was run. The seven images in this section document that historical build, including the pin stacking issue later fixed in [#250](#x11-stacking-regression-250). For current examples, see the [editor](#actual-editor-evidence), [capture toolbar](#capture-toolbar) and [pin window](#pin-window).

- **Tests.** 231 of 233 suites pass. `Qml_RecordingPreviewMasks` failed only at 2× with `QT_QUICK_BACKEND=software`: that scene graph tags its device-pixel grab with ratio 1, so the test measured the editor's title instead of the picture. The test now takes the ratio from the grab's size. `Qml_DialogModality::growingDialogStaysOnScreen` fails under mutter at any scale: when a centred dialog grows, the window manager moves it back on screen before `QmlDialog::keepViewOnScreen` runs, and the dialog takes that move for the user's and stops centring. It stays on screen (#252). CI's Xvfb has no window manager, so it does not see either case.
- **Recording and editor.** Real-input session: the record hotkey started a full-screen recording (X11 shared memory, `h264_vaapi`, countdown). In the editor: seek on the timeline, S split at 0:04.005, the second part at 2× (the bar showed "Export 0:03.487 / 0:07.601"), mask, text and zoom from Add effect, four undos and four redos, typing `s`, Space and Delete in the text field without splitting, playing or deleting, Space to play and pause. Closing the window during the MP4 export asked to keep or cancel, and keeping it wrote a 7.623 s file with every edit burned in. The Add effect menu opened downward and its last item was cut off by the window's bottom edge (#253).
- **Capture toolbar and geometry undo.** In region capture a drawn rectangle shows "Selected: Rectangle"; a drag, Ctrl+Z and Ctrl+Shift+Z each act as one step at the right place. Esc during a drag puts the rectangle back, releasing the button afterwards does not move it, and the next Ctrl+Z undoes the previous move, so the cancelled drag never reached the history. Screen Canvas shows the three groups and the finish band. Pin annotation and Screen Canvas drags were not repeated by hand; the shared `ShapeAnnotationEditor` videos and suites pass on this machine.
- **Pins.** The hover bar and its panels never show. Pins bypass the window manager on Linux (`Qt::X11BypassWindowManagerHint`), and override-redirect windows stack above every managed window, including the bar, which is mapped at the right place inside the pin's bottom edge (#250). At 95 % opacity the bar shows faintly through the pin. Keys, badges and the grouped context menu work.
- **Screen readers.** The editor and the pin bar are named. The capture, pin annotation and Screen Canvas toolbars expose no buttons at all: `ToolbarButton.qml` sets no accessible role or name, which affects every platform (#251). The export panel's dialog and each pin window lack a name of their own (#253).

![Esc during a drag in region capture: mid-drag, after Esc, after release, after Ctrl+Z](../assets/images/developer/linux/01-region-esc-during-drag.png)

![Pin at 95 % opacity, with the hover bar visible through it](../assets/images/developer/linux/02-pin-hover-bar-under-pin.png)

![Pin context menu with the Opacity submenu](../assets/images/developer/linux/03-pin-context-menu.png)

![Editor after split, 2× and three effects](../assets/images/developer/linux/04-editor-split-speed-effects.png)

![Closing the editor during an export](../assets/images/developer/linux/05-editor-close-while-exporting.png)

![Screen Canvas toolbar](../assets/images/developer/linux/06-canvas-toolbar.png)

![Narrow editor in Finnish at 2×](../assets/images/developer/linux/07-editor-narrow-fi-2x.png)

Not covered by this pass: a reopened kept project, a narrow or second display, mixed DPI, physical 1× and 1.5× desktops, spoken Orca output, the Library and Settings screen reader trees, and the "drag while changing colour" and crop undo items of #238 by hand.

### Actual editor evidence

The QML integration fixture rendered these screenshots offscreen on Windows 11 with Qt 6.12.0 at 2×. Wide windows measure 1200 × 800 logical pixels and narrow windows measure 640 × 480. The fixture uses a generated clip with solid-colour frames and no audio.

![Wide editor, light appearance](../assets/images/developer/editor-wide-light.png)

![Selected mask, dark appearance](../assets/images/developer/editor-selected-dark.png)

![Export panel, dark appearance](../assets/images/developer/editor-export-dark.png)

![Narrow editor, dark appearance](../assets/images/developer/editor-narrow-dark.png)

### Operation videos

Qt Test sent mouse and key events to the editor offscreen on Windows 11 with Qt 6.12.0. The fixture drew the pointer and captions onto each frame. MP4 versions sit next to each GIF.

- Selection (#218): timeline, picture and inspector stay on one object; Delete, Undo, typing in a time field, Escape.

  ![Selection](../assets/images/developer/editor/videos/editor-218-selection.gif)

- Timeline (#219): move, resize, one undo step per drag, Escape cancels a drag, exact times, cuts and speed with the exported time.

  ![Timeline](../assets/images/developer/editor/videos/editor-219-timeline.gif)

- New recording end to end (#220): trim, split, 2× speed, canvas, text, mask, zoom, export.

  ![New recording](../assets/images/developer/editor/videos/editor-220-flow.gif)

- Kept project (#220): export with "Keep editable projects" on, reopen from the Library's Recordings, delete a mask, undo, redo, export again, reopen again.

  ![Reopened project](../assets/images/developer/editor/videos/editor-220-reopen.gif)

### Export and project states

The export status sits on a solid panel, so it reads the same over any frame. Closing the window during an export asks to keep or cancel it; cancelling keeps every edit. A reopened project says "Project" in the top bar (a new recording that will be kept says "Editable project").

![Exporting](../assets/images/developer/editor/15-exporting-light.png)

![Closing during an export](../assets/images/developer/editor/16-close-while-exporting-dark.png)

![Export cancelled, edits kept](../assets/images/developer/editor/17-export-cancelled-light.png)

![Reopened project](../assets/images/developer/editor/18-reopened-project-dark.png)

### Display scales

The offscreen display uses a base scale of 1×. Setting `QT_SCALE_FACTOR` to `1` and `1.5` keeps the logical window sizes above while changing the number of rendered pixels.

![1×, wide](../assets/images/developer/editor/19-scale-100-wide-light.png)

![1×, narrow](../assets/images/developer/editor/20-scale-100-narrow-light.png)

![1.5×, wide](../assets/images/developer/editor/21-scale-150-wide-light.png)

![1.5×, narrow](../assets/images/developer/editor/22-scale-150-narrow-light.png)

### Long translations

German, Finnish, Russian and Greek are the longest editor translations. Wide (German) and narrow (all four) windows keep every control reachable; the file name, status chip and an inline label elide by design and keep their full text in the tooltip and accessible name.

![German, wide](../assets/images/developer/editor/13-long-translation-wide-de.png)

![German, Greek, Finnish and Russian, narrow](../assets/images/developer/editor/14-long-translation-narrow.png)

### Regenerating the evidence

All of these come from `tests/Qml/tst_RecordingEditor.cpp` and run only when their variable is set:

```bash
cd build
# Screenshots of every editor state (light and dark); add the concept board with SNAPTRAY_EDITOR_CONCEPT=<png>.
SNAPTRAY_EDITOR_DESIGN_DIR=/tmp/editor ./bin/Qml_RecordingEditor designEvidence designEvidenceError
# Repeat with de, el, fi and ru. Combine German 01, 02, 06 and 08 for image 13 and the four 10s in that language order for image 14.
SNAPTRAY_EDITOR_DESIGN_DIR=/tmp/editor SNAPTRAY_EDITOR_TRANSLATION=$PWD/snaptray_de.qm ./bin/Qml_RecordingEditor designEvidence
# Export and project states (15-18).
SNAPTRAY_EDITOR_DESIGN_DIR=/tmp/editor ./bin/Qml_RecordingEditor designEvidenceStates
# On a 1× display, use 01 and 10 for the wide and narrow pairs (19–22).
QT_SCALE_FACTOR=1 SNAPTRAY_EDITOR_DESIGN_DIR=/tmp/editor-1x ./bin/Qml_RecordingEditor designEvidence:light
QT_SCALE_FACTOR=1.5 SNAPTRAY_EDITOR_DESIGN_DIR=/tmp/editor-1.5x ./bin/Qml_RecordingEditor designEvidence:light
# Operation video frames, then a video per scenario.
SNAPTRAY_EDITOR_VIDEO_DIR=/tmp/videos ./bin/Qml_RecordingEditor operationVideo operationVideoReopen
ffmpeg -framerate 10 -i /tmp/videos/218-selection/frame-%05d.png -c:v libx264 -pix_fmt yuv420p editor-218-selection.mp4
```

## Capture toolbar

Applies to the Region Capture toolbar, the Pin Window annotation toolbar, and the Screen Canvas toolbar (#224). Design: `docs/superpowers/specs/2026-11-05-capture-toolbar-design.md`.

### Contract

- **Remove Background** uses the foreground cutout capability and an Assist priority of 5. Pin invokes the same one-step edit as its context menu. Disable Beautify while processing. Restore a suspended draft on cancellation or failure once the pin is visible. Capture keeps its toggle reachable while computing and ready, even if hidden in Settings. The first Esc cancels computation ahead of toolbar navigation. Freeze selection, screen, history and delay while active. Ignore passive display polling silently and explain the lock on explicit requests. Keep Mosaic out of the cutout layer, draw annotations over the checkerboard preview and the transparent export base, and leave recognition input unchanged. Library marks the resulting screenshot as result-only and opens it as a pin.
- **Settings → Capture / Pin Windows → Toolbar** previews visible tools in fixed order with a count and a **Customize…** button. The modal panel keeps the preview and footer in view while grouped icon checkboxes scroll. Changes apply immediately. Done and Esc return focus to Customize. Each page resets independently. List Undo, Redo, Save, Copy and capture Pin once in the locked footer. Filter hidden tools before computing overflow and suggestions. On refresh, cancel hidden drawing tools, forget remembered choices, keep Beautify drafts and clamp even a dragged bar. Quick OCR and Quick Pin bypass visibility changes.
- `include/tools/ToolbarTraits.h` defines the drawing, assistance and completion groups. A separator and 4 px gap mark a group boundary. The finish group has no tinted band. Normal targets are 28×28 for Region Capture and 28×24 for Pin and Canvas.
- `computeToolbarOverflow` collapses lower-priority tools first. Keep the active tool, the tool in use and actions marked `kNeverCollapse` on the bar when they fit. If even these cannot fit alongside **More**, the single menu button provides every action.
- `Tab` and `Shift+Tab` visit the visible options, main toolbar and Region Capture controls once per group, then leave navigation. Arrows move within groups, Home and End jump to the edges, and Up and Down adjust stroke width or an enabled corner radius. Esc leaves navigation before it can cancel the host.
- **More** supports arrows, Home, End, Enter, Space and Esc. When it closes, focus returns to More if available. If overflow changes while navigating, keep focus in the toolbar. A narrow options strip reserves space for paging buttons and reveals the focused control.
- The main and secondary bars share `ToolbarTooltipController`. A first hover waits 350 ms. Moving to the next tool within 400 ms of leaving an open hint skips that wait. Hints wrap within 360 px and the screen bounds, flip when needed and accept neither focus nor clicks.
- With a text, arrow, line, or shape annotation selected, the style strip edits **that annotation**, says `Selected: <type>`, and each change is one undo step (dragging the width slider or clicking through colours coalesces until 500 ms idle). With nothing selected it says `New object` and sets the defaults for the next annotation. Editing a selection never changes the saved defaults. A selected shape keeps its type; emoji, pencil, marker, mosaic, and step badges are not restyled.
- Selection follows the annotation, not its position in the list: erasing other annotations keeps it.
- Color swatches keep a 20×20 face inside adjacent 24×24 hit targets. The style strip keeps its 36 px height.
- Marker's **Snap to text** (#304) is a 24×24 icon toggle styled like Shape's Filled toggle, so its width does not depend on the locale.
  - It sits 2 px after the eyedropper, the spacing of adjacent icon buttons such as Shape's, so the two icon buttons read as one group. The icons are then as far apart as the last swatch is from the eyedropper icon. This replaces #305's 12 px gap before the next section.
  - Off: transparent with the toolbar icon color. Hover: the strip's hover background. On: a solid accent block with the active icon color, also while hovered.
  - Its explanation is in the sub-toolbar tooltip (`ToolOptionsStrip.controlTooltipRequested` → `QmlFloatingSubToolbar` → `ToolbarTooltipController`, shared with the eyedropper; dismissals name their control, so a late one never closes another control's tooltip) and in `Accessible.description`.
  - Screen readers get a checkbox that toggles on both the toggle and press actions.
  - The button shows only the preference, never OCR progress.

### Acceptance

| Check | macOS | Windows | Ubuntu 22.04 X11 |
| --- | --- | --- | --- |
| Remove Background, first Esc, draft restoration, locked selection, transparent output and result-only Library entries | `PinWindow_RemoveBackground`, `RegionSelector_StyleSync`, `App_DelayedCapture`, `Qml_LibraryWindow` | Button absent by capability, pending hardware check | Button absent by capability, pending hardware check |
| Independent visibility, locked tools, reset near the screen edge, hidden suggestions and remembered tools | `Qml_SettingsWindowFeatureGating`, `Qml_ToolbarOverflow`, `Detection_RecognitionSession`, `RegionSelector_StyleSync`, `PinWindow_Transform` | Pending manual pass | Pending manual pass |
| Groups and separators, normal width (light/dark) | Previous macOS capture | Windows fixtures below | Real region capture and Screen Canvas on X11 at 2×; fixtures light and dark |
| Collapse into More on a narrow screen, menu by keyboard | `tst_ToolbarOverflow` | More menu pictured below, keyboard pending | Fixtures at 1×, 1.5× and 2× + `tst_ToolbarOverflow`; no narrow physical screen |
| Selection placement at screen edges and on a narrow side monitor | `tst_ToolbarOverflow::selectionPlacementStaysOnScreen` | Pending manual pass | `tst_ToolbarOverflow` passes; no side monitor |
| Restyle a selected annotation, undo/redo, defaults untouched | `*_StyleSync::selectedArrowStyleIsUndoable` (region, pin, canvas) | Operation videos below | `*_StyleSync` and the operation videos pass locally; real geometry undo and Esc during a drag in region capture, see [Ubuntu pass](#ubuntu-2204-x11-pass-238) |
| Long translation (German) | Previous macOS capture | Narrow German fixture below | Earlier German fixtures on Ubuntu |
| High DPI | Previous Retina captures | 2× screenshots and 1× to 2× marker renders below | Physical 2×; 1× and 1.5× renderings |
| Screen readers (toolbar, More menu, strip label) | Toolbar, More and the style strip: AX audit passed after #238 and #248 fixes ([audit](#macos-accessibility-audit)); no VoiceOver speech session | Pending Narrator pass | Fails on `747e15df` (before #247): AT-SPI showed the strip label but no toolbar buttons; `ToolbarButton.qml` set no accessible role or name, on every platform (#251). #247 names the buttons; not re-checked on Ubuntu |

At 380 px wide, the main toolbar moves lower-priority tools into More. Use the paging arrows on the style strip to reach the remaining controls.

### Evidence

Rendered offscreen on Windows 11 with Qt 6.12.0 at 2× using the toolbar, More menu and style strip QML over a sample screenshot. Style edits go through `AnnotationStyleEditor` and `AnnotationLayer`.

![Normal width, light](../assets/images/developer/toolbar/01-normal-light.png)

![Arrow selected, light](../assets/images/developer/toolbar/02-selected-light.png)

![Arrow selected, dark](../assets/images/developer/toolbar/02-selected-dark.png)

![Narrow screen with More open, dark](../assets/images/developer/toolbar/03-narrow-more-dark.png)

![Narrow screen, arrow selected, German](../assets/images/developer/toolbar/04-narrow-selected-light-de.png)

Operation video: select an arrow, change its colour and width, undo, redo, deselect. MP4 next to the GIF.

![Selected-object styling](../assets/images/developer/toolbar/videos/toolbar-selected-style.gif)

Geometry undo (#237): drag a rectangle, rotate it, change its colour, undo three times (colour, rotation, position come back in turn), redo, then press Esc during another drag. The drags go through the same `ShapeAnnotationEditor` all three surfaces use. Move, resize, rotate, arrow endpoint/curve and polyline vertex drags, and a text re-edit are each one undo step; style and geometry steps undo independently.

![Geometry undo](../assets/images/developer/toolbar/videos/annotation-geometry-undo.gif)

#### Marker Snap to text (#304)

Rendered offscreen on Windows 11 with Qt 6.12.0 from the real toolbar and style strip QML, with the tooltip drawn inline where `ToolbarTooltipController` places it.

States at 2×, light and dark (rows): off, off with the tooltip, on, and on with the tooltip (columns).

![Snap to text states, light and dark](../assets/images/developer/toolbar/marker-snap-text-states.png)

The icon at 14 px next to the eyedropper, on 1×, 1.25×, 1.5× and 2× (rows), off / hovered / on, light and dark (columns). Its strokes sit on 14 px pixel centers, so it is pixel-sharp at 1× and stays crisp at 1.5× and 2×. At 1.25× it is anti-aliased, but each stroke stays separate: three strokes 3 px apart at 14 px cannot also line up with the 18 px raster.

![Snap to text icon at four device pixel ratios](../assets/images/developer/toolbar/marker-snap-text-dpr.png)

The tooltip in English, Traditional Chinese and Greek (the longest translation) at 2×. The toggle stays 24 px in every language (only the existing "New object" label changes the strip's width), and the tooltip is not cut off:

![Snap to text tooltip in three languages](../assets/images/developer/toolbar/marker-snap-text-locales.png)

### Regenerating the toolbar evidence

The capture, Pin annotation and canvas bars share the annotation palette in `ComponentTokens`. Keep visual states inside the existing button bounds. The resting Pin hover bar uses its own style. Run `hostStates` to capture both themes and compare the JSON geometry and overflow order across changes.

```bash
SNAPTRAY_TOOLBAR_DESIGN_DIR=/tmp/toolbar-hosts ./build/tests/Qml_ToolbarEvidence hostStates
```

```bash
cd build
SNAPTRAY_TOOLBAR_DESIGN_DIR=../docs/assets/images/developer/toolbar ./bin/Qml_ToolbarEvidence toolbarStates
SNAPTRAY_TOOLBAR_DESIGN_DIR=../docs/assets/images/developer/toolbar SNAPTRAY_TOOLBAR_TRANSLATION=$PWD/snaptray_de.qm ./bin/Qml_ToolbarEvidence toolbarStates:light
SNAPTRAY_TOOLBAR_VIDEO_DIR=/tmp/toolbar-video ./bin/Qml_ToolbarEvidence operationVideo
ffmpeg -framerate 10 -i /tmp/toolbar-video/frame-%05d.png -pix_fmt yuv420p toolbar-selected-style.mp4
SNAPTRAY_TOOLBAR_VIDEO_DIR=/tmp/toolbar-video ./bin/Qml_ToolbarEvidence geometryUndoVideo
ffmpeg -framerate 10 -i /tmp/toolbar-video/geometry-undo/frame-%05d.png -pix_fmt yuv420p annotation-geometry-undo.mp4
SNAPTRAY_TOOLBAR_DESIGN_DIR=/tmp/marker-snap ./bin/Qml_ToolbarEvidence markerTextSnapStates
SNAPTRAY_TOOLBAR_DESIGN_DIR=/tmp/marker-snap SNAPTRAY_TOOLBAR_TRANSLATION=$PWD/snaptray_zh_TW.qm ./bin/Qml_ToolbarEvidence markerTextSnapStates:light
```

On Windows with `QT_QPA_PLATFORM=offscreen`, also set `QT_QPA_FONTDIR=C:\Windows\Fonts`, or text renders as boxes. Use `QT_SCALE_FACTOR` (1, 1.25, 1.5, 2) to render other device pixel ratios. The three Snap to text sheets are crops of those renders.

## Pin window

Applies to pin windows (#225). Design: `docs/superpowers/specs/2026-11-05-pin-window-controls-design.md`.

### Contract

- A pin is the image. Resting the pointer on it for 300 ms shows a hover bar inside its bottom edge (`PinHoverBar`, a non-activating QML tool window): **Zoom N%**, **Opacity N%**, a Live/Paused chip while Live Update runs, **Annotate** and **⋯**. It fades 500 ms after the pointer leaves the pin, the bar and its panel, and never shows during a drag or edge resize, with the annotation toolbar open, in region-layout editing, in click-through, or with "Show controls on hover" off.
- The bar keeps an 8 px inset on every side. When the full bar does not fit, it shows the two values and **⋯**; when even that does not fit, it is not shown. Both widths are measured (labels differ by language).
- A value opens a panel above its button: slider, presets and **Reset to 100%**; Esc, another key or a click outside closes it.
- Keys on a focused pin: `Ctrl/Cmd` + `=` / `-` / `0` (zoom in, out, reset), `[` / `]` (opacity), `Ctrl/Cmd` + `]` (reset opacity), `Space` (annotate), `L` / `P` (Live). The bar and panel are pointer-only (non-activating windows); every action on them has one of these keys, and any key other than Esc closes an open panel before the pin handles it.
- Badges name the value ("Zoom 150%", "Opacity 80%") for every change; the zoom badge moves to the top-right while Live Update holds the top-left.
- Click-through shows "Click-through · Turn off ✕" on the shared glass at the pin's top-right; the tray adds "Turn Off Click-through for All Pins" while any pin uses it.
- The context menu is grouped View | Output | Modes | Pins | Close, with shortcut hints.

### Acceptance matrix

| Check | macOS | Windows | Ubuntu 22.04 X11 beta |
| --- | --- | --- | --- |
| Build and repository tests | `scripts/run-tests.sh`, all suites | Local Windows build passed; focused UI regression 7/7; earlier full baseline and reruns documented in #210 | CI build and tests only |
| Hover bar, panels, compact bar, light/dark/German | Previous fixture run | `PinWindow_Evidence` below, manual pass pending (#238) | Original GNOME stacking failure fixed in #250; native stacking regression passes (see below). Full theme/localization manual pass remains pending |
| Bar follows pin drag/zoom; hides in excluded states | `PinWindow_PinHoverBar`, `PinWindow_PinHoverIntegration` | CI tests only | Both automated suites pass under GNOME X11 / Qt 6.12.0 (#250); physical-pointer acceptance remains pending |
| Click-through pill and tray exit | `PinWindow_Transform`, `App_MainApplicationTrayMenu` | Screenshot below, tray exit pending (#238) | Not supported (no click-through) |
| Physical DPI scales | 2× only | Pending (#238) | Physical 2×; 1× and 1.5× renderings |
| Screen reader names | AX audit passed after #238 fixes ([audit](#macos-accessibility-audit)); no VoiceOver speech session; `Qml_PinHoverBarQml`, `PinWindow_Transform` | Pending (Narrator) | AT-SPI exposes "Pin controls" with named buttons; on `747e15df` (before #247) the pin window itself carried only the app name (#253) |

### X11 stacking regression (#250)

The hover bar and value panel inherit the pin owner's
`X11BypassWindowManagerHint` before native window creation. Their existing
`raise()` after showing then keeps them above an override-redirect pin, while
ordinary managed owners keep managed overlays.

On Ubuntu 22.04.5 / GNOME X11 / Qt 6.12.0, the new
`PinWindow_PinHoverIntegration::x11HoverWindowsStackAbovePin` failed before
this fix and passed after it, for both lazy creation and windows prepared for
Live Update capture exclusion. It checks native root-child stacking order
(including WM frames), map state and override-redirect state for the bar and
both panels, then hides and re-shows the bar after raising the pin.

Run it from a GNOME X11 session after building the test target:

```bash
QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software \
  ./build/bin/PinWindow_PinHoverIntegration x11HoverWindowsStackAbovePin
```

The same test runs under Xvfb in CI, but a pass there alone is not evidence of
correct stacking under a window manager. This automated check does not replace
the remaining manual theme, localization and accessibility acceptance items.

### Evidence

The fixture rendered the pin and its floating controls offscreen on Windows 11 with Qt 6.12.0 at 2×. It composited the windows at their logical positions over a generated backdrop. The Live example uses simulated status without starting capture.

![Hover bar](../assets/images/developer/pin/01-hover-bar-light.png)

![Zoom panel](../assets/images/developer/pin/02-zoom-panel-light.png)

![Hover bar, dark, Live](../assets/images/developer/pin/05-live-chip-dark.png)

![Hover bar, German](../assets/images/developer/pin/01-hover-bar-light-de.png)

![Click-through](../assets/images/developer/pin/06-click-through-dark.png)

Operation video: hover, zoom panel, reset, opacity panel, leave.

![Pin hover controls](../assets/images/developer/pin/videos/pin-hover-controls.gif)

### Regenerating the pin evidence

```bash
cd build
SNAPTRAY_PIN_DESIGN_DIR=../docs/assets/images/developer/pin ./bin/PinWindow_Evidence screenshots
SNAPTRAY_PIN_DESIGN_DIR=../docs/assets/images/developer/pin SNAPTRAY_PIN_TRANSLATION=$PWD/snaptray_de.qm ./bin/PinWindow_Evidence screenshots:light
SNAPTRAY_PIN_VIDEO_DIR=/tmp/pin-video ./bin/PinWindow_Evidence operationVideo
ffmpeg -framerate 10 -i /tmp/pin-video/frame-%05d.png -pix_fmt yuv420p -vf "pad=ceil(iw/2)*2:ceil(ih/2)*2" pin-hover-controls.mp4
```

## Library

Applies to the Library window (#226): the former History window, now holding screenshots and editable recording projects. Design: `docs/superpowers/specs/2026-11-05-capture-library-design.md`.

### Contract

- One window, opened by the tray's **Library** (hotkey "Library") and, on its **Recordings** section, by **Recording Library...**. The storage models stay separate: `HistoryStore` for screenshots, `RecordingProjects` for projects. `LibraryModel` maps both into one list, and every row keeps its source row so actions reach the right backend.
- The horizontal tabs show **All Captures**, **Screenshots** and **Recordings** with counts. Smart folders are under Screenshots. Group by local day except for size order. Keep unknown dates last in both time orders. Project creation and modification are separate from capture time.
- No row has its own buttons. One command bar and one context menu act on the selection, with actions for its kind:
  - Screenshots show Edit, Pin and Copy. More offers Save As..., Export... and Delete...
  - Projects show Open in Editor and Show Saved File (enabled when the file exists). More offers Show Project Folder and Delete Project...

  The caption says what is selected. `Return` opens, `Delete` asks. The confirmation initially focuses Cancel.
- Arrow keys follow the visible grid or list. Home, End and page keys move through results. Shift+F10 or Menu opens the selected item's actions. Esc first dismisses the active popup, then a pending confirmation, then the details overlay, then the window.
- Space previews the local thumbnail. Keep selection by key across view changes. Close the preview when filtering removes the key. Invalidate both preview sizes while a changed recording thumbnail is unavailable.
- Grid cards show a title and a single summary line. Projects show a duration badge. Keep the kind in the accessible name and full details in Preview and the tooltip. A project's detail line says whether it was saved and under which name, or that the saved file was moved, or that it is open in the recording preview. A project open in the preview cannot be opened again or deleted.
- Delete always asks, in a strip above the results that names what goes and what stays. Esc, Cancel or a new selection cancels it, and Esc closes the window only when nothing is pending.
- Where projects are shown, a note says that projects keep the full recording, how many days unchanged projects are kept, and whether keeping is off.
- At 1040 px and above the details panel is docked by default. At 820–1039 px it overlays the results. Below 820 px the same button opens quick preview. The minimum window width is 640 px.
- Only a confirmed recovery may publish a separate recording. Ordinary open never falls through to recovery. Reject stale results and exclude unrelated sidecars. Skip automatic cleanup if the manifest lacks a valid modification date.

### Surfaces

The header and results use the same opaque surfaces as Settings. Selection combines a tinted surface with a heavier edge. Date headings are presentation rows, never action targets. Both views use the same key and command handlers. The inspector scrolls independently of its actions. Verify the focus return when dismissing an overlay and keep actions reachable in a narrow window.

### Acceptance matrix

| Check | macOS | Windows | Ubuntu 22.04 X11 beta |
| --- | --- | --- | --- |
| Build and repository tests | `scripts/run-tests.sh` | Local Windows build passed; focused UI regression 7/7; earlier full baseline and reruns documented in #210 | CI build and tests only |
| Sections, counts, merge order, roles | `Qml_LibraryModel`, `Qml_LibraryWindow` | CI tests only | CI tests only |
| Actions per kind, delete confirmation, busy project, privacy note | `Qml_LibraryWindow` | CI tests only | CI tests only |
| Wide and narrow, light/dark/German | Previous fixture run | `Qml_LibraryEvidence` below, manual pass pending (#238) | Fixtures on Ubuntu at 2×, light and dark; German not run |
| Physical DPI scales | 2× only | Pending (#238) | Physical 2× only |
| Screen reader names | AX audit passed after #238 and #248 fixes ([audit](#macos-accessibility-audit)); no VoiceOver speech session | Pending (Narrator) | Not inspected |

### Evidence

The Library fixture rendered generated screenshots and recording projects offscreen on Windows 11 with Qt 6.12.0 at 2×.

![All Captures, a project selected](../assets/images/developer/library/01-library-all-light.png)

![Recordings, list view, dark](../assets/images/developer/library/02-recordings-list-dark.png)

![Delete Project confirmation](../assets/images/developer/library/03-delete-project-light.png)

![Narrow window, Screenshots](../assets/images/developer/library/04-narrow-screenshots-dark.png)

![All Captures, German](../assets/images/developer/library/01-library-all-light-de.png)

### Regenerating the Library evidence

```bash
cd build
SNAPTRAY_LIBRARY_DESIGN_DIR=../docs/assets/images/developer/library ./bin/Qml_LibraryEvidence screenshots
SNAPTRAY_LIBRARY_DESIGN_DIR=../docs/assets/images/developer/library SNAPTRAY_LIBRARY_TRANSLATION=$PWD/snaptray_de.qm ./bin/Qml_LibraryEvidence screenshots:light
```

## Settings and Beautify

Applies to the Settings window and the Beautify panel (#227). Design: `docs/superpowers/specs/2026-11-06-settings-beautify-design.md`.

### Contract

- **Pages by task:** General, Capture, Pin Windows, Recording, Saving, Text Recognition, Device Sync, Hotkeys. Updates and About come after a divider.
  - Recording is shown only when `recordingSupported`, and Text Recognition only when `ocrSettingsVisible`.
  - Device Sync appears when its controller is registered. Pages load on first selection.
  - The keys are `general`, `capture`, `pins`, `recording`, `saving`, `ocr`, `devicesync`, `hotkeys`, `updates`, `about`. `SettingsWindow.selectPage(key)` opens one.
- **What moved:**
  - Advanced is split. Capture gets After Capture and Region Selector. Pin Windows gets Appearance and Steps.
  - Files and Watermark become Saving.
  - "Max history entries" becomes **Saving > Library > Screenshots kept in Library**.
  - Setting keys, managers and stored values are unchanged.
- **Forms:** use SettingsCard for related fields, SettingsSegments for short mutually exclusive choices, and SettingsRow reset actions that return focus to the editor.
- **Page header:** every page except About starts with `SettingsPageHeader`, a title and one sentence. The header can hold a page-wide action, such as Hotkeys' **Restore All Defaults**.
- **Search:** a "Search settings" field tops the sidebar (`Ctrl+F`/`Cmd+F`). It finds pages by name, settings by label, section or page (translated and English), and hotkeys by action name. Opening a setting reveals its row and focuses the available editor, skipping the reset action. A changed query cancels pending navigation. Input method composition takes precedence over result selection. `Esc` clears the search.
- **Defaults and reset:**
  - Settings save at once. In Saving, expand the matching group before measuring or focusing a search result. Preview the watermark on a 1280 × 720 logical sample and keep Margin between Opacity and Position.
  - Pin Windows shows a sample for opacity and hover controls. Use steppers for zoom and opacity increments and the Library retention count. Separate groups with spacing in both themes.
  - A row with a `resetKey` shows a reset button in its left gutter while its value differs from the manager default; `SettingsBackend.resetSetting` writes the default through the property. Hotkeys keep their per-shortcut Reset and Restore All Defaults.
- `SettingsRow` adapts the label column to the row width and reserves space for the control. It widens the label for long words when space permits, then wraps remaining overflow.
- **Beautify, results first:**
  - Region capture and Pin share the quick strip and editor. Keep the effect flag separate from the selected annotation tool. Map input through the same inset and scale as the preview. A scaled preview must never be used as the export source.
  - Keep Copy and Save in the footer. Pin also has a split Save button for Export. Escape dismisses the innermost interaction before leaving the editor.
  - Run `inlineBeautify` in `RegionSelector_StyleSync` and `PinWindow_StyleSync` with `SNAPTRAY_INLINE_EVIDENCE` set to an existing directory to capture both themes. Optionally set `SNAPTRAY_INLINE_TRANSLATION` to a compiled catalog. Run `RegionSelector_StyleSync beautifyOutput` for copy, save and pin handoff.
  - Reserve 16 logical pixels at each screen edge. At 960 × 620 available, use a split view up to 1280 × 820 in the editor (1120 × 740 for the standalone panel) with a 304–348 inspector. Below either threshold, put the preview above the inspector in a 360-wide panel. Keep the header, preview and footer outside the scrolling controls. Reuse the controls during screen changes.
  - Compact, Standard, Spacious and Flat change padding, corners and shadow. The cards crop one shared low-resolution sample. The main preview uses BeautifyRenderer and preserves the output aspect ratio. Use circular gradient swatches in the editor and wrap them on narrow screens.
  - Customize opens the full inspector with background type, colors or image, padding, corners, shadow, blur, border, aspect ratio and nine alignment positions.
  - Manage up to eight saved styles. Confirm replacements by name against the shared library revision, including at capacity. Rename with F2, remove with Delete, and dismiss the innermost interaction with Esc.
  - Only PinWindow commits accepted Copy, Save and Export looks. A later cancelled file dialog keeps that look. Rejecting a busy request leaves both preferences and the pin untouched. Keep history assets private to the pin. Require an explicitly chosen and confirmed file before saving a snapshot as a reusable image style.
  - Set `SNAPTRAY_BEAUTIFY_MATRIX=1` with `SNAPTRAY_SETTINGS_DESIGN_DIR` when running `Qml_SettingsEvidence` to capture both themes.
- **Keyboard and names:**
  - Style cards, swatches, color chips and Customize are Tab stops. Space and Return activate them.
  - Each has a button role and a name ("Style: Standard", "Background: Ocean"). Cards and swatches also report checked.
  - A chosen item has a thicker ring as well as the accent colour.

### Acceptance matrix

| Check | macOS | Windows | Ubuntu 22.04 X11 beta |
| --- | --- | --- | --- |
| Build and repository tests | `scripts/run-tests.sh` | Local Windows build passed; focused UI regression 7/7; earlier full baseline and reruns documented in #210 | CI build and tests only |
| Page order, groups, gating, removed pages | `Qml_SettingsWindowFeatureGating` | CI tests only | CI tests only |
| Former settings reachable on their new page | `Qml_SettingsWindowFeatureGating` | CI tests only | CI tests only |
| Style and background presets, chosen and Custom states | `Qml_BeautifyPanelBackend`, `Qml_BeautifyPanelQml` | CI tests only | CI tests only |
| Per-setting reset, search and reveal, label column | `Qml_SettingsWindowFeatureGating` | CI tests only | CI tests only |
| Saved styles | `Qml_BeautifyPanelBackend`, `Qml_BeautifyPanelQml` | CI tests only | CI tests only |
| Moved strings keep their translations | `Settings_QmlTranslations` | CI tests only | CI tests only |
| Ordinary and minimum window, light/dark/German | Previous fixture run | `Qml_SettingsEvidence` below, manual pass pending (#238) | Fixtures on Ubuntu at 2×, light and dark; German not run |
| Physical DPI scales | 2× only | Pending (#238) | Physical 2× only |
| Screen reader names | AX audit passed after #238 fixes ([audit](#macos-accessibility-audit)); no VoiceOver speech session; `Qml_SettingsWindowFeatureGating`, `Qml_SettingsCombo` | Pending (Narrator) | Not inspected |

### Evidence

Rendered offscreen on Windows 11 with Qt 6.12.0 at 2× using the Settings and Beautify fixture.

![Settings, Capture page](../assets/images/developer/settings/01-settings-capture-light.png)

![Settings, Saving page with watermark preview and Library settings, dark](../assets/images/developer/settings/02-settings-saving-dark.png)

![Settings at the minimum window size, Pin Windows](../assets/images/developer/settings/03-settings-pins-minimum-light.png)

![Beautify, styles and backgrounds](../assets/images/developer/settings/04-beautify-styles-light.png)

![Beautify, Spacious with Customize open, dark](../assets/images/developer/settings/05-beautify-customize-dark.png)

![Settings search for "watermark", Saving opened at the result, a changed setting with its reset button](../assets/images/developer/settings/06-settings-search-light.png)

![Beautify with saved styles, dark](../assets/images/developer/settings/07-beautify-saved-dark.png)

![Settings, Capture page, German](../assets/images/developer/settings/01-settings-capture-light-de.png)

![Beautify, German](../assets/images/developer/settings/04-beautify-styles-light-de.png)

### Regenerating the Settings evidence

```bash
cd build
SNAPTRAY_SETTINGS_DESIGN_DIR=../docs/assets/images/developer/settings ./bin/Qml_SettingsEvidence screenshots
SNAPTRAY_SETTINGS_DESIGN_DIR=../docs/assets/images/developer/settings SNAPTRAY_SETTINGS_TRANSLATION=$PWD/snaptray_de.qm ./bin/Qml_SettingsEvidence screenshots:light
```
