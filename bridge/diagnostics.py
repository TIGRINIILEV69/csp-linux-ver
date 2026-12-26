"""Opt-in local Paint telemetry. The observer never sits in Paint's I/O path."""
import fcntl
import hashlib
from importlib.resources import files
import logging
from logging.handlers import RotatingFileHandler
import os
from pathlib import Path
import re
import selectors
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import time

from . import runtime as rt, wintab

FIELDS = ("reply_ms", "enabled", "focused", "focus_changes", "pen_id", "subscriptions",
          "motion", "pressure_samples", "peak", "redraw")
DRIVER = ("wine_motion", "wine_pressure", "tip_down", "tip_up", "wintab_reads", "wintab_attach",
          "pointer_down", "pointer_up", "recovered_down", "recovered_up", "other_window_pressure",
          "lost_release", "mouse_recovered")
COUNTERS = (6, 8, 10, 11, len(DRIVER))  # by driver revision
EVENTS = ("motion", "focus_changes", "wine_motion", "pointer_down", "pointer_up",
          "recovered_down", "recovered_up", "lost_release", "mouse_recovered")
MAX_LOG = 512 * 1024


def directory(profile):
    state = Path(os.environ.get("XDG_STATE_HOME") or rt.HOME / ".local/state")
    return state / "csp-bridge" / profile.version


def logfile(profile):
    return directory(profile) / "paint.log"


def enabled(profile):
    return (directory(profile) / "enabled").is_file()


def counters(profile):
    return directory(profile) / "wintab"


def is_paint(profile, pid):
    proc = Path("/proc") / str(pid)
    try:
        return ((proc / "comm").read_text().strip().lower() == "clipstudiopaint" and
                os.fsencode("WINEPREFIX=" + str(profile.prefix)) in (proc / "environ").read_bytes().split(b"\0"))
    except OSError:
        return False


def set_enabled(profile, on):
    folder = directory(profile)
    if not on:
        (folder / "enabled").unlink(missing_ok=True)
        return
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    (folder / "enabled").touch(mode=0o600)
    for proc in Path("/proc").glob("[0-9]*"):
        if is_paint(profile, proc.name):
            start(profile, int(proc.name))


