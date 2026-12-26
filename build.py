#!/usr/bin/env python3
"""Build a reproducible zip application and optional source distribution."""
import argparse
import gzip
import io
from pathlib import Path
import tarfile
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
from bridge import __version__

ROOT = Path(__file__).resolve().parent
PACKAGE = "csp-bridge-" + __version__


def sources():
    for src in sorted((ROOT / "bridge").iterdir()):
        if src.is_file() and src.suffix in (".py", ".svg", ".c", ".h"):
            yield src


def build():
    dest = ROOT / "dist/csp-bridge.pyz"
    dest.parent.mkdir(exist_ok=True)
    with dest.open("wb") as stream:
        stream.write(b"#!/usr/bin/env python3\n")
        with ZipFile(stream, "w") as archive:
            archive.writestr(ZipInfo("__main__.py"), "from bridge.__main__ import entry\nraise SystemExit(entry())\n")
            for src in sources():
                archive.writestr(ZipInfo("bridge/" + src.name), src.read_bytes(), compress_type=ZIP_DEFLATED)
    dest.chmod(0o755)
    print(dest)


def build_source():
    dest = ROOT / "dist" / (PACKAGE + ".tar.gz")
    scripts = ["README.md", "SETUP.md", "CHANGELOG.md", "docs/TESTING.md", "build.py", "install", "requirements.txt",
               "launch-csp", "install-shortcuts", ".gitignore"]
    tests = [*ROOT.glob("tests/test_*.py"), *ROOT.glob("tests/rig/*.py"), *ROOT.glob("tests/rig/*.c")]
    paths = [ROOT / f for f in scripts] + list(sources()) + sorted(tests)
    with gzip.GzipFile(str(dest), "wb", mtime=0) as stream, tarfile.open(fileobj=stream, mode="w") as archive:
        for src in paths:
            data = src.read_bytes()
            info = tarfile.TarInfo(f"{PACKAGE}/{src.relative_to(ROOT)}")
            info.mode = 0o755 if src.stat().st_mode & 0o100 else 0o644
            info.size = len(data)
            archive.addfile(info, io.BytesIO(data))
    print(dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", action="store_true", help="also build a source archive")
    options = parser.parse_args()
    build()
    if options.source:
        build_source()
