"""Check Windows maximized browser public-page trials with Pillow.

For --automatic supply --column (the calibrated desktop rectangle),
--reference (a separate Guest's start.png, wheel0.png ... through a
repeated bottom, then end.png after End) and any measured fixed bands.
Use --body-bottom for the independently measured article limit, including
any viewport reserve and confirmed height changes, and --rounded for a
rounded Edge document. The application run contains start.png, end.png,
log, accepted frames and the saved segment.png. Each accepted frame needs
a SCROLL_TEST_POSITION UIA sample, including the initial frame. The native
crop must match --column. For --full, check stable UIA geometry and absolute
travel against the output at every frame. No wheel inputs in that Guest.
A step limit is a separate partial result.
For a separate fixed-step native reference, save offset0.png onward
and pos0.txt onward with the independent readback ("offset N of M" in
physical pixels). Report this comparison separately from the wheel run.

Use scrollCaptureLive with SNAPTRAY_SCROLL_TEST_STOP=classify in a fresh directory. Save start.png
before selection and end.png after the test. On export, press Home and save
home.png. From there (from end.png on refusal), save wheel0.png to wheel2.png
after three separate 240-unit downward wheel inputs. For exports also take
an independent start.png and wheel series through a repeated bottom frame
in a separate profile. Press End and save end.png there as a cross-check.

For a premeasured --column, use frame0.png through frame3.png from a separate
Guest profile as the reference (initial desktop and three wheel steps).
After Home, collect enough wheel steps to cover the entire exported prefix.
Alternatively --column-series takes a third Guest's start.png and wheel
series from first load. This checks the original page independently of
any change caused by returning Home. Report the Home trial separately.
For an automatic article-limit run, --body-bottom gives the initial
exclusive UIA bottom of the body in desktop coordinates.
Use --uia-replay only to diagnose a disagreement with the wheel trial.
Collect start.png and check0.png onward in a separate profile without
SnapTray, using the same UIA step schedule. Report both comparisons.
"""
import argparse
import json
import re
import statistics
from pathlib import Path

from PIL import Image, ImageChops

from scroll_evidence import OverlayEvidence, intersection, motion
from verify_windows_inner import p95, read, require


# Calibrated desktop bounds. Do not infer the crop or motion from an export.
DESKTOP = (2560, 1368)
BOUNDS = (0, 131, 2538, 1368)
WHEEL_SHIFT = 300
SCROLL_QUANTUM = 3  # Two whole DIPs per three physical pixels at 150%.
EDGE_BOUNDS = {100: (4, 80, 2541, 1388), 125: (8, 103, 2536, 1374), 150: (7, 121, 2532, 1362)}
POSITION_TOLERANCE = 0.5


def desktop(folder, name, bounds=BOUNDS, work_area=DESKTOP):
    image = read(folder / (name + ".png"))
    require(image.size == work_area, "unexpected work area")
    return image.crop(bounds)


def difference(a, b):
    require(a.size == b.size, "different frame sizes")
    return ImageChops.difference(a, b)


def verify_full_range(positions, rows, scale):
    """Check the reported full range independently of the app's coverage label."""
    require(len(positions) == len(rows) >= 2 and all(a < b for a, b in zip(rows, rows[1:])),
            "incomplete or unordered full range")
    height, total = rows[0], rows[-1]
    travel = total - height
    content = positions[0].get("contentHeight")
    ratio = positions[0].get("viewportRatio")
    require(content and ratio and abs(content * scale / 100 - total) <= POSITION_TOLERANCE
            and abs(content * ratio * scale / 100 - height) <= POSITION_TOLERANCE,
            "wrong document or viewport height")
    for sample, row in zip(positions, rows):
        require(sample.get("contentHeight") == content and sample.get("viewportRatio") == ratio,
                "changed UIA scroll range")
        require(sample.get("atTop") is (row == height) and sample.get("atBottom") is (row == total),
                "inconsistent UIA endpoint")
        require(abs(sample["offset"] * scale / 100 - (row - height)) <= POSITION_TOLERANCE
                and abs(sample["fraction"] * travel - (row - height)) <= POSITION_TOLERANCE,
                "wrong absolute UIA position")


