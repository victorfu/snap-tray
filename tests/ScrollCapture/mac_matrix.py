"""Run and summarize the macOS scrollCaptureLive public-page matrix.

    mac_matrix.py run OUT [--browser chrome safari] [--trials 3] [--site 00 ...]
    mac_matrix.py check RUN [--up]
    mac_matrix.py summarize OUT [--csv FILE] [--frames]

"run" needs an unlocked desktop, Screen Recording and Accessibility
permission and a Debug build. Every trial starts a new browser session:
Chrome gets a fresh profile, Safari is quit and reopened, so pass
--quit-safari to accept that. A trial never overwrites an earlier one.
A trial whose harness ran always counts, even if reading the page
position or closing the browser fails afterwards. One that failed before
the harness started is set aside and runs again on the next "run".
Repeat a trial with --retry; retries are reported apart from first
attempts and never replace them.

"check" compares each accepted frame with the saved segment and looks
for content that repeats at the step distance. It reads only the app's
own evidence, so a clean result does not prove the page was captured
correctly. Record that separately in RUN/verdict.txt after comparing
with an independent reference: one of complete, article, partial,
wrong-image, wrong-target or wrong-endpoint. Only complete and article
count as usable, and a run without a verdict stays in the denominator.
"""
import argparse
import base64
import csv
import json
import os
import plistlib
import re
import shutil
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

from scroll_evidence import intersection, motion

ROOT = Path(__file__).resolve().parents[2]
SITES = Path(__file__).with_name("fixtures") / "public-sites.csv"
HARNESS = ROOT / "build/bin/App_MainApplicationTrayMenu"
CHROME = "/Applications/Google Chrome.app"
SAFARI = "/Applications/Safari.app"
WINDOW = (100, 80, 960, 720)  # points, as in the recorded December runs
DEBUG_PORT = 9334
HARNESS_TIMEOUT_S = 300
PAGE_TIMEOUT_S = 30
SAFARI_PAINT_S = 3
SETTLE_S = 1.5
USABLE = ("complete", "article")
VERDICTS = USABLE + ("partial", "wrong-image", "wrong-target", "wrong-endpoint")
WRONG = ("wrong-image", "wrong-target", "wrong-endpoint")
REPEAT_BANDS = 16
REPEAT_ROWS = 24


def require(condition, message):
    if not condition:
        raise ValueError(message)


