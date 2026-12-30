"""Offline cases for the macOS matrix runner's accounting and frame check."""
import json
import tempfile
import unittest
from pathlib import Path

from PIL import Image

import mac_matrix
from mac_matrix import check, parse_log, plan, summarize

WIDTH, VIEW, STEP, TOTAL = 64, 60, 20, 140
SITES = [{"id": "00", "site": "RFC 1149", "scope": "document", "url": "https://example.invalid/a"},
         {"id": "01", "site": "Wikipedia", "scope": "article", "url": "https://example.invalid/b"}]


def document():
    # Every row and every band differs, so only a real repeat matches.
    doc = Image.new("RGBA", (WIDTH, TOTAL))
    doc.putdata([((x * 7 + y * 13) % 256, (x + y * 5) % 256, y, 255) for y in range(TOTAL) for x in range(WIDTH)])
    return doc


class Runs(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.out = Path(temp.name)

    def save(self, folder, segment, frames, extra=()):
        folder.mkdir(parents=True, exist_ok=True)
        lines = ["SCROLL_TEST_TARGET QRect(100,80 32x30)", *extra]
        for index, frame in enumerate(frames):
            rows = VIEW + index * STEP
            frame.save(folder / f"accepted-{rows}.png")
            if index:
                lines.append(f"SCROLL_TEST_SETTLE {100 + index} {300 + index}")
            lines.append(f"SCROLL_TEST_ROWS {rows}")
        segment.save(folder / "segment.png")
        lines += ['SCROLL_TEST_COVERAGE "Stopped early"', f"SCROLL_TEST_RESULT QSize({segment.width}, {segment.height}) 2",
                  "PASS   : tst_MainApplicationTrayMenu::scrollCaptureLive()"]
        (folder / "log").write_text("\n".join(lines))

    def frames(self, doc, count=5):
        return [doc.crop((0, i * STEP, WIDTH, i * STEP + VIEW)) for i in range(count)]

    def test_exact_frames_in_both_directions(self):
        doc = document()
        frames = self.frames(doc)
        for frame in frames:
            # Masked corners of an accepted frame are not differences.
            frame.paste((0, 0, 0, 0), (0, VIEW - 4, 4, VIEW))
        self.save(self.out, doc, frames)
        self.assertEqual(check(self.out)["state"], "exact")
        flipped = [doc.crop((0, TOTAL - VIEW - i * STEP, WIDTH, TOTAL - i * STEP))
                   .transpose(Image.Transpose.FLIP_TOP_BOTTOM) for i in range(5)]
        self.save(self.out, doc, flipped)
        self.assertEqual(check(self.out, up=True)["state"], "exact")
        self.assertEqual(check(self.out)["state"], "bands")

    def test_fixed_header_is_reported_as_a_band(self):
        doc = document()
        frames = self.frames(doc)
        for frame in frames[1:]:
            frame.paste((255, 255, 255, 255), (0, 0, WIDTH, 8))
        self.save(self.out, doc, frames)
        result = check(self.out)
        self.assertEqual((result["state"], result["head"], result["foot"], result["repeats"]), ("bands", 8, 0, []))

    def test_footer_joined_as_content_is_reported(self):
        # A fixed footer that the capture mistook for content lands once per step.
        doc = document()
        mac_matrix.REPEAT_ROWS, old = 6, mac_matrix.REPEAT_ROWS
        self.addCleanup(setattr, mac_matrix, "REPEAT_ROWS", old)
        footer = document().crop((0, 0, WIDTH, 8)).transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        wrong = doc.copy()
        for bottom in range(VIEW, TOTAL + 1, STEP):
            wrong.paste(footer, (0, bottom - 8))
        frames = [wrong.crop((0, i * STEP, WIDTH, i * STEP + VIEW)) for i in range(5)]
        self.save(self.out, wrong, frames)
        repeats = check(self.out)["repeats"]
        self.assertTrue(repeats)
        self.assertTrue(all(run["rows"] == 8 and run["step"] == STEP for run in repeats))
        # Blank rows repeat at every distance and are not evidence.
        blank = Image.new("RGBA", (WIDTH, TOTAL), (255, 255, 255, 255))
        self.save(self.out, blank, self.frames(blank))
        self.assertEqual(check(self.out)["repeats"], [])

    def test_changed_evidence_is_rejected(self):
        doc = document()
        self.save(self.out, doc.crop((0, 0, WIDTH, TOTAL - 1)), self.frames(doc))
        with self.assertRaisesRegex(ValueError, "segment height"):
            check(self.out)
        (self.out / "log").write_text("FAIL!  : tst_MainApplicationTrayMenu::scrollCaptureLive() "
                                      "'scroll->status() != \"failed\"' returned FALSE. (No scrollable area found.)")
        with self.assertRaisesRegex(ValueError, "no image"):
            check(self.out)

    def test_two_inputs_one_trimmed_join(self):
        log = """SCROLL_TEST_ROWS 480
SCROLL_TEST_GEOMETRY 0 0 0
SCROLL_TEST_INPUT 1 60
SCROLL_TEST_MOVE 1 60
SCROLL_TEST_SETTLE 900 1060
SCROLL_TEST_INPUT 2 80
SCROLL_TEST_MOVE 2 60
SCROLL_TEST_SETTLE 120 280
SCROLL_TEST_ROWS 578
SCROLL_TEST_GEOMETRY 120 0 22"""
        state = parse_log(log)
        self.assertEqual(state["offsets"], [0, 120])
        self.assertEqual(state["steps"], [60, 60])
        self.assertEqual(state["inputs"], 2)
        self.assertEqual(state["joins"], 1)
        unfinished = log + "\nSCROLL_TEST_INPUT 3 80"
        self.assertEqual(parse_log(unfinished)["inputs"], 3)
        for invalid in (log.replace("INPUT 1 60", "INPUT 1 30"),
                        unfinished + "\nSCROLL_TEST_INPUT 4 80",
                        log.replace("MOVE 1 60", "MOVE 1 59"),
                        log.replace("GEOMETRY 120", "GEOMETRY invalid"),
                        log.replace("INPUT 2", "INPUT 3")):
            with self.assertRaises(ValueError):
                parse_log(invalid)

    def test_input_timing_and_missing_evidence(self):
        geometry = "SCROLL_TEST_ROWS 60\nSCROLL_TEST_GEOMETRY 0 0 0\nSCROLL_TEST_ROWS 75\nSCROLL_TEST_GEOMETRY 20 0 5\n"
        with self.assertRaises(ValueError):
            parse_log(geometry)
        observations = ("SCROLL_TEST_INPUT 1 10\nSCROLL_TEST_MOVE 1 10\nSCROLL_TEST_SETTLE 900 1060\n"
                        "SCROLL_TEST_INPUT 2 10\nSCROLL_TEST_MOVE 2 10\nSCROLL_TEST_SETTLE 120 280\n")
        timed = parse_log(geometry + observations)
        self.assertEqual((timed["stable_p95"], timed["confirmed_p95"]), (900, 1060))
        with self.assertRaises(ValueError):
            parse_log(geometry + observations.replace("SCROLL_TEST_SETTLE 900 1060", ""))

    def test_incomplete_motion_keeps_image(self):
        browser, site, folder, trial, attempt = plan(SITES[:1], ["chrome"], 1, self.out)[0]
        self.save(folder, document(), self.frames(document()), ["SCROLL_TEST_GEOMETRY 0 0 0"])
        (folder / "run.json").write_text(json.dumps(
            {"browser": browser, "id": site["id"], "site": site["site"], "trial": trial, "attempt": attempt}))
        row = mac_matrix.read_run(folder, frames=True)
        self.assertEqual(row["outcome"], "image")
        self.assertIn("incomplete evidence", row["check"])
        totals = summarize(self.out)["chrome"]
        self.assertEqual((totals["no image"], totals["unreviewed images"]), (0, 1))

    def test_trimmed_frames(self):
        doc = document()
        frames = self.frames(doc, 2)
        for frame in frames:
            frame.paste((255, 0, 0, 255), (50, 55, 60, 60))
        self.save(self.out, doc.crop((0, 0, WIDTH, 75)), frames)
        (self.out / "accepted-80.png").rename(self.out / "accepted-75.png")
        path = self.out / "log"
        path.write_text(path.read_text().replace("ROWS 80", "ROWS 75")
                        + "\nSCROLL_TEST_GEOMETRY 0 0 0\nSCROLL_TEST_INPUT 1 20\n"
                        "SCROLL_TEST_MOVE 1 20\nSCROLL_TEST_GEOMETRY 20 0 5\n")
        self.assertEqual(check(self.out)["state"], "exact")

    def test_log_states(self):
        log = parse_log('SCROLL_TEST_ROWS 60\nSCROLL_TEST_NOTICE "Stopped early. Capture limit reached."')
        self.assertEqual((log["outcome"], log["harness"], log["joins"]), ("no image", "fail", 0))
        self.assertEqual(log["notice"], "Stopped early. Capture limit reached.")
        self.assertIsNone(log["spots"])
        self.assertEqual(parse_log("SCROLL_TEST_SPOTS 2")["spots"], 2)
        failed = parse_log("FAIL!  : tst_MainApplicationTrayMenu::scrollCaptureLive() "
                           "'x' returned FALSE. (The area is obstructed.)\n   Loc: [file(1)]")
        self.assertEqual(failed["notice"], "The area is obstructed.")
        steps = "\n".join(f"SCROLL_TEST_ROWS {60 + 20 * i}\nSCROLL_TEST_SETTLE {100 + i} 400" for i in range(13))
        timed = parse_log(steps)
        self.assertEqual((timed["step_sd"], timed["stable_p95"], timed["confirmed_p95"]), (0.0, 112, 400))

    def test_first_attempts_keep_their_denominator(self):
        doc = document()
        jobs = plan(SITES, ["chrome", "safari"], 3, self.out)
        self.assertEqual(len(jobs), 12)
        self.assertEqual(len({job[2] for job in jobs}), 12)
        with self.assertRaisesRegex(ValueError, "no first attempt"):
            plan(SITES, ["chrome"], 1, self.out, retry=True)
        verdicts = {("00", 1): "complete", ("00", 2): "complete", ("00", 3): "partial",
                    ("01", 1): "wrong-image", ("01", 2): "", ("01", 3): None}
        for browser, site, folder, trial, attempt in plan(SITES, ["chrome"], 3, self.out):
            verdict = verdicts[site["id"], trial]
            if verdict is None:
                folder.mkdir(parents=True)
                (folder / "log").write_text("FAIL!  : x::scrollCaptureLive() 'y' returned FALSE. (No scrollable area found.)")
            else:
                self.save(folder, doc, self.frames(doc))
                if verdict:
                    (folder / "verdict.txt").write_text(verdict + "\n")
            (folder / "run.json").write_text(json.dumps(
                {"browser": browser, "id": site["id"], "site": site["site"], "scope": site["scope"],
                 "trial": trial, "attempt": attempt, "revision": "abc", "scale": 2}))
        # A retry that succeeds is listed but never replaces the first attempt.
        retry = plan(SITES[1:], ["chrome"], 3, self.out, retry=True)[2]
        self.assertEqual((retry[2].name, retry[4]), ("3.retry1", "retry 1"))
        self.save(retry[2], doc, self.frames(doc))
        (retry[2] / "verdict.txt").write_text("article")
        (retry[2] / "run.json").write_text(json.dumps(
            {"browser": "chrome", "id": "01", "site": "Wikipedia", "scope": "article", "trial": 3, "attempt": retry[4]}))
        self.assertEqual(plan(SITES[1:], ["chrome"], 3, self.out, retry=True)[2][2].name, "3.retry2")
        table = self.out / "runs.csv"
        chrome = summarize(self.out, table, frames=True)["chrome"]
        self.assertEqual(chrome, {"first attempts": 6, "sites": 2, "usable": 2, "weighted usable rate": 1 / 3,
                                  "partial": 1, "wrong": 1, "unreviewed images": 1, "no image": 1, "retries": 1})
        lines = table.read_text().splitlines()
        self.assertEqual(len(lines), 8)
        self.assertIn("No scrollable area found.", lines[6])
        self.assertIn("exact", lines[1])
        (self.out / "chrome/00-RFC-1149/1/verdict.txt").write_text("fine")
        with self.assertRaisesRegex(ValueError, "unknown verdict"):
            summarize(self.out)

    def test_truncated_geometry_keeps_first_attempt(self):
        browser, site, folder, trial, attempt = plan(SITES[:1], ["chrome"], 1, self.out)[0]
        folder.mkdir(parents=True)
        (folder / "run.json").write_text(json.dumps(
            {"browser": browser, "id": site["id"], "site": site["site"],
             "trial": trial, "attempt": attempt, "exit": "timeout"}))
        (folder / "log").write_text("SCROLL_TEST_ROWS 480\nSCROLL_TEST_GEOMETRY 0 0 0\n"
                                    "SCROLL_TEST_INPUT 1 60\nSCROLL_TEST_ROWS 540\n")
        row = mac_matrix.read_run(folder, frames=True)
        self.assertEqual(row["harness"], "fail")
        self.assertIn("incomplete evidence", row["check"])
        self.assertEqual(summarize(self.out)["chrome"]["first attempts"], 1)
        self.assertTrue((folder / "run.json").exists())

    def test_trial_survives_failures_after_the_harness(self):
        calls = {"evaluate": 0}

        class Chrome:
            pid = 4242

            def terminate(self):
                pass

            def wait(self, timeout):
                raise mac_matrix.subprocess.TimeoutExpired("chrome", timeout)

        def run(command, **options):
            if "scrollCaptureLive" in command:
                raise mac_matrix.subprocess.TimeoutExpired(command, options["timeout"])
            return mac_matrix.subprocess.CompletedProcess(command, 0)

        def evaluate(port, expression):
            calls["evaluate"] += 1
            if calls["evaluate"] > 1:
                raise ConnectionRefusedError("debugger gone")
            return "complete"

        patches = {"evaluate": evaluate, "SETTLE_S": 0}
        for name, value in patches.items():
            self.addCleanup(setattr, mac_matrix, name, getattr(mac_matrix, name))
            setattr(mac_matrix, name, value)
        for name, value in {"run": run, "Popen": lambda *a, **k: Chrome()}.items():
            self.addCleanup(setattr, mac_matrix.subprocess, name, getattr(mac_matrix.subprocess, name))
            setattr(mac_matrix.subprocess, name, value)
        self.addCleanup(setattr, mac_matrix.time, "sleep", mac_matrix.time.sleep)
        mac_matrix.time.sleep = lambda seconds: None
        browser, site, folder, trial, attempt = plan(SITES[:1], ["chrome"], 1, self.out)[0]
        record = mac_matrix.run_trial(browser, site, folder, "tool", {"trial": trial, "attempt": attempt})
        self.assertEqual((record["exit"], record["page_error"]), ("timeout", "debugger gone"))
        self.assertIn("cleanup_error", record)
        chrome = summarize(self.out)["chrome"]
        self.assertEqual((chrome["first attempts"], chrome["no image"]), (1, 1))
        # A failure before the harness is no result. It is kept aside and the trial stays open.
        early = self.out / "chrome" / "01-Wikipedia" / "1"
        early.mkdir(parents=True)
        (early / "setup-error.txt").write_text("page did not finish loading")
        mac_matrix.set_aside(early, "setup")
        early.mkdir()
        mac_matrix.set_aside(early, "setup")
        self.assertEqual(sorted(path.name for path in early.parent.iterdir()), ["1.setup1", "1.setup2"])
        self.assertEqual(summarize(self.out)["chrome"]["first attempts"], 1)


if __name__ == "__main__":
    unittest.main()
