---
last_modified_at: 2026-12-26
layout: docs
title: Developer Docs
seo_title: "SnapTray Developer Docs: Build, Package and Contribute"
description: Canonical technical documentation for building, packaging, and extending SnapTray without overloading the GitHub README.
permalink: /developer/
lang: en
route_key: developer_home
nav_data: developer_nav
docs_copy_key: developer
---

This section is the canonical home for SnapTray's technical documentation. The root README is intentionally product-oriented; the material that used to live there now belongs here.

## Reference

These pages describe how the project works today. Update them in the same change as the code they describe.

- [Build from Source](build-from-source.md): prerequisites, scripts, manual CMake flows, Linux recording dependencies, cache setup, and local verification
- [Release & Packaging](release-packaging.md): DMG / NSIS / MSIX / AppImage packaging, signing, notarization, Store submission, and icon asset workflow
- [Architecture Overview](architecture.md): repository structure, library boundaries, architecture patterns, platform-specific code, subsystem internals, and development conventions
- [UI Design Guidelines](ui-design-guidelines.md) covers [desktop UI checks](ui-design-guidelines.md#desktop-ui-checks), shared controls, interaction rules and evidence for each surface.
- [Recording Sync Matrix](recording-sync-matrix.md): end-to-end recording verification with fault injection, reports and A/B comparison, and the real-device procedure
- [Selection Boundary Snap](boundary-snap.md): pixel scoring, crop geometry, interaction limits and performance verification, with its [acceptance matrix](boundary-snap-acceptance.md)
- [Website Analytics](site-analytics.md): opt-in GA4 on snaptray.cc, event contract, campaign attribution and read-only reporting

## Feature notes

Design and verification notes for a single feature. They are plain Markdown and open on GitHub.

- [Annotation alignment assistance](https://github.com/victorfu/snap-tray/blob/main/docs/developer/annotation-alignment.md): snap geometry, coordinate rules and verification
- [Incremental Mosaic preview](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/mosaic-stroke.md): tile cache, compatibility limits and the benchmark
- [Pin image history](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/pin-image-history.md) covers Undo and Redo memory accounting and benchmark results.
- [Region capture performance checks](https://github.com/victorfu/snap-tray/blob/main/docs/developer/performance/region-capture.md): capture, toolbar, magnifier and OCR timing procedures with their recorded results
- [LongShot in Debug](https://github.com/victorfu/snap-tray/blob/main/docs/developer/longshot-debug.md) explains how to capture and check a result on macOS and Windows.
- [Scrolling Capture Handoff](https://github.com/victorfu/snap-tray/blob/main/docs/developer/scrolling-capture-handoff.md) covers platform ownership and the next Windows milestone for [#265](https://github.com/victorfu/snap-tray/issues/265). The [animated spots design](https://github.com/victorfu/snap-tray/blob/main/docs/superpowers/specs/2026-12-29-scroll-capture-animated-spots-design.md) describes the original macOS approach to small looping animations, now shared with confirmed Windows browser documents.

## Validation records

Dated acceptance evidence. Each record names its issue and environment, gives its revision where known, and says what remains untested.

- [Scrolling capture acceptance](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/scroll-capture.md) tracks measured results and outstanding tests for #265.
- [Design System 2.0 acceptance](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/design-system-2.md) holds the visual checks and Windows timing for [#516](https://github.com/victorfu/snap-tray/issues/516).
- [Windows recording acceptance, 2026-11-28](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/recording-windows-2026-11-28/README.md) is the hardware report cited by the Recording Sync Matrix.
- [Windows UI acceptance for #238](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/windows-ui-acceptance-238.md) is the Windows 11 session cited by the UI Design Guidelines.
- [Screenshot clipboard compatibility](https://github.com/victorfu/snap-tray/blob/main/docs/developer/validation/clipboard-image-file.md) lists the receivers tested for the image-and-file clipboard format.

## Documents outside this section

- The local Soft Studio v1.6 package in `docs/superpowers/plans/2027-01-02-soft-studio-v1.6/` includes `Plan.md`, 314 paired states (628 PNGs), `Index.csv`, `Trace.csv` for 25 design findings, `Measurements.csv` for contrast checks and `Acceptance.csv` for 90 scenarios. Open `Soft-Studio-Atlas.html` to compare themes. Separate repair proposals cover saved file cleanup in `WP-005.md` and draft recovery in `WP-006.md`.
- [Design specs](https://github.com/victorfu/snap-tray/tree/main/docs/superpowers/specs): dated design documents written before a feature was built. They record decisions at that date and are not updated afterward.
- `AGENTS.md` in the repository root, `src/recording/` and `tests/`: rules for coding agents. `CLAUDE.md` is a symbolic link to the root file.
- [`tools/scroll-probe/README.md`](https://github.com/victorfu/snap-tray/blob/main/tools/scroll-probe/README.md), [`tests/Video/fixtures/README.md`](https://github.com/victorfu/snap-tray/blob/main/tests/Video/fixtures/README.md), [`packaging/windows/assets/README.md`](https://github.com/victorfu/snap-tray/blob/main/packaging/windows/assets/README.md) and [`resources/recording-cursors/README.md`](https://github.com/victorfu/snap-tray/blob/main/resources/recording-cursors/README.md) document the files next to them.
- [`CHANGELOG.md`](https://github.com/victorfu/snap-tray/blob/main/CHANGELOG.md): user-facing release notes, the source for GitHub Releases and the website release pages.

## Where new documents go

| Document | Location | Lifetime |
| --- | --- | --- |
| Reference page | `docs/developer/<name>.md` with front matter and a route in `docs/_data/routes.yml`. Add it to `docs/_data/developer_nav.yml` to show it in the sidebar. | Kept current with the code |
| Feature note | `docs/developer/<name>.md` without front matter | Kept while the feature exists |
| Measurement procedure and results | `docs/developer/performance/` | Kept while the procedure can still be run |
| Acceptance evidence | `docs/developer/validation/`, in a dated folder when it includes data files | Removed after its issue closes, unless a reference page cites it or its procedure is still in use |
| Design spec | `docs/superpowers/specs/` | Kept as a dated record |
| Implementation plan | `docs/superpowers/plans/` | Deleted when the work merges |

Review trackers, progress reports and PR feedback logs belong on the issue or pull request. Git history keeps every removed document. List each new document on this page.

## Audience split

- GitHub `README`: product landing page, install/download entry points, and high-level workflow overview
- `/docs/*`: end-user tutorials, feature references, troubleshooting, FAQ, and CLI usage
- `/developer/*`: contributor and agent-facing technical reference

## Source of truth policy

- Product marketing copy belongs on the README and website homepage.
- User workflow detail belongs in `/docs/*`.
- Build, packaging, architecture, and debug-only integration detail belongs in `/developer/*`.
- `AGENTS.md` stays concise and points back to these pages instead of duplicating long inventories that drift over time.

## Recommended reading order

1. [Build from Source](build-from-source.md)
2. [Architecture Overview](architecture.md)
3. [Release & Packaging](release-packaging.md)

## Related user docs

- [Getting Started](../docs/getting-started.md)
- [CLI](../docs/cli.md)
- [Troubleshooting](../docs/troubleshooting.md)
- [FAQ](../docs/faq.md)
