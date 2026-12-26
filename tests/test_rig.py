"""Pen and mouse behaviour of the real private driver, seen from a Windows application.

Opt-in, because it needs a built driver:

    BRIDGE_RIG_WINE=~/.local/share/csp-bridge/runners/<name>/bin/wine \\
        python3 -m unittest tests.test_rig -v

BRIDGE_RIG_PREFIX reuses a Wine prefix. Otherwise a temporary one is created.
BRIDGE_RIG_SEEDS sets how many random sessions to play."""
import os
from pathlib import Path
import random
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rig  # noqa: E402
from rig import LEFT, RIGHT, STYLUS2  # noqa: E402

WINE = os.environ.get("BRIDGE_RIG_WINE")


def setUpModule():
    global tools, prefix
    if not WINE:
        raise unittest.SkipTest("Set BRIDGE_RIG_WINE to a private runner")
    if rig.missing():
        raise unittest.SkipTest("Missing " + ", ".join(rig.missing()))
    work = tempfile.TemporaryDirectory(prefix="csp-rig-build-", ignore_cleanup_errors=True)
    unittest.addModuleCleanup(work.cleanup)
    tools = Path(work.name)
    rig.build(tools)
    prefix = os.environ.get("BRIDGE_RIG_PREFIX")
    if not prefix:
        prefix = str(tools / "prefix")
        env = {"PATH": os.environ["PATH"], "HOME": work.name, "WINEPREFIX": prefix, "WINEDEBUG": "-all",
               "WINEDLLOVERRIDES": "winemenubuilder.exe,mscoree,mshtml="}
        sp.run([WINE, "wineboot", "-i"], env=env, check=True, timeout=180, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        unittest.addModuleCleanup(sp.run, [str(Path(WINE).with_name("wineserver")), "-k"], env=env)


def clicks(log):
    return [line for line in log if line.split()[0] in ("down", "up", "rdown", "rup")]


def packets(log, window="canvas"):
    """(buttons, pressure, x, y, cursor, status) for one window."""
    return [tuple(map(int, line.split()[2:])) for line in log if line.startswith(f"packet {window} ")]


def held(log):
    """Pointer moves the application would treat as a drag."""
    return [line for line in log if line.startswith("move") and line.split()[-1] != "0"]


class Rig(unittest.TestCase):
    extra = {}

    def setUp(self):
        self.r = rig.Rig(tools, WINE, prefix, **self.extra)
        self.addCleanup(self.r.close)
        self.r.focus("canvas")
        self.r.do("ptr enter 300 300")
        self.r.log()

    def assertReleased(self, log):
        self.assertIn("left=0 right=0", log[-1])


class Ordinary(Rig):
    """Things that must keep working exactly once."""

    def test_mouse_and_pen_take_turns(self):
        r = self.r
        for i in range(10):
            x = 200 + 10 * i
            r.click(x, 300)
            r.hover(x, 400)
            r.tap(x, 400)
            r.leave()
        log = r.log()
        expected = []
        for i in range(10):
            x = 200 + 10 * i
            expected += [f"down canvas {x} 300", f"up canvas {x} 300", f"down canvas {x} 400", f"up canvas {x} 400"]
        self.assertEqual(clicks(log), expected)
        self.assertReleased(log)

    def test_stroke_has_pressure_and_one_click(self):
        r = self.r
        r.hover(300, 300)
        r.press(300, 300, 1000)
        for i in range(1, 60):
            r.stroke(300 + i, 300 + i, 1000 * i)
        r.lift()
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 359 359"])
        self.assertGreaterEqual({p[1] for p in packets(log) if p[0] == 1}, {1000 * i for i in range(1, 60)})
        self.assertEqual(packets(log)[-1][:2], (0, 0))
        self.assertReleased(log)

    def test_barrel_button_right_click(self):
        r = self.r
        r.hover(300, 300)
        r.do(f"pen button {STYLUS2} 1", "pen frame")
        r.do(f"pen button {STYLUS2} 0", "pen frame")
        log = r.log()
        self.assertEqual(clicks(log), ["rdown canvas 301 300", "rup canvas 301 300"])
        self.assertIn(4, {p[0] for p in packets(log)})
        self.assertReleased(log)

    def test_drag_at_zero_pressure_is_not_cut_short(self):
        """A pressure curve can map a light touch to zero while the tip is down."""
        r = self.r
        r.hover(300, 300)
        r.press(300, 300, 0)
        for i in range(1, 40):
            r.stroke(300 + i, 300, 0)
        self.assertEqual(clicks(r.log()), ["down canvas 300 300"])
        r.lift()
        log = r.log()
        self.assertEqual(clicks(log), ["up canvas 339 300"])
        self.assertReleased(log)

    def test_bumping_the_mouse_while_drawing(self):
        r = self.r
        r.hover(300, 300)
        r.press(300, 300)
        for i in range(1, 30):
            r.stroke(300 + 2 * i, 300, 20000 + i)
            r.do(f"ptr motion {500 + i} 500")
        r.lift()
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 358 300"])
        self.assertGreaterEqual({p[1] for p in packets(log) if p[0] == 1}, {20000 + i for i in range(1, 30)})
        self.assertReleased(log)

    def test_popup_under_the_pen(self):
        """KWin refocuses before it sends the release: out, in, up."""
        r = self.r
        r.tell("popup on press")
        r.hover(300, 300)
        r.press(300, 300)
        time.sleep(0.2)
        r.do("pen out", "pen frame", "pen in", "pen frame", "pen up", "pen pressure 0", "pen frame")
        log = r.log()
        self.assertEqual([line.split()[0] for line in clicks(log)], ["down", "up"])
        self.assertReleased(log)


class LostRelease(Rig):
    """The pen changes surface while down. Compositors then send no release to Xwayland,
    whose button 1 stays pressed and hides every mouse click."""

    def lose(self):
        self.r.hover(300, 300)
        self.r.press(300, 300)
        self.r.stroke(310, 310)
        self.r.leave()

    def test_mouse_works_after_the_pen(self):
        r = self.r
        self.lose()
        time.sleep(0.2)
        r.log()
        self.assertEqual(r.manager("mask"), "mask 1", "Xwayland changed. This workaround may be obsolete.")
        for x in (500, 510, 520):
            r.click(x, 500)
        log = r.log()
        self.assertEqual([c for c in clicks(log) if " 500" in c],
                         [f"{a} canvas {x} 500" for x in (500, 510, 520) for a in ("down", "up")])
        self.assertReleased(log)

    def test_mouse_click_in_another_application(self):
        """The recovery must not turn someone else's click into one on the canvas."""
        r = self.r
        self.lose()
        time.sleep(0.2)
        r.manager("foreign 400 300 200 200")
        r.focus("canvas")
        r.do("ptr motion 390 350")
        r.log()
        for x, y in ((450, 350), (1500, 900)):
            r.click(x, y)
        self.assertEqual(clicks(r.log()), [])

    def test_queued_events(self):
        """The application was busy during the loss, the mouse click and the next stroke."""
        r = self.r
        r.hover(300, 300)
        r.log()
        r.tell("block 600", wait=False)
        time.sleep(0.05)
        r.press(300, 300)
        r.leave()
        time.sleep(0.05)
        r.click(500, 500)
        time.sleep(0.05)
        r.hover(600, 400)
        r.press(600, 400)
        r.lift()
        r.app.until("done")
        log = r.log()
        self.assertEqual([c for c in clicks(log) if c.startswith("down")],
                         ["down canvas 300 300", "down canvas 500 500", "down canvas 600 400"])
        self.assertEqual(len(clicks(log)), 6)
        self.assertReleased(log)

    def test_release_consumed_without_leaving(self):
        """A stroke that ends on a title bar: no release and no notice."""
        r = self.r
        r.hover(300, 300)
        r.press(300, 300)
        r.stroke(310, 310)
        time.sleep(0.1)
        for i in range(20):
            r.stroke(400 + i, 400, 0)
        r.log()
        for i in range(5):
            r.stroke(430 + i, 430, 0)
        log = r.log()
        self.assertEqual(held(log), [])
        self.assertReleased(log)
        r.click(500, 500)
        self.assertEqual(clicks(r.log()), ["down canvas 500 500", "up canvas 500 500"])

    def test_silent_loss(self):
        """The pen went out of range after that. The mouse is the first sign of life."""
        r = self.r
        r.hover(300, 300)
        r.press(300, 300)
        time.sleep(0.4)
        r.log()
        r.do("ptr motion 499 500")
        r.click(500, 500)
        log = r.log()
        self.assertEqual(clicks(log)[-2:], ["down canvas 500 500", "up canvas 500 500"])
        self.assertReleased(log)

    def test_late_release_is_not_a_second_one(self):
        r = self.r
        self.lose()
        time.sleep(0.2)
        r.log()
        r.do("pen in", "pen frame")
        r.do("pen up", "pen frame")
        log = r.log()
        self.assertEqual(clicks(log), [])
        self.assertEqual(r.manager("mask"), "mask 0")
        r.click(500, 500)
        r.tap(520, 500)
        self.assertEqual(clicks(r.log()), ["down canvas 500 500", "up canvas 500 500",
                                           "down canvas 520 500", "up canvas 520 500"])

    def test_mouse_reaches_the_window_under_it(self):
        r = self.r
        r.tell("palette 1000 200 200 300")
        r.focus("canvas")
        self.lose()
        time.sleep(0.2)
        r.do("ptr motion 1050 250")
        r.click(1060, 260)
        log = r.log()
        self.assertEqual([c for c in clicks(log) if "palette" in c], ["down palette 1060 260", "up palette 1060 260"])
        self.assertReleased(log)

    def test_hover_does_not_drag(self):
        r = self.r
        self.lose()
        r.log()
        time.sleep(0.2)
        r.hover(400, 400)
        time.sleep(0.2)
        for i in range(10):
            r.stroke(410 + i, 410, 0)
        r.log()
        for i in range(10):
            r.stroke(430 + i, 430, 0)
        log = r.log()
        self.assertEqual(held(log), [])
        self.assertEqual({p[0] for p in packets(log)}, {0})
        self.assertReleased(log)

    def test_first_tap_after_return(self):
        r = self.r
        self.lose()
        time.sleep(0.2)
        r.hover(400, 400)
        time.sleep(0.1)
        r.stroke(401, 401, 0)
        r.log()
        for x in (500, 520):
            r.press(x, 500, 20000)
            r.stroke(x + 10, 500, 25000)
            r.lift()
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 500 500", "up canvas 510 500",
                                       "down canvas 520 500", "up canvas 530 500"])
        self.assertEqual([p[0] for p in packets(log) if p[1] == 25000], [1, 1])
        self.assertReleased(log)

    def test_window_move_ends(self):
        """Wine polls the X button state until the release. It never came."""
        r = self.r
        r.tell("drag moves")
        r.hover(300, 300)
        r.press(300, 300)
        r.wm.until("moveresize", timeout=5)
        r.leave()
        time.sleep(0.2)
        r.do("ptr enter 500 500")
        r.do("ptr motion 510 510")
        self.assertIn("move finished", r.app.until("move finished", timeout=5))
        r.click(520, 520)
        self.assertReleased(r.log())

    def test_lost_barrel_button(self):
        r = self.r
        r.hover(300, 300)
        r.do(f"pen button {STYLUS2} 1", "pen frame")
        r.leave()
        time.sleep(0.2)
        r.log()
        r.click(500, 500, RIGHT)
        log = r.log()
        self.assertEqual([c for c in clicks(log) if " 500" in c], ["rdown canvas 500 500", "rup canvas 500 500"])
        self.assertReleased(log)


