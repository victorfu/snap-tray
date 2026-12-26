"""Check Windows inner-pane evidence against independent desktop wheel captures.

Run with Python 3 and Pillow. Each directory contains start.png, end.png,
ref*.png (wheel back to the top), log, accepted-*.png and segment.png.
The input is the whole guest window, never the app's crop as a reference.
"""
import argparse
import math
from pathlib import Path
import re
import statistics

from PIL import Image


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read(path):
    with Image.open(path) as image:
        return image.convert("RGB")


def p95(samples):
    return sorted(samples)[math.ceil(len(samples) * 0.95) - 1]


def verify(folder, row_count=60):
    start = read(folder / "start.png")
    scale = start.width / 1120
    require(scale in (1, 1.5) and start.height == 700 * scale, "unexpected window")
    colors = {(200 + n % 52, 250 - n % 45, 225 + n % 30): n for n in range(1, row_count + 1)}
    line = round(32 * scale)
    height = round(420 * scale)
    # The outer article repeats the labels below the pane. Identify the first
    # row above it independently of UIA and the delivered segment.
    y = next(i for i in range(start.height) if colors.get(start.getpixel((start.width // 2, i))) == 1)
    first = [i for i in range(start.width) if colors.get(start.getpixel((i, y))) == 1]
    x, right = min(first), max(first) + 1
    bounds = x, y, right, y + height
    require(colors.get(start.getpixel((x, y + height - 1))) == 14
            and colors.get(start.getpixel((x, y + height))) == 1, "pane bottom")
    width = right - x
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "live harness failed")
    native = re.search(r"SCROLL_TEST_NATIVE QRect\((\d+),(\d+) (\d+)x(\d+)\)", log)
    require(native and tuple(map(int, native.groups())) ==
            (x + round(40 * scale), y + round(24 * scale), width, height), "physical edges")
    reference = Image.new("RGB", (width, line * row_count))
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
    segment = read(folder / "segment.png")
    require(segment.size == reference.size and segment.tobytes() == reference.tobytes(), "full export")
    positions = []
    for path in sorted(folder.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1])):
        frame = read(path)
        origin = offset(frame)
        check(frame, origin)
        positions.append(origin)
    require(positions[0] == 0 and positions[-1] + height == reference.height, "missing endpoint")
    shifts = [b - a for a, b in zip(positions, positions[1:])]
    times = [tuple(map(int, pair)) for pair in re.findall(r"SCROLL_TEST_SETTLE (\d+) (\d+)", log)]
    require(len(times) == len(shifts) > 11 and min(shifts) > 0, "missing steps")
    strict, confirmed = zip(*times)
    # The first step is shorter. Fixed bars are unknown until it is joined.
    sd = statistics.stdev(shifts[1:11])
    print(folder.name, bounds, segment.size, shifts, f"SD={sd:.3f}", p95(strict), p95(confirmed))
    require(sd <= 1 and p95(strict) <= 500, "motion or settle gate")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--long", action="store_true", help="300-row fixture (?mode=inner&long)")
    parser.add_argument("folders", nargs="+", type=Path)
    args = parser.parse_args()
    for folder in args.folders:
        verify(folder, 300 if args.long else 60)
