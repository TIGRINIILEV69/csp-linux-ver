"""Offline checks. No system Wine prefix, account or desktop is needed."""
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from bridge import desktop, library, runtime as rt, wintab

LINK = "clipstudio://assets.clip-studio.com/materialdownload/1234567,a4a182a6d7-724b-9580-ab05-5df82bb949"
QUERY = "?test=hello%2Btest%3D%3D&lang=en-us"

REAL_POPEN = subprocess.Popen


class Installation(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        home = Path(work.name)
        self.enterContext(patch.dict(os.environ, XDG_STATE_HOME=str(home / "state")))
        self.enterContext(patch.multiple(rt, HOME=home, ROOT=home / "data", CACHE=home / "cache",
                                         CONFIG=home / "config"))
        self.p = rt.Profile("2.0")
        for exe in (self.p.paint, self.p.studio):
            exe.parent.mkdir(parents=True)
            exe.touch()
        self.enterContext(patch.object(self.p, "require_wine"))
        self.enterContext(patch.object(self.p, "running", return_value=False))
        self.launch = self.enterContext(patch.object(rt.sp, "Popen"))

    def test_asset_dispatch(self):
        self.assertEqual(rt.material_id(LINK.replace(",", "%2C")), "1234567")
        self.p.start("asset", LINK + QUERY)
        args, opts = self.launch.call_args
        self.assertEqual(args[0], ["wine", str(self.p.studio), "-url", LINK + QUERY])
        self.assertEqual(opts["env"]["WINEPREFIX"], str(self.p.prefix))
        self.assertEqual(opts["cwd"], self.p.studio.parent)
        self.assertFalse(opts.get("shell"))

    def test_pen_driver_is_scoped_to_paint(self):
        with patch.object(wintab, "runner", return_value=Path("/private/bin/wine")):
            self.enterContext(patch.dict(rt.os.environ))
            rt.os.environ.pop("CSP_BRIDGE_XI2", None)
            self.p.start("paint")
            self.assertEqual(self.launch.call_args.args[0][0], "/private/bin/wine")
            self.assertEqual(self.launch.call_args.kwargs["env"]["CSP_BRIDGE_XI2"], "1")
            with patch.dict(rt.os.environ, CSP_BRIDGE_XI2="0"):
                self.p.start("paint")
                self.assertEqual(self.launch.call_args.kwargs["env"]["CSP_BRIDGE_XI2"], "0")
            self.p.start("asset", LINK)
            self.assertNotIn("CSP_BRIDGE_XI2", self.launch.call_args.kwargs["env"])
            self.assertEqual(self.launch.call_args.args[0][0], "wine")
            self.p.start("studio")
            self.assertEqual(self.launch.call_args.args[0][0], "wine")

    def test_pen_driver_falls_back_after_update(self):
        system = rt.HOME / "usr"
        for path in wintab.TRACK:
            target = system / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b"system")
            target.chmod(0o755)
        driver = rt.HOME / "patched.so"
        driver.write_bytes(b"fixed")
        with patch.object(wintab, "SYSTEM", system), patch.object(wintab.platform, "machine", return_value="x86_64"), \
                patch.object(wintab.shutil, "which", return_value=str(system / "bin/wine")), \
                patch.dict(wintab.os.environ, CSP_BRIDGE_SYSTEM_WINE="0"):
            dest = wintab.destination()
            wintab.install_driver(driver, dest)
            self.assertEqual(wintab.runner(), dest / "bin/wine")
            self.assertEqual((dest / wintab.UNIX / "winex11.so").read_bytes(), b"fixed")
            self.assertEqual((system / wintab.UNIX / "winex11.so").read_bytes(), b"system")
            with patch.dict(wintab.os.environ, CSP_BRIDGE_SYSTEM_WINE="1"):
                self.assertIsNone(wintab.runner())
            (system / wintab.UNIX / "ntdll.so").write_bytes(b"next version")
            self.assertIsNone(wintab.runner())

    def test_pen_driver_survives_a_different_path_order(self):
        """/bin and /usr/sbin are links to /usr/bin on Arch. It is the same Wine."""
        system = rt.HOME / "usr"
        for path in wintab.TRACK:
            target = system / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b"system")
            target.chmod(0o755)
        (rt.HOME / "bin").symlink_to(system / "bin")
        other = rt.HOME / "other"
        other.mkdir()
        shutil.copy2(system / "bin/wine", other)
        with patch.object(wintab, "SYSTEM", system), patch.object(wintab.platform, "machine", return_value="x86_64"):
            for folder, same in ((system / "bin", True), (rt.HOME / "bin", True), (other, False), (rt.HOME, False)):
                with self.subTest(folder=folder.name), patch.dict(os.environ, PATH=str(folder)):
                    self.assertEqual(wintab.destination() is not None, same)

    def test_reason_for_an_unsupported_wine(self):
        with patch.object(rt, "command") as wine, patch.object(wintab, "destination", return_value=Path("/x")):
            for version, reason in (("wine-11.23", ""), ("wine-11.23 (Staging)", "regular Wine 11.23 package"),
                                    ("wine-12.0", "Found wine-12.0")):
                wine.return_value = version
                self.assertIn(reason, wintab.unavailable())
                self.assertEqual(bool(reason), bool(wintab.unavailable()))
            wine.side_effect = FileNotFoundError
            self.assertIn("Install", wintab.unavailable())
            with self.assertRaisesRegex(RuntimeError, "unavailable"):
                wintab.build(lambda msg: None)

    def test_patch_names_the_place_that_changed(self):
        source = rt.HOME / "mouse.c"
        source.write_text("one two two")
        with self.assertRaisesRegex(RuntimeError, "mouse.c near “two”"):
            wintab.edit(source, ("one", "1"), ("two", "2"))
        self.assertEqual(source.read_text(), "one two two")
        wintab.edit(source, ("one", "1"), ("two", "2", 2))
        self.assertEqual(source.read_text(), "1 2 2")

    def test_reject_unsafe_or_irrelevant_links(self):
        for bad in (LINK + "\n", LINK + "?q=%22", LINK + "?q=%00", LINK + "?q=%0a",
                    LINK + "?x=%xy", LINK + " -url", LINK + "?x=$(id)", LINK + "?x=" + "a"*4100,
                    LINK[:-1], LINK.replace(".com/", ".com.example/"), LINK.replace("download", "delete"),
                    LINK.replace("clipstudio:", "http:"), "file:///tmp/test", ""):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.p.start("asset", bad)
        self.launch.assert_not_called()

    def test_select_release(self):
        self.assertEqual(rt.selected(), "2.0")
        other = rt.Profile("3.0")
        self.assertNotEqual(self.p.prefix, other.prefix)
        self.assertNotEqual(self.p.backups, other.backups)
        rt.select("3.0")
        self.assertEqual(rt.selected(), "3.0")
        with self.assertRaises(ValueError):
            rt.select("../../x")
        with self.assertRaises(RuntimeError):
            other.start("asset", LINK)
        self.launch.assert_not_called()

    def test_maintenance_and_incomplete_install_block_launch(self):
        with self.p.maintenance(), self.assertRaisesRegex(RuntimeError, "busy"):
            self.p.start("asset", LINK)
        self.p.marker.write_text("installing")
        with self.assertRaisesRegex(RuntimeError, "Install"):
            self.p.start("paint")
        self.p.running.return_value = True
        with self.assertRaisesRegex(RuntimeError, "Close Paint"):
            self.p.setup(repair=True)
        self.launch.assert_not_called()

    def test_starting_paint_blocks_maintenance(self):
        """Wine renames its process late. Until then only the arguments name Paint."""
        loader = rt.HOME / "wine"
        shutil.copy2(shutil.which("sh"), loader)
        self.p.paint.write_text("sleep 20 & wait")
        self.p.running = rt.Profile.running.__get__(self.p)
        for prefix, expected in ((self.p.prefix, True), (rt.HOME / "elsewhere", False)):
            child = REAL_POPEN([str(loader), str(self.p.paint)], env={"WINEPREFIX": str(prefix), "PATH": os.environ["PATH"]},
                               start_new_session=True)
            try:
                time.sleep(0.1)
                self.assertEqual(Path(f"/proc/{child.pid}/comm").read_text().strip(), "wine")
                self.assertEqual(self.p.running(), expected)
            finally:
                os.killpg(child.pid, 9)
                child.wait()
        self.assertFalse(self.p.running())

    def test_interrupted_install_with_executables(self):
        self.p.marker.write_text("installing")
        (self.p.prefix / "system.reg").touch()
        installer = rt.HOME / "CSP_206w_setup.exe"
        installer.touch()
        with patch.object(self.p, "configure_html"), patch.object(rt, "command") as run, \
                patch.object(rt.shutil, "disk_usage") as disk:
            disk.return_value.free = 5 * 1024**3
            self.p.setup(lambda msg: None, local=installer)
            self.assertEqual(run.call_args_list[0].args[0][:2], ["wine", str(installer)])
            self.assertTrue(self.p.ready)

    def test_backup_restore_and_rollback_snapshot(self):
        data = self.p.drive / "users/artist/AppData/Roaming/CELSYSUserData/CELSYS"
        data.mkdir(parents=True)
        setting = data / "test.sut"
        setting.write_bytes(b"first")
        (data / "link").symlink_to(self.p.paint)
        library.backup(self.p, lambda msg: None)
        first, = self.p.backups.iterdir()
        self.assertFalse((first / "CELSYS/link").exists())
        setting.write_bytes(b"second")
        library.restore(self.p, first.name, lambda msg: None)
        self.assertEqual(setting.read_bytes(), b"first")
        self.assertEqual({f.read_bytes() for f in self.p.backups.glob("*/CELSYS/test.sut")},
                         {b"first", b"second"})
        (self.p.backups / "linked").mkdir()
        (self.p.backups / "linked/CELSYS").symlink_to(data)
        for name in ("..", "linked", "../" + self.p.version + "/" + first.name, str(first)):
            with self.assertRaises(ValueError):
                library.restore(self.p, name)

    def test_library_of_several_wine_users(self):
        with self.assertRaisesRegex(RuntimeError, "Open Paint once"):
            library.user_data(self.p)
        for user in ("mia", "noah"):
            (self.p.drive / "users" / user / "AppData/Roaming/CELSYSUserData").mkdir(parents=True)
        with self.assertRaisesRegex(RuntimeError, "mia, noah"):
            library.user_data(self.p)

    def test_failed_download_preserves_previous_cache(self):
        old = rt.CACHE / "old.exe"
        old.parent.mkdir()
        old.write_bytes(b"old")
        response = io.BytesIO(b"partial")
        response.headers = {"Content-Length": "202"}
        with patch.object(rt, "build_opener") as opener:
            opener.return_value.open.return_value = response
            with self.assertRaisesRegex(RuntimeError, "verification failed"):
                rt.fetch("https://example.com/old.exe", rt.CSP206, lambda msg: None)
        self.assertEqual(old.read_bytes(), b"old")
        self.assertEqual(list(rt.CACHE.iterdir()), [old])

    def test_custom_handler_is_preserved(self):
        data = rt.ROOT
        with patch.multiple(desktop, DATA=data, CONFIG=rt.CONFIG), \
                patch.object(desktop, "install_archive", return_value=data / "CSP Bridge.pyz"), \
                patch.object(desktop, "default", return_value="custom.desktop"), \
                patch.object(desktop.shutil, "which", side_effect=lambda name: name == "xdg-mime"), \
                patch.object(desktop, "save_default") as change:
            desktop.register()
            change.assert_not_called()
            desktop.register(replace=True)
            change.assert_called_once_with(desktop.SCHEME, desktop.HANDLER)
            self.assertEqual((rt.CONFIG / "previous-handler").read_text(), "custom.desktop")
            self.assertIn("asset %u", (data / "applications" / desktop.HANDLER).read_text())
            entries = list((data / "applications").glob("*.desktop"))
            self.assertEqual(len(entries), 3)
            for entry in entries:
                self.assertIn(" --dialog", entry.read_text())
                if shutil.which("desktop-file-validate"):
                    subprocess.run(["desktop-file-validate", entry], check=True)


