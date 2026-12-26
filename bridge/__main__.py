import argparse
import sys
import subprocess
from . import runtime as rt


def main():
    if sys.version_info < (3, 11):
        raise RuntimeError("CSP Bridge needs Python 3.11 or later.")
    parser = argparse.ArgumentParser(description="CSP Bridge • Clip Studio Paint for Linux")
    parser.add_argument("action", nargs="?", default="home", choices=(
        "home", "paint", "studio", "assets", "asset", "install", "repair", "backup", "register", "status", "pen-fix",
        "diagnostics", "_watch"))
    parser.add_argument("argument", nargs="?")
    parser.add_argument("--version", choices=rt.RELEASES, help="Wine installation to use")
    parser.add_argument("--replace-handler", action="store_true")
    parser.add_argument("--dialog", action="store_true", help="show errors in a window, for desktop entries")
    args = parser.parse_args()
    version = args.version or rt.selected()
    profile = rt.Profile(version)
    if args.action in ("register", "home", "assets", "asset"):
        try:
            from PyQt6 import QtWidgets  # noqa: F401
        except ImportError as e:
            raise RuntimeError("Install PyQt6 and PyQt6-WebEngine for this Python interpreter.") from e
    if args.action == "_watch":
        from .diagnostics import watch
        watch(profile, int(args.argument or "0"))
    elif args.action == "diagnostics":
        from . import diagnostics
        if args.argument not in ("on", "off", None):
            parser.error("Use diagnostics on or diagnostics off.")
        if args.argument:
            diagnostics.set_enabled(profile, args.argument == "on")
        print("Diagnostics", "on" if diagnostics.enabled(profile) else "off")
        print("Local log", diagnostics.logfile(profile))
    elif args.action == "register":
        from .desktop import register
        print(register(args.replace_handler))
    elif args.action in ("install", "repair"):
        profile.setup(repair=args.action == "repair", local=args.argument)
    elif args.action == "pen-fix":
        from .wintab import build
        build()
    elif args.action == "backup":
        from .library import backup
        backup(profile)
    elif args.action == "status":
        from .desktop import default, SCHEME
        from .wintab import runner
        print("Release", profile.release, "Installed", profile.ready)
        print("Wine prefix", profile.prefix)
        print("Assets handler", default(SCHEME))
        print("Paint runner", runner() or "system Wine")
    elif args.action in ("studio", "paint"):
        profile.start(args.action, args.argument)
    else:
        if args.action == "asset":
            rt.material_id(args.argument or "")
        from .ui import run
        return run(profile, args.action, args.argument)


def show_error(text):
    """Desktop entries have no terminal. Without this a failed launch looks like nothing happened."""
    try:
        from PyQt6.QtWidgets import QApplication, QMessageBox
    except ImportError:
        return
    app = QApplication.instance() or QApplication(["csp-bridge"])
    app.setDesktopFileName("csp-bridge")
    QMessageBox.warning(None, "CSP Bridge", text)


def entry():
    try:
        return main()
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as e:
        print(f"CSP Bridge: {e}", file=sys.stderr)
        if "--dialog" in sys.argv[1:]:
            show_error(str(e))
        return 1


if __name__ == "__main__":
    sys.exit(entry())
