"""Simulated pen display: a tiny Wayland compositor, real Xwayland, real Wine.

Nothing here touches the desktop session. The compositor uses a private
XDG_RUNTIME_DIR, Xwayland picks its own display number and Wine gets its own
prefix. See docs/TESTING.md."""
import os
from pathlib import Path
import queue
import shutil
import subprocess as sp
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parent
PROTOCOLS = Path("/usr/share/wayland-protocols")
XML = {"xdg-shell": PROTOCOLS / "stable/xdg-shell/xdg-shell.xml",
       "tablet": PROTOCOLS / "unstable/tablet/tablet-unstable-v2.xml"}
TOOLS = ("cc", "winegcc", "wayland-scanner", "Xwayland")
LEFT, RIGHT = 0x110, 0x111
STYLUS, STYLUS2 = 0x14b, 0x14c


def missing():
    """What keeps the rig from being built, or an empty list."""
    return [t for t in TOOLS if not shutil.which(t)] + [str(p) for p in XML.values() if not p.is_file()]


def build(folder):
    folder = Path(folder)
    sources = []
    for name, xml in XML.items():
        sp.run(["wayland-scanner", "server-header", xml, folder / f"{name}-protocol.h"], check=True)
        sp.run(["wayland-scanner", "private-code", xml, folder / f"{name}-protocol.c"], check=True)
        sources.append(folder / f"{name}-protocol.c")
    # -std=gnu17: the no-op request handlers rely on unprototyped functions.
    sp.run(["cc", "-std=gnu17", "-O1", f"-I{folder}", HERE / "compositor.c", *sources,
            "-lwayland-server", "-lm", "-o", folder / "compositor"], check=True)
    sp.run(["cc", "-O1", HERE / "wm.c", "-lX11", "-o", folder / "wm"], check=True)
    sp.run(["winegcc", "-m64", "-O1", HERE / "canvas.c", "-o", "canvas.exe", "-luser32"], cwd=folder, check=True)


def build_paint(target):
    """The test application as a real Windows executable, under Paint's name."""
    return not sp.run(["winegcc", "-b", "x86_64-windows", "-O1", HERE / "canvas.c", "-o", target, "-luser32"],
                      stdout=sp.DEVNULL, stderr=sp.DEVNULL).returncode


class Process:
    """A helper with line-based input and output."""

    def __init__(self, args, env, **kw):
        self.child = sp.Popen([str(a) for a in args], env=env, stdin=sp.PIPE, stdout=sp.PIPE,
                              stderr=sp.DEVNULL, text=True, bufsize=1, **kw)
        self.lines = queue.Queue()
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self):
        for line in self.child.stdout:
            self.lines.put(line.strip())

    def send(self, line):
        self.child.stdin.write(line + "\n")

    def until(self, *answers, timeout=30):
        """All lines up to and including one that starts with an expected answer."""
        seen = []
        end = time.monotonic() + timeout
        while True:
            try:
                seen.append(self.lines.get(timeout=max(0, end - time.monotonic())))
            except queue.Empty:
                raise TimeoutError(f"No {answers} from {self.child.args[0]}. Got {seen[-20:]}") from None
            if seen[-1].startswith(answers):
                return seen

    def close(self):
        if self.child.poll() is None:
            self.child.terminate()
            try:
                self.child.wait(5)
            except sp.TimeoutExpired:
                self.child.kill()
                self.child.wait()
        self.reader.join(5)
        self.child.stdin.close()
        self.child.stdout.close()


