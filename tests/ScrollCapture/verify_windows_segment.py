"""Verify a downward segment against full-window desktop screenshots.

Use the Windows live harness geometry from the acceptance record. Capture
end.png after delivery, then ref0.png, ref1.png, ... by independently wheeling
up inside the same pane. Include start.png from before selection. Requires Pillow.
"""
import argparse
import re
import statistics
from pathlib import Path

from verify_windows_inner import p95, read, require


def verify(folder, maximized=False, sticky=False, long_fixture=False):
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "live test failed")
    start = read(folder / "start.png")
    if maximized:
        require(start.size in ((1920, 1152), (1920, 1128)), "unexpected desktop")
        scale = 1 if start.height == 1152 else 1.5
    else:
        scale = start.width / 1120
        require(scale in (1, 1.5) and start.height == 700 * scale, "unexpected window")
    match = re.search(r"SCROLL_TEST_NATIVE QRect\((\d+),(\d+) (\d+)x(\d+)\)", log)
    require(match, "missing physical bounds")
    x, y, width, height = map(int, match.groups())
    require(width > 0 and height > 0, "empty physical crop")
    if not maximized:
        x -= round(40 * scale)
        y -= round(24 * scale)
    bounds = x, y, x + width, y + height
    require(0 <= x and 0 <= y and bounds[2] <= start.width and bounds[3] <= start.height,
            "off-window crop")
    output = read(folder / "segment.png")
    require(output.width == width, "width mismatch")
    stride = width * 3
    # Only the controlled sticky fixture has a known 48 CSS px header.
    header = round(48 * scale) if sticky else 0
    fixed = output.crop((0, 0, width, header)).tobytes()
    data = output.crop((0, header, width, output.height)).tobytes()
    body_height = height - header

    def position(frame):
        # A reference must have exactly one full-frame, row-aligned match.
        require(frame.size == (width, height), "frame size")
        require(frame.crop((0, 0, width, header)).tobytes() == fixed, "changed header")
        block = frame.crop((0, header, width, height)).tobytes()
        index = data.find(block)
        require(index >= 0 and index % stride == 0 and data.find(block, index + 1) < 0,
                "missing or ambiguous reference")
        return index // stride

    def number(path):
        return int(re.search(r"(\d+)$", path.stem).group(1))

    frames = sorted(folder.glob("accepted-*.png"), key=number)
    positions = [position(read(path)) for path in frames]
    require(positions[0] == 0 and positions[-1] + height == output.height, "app endpoint")
    steps = [b - a for a, b in zip(positions, positions[1:])]
    require(steps and all(0 < step < body_height / 2 for step in steps), "invalid displacement")
    times = [tuple(map(int, pair)) for pair in re.findall(r"SCROLL_TEST_SETTLE (\d+) (\d+)", log)]
    require(len(times) == len(steps), "unmeasured step")
    strict, confirmed = zip(*times)
    # The first step is shorter. Fixed bars are unknown until it is joined.
    sd = statistics.stdev(steps[1:11]) if len(steps) > 11 else None
    print(folder.name, bounds, output.size, steps, sd, p95(strict), p95(confirmed), flush=True)
    require(position(start.crop(bounds)) == 0, "desktop start")
    last = position(read(folder / "end.png").crop(bounds))
    require(last + height == output.height, "desktop end")
    refs = sorted(folder.glob("ref*.png"), key=number)
    offsets = [last]
    for path in refs:
        current = position(read(path).crop(bounds))
        require(0 <= last - current < body_height, "gap or reversal in wheel reference")
        offsets.append(current)
        last = current
        if last == 0:
            break
    require(last < body_height, "gap before desktop start")
    print("Desktop coverage", offsets, "to 0")
    if sticky:
        expected_rows = 300 if long_fixture else 60
        require(output.height == (48 + 32 * expected_rows) * scale, "incomplete sticky article")
    require(sd is not None, "fewer than ten equal nonterminal steps")
    require(sd <= 1 and p95(strict) <= 500, "motion or settle gate")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--maximized", action="store_true")
    parser.add_argument("--sticky", action="store_true", help="48 CSS px header fixture only")
    parser.add_argument("--long", action="store_true", help="300-row fixture (?mode=sticky&long)")
    parser.add_argument("folders", type=Path, nargs="+")
    args = parser.parse_args()
    for folder in args.folders:
        verify(folder, args.maximized, args.sticky, args.long)