class StuckMouse(Rig):
    """The mirror image: the mouse left with its button down.
    The application first gets the release it is still waiting for."""

    def setUp(self):
        super().setUp()
        self.r.do("ptr motion 300 300", f"ptr button {LEFT} 1")
        time.sleep(0.02)
        self.r.do("ptr leave")
        self.r.log()

    def test_pen_click(self):
        r = self.r
        r.hover(400, 400)
        r.tap(400, 400)
        r.tap(420, 420)
        log = r.log()
        self.assertEqual(clicks(log), ["up canvas 400 400", "down canvas 400 400", "up canvas 400 400",
                                       "down canvas 420 420", "up canvas 420 420"])
        self.assertReleased(log)
        # Xwayland releases the forgotten button when the pointer returns. That is old news.
        r.do("ptr enter 500 500")
        r.click(510, 510)
        self.assertEqual(clicks(r.log()), ["down canvas 510 510", "up canvas 510 510"])

    def test_pen_presses_a_palette_button_over_the_canvas(self):
        r = self.r
        r.tell("palette 500 200 200 300")
        r.focus("canvas")
        r.log()
        r.hover(550, 250)
        r.tap(550, 250)
        self.assertEqual(clicks(r.log()), ["up canvas 550 250", "down palette 550 250", "up palette 550 250"])


