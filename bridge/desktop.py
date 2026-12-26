"""User-scoped desktop entries, including CELSYS's browser callback."""
import os
from importlib.resources import files
from pathlib import Path
import shutil
import sys
import subprocess as sp
import tempfile
import zipfile
from .runtime import DATA, ROOT, CONFIG, command

SCHEME = "x-scheme-handler/clipstudio"
HANDLER = "csp-bridge-assets.desktop"
MIME = "application/x-wine-extension-clip"


def default(mime):
    if not shutil.which("xdg-mime"):
        return ""
    return sp.run(["xdg-mime", "query", "default", mime], capture_output=True,
                  text=True, timeout=10).stdout.strip()


def quote(path):
    # Desktop Entry quoting is distinct from shell quoting.
    s = str(path)
    if any(c in s for c in '\n\r'):
        raise ValueError("A launcher path contains a line break.")
    s = s.replace("%", "%%")
    for char in ('\\', '"', '$', '`'):
        s = s.replace(char, '\\' + char)
    return '"' + s.replace('\\', '\\\\') + '"'


def save_default(mime, name):
    command(["xdg-mime", "default", name, mime])
    if default(mime) != name:
        raise RuntimeError(f"Select CSP Bridge as your default handler for {mime} in system settings.")


def install_archive():
    name = ROOT / "csp-bridge.pyz"
    source = Path(sys.argv[0]).resolve()
    if source != name.resolve() and source.suffix == ".pyz" and zipfile.is_zipfile(source):
        ROOT.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=ROOT, delete=False) as tmp:
            tmp.write(source.read_bytes())
        os.chmod(tmp.name, 0o755)
        os.replace(tmp.name, name)
    if not name.is_file():
        raise RuntimeError("Run ./install from the launcher folder first.")
    icons = DATA / "icons/hicolor/scalable/apps"
    icons.mkdir(parents=True, exist_ok=True)
    (icons / "csp-bridge.svg").write_bytes(files("bridge").joinpath("mark.svg").read_bytes())
    return name


def register(replace=False):
    if not shutil.which("xdg-mime"):
        raise RuntimeError("Install xdg-utils to enable Linux browser integration.")
    old = default(SCHEME)
    old_clip = default(MIME)
    CONFIG.mkdir(exist_ok=True, parents=True, mode=0o700)
    apps = DATA / "applications"
    apps.mkdir(parents=True, exist_ok=True)
    name = install_archive()
    start = f"{quote(sys.executable)} {quote(name)}"
    entries = {
        "csp-bridge.desktop": ("CSP Bridge", "",
            "Categories=Graphics;2DGraphics;\nKeywords=Paint;CELSYS;Brushes;Assets;\n"
            "StartupWMClass=csp-bridge\nActions=Assets;Paint;\n"
            f"\n[Desktop Action Assets]\nName=Browse Clip Studio Assets\nExec={start} assets\n"
            f"\n[Desktop Action Paint]\nName=Launch Paint\nExec={start} paint"),
        HANDLER: ("CSP Bridge • Clip Studio Assets", "asset %u", f"NoDisplay=true\nMimeType={SCHEME};"),
        "csp-bridge-paint.desktop": ("Paint with CSP Bridge", "paint %f", f"NoDisplay=true\nMimeType={MIME};\nStartupWMClass=clipstudiopaint.exe"),
    }
    for filename, (title, args, extra) in entries.items():
        (apps / filename).write_text(
            "[Desktop Entry]\nType=Application\nTerminal=false\n"
            f"Name={title}\nIcon=csp-bridge\nExec={start} {args}\n{extra}\n")
    types = DATA / "mime/packages"
    types.mkdir(parents=True, exist_ok=True)
    if not any(types.glob("*wine-extension-clip.xml")):
        (types / "csp-bridge.xml").write_text(
            '<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">'
            f'<mime-type type="{MIME}"><comment>Clip Studio Paint drawing</comment>'
            '<glob pattern="*.clip"/></mime-type></mime-info>\n')
        if shutil.which("update-mime-database"):
            command(["update-mime-database", str(types.parent)])
    for tool, args in [("update-desktop-database", [str(apps)]), ("kbuildsycoca6", ["--noincremental"])]:
        if shutil.which(tool):
            sp.run([tool, *args], capture_output=True, timeout=30)
    if old_clip in ("", "wine-extension-clip.desktop", "csp-paint-2.desktop"):
        if old_clip:
            (CONFIG / "previous-clip-handler").write_text(old_clip)
        save_default(MIME, "csp-bridge-paint.desktop")
    if old in ("", HANDLER, "wine-protocol-clipstudio.desktop") or replace:
        if old and old != HANDLER:
            (CONFIG / "previous-handler").write_text(old)
        save_default(SCHEME, HANDLER)
        return "Browser downloads enabled"
    return "Kept your existing browser handler. Change it in the Assets tab if needed."
