---
name: snaptray-ui-ux
description: Implement or refine SnapTray desktop UI and interactions in Qt Widgets, Qt Quick and QML. Use for requested changes to controls, layout, keyboard behavior, accessibility and visual feedback. For a review alone, use snaptray-audit-ui-ux.
---

# Develop SnapTray desktop UI

Work on the requested user journey. Follow the [project rules](../../../AGENTS.md) and the relevant [desktop UI checks](../../../docs/developer/ui-design-guidelines.md#desktop-ui-checks). Consult the matching surface contract in that guide and the [user documentation](../../../docs/docs/index.md). Keep the established capture, recording and platform boundaries.

## Before editing

- Trace one concrete interaction from the visible control through its host and view model to the resulting image, state or command. Identify who owns focus, who may close the window and what the user must be able to cancel or undo.
- Check existing [Qt test coverage](../../../tests/AGENTS.md) and the [CTest registrations](../../../tests/CMakeLists.txt). Use the failure path as a regression case when practical. Distinguish an intentional behavior change from a defect in the existing contract.

## Choose the appropriate path

- For shared styling, inspect `src/ui/DesignSystem.cpp`, `src/qml/tokens/` and shared QML controls. Check actual foreground and background pairs in both themes. Keep compact artwork inside the hit area.
- For annotation tools, follow `src/qml/ToolbarNavigation.cpp` and the owning widget. The nonactivating windows rely on host key routing. Check only affected hosts among Region Selector, Pin Window and Screen Canvas. Keep typing, popups and eyedropper input separate.
- For transient UI, check owner movement, exclusion from the captured frame, dismissal and late callbacks. For lists and asynchronous work, keep the selected key or operation identity through sorting, replacement and teardown.
- For a recording surface, apply the [recording rules](../../../src/recording/AGENTS.md) before editing. Keep presentation effects independent of media timing and output.

## Verify the result

Follow [targeted verification](../../../AGENTS.md#verification). The [guide](../../../docs/developer/ui-design-guidelines.md#where-to-verify-changes) maps interactions to individual tests and visual fixtures. Verify a visible result as well as the underlying state. For a layout change, exercise minimum width, a long translation and the relevant display scale. For keyboard work, verify activation exactly once and focus after dismissal.

Report the user-visible outcome, checks and unverified platforms. Keep generated captures out of product commits unless requested. When the workflow includes a review after each commit, inspect the committed diff and dependent paths, correct verified regressions and repeat relevant checks before the next item.
