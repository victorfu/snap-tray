"""Check Windows inner-pane evidence against independent desktop wheel captures.

Run with Python 3 and Pillow. Each directory contains start.png, end.png,
ref*.png (wheel back to the top), log, accepted-*.png and segment.png.
The input is the whole guest window, never the app's crop as a reference.
For --pixels maximize on a 1920 x 1140 work area at 125%, use the pixels
stop mode and take 51 upward 720-unit wheel samples after the export.
"""
import argparse
import json
import math
from pathlib import Path
import re
import statistics

from PIL import Image

MAX_PIXELS = 64 * 1024 * 1024
MAX_INPUTS = 128
GRID_125 = 5


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read(path):
    with Image.open(path) as image:
        return image.convert("RGB")


def p95(samples):
    return sorted(samples)[math.ceil(len(samples) * 0.95) - 1]


def verify(folder, row_count=60, upward=None, limit=False, pixels=False):
    start = read(folder / "start.png")
    if pixels:
        require(start.size == (1920, 1140), "unexpected maximized work area")
        scale = 1.25
        left, top = 0, 0
    else:
        scale = start.width / 1120
        require(scale in (1, 1.25, 1.5) and start.height == 700 * scale, "unexpected window")
        left, top = round(40 * scale), round(24 * scale)
    colors = {(200 + n % 52, 250 - n % 45, 225 + n % 30): n for n in range(1, row_count + 1)}
    line = round(32 * scale)
    height = round((740 if pixels else 420) * scale)
    # The outer article repeats the labels below the pane. Identify the first
    # row above it independently of UIA and the delivered segment.
    y = next(i for i in range(start.height) if colors.get(start.getpixel((start.width // 2, i))) == 1)
    first = [i for i in range(start.width) if colors.get(start.getpixel((i, y))) == 1]
    x, right = min(first), max(first) + 1
    bounds = x, y, right, y + height
    require(colors.get(start.getpixel((x, y + height - 1))) == math.ceil(height / line)
            and colors.get(start.getpixel((x, y + height))) == 1, "pane bottom")
    width = right - x
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "live harness failed")
    native = re.search(r"SCROLL_TEST_NATIVE QRect\((\d+),(\d+) (\d+)x(\d+)\)", log)
    require(native and tuple(map(int, native.groups())) == (x + left, y + top, width, height),
            "physical edges")
    extent = line * row_count
    short_pane = row_count == 60 and scale == 1.25
    if limit or pixels or short_pane:
        # At 125% a quarter step, then 37.5% steps, round down to whole
        # five-pixel increments. Derive the stopping point without the log.
        require(scale == 1.25, "unexpected limit fixture")
        first_step = height // (4 * GRID_125) * GRID_125
        step = 3 * height // (8 * GRID_125) * GRID_125
        if short_pane:
            count, tail = divmod(extent - height - first_step, step)
            expected_steps = [first_step] + [step] * count + ([tail] if tail else [])
            require('SCROLL_TEST_COVERAGE "Full scroll range verified"' in log,
                    "missing complete pane label")
        elif pixels:
            extent = MAX_PIXELS // width // GRID_125 * GRID_125
            unused = re.findall(r"SCROLL_TEST_UNUSED_PIXELS (\d+)", log)
            require(unused == [str(MAX_PIXELS - width * extent)], "incorrect unused pixel count")
            count, tail = divmod(extent - height - first_step, step)
            require(0 < tail < step and count + 2 < MAX_INPUTS, "expected a shortened final input")
            expected_steps = [first_step] + [step] * count + [tail]
        else:
            expected_steps = [first_step] + [step] * (MAX_INPUTS - 1)
            extent = height + sum(expected_steps)
            require(width * extent < MAX_PIXELS, "pixel limit reached before input limit")
        if not short_pane:
            require(extent < line * row_count, "fixture did not exceed the limit")
            require('SCROLL_TEST_COVERAGE "Stopped early"' in log and "Capture limit reached." in log,
                    "missing partial result or limit notice")
    reference = Image.new("RGB", (width, extent))
    covered = bytearray(reference.height)

    def offset(frame):
        require(frame.size == (width, height), "frame dimensions")
        row = next(i for i in range(1, height) if frame.getpixel((0, i)) != frame.getpixel((0, 0)))
        origin = (colors[frame.getpixel((0, row))] - 1) * line - row
        require(0 <= origin <= reference.height - height, "invalid row position")
        for i in range(height):
            expected = (i + origin) // line + 1
            for edge in (0, width - 1):
                require(colors.get(frame.getpixel((edge, i))) == expected, "line edge")
        return origin

    def check(frame, origin):
        require(reference.crop((0, origin, width, origin + height)).tobytes() == frame.tobytes(),
                f"pixel mismatch at offset {origin}")

    paths = [folder / "end.png", *sorted(folder.glob("ref*.png"), key=lambda p: int(p.stem[3:]))]
    for path in paths:
        frame = read(path).crop(bounds)
        origin = offset(frame)
        if path == paths[0]:
            require(origin + height == reference.height, "missing bottom")
        elif origin:
            require(origin < last < origin + height, "wheel reference gap or reversal")
        if path != paths[0]:
            require(origin + height > last, "disconnected references")
            require(reference.crop((0, last, width, origin + height)).tobytes()
                    == frame.crop((0, last - origin, width, height)).tobytes(), "wheel seam")
        reference.paste(frame, (0, origin))
        covered[origin:origin + height] = bytes([1]) * height
        last = origin
    require(all(covered), "incomplete reference")
    check(start.crop(bounds), 0)
    # Avoid allocating another pair of full-size byte strings for a 64 Mi-pixel export.
    with Image.open(folder / "segment.png") as segment:
        require(segment.size == reference.size, "export dimensions")
        for row in range(0, extent, height):
            stripe = (0, row, width, min(row + height, extent))
            require(segment.crop(stripe).convert("RGB").tobytes() == reference.crop(stripe).tobytes(),
                    f"export mismatch at stripe {row}")
    positions = []
    for path in sorted(folder.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1])):
        frame = read(path)
        origin = offset(frame)
        check(frame, origin)
        positions.append(origin)
    require(positions[0] == 0 and positions[-1] + height == reference.height, "missing endpoint")
    shifts = [b - a for a, b in zip(positions, positions[1:])]
    if limit or pixels or short_pane:
        require(shifts == expected_steps, "unexpected pane scrolls")
        rows = [int(s) for s in re.findall(r"SCROLL_TEST_ROWS (\d+)", log)]
        require(rows == [pos + height for pos in positions], "reported height differs from accepted frames")
        samples = [json.loads(value) for value in re.findall(r"SCROLL_TEST_POSITION QJsonObject\((.*)\)", log)]
        require(len(samples) == len(positions) == log.count("SCROLL_TEST_POSITION"), "missing position evidence")
        for pos, sample in zip(positions, samples):
            require(abs(sample["offset"] * scale - pos) <= 0.5
                    and abs(sample["fraction"] * (line * row_count - height) - pos) <= 0.5
                    and sample["atBottom"] is (pos + height == line * row_count)
                    and sample["atTop"] is (pos == 0), "inconsistent pane position")
    times = [tuple(map(int, pair)) for pair in re.findall(r"SCROLL_TEST_SETTLE (\d+) (\d+)", log)]
    require(len(times) == len(shifts) and (short_pane or len(shifts) > 11) and min(shifts) > 0, "missing steps")
    strict, confirmed = zip(*times)
    # The first step is shorter. Fixed bars are unknown until it is joined.
    # The 60-row pane has only eight regular inputs. Its exact sequence
    # is checked above. Never report it as a ten-step motion trial.
    sd = None if short_pane else statistics.stdev(shifts[1:11])
    print(folder.name, bounds, reference.size, shifts, "SD=n/a" if sd is None else f"SD={sd:.3f}",
          p95(strict), p95(confirmed))
    require((sd is None or sd <= 1) and p95(strict) <= 500, "motion or settle gate")
    if upward:
        # Start from the same last message in another run. The numbered
        # article outside the pane must stay put in both directions.
        for run, endpoints in ((folder, (0, positions[-1])), (upward, (positions[-1], 0))):
            for filename, pos in zip(("start.png", "end.png"), endpoints):
                desktop = read(run / filename)
                check(desktop.crop(bounds), pos)
                outside = (x, y + height, right, start.height)
                require(desktop.crop(outside).tobytes() == start.crop(outside).tobytes(),
                        "outer article moved")
        require("0 failed, 0 skipped" in (upward / "log").read_text(errors="replace"),
                "upward harness failed")
        result = read(upward / "segment.png")
        require(result.size == reference.size and result.tobytes() == reference.tobytes(), "upward export")
        previous = None
        for path in sorted(upward.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1])):
            frame = read(path).transpose(Image.Transpose.FLIP_TOP_BOTTOM)
            origin = offset(frame)
            check(frame, origin)
            require(origin == positions[-1] if previous is None else origin < previous < origin + height,
                    "disconnected upward frames")
            previous = origin
        require(previous == 0, "missing upward endpoint")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--long", action="store_true", help="300-row fixture (?mode=inner&long)")
    mode.add_argument("--limit", action="store_true", help="125%%, 128 inputs (?mode=inner&limit)")
    mode.add_argument("--pixels", action="store_true", help="125%%, 64 Mi-pixels (?mode=inner&pixels)")
    mode.add_argument("--conversation", type=Path, metavar="UPWARD",
                      help="80 messages, also compare an upward run against the same reference")
    parser.add_argument("folders", nargs="+", type=Path)
    args = parser.parse_args()
    if args.conversation and len(args.folders) != 1:
        parser.error("supply one downward run and one upward run")
    rows = 1000 if args.pixels else 650 if args.limit else 300 if args.long else 80 if args.conversation else 60
    for folder in args.folders:
        verify(folder, rows, args.conversation, args.limit, args.pixels)
