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
    def run_fixture(self, version="6.12.0", missing=None, entry=None, *, cache=None, jobs=None,
                    empty_selection=False, build_all=False, platform="darwin"):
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
            executable(tools / "cmake", r'''
if [[ "$*" == *select-ninja.cmake* ]]; then
    [[ "$1" == "-Dbuild_dir=$PWD/$TEST_BUILD" && "$2" == -Dprint_ninja_path=ON && "$3" == -P ]] || exit 91
    echo "$TEST_NINJA"
    exit 0
fi
printf "%s\n" "$@" >> "$TEST_CMAKE_LOG"
if [[ "$1" == "--build" ]]; then
    mkdir -p "$TEST_APP_PATH"
elif [[ -n "$TEST_BUILD" ]]; then
    mkdir -p "$TEST_BUILD"
    for arg in "$@"; do
        if [[ "$arg" == -DCMAKE_MAKE_PROGRAM:* ]]; then
            echo "${arg#-D}" > "$TEST_BUILD/CMakeCache.txt"
        fi
    done
    touch "$TEST_BUILD/build.ninja"
fi
''')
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
                       OSTYPE=platform, PATH=str(tools) + os.pathsep + env["PATH"])
            env.pop("BASH_ENV", None)
            if missing == "root":
                env.pop("QT_ROOT_DIR", None)
            if entry:
                build = root / ("release" if "release" in entry else "build")
                ninja = tools / "selected ninja"
                executable(ninja, 'echo "$*" > "$TEST_REPAIR_LOG"\n')
                executable(tools / "ninja", "exit 92\n")
                env.update(TEST_BUILD=build.name, TEST_NINJA="" if empty_selection else ninja.as_posix(),
                           TEST_REPAIR_LOG=(root / "repair.log").as_posix())
                env.pop("CMAKE_BUILD_PARALLEL_LEVEL", None)
                if jobs:
                    env["CMAKE_BUILD_PARALLEL_LEVEL"] = jobs
                if cache is not None:
                    build.mkdir()
                    for name in ("build.ninja", ".ninja_deps", ".ninja_log"):
                        (build / name).touch()
                    values = {"CMAKE_GENERATOR:INTERNAL": "Ninja", "CMAKE_BUILD_TYPE:STRING": "Debug",
                              "CMAKE_OSX_SYSROOT:PATH": sdk.as_posix(), "BUILD_TESTING:BOOL": "ON",
                              "CMAKE_MAKE_PROGRAM:FILEPATH": ninja.as_posix(), **cache}
                    (build / "CMakeCache.txt").write_text(
                        "".join(f"{key}={value}\n" for key, value in values.items()), newline="\n")
                source = (ROOT / "scripts" / entry).read_text(encoding="utf-8")
                marker = 'repair_ninja_metadata_if_needed "$BUILD_DIR"'
                if entry == "build.sh":
                    marker = 'cmake --build "$BUILD_DIR" --target "$target"'
                source = source[:source.index(marker) + len(marker)] + '\necho "jobs=$CMAKE_BUILD_PARALLEL_LEVEL"\n'
                script = root / "scripts" / entry
            else:
                source = (ROOT / "packaging/macos/package.sh").read_text(encoding="utf-8")
                # Exercise selection, CMake invocation and deployment; stop
                # before any bundle cleanup, signing, notarization or publishing.
                source = source[:source.index('echo "Removing unused optional Qt modules..."')]
                script = root / "packaging/macos/package.sh"
                (root / "CMakeLists.txt").write_text("project(SnapTray VERSION 1.0.0 LANGUAGES CXX)\n")
            script.parent.mkdir(parents=True)
            if entry:
                shutil.copyfile(ROOT / "scripts/configure-unix.sh", script.parent / "configure-unix.sh")
            script.write_text(source, encoding="utf-8", newline="\n")
            args = ["--dry-run"] if entry == "run-tests.sh" else []
            if build_all:
                args.append("--all")
            result = subprocess.run([BASH, str(script), *args], env=env, capture_output=True,
                                    text=True, timeout=20)
            cmake = (root / "cmake.log").read_text(encoding="utf-8") if (root / "cmake.log").exists() else ""
            deploy = (root / "deploy.log").read_text(encoding="utf-8") if (root / "deploy.log").exists() else ""
            if entry and result.returncode == 0:
                self.assertIn(f"jobs={jobs or '8'}", result.stdout.splitlines())
                if "-S" in cmake.splitlines():
                    self.assertIn(f"-DCMAKE_MAKE_PROGRAM:FILEPATH={ninja.as_posix()}", cmake.splitlines())
                if (build / ".ninja_deps").exists():
                    self.assertIn("-t recompact", (root / "repair.log").read_text())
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
            for jobs in (None, "3"):
                with self.subTest(entry=entry, jobs=jobs):
                    result, cmake, _, qt = self.run_fixture(entry=entry, jobs=jobs)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn(f"-DCMAKE_PREFIX_PATH={qt}\n", cmake)
                    self.assertEqual("-DBUILD_TESTING=ON" in cmake.splitlines(), entry == "run-tests.sh")
                    build_type = "Release" if "release" in entry else "Debug"
                    self.assertIn(f"-DCMAKE_BUILD_TYPE={build_type}", cmake.splitlines())

    def test_debug_build_targets(self):
        for platform in ("darwin", "linux-gnu"):
            for build_all in (False, True):
                with self.subTest(platform=platform, build_all=build_all):
                    result, cmake, _, _ = self.run_fixture(
                        entry="build.sh", platform=platform, build_all=build_all,
                        cache={"BUILD_TESTING:BOOL": "OFF"})
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertEqual(cmake.splitlines()[-2:], ["--target", "all" if build_all else "SnapTray"])
                    self.assertEqual("-DBUILD_TESTING=ON" in cmake.splitlines(), build_all)

    def test_empty_ninja_selection_stops_before_reset(self):
        result, cmake, _, _ = self.run_fixture(
            entry="build.sh", cache={"CMAKE_OSX_SYSROOT:PATH": "/old/sdk"}, empty_selection=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("empty path", result.stderr)
        self.assertNotIn("Resetting build directory", result.stdout)
        self.assertEqual(cmake, "")

    def test_existing_build_directory(self):
        for change, reset in (({}, False), ({"CMAKE_MAKE_PROGRAM:FILEPATH": "/old/ninja"}, False),
                              ({"CMAKE_BUILD_TYPE:STRING": "Release"}, False),
                              ({"BUILD_TESTING:BOOL": "OFF"}, False),
                              ({"CMAKE_GENERATOR:INTERNAL": "Unix Makefiles"}, True),
                              ({"CMAKE_OSX_SYSROOT:PATH": "/old/sdk"}, True)):
            with self.subTest(change=change):
                result, cmake, _, _ = self.run_fixture(entry="run-tests.sh", cache=change, jobs="3")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(bool(cmake), bool(change))
                self.assertEqual("Resetting build directory" in result.stdout, reset)

    def test_release_requires_application_identity(self):
        import textwrap

        workflow = (ROOT / ".github/workflows/release.yml").read_text(encoding="utf-8")
        step = workflow.split("id: get-identity", 1)[1].split("run: |", 1)[1].split("\n      - name:", 1)[0]
        script = 'security() { printf "%s\\n" "$IDENTITIES"; }\n' + textwrap.dedent(step)
        matching = "Developer ID Application: Example (TEAM)"
        other = "Developer ID Application: Other (OTHER)"
        for identities, expected in (
            ([], None),
            (["Apple Development: Example (TEAM)"], None),
            ([other], None),
            ([matching + " (OTHER)"], None),
            ([matching], matching),
            ([other, matching], matching),
            ([matching, "Developer ID Application: Another (TEAM)"], matching),
        ):
            with self.subTest(identities=identities), tempfile.TemporaryDirectory() as tmp:
                env = dict(os.environ, RUNNER_TEMP=".", GITHUB_OUTPUT="output",
                           APPLE_TEAM_ID="TEAM",
                           IDENTITIES="\n".join(f'{i}) ABC "{name}"' for i, name in enumerate(identities, 1)))
                result = subprocess.run([BASH, "-c", script], cwd=tmp, env=env, capture_output=True)
                self.assertEqual(result.returncode == 0, expected is not None, result.stderr)
                output = Path(tmp) / "output"
                if expected is not None:
                    self.assertEqual(output.read_text().strip(), "identity=" + expected)
                else:
                    self.assertFalse(output.exists())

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
    @staticmethod
    def fake_ninja(path, version, code=0):
        if sys.platform == "win32":
            path = path.with_suffix(".cmd")
            path.write_text(f"@echo {version}\n@exit /b {code}\n")
        else:
            executable(path, f"echo {version}\nexit {code}\n")
        return path

    def test_path_and_utf8_cache(self):
        cmake = shutil.which("cmake")
        ninja = shutil.which("ninja") or shutil.which("ninja-build")
        self.assertTrue(cmake and ninja)
        with tempfile.TemporaryDirectory(prefix="snaptray ninja ") as directory:
            root = Path(directory).resolve()
            tools = root / "tools"
            prefix = root / "prefix"
            tools.mkdir()
            prefix.mkdir()
            suffix = ".exe" if sys.platform == "win32" else ""
            # A Chocolatey shim resolves its binary relative to its installation.
            # Keep the working Ninja in place and put a broken one in the prefix.
            ninja = Path(ninja).absolute()
            shadow = prefix / ("ninja" + suffix)
            shadow.touch(mode=0o755)
            env = dict(os.environ, PATH=str(ninja.parent), CMAKE_PROGRAM_PATH=str(prefix))

            def check_selection(expected):
                result = subprocess.run(
                    [cmake, f"-Dbuild_dir={root.as_posix()}", "-Dprint_ninja_path=ON",
                     "-P", str(ROOT / "scripts/select-ninja.cmake")],
                    env=env, capture_output=True, encoding="utf-8", timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(Path(result.stdout.strip()), expected)
                return result.stderr

            check_selection(ninja)
            env["PATH"] = str(tools)
            (root / "工具").mkdir()
            cached = self.fake_ninja(root / "工具/ninja", "1.13.2")
            (root / "build.ninja").touch()
            (root / "CMakeCache.txt").write_text(
                f"CMAKE_MAKE_PROGRAM:FILEPATH={cached.as_posix()}\n", encoding="utf-8")
            check_selection(cached)

            # Only the alternate name exists. It must be probed before fallback.
            alternate = tools / ("ninja-build" + suffix)
            alternate.touch(mode=0o755)
            self.assertIn(alternate.as_posix(), check_selection(cached))

    def test_select_ninja(self):
        with tempfile.TemporaryDirectory(prefix="snaptray ninja ") as directory:
            root = Path(directory).resolve()
            (root / "build.ninja").touch()

            def candidate(name, version, code=0):
                return self.fake_ninja(root / name, version, code).as_posix()

            current = candidate("current", "1.13.2")
            old = candidate("old", "1.9.0")
            tie = candidate("tie", "1.13.2")
            broken = candidate("broken", "1.14.0", 17)
            invalid = candidate("invalid", "unknown")
            selector = ROOT / "scripts/select-ninja.cmake"
            # On a case-insensitive volume exercise the path spelling that lost stdout.
            alternate = selector.with_name("SELECT-NINJA.cmake")
            if alternate.exists():
                selector = alternate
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
                         "-Dprint_ninja_path=ON", "-P", str(selector)],
                        capture_output=True, text=True, timeout=10)
                    self.assertEqual(result.returncode == 0, expected is not None, result.stderr)
                    if expected:
                        self.assertEqual(Path(result.stdout.strip()), Path(expected))
                    else:
                        self.assertEqual(result.stdout.strip(), "")
                    if found == broken:
                        self.assertIn(broken, result.stderr)
                        self.assertIn("PATH Ninja", result.stderr)
                        self.assertIn("(17)", result.stderr)
                    if cached == invalid:
                        self.assertIn(invalid, result.stderr)
                        self.assertIn("cached Ninja", result.stderr)
                        self.assertIn("unknown", result.stderr)


if __name__ == "__main__":
    unittest.main()
