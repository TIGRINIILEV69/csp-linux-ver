"""One Wine prefix per perpetual release. Independent of Qt and usable from a terminal."""
from __future__ import annotations

import fcntl
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import tempfile
from contextlib import contextmanager
from urllib.parse import unquote
from urllib.request import build_opener, HTTPRedirectHandler

HOME = Path.home()
DATA = Path(os.environ.get("XDG_DATA_HOME") or HOME / ".local/share")
ROOT = DATA / "csp-bridge"
CACHE = Path(os.environ.get("XDG_CACHE_HOME") or HOME / ".cache") / "csp-bridge"
CONFIG = Path(os.environ.get("XDG_CONFIG_HOME") or HOME / ".config") / "csp-bridge"
RELEASES = {"2.0": "2.0.6", "1.0": "1.13.2", "3.0": "3.0.8", "4.0": "4.0.10", "5.0": "5.0.4"}
CSP206 = "eda9635af9308ea38a2287d4936d360b0e2222aeaac41c1807c43c2b682a3c4c"
GECKO = {
    "x86": "26cecc47706b091908f7f814bddb074c61beb8063318e9efc5a7f789857793d6",
    "x86_64": "e590b7d988a32d6aa4cf1d8aa3aa3d33766fdd4cf4c89c2dcc2095ecb28d066f",
}
OVERRIDES = ("winemenubuilder.exe,mscoree=;concrt140,msvcp140,msvcp140_1,msvcp140_2,"
             "msvcp140_atomic_wait,msvcp140_codecvt_ids,vcruntime140,vcruntime140_1=n,b")
ASSETS = "https://assets.clip-studio.com/en-us/"
# The browser may add login-sharing parameters. Keep the original URL intact.
MATERIAL = re.compile(
    r"clipstudio://assets\.clip-studio\.com/materialdownload/([0-9]{1,14})"
    r"(?:,|%2[cC])([a-fA-F0-9-]{32,40})(?:\?[a-zA-Z0-9._~%&=+,:/@?-]{1,4096})?"
)


def material_id(url: str) -> str:
    match = MATERIAL.fullmatch(url)
    if (not match or not re.fullmatch(r"[a-fA-F0-9]{32}", match[2].replace("-", ""))
            or re.search(r"%(?![0-9a-fA-F]{2})", url)
            or re.search(r'[\x00-\x1f\x7f"\\]', unquote(url))):
        raise ValueError("Only official Clip Studio Assets material download links are supported.")
    return match[1]


def replace_file(path, data, mode=0o600):
    """Write a file completely or leave the old one."""
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        try:
            f.write(data)
            f.close()
            os.chmod(f.name, mode)
            os.replace(f.name, path)
        except BaseException:
            os.unlink(f.name)
            raise


def selected() -> str:
    try:
        version = (CONFIG / "active").read_text().strip()
        if version in RELEASES:
            return version
    except FileNotFoundError:
        pass
    return next((v for v in RELEASES if Profile(v).ready), "2.0")


def select(version: str):
    if version not in RELEASES:
        raise ValueError("Unknown Clip Studio release")
    CONFIG.mkdir(mode=0o700, parents=True, exist_ok=True)
    replace_file(CONFIG / "active", version.encode())


def tail(stream, size=65536):
    """The end of a file. Long logs have their reason there."""
    stream.seek(max(0, stream.seek(0, os.SEEK_END) - size))
    return stream.read().decode(errors="replace").strip()


def command(args, **kw):
    # Wine background services can inherit a pipe and keep communicate() waiting
    # after the installer exits. Regular temporary files have no such EOF wait.
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        try:
            result = sp.run(args, stdout=out, stderr=err, stdin=sp.DEVNULL,
                            timeout=kw.pop("timeout", 60), **kw)
        except sp.TimeoutExpired:
            raise RuntimeError(f"{Path(args[0]).name} timed out. Check for an open dialog.") from None
        if result.returncode:
            lines = (tail(err) or tail(out)).splitlines()
            reason = lines[-1][:250] if lines else "Check your installation and try again."
            raise RuntimeError(f"{Path(args[0]).name} exited with code {result.returncode}. {reason}")
        out.seek(0)
        return out.read(65536).decode(errors="replace").strip()


class DirectOnly(HTTPRedirectHandler):
    def redirect_request(self, *args, **kw):
        raise RuntimeError("The vendor changed its download address. Check the official downloads page.")


