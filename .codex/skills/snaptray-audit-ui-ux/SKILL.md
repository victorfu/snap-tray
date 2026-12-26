---
name: snaptray-audit-ui-ux
description: Review SnapTray desktop UI and UX against the shared Qt/QML design contracts. Use for a read-only product audit, a targeted workflow assessment, or a requested post-commit UI review. Separate confirmed defects from design recommendations.
---

# Audit SnapTray desktop UI

Default to a read-only report. When implementation or remediation is explicitly in scope, keep it separate from diagnosis and respect the requested order. A review by itself authorizes no edits, commits or publication.

## Establish coverage

Record the checkout, revision, local changes and requested scope. For a commit review compare the specified commit with its parent and distinguish later worktree edits. For a broad review group related entry points by shared controls and owning windows. Use the [desktop UI checks](../../../docs/developer/ui-design-guidelines.md#desktop-ui-checks) and the relevant surface contracts. Compare with the [user guide](../../../docs/docs/index.md). Apply the [recording rules](../../../src/recording/AGENTS.md) to recording paths.

## Verify each finding

1. Establish the expected outcome, input method, platform, initial state and shortest trigger. Follow the real control, host event routing, view-model signal and resulting state. Check platform guards and disabled states before declaring a path reachable.
2. Seek independent evidence from a focused test, actual rendered frame, reproducible measurement or a second concrete call path. Inspect [existing checks](../../../docs/developer/ui-design-guidelines.md#where-to-verify-changes) and follow [project verification](../../../AGENTS.md#verification) when running tests. Separate fixture limitations from shipped behavior.
3. Check transitions likely to expose the failure. Examples include a display change during navigation, IME preedit, loss of activation, a replaced notification, failed output or a model reset during preview. Verify the state after cancel, close and reopen where relevant.

## Report

Group by root cause and prioritize by consequence, frequency and recoverability. Cite the file and symbol, relevant UX check, trigger, observed result, evidence, confidence and smallest useful fix or next validation. Use these distinctions.

- **Confirmed issue** — a reachable failure with corroborating evidence.
- **UX improvement** — an opportunity with a user benefit and measurable acceptance condition.
- **Potential issue** — evidence is missing. Identify the exact test or platform needed.
- **Design decision** — a trade-off requiring product judgment. State the options and consequences.

End with coverage, tests run, skipped checks and platform limits. If the review is clean, say what was checked and what remains uncertain. For an authorized fix, rerun the trigger and directly affected paths, then review the correction.
