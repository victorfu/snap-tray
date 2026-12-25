---
name: snaptray-audit-tests
description: Audit SnapTray test suites for redundant coverage, missed registrations, excessive mocking and opportunities for Qt data-driven tests. Use for test maintenance reviews or targeted consolidation.
---

# Audit SnapTray tests

Start read-only. Apply changes only when the request includes cleanup. Follow [test maintenance](../../../tests/AGENTS.md) and [project verification](../../../AGENTS.md#verification).

## Inventory

- From the repository root, list the requested scope with `git ls-files --cached --others --exclude-standard -- 'tests/**/tst_*'`. Separate Qt sources, headers and scripts. Count files, slots and data rows separately when reporting them.
- Compare [test registrations](../../../tests/CMakeLists.txt) with source paths and, when configured, `ctest --test-dir build -N`. Trace helpers, conditional targets and documented standalone checks before calling a file orphaned.
- For a broad review, start with the largest suites or those touched by a refactor. State which files were scanned mechanically and which received semantic review.

## Decide by failure mode

For each candidate, cite both file and case names. Compare setup, concrete implementation behind each fixture, `_data()` rows, stimulus, assertions and teardown. Check whether a mock hides a real interaction. Identify a fault that only one case would catch. If there is one, retain that coverage.

Recommend keep, parameterize, merge or remove, with evidence and the surviving case. For risky removals seek independent review when delegation is authorized. Leave uncertain cases in place.

For requested cleanup, run candidates before editing, check named consumers, and rerun the surviving cases and affected modules afterward. For nontrivial equivalence, reproduce the original regression or test an isolated fault against both versions. Report gaps and skipped platforms.
