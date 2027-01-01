---
last_modified_at: 2026-12-25
layout: docs
title: Architecture Overview
seo_title: "SnapTray Architecture: Subsystems, Boundaries and Layers"
description: Repository structure, library boundaries, subsystem responsibilities, platform abstractions, and contributor-facing development conventions.
permalink: /developer/architecture/
lang: en
route_key: developer_architecture
nav_data: developer_nav
docs_copy_key: developer
---

## Tech stack

- Language: C++17
- Framework: Qt 6
- Build system: CMake + Ninja
- UI technologies: Qt Widgets plus QML overlays and settings surfaces
- Packaging targets: macOS DMG, Windows NSIS, Windows MSIX, Linux AppImage beta

## Repository structure

```text
snap-tray/
├── include/                    # Public headers and subsystem interfaces
│   ├── annotation/             # Annotation context and host adapter
│   ├── annotations/            # Annotation item types
│   ├── beautify/               # Beautify interfaces and settings
│   ├── capture/                # Capture engine interfaces
│   ├── cli/                    # CLI handler, commands, IPC protocol
│   ├── colorwidgets/           # Custom color widgets
│   ├── cursor/                 # Cursor management
│   ├── detection/              # Table detection, text-line and boundary snapping
│   ├── encoding/               # Video, GIF, WebP encoders
│   ├── external/               # Vendored single-header dependencies
│   ├── history/                # History data models and helpers
│   ├── hotkey/                 # Hotkey manager and action types
│   ├── pinwindow/              # Pin window components
│   ├── platform/               # Platform abstraction layer
│   ├── qml/                    # QML bridges and view models
│   ├── recording/              # Recording timing, sidecars, edit state, and effects
│   ├── region/                 # Region selector components
│   ├── scrollcapture/          # Scroll area detection, scroll injection, frame alignment (#265)
│   ├── settings/               # Settings managers
│   ├── sync/                   # Device Sync service, sessions, pairing, and crypto
│   ├── tools/                  # Tool registry and handlers
│   ├── ui/                     # Cross-cutting UI helpers and theme
│   ├── update/                 # Auto-update classes
│   ├── utils/                  # Utility helpers
│   ├── video/                  # Playback and recording UI
│   └── widgets/                # Custom widgets and dialogs
├── src/                        # Implementations mirroring include/
│   ├── qml/components/         # Shared QML blocks
│   ├── qml/controls/           # Reusable controls
│   ├── qml/dialogs/            # Dialog surfaces
│   ├── qml/panels/             # Capture overlay panels
│   ├── qml/pin/                # Pin window hover controls
│   ├── qml/recording/          # Recording overlays
│   ├── qml/settings/           # Settings pages
│   ├── qml/tokens/             # QML design tokens
│   └── qml/toolbar/            # Floating toolbar surfaces
├── tests/                      # Qt Test suites by subsystem
├── tools/                      # Developer-only executables (probes, inspectors, prototypes)
├── docs/                       # Website, user docs, and developer docs
├── packaging/                  # Platform packaging
├── cmake/                      # CMake templates and patches
├── resources/                  # Icons, recording cursors, and Qt resource files
├── scripts/                    # Build, test, release, and measurement scripts
├── translations/               # Translation sources and outputs
└── CMakeLists.txt              # Top-level configuration and dependency setup
```

## Library architecture

SnapTray uses a modular static-library-oriented structure:

1. `snaptray_core`: annotations, settings, cursor management, utilities, CLI-adjacent shared logic
2. `snaptray_colorwidgets`: custom color picking UI
3. `snaptray_algorithms`: detection and image analysis
4. `snaptray_platform`: platform-specific capture, encoding, playback, install source, and OS integration
5. `snaptray_cli`: command-line parsing and local CLI execution
6. `snaptray_ui`: region selector, pin windows, recording workflow, toolbar, settings surfaces
7. `SnapTray`: main executable

## Architecture patterns

### Settings managers are the preferred configuration boundary

Use subsystem-specific settings managers instead of ad-hoc `QSettings` access.

- `AnnotationSettingsManager`
- `AutoLaunchSettingsManager`
- `BeautifySettingsManager`
- `DeviceSyncSettingsManager`
- `FileSettingsManager`
- `OCRSettingsManager`
- `PinWindowSettingsManager`
- `RecordingSettingsManager`
- `RegionCaptureSettingsManager`
- `ScreenCanvasSettingsManager`
- `UpdateSettingsManager`
- `WatermarkSettingsManager`
- `WindowsPrintScreenSettingsManager`
- `LanguageManager`

### Hotkey registration is centralized

Use `HotkeyManager` rather than constructing `QHotkey` objects directly in feature code. Actions are grouped by category in `HotkeyAction`.

### Tool behavior is data-driven

