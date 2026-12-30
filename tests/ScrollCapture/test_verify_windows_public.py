"""Offline checks for UIA evidence in automatic Windows public-page trials."""
import json
import tempfile
import unittest
from pathlib import Path

from PIL import Image

from verify_windows_public import verify_automatic, verify_full_range
from windows_acceptance import review, schedule, TECHNICAL


class FullDocument(unittest.TestCase):
    def test_every_frame_matches_absolute_range(self):
        rows = [60, 75, 90]
        samples = [dict(contentHeight=60, viewportRatio=2/3, offset=offset,
                        fraction=offset / 20, atTop=offset == 0, atBottom=offset == 20)
                   for offset in (0, 10, 20)]
        verify_full_range(samples, rows, 150)
        with self.assertRaisesRegex(ValueError, "incomplete"):
            verify_full_range(samples[:-1], rows, 150)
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

    GOOD = """SCROLL_TEST_NATIVE QRect(0,20 64x60)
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

    def test_interior_control_needs_independent_coverage(self):
        log = self.GOOD + (
            "\nSCROLL_TEST_OVERLAY 28 26 8 6\nSCROLL_TEST_GEOMETRY 0 0 0\n"
            "SCROLL_TEST_INPUT 1 10\nSCROLL_TEST_MOVE 1 10\nSCROLL_TEST_SETTLE 900 1060\n"
            "SCROLL_TEST_INPUT 2 5\nSCROLL_TEST_MOVE 2 5\nSCROLL_TEST_GEOMETRY 15 0 0\n"
            "SCROLL_TEST_INPUT 3 15\nSCROLL_TEST_MOVE 3 15\nSCROLL_TEST_GEOMETRY 30 0 0\n")
        for path in self.folder.rglob("*.png"):
            if path.name == "segment.png":
                continue
            with Image.open(path) as source:
                frame = source.copy()
            top = frame.height - 60 + 26
            frame.paste((255, 0, 0), (28, top, 36, top + 6))
            frame.save(path)
        self.check(log)
        with self.assertRaisesRegex(ValueError, "coverage"):
            self.check(log.replace("28 26 8 6", "28 10 8 36"))
        with Image.open(self.folder / "segment.png") as source:
            wrong = source.copy()
        wrong.putpixel((30, 27), (255, 0, 0))
        wrong.save(self.folder / "segment.png")
        with self.assertRaisesRegex(ValueError, "differs"):
            self.check(log)

    def test_wheel_past_article_with_footer(self):
        # The reference moves 20 + 20, while UIA moves 15 + 15.
        footer = Image.new("RGB", (64, 5), "red")
        for path in self.folder.glob("*.png"):
            with Image.open(path) as image:
                frame = image.copy()
            frame.paste(footer, (0, frame.height - 5))
            frame.save(path)
        for name, offset in (("start", 0), ("wheel0", 20), ("wheel1", 40)):
            desktop = Image.new("RGB", (2560, 80))
            for y in range(55):
                desktop.paste((y + offset, 55, 200), (0, y + 20, 64, y + 21))
            desktop.paste(footer, (0, 75))
            desktop.save(self.ref / f"{name}.png")
        (self.folder / "log").write_text(self.GOOD)

        def verify():
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), body_bottom=111,
                             wheel_shift=20, scale=150, window_height=80, footer=5)
        verify()
        desktop.putpixel((0, 64), (1, 1, 1))  # last visible body row
        desktop.save(self.ref / "wheel1.png")
        with self.assertRaisesRegex(ValueError, "differs"):
            verify()

    def test_trimmed_article(self):
        for row in (75, 90):
            (self.folder / f"accepted-{row}.png").rename(self.folder / f"accepted-{row-5}.png")
        with Image.open(self.folder / "segment.png") as image:
            trimmed = image.crop((0, 0, 64, 85))
        trimmed.save(self.folder / "segment.png")
        for path in self.folder.rglob("*.png"):
            if path.name == "segment.png":
                continue
            with Image.open(path) as source:
                frame = source.copy()
            frame.paste((255, 0, 0), (50, frame.height - 5, 60, frame.height))
            frame.save(path)
        log = self.GOOD.replace("ROWS 75", "ROWS 70").replace("ROWS 90", "ROWS 85").replace("64, 90", "64, 85")
        log += ("\nSCROLL_TEST_GEOMETRY 0 0 0\nSCROLL_TEST_GEOMETRY 15 0 5\nSCROLL_TEST_GEOMETRY 30 0 5\n"
                "SCROLL_TEST_INPUT 1 15\nSCROLL_TEST_MOVE 1 15\nSCROLL_TEST_INPUT 2 15\nSCROLL_TEST_MOVE 2 15\n")
        self.check(log)
        with self.assertRaises(ValueError):
            self.check(log.replace("30 0 5", "29 0 4"))

        def at_limit(marker, limit):
            (self.folder / "log").write_text(log + 'SCROLL_TEST_NOTICE "Capture limit reached."\n' + marker)
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), step_limit=limit,
                             wheel_shift=15, scale=150, work_area=(2560, 80))
        at_limit("SCROLL_TEST_PAIR_LIMIT", 3)
        with self.assertRaisesRegex(ValueError, "unexpected early stop"):
            at_limit("", 3)
        with self.assertRaisesRegex(ValueError, "unexpected early stop"):
            at_limit("SCROLL_TEST_PAIR_LIMIT", 4)
        trimmed.putpixel((51, 55), (255, 0, 0))
        trimmed.save(self.folder / "segment.png")
        with self.assertRaisesRegex(ValueError, "differs"):
            self.check(log)

    def test_complete_document_requires_both_wheel_endpoints(self):
        log = self.GOOD.replace("Stopped early", "Full scroll range verified")
        for offset, old in ((0, "0"), (10, "0.25"), (20, "0.5")):
            sample = dict(offset=offset, fraction=offset / 20, contentHeight=60,
                          viewportRatio=2 / 3, atTop=offset == 0, atBottom=offset == 20)
            marker = f'SCROLL_TEST_POSITION QJsonObject({{"offset":{offset},"fraction":{old}'
            line = next(line for line in log.splitlines() if line.startswith(marker))
            log = log.replace(line, f"SCROLL_TEST_POSITION QJsonObject({json.dumps(sample)})")
        (self.folder / "log").write_text(log)
        end = (self.ref / "wheel1.png").read_bytes()
        (self.ref / "wheel2.png").write_bytes(end)
        (self.ref / "end.png").write_bytes(end)
        options = dict(work_area=(2560, 80), full=True, wheel_shift=15)
        verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **options)
        (self.ref / "end.png").write_bytes((self.ref / "wheel0.png").read_bytes())
        with self.assertRaisesRegex(ValueError, "unconfirmed document endpoint"):
            verify_automatic(self.folder, self.ref, (0, 20, 64, 80), **options)

    def test_article_score_requires_independent_extent(self):
        row = next(r for r in schedule("candidate") if r["scope"] == "article" and r["scale_percent"] == "150")
        run = dict(revision=row["revision"], attempt_id=self.folder.name, scale="150",
                   browser_name=row["browser"], url=row["url"], sha256="a" * 64,
                   status="needs_review", exit_code=0)
        data = dict(revision=row["revision"], attempt_id=self.folder.name, first_id=row["attempt_id"],
                    errors=[], technical=dict.fromkeys(TECHNICAL, True), result="article",
                    independent_extent=True, verification=dict(bounds=[0, 20, 64, 80],
                    wheel_shift=15, work_area=[2560, 80], body_bottom=110))
        (self.folder / "log").write_text(self.GOOD)
        (self.folder / "run.json").write_text(json.dumps(run))
        self.ref.rename(self.folder / "reference")
        path = self.folder / "review.json"
        path.write_text(json.dumps(data))
        self.assertEqual(review(self.folder, row, set()), ("article", "passed", set()))
        for gate in TECHNICAL:
            for value, expected in ((False, ("failed", "failed")), (None, ("unverified", "unknown"))):
                with self.subTest(gate=gate, value=value):
                    path.write_text(json.dumps(data | {"technical": data["technical"] | {gate: value}}))
                    self.assertEqual(review(self.folder, row, set())[:2], expected)
        data["verification"]["body_bottom"] += 1
        path.write_text(json.dumps(data))
        with self.assertRaisesRegex(ValueError, "missing or extra article rows"):
            review(self.folder, row, set())

    def test_partial_capture_requires_every_position(self):
        good = self.GOOD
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
            ("wrong scale", good.replace(") 1.5", ") 1.25"), "geometry or scale"),
            ("premature endpoint", good.replace('"fraction":0.25', '"fraction":0.25,"atBottom":true'),
             "inconsistent UIA endpoint"),
            ("mixed attempts", good + good, "incomplete application run"),
            ("failed suite", good.replace("0 failed", "10 failed"), "incomplete application run"),
            ("missing edge", good.replace("64x60", "63x60"), "native crop"),
            ("none", "\n".join(line for line in good.splitlines() if line not in positions), "missing UIA samples"),
            ("one missing", good.replace(positions[1], ""), "missing UIA samples"),
            ("format changed", good.replace("QJsonObject", "Changed"), "missing UIA samples"),
            ("wrong travel", good.replace('"offset":10', '"offset":9'), "unexpected position"),
            ("stale fraction", good.replace("0.25", "0"), "unexpected position"),
        ):
            with self.subTest(case=case), self.assertRaisesRegex(ValueError, error):
                self.check(log)

        for edge in ("bottom", "Edge top"):
            with self.subTest(edge=edge), self.assertRaisesRegex(ValueError, "unobstructed"):
                (self.folder / "log").write_text(good + f"SCROLL_TEST_CLIPPED {edge}\n")
                verify_automatic(self.folder, self.ref, (0, 20, 64, 80), full=True,
                                 work_area=(2560, 80), wheel_shift=15)
        seam = self.folder / "accepted-75.png"
        original = seam.read_bytes()
        with Image.open(seam) as image:
            changed = image.copy()
        changed.putpixel((0, 45), (0, 0, 0))
        changed.save(seam)
        with self.assertRaisesRegex(ValueError, "accepted-75 at 15 differs"):
            self.check(good)
        seam.write_bytes(original)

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
