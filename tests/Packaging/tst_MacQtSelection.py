"""Exercise macOS SDK selection with inert build/deploy tools, on any Bash host."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
GIT_BASH = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Git/bin/bash.exe"
BASH = str(GIT_BASH) if sys.platform == "win32" and GIT_BASH.exists() else shutil.which("bash")
BUILD_ENTRIES = ("build.sh", "build-release.sh", "run-tests.sh",
                 "build-and-run.sh", "build-and-run-release.sh")


def executable(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("#!/bin/bash\n" + text, encoding="utf-8", newline="\n")
    path.chmod(0o755)


@unittest.skipUnless(BASH, "Bash is required")
class MacQtSelectionTests(unittest.TestCase):
    def run_fixture(self, version="6.12.0", missing=None, entry=None):
        with tempfile.TemporaryDirectory(prefix="snaptray mac qt ") as directory:
            root = Path(directory)
            qt = root / "selected SDK"
            tools = root / "tools"
            sdk = root / "macOS SDK"
            sdk.mkdir()
            sparkle = root / "Sparkle.framework"
            sparkle.mkdir()
            config = qt / "lib/cmake/Qt6/Qt6Config.cmake"
            config.parent.mkdir(parents=True)
            config.touch()
            executable(qt / "bin/qmake", f"printf '%s\\n' '{version}'\n")
            executable(qt / "bin/macdeployqt", 'printf "%s\\n" "$@" > "$TEST_DEPLOY_LOG"\n')
            executable(tools / "brew", 'echo "Unexpected Homebrew selection" >&2\nexit 99\n')
            executable(tools / "xcrun", 'printf "%s\\n" "$MACOS_SDK_PATH"\n')
            executable(tools / "cmake", 'if [[ "$3" == */select-ninja.cmake ]]; then echo "/tools/Ninja SDK/ninja"; exit 0; fi\n'
                       'printf "%s\\n" "$@" >> "$TEST_CMAKE_LOG"\n'
                       'if [ "$1" = "--build" ]; then mkdir -p "$TEST_APP_PATH"; fi\n')
            if missing and missing != "root":
                (qt / missing).unlink()
            env = os.environ.copy()
            env.update(QT_ROOT_DIR=qt.as_posix(), MACOS_SDK_PATH=sdk.as_posix(),
                       SPARKLE_FRAMEWORK=sparkle.as_posix(),
                       SNAPTRAY_SPARKLE_FEED_URL="https://example.invalid/appcast.xml",
                       SNAPTRAY_SPARKLE_PUBLIC_KEY="test-key", CODESIGN_IDENTITY="",
                       TEST_CMAKE_LOG=(root / "cmake.log").as_posix(),
                       TEST_DEPLOY_LOG=(root / "deploy.log").as_posix(),
                       TEST_APP_PATH=(root / "build/bin/SnapTray.app").as_posix(),
                       OSTYPE="darwin", PATH=str(tools) + os.pathsep + env["PATH"])
            env.pop("BASH_ENV", None)
            if missing == "root":
                env.pop("QT_ROOT_DIR", None)
            if entry:
                source = (ROOT / "scripts" / entry).read_text(encoding="utf-8")
                source = source.split('repair_ninja_metadata_if_needed "$BUILD_DIR"', 1)[0]
                script = root / "scripts" / entry
            else:
                source = (ROOT / "packaging/macos/package.sh").read_text(encoding="utf-8")
                # Exercise selection, CMake invocation and deployment; stop
                # before any bundle cleanup, signing, notarization or publishing.
                source = source.split('echo "Removing unused optional Qt modules..."', 1)[0]
                script = root / "packaging/macos/package.sh"
                (root / "CMakeLists.txt").write_text("project(SnapTray VERSION 1.0.0 LANGUAGES CXX)\n")
            script.parent.mkdir(parents=True)
            if entry:
                shutil.copyfile(ROOT / "scripts/configure-unix.sh", script.parent / "configure-unix.sh")
            script.write_text(source, encoding="utf-8", newline="\n")
            args = ["--dry-run"] if entry == "run-tests.sh" else []
            result = subprocess.run([BASH, str(script), *args], env=env, capture_output=True,
                                    text=True, timeout=20)
            cmake = (root / "cmake.log").read_text(encoding="utf-8") if (root / "cmake.log").exists() else ""
            deploy = (root / "deploy.log").read_text(encoding="utf-8") if (root / "deploy.log").exists() else ""
            return result, cmake, deploy, qt.as_posix()

    def test_packaging_builds_and_deploys_from_selected_sdk(self):
        result, cmake, deploy, qt = self.run_fixture()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f"-DCMAKE_PREFIX_PATH={qt}\n", cmake)
        self.assertIn(f"-DQt6_DIR:PATH={qt}/lib/cmake/Qt6\n", cmake)
        self.assertIn("-U\nQt6*_DIR\n-U\nQT_DIR\n", cmake)
        self.assertIn("SnapTray.app", deploy)

    def test_packaging_rejects_wrong_version_before_build(self):
        for version in ("6.11.2", "6.12.1"):
            with self.subTest(version=version):
                result, cmake, deploy, _ = self.run_fixture(version=version)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("requires Qt 6.12.0", result.stdout)
                self.assertEqual((cmake, deploy), ("", ""))

    def test_packaging_rejects_missing_sdk_or_tools(self):
        for missing in ("root", "bin/qmake", "bin/macdeployqt", "lib/cmake/Qt6/Qt6Config.cmake"):
            with self.subTest(missing=missing):
                result, cmake, deploy, _ = self.run_fixture(missing=missing)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Set QT_ROOT_DIR", result.stdout)
                self.assertEqual((cmake, deploy), ("", ""))

    def test_local_entries_honor_explicit_sdk_without_homebrew(self):
        for entry in BUILD_ENTRIES:
            with self.subTest(entry=entry):
                result, cmake, _, qt = self.run_fixture(entry=entry)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f"-DCMAKE_PREFIX_PATH={qt}\n", cmake)
                self.assertIn("-DCMAKE_MAKE_PROGRAM:FILEPATH=/tools/Ninja SDK/ninja\n", cmake)
                self.assertEqual("-DBUILD_TESTING=ON" in cmake.splitlines(), entry == "run-tests.sh")
                build_type = "Release" if "release" in entry else "Debug"
                self.assertIn(f"-DCMAKE_BUILD_TYPE={build_type}", cmake.splitlines())

    def test_ci_and_release_pin_the_same_sdk(self):
        for workflow in ("ci.yml", "release.yml"):
            job = (ROOT / ".github/workflows" / workflow).read_text(encoding="utf-8").split("  build-macos:", 1)[1]
            job = job.split("\n  build-", 1)[0]
            with self.subTest(workflow=workflow):
                self.assertIn("version: '6.12.0'", job)
                self.assertIn("host: 'mac'", job)
                self.assertIn("arch: 'clang_64'", job)
                self.assertIn("modules: 'qtimageformats'", job)
                self.assertNotIn("brew install qt", job)


class NinjaSelectionTests(unittest.TestCase):
    def test_select_ninja(self):
        with tempfile.TemporaryDirectory(prefix="snaptray ninja ") as directory:
            root = Path(directory).resolve()
            (root / "build.ninja").touch()

            def candidate(name, version, code=0):
                path = root / name
                if sys.platform == "win32":
                    path = path.with_suffix(".cmd")
                    path.write_text(f"@echo {version}\n@exit /b {code}\n")
                else:
                    executable(path, f"echo {version}\nexit {code}\n")
                return path.as_posix()

            current = candidate("current", "1.13.2")
            old = candidate("old", "1.9.0")
            tie = candidate("tie", "1.13.2")
            broken = candidate("broken", "1.14.0", 17)
            invalid = candidate("invalid", "unknown")
            for found, cached, expected in (
                (current, old, current),
                (old, current, current),
                (current, tie, tie),
                (current, (root / "missing").as_posix(), current),
                (broken, old, old),
                (current, invalid, current),
                (broken, invalid, None),
            ):
                with self.subTest(found=found, cached=cached):
                    (root / "CMakeCache.txt").write_text(f"CMAKE_MAKE_PROGRAM:FILEPATH={cached}\n")
                    result = subprocess.run(
                        ["cmake", f"-Dbuild_dir={root.as_posix()}", f"-Dninja_path={found}",
                         "-P", str(ROOT / "scripts/select-ninja.cmake")],
                        capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode == 0, expected is not None, result.stderr)
                    if expected:
                        self.assertEqual(Path(result.stdout.strip()), Path(expected))
                    else:
                        self.assertEqual(result.stdout.strip(), "")
                    if found == broken:
                        self.assertIn(broken, result.stderr)
                        self.assertIn("17", result.stderr)
                    if cached == invalid:
                        self.assertIn(invalid, result.stderr)


if __name__ == "__main__":
    unittest.main()
