#!/usr/bin/env python3
"""Compare two recording sync-matrix report directories (A/B across commits).

Usage: scripts/sync-matrix-compare.py BASELINE_DIR CANDIDATE_DIR

Each directory holds one JSON report per scenario, written by
Encoding_SyncMatrix with SNAPTRAY_SYNC_REPORT_DIR set. Exit status 1 when a
correctness result got worse (a passing row fails, or the A/V offset grows by
more than OFFSET_REGRESSION_MS); cost changes are reported, not judged.
"""
import json
import sys
from pathlib import Path

OFFSET_REGRESSION_MS = 10
COST_KEYS = ("wallMs", "cpuMs", "rssKiB", "fileBytes")
QUALITY_KEYS = ("worstAvOffsetMs", "uniqueFps", "missing", "unexpected", "misplaced", "outOfOrder")


def load(directory):
    path = Path(directory)
    if not path.is_dir():
        raise SystemExit(f"error: {directory} is not a directory")
    reports = {}
    for path in sorted(path.glob("*.json")):
        with open(path, encoding="utf-8") as handle:
            report = json.load(handle)
        reports[report["scenario"]["name"]] = report
    return reports


# Expectations from the matrix that wrote reports before mustPass was recorded.
LEGACY_MUST_PASS = {
    "clean-360p30-mic", "clean-360p60-none", "clean-360p30-system",
    "clean-1080p30-mixed", "clean-1080p60-mixed", "jitter-and-bursts",
    "drops-duplicates-backward", "early-and-repeated-pauses", "static-screen",
    "audio-gap-one-source", "audio-clock-offset-and-drift", "slow-encoder",
    "full-2160p30-mixed", "full-2160p60-mic", "full-long-1080p30-mixed",
}
LEGACY_MUST_DETECT = {
    "detect-ignored-pause", "detect-shifted-audio", "detect-truncated-tail",
    "detect-reordered-timestamps", "detect-late-audio-engine",
}


def succeeded(report):
    """Whether the row's test passed: detect-* rows pass when the analysis fails."""
    if "testSucceeded" in report:
        return report["testSucceeded"]
    name = report["scenario"]["name"]
    if name in LEGACY_MUST_PASS:
        return report["passed"]
    if name in LEGACY_MUST_DETECT:
        return not report["passed"]
    raise SystemExit(f"error: unknown legacy test expectation for {name}")


def delta(before, after):
    if before is None or after is None:
        return "n/a"
    if isinstance(before, (int, float)) and before:
        return f"{after - before:+.4g} ({(after - before) / before * 100:+.1f}%)"
    return f"{before} -> {after}"


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    baseline, candidate = load(sys.argv[1]), load(sys.argv[2])
    if not baseline:
        raise SystemExit(f"error: no reports in {sys.argv[1]}")
    regressions = []
    for name in sorted(set(baseline) | set(candidate)):
        a, b = baseline.get(name), candidate.get(name)
        if b is None:
            # An incomplete or misplaced run must not look regression-free.
            print(f"{name}: MISSING from the candidate")
            regressions.append(f"{name}: no candidate report")
            continue
        if a is None:
            print(f"{name}: new in the candidate")
            continue
        status = f"{'pass' if succeeded(a) else 'FAIL'} -> {'pass' if succeeded(b) else 'FAIL'}"
        print(f"{name}: {status}")
        if succeeded(a) and not succeeded(b):
            why = "; ".join(b["failures"]) if b.get("mustPass", name not in LEGACY_MUST_DETECT) else "the injected error is no longer detected"
            regressions.append(f"{name}: now fails: {why}")
        for key in QUALITY_KEYS:
            va, vb = a["measured"].get(key), b["measured"].get(key)
            if va != vb:
                print(f"  {key}: {delta(va, vb)}")
        offset_a = a["measured"].get("worstAvOffsetMs")
        offset_b = b["measured"].get("worstAvOffsetMs")
        if offset_a is not None and offset_b is not None and offset_b - offset_a > OFFSET_REGRESSION_MS:
            regressions.append(f"{name}: A/V offset {offset_a} -> {offset_b} ms")
        for key in COST_KEYS:
            print(f"  cost {key}: {delta(a['cost'].get(key), b['cost'].get(key))}")
        for skipped in b.get("skipped", []):
            print(f"  skipped: {skipped}")
    if regressions:
        print("\nRegressions:")
        for line in regressions:
            print(f"  {line}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