class Windows(Rig):
    def test_stroke_right_after_a_palette(self):
        """The first stroke after a palette click lost its pressure."""
        r = self.r
        r.tell("palette 1000 200 200 300")
        r.focus("palette")
        r.hover(300, 300)
        r.press(300, 300, 20000)
        r.stroke(310, 310, 21000)
        r.focus("canvas")
        r.stroke(320, 320, 22000)
        r.lift()
        log = r.log()
        self.assertEqual({p[1] for p in packets(log) if p[0] == 1} & {20000, 21000, 22000}, {20000, 21000, 22000})
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 320 320"])

    def test_stroke_that_activates_the_application(self):
        r = self.r
        r.manager("foreign 1200 700 100 100")
        r.focus("foreign")
        self.assertNotIn("foreground=canvas", r.log()[-1])
        r.hover(300, 300)
        r.press(300, 300, 20000)
        r.focus("canvas")
        r.stroke(310, 310, 21000)
        r.stroke(320, 320, 22000)
        r.lift()
        log = r.log()
        self.assertEqual([p[0] for p in packets(log) if p[1] in (21000, 22000)][:2], [1, 1])
        self.assertEqual(packets(log)[-1][:2], (0, 0))
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 320 320"])

    def test_palette_press_sends_no_packets_to_the_canvas(self):
        r = self.r
        r.tell("palette 300 300 200 300")
        r.focus("palette")
        r.log()
        r.hover(350, 350)
        r.tap(350, 350)
        log = r.log()
        self.assertEqual(clicks(log), ["down palette 350 350", "up palette 350 350"])
        self.assertEqual(packets(log), [])

    def test_disabled_canvas_gets_no_packets(self):
        r = self.r
        r.tell("palette 1000 200 200 300")
        r.focus("palette")
        r.tell("disable")
        r.log()
        r.hover(300, 300)
        r.tap(300, 300)
        self.assertEqual(packets(r.log()), [])

    def test_second_context_does_not_steal_the_pen(self):
        r = self.r
        r.tell("palette 1000 200 200 300")
        r.tell("context palette")
        for name, x in (("canvas", 300), ("palette", 1050), ("canvas", 400)):
            r.focus(name)
            r.log()
            r.hover(x, 300)
            r.press(x, 300, 23000)
            r.lift()
            self.assertIn((1, 23000), {p[:2] for p in packets(r.log(), name)}, name)
        r.tell("close palette")
        r.focus("canvas")
        r.log()
        r.press(500, 300, 24000)
        r.lift()
        self.assertIn((1, 24000), {p[:2] for p in packets(r.log())})

    def test_no_click_through_another_application(self):
        """An always-on-top reference viewer covers part of the canvas."""
        r = self.r
        r.manager("foreign 400 300 200 200")
        r.focus("canvas")
        r.log()
        r.hover(450, 350)
        r.tap(450, 350)
        r.tap(460, 360)
        self.assertEqual(clicks(r.log()), [])
        r.manager("hide")
        r.tap(470, 370)
        self.assertEqual(clicks(r.log()), ["down canvas 470 370", "up canvas 470 370"])


