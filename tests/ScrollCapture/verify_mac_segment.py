"""Check a macOS scrollCaptureLive export against independent desktop strips.

The reference directory contains <offset>.png in reading order, starting
at zero relative to the segment. Measure offsets independently in physical
pixels. Never infer them from the app, its export or its accepted frames.
All dimensions except --scale are physical pixels. A successful check
establishes segment equality only, never document endpoints.
"""
import argparse
import json
import re
import statistics
from pathlib import Path

from PIL import Image, ImageChops

from scroll_evidence import OverlayEvidence, intersection, motion
from verify_windows_inner import p95, require

POSITION_TOLERANCE_PX = 0.5


def rgba(path):
    with Image.open(path) as image:
        return image.convert("RGBA")


def compare(actual, expected, label):
    require(actual.size == expected.size, f"{label}: dimensions differ")
    require(actual.info.get("icc_profile") == expected.info.get("icc_profile"),
            f"{label}: different ICC profiles")
    delta = ImageChops.difference(actual, expected)
    if delta.getbbox(alpha_only=False):
        channels = delta.split()
        changed = channels[0]
        for channel in channels[1:]:
            changed = ImageChops.lighter(changed, channel)
        count = actual.width * actual.height - changed.histogram()[0]
        raise ValueError(f"{label}: {count} pixels differ, max channel delta "
                         f"{changed.getextrema()[1]}, bounds {changed.getbbox()}")


