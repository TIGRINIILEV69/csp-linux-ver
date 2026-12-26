"""Offline checks. No system Wine prefix, account or desktop is needed."""
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from bridge import desktop, library, runtime as rt, wintab

LINK = "clipstudio://assets.clip-studio.com/materialdownload/1234567,a4a182a6d7-724b-9580-ab05-5df82bb949"
QUERY = "?test=hello%2Btest%3D%3D&lang=en-us"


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
