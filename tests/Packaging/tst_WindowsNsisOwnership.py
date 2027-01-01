"""Compile two packages with the real payload macros; exercise them in an isolated user hive."""
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
import uuid

ROOT = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[2]
PACKAGING = ROOT / "packaging/windows"


class OwnershipTests(unittest.TestCase):
    def test_upgrade_and_uninstall(self):
        compiler = shutil.which("makensis")
        if not compiler and os.name == "nt":
            candidate = Path(os.environ["ProgramFiles(x86)"]) / "NSIS/makensis.exe"
            if candidate.exists():
                compiler = candidate
        if not compiler:
            self.skipTest("NSIS is required")
        app = "SnapTrayOwnershipTest-" + uuid.uuid4().hex
        with tempfile.TemporaryDirectory(prefix="snaptray ownership ") as tmp:
            work = Path(tmp)
            install = work / "target"
            outside = work / "outside"
            outside.mkdir()
            # Run both production sections under a unique user hive with the
            # fixture's own install, desktop and Start Menu directories.
            menu = work / "menu"
            desktop = work / "desktop"
            # Releases before the all-users shortcuts used the installing
            # user's own folders.
            user_menu = work / "user menu"
            user_desktop = work / "user desktop"
            for folder in (menu, desktop, user_menu, user_desktop):
                folder.mkdir()
            # Silent NSIS normally reports only exit status 2. Capture the
            # actual abort text at the point of failure, inside the fixture.
            log = work / "abort.txt"
            log_path = str(log) if os.name == "nt" else r"C:\fixture\abort.txt"

            def capture_abort(source):
                def log_reason(match):
                    reason = match.group(1)
                    return (f'FileOpen $R9 "{log_path}" w\n'
                            f'FileWrite $R9 "{reason} ($ownedPath)"\n'
                            f'FileClose $R9\nAbort "{reason}"')
                return re.sub(r'^[ \t]*Abort "([^"]+)"', log_reason, source, flags=re.MULTILINE)

            installer = capture_abort((PACKAGING / "installer.nsi").read_text())
            installer = installer.replace("RequestExecutionLevel admin", "RequestExecutionLevel user")
            installer = installer.replace(" HKLM ", " HKCU ")
            # The fixture ships no running app and owns no firewall rules.
            # Keep process enumeration and firewall services out of this test.
            installer = re.sub(
                r"""(?m)^[ \t]*nsExec::ExecToLog '"\$SYSDIR\\(?:taskkill|netsh)\.exe"[^\n]*""",
                "", installer)
            # A cross-compiler also requires syntactically valid Windows destinations.
            # Like the real constants, these follow the shell context.
            installer = installer.replace("$SMPROGRAMS", "$fixtureMenu").replace("$DESKTOP", "$fixtureDesktop")
            for context, folders in (("all", (menu, desktop)), ("current", (user_menu, user_desktop))):
                paths = folders if os.name == "nt" else [rf"C:\fixture\{folder.name}" for folder in folders]
                installer = installer.replace(
                    f"SetShellVarContext {context}\n",
                    f'StrCpy $fixtureMenu "{paths[0]}"\n    StrCpy $fixtureDesktop "{paths[1]}"\n')
            self.assertNotIn("SetShellVarContext", installer)
            installer = "Var fixtureMenu\nVar fixtureDesktop\n" + installer
            (work / "installer.nsi").write_text(installer)

            ownership = capture_abort((PACKAGING / "payload-ownership.nsh").read_text())
            (work / "payload-ownership.nsh").write_text(ownership.replace(" HKLM ", " HKCU "))
            payloads = {
                "A": ["common.dll", "switch", "old/deep/retired.dll", "mixed/retired.dll", "redirected/retired.dll"],
                "B": ["common.dll", "switch/plugin.dll", "new/plugin.dll"]
            }
            setups = {}
            for number, (version, names) in enumerate(payloads.items(), 1):
                stage = work / version
                for name in names:
                    file = stage / name
                    file.parent.mkdir(parents=True, exist_ok=True)
                    file.write_text(version)
                subprocess.run(["cmake", f"-DSTAGING_DIR={stage}", f"-DOUTPUT_FILE={work}/uninstall-files.nsh",
                                "-P", PACKAGING / "uninstall-files.cmake"], check=True)
                release = f"1.0.{number}"
                (work / "version.nsh").write_text(
                    f'!define APP_NAME "{app}"\n!define VERSION "{release}"\n!define STAGING_DIR "{stage}"\n'
                    f'!define OUTPUT_DIR "{work}"\n!define PROJECT_ROOT "{ROOT}"\n')
                subprocess.run([compiler, "-WX", "-V2", work / "installer.nsi"], check=True)
                setups[version] = work / f"{app}-{release}-Setup.exe"
            if os.name != "nt":
                self.skipTest("both fixture installers compiled; execution requires Windows")
            import ctypes
            import winreg

            # Exercise the same root under both names on volumes with 8.3
            # aliases. On volumes without aliases Windows returns the long path.
            long_work = work.resolve()
            short_work = ctypes.create_unicode_buffer(32768)
            length = ctypes.windll.kernel32.GetShortPathNameW(str(long_work), short_work, len(short_work))
            self.assertTrue(0 < length < len(short_work), str(long_work))
            short_install = Path(short_work.value) / "target"
            long_install = long_work / "target"
            app_key = "Software\\" + app
            arp_key = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + app

            def registered(key, name):
                with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key, 0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as handle:
                    return winreg.QueryValueEx(handle, name)[0]

            def run(exe, destination, expected_error=None):
                # NSIS consumes /D= and _?= through the end of the command line,
                # including spaces. Those final switches must be unquoted.
                command = subprocess.list2cmdline([str(exe), "/S"]) + " " + destination
                log.unlink(missing_ok=True)
                result = subprocess.run(command, executable=str(exe), cwd=work, timeout=20)
                reason = log.read_text(errors="replace") if log.exists() else ""
                if ((result.returncode == 0) != (expected_error is None)
                        or (expected_error and expected_error not in reason)):
                    state = {path: (install / path).exists() for path in
                             ("switch/plugin.dll", "old/deep/retired.dll", "new/plugin.dll", "uninstall.exe")}
                    self.fail(f"{exe.name} {destination} returned {result.returncode}; "
                              f"{reason}; resolved installation: {install.resolve()}; files: {state}")

            shortcuts = [app + ".lnk", "Uninstall.lnk"]

            def add_legacy_shortcuts():
                (user_menu / app).mkdir(exist_ok=True)
                for name in shortcuts:
                    (user_menu / app / name).write_text("legacy")
                (user_desktop / (app + ".lnk")).write_text("legacy")

            def assert_no_legacy_shortcuts():
                self.assertFalse((user_menu / app).exists())
                self.assertFalse((user_desktop / (app + ".lnk")).exists())

            try:
                install.mkdir()
                add_legacy_shortcuts()
                unrelated_shortcut = user_desktop / "Other.lnk"
                unrelated_shortcut.write_text("keep")
                unrelated = install / "shared-note.txt"
                unrelated.write_text("before install")
                run(setups["A"], f"/D={short_install}")
                self.assertEqual((install / "common.dll").read_text(), "A")
                assert_no_legacy_shortcuts()
                for name in shortcuts:
                    self.assertTrue((menu / app / name).is_file())
                self.assertTrue((desktop / (app + ".lnk")).is_file())
                foreign = install / "mixed/user.png"
                foreign.write_text("keep")
                (install / "redirected/retired.dll").unlink()
                (install / "redirected").rmdir()
                (outside / "retired.dll").write_text("outside")
                subprocess.run(["cmd.exe", "/d", "/c", "mklink", "/J", install / "redirected", outside], check=True)
                # An arbitrary local manifest and previous uninstaller must never
                # supply instructions or files to execute during an upgrade.
                (install / "uninstall-files.nsh").write_text('Delete "$INSTDIR\\shared-note.txt"')
                uninstaller = install / "uninstall.exe"
                active_key = app_key + "\\InstallerPayload"
                previous_active = registered(active_key, "Active")
                old_bytes = uninstaller.read_bytes()
                with uninstaller.open("rb"):  # denies delete sharing on Windows
                    run(setups["B"], f"/D={long_install}", expected_error="Could not install the uninstaller")
                self.assertTrue((install / "switch/plugin.dll").is_file(),
                                "The locked-uninstaller test failed before replacing A's file with B's directory")
                self.assertEqual(registered(active_key, "Active"), previous_active)
                self.assertEqual(uninstaller.read_bytes(), old_bytes)
                uninstaller.write_bytes(b"not an executable")
                run(setups["B"], f"/D={long_install}")
                self.assertEqual((install / "common.dll").read_text(), "B")
                self.assertEqual((install / "switch/plugin.dll").read_text(), "B")
                self.assertFalse((install / "old").exists())
                self.assertFalse((install / "mixed/retired.dll").exists())
                self.assertEqual((install / "new/plugin.dll").read_text(), "B")
                # Run a copy synchronously, as NSIS normally does in its temp
                # directory, so assertions see the worker's actual exit code.
                runner = work / "uninstall-test.exe"
                shutil.copyfile(uninstaller, runner)
                with (desktop / (app + ".lnk")).open("rb"):
                    run(runner, f"_?={short_install}", expected_error="Could not remove an installed file")
                self.assertTrue(uninstaller.is_file())
                self.assertTrue(uninstaller.samefile(registered(arp_key, "UninstallString").strip('"')))
                shutil.copyfile(uninstaller, runner)
                # Setup could not remove them, for example because they were open.
                add_legacy_shortcuts()
                run(runner, f"_?={short_install}")
                assert_no_legacy_shortcuts()
                self.assertFalse((menu / app).exists())
                self.assertFalse((desktop / (app + ".lnk")).exists())
                self.assertEqual(unrelated_shortcut.read_text(), "keep")
                self.assertFalse(uninstaller.exists())
                self.assertFalse((install / "new").exists())
                self.assertFalse((install / "common.dll").exists())
                self.assertEqual(foreign.read_text(), "keep")
                self.assertEqual(unrelated.read_text(), "before install")
                self.assertEqual((outside / "retired.dll").read_text(), "outside")
            finally:
                for key in (app_key, arp_key):
                    subprocess.run(["reg.exe", "delete", "HKCU\\" + key, "/f", "/reg:32"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


if __name__ == "__main__":
    unittest.main()