def fetch(url, digest, report):
    name = url.rsplit("/", 1)[-1]
    CACHE.mkdir(mode=0o700, parents=True, exist_ok=True)
    dest = CACHE / name
    if digest and dest.is_file():
        with dest.open("rb") as f:
            if hashlib.file_digest(f, "sha256").hexdigest() == digest:
                return dest
    report(f"Downloading {name}")
    h = hashlib.sha256()
    temp = None
    try:
        with build_opener(DirectOnly()).open(url, timeout=60) as response, \
                tempfile.NamedTemporaryFile(dir=CACHE, delete=False) as f:
            temp = Path(f.name)
            size = int(response.headers.get("Content-Length", 0))
            while chunk := response.read(1024 * 1024):
                if f.tell() > 2 * 1024**3:
                    raise RuntimeError("Unexpected installer size.")
                h.update(chunk)
                f.write(chunk)
                progress = f"{100 * f.tell() // size}%" if size else f"{f.tell() // 1024**2} MiB"
                report(f"Downloading {name}  ·  {progress}")
            if (size and f.tell() != size) or (digest and h.hexdigest() != digest):
                raise RuntimeError(f"Download verification failed for {name}.")
        temp.replace(dest)
        return dest
    finally:
        if temp:
            temp.unlink(missing_ok=True)


