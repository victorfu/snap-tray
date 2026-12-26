"""Check 150% Edge or Chrome numbered documents against a separate top-down wheel run.

The reference directory contains full guest-window start.png followed by
ref0.png, ref1.png and so on. For Chrome add extended.png from End
with &reference in a separate guest. The live directory contains the Qt log,
accepted frames and segment.png.
The inner pane has a separate checker. Requires Pillow 10 or later.
"""
import argparse
from pathlib import Path

from PIL import Image, ImageChops

from verify_windows_inner import read, require


ROW_HEIGHT = 48  # 32 CSS px at 150%
BAR_HEIGHT = 72
REFERENCE_INSET = 24  # 16 CSS px below the last row in reference mode
BLENDED_TOP = 1
CORNER = 12
BAR_COLOR = (38, 56, 85)


def verify(samples, run, mode, upward, chrome=None):
    count = 300 if mode == "many" else 60
    colors = {(200 + n % 52, 250 - n % 45, 225 + n % 30): n for n in range(1, count + 1)}
    start = read(samples / "start.png")
    # The middle scanline crosses a numbered row. Its background extends
    # to both sides. Read the vertical limits within the text-free padding.
    middle = start.height // 2
    row = start.crop((0, middle, start.width, middle + 1))
    background = max(row.getcolors(row.width))[1]
    require(background in colors, "missing numbered background")
    xs = [x for x in range(row.width) if row.getpixel((x, 0)) == background]
    left, right = min(xs), max(xs) + 1
    probe = CORNER + 1
    fills = set(colors) | {BAR_COLOR}
    ys = [y for y in range(start.height) if start.getpixel((left + probe, y)) in fills]
    top, bottom = min(ys), max(ys) + 1
    bounds = left, top, right, bottom
    width, height = right - left, bottom - top
    files = sorted(samples.glob("ref*.png"), key=lambda p: int(p.stem[3:]))
    require(files, "missing wheel frames")
    # Edge blends the first row. Chrome clips the last numbered row
    # or the fixed footer. Measure the loss at the desktop endpoint.
    top_loss = 0 if chrome else BLENDED_TOP
    bottom_loss = 0
    if chrome and mode != "many":
        endpoint = read(files[-1]).crop(bounds)
        last_color = BAR_COLOR if mode == "footer" else next(c for c in colors if colors[c] == count)
        visible = sum(endpoint.getpixel((probe, y)) == last_color for y in range(height))
        bottom_loss = (BAR_HEIGHT if mode == "footer" else ROW_HEIGHT) - visible
        require(bottom_loss in (1, 2), "unexpected desktop bottom")
    top_mask = 0 if chrome else CORNER
    bottom_mask = 0 if chrome == "maximized" else CORNER
    header = BAR_HEIGHT - top_loss if mode == "sticky" else 0
    footer = BAR_HEIGHT - bottom_loss if mode == "footer" else 0
    body = height - header - footer
    missing = 0 if header else top_loss
    total = count * ROW_HEIGHT - missing - (0 if footer else bottom_loss)
    require(body > ROW_HEIGHT + 2 * CORNER, "short viewport")

    def offset(frame):
        require(frame.size == (width, height), "unexpected crop")
        stripe = [frame.getpixel((probe, y)) for y in range(height)]
        change = next(y for y in range(1, body) if stripe[header + y] != stripe[header])
        pos = (colors[stripe[header + change]] - 1) * ROW_HEIGHT - change - missing
        require(0 <= pos <= total - body, "document position")
        for y in range(height):
            if y < header or y >= height - footer:
                require(stripe[y] == BAR_COLOR, "fixed bar")
            else:
                require(colors.get(stripe[y]) == (pos + y - header + missing) // ROW_HEIGHT + 1,
                        "row sequence")
            # The fixture has solid left padding. A larger radius or an
            # extra border pixel must fail even if both runs show it.
            first = CORNER if y < top_mask or y >= height - bottom_mask else 0
            require(all(frame.getpixel((x, y)) == stripe[y] for x in range(first, probe)),
                    "unexpected left edge")
            require(frame.getpixel((width - 1, y)) == stripe[y], "unexpected right edge")
        return pos

    # Stitch only desktop references, keeping corner bands at the endpoints.
    # The early-finish control exports less than two viewports of a 300-row page.
    extent = 2 * height if mode == "many" else header + total + footer
    reference = Image.new("RGB", (width, extent))
    last = 0
    for index, file in enumerate([samples / "start.png", *files]):
        frame = read(file).crop(bounds)
        pos = offset(frame)
        if not index:
            require(pos == 0, "missing desktop top")
            reference.paste(frame, (0, 0))
        else:
            overlap = body - (pos - last)
            require(pos > last and overlap > 2 * CORNER, "disconnected wheel samples")
            begin = header + top_mask
            end = header + overlap - bottom_mask
            require(frame.crop((0, begin, width, end)).tobytes() ==
                    reference.crop((0, pos + begin, width, pos + end)).tobytes(), "wheel seam")
            reference.paste(frame.crop((0, begin, width, height)), (0, pos + begin))
        last = pos
        if last + height >= extent:
            break
    require(last + height >= extent, "incomplete desktop reference")

    if chrome and mode != "many":
        # The separate padded fixture exposes all of the last numbered
        # row and footer, even the pixels hidden by the native window.
        extended = read(samples / "extended.png").crop(bounds)
        limit = height - REFERENCE_INSET + bottom_loss
        tail = extended.crop((0, header, width, limit))
        footer_height = BAR_HEIGHT if footer else 0
        footer_start = tail.height - footer_height
        for y in range(footer_start - ROW_HEIGHT, footer_start):
            require(colors.get(tail.getpixel((probe, y))) == count, "incomplete padded row")
        for y in range(footer_start, tail.height):
            require(tail.getpixel((probe, y)) == BAR_COLOR, "incomplete padded footer")
        require(extended.getpixel((probe, limit)) == (255, 255, 255), "missing reference inset")
        common = tail.crop((0, 0, width, tail.height - bottom_loss))
        begin = extent - common.height
        diff = ImageChops.difference(common, reference.crop((0, begin, width, extent)))
        changed = diff.getbbox()
        if bottom_mask:
            require(changed and changed[2] <= bottom_mask and changed[1] >= common.height - bottom_mask,
                    f"unexpected corner footprint {changed}")
        else:
            require(not changed, f"unexpected maximized edge {changed}")
        # Use the unobstructed pixels around the mask in the final comparison.
        reference.paste(common, (0, begin))

    def check(image, expected, name):
        require(image.size == expected.size and image.mode == "RGBA", f"{name} dimensions or format")
        # Also require zero RGB under transparent pixels. Masking only
        # alpha would leave recoverable pixels from outside the window.
        expected = expected.convert("RGBA")
        clear = (0, 0, 0, 0)
        if top_mask:
            expected.paste(clear, (0, 0, CORNER, top_mask))
        if bottom_mask:
            expected.paste(clear, (0, expected.height - bottom_mask, CORNER, expected.height))
        mismatch = ImageChops.difference(image, expected).getbbox(alpha_only=False)
        require(not mismatch, f"{name} pixel mismatch {mismatch}")

    log = (run / "log").read_text(encoding="ascii", errors="replace")
    require("0 failed, 0 skipped" in log, "Qt harness failed")
    if chrome:
        require("SCROLL_TEST_CLIPPED" in log, "missing bottom warning")
    with Image.open(run / "segment.png") as output:
        size = output.size
        require(height < output.height <= extent, "missing wheel coverage")
        if mode == "many":
            require("Stopped early" in log and not upward and output.height < extent,
                    "expected downward early finish")
        else:
            endpoint = "Reached the top" if upward else "Reached the bottom"
            require(output.height == reference.height and endpoint in log and "partial capture" in log,
                    "document extent or endpoint label")
        check(output, reference.crop((0, 0, width, output.height)), "export")

    paths = sorted(run.glob("accepted-*.png"), key=lambda p: int(p.stem.split("-")[1]))
    require(len(paths) > 1, "missing accepted frames")
    positions = []
    for path in paths:
        with Image.open(path) as raw:
            frame = raw.transpose(Image.Transpose.FLIP_TOP_BOTTOM) if upward else raw
            pos = offset(frame.convert("RGB"))
            positions.append(pos)
            expected = reference.crop((0, pos, width, pos + height))
            if header:
                expected.paste(reference.crop((0, 0, width, header)), (0, 0))
            if footer:
                expected.paste(reference.crop((0, reference.height - footer, width, reference.height)),
                               (0, height - footer))
            check(frame, expected, path.name)
    if upward:
        positions.reverse()
    require(positions[0] == 0 and positions[-1] + height == size[1], "accepted endpoints")
    require(all(0 < b - a < body for a, b in zip(positions, positions[1:])), "disconnected frames")
    print(run.name, bounds, size, len(paths) - 1, "joins", bottom_loss, "hidden bottom rows")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("run", type=Path)
    parser.add_argument("mode", choices=["article", "sticky", "footer", "many"])
    parser.add_argument("--up", action="store_true")
    parser.add_argument("--chrome", choices=["restored", "maximized"],
                        help="Check Chrome instead of rounded Edge")
    args = parser.parse_args()
    verify(args.samples, args.run, args.mode, args.up, args.chrome)
