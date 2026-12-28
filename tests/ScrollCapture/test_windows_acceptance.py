"""Offline checks for the Windows first-attempt denominator and safety gates."""
import csv
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from windows_acceptance import CONTROLS, TECHNICAL, report, schedule


class Acceptance(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.rows = list(schedule("test"))
        self.write_plan()
        self.first = self.root / self.rows[0]["attempt_id"]

    def write_plan(self):
        with (self.root / "windows-matrix.csv").open("w", newline="") as output:
            writer = csv.DictWriter(output, fieldnames=self.rows[0])
            writer.writeheader()
            writer.writerows(self.rows)

    def record(self, folder, result, errors=()):
        folder.mkdir()
        (folder / "log").write_text("trial")
        run = dict(revision="test", attempt_id=folder.name, url=self.rows[0]["url"],
                   scale="125", browser_name="Chrome", sha256="a" * 64, status="needs_review", exit_code=0)
        (folder / "run.json").write_text(json.dumps(run))
        first = folder.parent if folder.name.startswith("retry-") else folder
        review = dict(revision="test", attempt_id=folder.name, first_id=first.name, result=result, errors=errors,
                      technical=dict.fromkeys(TECHNICAL, None))
        (folder / "review.json").write_text(json.dumps(review))

    def test_plan_and_retry(self):
        summary = report(self.root)
        self.assertEqual(summary["planned"], 360)
        self.assertIsNone(summary["first_rate"])
        self.assertEqual(summary["unknown"], 1)
        self.record(self.first, "timeout")
        self.record(self.first / "retry-1", "partial", ["wrong_target"])
        summary = report(self.root)
        self.assertEqual(summary["executed"], 1)
        self.assertEqual(summary["first_rate"], 0)
        self.assertEqual(summary["retries"], {"partial": 1})
        self.assertEqual(summary["errors"], {"wrong_target": 1})
        self.rows[-1] = self.rows[0]
        self.write_plan()
        with self.assertRaisesRegex(ValueError, "duplicate"):
            report(self.root)

    def test_retry_cannot_mix_candidates(self):
        self.record(self.first, "timeout")
        retry = self.first / "retry-1"
        self.record(retry, "partial")
        path = retry / "run.json"
        run = json.loads(path.read_text())
        path.write_text(json.dumps(run | {"sha256": "b" * 64}))
        self.assertIn("candidate", report(self.root)["unverified"])
        path.write_text(json.dumps(run | {"sha256": ""}))
        self.assertIn(f"{self.first.name}/retry-1", {
            Path(key).as_posix() for key in report(self.root)["unverified"]
        })

    def test_bad_evidence_remains_in_denominator(self):
        self.record(self.first, "complete")
        self.record(self.root / self.rows[1]["attempt_id"], "article")
        summary = report(self.root)
        self.assertEqual(summary["executed"], 2)
        self.assertEqual(summary["usable"], 0)
        self.assertEqual(len(summary["unverified"]), 2)

    @patch("windows_acceptance.review")
    def test_threshold_and_controls(self, review):
        for row in self.rows:
            (self.root / row["attempt_id"]).mkdir()
        def run(count, faults=()):
            review.side_effect = ([("article", "passed", faults)] * count
                                  + [("failed", "failed", ())] * (360 - count))
            return report(self.root)
        self.assertFalse(run(360)["beta_eligible"])
        (self.root / "controls.json").write_text(json.dumps(dict(revision="test", **dict.fromkeys(CONTROLS, True))))
        self.assertFalse(run(323)["beta_eligible"])
        summary = run(324)
        self.assertTrue(summary["beta_eligible"])
        self.assertEqual(summary["coverage"], 0.9)
        self.assertEqual(summary["groups"]["Edge-150"], {"executed": 60, "usable": 24})
        self.assertFalse(run(360, ["crash"])["beta_eligible"])
        review.side_effect = [("complete", "passed", ())] * 359 + [("partial", "unknown", ())]
        incomplete = report(self.root)
        self.assertEqual(incomplete["usable"], 359)
        self.assertFalse(incomplete["beta_eligible"])
        self.assertIn(self.rows[-1]["attempt_id"], incomplete["unverified"])


if __name__ == "__main__":
    unittest.main()