def verify(folder, reference, scale, up=False, header=0, footer=0, corners=(0, 0, 0)):
    require(folder.resolve() != reference.resolve(), "use a separate desktop run")
    log = (folder / "log").read_text()
    require("0 failed, 0 skipped" in log, "live harness failed")
    targets = re.findall(r"SCROLL_TEST_TARGET QRect\((-?\d+),(-?\d+) (\d+)x(\d+)\)", log)
    require(len(targets) == 1, "missing or ambiguous capture rectangle")
    x, y, w, h = map(int, targets[0])
    rows = list(map(int, re.findall(r"SCROLL_TEST_ROWS (\d+)", log)))
    positions = [json.loads(s) for s in re.findall(r"SCROLL_TEST_POSITION QJsonObject\((.*)\)", log)]
    require(len(rows) > 1 and len(rows) == len(positions)
            and len(rows) == log.count("SCROLL_TEST_POSITION"), "missing or malformed evidence")
    require(len(rows) == len(list(folder.glob("accepted-*.png"))), "frame count")
    segment = rgba(folder / "segment.png")
    width, height = segment.width, rows[0]
    require((width, height) == (w * scale, h * scale), "wrong display scale or target dimensions")
    radius, top, bottom = corners
    require(segment.height == rows[-1] and min(header, footer, *corners) >= 0
            and 2 * radius < width and max(top, bottom) < height / 4
            and bool(radius) == bool(top or bottom), "invalid segment or corner dimensions")
    body = height - header - footer
    evidence = motion(log, rows)
    timings = evidence["timings"]
    require(len(timings) == len(evidence["steps"]), "missing settle timings")
    overlays = OverlayEvidence(log, width, height, segment.height, up)
    steps = evidence["join_steps"]
    lead, tail = evidence["trims"][-1]
    require(not (lead or tail) or not (header or footer or radius), "incompatible regional masks")
    require(all(0 < step < (body - top - bottom) / 2 for step in steps), "invalid travel")
    require(all(b >= a + 150 for a, b in timings), "unconfirmed frame")
    masks = [(x, y, x + radius, y + h) for x in (0, width - radius)
             for y, h in ((0, top), (height - bottom, bottom)) if h]

    def viewport(offset):
        result = segment.crop((0, offset, width, offset + height))
        if header:
            result.paste(segment.crop((0, 0, width, header)))
        if footer:
            result.paste(segment.crop((0, segment.height - footer, width, segment.height)),
                         (0, height - footer))
        return result

    travel = evidence["offsets"][-1]
    origin, trailing = (tail, lead) if up else (lead, tail)

    def compare_visible(actual, expected, offset, name, captured=False):
        start, stop = intersection(offset, height, segment.height, origin, trailing)
        if not captured:
            overlays.observe(offset, start, stop)
        overlays.exclude(actual, captured)
        overlays.exclude(expected, captured)
        if captured and up:
            start, stop = height - stop, height - start
        require(actual.size == expected.size, f"{name}: dimensions differ")
        box = (0, start, width, stop)
        compare(actual.crop(box), expected.crop(box), name)

    refs = sorted((int(p.stem), p) for p in reference.glob("*.png"))
    require(refs and refs[0][0] == 0 and refs[-1][0] == travel, "missing reference edges")
    for (a, _), (b, _) in zip(refs, refs[1:]):
        # The independent, unobstructed strips must cover every output row.
        require(0 < b - a < body - top - bottom - lead - tail, "gap in desktop series")
    for offset, path in refs:
        geometry = json.loads(path.with_suffix(".png.json").read_text())
        require(geometry["scale"] == scale, f"{path.name}: reference scale changed")
        dx, dy = x - geometry["x"], y - geometry["y"]
        errors = (dx, dy, dx + w - geometry["width"], dy + h - geometry["height"])
        require(not any(errors), f"{path.name}: desktop edge deltas L/T/R/B in pt {errors}")
        frame = rgba(path)
        actual = viewport(offset - origin)
        for box in masks:
            # Only the outermost corners remain masked in the final image.
            if (box[1] == 0 and offset == 0) or (box[1] > 0 and offset == travel):
                frame.paste((0, 0, 0, 0), box)
            else:
                actual.paste((0, 0, 0, 0), box)
                frame.paste((0, 0, 0, 0), box)
        compare_visible(actual, frame, offset - origin, path.name)

    overlays.require_coverage()
    for i, (row, position) in enumerate(zip(rows, positions)):
        offset = evidence["offsets"][i]
        require("AXRetainedFrames" in position["sources"]
                and abs(position["relativeOffset"] * scale - (-offset if up else offset)) <= POSITION_TOLERANCE_PX,
                f"AX travel mismatch at {row}")
        require(("fraction" in position) == ("fraction" in positions[0]), "AX fraction coverage changed")
        if "fraction" in position:
            fraction = position["fraction"]
            require(0 <= fraction <= 1, "invalid AX fraction")
            if i:
                delta = fraction - positions[i - 1]["fraction"]
                require(delta < 0 if up else delta > 0, f"AX fraction mismatch at {row}")
            if i > 1:
                first = positions[0]["fraction"]
                predicted = steps[0] * (fraction - first) / (positions[1]["fraction"] - first)
                require(abs(predicted - offset) <= POSITION_TOLERANCE_PX, f"AX range changed at {row}")
        for key in ("contentHeight", "viewportRatio"):
            require(position.get(key) == positions[0].get(key), f"AX {key} changed")
        if "offset" in positions[0] or "offset" in position:
            require("offset" in positions[0] and "offset" in position, "AX offset coverage changed")
            travel_px = (position["offset"] - positions[0]["offset"]) * scale
            require(abs(travel_px - (-offset if up else offset)) <= POSITION_TOLERANCE_PX,
                    f"AX offset mismatch at {row}")
        if i:
            step = steps[i - 1] * (-1 if up else 1)
            for key in ("relativeOffset", "offset"):
                if key in position:
                    measured = (position[key] - positions[i - 1][key]) * scale
                    require(abs(measured - step) <= POSITION_TOLERANCE_PX,
                            f"AX {key} step mismatch at {row}: measured {measured} px, expected {step} px")
        pos = (travel - offset if up else offset) - origin
        expected = viewport(pos)
        for box in masks:
            expected.paste((0, 0, 0, 0), box)
        if up:
            expected = expected.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        compare_visible(rgba(folder / f"accepted-{row}.png"), expected, pos, f"accepted {row}", captured=True)
    steps = evidence["steps"]
    print("Exact segment", segment.size, "ICC", "matched" if segment.info.get("icc_profile") else "untagged",
          "first/last", steps[0], steps[-1],
          "interior 10-step SD", statistics.stdev(steps[1:11]) if len(steps) >= 12 else "insufficient",
          "stable/confirmed p95 ms", *(p95(t) for t in zip(*timings)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--scale", type=int, required=True, choices=(1, 2))
    parser.add_argument("--up", action="store_true")
    parser.add_argument("--header", type=int, default=0)
    parser.add_argument("--footer", type=int, default=0)
    parser.add_argument("--corners", type=int, nargs=3, metavar=("WIDTH", "TOP", "BOTTOM"), default=(0, 0, 0))
    verify(**vars(parser.parse_args()))