Tools are defined by `ToolId`, `ToolDefinition`, handlers, and the `ToolRegistry`. Prefer lookup tables and capability maps over large `switch` statements.

### Platform abstraction is explicit

Use `PlatformFeatures` and the platform-specific implementation layer instead of sprinkling OS checks across feature code.

`QtQuickBackendPolicy` selects the Qt Quick rendering backend before application startup. Linux beta uses the software scene graph to avoid OpenGL initialization and synchronization delays when capture toolbars appear; Windows 10 also uses software rendering, while macOS and Windows 11 retain the platform default. This policy affects QML UI rendering, not screenshot pixels or annotation rendering.

### Floating glass panels use shared rendering helpers

Use `GlassRenderer` and the existing toolbar style configuration rather than local one-off panel rendering logic.

## Platform-specific code map

| Feature | Windows | macOS | Linux beta |
|---|---|---|---|
| Screen capture | `WGCCaptureEngine_win.cpp` (default, `recording/windowsGraphicsCapture`); `DXGICaptureEngine_win.cpp` (fallback) | `SCKCaptureEngine_mac.mm` | `X11CaptureEngine_linux.cpp` on X11 when `SNAPTRAY_ENABLE_LINUX_RECORDING` is on; `QtCaptureEngine.cpp` otherwise |
| Video encoding | `MediaFoundationEncoder.cpp` (+ `D3D11Nv12Converter_win.cpp` for GPU frames) | `AVFoundationEncoder.mm` | `FFmpegEncoder_linux.cpp` |
| Audio capture | `WASAPIAudioCaptureEngine_win.cpp` | `CoreAudioCaptureEngine_mac.mm` | `PulseAudioCaptureEngine_linux.cpp` |
| Video playback | `MediaFoundationPlayer_win.cpp` | `AVFoundationPlayer_mac.mm` | `FFmpegPlayer_linux.cpp` |
| Window detection | `WindowDetector_win.cpp` | `WindowDetector.mm` | `WindowDetector_linux.cpp` (X11) |
| Scroll area detection and input (#265) | `ScrollCapturePlatform_win.cpp` (UI Automation) | `ScrollCapturePlatform_mac.mm` (Accessibility) | `ScrollCapturePlatform_stub.cpp` (not supported) |
| [Scrolling capture application](https://github.com/victorfu/snap-tray/blob/main/docs/developer/scrolling-capture-handoff.md) | `WindowScrollCapture.cpp` and `WindowScrollBackend_win.cpp` (Debug only) | `WindowScrollCapture.cpp` and `WindowScrollBackend_mac.mm` (Debug only) | Unsupported |
| OCR | `OCRManager_win.cpp` | `OCRManager.mm` | Not supported (`OCRManager_linux.cpp` is a stub) |
| Window level | `WindowLevel_win.cpp` | `WindowLevel_mac.mm` | `WindowLevel_linux.cpp` |
| Platform features | `PlatformFeatures_win.cpp` | `PlatformFeatures_mac.mm` | `PlatformFeatures_linux.cpp` |
| Auto-launch | `AutoLaunchManager_win.cpp` | `AutoLaunchManager_mac.mm` | `AutoLaunchManager_linux.cpp` |
| Install source | `InstallSourceDetector_win.cpp` | `InstallSourceDetector_mac.mm` | `InstallSourceDetector_linux.cpp` |
| PATH utilities | `PathEnvUtils_win.cpp` | N/A | N/A |
| Image color space | N/A | `ImageColorSpaceHelper_mac.mm` | N/A |

On Linux X11, SnapTray sends timestamped BGRA and PCM in a streaming Matroska container to the system `ffmpeg` process. Closing stdin finalizes the MP4. The host `ffprobe` supplies stream metadata. Pause and resume use the existing capture clock.

## Key components

### Core managers

- `CaptureManager`: entry point for region capture workflow
- `PinWindowManager`: lifecycle of floating pin windows
- `ScreenCanvasManager`: full-screen annotation sessions
- `RecordingManager`: recording state machine
- `SingleInstanceGuard`: single-instance enforcement
- `HotkeyManager`: global hotkey registration
- `CLIHandler`: command parsing and IPC dispatch
- `UpdateCoordinator`: native update orchestration

### Region selector subsystem

Important extracted parts under `src/region/`:

- `SelectionStateManager`
- `MagnifierPanel`
- `UpdateThrottler`
- `TextAnnotationEditor`
- `ShapeAnnotationEditor`
- `RegionExportManager`
- `RegionInputHandler`
- `RegionPainter`
- `RegionToolbarHandler`
- `RegionSettingsHelper`
- `SelectionDirtyRegionPlanner`
- `SelectionResizeHelper`
- `CaptureShortcutHintsOverlay`

### Pin window subsystem

Important extracted parts under `src/pinwindow/`:

- `ResizeHandler`
- `UIIndicators`
- `ClickThroughExitButton`
- `PinWindowPlacement`
- `RegionLayoutManager`
- `RegionLayoutRenderer`
- `PinMergeHelper`

Capture history is recorded by `RegionSelector` through `HistoryRecorder` and `HistoryStore` under `src/history/`. Creating a pin window through `PinWindowManager::createPinWindow` does not persist history. Entries are immutable: every export adds one and none is rewritten. `HistoryStore` builds an entry in a `.staging-<id>` directory and commits it with one directory rename, so a failed or interrupted write leaves no entry (the next write clears leftovers). The manifest carries `schemaVersion` (`HistoryStore::kSchemaVersion`; manifests without one are version 1); an entry from a newer version is listed but not replayable. Replay is validate-then-commit (#352): `SnapTray::loadHistoryReplayDocument` (`history/HistoryReplayDocument.h`) reads the canvas, checks the geometry and decodes `annotations.json` with `SnapTray::decodeAnnotationItems` (which touches no layer) before `commitHistoryReplayEntry` changes anything, so an entry that cannot be loaded leaves the current canvas, selection, annotations, Undo/Redo and replay index as they were. `CaptureManager::startHistoryReplay` runs the same check before it grabs the screen, so the Library never opens a selector for a damaged entry, and `,`/`.` navigation steps over entries that do not load. A missing, empty or malformed annotations file is a damaged entry, never "no annotations" (that is `{"items":[]}`): the bare canvas would show what a mosaic was hiding. A beautified export from a pin (#344) adds an entry whose manifest holds the exact `BeautifySettings` (`beautify/BeautifySettingsJson.h`, pixel values, never a style name). While the pin still shows exactly what its capture produced, the new entry takes over that capture's canvas and annotations (`documentSourceEntryId`); otherwise its canvas is the pin's picture with the pin's edits flattened in (`PinWindow::exportPixmapForMerge`, so without opacity and watermark). Replaying a beautified entry hands its settings to the pin made from it (`RegionSelector::historyReplayBeautify` → `PinWindow::setHistoryOrigin`), and that pin's Beautify panel opens with them instead of the global last-used settings.

### Annotation subsystem

#### Optional arrow bindings (#356)

The arrow options strip has a default-off **Link objects** toggle, stored by
`AnnotationSettingsManager`. It creates persistent endpoint links to rectangles,
ellipses and text boxes only; polylines and screenshot pixels are not targets.
Dragging an endpoint over a target shows an outline. Dropping on empty space
unlinks that endpoint. Turning the toggle off stops creating links; existing links
still follow their targets. Moving the whole arrow unlinks both ends. Target
rotation, scale and text mirroring transform the normalized local anchor. Each
endpoint delta shifts the quadratic control point by half that delta, preserving
its offset from the endpoint midpoint, including when the endpoints coincide.

`AnnotationItem::persistentId()` is a document UUID, separate from the layer's
runtime history/selection ID. New scene insertions (including copies) get fresh IDs;
arrow copies keep references to the original targets. JSON saves UUIDs, optional
endpoint bindings, and the resolved geometry. Legacy items get fresh UUIDs.
Missing, invalid, duplicate or unsupported target references become free endpoints
at their saved positions. Extra fields remain readable by older versions; saving
in an older version loses bindings. Reverting the feature leaves any saved JSON
fields and preference key on disk but does not migrate or delete documents.

`AnnotationLayer` maintains target-to-arrow dependencies and observes target
geometry changes, including text layout edits. Moving a target changes only its
connected arrows. During a drag the target and connected arrows form a transient
group above the cached static scene (in their relative drawing order), matching
the existing selected-item drag presentation; idle rendering and export use the
full layer order. Removal records retain detached relationships for undo and erase
cancellation. Snapshots preserve IDs without retaining scene callbacks. Canvas-wide
translations suppress dependency propagation until all owned objects are moved,
so endpoints are not translated twice. Hints are drawn only by interactive hosts,
never by the export path.

### Recording subsystem

- `QmlRecordingControlBar`
- `QmlCountdownOverlay`
- `RecordingInitTask`
- `RecordingRegionNormalizer`
- `SessionClock`, `FramePacer`, `CapturedFrame` (`src/recording/`): video frame timing
- `CursorTimelineRecorder`, `CursorProbe`, `CursorTimeline` (`src/recording/`): pointer sidecar

#### Frame timing

Every frame carries the monotonic time it was captured (`CapturedFrame::sourceTimeNs`). Backends that capture on their own thread (`deliversFrames()`, X11 today) stamp frames there and emit `frameCaptured`. Polling backends are stamped when `RecordingManager` reads them. `SessionClock` turns capture time into recording time: frames before the start gate (preparation, countdown) and inside pauses are dropped, and so are duplicate or backward times; nanoseconds are rounded to the encoders' milliseconds once. `FramePacer` drops over-delivery from self-capturing backends and counts late frames and stalls; it never adds frames, since the encoders are variable-frame-rate. The window timeline and the shown duration use the same epoch and pause semantics; audio keeps its sample timeline in `TimestampedPcmMixer`. `CapturedFrame::nativeBuffer` holds a platform surface alive (RAII).

#### Native frames (macOS)

`SCKCaptureEngine::captureNativeFrame()` returns the latest frame with its ScreenCaptureKit `CVPixelBuffer`, and `EncodingWorker` offers that surface to `IVideoEncoder::writeNativeFrame()` before writing the image. `AVFoundationEncoder` appends a BGRA surface of its frame size to the writer as is (no QImage, no new buffer, no copy); anything else is declined and the frame takes the image path, whose copy now goes into the writer's IOSurface buffer pool instead of a new buffer per frame. The image path is also taken when a watermark is drawn (it is composited on the CPU image) and when `RecordingSettingsManager::nativeFrameEncoding()` is off (`recording/nativeFrameEncoding`, on by default; for A/B comparison). `RecordingHealth` counts which path each MP4 frame took and why (`video input:` in the diagnostics). Output is SDR, tagged BT.709; both paths encode the captured pixel values unchanged (the display color tag ScreenCaptureKit attaches is dropped, so the encoder does not convert); HDR is not captured. Writer backpressure drops frames, it never waits.

#### Windows backends and GPU frames

Windows Graphics Capture (`WGCCaptureEngine`, `deliversFrames()`) is preferred by default through `RecordingSettingsManager::windowsGraphicsCapture()` and falls back to Desktop Duplication when it is unsupported or cannot start, with the reason logged. WGC probes `IsCursorCaptureEnabled`, `IsBorderRequired` and `MinUpdateInterval` per property, emits a settling sample after activity and sparse two-second keep-alives while the screen is still, with the encoder extending the previous sample, rebuilds its frame pool when the monitor resizes and reports a closed capture item or lost device through `error()` (the recording stops and keeps what it has). Both engines share a multithread-protected `D3D11FrameDevice` with the MP4 encoder (`ICaptureEngine::nativeFrameDevice()` → `IVideoEncoder::setNativeFrameDevice()`). `MediaFoundationEncoder` uses it only after a probe encode on that adapter decodes back and the selected H.264 MFT is D3D11 aware; frames then stay textures (`D3D11Frame`, pooled, returned when the last reference drops) and `D3D11Nv12Converter` turns them into NV12 surfaces (BT.709 limited range, tagged in the stream) without a CPU copy. `RecordingManager` turns native frame output on only for MP4 without a watermark. Within a stream the encoder configuration never changes: CPU frames (watermark, BitBlt fallback) are uploaded and frames from another device are read back, so a failure on the input side keeps the same stream; a lost encoder device attempts to replace the D3D11 device, reset the device manager and rebuild the NV12 converter. It drops any pending surface on the removed device while the preceding sample remains displayed; failure is reported to stop the recording. `RecordingSettingsManager::nativeFrameEncoding()` off turns the GPU path off as on macOS; image-less GPU frames that the encoder does not take are counted as rejected, never encoded without their watermark.

#### Pointer sidecar

No default capture backend draws the pointer into frames (`ICaptureEngine::capturesCursor()` is true only for Windows Graphics Capture on systems without `IsCursorCaptureEnabled`, and the sidecar header then records that the pointer is in the video). For a previewed recording, `CursorTimelineRecorder` writes `<video>.cursor.jsonl` instead: one JSON object per line (header, shapes as PNG with hotspot, moves, button presses), in video pixels and media time, appended while recording and flushed every second, so a crash costs at most the torn last line. Positions are polled at 60 Hz and written only on change; shapes are stored once per distinct image and hotspot; button presses arrive as events. Pause and stop release held buttons (marked synthetic) and resume rewrites the current state. The file is capped (64 MiB, about 4.5 hours of constant motion) and lives and dies with the temporary recording like the window timeline. `CursorProbe` reads the pointer passively: on X11 through XFixes (shape) and XInput 2.1+ raw events (clicks, mapped through the user's button order; 2.1 keeps them coming while another application grabs the pointer, so without it clicks are not recorded); on macOS through `NSCursor.currentSystemCursor` (shape, in the pixels of the screen under the pointer), `CGCursorIsVisible`, and a listen-only event tap when Input Monitoring is already granted or an `NSEvent` global monitor otherwise (clicks; neither asks for a permission; a tap the system disables is re-enabled, or replaced by the monitor when it will not come back); on Windows through `GetCursorInfo` (position in physical pixels, visibility), the cursor's own bitmaps (`GetIconInfo`; colour with alpha, colour with a mask, monochrome, and screen-inverting pixels drawn dark with a light outline) and a listen-only `WH_MOUSE_LL` hook (clicks; injected events are skipped). The hook runs on a thread of its own, because a low-level hook is serviced by the installing thread's message loop and a stalled GUI thread would delay the desktop's mouse; its callback only pushes into a fixed lock-free queue that `poll()` drains. Elsewhere it falls back to positions from `QCursor::pos()`, and the header says which parts are missing. A probe that loses button events (a full queue, a disabled tap) says so with `buttonEventsLost()`: the recorder releases what looks held, so a lost release cannot turn two clicks into one drag, and the count appears in the recording diagnostics. The parts of the Windows probe that need no Windows API (`WindowsCursorSupport`) are built and tested on every platform. `SnapTrayCursorInspector` (built with tests) prints a sidecar or replays its events.

#### Pointer effects

`CursorEffectSettings` (show, size, smoothing, click ripple; serialisable, part of `PreviewEditState` so undo covers it) and `CursorEffectRenderer` draw onto a frame for a source time through a `CursorFrameMapping` (crop, then scale). Rendering is a pure function of the timeline, settings and time: smoothing follows a spring path precomputed per timeline part on a fixed time grid (`SpringPath`), with stiffer springs within `kClickLookaheadMs` of an upcoming press and while a button is held so clicks and drags stay close to the recorded pointer, and ripples are anchored to the recorded press. #186 adds idle hiding (opacity from the time since the last movement or button event and until the next, both found by bounded searches), motion blur (ghost copies at fixed time offsets before the frame), "still end" (positions frozen `stillEndMs` before the clip end the renderer is given, the trim end) and `hiddenRanges` (source-time spans without pointer or ripples; kept out of the remembered preferences by `preferences()`). The same renderer draws the preview (`RecordingCursorOverlay`, over the full frame via `contentRect`) and every export: GIF/WebP in the shared frame loop, MP4 through `VideoTranscodeRequest::frameFilter` on transcoders whose `supportsFrameFilter()` is true (FFmpeg and the native edited-export loop; both render effects across source gaps). Exports take a snapshot of the settings when they start. With no effect drawn the existing move/smart-save fast paths are unchanged.

#### Separate audio tracks (#189)

With both sources and a preview, `TimestampedPcmMixer` (`Config::splitSources`) also hands out each source alone on the mixed chunk's frames; the PulseAudio, CoreAudio and WASAPI engines emit `IAudioCaptureEngine::sourceAudioReady`, and `RecordingManager::startAudioTracks` writes them with `AudioTrackWriter` to `<video>.mic.pcm` / `.system.pcm` (16-byte header, PCM16 at frame offsets, explicit zero fill, flushed about every second), removed wherever the other sidecars are. The MP4 keeps the mixed track, so old recordings and the unedited move are unchanged. `AudioMixSettings` (gains, mutes, microphone noise reduction: 80 Hz high-pass plus a soft gate) lives in `PreviewEditState`; `AudioTrackMixer` mixes the tracks for the preview (`IVideoPlayer::setAudioSource`: FFmpeg, or `RemixedAudioPreview` with AudioQueue/waveOut on macOS/Windows) and for exports (`VideoTranscodeRequest::audioTracksVideoPath`, the FFmpeg or native edited-export path shared with #185 segments).

#### Editable projects (#191)

`RecordingProject.h` holds `RecordingRecipe` (the `PreviewEditState` plus export choices, versioned, `migrate()` for older versions, unknown keys ignored) and `RecordingProjects` (a folder per project under AppLocalData/RecordingProjects: `recording.<ext>`, its sidecars, `project.json`, versioned `thumbnail-v1-<revision>.png`; `create/load/update/list/remove/removeOlderThan/contains`). Off by default (`RecordingSettingsManager::keepProjects`). With it on, `RecordingPreviewBackend::completeSave` moves the source and sidecars into a new project instead of deleting them; an unedited save is handed a copy, because the save dialog moves what it gets and drops its sidecars. `setProject()` restores the recipe and starts undo from it; in project mode saving updates the recipe and never deletes the source, and `MainApplication::onPreviewDiscardRequested` skips anything `RecordingProjects::contains`. `RecordingManager::openProjectRecording` puts the manager into Previewing without a session, so crash recovery (temp folder, session manifests) and projects never touch each other's files. `RecordingLibraryViewModel` opens, deletes and reveals projects for the Library window (#226: `QmlHistoryWindow` + `HistoryWindow.qml`, with `LibraryModel` mapping screenshots and projects into one list, with a Recordings section for projects); old projects are pruned at startup and after each save. Project posters are rendered from the committed recipe using the export compositor (crop, masks, zoom, pointer, key hints, overlays, appearance, then thumbnail scaling). Visual recipe changes rotate a manifest generation; unchanged or export-only saves reuse the poster. Old or deleted generations cannot publish. Manifest/revision reads happen at refresh and publication boundaries; completion updates only the affected Library row. Legacy `thumbnail.png` is never displayed and is rebuilt when listed. A dedicated single-worker queue coalesces revisions, cancels superseded work and drops pending work at shutdown; native decoding checks cancellation between one-second timestamp steps (individual native reads remain non-interruptible). Pending or failed previews stay blank. Transient failures are logged and retried up to three times per revision per process; unsupported recipe versions are not queued.

#### Quick and edit mode (#193)

The mode is `RecordingSettingsManager::showPreview` (edit = on), switched in Settings > Recording and in the recording setup (`ScreenPickerViewModel::editMode`, `SettingsBackend::refreshRecordingMode` re-reads it when the kept settings window is shown again). Quick mode is the unchanged preview-off path: the output format directly, no sidecars, the save dialog right after stopping; it then emits `RecordingManager::quickRecordingSaved`, and `QuickSaveAction` runs `RecordingSettingsManager::quickSaveAction` (copy the file to the clipboard, or show its folder). `RecordingManager::recordingOpensPreview()` is the mode the current recording started with, shown in the tray status.

#### Area before recording (#194)

Opt-in via `RecordingSettingsManager::preselectArea`. `MainApplication::startRecordingOn` shows `QmlRecordingAreaSelector` (`RecordingAreaSelector.qml`, recording-only; Region Selector is untouched) on the chosen screen and passes the area to `RecordingManager::startScreenRecording(screen, area)`. `RecordingArea::clampToScreen` keeps it on that screen and at least 64 video pixels. In edit mode the region stays the full screen and `RecordingArea::videoCrop` turns the area into the preview's initial crop, stored as `RecordingSessionInfo::initialCrop` (manifest `initialCrop`) and applied by `RecordingPreviewBackend::setInitialCrop` for fresh and recovered recordings alike. In quick mode the area is the recorded region. A `QmlRecordingBoundary` frames the recorded region (quick mode, the area grown to even pixels) or the area (edit mode) outside its edge while recording, excluded from capture where supported (its id joins `excludedCaptureWindowIds`); where the capture cannot exclude overlays (`recordingControlsInTray`, X11) edit mode shows no frame. `MainApplication::recordingSetupActive()` (screen picker or area selector) holds the other capture flows.

#### Overlays (#188)

`OverlayTrack` (in `PreviewEditState`) holds text and image `OverlaySegment`s with a source-time range, a fade, and geometry relative to the exported picture (top-left as fractions, text height of the shorter side or image width). Images are decoded once on add (`loadImage`, bounded to 2048 px) and kept in memory (PNG in JSON), so the source file may go away. The same `paint()` draws `RecordingOverlayItem` in the preview and the export filter, after masks, zoom, pointer and key hints and before the #184 frame. The capture-time recording watermark (`RecordingManager::applyToRecording`) is unchanged: moving it to an overlay would drop it from direct (no-preview) recordings.

Text overlays also persist an optional `fontFamily`; missing/empty selects the system default. The shared renderer uses it for bounds and painting, and edit equality includes it for undo/redo.

#### Key hints (#187)

Off unless `RecordingSettingsManager::keyRecordingMode` (Off / Shortcuts / AllKeys) is switched on in the setup dialog or Settings. `KeyProbe` reports presses passively (X11: XInput2 raw key events on a private connection, `X11KeyProbe_linux.cpp`; macOS: listen-only CGEventTap with Input Monitoring and `IsSecureEventInputEnabled`; Windows: WH_KEYBOARD_LL with UI Automation password checks off the hook/GUI thread, focus-epoch checks and bounded transient input queues); `KeyTimelineRecorder` keeps only what `KeyCapturePolicy::shouldRecord` allows (mode, never during secure input, never a modifier alone) into `<video>.keys.jsonl` (`KeyTimeline`: media time, Qt key, modifiers, text only in AllKeys; no window titles), started and stopped with the pointer sidecar and removed everywhere it is. The preview reads it; `KeyOverlaySettings` (in `PreviewEditState`, remembered) and `KeyOverlayRenderer` (groups keys closer than 800 ms, counts repeats, fades, bounded to the shown part like the pointer) draw the same hint in `RecordingKeyOverlay` and in the export filter, on the picture after zoom and pointer, before the #184 frame.

#### Native edited export (`NativeEditExport`)

MacOS/Windows keep the existing trim/crop + AAC passthrough path for requests without advanced edits. Advanced requests use microsecond `TimelineMap` mappings on an output clock, retaining native frame transitions at cuts and VFR gaps, with source-time filters followed by downscaling. `NativeEditMedia` writes video and AAC using AVAssetWriter or the MF Sink Writer; source PCM decoding is AVAssetReaderAudioMixOutput or the MF Source Reader. Windows exports H.264 only, regardless of installed HEVC extensions or GPU encoders; macOS also offers HEVC when VideoToolbox supports it. Audio uses the same map, with silence in non-unit-speed parts. Output is staged, probed for codec/size/duration/audio coverage, then atomically published. `RemixedAudioPreview` reads sidecars on a worker, clears native output buffers on pause/seek/source changes, discards obsolete in-flight reads, and stays silent at non-unit speed. Windows preview uses `FramePresentationClock` to schedule decoded PTS against a monotonic clock, including VFR gaps and decode time; its PCM preview follows that clock. The Windows mixed-only audio backend remains outside this change (#192).

#### Timeline edits (#185)

`TimelineEdit` (split points in source time and, per part, deleted/speed; part of `PreviewEditState`, a footage edit that "Reset Crop and Trim" clears) yields a `TimelineMap` for the trim: the kept parts with their speeds, and the only source↔output time mapping (`sourceToOutput`, `outputToSource`, `nextShownSourceMs`). The preview player skips cut parts and multiplies its rate by the part's speed; `trimmedDuration()` is the mapped output length (#190's estimate follows). Effects stay functions of source time; `CursorEffectRenderer::setTimeline` bounds smoothing, idle detection, ripples and motion blur to the part being shown. Exports: a map that is one part at 1× is sent as a plain trim (`startMs`/`endMs`), anything else as `VideoTranscodeRequest::segments` to transcoders whose `supportsSegments()` is true (FFmpeg: frames placed at output times with the same frame-drop/gap-fill rules, and audio decoded with `AudioReader` and re-encoded, the source's for 1× parts and silence for others, written as the video advances), and GIF/WebP sample frames at output times through `outputToSource`.

#### Recording appearance (#184)

`RecordingAppearance` (background preset/solid/blurred video/image, padding and corner presets as fractions of the picture's shorter side, shadow, border, aspect ratio; part of `PreviewEditState`; JSON in `RecordingSettingsManager::appearance`, first seeded from `BeautifySettingsManager`) maps onto `BeautifySettings` and reuses `BeautifyRenderer::drawBackground/drawShadow/calculateOutputSize/calculateInsetRect`. `RecordingAppearanceRenderer` caches the static background, shadow and corner mask, so a frame is one copy and one masked draw (`compose`, QImage only, worker-thread safe); `paintAround` draws the same geometry for the preview (`RecordingAppearanceOverlay`) with the picture's rounded shape left clear. In the effects frame filter it runs last (masks → zoom → pointer → frame); the blurred background is taken right after the masks. The filter then returns `outputSize(content)` frames: `VideoTranscodeRequest::filterOutputSize` tells the transcoder, the GIF/WebP encoders start at that size, and #190 options scale the framed size. The preview fits the framed canvas by transforming the whole stage, so overlays and pointer mappings are unchanged.

#### MP4 export options (#190)

`Mp4ExportOptions` (size preset or custom width, frame rate, quality, codec; JSON in `RecordingSettingsManager::mp4ExportOptions`) turns a cropped source size and rate into the output size (aspect kept, even, never upscaled), rate (never above the source) and bitrate (`VideoBitrate::forQuality`, ×0.6 for HEVC); `Mp4SizeEstimate` is that bitrate (plus 192 kbit/s AAC) over the exported length. `VideoTranscodeRequest` carries `outputSize`, `frameRate` and `videoCodec` for transcoders whose `supportsOutputOptions()` / `supportsVideoCodec()` say so (FFmpeg: scale after the frame filter, so masks, zoom and pointer are drawn at full size first; frames closer than one output interval are dropped, the last one before a source pause is kept; HEVC through hevc_vaapi/hevc_nvenc/libx265 with an `hvc1` tag). `RecordingPreviewBackend::effectiveMp4Options()` drops what the platform cannot do; `changesStream()` decides whether the options alone turn an unedited save into an export, so options that change nothing keep the move/smart-save fast path.

#### Zoom

`ZoomTrack` holds sorted, non-overlapping `ZoomSegment`s (time range, scale, focus in source pixels, manual flag) and is part of `PreviewEditState`. `viewportAt(t, bounds)` is the camera: holds during segments, a smootherstep pan between segments closer than two transitions, otherwise an ease out to the whole picture and back; always inside the crop, with its aspect ratio, and never overshooting. `generateAutoZoom()` groups non-synthetic presses and drag paths on visible, on-frame positions by time and distance, frames each group with a margin (capped scale, skipped below a useful zoom), merges groups that would pump, and splits close-in-time groups so each keeps its own clicks zoomed. Exports apply the viewport in the same frame filter before the pointer effects; the preview applies it as a transform on the video and pointer layer (`zoomViewportInView`).

#### Masks

`RedactionTrack` (source-pixel rects with a time range and Solid/Pixelate/Blur) is part of `PreviewEditState` and is applied first in the frame filter, on the cropped source content, so zoom resampling can never bring masked pixels back. Rects round outward, and a mask covers any frame whose time on screen (up to `kFrameHoldMs`, above the longest export frame interval) overlaps it. The preview burns the same masks into the decoded frame through `VideoPlaybackItem::setFrameProcessor` (ending them a hold later there, since the player position can lead the frame). Masks never fail open: `save()` refuses an export whose format cannot draw them, and the MP4 job refuses any frame filter its transcoder would ignore.

### Device sync subsystem

Device Sync (`include/sync/`, `src/sync/`) sends pictures over the local network, to the user's own paired devices ("My Devices") or to someone nearby who turned on receive mode. It is off by default (`DeviceSyncSettingsManager`), and no socket is opened while it is off.

- `SyncService`: the UI-free engine. It owns the TCP listener, `SyncDiscovery`, the sessions, pairing, the roster and transfers, and reports through signals.
- `DeviceSyncController`: connects the service to the rest of the app: the settings page (`SettingsBackend::deviceSync`), send menus, hotkeys, the tray menu, clipboard, history, pins, saved files and the accept card (`DeviceSyncCard.qml`).
- `SyncSession`: one TCP connection: a mode preamble, then Noise_KK (own devices), Noise_XX (nearby sending) or CPace (pairing with the six-digit code), then encrypted frames.
- `SyncDiscovery`: UDP multicast announcements, plus unicast probes for networks that drop multicast (a capped subnet scan, replies to probes, and a manually entered address). Dialing a device's last-known address is `SyncService`'s job, over TCP.
- `DeviceGroup`: the roster and its shared discovery key. Merging is per device: a removal always wins and is final, a key never moves to another device id, and removing a device rotates the discovery key. The removed device gets a removal notice that still carries the old key.
- Pairing commits in two steps: the adder offers the group (`PairGroup`), the joiner saves it and answers `PairDone`, and only then does the adder save the joiner. Once the group is offered, Cancel is refused so both sides finish. If the adder stops in between, the joiner keeps a group the adder never saved and sees it offline until it removes itself.
- `SyncStore` keeps the device identity, group and last-known addresses in one directory. On macOS the directory is restricted to mode `0700` and files to `0600`. Files are not encrypted at rest by SnapTray. Device Sync does not use the macOS Keychain. Older encrypted files follow the normal unreadable-format recovery path and require pairing again.
- Windows protects identity and group files with DPAPI. On Linux, `SecretCodec::vaulted` uses the Secret Service (libsecret, `SNAPTRAY_USE_LIBSECRET`) and stores encrypted files with an `STV1` header. When no key is available on first save, owner-only files are upgraded when the keyring becomes available. A locked vault pauses startup for encrypted files. A damaged key stops the service. Unreadable files are preserved. Corrupt files and groups that do not include the current identity are set aside as `*.unreadable` before starting over.
- Crypto: `SyncCrypto`, `NoiseHandshake` and `CPacePairing`, built on Monocypher (FetchContent; X25519, ChaCha20-Poly1305, BLAKE2b, Elligator 2).

Anything a stranger on the LAN can trigger is bounded:
- Probe replies, inbound connections and send requests each have their own per-host rate limiter.
- Sessions still in their handshake are capped.
- Established nearby-sender sessions are capped. They are closed when they make no progress, and when receive mode ends.
- The nearby receiver list is capped overall and per host, and its change signal is coalesced.
- Pairing candidates are limited to one per host.

Pairing responders are closed whenever the code window ends.

### CLI subsystem

Commands under `include/cli/commands/` include:

- `FullCommand`
- `ScreenCommand`
- `RegionCommand`
- `GuiCommand`
- `CanvasCommand`
- `PinCommand`
- `ConfigCommand`

## Development guidelines

### Logging

| Function | Purpose | Release behavior |
|---|---|---|
| `qDebug()` | Development diagnostics | Suppressed |
| `qWarning()` | Hardware or API failures | Emitted |
| `qCritical()` | Critical failures | Emitted |

### Code style

- Use C++17 features where they clarify the code
- Prefer `auto` for complex types and explicit types for simple primitives
- Use `nullptr` instead of `NULL`
- Prefer `QPoint` / `QRect` over loose coordinate tuples

### Testing

- Test files use `tests/<Component>/tst_<Name>.cpp`
- The suite uses Qt Test primitives such as `QCOMPARE` and `QVERIFY`
- Tests are organized in one folder per subsystem under `tests/` (for example `Annotations`, `RegionSelector`, `RecordingManager` and `Qml`); `tests/CMakeLists.txt` holds the CTest registrations

### Common patterns to avoid

- Direct `QSettings` access where a settings manager already exists
- Large repetitive `switch` statements where a lookup table is clearer
- Inline magic numbers without named constants

## Related docs

- [Build from Source](build-from-source.md)
- [Release & Packaging](release-packaging.md)
- [CLI](../docs/cli.md)
