"""Check the Windows 150% maximized Chrome public-page trials with Pillow.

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
from pathlib import Path

from PIL import Image, ImageChops

from verify_windows_inner import read, require


# Calibrated desktop bounds. Do not infer the crop or motion from an export.
DESKTOP = (2560, 1368)
BOUNDS = (0, 131, 2538, 1368)
WHEEL_SHIFT = 300
SCROLL_QUANTUM = 3  # Two whole DIPs per three physical pixels at 150%.


def desktop(folder, name, bounds=BOUNDS):
    image = read(folder / (name + ".png"))
    require(image.size == DESKTOP, "unexpected work area")
    return image.crop(bounds)


def difference(a, b):
    require(a.size == b.size, "different frame sizes")
    return ImageChops.difference(a, b)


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
    args = parser.parse_args()
    if (args.column_series or args.uia_replay or args.body_bottom is not None) and not args.column:
        parser.error("column verification options require --column")
    for folder in args.folders:
        verify(folder, args.footer, args.reference, args.column, args.column_series, args.body_bottom, args.uia_replay)