class Command(unittest.TestCase):
    def test_reason_is_the_end_of_a_long_log(self):
        code = ("import sys\nfor i in range(20000): print('warning', i, file=sys.stderr)\n"
                "print('fatal: disk full', file=sys.stderr); sys.exit(2)")
        with self.assertRaisesRegex(RuntimeError, "code 2. fatal: disk full"):
            rt.command([sys.executable, "-c", code])
        with self.assertRaisesRegex(RuntimeError, "code 3. only output"):
            rt.command([sys.executable, "-c", "print('only output'); raise SystemExit(3)"])
        self.assertEqual(rt.command([sys.executable, "-c", "print(' fine ')"]), "fine")

    def test_replace_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp, "file")
            rt.replace_file(path, b"one", 0o755)
            self.assertEqual((path.read_bytes(), path.stat().st_mode & 0o777), (b"one", 0o755))
            with patch.object(rt.os, "replace", side_effect=OSError), self.assertRaises(OSError):
                rt.replace_file(path, b"two")
            self.assertEqual(path.read_bytes(), b"one")
            self.assertEqual(list(Path(tmp).iterdir()), [path])

    @unittest.skipUnless(os.environ.get("BRIDGE_WINE_SOURCE"), "Set BRIDGE_WINE_SOURCE to an unpacked Wine 11.23")
    def test_patch_applies_to_wine(self):
        with tempfile.TemporaryDirectory() as tmp:
            driver = Path(tmp, "dlls/winex11.drv")
            shutil.copytree(Path(os.environ["BRIDGE_WINE_SOURCE"], "dlls/winex11.drv"), driver)
            wintab.patch_tablet(Path(tmp))
            self.assertIn("bridge_batch_end", (driver / "event.c").read_text())
            with self.assertRaisesRegex(RuntimeError, "Unexpected Wine source"):
                wintab.patch_tablet(Path(tmp))