def p95(values):
    ordered = sorted(values)
    return ordered[max(0, -(-95 * len(ordered) // 100) - 1)] if ordered else None


def parse_log(text):
    """Describe one harness log without judging whether the image is right."""
    rows = [int(v) for v in re.findall(r"SCROLL_TEST_ROWS (\d+)", text)]
    evidence = motion(text, rows)
    timings = evidence["timings"]
    steps = evidence["steps"]
    result = re.search(r"SCROLL_TEST_RESULT QSize\((\d+), (\d+)\) ([\d.]+)", text)
    target = re.search(r"SCROLL_TEST_TARGET QRect\((-?\d+),(-?\d+) (\d+)x(\d+)\)", text)
    columns = re.search(r"SCROLL_TEST_COLUMNS (\d+) (\d+)", text)
    spots = re.search(r"SCROLL_TEST_SPOTS (\d+)", text)
    quoted = lambda key: (re.search(key + r' "(.*)"', text) or [None, ""])[1]
    failure = re.search(r"FAIL!.*scrollCaptureLive\(\) (.*)", text)
    reason = ""
    if failure:
        message = re.search(r"returned FALSE\. \((.*)\)\s*$", failure[1])
        reason = message[1] if message and message[1] else failure[1]
    return {
        "harness": "pass" if re.search(r"^PASS\s*: .*scrollCaptureLive\(\)", text, re.M) else "fail",
        "outcome": "image" if result else "no image",
        "width": int(result[1]) if result else None,
        "height": int(result[2]) if result else None,
        "target": tuple(map(int, target.groups())) if target else None,
        "columns": tuple(map(int, columns.groups())) if columns else None,
        **evidence,
        "rows": rows,
        "joins": max(0, len(rows) - 1),
        # Animated areas the capture tracked and did not verify.
        "spots": int(spots[1]) if spots else None,
        "coverage": quoted("SCROLL_TEST_COVERAGE"),
        "notice": quoted("SCROLL_TEST_NOTICE") or quoted("SCROLL_TEST_REJECTED") or reason,
        # The first step is shortened and the last one ends at the page edge.
        "step_sd": statistics.stdev(steps[1:11]) if len(steps) >= 12 else None,
        "stable_p95": p95([a for a, _ in timings]),
        "confirmed_p95": p95([b for _, b in timings]),
    }


def changed_rows(frame, expected):
    """Rows of frame that differ from expected, ignoring masked corners."""
    from PIL import ImageChops

    require(frame.size == expected.size, "frame and segment sizes differ")
    delta = ImageChops.difference(frame.convert("RGB"), expected.convert("RGB"))
    changed = delta.getchannel(0)
    for channel in (1, 2):
        changed = ImageChops.lighter(changed, delta.getchannel(channel))
    visible = frame.getchannel("A").point(lambda alpha: 255 if alpha else 0)
    changed = ImageChops.multiply(changed.point(lambda value: 255 if value else 0), visible)
    data, width = changed.tobytes(), frame.width
    blank = bytes(width)
    return [y for y in range(frame.height) if data[y * width:(y + 1) * width] != blank]


def repeated_runs(segment, rows, steps):
    """Find new rows that repeat the rows one step above them.

    A fixed footer, button or side panel that was joined as content shows
    up as the same varied picture at each step distance. Blank areas,
    rules and slivers of evenly spaced text change on too few rows to count.
    """
    width = segment.width
    data = segment.convert("RGB").tobytes()
    stride = width * 3
    edges = [width * band // REPEAT_BANDS for band in range(REPEAT_BANDS + 1)]
    found = []
    for previous, current, step in zip(rows, rows[1:], steps):
        for band in range(REPEAT_BANDS):
            left, right = edges[band] * 3, edges[band + 1] * 3
            start, seen = None, set()
            for y in range(previous, current + 1):
                piece = data[y * stride + left:y * stride + right] if y < current else None
                same = piece is not None and piece == data[(y - step) * stride + left:(y - step) * stride + right]
                if same:
                    start = y if start is None else start
                    seen.add(piece)
                    continue
                if start is not None and y - start >= REPEAT_ROWS and len(seen) * 2 >= y - start:
                    found.append({"band": band, "top": start, "rows": y - start, "step": step})
                start, seen = None, set()
    return found


def check(folder, up=False):
    """Compare the accepted frames of one run with its saved segment."""
    from PIL import Image

    log = parse_log((folder / "log").read_text(errors="replace"))
    rows = log["rows"]
    require(log["outcome"] == "image" and len(rows) > 1, "the run produced no image")
    with Image.open(folder / "segment.png") as image:
        segment = image.convert("RGBA")
    require(segment.height == rows[-1], "segment height differs from the last accepted row")
    height = rows[0]
    head = foot = 0
    lead, tail = log["trims"][-1]
    for row, offset in zip(rows, log["offsets"]):
        with Image.open(folder / f"accepted-{row}.png") as image:
            frame = image.convert("RGBA")
        require(frame.height == height, f"accepted-{row}: frame height changed")
        if log["columns"] and frame.width > segment.width:
            # The first frame is saved before the moving columns are known.
            start, count = log["columns"]
            frame = frame.crop((start, 0, start + count, height))
        require(frame.width == segment.width, f"accepted-{row}: width differs from the segment")
        top = log["offsets"][-1] - offset - tail if up else offset - lead
        start, stop = intersection(top, height, segment.height,
                                   tail if up else lead, lead if up else tail)
        expected = segment.crop((0, top + start, segment.width, top + stop))
        if up:
            expected = expected.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
            start, stop = height - stop, height - start
        visible = frame.crop((0, start, frame.width, stop))
        changed = [y + start for y in changed_rows(visible, expected)]
        upper = [y for y in changed if y < height // 2]
        lower = [y for y in changed if y >= height // 2]
        head = max(head, upper[-1] + 1 if upper else 0)
        foot = max(foot, height - lower[0] if lower else 0)
    repeats = repeated_runs(segment, rows, log["join_steps"])
    return {"frames": len(rows), "head": head, "foot": foot, "repeats": repeats,
            "state": "exact" if not head and not foot else "bands"}


def recorded_state(folder):
    """A damaged log does not turn a recorded attempt into a setup failure."""
    try:
        return parse_log((folder / "log").read_text(errors="replace"))
    except (OSError, ValueError) as error:
        message = f"incomplete evidence: {error}"
        state = parse_log("")
        if (folder / "segment.png").is_file():
            state["outcome"] = "image"
        return {**state, "notice": message, "check": message}


def read_run(folder, frames=False):
    meta = json.loads((folder / "run.json").read_text())
    row = {**meta, "check": "", **recorded_state(folder)}
    verdict = folder / "verdict.txt"
    row["verdict"] = verdict.read_text().split()[0] if verdict.exists() else ""
    require(row["verdict"] in VERDICTS + ("",), f"{folder}: unknown verdict {row['verdict']}")
    if row["check"]:
        row["verdict"] = ""
        return row
    if frames and row["outcome"] == "image":
        try:
            result = check(folder)
            row["check"] = result["state"] + (f" {result['head']}/{result['foot']}" if result["state"] == "bands" else "")
            if result["repeats"]:
                row["check"] += f", {len(result['repeats'])} repeats"
        except (OSError, ValueError) as error:
            row["check"] = f"unchecked: {error}"
    return row


def totals(runs):
    """Count first attempts per browser with every site weighted equally."""
    table = {}
    for browser in sorted({run["browser"] for run in runs}):
        first = [run for run in runs if run["browser"] == browser and run["attempt"] == "first"]
        sites = sorted({run["site"] for run in first})
        rates = [sum(run["verdict"] in USABLE for run in first if run["site"] == site)
                 / sum(run["site"] == site for run in first) for site in sites]
        table[browser] = {
            "first attempts": len(first),
            "sites": len(sites),
            "usable": sum(run["verdict"] in USABLE for run in first),
            "weighted usable rate": statistics.fmean(rates) if rates else None,
            "partial": sum(run["verdict"] == "partial" for run in first),
            "wrong": sum(run["verdict"] in WRONG for run in first),
            "unreviewed images": sum(not run["verdict"] and run["outcome"] == "image" for run in first),
            "no image": sum(run["outcome"] == "no image" for run in first),
            "retries": sum(run["browser"] == browser and run["attempt"] != "first" for run in runs),
        }
    return table


COLUMNS = ("browser", "browser_version", "revision", "scale", "id", "site", "scope", "trial", "attempt",
           "harness", "outcome", "verdict", "coverage", "notice", "inputs", "joins", "spots", "width", "height",
           "offsets", "trims", "steps", "step_sd",
           "stable_p95", "confirmed_p95", "seconds", "page_y", "page_max", "check")


def summarize(out, path=None, frames=False):
    runs = [read_run(meta.parent, frames) for meta in sorted(out.glob("*/*/*/run.json"))]
    require(runs, "no runs found")
    if path:
        with open(path, "w", newline="") as handle:
            writer = csv.DictWriter(handle, COLUMNS, extrasaction="ignore")
            writer.writeheader()
            writer.writerows(runs)
    return totals(runs)


def screen_locked():
    listing = subprocess.run(["ioreg", "-n", "Root", "-d1", "-a"], capture_output=True, check=True).stdout
    users = plistlib.loads(listing).get("IOConsoleUsers", [])
    return any(user.get("CGSSessionScreenIsLocked") for user in users)


def evaluate(port, expression):
    """Evaluate JavaScript in the first page of a Chrome started with a debugging port."""
    with urllib.request.urlopen(f"http://127.0.0.1:{port}/json", timeout=5) as response:
        tabs = json.load(response)
    address = next(tab["webSocketDebuggerUrl"] for tab in tabs if tab["type"] == "page")
    path = "/" + address.split("/", 3)[3]
    with socket.create_connection(("127.0.0.1", port), timeout=10) as sock:
        key = base64.b64encode(os.urandom(16)).decode()
        sock.sendall((f"GET {path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\n"
                      f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        reader = sock.makefile("rb")
        require(b" 101 " in reader.readline(), "Chrome refused the debugging connection")
        while reader.readline().strip():
            pass
        body = json.dumps({"id": 1, "method": "Runtime.evaluate",
                           "params": {"expression": expression, "returnByValue": True}}).encode()
        mask = os.urandom(4)
        length = bytes([0x80 | len(body)]) if len(body) < 126 else b"\xfe" + struct.pack(">H", len(body))
        require(len(body) < 65536, "expression too long")
        sock.sendall(b"\x81" + length + mask + bytes(byte ^ mask[i % 4] for i, byte in enumerate(body)))
        message = b""
        while True:
            first, second = reader.read(2)
            size = second & 0x7F
            if size == 126:
                size = struct.unpack(">H", reader.read(2))[0]
            elif size == 127:
                size = struct.unpack(">Q", reader.read(8))[0]
            payload = reader.read(size)
            if first & 0x0F in (0, 1):
                message += payload
                if first & 0x80:
                    reply = json.loads(message)
                    message = b""
                    if reply.get("id") == 1:
                        return reply["result"]["result"].get("value")


def version(app):
    with open(Path(app) / "Contents/Info.plist", "rb") as handle:
        return plistlib.load(handle)["CFBundleShortVersionString"]


def revision():
    git = lambda *args: subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True, check=True).stdout
    return git("rev-parse", "--short=8", "HEAD").strip() + ("+dirty" if git("status", "--porcelain").strip() else "")


def safari_pid():
    found = subprocess.run(["pgrep", "-x", "Safari"], capture_output=True, text=True).stdout.split()
    return int(found[0]) if found else None


def quit_safari():
    subprocess.run(["osascript", "-e", 'tell application "Safari" to quit'], capture_output=True)
    deadline = time.monotonic() + 10
    while safari_pid() and time.monotonic() < deadline:
        time.sleep(0.2)
    require(not safari_pid(), "Safari did not quit")


def run_trial(browser, site, folder, tool, meta):
    """Capture one page in a new browser session and save its evidence."""
    folder.mkdir(parents=True)  # An existing trial is evidence. Never replace it.
    x, y, width, height = WINDOW
    profile = chrome = record = None

    def save():
        (folder / "run.json").write_text(json.dumps(record, indent=1))

    try:
        if browser == "chrome":
            profile = tempfile.mkdtemp(prefix="snaptray-matrix-")
            chrome = subprocess.Popen(
                [CHROME + "/Contents/MacOS/Google Chrome", f"--user-data-dir={profile}",
                 f"--remote-debugging-port={DEBUG_PORT}", "--no-first-run", "--no-default-browser-check",
                 f"--window-position={x},{y}", f"--window-size={width},{height}", site["url"]],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            pid = chrome.pid
            deadline = time.monotonic() + PAGE_TIMEOUT_S
            while True:
                try:
                    if evaluate(DEBUG_PORT, "document.readyState") == "complete":
                        break
                except (OSError, StopIteration, ValueError):
                    pass
                require(time.monotonic() < deadline, "page did not finish loading")
                time.sleep(0.5)
        else:
            quit_safari()
            subprocess.run(["open", "-a", "Safari", site["url"]], check=True)
            # A fixed wait captured a blank window when a site did not answer.
            # Safari reports no URL for the document until the site responds,
            # and the empty page it shows meanwhile already counts as loaded.
            deadline = time.monotonic() + PAGE_TIMEOUT_S
            while True:
                pid = safari_pid()
                address = subprocess.run(["osascript", "-e", 'tell application "Safari" to get URL of document 1'],
                                         capture_output=True, text=True).stdout.strip() if pid else ""
                if address.startswith("http") and subprocess.run([tool, "loaded", str(pid)],
                                                                 capture_output=True).returncode == 0:
                    break
                require(time.monotonic() < deadline, "page did not finish loading")
                time.sleep(0.5)
            time.sleep(SAFARI_PAINT_S)
        time.sleep(SETTLE_S)
        subprocess.run([tool, "place", str(pid), *map(str, WINDOW)], check=True)
        time.sleep(SETTLE_S)
        subprocess.run([tool, "front", str(pid)], check=True)
        if browser == "safari":
            # Safari draws a strip along the left edge while the pointer rests there.
            subprocess.run([tool, "warp", str(x + width + 240), str(y + height - 100)], check=True)
        time.sleep(0.5)
        environment = {**os.environ, "SNAPTRAY_SCROLL_TEST_PID": str(pid),
                       "SNAPTRAY_SCROLL_TEST_EVIDENCE": str(folder), "SNAPTRAY_SCROLL_TEST_STOP": "stationary"}
        started = time.monotonic()
        with open(folder / "log", "wb") as log:
            try:
                code = subprocess.run([str(HARNESS), "scrollCaptureLive"], cwd=ROOT, env=environment,
                                      stdout=log, stderr=subprocess.STDOUT, timeout=HARNESS_TIMEOUT_S).returncode
            except subprocess.TimeoutExpired:
                code = "timeout"
        # From here the trial is a product result. Nothing below may drop it.
        record = {**meta, "browser": browser, "id": site["id"], "site": site["site"], "scope": site["scope"],
                  "url": site["url"], "exit": code, "seconds": round(time.monotonic() - started, 1)}
        save()
        if chrome:
            try:
                # An independent reading of where the page stopped.
                record.update(json.loads(evaluate(
                    DEBUG_PORT, "JSON.stringify({page_y:Math.round(scrollY),page_max:"
                                "Math.round(document.documentElement.scrollHeight-innerHeight)})")))
            except (OSError, StopIteration, ValueError, KeyError, TypeError, struct.error) as error:
                record["page_error"] = str(error) or type(error).__name__
    finally:
        try:
            if chrome:
                chrome.terminate()
                chrome.wait(timeout=10)
                shutil.rmtree(profile, ignore_errors=True)
            elif browser == "safari":
                quit_safari()
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            if record is None:
                raise
            record["cleanup_error"] = str(error) or type(error).__name__
        if record is not None:
            save()
    return record


def set_aside(folder, label):
    """Keep a folder that holds no result under another name, so the trial can run."""
    number = 1
    while folder.with_name(f"{folder.name}.{label}{number}").exists():
        number += 1
    folder.rename(folder.with_name(f"{folder.name}.{label}{number}"))


def plan(sites, browsers, trials, out, retry=False):
    """List the trial folders in run order. Browsers alternate within a site."""
    jobs = []
    for trial in range(1, trials + 1):
        for site in sites:
            for browser in browsers:
                base = out / browser / f"{site['id']}-{site['site'].replace(' ', '-')}"
                name, attempt = str(trial), "first"
                if retry:
                    number = 1
                    while (base / f"{trial}.retry{number}").exists():
                        number += 1
                    name, attempt = f"{trial}.retry{number}", f"retry {number}"
                    require((base / str(trial)).exists(), f"{base / str(trial)}: no first attempt to retry")
                jobs.append((browser, site, base / name, trial, attempt))
    return jobs


def run(arguments):
    with open(SITES, newline="") as handle:
        sites = [site for site in csv.DictReader(handle) if not arguments.site or site["id"] in arguments.site]
    require(sites, "no matching site")
    jobs = plan(sites, arguments.browser, arguments.trials, arguments.out, arguments.retry)
    if not arguments.retry:
        jobs = [job for job in jobs if not (job[2] / "run.json").exists()]  # Resume an interrupted matrix.
    if arguments.dry_run:
        for browser, site, folder, _, attempt in jobs:
            print(attempt, browser, site["site"], folder)
        return
    require(sys.platform == "darwin", "this matrix runs on macOS only")
    require(not screen_locked(), "the screen is locked: unlock it and run again")
    require(HARNESS.exists(), f"{HARNESS} is missing: run ./scripts/build.sh")
    require("safari" not in arguments.browser or arguments.quit_safari,
            "Safari is quit before and after every trial: pass --quit-safari to accept")
    arguments.out.mkdir(parents=True, exist_ok=True)
    tool = arguments.out / "mac_window"
    subprocess.run(["swiftc", "-O", str(Path(__file__).with_name("mac_window.swift")), "-o", str(tool)], check=True)
    scale = int(subprocess.run([str(tool), "scale"], capture_output=True, text=True, check=True).stdout)
    versions = {browser: version({"chrome": CHROME, "safari": SAFARI}[browser]) for browser in arguments.browser}
    base = {"revision": revision(), "scale": scale,
            "macos": subprocess.run(["sw_vers", "-productVersion"], capture_output=True, text=True).stdout.strip()}
    for browser, site, folder, trial, attempt in jobs:
        meta = {**base, "browser_version": versions[browser], "trial": trial, "attempt": attempt,
                "date": time.strftime("%Y-%m-%d %H:%M:%S")}
        if folder.exists():
            set_aside(folder, "interrupted")  # A run that was killed before it recorded a result.
        try:
            record = run_trial(browser, site, folder, str(tool), meta)
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            # The harness never ran, so this is not a product result. Keep the
            # note out of the totals and leave the trial free to run again.
            (folder / "setup-error.txt").write_text(str(error))
            set_aside(folder, "setup")
            print(attempt, browser, site["site"], trial, "setup error:", error, flush=True)
            continue
        state = recorded_state(folder)
        print(attempt, browser, site["site"], trial, state["outcome"], state["height"] or "",
              state["notice"][:80], f"{record['seconds']}s", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    runner = commands.add_parser("run")
    runner.add_argument("out", type=Path)
    runner.add_argument("--browser", nargs="+", choices=("chrome", "safari"), default=["chrome", "safari"])
    runner.add_argument("--trials", type=int, default=3)
    runner.add_argument("--site", nargs="+", metavar="ID")
    runner.add_argument("--retry", action="store_true")
    runner.add_argument("--quit-safari", action="store_true")
    runner.add_argument("--dry-run", action="store_true")
    checker = commands.add_parser("check")
    checker.add_argument("folder", type=Path)
    checker.add_argument("--up", action="store_true")
    summary = commands.add_parser("summarize")
    summary.add_argument("out", type=Path)
    summary.add_argument("--csv", type=Path)
    summary.add_argument("--frames", action="store_true")
    arguments = parser.parse_args()
    try:
        if arguments.command == "run":
            run(arguments)
        elif arguments.command == "check":
            print(json.dumps(check(arguments.folder, arguments.up), indent=1))
        else:
            print(json.dumps(summarize(arguments.out, arguments.csv, arguments.frames), indent=1))
    except ValueError as error:
        sys.exit(f"error: {error}")


if __name__ == "__main__":
    main()
