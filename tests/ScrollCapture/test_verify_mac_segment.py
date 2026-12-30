"""Offline counterexamples for the independent macOS desktop check."""
import json
import tempfile
import unittest
from pathlib import Path

from PIL import Image

from verify_mac_segment import verify


class DesktopComparison(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.ref = self.folder / "desktop"
        self.ref.mkdir()
        self.log = self.folder / "log"
        self.prepare(False)

    def prepare(self, up):
        # The desktop and app take different steps over the same 100 rows.
        doc = Image.new("RGBA", (64, 100))
        for y in range(100):
            doc.paste((y, 55, 200, 255), (0, y, 64, y + 1))
        for y in (0, 12, 24, 36, 40):
            doc.crop((0, y, 64, y + 60)).save(self.ref / f"{y}.png")
            geometry = {"x": -120, "y": 90, "width": 32, "height": 30, "scale": 2}
            (self.ref / f"{y}.png.json").write_text(json.dumps(geometry))
        lines = ["SCROLL_TEST_TARGET QRect(-120,90 32x30)"]
        for travel in (0, 20, 40):
            y = 40 - travel if up else travel
            frame = doc.crop((0, y, 64, y + 60))
            for x in (0, 60):
                frame.paste((0, 0, 0, 0), (x, 56, x + 4, 60))
            if up:
                frame = frame.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
            frame.save(self.folder / f"accepted-{60 + travel}.png")
            position = {"relativeOffset": travel / (-2 if up else 2), "sources": ["AXRetainedFrames"]}
            if travel:
                lines.append("SCROLL_TEST_SETTLE 120 300")
            lines.extend([f"SCROLL_TEST_ROWS {60 + travel}", f"SCROLL_TEST_POSITION QJsonObject({json.dumps(position)})"])
        for x in (0, 60):
            doc.paste((0, 0, 0, 0), (x, 96, x + 4, 100))
        doc.save(self.folder / "segment.png")
        self.log.write_text("\n".join(lines + ["0 failed, 0 skipped"]))

    def check(self, up=False):
        verify(self.folder, self.ref, 2, up, corners=(4, 0, 4))

    def test_both_directions(self):
        self.check()
        self.prepare(True)
        self.check(True)

    def test_interior_control_needs_independent_coverage(self):
        for up in (False, True):
            self.prepare(up)
            log = self.log.read_text() + (
                "\nSCROLL_TEST_OVERLAY 28 23 8 6\nSCROLL_TEST_GEOMETRY 0 0 0\n"
                "SCROLL_TEST_INPUT 1 10\nSCROLL_TEST_MOVE 1 10\nSCROLL_TEST_SETTLE 900 1060\n"
                "SCROLL_TEST_INPUT 2 10\nSCROLL_TEST_MOVE 2 10\nSCROLL_TEST_GEOMETRY 20 0 0\n"
                "SCROLL_TEST_INPUT 3 20\nSCROLL_TEST_MOVE 3 20\nSCROLL_TEST_GEOMETRY 40 0 0\n")
            self.log.write_text(log)
            for path in self.folder.rglob("*.png"):
                if path.name == "segment.png":
                    continue
                with Image.open(path) as source:
                    frame = source.copy()
                top = 31 if up and path.parent == self.ref else 23
                frame.paste((255, 0, 0, 255), (28, top, 36, top + 6))
                frame.save(path)
            self.check(up)
            self.log.write_text(log.replace("28 23 8 6", "28 6 8 48"))
            with self.assertRaisesRegex(ValueError, "coverage"):
                self.check(up)
            self.log.write_text(log)
            with Image.open(self.folder / "segment.png") as source:
                wrong = source.copy()
            wrong.putpixel((30, 24 if not up else 75), (255, 0, 0, 255))
            wrong.save(self.folder / "segment.png")
            with self.assertRaisesRegex(ValueError, "pixels differ"):
                self.check(up)

    def test_trimmed_travel(self):
        for up in (False, True):
            self.prepare(up)
            for offset in (0, 20, 40):
                # The fixed control is visible in every raw capture, but
                # all delivered rows have a clean independent observation.
                frame = Image.new("RGBA", (64, 60))
                for y in range(60):
                    frame.paste((99 - offset - y if up else offset + y, 55, 200, 255), (0, y, 64, y + 1))
                frame.paste((255, 0, 0, 255), (50, 55, 60, 60))
                (self.folder / f"accepted-{60 + offset}.png").unlink(missing_ok=True)
                frame.save(self.folder / f"accepted-{60 + offset - (5 if offset else 0)}.png")
            doc = Image.new("RGBA", (64, 100))
            for y in range(100):
                doc.paste((y, 55, 200, 255), (0, y, 64, y + 1))
            for path in self.ref.glob("*.png"):
                with Image.open(path) as source:
                    frame = source.copy()
                top = 0 if up else 55
                frame.paste((255, 0, 0, 255), (50, top, 60, top + 5))
                frame.save(path)
            doc.crop((0, 5 if up else 0, 64, 100 if up else 95)).save(self.folder / "segment.png")
            log = self.log.read_text().replace("ROWS 80", "ROWS 75").replace("ROWS 100", "ROWS 95")
            log += ("\nSCROLL_TEST_GEOMETRY 0 0 0\nSCROLL_TEST_GEOMETRY 20 0 5\nSCROLL_TEST_GEOMETRY 40 0 5\n"
                    "SCROLL_TEST_INPUT 1 20\nSCROLL_TEST_MOVE 1 20\nSCROLL_TEST_INPUT 2 20\nSCROLL_TEST_MOVE 2 20\n")
            self.log.write_text(log)
            verify(self.folder, self.ref, 2, up=up)
            with Image.open(self.folder / "segment.png") as source:
                wrong = source.copy()
            wrong.putpixel((51, 55), (255, 0, 0, 255))
            wrong.save(self.folder / "segment.png")
            with self.assertRaisesRegex(ValueError, "pixels differ"):
                verify(self.folder, self.ref, 2, up=up)
            self.log.write_text(log.replace("40 0 5", "40 0 6"))
            with self.assertRaisesRegex(ValueError, "invalid trim"):
                verify(self.folder, self.ref, 2, up=up)

    def test_position_coverage(self):
        good = self.log.read_text()
        for count in (1, -1):
            self.log.write_text(good.replace("QJsonObject(", "Changed(", count))
            with self.assertRaisesRegex(ValueError, "missing or malformed"):
                self.check()
        self.log.write_text(good.replace('Offset": 10.0', 'Offset": 11.0'))
        with self.assertRaisesRegex(ValueError, "AX travel"):
            self.check()

    def test_step_drift_hidden_by_cumulative_rounding(self):
        # At 2x, successive cumulative errors of +0.5 and -0.5 px hide
        # a one-pixel error in the second step.
        for up in (False, True):
            self.prepare(up)
            good = self.log.read_text()
            for key in ("relativeOffset", "offset"):
                with self.subTest(up=up, key=key):
                    lines = good.splitlines()
                    samples = iter((0, 10.25, 19.75))
                    for i, line in enumerate(lines):
                        if "SCROLL_TEST_POSITION" in line:
                            prefix, payload = line.split("QJsonObject(")
                            position = json.loads(payload[:-1])
                            position[key] = next(samples) * (-1 if up else 1) + (30 if key == "offset" else 0)
                            lines[i] = f"{prefix}QJsonObject({json.dumps(position)})"
                    self.log.write_text("\n".join(lines))
                    with self.assertRaisesRegex(ValueError, f"{key} step mismatch"):
                        self.check(up)

    def test_same_size_displaced_or_different_scale(self):
        path = self.ref / "24.png.json"
        geometry = json.loads(path.read_text())
        for key, value, error in (("x", -117, "edge deltas"), ("y", 89, "edge deltas"),
                                  ("scale", 1, "reference scale")):
            with self.subTest(key=key):
                path.write_text(json.dumps({**geometry, key: value}))
                with self.assertRaisesRegex(ValueError, error):
                    self.check()

    def test_same_pixels_different_profile(self):
        path = self.ref / "12.png"
        with Image.open(path) as image:
            image.load()
            image.save(path, icc_profile=b"different")
        with self.assertRaisesRegex(ValueError, "different ICC"):
            self.check()

    def test_fraction_range_and_wrong_layer(self):
        good = self.log.read_text()
        for fractions, error in (((0, 0.25, 0.4), "range changed"), ((0, 0, 0), "fraction mismatch"),
                                 ((0, 0.25, None), "coverage changed")):
            lines = good.splitlines()
            samples = iter(fractions)
            for i, line in enumerate(lines):
                if "SCROLL_TEST_POSITION" in line:
                    fraction = next(samples)
                    if fraction is not None:
                        lines[i] = line.replace("{", '{"fraction": ' + str(fraction) + ", ")
            self.log.write_text("\n".join(lines))
            with self.assertRaisesRegex(ValueError, error):
                self.check()

    def test_one_channel_one_pixel(self):
        for name in ("desktop/0.png", "accepted-80.png", "segment.png"):
            path = self.folder / name
            with Image.open(path) as image:
                image.putpixel((63, 18), (image.getpixel((63, 18))[0], 56, 200, 255))
                image.save(path)
            with self.assertRaisesRegex(ValueError, "1 pixels differ, max channel delta 1"):
                self.check()
            self.prepare(False)


if __name__ == "__main__":
    unittest.main()