def verify_automatic(folder, samples, bounds, header=0, footer=0, body_bottom=None, rounded=False,
                     step_limit=None, wheel_shift=WHEEL_SHIFT, offset_step=None, scale=150,
                     full=False, window_height=None, work_area=None, exact_bottom=False,
                     early_finish=False):
    """Measure travel from desktop pairs, then check every frame against the PNG."""
    require(samples.resolve() != folder.resolve(), "need an independent reference")
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require(re.search(r"\b0 failed, 0 skipped\b", log) and log.count("SCROLL_TEST_RESULT") == 1
            and log.count("SCROLL_TEST_COVERAGE") == 1, "incomplete application run")
    left, top, right, bottom = bounds
    if work_area is None:
        work_area = (2560, 1440 - 48 * scale // 100)
    else:
        require(window_height is None and len(work_area) == 2 and min(work_area) > 0,
                "invalid work area")
        work_area = tuple(work_area)
        if rounded:
            require(scale == 125 and work_area == (1920, 1140),
                    "uncalibrated rounded work area")
    if window_height is not None:
        require(body_bottom is not None and not rounded and 0 < window_height < work_area[1],
                "a shorter window requires an interior article")
        work_area = (work_area[0], window_height)
    quantum = {100: 1, 125: 5, 150: SCROLL_QUANTUM}[scale]
    require(0 <= left < right <= work_area[0] and 0 <= top < bottom <= work_area[1], "invalid bounds")
    require(not full or (not rounded and body_bottom is None and step_limit is None
                         and "SCROLL_TEST_CLIPPED" not in log),
            "full coverage requires an unobstructed document")
    require(not exact_bottom or (body_bottom is not None and step_limit is None),
            "exact bottom requires an article endpoint")
    require(not early_finish or (body_bottom is None and step_limit is None and not full),
            "early finish cannot assert an endpoint or budget stop")

    def sample(folder, name):
        return desktop(folder, name, bounds, work_area)

    width, height = right - left, bottom - top
    native = re.findall(r"SCROLL_TEST_NATIVE QRect\((-?\d+),(-?\d+) (\d+)x(\d+)\)", log)
    require(len(native) == 1 and tuple(map(int, native[0])) == (left, top, width, height),
            "native crop differs from independent bounds")
    radius = 8 * scale // 100 if rounded else 0
    top_radius = 0
    if rounded:
        x0, y0, x1, y1 = (8, 103, 1896, 1134) if work_area == (1920, 1140) else EDGE_BOUNDS[scale]
        require(x0 <= left < right <= x1 and y0 <= top < bottom <= y1, "outside Edge content")
        require(left == x0 and bottom == y1 and (top == y0 or top >= y0 + radius),
                "uncalibrated corner intersection")
        # A column below the top corner must have an opaque first row.
        top_radius = radius if top == y0 else 0
    body = height - header - footer
    interval = wheel_shift if offset_step is None else offset_step
    require(min(header, footer) >= 0 and 0 < interval < body // 2 - radius, "insufficient overlap")
    rows = [int(s) for s in re.findall(r"SCROLL_TEST_ROWS (\d+)", log)]
    evidence = motion(log, rows)
    steps = evidence["join_steps"]
    require(steps and rows[0] == height and all(0 < s < body // 2 for s in steps), "invalid steps")
    require(len(list(folder.glob("accepted-*.png"))) == len(rows), "unexpected frame count")
    travel = evidence["offsets"][-1]
    lead, tail = evidence["trims"][-1]
    require(not (lead or tail) or not (header or footer or radius or full or exact_bottom),
            "incompatible trimmed range")
    result = re.search(r"SCROLL_TEST_RESULT QSize\((\d+), (\d+)\) ([\d.]+)", log)
    require(result and (int(result[1]), int(result[2]), float(result[3])) == (width, rows[-1], scale / 100),
            "unexpected export geometry or scale")
    positions = [json.loads(value) for value in re.findall(r"SCROLL_TEST_POSITION QJsonObject\((.*)\)", log)]
    require(len(positions) == len(rows) == log.count("SCROLL_TEST_POSITION"), "missing UIA samples")
    require(all(0 <= p["fraction"] <= 1 and not (i and p.get("atTop"))
                and not (i < len(steps) and p.get("atBottom"))
                for i, p in enumerate(positions)), "inconsistent UIA endpoint")
    for before, after, shift in zip(positions, positions[1:], steps):
        measured = (after["offset"] - before["offset"]) * scale / 100
        require(abs(measured - shift) <= POSITION_TOLERANCE and after["fraction"] > before["fraction"],
                "unexpected position or direction")
    if step_limit is not None:
        remaining = step_limit - evidence["inputs"]
        reserve_pair = "SCROLL_TEST_PAIR_LIMIT" in log
        require((remaining == 1 and tail > 0 if reserve_pair else remaining == 0)
                and "Stopped early" in log and "Capture limit reached." in log,
                "unexpected early stop")
    elif "SCROLL_TEST_NOTICE" in log:
        raise ValueError("interrupted capture")
    elif early_finish:
        require('SCROLL_TEST_COVERAGE "Stopped early"' in log, "expected early finish")
    elif body_bottom is not None:
        remaining = body_bottom - bottom - travel
        require(not exact_bottom or remaining == 0, "missing or extra article rows")
        main_end = (remaining == 0 and positions[-1]["atBottom"]
                    and "UIA.Main.BoundingRectangle" in positions[-1]["sources"]
                    and "Reached the bottom" in log and "partial capture" in log)
        require(main_end or ("Stopped early" in log and 0 <= remaining < quantum),
                "incorrect body endpoint")
    else:
        if full:
            require("Full scroll range verified" in log, "missing full coverage")
            verify_full_range(positions, rows, scale)
        else:
            require("Reached the bottom" in log and "partial capture" in log, "unexpected document label")
        require(positions[-1]["atBottom"], "missing UIA endpoint")

    def corners(rows):
        if top_radius:
            yield (0, 0, radius, top_radius)
        if radius:
            yield (0, rows - radius, radius, rows)

    def masked(image):
        result = image.convert("RGBA")
        for corner in corners(image.height):
            result.paste((0, 0, 0, 0), corner)
        return result

    with Image.open(folder / "segment.png") as png:
        require(png.size == (width, rows[-1]), "wrong export size")
        output = png.convert("RGB")
        alpha = png.convert("RGBA").getchannel("A")
        for corner in corners(png.height):
            require(not png.crop(corner).getbbox(alpha_only=False), "hidden corner data")
            alpha.paste(255, corner)
        require(alpha.getextrema() == (255, 255), "unexpected export mask")

    overlays = OverlayEvidence(log, width, height, output.height)

    def check(frame, pos, name, independent=False):
        # A wheel frame may extend past the last article row. Compare
        # only the part inside the export, including all line endings.
        pos -= lead
        start, stop = intersection(pos, height, output.height, lead, tail)
        # The export ends with the fixed footer, not more scrolling rows.
        count = min(body, stop - header - footer)
        expected = output.crop((0, pos, width, pos + height))
        if header:
            expected.paste(output.crop((0, 0, width, header)), (0, 0))
        if footer:
            expected.paste(output.crop((0, rows[-1] - footer, width, rows[-1])), (0, height - footer))
        actual = frame.convert("RGBA")
        require(actual.size == expected.size, name + " size")
        delta = difference(actual, masked(expected))
        overlays.exclude(delta)
        if independent:
            overlays.observe(pos, start, stop)
        if start:
            delta.paste(0, (0, 0, width, start))
        if count < body:
            delta.paste(0, (0, header + count, width, height - footer))
            if radius and not footer:
                delta.paste(0, (0, header + count - radius, radius, header + count))
        mismatch = delta.getbbox(alpha_only=False)
        require(not mismatch, f"{name} at {pos} differs at {mismatch}")

    check(masked(sample(folder, "start")), 0, "desktop start")
    check(masked(sample(folder, "end")), travel, "desktop end")
    for row, offset in zip(rows, evidence["offsets"]):
        with Image.open(folder / f"accepted-{row}.png") as frame:
            check(frame, offset, f"accepted-{row}")

    previous = sample(samples, "start")
    check(masked(previous), 0, "independent start", independent=True)
    clean_left, clean_right = overlays.motion_columns()
    pos = 0
    partial = body_bottom is not None or step_limit is not None or early_finish
    prefix = "offset" if offset_step is not None else "wheel"
    require(partial or prefix == "wheel", "document endpoints require a wheel and End series")
    files = sorted(samples.glob(f"{prefix}*.png"), key=lambda p: int(p.stem[len(prefix):]))
    for i, path in enumerate(files):
        require(path.stem == f"{prefix}{i}", "gap in reference series")
        current = sample(samples, path.stem)
        if not partial and i == len(files) - 1:
            require(pos == travel and not difference(current, previous).getbbox()
                    and not difference(current, sample(samples, "end")).getbbox(),
                    "unconfirmed document endpoint")
            break
        # A unique interior strip identifies a displacement independently
        # of the app. Both complete viewports must match at that displacement.
        # Require continuous independent coverage after removing fixed edges.
        begin, end = header + top_radius + lead, height - footer - radius - tail
        require(interval < end - begin, "gap in clean desktop series")
        strip = previous.crop((clean_left, begin, clean_right, end)).tobytes()
        probe = current.crop((clean_left, begin, clean_right, end - interval)).tobytes()
        index = strip.find(probe)
        stride = (clean_right - clean_left) * 3
        require(index > 0 and index % stride == 0 and strip.find(probe, index + 1) < 0,
                f"missing or ambiguous reference displacement {i}")
        shift = index // stride
        require(shift == interval or (prefix == "wheel" and i == len(files) - 2), f"short input {i}")
        pos += shift
        if offset_step is not None:
            readback = (samples / f"pos{i}.txt").read_text()
            value = re.search(r"offset ([\d.]+) of ", readback)
            require(value and abs(float(value[1]) - pos) <= POSITION_TOLERANCE, f"reference offset {i}")
        check(masked(current), pos, path.stem, independent=True)
        previous = current
        if partial and pos >= travel:
            break
    else:
        raise ValueError("incomplete reference")

    overlays.require_coverage()
    times = evidence["timings"]
    steps = evidence["steps"]
    require(len(times) == len(steps), "missing settle timings")
    sd = statistics.stdev(steps[1:11]) if len(steps) > 11 or (step_limit and len(steps) >= 11) else None
    print(folder.name, output.size, "steps", steps, "SD", sd, "p95 ms", *map(p95, zip(*times)))


def describe(a, b):
    # Fixed probes for diagnosis only. A match in a subset of columns
    # never authorizes an export or a change in the product crop.
    w, h = a.size
    changed = difference(a, b).getbbox()
    require(changed, "no movement")
    # A wheel step near the end can be shorter. Locate one unique
    # row-aligned interior patch before measuring the full-width residual.
    left = w * 3 // 8
    stride = (w - 2 * left) * 3
    strip = a.crop((left, 0, w - left, h)).tobytes()
    probe = b.crop((left, h // 4, w - left, h // 2)).tobytes()
    index = strip.find(probe)
    require(index >= 0 and index % stride == 0 and strip.find(probe, index + 1) < 0,
            "missing or ambiguous probe")
    shift = index // stride - h // 4
    require(0 < shift < h // 2, "unexpected probe displacement")
    delta = difference(a.crop((0, shift, w, h)), b.crop((0, 0, w, h - shift)))

    def extent(box, axis, origin=0):
        bounds = delta.crop(box).getbbox()
        if not bounds:
            return "-"
        return f"{bounds[axis] + origin}..{bounds[axis + 2] + origin - 1}"

    middle = extent((w // 3, 0, w - w // 3, h - shift), 1)
    left = extent((0, h // 4, w // 2, h - shift), 0)
    right = extent((w // 2, h // 4, w, h - shift), 0, w // 2)
    print("  shift", shift, "static top/bottom", (changed[1], h - changed[3]),
          "middle y", middle, "below top quarter x", left, right)


def wheel_reference(folder, footer):
    first = desktop(folder, "start")
    w, h = first.size
    require(0 <= footer < h // 2, "invalid footer")
    body = h - footer
    stride = 3 * w
    previous = first.crop((0, 0, w, body)).tobytes()
    fixed = first.crop((0, body, w, h)).tobytes()
    reference = bytearray(previous)
    count = len(list(folder.glob("wheel*.png")))
    require(count > 1, "missing independent wheel series")
    for i in range(count):
        image = desktop(folder, f"wheel{i}")
        require(image.crop((0, body, w, h)).tobytes() == fixed, "changed footer")
        current = image.crop((0, 0, w, body)).tobytes()
        if i == count - 1:
            require(current == previous and not difference(image, desktop(folder, "end")).getbbox(),
                    "unconfirmed bottom")
            break
        # Find one row-aligned match, then compare the entire overlap.
        probe = current[:(body - WHEEL_SHIFT) * stride]
        index = previous.find(probe)
        require(0 < index <= WHEEL_SHIFT * stride and index % stride == 0
                and previous.find(probe, index + 1) < 0 and previous[index:] == current[:-index],
                f"missing or ambiguous wheel seam {i}")
        reference.extend(current[-index:])
        previous = current
    print("  desktop height", len(reference) // stride + footer, "joins", count - 1)
    return reference, fixed


def verify_export(folder, frames, accepted, footer, reference, fixed, bounds=BOUNDS):
    w, h = frames[0].size
    body = h - footer
    stride = 3 * w

    def check(image, y, name):
        end = y + image.height - footer
        require(image.width == w and 0 <= y < end <= len(reference) // stride, "outside wheel range")
        expected = reference[y * stride:end * stride] + fixed
        require(image.tobytes() == expected, name + " mismatch")

    for i, frame in enumerate(frames):
        check(frame, i * WHEEL_SHIFT, "second wheel run")
    with Image.open(folder / "segment.png") as image:
        require(image.convert("RGBA").getchannel("A").getextrema() == (255, 255), "unexpected mask")
        output = image.convert("RGB")
    positions = [int(p.stem.split("-")[1]) - h for p in accepted]
    require(len(positions) > 1 and positions[0] == 0 and positions[-1] + h == output.height,
            "missing endpoints")
    require(all(0 < b - a < body // 2 for a, b in zip(positions, positions[1:])), "invalid step")
    for path, y in zip(accepted, positions):
        frame = read(path)
        require(frame.size == (w, h), "unexpected accepted frame")
        check(frame, y, path.name)
    check(desktop(folder, "end", bounds), positions[-1], "desktop end")
    check(output, 0, "export")
    print("  verified prefix", output.size, "positions", positions, "footer", footer)


def verify_column(folder, samples, accepted, bounds, series, replay):
    left, top, right, bottom = bounds
    require(BOUNDS[0] <= left < right <= BOUNDS[2] and BOUNDS[1] <= top < bottom == BOUNDS[3],
            "column outside the calibrated document")
    first = desktop(folder, "start", bounds)
    if replay:
        series = replay
        print("  same-step UIA replay, wheel comparison reported separately")
    if series:
        require(series.resolve() not in (folder.resolve(), samples.resolve()), "need a separate series")
        require(first.tobytes() == desktop(series, "start", bounds).tobytes(), "different initial desktop")
        if not replay:
            print("  independent first-load series, Home checked separately")
    else:
        require(first.tobytes() == desktop(folder, "home", bounds).tobytes(), "changed at Home")
        series = folder
    w, h = first.size
    require(0 < WHEEL_SHIFT < h // 2, "insufficient overlap")
    prefix = "check" if replay else "wheel"
    count = len(list(series.glob(f"{prefix}*.png")))
    if replay:
        require(count == len(accepted) - 1, "missing replay samples")
    else:
        require(count >= 3, "missing wheel samples")
    previous = first.tobytes()
    reference = bytearray(previous)
    step = WHEEL_SHIFT * w * 3
    for i in range(count):
        current = desktop(series, f"{prefix}{i}", bounds).tobytes()
        if replay:
            # Recover each displacement from desktop pixels independently
            # of the accepted frame names, including a shorter final step.
            step = previous.find(current[:(h // 2) * w * 3])
            require(0 < step < (h // 2) * w * 3 and step % (w * 3) == 0, "invalid replay step")
            require(len(reference) + step == int(accepted[i + 1].stem.split("-")[1]) * w * 3,
                    "replay and application positions differ")
        overlap = current[:-step]
        require(previous.find(overlap) == step and previous.rfind(overlap) == step,
                f"missing or ambiguous column join {i}")
        reference.extend(current[-step:])
        previous = current
    frames = [desktop(samples, f"frame{i}", bounds) for i in range(4)]
    verify_export(folder, frames, accepted, 0, reference, b"", bounds)


def verify(folder, footer, reference=None, column=None, series=None, body_bottom=None, replay=None):
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "failed or incomplete harness run")
    accepted = sorted(folder.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1]))
    require(accepted, "missing initial frame")
    print(folder.name)
    if column:
        require(reference and not footer and "Stopped early" in log, "expected a column prefix")
        if body_bottom is not None:
            _, top, _, bottom = column
            room = body_bottom - bottom
            require(room >= SCROLL_QUANTUM, "no room to scroll the body")
            expected = bottom - top + room - room % SCROLL_QUANTUM
            with Image.open(folder / "segment.png") as image:
                require(image.height == expected, "did not stop at the last reachable body row")
            print("  rows remaining in body", room % SCROLL_QUANTUM)
        return verify_column(folder, reference, accepted, column, series, replay)
    start = desktop(folder, "start")
    initial = read(accepted[0])
    start_change = difference(start, initial).getbbox()
    wheels = [desktop(folder, f"wheel{i}") for i in range(3)]
    if "SCROLL_TEST_REJECTED" in log:
        require(len(accepted) == 1 and not (folder / "segment.png").exists(), "unexpected output")
        rejected = read(folder / "rejected.png")
        end = desktop(folder, "end")
        require(not difference(rejected, end).getbbox(), "rejected frame changed before wheel run")
        if start_change:
            print("  initial desktop changed before capture", start_change)
        describe(initial, rejected)
        for a, b in zip([end, *wheels], wheels):
            describe(a, b)
    else:
        require(not start_change, "desktop start")
        require("Stopped early" in log, "unexpected coverage")
        home = desktop(folder, "home")
        require(not difference(start, home).getbbox(), "changed at Home")
        require(reference, "an export needs --reference")
        verify_export(folder, [home, *wheels], accepted, footer, *wheel_reference(reference, footer))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--reference", type=Path, help="independent desktop run for an export")
    parser.add_argument("--footer", type=int, default=0, help="known fixed footer height in physical px")
    parser.add_argument("--column", type=int, nargs=4, metavar=("LEFT", "TOP", "RIGHT", "BOTTOM"),
                        help="independent desktop bounds in physical px, right and bottom exclusive")
    series = parser.add_mutually_exclusive_group()
    series.add_argument("--column-series", type=Path, help="separate Guest wheel series from first load")
    series.add_argument("--uia-replay", type=Path, help="separate same-step desktop replay for diagnosis")
    parser.add_argument("--body-bottom", type=int, help="initial exclusive body bottom for article-limit")
    parser.add_argument("--exact-bottom", action="store_true",
                        help="require the automatic capture to include the final article row exactly")
    parser.add_argument("--automatic", action="store_true", help="uninterrupted application run")
    parser.add_argument("--early-finish", action="store_true",
                        help="check a Finish now segment without claiming an endpoint")
    parser.add_argument("--header", type=int, default=0, help="known fixed header height in physical px")
    parser.add_argument("--rounded", action="store_true", help="rounded Edge document")
    parser.add_argument("--scale", type=int, choices=sorted(EDGE_BOUNDS), default=150,
                        help="Windows display percentage at default zoom")
    parser.add_argument("--full", action="store_true", help="require verified full scroll range")
    parser.add_argument("--window-height", type=int, help="height of a shorter article window in physical px")
    parser.add_argument("--work-area", type=int, nargs=2, metavar=("WIDTH", "HEIGHT"),
                        help="measured maximized desktop size in physical px")
    parser.add_argument("--step-limit", type=int, help="expected controller step limit")
    driver = parser.add_mutually_exclusive_group()
    driver.add_argument("--wheel-shift", type=int, default=WHEEL_SHIFT, help="expected wheel step in px")
    driver.add_argument("--offset-step", type=int, help="independent fixed UIA reference step in px")
    args = parser.parse_args()
    if (args.column_series or args.uia_replay or args.body_bottom is not None) and not args.column:
        parser.error("column verification options require --column")
    if args.automatic and (not args.reference or not args.column or args.column_series or args.uia_replay):
        parser.error("--automatic requires --reference and --column without a second series")
    automatic_options = args.header or args.rounded or args.step_limit is not None or args.wheel_shift != WHEEL_SHIFT
    if (automatic_options or args.offset_step is not None or args.full or args.exact_bottom or args.early_finish or args.scale != 150
            or args.window_height is not None or args.work_area is not None) and not args.automatic:
        parser.error("fixed header, corner, step limit and wheel options require --automatic")
    if args.step_limit is not None and args.body_bottom is not None:
        parser.error("choose either an article endpoint or a step limit")
    for folder in args.folders:
        if args.automatic:
            verify_automatic(folder, args.reference, args.column, args.header, args.footer,
                             args.body_bottom, args.rounded, args.step_limit, args.wheel_shift,
                             args.offset_step, args.scale, args.full, args.window_height, args.work_area,
                             args.exact_bottom, args.early_finish)
        else:
            verify(folder, args.footer, args.reference, args.column, args.column_series, args.body_bottom, args.uia_replay)