class Busy(Rig):
    def test_taps_while_only_keys_are_polled(self):
        """Wine then handles raw pen events long before the ordinary clicks."""
        r = self.r
        r.hover(300, 300)
        r.log()
        r.tell("keys only 400", wait=False)
        time.sleep(0.05)
        for x in (300, 320, 340, 360):
            r.tap(x, 300)
            time.sleep(0.03)
        r.app.until("done")
        log = r.log()
        self.assertEqual(clicks(log), [f"{a} canvas {x} 300" for x in (300, 320, 340, 360) for a in ("down", "up")])
        self.assertReleased(log)

    def test_taps_while_the_application_is_blocked(self):
        r = self.r
        r.hover(300, 300)
        r.log()
        r.tell("block 400", wait=False)
        time.sleep(0.05)
        for x in (300, 320, 340, 360):
            r.tap(x, 300)
            r.click(x, 350)
        r.app.until("done")
        log = r.log()
        self.assertEqual(clicks(log), [f"{a} canvas {x} {y}" for x in (300, 320, 340, 360) for y in (300, 350)
                                       for a in ("down", "up")])
        self.assertReleased(log)


class Eraser(Rig):
    def test_eraser_and_pen(self):
        r = self.r
        for tool, status in (("pen", 0), ("eraser", 16), ("pen", 0)):
            r.hover(300, 300, tool)
            r.press(300, 300, 20000, tool)
            r.stroke(310, 310, 21000, tool)
            r.lift(tool)
            r.leave(tool)
            log = r.log()
            self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 310 310"], tool)
            hit = [p for p in packets(log) if p[1] == 21000]
            self.assertTrue(hit, tool)
            self.assertEqual(hit[0][0], 1, tool)
            self.assertEqual(hit[0][5] & 16, status, tool)
            self.assertReleased(log)

    def test_eraser_tap_keeps_the_lost_release_of_the_pen(self):
        r = self.r
        r.hover(300, 300)
        r.press(300, 300)
        r.leave()
        time.sleep(0.1)
        r.hover(400, 400, "eraser")
        r.tap(400, 400, tool="eraser")
        r.leave("eraser")
        r.do("pen in", "pen up", "pen frame")
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 300 300",
                                       "down canvas 400 400", "up canvas 400 400"])
        self.assertReleased(log)

    def test_eraser_while_the_pen_seems_down(self):
        """One hand holds one pen. Turning it over ends the stroke."""
        r = self.r
        r.hover(300, 300)
        r.press(300, 300)
        r.stroke(310, 310)
        r.hover(400, 400, "eraser")
        r.tap(400, 400, tool="eraser")
        log = r.log()
        self.assertEqual([line.split()[0] for line in clicks(log)], ["down", "up", "down", "up"])
        self.assertReleased(log)

    def test_eraser_without_a_release(self):
        r = self.r
        r.hover(300, 300, "eraser")
        r.press(300, 300, 20000, "eraser")
        r.leave("eraser")
        time.sleep(0.2)
        r.hover(400, 400)
        r.log()
        r.tap(420, 420)
        log = r.log()
        self.assertEqual(clicks(log)[-2:], ["down canvas 420 420", "up canvas 420 420"])
        self.assertReleased(log)


