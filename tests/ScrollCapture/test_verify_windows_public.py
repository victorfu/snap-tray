"""Offline checks for UIA evidence in automatic Windows public-page trials."""
import tempfile
import unittest
from pathlib import Path

from PIL import Image

from verify_windows_public import verify_automatic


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
        good = """SCROLL_TEST_ROWS 60
SCROLL_TEST_POSITION QJsonObject({"offset":0,"fraction":0})
SCROLL_TEST_SETTLE 120 300
SCROLL_TEST_ROWS 75
SCROLL_TEST_POSITION QJsonObject({"offset":10,"fraction":0.25})
SCROLL_TEST_SETTLE 120 300
SCROLL_TEST_ROWS 90
SCROLL_TEST_POSITION QJsonObject({"offset":20,"fraction":0.5})
SCROLL_TEST_COVERAGE "Stopped early"
SCROLL_TEST_RESULT QSize(64, 90) 1.5
0 failed, 0 skipped
"""
        self.check(good)
        positions = [line for line in good.splitlines() if "SCROLL_TEST_POSITION" in line]
        for case, log, error in (
            ("none", "\n".join(line for line in good.splitlines() if line not in positions), "missing UIA samples"),
            ("one missing", good.replace(positions[1], ""), "missing UIA samples"),
            ("format changed", good.replace("QJsonObject", "Changed"), "missing UIA samples"),
            ("wrong travel", good.replace('"offset":10', '"offset":9'), "unexpected position"),
            ("stale fraction", good.replace("0.25", "0"), "unexpected position"),
        ):
            with self.subTest(case=case), self.assertRaisesRegex(ValueError, error):
                self.check(log)


if __name__ == "__main__":
    unittest.main()
