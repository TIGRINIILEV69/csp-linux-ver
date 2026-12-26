"""No active tablet or Wine server is needed for these checks."""
import os
from pathlib import Path
import re
import struct
import tempfile
import unittest
from unittest.mock import patch

from bridge import diagnostics as diag, runtime as rt, wintab


class Diagnostics(unittest.TestCase):
    def setUp(self):
        tmp = self.enterContext(tempfile.TemporaryDirectory())
        self.home = Path(tmp)
        self.enterContext(patch.dict(os.environ, XDG_STATE_HOME=tmp))
        self.enterContext(patch.multiple(rt, HOME=self.home, ROOT=self.home / "data",
                                         CONFIG=self.home / "config"))
        self.p = rt.Profile("2.0")

    def test_logging_is_per_profile_and_optional(self):
        self.assertFalse(diag.enabled(self.p))
        with patch.object(diag, "is_paint", return_value=False):
            diag.set_enabled(self.p, True)
        self.assertTrue(diag.enabled(self.p))
        self.assertFalse(diag.enabled(rt.Profile("3.0")))
        self.assertEqual(diag.directory(self.p).stat().st_mode & 0o777, 0o700)
        diag.set_enabled(self.p, False)
        self.assertFalse(diag.enabled(self.p))

    def test_no_arbitrary_text_from_wine(self):
        self.assertIsNone(diag.parse_sample(b"diagnostic https://private.example/account"))
        self.assertIsNone(diag.parse_sample(b"12 1 1 0 10 3 800 720 63000 1 extra"))
        self.assertIsNone(diag.parse_sample(b"99 888"))
        self.assertIsNone(diag.parse_sample(b"12 1 1 0 10 3 800 720 999999999999999 1"))
        sample = diag.parse_sample(b"12 1 1 0 10 3 800 720 63000 1")
        self.assertEqual(sample["peak"], 63000)
        self.assertEqual(diag.summary(sample), "pen_activity")
        for edits, expected in [
            (dict(reply_ms=-2), "window_timeout"),
            (dict(reply_ms=-1), "no_window"),
            (dict(pen_id=-1), "no_stylus"),
            (dict(focused=0), "background"),
            (dict(subscriptions=0), "pressure_without_subscription"),
            (dict(redraw=0), "pressure_without_redraw"),
        ]:
            self.assertEqual(diag.summary(dict(sample, **edits)), expected)

    def test_xi2_pressure_does_not_need_legacy_subscription(self):
        sample = diag.parse_sample(b"1 1 1 0 10 0 200 196 63000 1")
        sample["wine_pressure"] = 196
        self.assertEqual(diag.summary(sample, 3), "pen_activity")
        self.assertEqual(diag.summary(sample, 2), "pressure_without_subscription")
        sample["wine_pressure"] = 0
        self.assertEqual(diag.summary(sample, 3), "pressure_missing_in_wine")
        sample["subscriptions"] = 3
        self.assertEqual(diag.summary(sample, 2), "pressure_missing_in_wine")

    def test_pressure_on_another_paint_window(self):
        sample = diag.parse_sample(b"1 1 1 0 10 0 200 196 63000 1")
        sample.update(wine_pressure=0, other_window_pressure=196)
        self.assertEqual(diag.summary(sample, 6), "other_window_input")
        sample["other_window_pressure"] = 20
        self.assertEqual(diag.summary(sample, 6), "pressure_missing_in_wine")

    def test_counter_size_and_log_rotation(self):
        path = self.home / "counters"
        self.assertIsNone(diag.read_driver(path))
        path.write_bytes(b"short")
        self.assertIsNone(diag.read_driver(path))
        path.write_bytes(struct.pack("=6I", 60000, 54000, 6000, 6000, 72000, 1))
        self.assertEqual(diag.read_driver(path)[4], 72000)
        path.write_bytes(struct.pack("=8I", 60000, 54000, 6000, 6000, 72000, 1, 7, 6))
        self.assertEqual(diag.read_driver(path)[6:], (7, 6))
        path.write_bytes(struct.pack("=10I", 60000, 54000, 6000, 6000, 72000, 1, 7, 6, 2, 3))
        self.assertEqual(diag.read_driver(path)[8:], (2, 3))
        path.write_bytes(struct.pack("=11I", *range(11)))
        self.assertEqual(dict(zip(diag.DRIVER, diag.read_driver(path)))["other_window_pressure"], 10)
        path.write_bytes(struct.pack("=13I", *range(13)))
        self.assertEqual(dict(zip(diag.DRIVER, diag.read_driver(path)))["mouse_recovered"], 12)
        path.write_bytes(struct.pack("=14I", *range(14)))
        self.assertIsNone(diag.read_driver(path))
        with patch.object(diag, "MAX_LOG", 256):
            old = os.umask(0o077)
            try:
                log = diag.make_logger(self.p)
                for i in range(50):
                    log.info("responsive sample=%s", i)
                for handler in log.handlers:
                    handler.close()
            finally:
                os.umask(old)
        logs = list(diag.directory(self.p).glob("paint.log*"))
        self.assertEqual(len(logs), 3)
        self.assertIn("sample=49", diag.logfile(self.p).read_text())
        for path in logs:
            self.assertLessEqual(path.stat().st_size, 256)
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)

    def test_counters_match_the_driver(self):
        shared = (Path(diag.__file__).parent / "wintab_shared.h").read_text()
        names = re.findall(r"COUNT_\w+", shared.split("enum bridge_counter")[1].split("}")[0])
        self.assertEqual(len(names), len(diag.DRIVER))
        self.assertEqual(names[-2:], ["COUNT_LOST_RELEASE", "COUNT_MOUSE_RECOVERED"])

    def test_driver_revision(self):
        line = b"7f00 r-xp 00000000 00:1f 1 /home/a/.local/share/csp-bridge/runners/%s/lib/wine/x86_64-unix/winex11.so"
        self.assertEqual(diag.driver_revision(line % b"wintab-11.23-r12-0123456789"), 12)
        self.assertEqual(diag.driver_revision(line % b"wintab-11.23-0123456789"), 1)
        self.assertEqual(diag.driver_revision(b"7f00 r-xp 0 00:1f 1 /usr/lib/wine/x86_64-unix/winex11.so"), 0)
        self.assertEqual(diag.driver_revision(b""), 0)

    def test_paint_has_no_monitor_pipe_and_assets_are_excluded(self):
        for exe in (self.p.paint, self.p.studio):
            exe.parent.mkdir(parents=True)
            exe.touch()
        with patch.object(self.p, "require_wine"), patch.object(wintab, "runner", return_value=Path("/bin/wine")), \
                patch.object(diag, "start") as start, patch.object(rt.sp, "Popen") as launch:
            self.p.start("paint")
            self.assertNotIn("CSP_BRIDGE_WINTAB_COUNTERS", launch.call_args.kwargs["env"])
            start.assert_not_called()
            diag.directory(self.p).mkdir(parents=True)
            (diag.directory(self.p) / "enabled").touch()
            self.p.start("paint")
            kwargs = launch.call_args.kwargs
            self.assertEqual(kwargs["env"]["CSP_BRIDGE_WINTAB_COUNTERS"], str(diag.counters(self.p)))
            self.assertEqual(kwargs["stderr"], rt.sp.DEVNULL)
            self.assertEqual(kwargs["stdout"], rt.sp.DEVNULL)
            self.p.start("studio")
            self.assertNotIn("CSP_BRIDGE_WINTAB_COUNTERS", launch.call_args.kwargs["env"])
            start.assert_called_once_with(self.p, launch.return_value.pid)
