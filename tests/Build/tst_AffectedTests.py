"""Exercise the module selector against an isolated Git checkout."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CMAKE = sys.argv.pop(1) if len(sys.argv) > 1 else "cmake"


class AffectedTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name) / "test repo"
        self.scripts = self.repo / "scripts"
        self.scripts.mkdir(parents=True)
        for script in ("run-modules.cmake", "affected-tests.cmake"):
            shutil.copy(ROOT / "scripts" / script, self.scripts)
        self.build = Path(temp.name) / "build"
        self.build.mkdir()
        modules = ("Docs", "PinWindow", "Qml", "Utils", "CLI")
        (self.build / "CTestTestfile.cmake").write_text("".join(
            f'add_test({module}_Smoke "{Path(CMAKE).as_posix()}" -E true)\n'
            for module in modules))
        self.git("init", "-q")
        self.write("tests/Utils/original.cpp")
        self.write("README.md")
        self.git("add", ".")
        self.git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid",
                 "commit", "--no-gpg-sign", "-qm", "fixture")

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.repo, check=True)

    def write(self, path, content="fixture"):
        file = self.repo / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text(content)

    def preview(self, success=True):
        result = subprocess.run(
            [CMAKE, f"-DBUILD_DIR={self.build}", "-P", "scripts/run-modules.cmake",
             "--", "--affected", "--dry-run"], cwd=self.repo, text=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode == 0, success, result.stdout)
        return result.stdout

    def test_combines_staged_unstaged_and_untracked(self):
        self.write("tests/Utils/original.cpp", "edit")
        self.git("add", "tests")
        self.write("README.md", "edit")
        self.write("src/pinwindow/new.cpp")
        self.assertIn("Selected modules: Docs;PinWindow;Qml;Utils", self.preview())

    def test_rename_keeps_both_owners(self):
        (self.repo / "tests/CLI").mkdir()
        self.git("mv", "tests/Utils/original.cpp", "tests/CLI/new.cpp")
        self.assertIn("Selected modules: CLI;Utils", self.preview())

    def test_unknown_paths_and_unavailable_modules_require_full_suite(self):
        self.write("README.md", "edit")
        self.write("tests/Unavailable/new.cpp")
        self.assertIn("Module unavailable", self.preview())
        self.write("CMakeLists.txt")
        self.assertIn("Full suite selected", self.preview())

    def test_clean_checkout_does_not_claim_success(self):
        self.assertIn("No local changes", self.preview(success=False))


if __name__ == "__main__":
    unittest.main()
