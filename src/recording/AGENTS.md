# Recording

Apply these rules across capture, UI, preview and session recovery. See the [project rules](../../AGENTS.md) for entry points and verification.

- Capture the full screen by default. Users can crop afterward in Recording Preview.
- Keep preselection (#194) off by default. Use only `QmlRecordingAreaSelector` for recording area selection. Never reuse Region Selector.
- Gate Linux recording with `SNAPTRAY_ENABLE_LINUX_RECORDING`. Keep active X11 controls in the tray so the recording excludes floating controls.

When the user selects an area before recording, preserve the distinction between modes.

| Mode | Capture source | Selected area |
| --- | --- | --- |
| Edit (preview on) | Full screen | Set the initial preview crop and persist it in the session manifest for recovery. |
| Quick (preview off) | Selected area only | Record the area directly. There is no preview crop step. |