class OriginalPath(Rig):
    """CSP_BRIDGE_XI2=0 turns the workaround off."""
    extra = {"CSP_BRIDGE_XI2": "0"}

    def test_stroke_and_click(self):
        r = self.r
        r.hover(300, 300)
        r.press(300, 300, 20000)
        r.stroke(310, 310, 21000)
        r.lift()
        r.click(500, 500)
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 310 310",
                                       "down canvas 500 500", "up canvas 500 500"])
        self.assertIn(21000, {p[1] for p in packets(log)})


class Launcher(unittest.TestCase):
    """Bridge starts "Paint" with the private driver, and the observer writes the log."""

    def test_launch_and_diagnostics(self):
        work = self.enterContext(tempfile.TemporaryDirectory(prefix="csp-rig-home-", ignore_cleanup_errors=True))
        home = Path(work)
        folder = home / ".local/share/csp-2.0"
        folder.mkdir(parents=True)
        (folder / "prefix").symlink_to(prefix)
        r = rig.Rig(tools, WINE, folder / "prefix", app=False)
        self.addCleanup(r.close)
        env = r.env | {"HOME": work, "PATH": f"{Path(WINE).parent}:{os.environ['PATH']}", "RIG_KEEP": "1"}
        for name in ("XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "CSP_BRIDGE_XI2"):
            env.pop(name, None)
        script = ("import sys; from pathlib import Path; from unittest.mock import patch\n"
                  "from bridge import __main__, wintab\n"
                  f"with patch.object(wintab, 'runner', return_value=Path({str(WINE)!r})): sys.exit(__main__.entry())")

        def bridge(*args):
            return sp.run([sys.executable, "-B", "-c", script, *args], env=env, capture_output=True, text=True,
                          cwd=Path(__file__).resolve().parents[1], timeout=60)

        self.assertIn("first", bridge("paint").stderr)      # Install Clip Studio first
        base = folder / "prefix/drive_c/Program Files/CELSYS"
        self.addCleanup(shutil.rmtree, base, True)
        paint = base / "CLIP STUDIO 1.5/CLIP STUDIO PAINT/CLIPStudioPaint.exe"
        studio = base / "CLIP STUDIO 1.5/CLIP STUDIO/CLIPStudio.exe"
        paint.parent.mkdir(parents=True)
        studio.parent.mkdir(parents=True)
        studio.touch()
        if not rig.build_paint(paint):
            self.skipTest("winegcc cannot build Windows executables here")
        self.assertIn("Diagnostics on", bridge("diagnostics", "on").stdout)
        self.assertEqual(bridge("paint").returncode, 0)
        busy = bridge("backup")                              # still starting
        self.assertIn("Close Paint", busy.stderr)

        log = home / ".local/state/csp-bridge/2.0/paint.log"
        self.addCleanup(sp.run, [str(Path(WINE).with_name("wineserver")), "-k"], env=env)
        end = time.monotonic() + 30
        while time.monotonic() < end and not (log.is_file() and "reply_ms" in log.read_text()):
            time.sleep(0.2)
        r.focus("canvas")
        r.hover(300, 300)
        end = time.monotonic() + 20
        while time.monotonic() < end and not re.search("lost_release=[1-9]", log.read_text()):
            r.press(300, 300)
            for i in range(20):
                r.stroke(300 + i, 300)
            r.lift()
            r.press(300, 300)
            r.leave()
            time.sleep(0.5)
            r.hover(300, 300)
        text = log.read_text()
        if os.environ.get("BRIDGE_RIG_LOG"):
            print(text)
        self.assertRegex(text, r"pen_activity .* pressure_samples=[1-9]")
        self.assertRegex(text, r"wine_pressure=[1-9]")
        self.assertRegex(text, r"lost_release=[1-9]")
        self.assertNotIn("pressure_missing", text)
        self.assertNotIn("monitor_unavailable", text)
        self.assertIn("Diagnostics off", bridge("diagnostics", "off").stdout)


class Random(Rig):
    """Any mix of input must leave no button behind and both devices working."""

    def play(self, seed):
        r, rng = self.r, random.Random(seed)
        r.tell("palette 700 200 300 300")
        r.log()
        places = []

        def place():
            places.append((rng.randrange(120, 880), rng.randrange(120, 680)))
            return places[-1]

        for _ in range(40):
            action = rng.choice(("tap", "stroke", "click", "right", "barrel", "lose", "lose barrel", "eraser",
                                 "leave", "focus", "busy", "stuck mouse", "bump"))
            tool = "eraser" if action == "eraser" else "pen"
            x, y = place()
            if action in ("tap", "eraser"):
                r.hover(x, y, tool)
                r.tap(x, y, tool=tool)
            elif action in ("stroke", "lose", "bump"):
                r.hover(x, y)
                r.press(x, y)
                for i in range(rng.randrange(8)):
                    r.stroke(x + i, y, 20000)
                    if action == "bump":
                        r.do(f"ptr motion {x} {y + i}")
                if action != "lose":
                    r.lift()
                elif rng.random() < 0.7:
                    r.leave()
                    time.sleep(rng.choice((0, 0.05, 0.3)))
            elif action in ("click", "right"):
                r.click(x, y, RIGHT if action == "right" else LEFT)
            elif action in ("barrel", "lose barrel"):
                r.hover(x, y)
                r.do(f"pen button {STYLUS2} 1", "pen frame")
                if action == "barrel":
                    r.do(f"pen button {STYLUS2} 0", "pen frame")
                else:
                    r.leave()
            elif action == "leave":
                r.do("pen up", "pen out", "pen frame")
            elif action == "focus":
                r.manager("focus " + rng.choice(("canvas", "palette", "none")))
            elif action == "busy":
                r.tell("block 60", wait=False)
            else:
                r.do(f"ptr motion {x} {y}", f"ptr button {LEFT} 1")
                time.sleep(0.01)    # Xwayland drops a press that it handles together with the leave.
                r.do("ptr leave")
                r.hover(x, y)
                r.tap(x, y)
                r.do(f"ptr enter {x} {y}")
        # Put both devices down properly, then use each once.
        for tool in ("pen", "eraser"):
            r.do(f"{tool} in", f"{tool} up", f"{tool} button {STYLUS2} 0", f"{tool} frame", f"{tool} out", f"{tool} frame")
        r.do("ptr enter 300 300")
        time.sleep(0.3)
        r.focus("canvas")
        log = r.log()
        self.assertReleased(log)
        self.assertEqual(r.manager("mask"), "mask 0")
        # Every click is one that was made, where it was made, and each press ends.
        events = [line.split() for line in clicks(log)]
        for kind in ("down", "rdown"):
            made = [(int(x), int(y)) for name, _, x, y in events if name == kind]
            self.assertLessEqual(len(made), len(places))
            for x, y in made:
                self.assertTrue(any(abs(x - a) < 3 and abs(y - b) < 2 for a, b in places), (kind, x, y))
            self.assertEqual(len(made), sum(e[0] == kind.replace("down", "up") for e in events))
        self.assertEqual(packets(log)[-1][0], 0)
        r.click(300, 300)
        r.hover(400, 400)
        r.press(400, 400, 22222)
        r.lift()
        log = r.log()
        self.assertEqual(clicks(log), ["down canvas 300 300", "up canvas 300 300",
                                       "down canvas 400 400", "up canvas 400 400"])
        self.assertIn((1, 22222), {p[:2] for p in packets(log)})
        r.tell("close palette")

    def test_random_sessions(self):
        first = int(os.environ.get("BRIDGE_RIG_FIRST_SEED", 0))
        for seed in range(first, first + int(os.environ.get("BRIDGE_RIG_SEEDS", 3))):
            with self.subTest(seed=seed):
                self.play(seed)


if __name__ == "__main__":
    unittest.main()
