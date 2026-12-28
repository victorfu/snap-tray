"""Generate the #265 Windows schedule and audit independent first attempts."""
import argparse
from collections import Counter
from contextlib import redirect_stdout
import csv
from itertools import product
import json
from pathlib import Path
import re
import sys

from verify_windows_public import require, verify_automatic

BROWSERS = ("Chrome", "Edge")
SCALES = (125, 100, 150)
TRIALS = (1, 2, 3)
BETA_RATE = 0.90
CONTROLS = {"cancel", "interrupt", "core_pages", "displays", "delivery", "resources"}
ERRORS = {"wrong_image", "wrong_target", "wrong_endpoint", "false_complete", "crash"}
RESULTS = {"complete", "article", "partial", "refused", "failed", "timeout", "manual", "cancelled"}
TECHNICAL = {"bounds", "position", "displacement", "settle"}


def schedule(revision):
    with Path(__file__).with_name("windows_sites.csv").open(encoding="utf-8") as source:
        sites = list(csv.DictReader(source))
    for scale, browser, index, trial in product(SCALES, BROWSERS, range(len(sites)), TRIALS):
        site = sites[index]
        yield dict(attempt_id=f"{scale}-{browser}-{index:02}-{trial}", revision=revision,
                   scale_percent=str(scale), browser=browser, site_id=str(index),
                   site=site["site"], url=site["url"], scope=site["scope"],
                   site_weight=str(1 / len(sites)), trial=str(trial), status="not_run",
                   result="", first_frame="", reference="", log="", retry_id="")


def read_plan(path):
    with path.open(encoding="utf-8-sig", newline="") as source:
        rows = list(csv.DictReader(source))
    require(rows and rows[0].get("revision"), "missing candidate revision")
    expected = {r["attempt_id"]: r for r in schedule(rows[0]["revision"])}
    require(len(rows) == len(expected), "incomplete schedule")
    for row in rows:
        require(row == expected.pop(row["attempt_id"], None), "modified or duplicate first attempt")
    return rows


def review(folder, row, binaries):
    run = json.loads((folder / "run.json").read_text(encoding="utf-8-sig"))
    require(run["revision"] == row["revision"] and run["attempt_id"] == folder.name
            and run["url"] == row["url"] and run["scale"] == row["scale_percent"]
            and run["browser_name"] == row["browser"], "wrong run metadata")
    require(re.fullmatch(r"[0-9a-fA-F]{64}", run["sha256"]), "invalid test binary digest")
    binaries.add(run["sha256"].lower())
    data = json.loads((folder / "review.json").read_text(encoding="utf-8-sig"))
    require(data["revision"] == row["revision"] and data["attempt_id"] == folder.name
            and data["first_id"] == row["attempt_id"],
            "wrong revision or attempt")
    require((folder / "log").stat().st_size, "empty log")
    require(isinstance(data["errors"], list), "missing safety review")
    errors = set(data["errors"])
    require(errors <= ERRORS, "unknown safety error")
    result = data["result"]
    require(result in RESULTS, "unknown result")
    checks = data["technical"]
    require(checks.keys() == TECHNICAL and all(v is None or type(v) is bool for v in checks.values()),
            "invalid technical checks")
    coverage = "unknown" if None in checks.values() else "failed" if False in checks.values() else "passed"
    if result in {"complete", "article"}:
        if coverage == "unknown":
            return "unverified", coverage, errors
        if errors or coverage == "failed":
            return "failed", "failed", errors
        require(run["status"] == "needs_review" and run["exit_code"] == 0, "unsuccessful run")
        require(result == ("complete" if row["scope"] == "document" else "article"),
                "wrong planned scope")
        options = data["verification"].copy()
        bounds = options.pop("bounds")
        require(options.keys() <= {"header", "footer", "work_area", "wheel_shift", "body_bottom"},
                "unexpected verification options")
        require((options.get("body_bottom") is not None) == (result == "article"),
                "wrong endpoint type")
        require(data["independent_extent"] is True, "unconfirmed start, end or width")
        reference = folder / "reference"
        require(not (folder / "start.png").samefile(reference / "start.png"),
                "reused first frame as independent evidence")
        verify_automatic(folder, reference, bounds, scale=int(row["scale_percent"]),
                         full=result == "complete", exact_bottom=result == "article", **options)
    return result, coverage, errors


def report(root):
    rows = read_plan(root / "windows-matrix.csv")
    totals, coverage, errors, retries = Counter(), Counter(), Counter(), Counter()
    groups = {f"{browser}-{scale}": Counter(executed=0, usable=0)
              for browser, scale in product(BROWSERS, SCALES)}
    binaries = set()
    problems = {}
    for row in rows:
        first = root / row["attempt_id"]
        group = groups[f"{row['browser']}-{row['scale_percent']}"]
        if not first.exists():
            totals["not_run"] += 1
            coverage["unknown"] += 1
            continue
        for folder in [first, *sorted(first.glob("retry-*"))]:
            retry = folder != first
            try:
                result, state, faults = review(folder, row, binaries)
                errors.update(faults)
                if state == "unknown":
                    problems[str(folder.relative_to(root))] = "incomplete technical checks"
            except (ValueError, OSError, KeyError, IndexError, TypeError, AttributeError, OverflowError) as exc:
                problems[str(folder.relative_to(root))] = str(exc)
                result, state = "unverified", "unknown"
            if retry:
                retries[result] += 1
                continue
            totals[result] += 1
            coverage[state] += 1
            group["executed"] += 1
            group["usable"] += int(result in {"complete", "article"})
    controls = root / "controls.json"
    decisions = json.loads(controls.read_text(encoding="utf-8-sig")) if controls.exists() else {}
    if len(binaries) > 1:
        problems["candidate"] = "mixed test binaries"
    pending = sorted(key for key in CONTROLS if decisions.get(key) is not True
                     or decisions.get("revision") != rows[0]["revision"])
    executed = len(rows) - totals["not_run"]
    usable = totals["complete"] + totals["article"]
    rate = usable / executed if executed else None
    return dict(revision=rows[0]["revision"], binaries=sorted(binaries), planned=len(rows),
                executed=executed, usable=usable,
                first_rate=rate, groups=groups, first=totals, retries=retries,
                coverage=coverage["passed"] / len(rows), unknown=coverage["unknown"] / len(rows),
                errors=errors, unverified=problems, pending_controls=pending,
                beta_eligible=executed == len(rows) and rate >= BETA_RATE
                and not errors and not problems and not pending)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--init", metavar="REVISION", help="create a new immutable schedule")
    args = parser.parse_args()
    if args.init:
        args.root.mkdir(parents=True, exist_ok=True)
        rows = list(schedule(args.init))
        with (args.root / "windows-matrix.csv").open("x", newline="", encoding="utf-8") as output:
            writer = csv.DictWriter(output, fieldnames=rows[0])
            writer.writeheader()
            writer.writerows(rows)
    # Verifiers emit human-readable diagnostics. Keep stdout machine-readable.
    with redirect_stdout(sys.stderr):
        summary = report(args.root)
    print(json.dumps(summary, indent=2))
