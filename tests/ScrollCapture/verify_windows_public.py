"""Check the Windows 150% maximized Chrome public-page trials with Pillow.

Use scrollCaptureLive with SNAPTRAY_SCROLL_TEST_STOP=classify in a fresh directory. Save start.png
before selection and end.png after the test. On export, press Home and save
home.png. From there (from end.png on refusal), save wheel0.png to wheel2.png
after three separate 240-unit downward wheel inputs. For exports also take
an independent start.png and wheel series through a repeated bottom frame
in a separate profile. Press End and save end.png there as a cross-check.
"""
import argparse
from pathlib import Path

from PIL import Image, ImageChops

from verify_windows_inner import read, require


# Calibrated desktop bounds. Do not infer the crop or motion from an export.
DESKTOP = (2560, 1368)
BOUNDS = (0, 131, 2538, 1368)
WHEEL_SHIFT = 300


def desktop(folder, name):
    image = read(folder / (name + ".png"))
    require(image.size == DESKTOP, "unexpected work area")
    return image.crop(BOUNDS)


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


def verify_export(folder, samples, frames, accepted, footer):
    w, h = frames[0].size
    body = h - footer
    reference, fixed = wheel_reference(samples, footer)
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
    check(desktop(folder, "end"), positions[-1], "desktop end")
    check(output, 0, "export")
    print("  verified prefix", output.size, "positions", positions, "footer", footer)


def verify(folder, footer, reference=None):
    log = (folder / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "failed or incomplete harness run")
    start = desktop(folder, "start")
    accepted = sorted(folder.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1]))
    require(accepted, "missing initial frame")
    initial = read(accepted[0])
    start_change = difference(start, initial).getbbox()
    wheels = [desktop(folder, f"wheel{i}") for i in range(3)]
    print(folder.name)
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
        verify_export(folder, reference, [home, *wheels], accepted, footer)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+")
    parser.add_argument("--reference", type=Path, help="independent desktop run for an export")
    parser.add_argument("--footer", type=int, default=0, help="known fixed footer height in physical px")
    args = parser.parse_args()
    for folder in args.folders:
        verify(folder, args.footer, args.reference)
