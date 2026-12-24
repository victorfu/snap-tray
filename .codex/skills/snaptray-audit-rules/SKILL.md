---
name: snaptray-audit-rules
description: Review SnapTray AGENTS.md, CLAUDE.md and repository skills for stale, conflicting or redundant instructions, especially after model upgrades or workflow changes.
---

# Audit SnapTray instructions

Default to a read-only report. Edit only when asked to apply fixes.

1. From the repository root, run `git ls-files --cached --others --exclude-standard -- '*AGENTS.md' '*AGENTS.override.md' '*CLAUDE.md' '*CLAUDE.local.md' '*/SKILL.md'`. Inspect symlinks and note relevant local overrides without exposing private contents.
2. Measure lines and UTF-8 bytes. Trace each applicable root-to-directory chain separately, accounting for override precedence and aliases. Report skill bodies separately from startup instructions. Use 50 root lines, 30 module lines and 8 KiB per chain as review prompts, never automatic deletion thresholds.
3. Check relative links, anchors, command flags and platform assumptions against [developer docs](../../../docs/developer/index.md), build scripts and CI. Check that cross-directory work can discover scoped instructions from the root. Verify release guidance by inspection without creating tags.
4. For each rule, identify the mistake it prevents. Flag obsolete model workarounds, conflicting instructions, duplicated inventories and procedures better placed in an existing skill. Preserve project-specific constraints and their rationale.
5. Report locations, evidence and proposed edits by impact. If applying changes, recheck links, symlinks, affected chains and changed skills. Report before/after sizes and any runtime loading assumptions you could not verify.