class Rig:
    """One display, one window manager and, unless app is False, the test application."""

    def __init__(self, tools, wine, prefix, app=True, **extra):
        self.stack = []
        self.tmp = tempfile.TemporaryDirectory(prefix="csp-rig-")
        run = Path(self.tmp.name)
        env = {"PATH": os.environ["PATH"], "HOME": str(run), "XDG_RUNTIME_DIR": str(run),
               "LANG": "C.UTF-8", "WAYLAND_DISPLAY": "rig"}
        try:
            self.compositor = self._start([tools / "compositor", "rig"], env)
            self.compositor.until("ready")
            read, write = os.pipe()
            with open(run / "xwayland.log", "w") as log:
                self.stack.append(server := sp.Popen(
                    ["Xwayland", "-displayfd", str(write), "-shm", "-geometry", "1920x1080", "-noreset", "-ac"],
                    env=env, pass_fds=[write], stdin=sp.DEVNULL, stdout=log, stderr=log))
            os.close(write)
            with open(read) as stream:
                number = stream.readline().strip()
            if not number:
                raise RuntimeError("Xwayland did not start: " + (run / "xwayland.log").read_text()[-500:])
            self.server = server
            env = {k: v for k, v in env.items() if k != "WAYLAND_DISPLAY"} | {"DISPLAY": ":" + number}
            self.wm = self._start([tools / "wm"], env)
            self.wm.until("ready")
            self.wine = Path(wine)
            self.env = env | {"WINEPREFIX": str(prefix), "WINEDEBUG": "-all", "CSP_BRIDGE_XI2": "1",
                              "WINEDLLOVERRIDES": "winemenubuilder.exe,mscoree,mshtml="} | extra
            if not app:
                return
            self.app = self._start([wine, tools / "canvas.exe.so"], self.env)
            self.app.until("ready", timeout=60)
            self.do("sleep 100")
            self.log()
        except BaseException:
            self.close()
            raise

    def _start(self, args, env):
        p = Process(args, env)
        self.stack.append(p)
        return p

    def do(self, *commands):
        """Send compositor commands in one flush, like one frame of a real compositor."""
        self.compositor.send("; ".join(commands))
        if self.compositor.until("ok", "error")[-1] != "ok":
            raise RuntimeError(f"The compositor rejected {commands}")

    def manager(self, line):
        self.wm.send(line)
        return self.wm.until("ok", "error", "mask")[-1]

    def focus(self, name):
        if self.manager("focus " + name) != "ok":
            raise RuntimeError("No window " + name)
        time.sleep(0.15)

    def tell(self, line, wait=True):
        self.app.send(line)
        if wait:
            return self.app.until("done")[:-1]

    def log(self):
        """What the application received since the previous call. The last line is its state."""
        time.sleep(0.12)
        self.app.send("state")
        lines = self.app.until("state")
        self.app.until("done")
        return [line for line in lines if line != "done"]

    # Whole gestures, with the event order KWin and Mutter use.
    def hover(self, x, y, tool="pen", enter=True):
        if enter:
            self.do(f"{tool} in", f"{tool} motion {x} {y}", f"{tool} tilt 12 -7", f"{tool} frame")
        self.do(f"{tool} motion {x + 1} {y}", f"{tool} frame")
        time.sleep(0.01)

    def press(self, x, y, pressure=30000, tool="pen"):
        self.do(f"{tool} motion {x} {y}", f"{tool} down", f"{tool} pressure {pressure}", f"{tool} frame")

    def stroke(self, x, y, pressure=30000, tool="pen"):
        self.do(f"{tool} motion {x} {y}", f"{tool} pressure {pressure}", f"{tool} frame")
        time.sleep(0.008)

    def lift(self, tool="pen"):
        self.do(f"{tool} up", f"{tool} pressure 0", f"{tool} frame")

    def leave(self, tool="pen"):
        self.do(f"{tool} out", f"{tool} frame")

    def tap(self, x, y, **kw):
        self.press(x, y, **kw)
        self.lift(kw.get("tool", "pen"))

    def click(self, x, y, button=LEFT):
        self.do(f"ptr motion {x} {y}")
        self.do(f"ptr button {button} 1")
        self.do(f"ptr button {button} 0")

    def close(self):
        for p in reversed(self.stack):
            if isinstance(p, Process):
                p.close()
            elif p.poll() is None:
                p.terminate()
                p.wait(10)
        self.tmp.cleanup()