def start(profile, pid):
    """Called after Popen, including when a drawing was opened via a desktop entry."""
    if not enabled(profile):
        return
    archive = Path(sys.argv[0]).resolve()
    entry = [str(archive)] if archive.suffix == ".pyz" else ["-m", "bridge"]
    try:
        sp.Popen([sys.executable, *entry, "--version", profile.version, "_watch", str(pid)],
                 start_new_session=True, stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    except OSError:
        pass  # Launching Paint must still succeed if monitoring is unavailable.


def make_logger(profile):
    path = logfile(profile)
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    path.touch(mode=0o600, exist_ok=True)
    path.chmod(0o600)
    logger = logging.Logger("paint", level=logging.INFO)
    sink = RotatingFileHandler(path, maxBytes=MAX_LOG, backupCount=2, encoding="utf-8")
    sink.setFormatter(logging.Formatter("%(asctime)s %(message)s", "%Y-%m-%dT%H:%M:%S%z"))
    logger.addHandler(sink)
    return logger


def probe_binary():
    if not shutil.which("winegcc") or not os.environ.get("DISPLAY"):
        raise RuntimeError("no probe tools")
    code = files("bridge").joinpath("probe.c").read_bytes()
    tag = hashlib.sha256(code + rt.command(["wine", "--version"]).encode()).hexdigest()[:16]
    target = rt.CACHE / ("monitor-" + tag + ".exe.so")
    if not target.is_file():
        rt.CACHE.mkdir(parents=True, mode=0o700, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=rt.CACHE) as tmp:
            Path(tmp, "probe.c").write_bytes(code)
            rt.command(["winegcc", "-m64", "-O2", "probe.c", "-o", "monitor.exe",
                        "-lXdamage", "-lXi", "-lX11", "-luser32"], cwd=tmp, timeout=30)
            Path(tmp, "monitor.exe.so").replace(target)
    return target


def parse_sample(raw):
    # Discard ALL incidental Wine/terminal output. No window titles or paths.
    try:
        values = [int(x) for x in raw.split()]
    except ValueError:
        return None
    if len(values) != len(FIELDS) or any(x < -2 or x > 2**31 for x in values):
        return None
    return dict(zip(FIELDS, values))


def summary(sample, revision=0):
    if sample["reply_ms"] == -2:
        return "window_timeout"
    if sample["reply_ms"] == -1:
        return "no_window"
    if not sample["focused"]:
        return "background"
    if sample["pen_id"] < 0:
        return "no_stylus"
    if sample["pressure_samples"] and revision < 3 and sample["subscriptions"] == 0:
        return "pressure_without_subscription"
    if sample["pressure_samples"] and sample.get("wine_pressure") == 0:
        if sample.get("other_window_pressure", 0) >= sample["pressure_samples"]:
            return "other_window_input"
        return "pressure_missing_in_wine"
    if sample["pressure_samples"] and sample["redraw"] == 0:
        return "pressure_without_redraw"
    if sample["motion"]:
        return "pen_activity"
    return "responsive"


def read_driver(path):
    try:
        with path.open("rb") as stream:
            data = stream.read(4 * len(DRIVER) + 1)
    except OSError:
        return None
    count = len(data) // 4
    return struct.unpack(f"={count}I", data) if len(data) % 4 == 0 and count in COUNTERS else None


def driver_revision(line):
    """Revision of the mapped driver from its path in /proc/PID/maps. 0 is system Wine."""
    if b"/csp-bridge/runners/" not in line:
        return 0
    match = re.search(rb"/wintab-[0-9.]+-r([0-9]+)-", line)
    return int(match[1]) if match else 1


def resources(pid):
    fields = {}
    try:
        for line in Path(f"/proc/{pid}/status").read_text().splitlines():
            if line.startswith(("VmRSS:", "Threads:")):
                key, value, *_ = line.split()
                fields[key.rstrip(":")] = int(value)
    except OSError:
        pass
    return fields


def observe(profile, pid, log):
    counter_path = Path(str(counters(profile)) + "-" + str(pid))
    helper = None
    try:
        private = wintab.runner()
        # A newly spawned Wine loader can have its final process name before
        # winex11 is mapped. Wait in the observer only, never on the GUI thread.
        for _ in range(50):
            mapped = Path(f"/proc/{pid}/maps").read_bytes()
            driver = next((line for line in mapped.splitlines() if line.endswith(b"/winex11.so")), b"")
            if driver or b"/winewayland.so" in mapped:
                break
            time.sleep(0.1)
        revision = driver_revision(driver)
        log.info("start pid=%d release=%s driver_revision=%d", pid, profile.release, revision)
        binary = probe_binary()
        if not is_paint(profile, pid) or not enabled(profile):
            return
        helper = sp.Popen([str(private or "wine"), str(binary), str(pid)], env=profile.env,
                          stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.DEVNULL)
        previous, last, last_log = None, None, 0
        with selectors.DefaultSelector() as sel:
            sel.register(helper.stdout, selectors.EVENT_READ)
            next_report = time.monotonic() + 10
            while enabled(profile) and is_paint(profile, pid):
                if not sel.select(1):
                    if time.monotonic() > next_report:
                        log.info("monitor_timeout")
                        break
                    continue
                line = helper.stdout.readline(256)
                if not line:
                    log.info("monitor_exited")
                    break
                sample = parse_sample(line)
                if not sample:
                    continue
                now = time.monotonic()
                next_report = now + 10
                current = read_driver(counter_path)
                if current is not None:
                    old_counts = previous or (0,) * len(DRIVER)
                    sample.update(zip(DRIVER, ((v - old) % 2**32 for v, old in zip(current, old_counts))))
                previous = current
                state = summary(sample, revision)
                signature = (state, sample["pen_id"], sample["subscriptions"], sample["enabled"])
                if (signature != last or any(sample.get(key) for key in EVENTS) or
                        sample["reply_ms"] > 100 or now - last_log >= 30):
                    sample.update(resources(pid))
                    log.info("%s %s", state, " ".join(f"{k}={v}" for k, v in sample.items()))
                    last, last_log = signature, now
    except (OSError, RuntimeError, sp.SubprocessError) as exc:
        log.info("monitor_unavailable reason=%s", type(exc).__name__)
    finally:
        if helper:
            if helper.poll() is None:
                helper.terminate()
                try:
                    helper.wait(timeout=2)
                except sp.TimeoutExpired:
                    helper.kill()
                    helper.wait()
            helper.stdout.close()
        counter_path.unlink(missing_ok=True)
        log.info("stop pid=%d", pid)


def watch(profile, pid):
    os.umask(0o077)
    if not enabled(profile):
        return
    # Wine may still be starting its loader when the launcher returns.
    for _ in range(50):
        if is_paint(profile, pid):
            break
        if not Path(f"/proc/{pid}").exists():
            return
        time.sleep(0.1)
    else:
        return
    with (directory(profile) / "monitor.lock").open("a") as lock:
        # A previous observer can take up to a second to see Paint close.
        for _ in range(25):
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                time.sleep(0.1)
        else:
            return
        if not is_paint(profile, pid) or not enabled(profile):
            return
        log = make_logger(profile)
        try:
            observe(profile, pid, log)
        finally:
            for handler in log.handlers:
                handler.close()