class Profile:
    def __init__(self, version):
        self.version = version
        self.release = RELEASES[version]
        # Adopt the original 2.0 installation without moving or copying it.
        self.prefix = (HOME / ".local/share/csp-2.0/prefix" if version == "2.0"
                       else ROOT / "prefixes" / version)
        self.drive = self.prefix / "drive_c"
        base = self.drive / "Program Files/CELSYS/CLIP STUDIO 1.5"
        self.paint = base / "CLIP STUDIO PAINT/CLIPStudioPaint.exe"
        self.studio = base / "CLIP STUDIO/CLIPStudio.exe"
        self.backups = ROOT / "backups" / version
        self.marker = self.prefix / ".bridge-installing"

    @property
    def ready(self):
        return self.paint.is_file() and self.studio.is_file() and not self.marker.exists()

    @property
    def env(self):
        return dict(os.environ, WINEPREFIX=str(self.prefix), WINEDLLOVERRIDES=OVERRIDES,
                    WINEDEBUG="-all")

    def require_wine(self):
        for tool in ("wine", "wineserver", "winepath"):
            if not shutil.which(tool):
                raise RuntimeError(f"Missing {tool}. Install Wine using your distribution’s package manager.")

    def start(self, action, arg=None):
        with self.locked(fcntl.LOCK_SH):
            return self._launch(action, arg)

    def _launch(self, action, arg):
        from . import diagnostics, wintab
        if action == "asset":
            material_id(arg or "")
        if not self.ready:
            raise RuntimeError(f"Install Clip Studio {self.release} first.")
        self.require_wine()
        exe = self.paint if action == "paint" else self.studio
        private = wintab.runner() if action == "paint" else None
        args = [str(private) if private else "wine", str(exe)]
        if action == "asset":
            args += ["-url", arg]
        elif action == "paint" and arg:
            path = Path(arg).resolve(strict=True)
            winepath = str(private.with_name("winepath")) if private else "winepath"
            args.append(command([winepath, "-w", str(path)], env=self.env))
        elif action not in ("paint", "studio"):
            raise ValueError("Unknown application")
        # No shell, no URL in diagnostic files, no inherited terminal.
        env = self.env
        if private:
            env.setdefault("CSP_BRIDGE_XI2", "1")
        logging = action == "paint" and diagnostics.enabled(self)
        if logging and private:
            env["CSP_BRIDGE_WINTAB_COUNTERS"] = str(diagnostics.counters(self))
        child = sp.Popen(args, cwd=exe.parent, env=env, start_new_session=True,
                         stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        if logging:
            diagnostics.start(self, child.pid)
        return child

    def running(self):
        # A new process is called "wine" for half a second or more. Its arguments
        # name the application until Wine clears them, so look at both.
        apps = (b"clipstudio", b"csp_", b"setup.exe")
        prefix = os.fsencode("WINEPREFIX=" + str(self.prefix))
        for proc in Path("/proc").glob("[0-9]*"):
            try:
                name = (proc / "comm").read_bytes().strip().lower()
                if not name.startswith(apps):
                    args = (proc / "cmdline").read_bytes().lower().split(b"\0")[:2]
                    if not name.startswith(b"wine") or not any(
                            re.split(rb"[/\\]", arg)[-1].startswith(apps) for arg in args):
                        continue
                if prefix in (proc / "environ").read_bytes().split(b"\0"):
                    return True
            except OSError:
                continue
        return False

    @contextmanager
    def locked(self, mode):
        CONFIG.mkdir(mode=0o700, parents=True, exist_ok=True)
        with (CONFIG / (self.version + ".lock")).open("a") as lock:
            try:
                fcntl.flock(lock, mode | fcntl.LOCK_NB)
            except BlockingIOError:
                raise RuntimeError("This installation is busy. Please try again shortly.") from None
            yield

    @contextmanager
    def maintenance(self):
        with self.locked(fcntl.LOCK_EX):
            if self.running():
                raise RuntimeError("Close Paint and Clip Studio before changing this installation.")
            yield

    def setup(self, report=print, *, repair=False, local=None):
        self.require_wine()
        with self.maintenance():
            if repair and not self.ready:
                raise RuntimeError("Finish installation before repairing it.")
            if not repair and self.ready:
                raise RuntimeError("Already installed. Use Repair instead.")
            self.prefix.mkdir(mode=0o700, parents=True, exist_ok=True)
            needs_installer = not repair and not (
                self.marker.is_file() and self.marker.read_text() == "installed"
                and self.paint.is_file() and self.studio.is_file())
            if needs_installer:
                if shutil.disk_usage(self.prefix).free < 4 * 1024**3:
                    raise RuntimeError("Free at least 4 GiB before installation.")
                code = self.release.replace(".", "")
                name = f"CSP_{code}w_setup.exe"
                if local:
                    installer = Path(local).resolve(strict=True)
                    if installer.name.lower() != name.lower():
                        raise ValueError(f"Select {name} for this profile.")
                else:
                    installer = fetch(f"https://vd.clipstudio.net/clipcontent/paint/app/{code}/{name}",
                                      CSP206 if code == "206" else None, report)
                self.marker.write_text("installing")
                if not (self.prefix / "system.reg").exists():
                    report("Creating a separate Wine environment")
                    init_env = dict(self.env, WINEDLLOVERRIDES="winemenubuilder.exe,mscoree,mshtml=")
                    command(["wineboot", "-i"], env=init_env, timeout=180)
            self.configure_html(report)
            if needs_installer:
                report(f"Installing Clip Studio {self.release} and its bundled components")
                opts = ["/L1033", "/S", "/v/qn REBOOT=ReallySuppress"] if self.version == "2.0" else []
                command(["wine", str(installer), *opts], env=self.env, timeout=1800)
                self.marker.write_text("installed")
            if not self.paint.is_file() or not self.studio.is_file():
                raise RuntimeError("Setup did not finish. Use the default installation folder and retry.")
            report("Applying application compatibility settings")
            for exe in (self.paint, self.studio):
                key = "HKCU\\Software\\Wine\\AppDefaults\\" + exe.name
                command(["wine", "reg", "add", key, "/v", "Version", "/t", "REG_SZ",
                         "/d", "win81", "/f"], env=self.env)
            self.marker.unlink(missing_ok=True)
            select(self.version)
            report(f"Clip Studio {self.release} is ready")

    def configure_html(self, report):
        for arch, sha in GECKO.items():
            folder = "system32" if arch == "x86_64" else "syswow64"
            tag = f"wine-gecko-2.47.4-{arch}"
            bundled = self.drive / tag
            if (bundled / "xul.dll").exists():
                bits = "64" if arch == "x86_64" else "32"
                command(["wine", "reg", "add", r"HKLM\Software\Wine\MSHTML\2.47.4",
                         "/v", "GeckoPath", "/d", "C:\\" + tag, "/f", "/reg:" + bits], env=self.env)
            elif not Path("/usr/share/wine/gecko", tag, "xul.dll").exists():
                msi = fetch("https://dl.winehq.org/wine/wine-gecko/2.47.4/" + tag + ".msi", sha, report)
                report(f"Installing Wine Gecko ({arch})")
                command(["wine", "msiexec", "/i", str(msi), "/qn"], env=self.env, timeout=240)
            report(f"Registering HTML support ({arch})")
            command(["wine", f"C:\\windows\\{folder}\\regsvr32.exe", "/s", "mshtml.dll"], env=self.env)
