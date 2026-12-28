"""Offline checks for UIA evidence in automatic Windows public-page trials."""
import tempfile
import unittest
from pathlib import Path

from PIL import Image

from verify_windows_public import verify_automatic, verify_full_range


class FullDocument(unittest.TestCase):
    def test_every_frame_matches_absolute_range(self):
        rows = [60, 75, 90]
        samples = [dict(contentHeight=60, viewportRatio=2/3, offset=offset,
                        fraction=offset / 20, atTop=offset == 0, atBottom=offset == 20)
                   for offset in (0, 10, 20)]
        verify_full_range(samples, rows, 150)
        for case, index, change, error in (
            ("missing row", 0, dict(contentHeight=61), "wrong document"),
            ("cropped viewport", 0, dict(viewportRatio=0.7), "viewport height"),
            ("temporary reflow", 1, dict(contentHeight=61), "changed UIA"),
            ("changed viewport", 1, dict(viewportRatio=0.7), "changed UIA"),
            ("missing top", 0, dict(atTop=False), "endpoint"),
            ("premature bottom", 1, dict(atBottom=True), "endpoint"),
            ("missing bottom", 2, dict(atBottom=False), "endpoint"),
            ("fraction disagrees", 1, dict(fraction=0.4), "absolute UIA"),
            ("accumulated drift", 2, dict(offset=20.6), "absolute UIA"),
        ):
            trial = samples.copy()
            trial[index] = samples[index] | change
            with self.subTest(case=case), self.assertRaisesRegex(ValueError, error):
                verify_full_range(trial, rows, 150)


class AutomaticArticle(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.ref = self.folder / "desktop"
        self.ref.mkdir()

        # At 150%, two 10 DIP steps cover 30 rows and leave one unreachable.
        article = Image.new("RGB", (64, 91))
        for y in range(article.height):
            article.paste((y, 55, 200), (0, y, 64, y + 1))
        article.crop((0, 0, 64, 90)).save(self.folder / "segment.png")
        for y, reference in ((0, "start"), (15, "wheel0"), (30, "wheel1")):
            frame = article.crop((0, y, 64, y + 60))
            frame.save(self.folder / f"accepted-{y + 60}.png")
            desktop = Image.new("RGB", (2560, 80))
            desktop.paste(frame, (0, 20))
            if y == 0 or y == 30:
                desktop.save(self.folder / ("start.png" if y == 0 else "end.png"))
            desktop.save(self.ref / f"{reference}.png")

    def check(self, log):
        (self.folder / "log").write_text(log)
        verify_automatic(self.folder, self.ref, (0, 20, 64, 80), body_bottom=111,
                         wheel_shift=15, scale=150, window_height=80)

    def test_partial_capture_requires_every_position(self):
        good = """SCROLL_TEST_NATIVE QRect(0,20 64x60)
SCROLL_TEST_ROWS 60
SCROLL_TEST_POSITION QJsonObject({"offset":0,"fraction":0})
SCROLL_TEST_SETTLE 120 300
SCROLL_TEST_ROWS 75
SCROLL_TEST_POSITION QJsonObject({"offset":10,"fraction":0.25})
SCROLL_TEST_SETTLE 120 300
SCROLL_TEST_ROWS 90
SCROLL_TEST_POSITION QJsonObject({"offset":20,"fraction":0.5,"atBottom":false})
SCROLL_TEST_COVERAGE "Stopped early"
SCROLL_TEST_RESULT QSize(64, 90) 1.5
0 failed, 0 skipped
"""
        self.check(good)
        prefix = dict(early_finish=True, work_area=(2560, 80), wheel_shift=15, scale=150)
        verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **prefix)
        with self.assertRaisesRegex(ValueError, "early finish cannot"):
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), body_bottom=110, **prefix)
        (self.folder / "log").write_text(good.replace("Stopped early", "Full scroll range verified"))
        with self.assertRaisesRegex(ValueError, "expected early finish"):
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **prefix)
        (self.folder / "log").write_text(good)
        for bottom in (109, 110, 111):
            with self.subTest(bottom=bottom):
                options = dict(body_bottom=bottom, wheel_shift=15, scale=150,
                               window_height=80, exact_bottom=True)
                if bottom == 110:
                    verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **options)
                else:
                    with self.assertRaisesRegex(ValueError, "missing or extra article rows"):
                        verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **options)
        verify_automatic(self.folder, self.ref, (0, 20, 64, 80), body_bottom=111,
                         wheel_shift=15, scale=150, work_area=(2560, 80))
        with self.assertRaises(ValueError):
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), body_bottom=111,
                             wheel_shift=15, scale=150, work_area=(1920, 80))
        positions = [line for line in good.splitlines() if "SCROLL_TEST_POSITION" in line]
        for case, log, error in (
            ("wrong column", good.replace("QRect(0,", "QRect(1,"), "native crop"),
            ("missing edge", good.replace("64x60", "63x60"), "native crop"),
            ("none", "\n".join(line for line in good.splitlines() if line not in positions), "missing UIA samples"),
            ("one missing", good.replace(positions[1], ""), "missing UIA samples"),
            ("format changed", good.replace("QJsonObject", "Changed"), "missing UIA samples"),
            ("wrong travel", good.replace('"offset":10', '"offset":9'), "unexpected position"),
            ("stale fraction", good.replace("0.25", "0"), "unexpected position"),
        ):
            with self.subTest(case=case), self.assertRaisesRegex(ValueError, error):
                self.check(log)

        # Change only the last pixel of the independent final line. The
        # segment and all accepted application frames still match each other.
        path = self.ref / "wheel1.png"
        with Image.open(path) as frame:
            changed = frame.copy()
        changed.putpixel((63, 79), (0, 0, 0))
        changed.save(path)
        with self.assertRaisesRegex(ValueError, "wheel1 at 30 differs"):
            self.check(good)


if __name__ == "__main__":
    unittest.main()
