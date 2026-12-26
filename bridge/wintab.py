"""Private Wine 11.23 X11 driver for Wine bug 60550 on x86-64 Arch layouts."""
import hashlib
from importlib.resources import files
import os
from pathlib import Path
import platform
import shutil
import tempfile

from . import runtime as rt

SOURCE = "https://dl.winehq.org/wine/source/11.x/wine-11.23.tar.xz"
SHA256 = "b3eeee8837383b3eefb65e5b95851a2568d1dc54702cb100207dd0082b1a227f"
SYSTEM = Path("/usr")
VERSION = "wine-11.23"
REVISION = 7
UNIX = Path("lib/wine/x86_64-unix")
# Never combine locally copied loader components with an upgraded system ABI.
TRACK = ("bin/wine", "bin/wineserver", UNIX / "wine", UNIX / "wine-preloader",
         UNIX / "ntdll.so", UNIX / "win32u.so", UNIX / "winex11.so",
         "lib/wine/x86_64-windows/winex11.drv")


def system_wine():
    """Whether "wine" means the distribution's copy. /bin and /usr/sbin can be links to /usr/bin."""
    found = shutil.which("wine")
    try:
        return bool(found) and os.path.samefile(found, SYSTEM / "bin/wine")
    except OSError:
        return False


def destination():
    if platform.machine() != "x86_64" or not system_wine():
        return None
    h = hashlib.sha256()
    try:
        for name in TRACK:
            with (SYSTEM / name).open("rb") as f:
                h.update(hashlib.file_digest(f, "sha256").digest())
    except OSError:
        return None
    return rt.ROOT / "runners" / (f"wintab-11.23-r{REVISION}-" + h.hexdigest()[:20])


def runner():
    if os.environ.get("CSP_BRIDGE_SYSTEM_WINE") == "1" or not (rt.ROOT / "runners").is_dir():
        return None
    dest = destination()
    if dest:
        # Existing installations can keep using their old driver until upgraded.
        for version in range(REVISION, 0, -1):
            marker = f"-r{version}-" if version > 1 else "-"
            root = dest.with_name(dest.name.replace(f"-r{REVISION}-", marker))
            if (root / UNIX / "winex11.so").is_file() and os.access(root / "bin/wine", os.X_OK):
                return root / "bin/wine"
    return None


def install_driver(driver, dest):
    if not dest or dest != destination():
        raise RuntimeError("The installed Wine build changed. Retry with a matching version.")
    if (dest / UNIX / "winex11.so").is_file():
        return
    base = dest.parent
    base.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base) as tmp:
        root = Path(tmp) / "wine"
        (root / "bin").mkdir(parents=True)
        (root / "share").mkdir()
        (root / UNIX).mkdir(parents=True)
        shutil.copy2(SYSTEM / "bin/wine", root / "bin/wine")
        (root / "bin/winepath").symlink_to("wine")
        for path in ("bin/wineserver", "share/wine", "lib/wine/i386-windows", "lib/wine/x86_64-windows"):
            (root / path).symlink_to(SYSTEM / path)
        for file in (SYSTEM / UNIX).iterdir():
            target = root / UNIX / file.name
            if file.name == "winex11.so":
                shutil.copy2(driver, target)
            elif file.name in ("wine", "wine-preloader", "ntdll.so"):
                # Wine resolves its driver directory from the physical loader path.
                shutil.copy2(file, target)
            else:
                target.symlink_to(file)
        if destination() != dest:
            raise RuntimeError("Wine changed during setup. Please try again.")
        root.rename(dest)


def edit(path, *changes):
    """Replace exact snippets. Each must occur as often as expected, once by default."""
    code = path.read_text()
    for before, after, *count in changes:
        if code.count(before) != (count[0] if count else 1):
            raise RuntimeError(f"Unexpected Wine source in {path.name} near “{before.strip().splitlines()[0]}”.")
        code = code.replace(before, after)
    path.write_text(code)


def patch_tablet(src):
    """Add the C files next to this module to winex11.drv and call them."""
    driver = src / "dlls/winex11.drv"
    for file in files("bridge").iterdir():
        if file.name.startswith("wintab_") and file.name.endswith(".h"):
            (driver / file.name).write_text(file.read_text())
    shared = ('#include "x11drv.h"', '#include "x11drv.h"\n#include "wintab_shared.h"')

    flush = '    if (count) TRACE( "processed %d events\\n", count );'
    edit(driver / "event.c", shared, (flush, flush + "\n    if (count) bridge_batch_end();"))

    sent = "    NtUserSendHardwareInput( hwnd, SEND_HWMSG_RAWINPUT, &input, (LPARAM)raw );\n}"
    opcode = "    if (event->extension != xinput2_opcode) return FALSE;"
    moving = "    if (!XQueryPointer( display, root_window, &root, &child, &rootX, &rootY, &x, &y, &xstate )) break;"
    moved = ("    pt = map_event_coords( hwnd, event->window, event->root, root, pt );\n"
             "    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE, 0, time, NULL );")
    clicks = []
    for action, down, counter in (("down", "TRUE", "COUNT_POINTER_DOWN"), ("up", "FALSE", "COUNT_POINTER_UP")):
        call = (f"    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, "
                f"button_{action}_data[button], time, NULL );")
        clicks.append((call, f"    if (bridge_native_click( hwnd, event->button, {down}, event->time )) return TRUE;\n"
                             f"    if (!button) bridge_count( {counter} );\n{call}"))
    edit(driver / "mouse.c", shared,
         (sent, sent + '\n\n#include "wintab_click.h"'),
         (opcode, opcode + "\n    if (bridge_xi2_event( event )) return TRUE;"),
         (moved, "    bridge_pointer_moved( root );\n" + moved, 2),
         # Without this a lost release keeps an interactive move running forever.
         (moving, moving + "\n        xstate &= ~(bridge_lost_buttons() << 8);"),
         # XCloseDevice drops the client's tablet event selections as well (Wine bug 60550).
         ("pXCloseDevice( display, device );", "XFree( device );", 2),
         *clicks)

    xinput = "#include <X11/extensions/XInput.h>"
    attach = "static BOOL tablet_attach_queue( HWND owner )"
    button = "static BOOL button_event( HWND hwnd, XEvent *event )"
    key = "static BOOL key_event( HWND hwnd, XEvent *event )"
    pressure = "    gMsgPacket.pkNormalPressure = motion->axis_data[2];"
    edit(driver / "wintab.c",
         (xinput, xinput + '\n#include "wintab_shared.h"\n#include "wintab_stats.h"\n#include "wintab_device.h"'),
         # Report the same zero-based tip in WTInfo as in the XI2 packets.
         ("cursor.NPBUTTON = 1;", "cursor.NPBUTTON = bridge_is_pen(target) ? 0 : 1;"),
         ("cursor.BUTTONMAP[i] = map[i];", "cursor.BUTTONMAP[i] = bridge_is_pen(target) ? i : map[i];"),
         ("    state = pXQueryDeviceState(data->display,device);",
          "    if (!device) return;\n    state = pXQueryDeviceState(data->display,device);\n"
          "    XFree(device);\n    if (!state) return;"),
         ("            pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }",
          "            if (!bridge_select_pen(data->display, target, owner, cur_loop))\n"
          "                pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }\n"
          "        XFree(the_device);"),
         # The XI2 path knows the button state. The original path asks the X server.
         (button, "static BOOL tablet_button( HWND hwnd, XEvent *event, BOOL query_state )"),
         (key, f"{button}\n{{\n    return tablet_button(hwnd, event, TRUE);\n}}\n\n{key}"),
         (attach, f'#include "wintab_xi2.h"\n\n{attach}'),
         ("    case NtUserWintabAttach:", "    case NtUserWintabAttach:\n"
          "        pthread_once(&bridge_once, bridge_prepare);\n        bridge_count(COUNT_ATTACH);"),
         ("    case NtUserWintabPacket:", "    case NtUserWintabPacket:\n        bridge_count(COUNT_READ);"),
         (pressure, pressure + "\n    bridge_count(COUNT_MOTION);\n"
          "    if (gMsgPacket.pkNormalPressure) bridge_count(COUNT_PRESSURE);"),
         ("    set_button_state(curnum, button->deviceid);",
          "    if (button->button == 1)\n"
          "        bridge_count(event->type == button_press_type ? COUNT_TIP_DOWN : COUNT_TIP_UP);\n"
          "    if (query_state) set_button_state(curnum, button->deviceid);"))


def unavailable():
    """Why the installed Wine cannot use this driver, or an empty string."""
    try:
        version = rt.command(["wine", "--version"], timeout=8)
    except (OSError, RuntimeError):
        return "Install Wine 11.23 first."
    if version == VERSION:
        return "" if destination() else "It needs the x86-64 Arch Linux layout with Wine in /usr."
    if version.startswith(VERSION):
        # Wine Staging patches winex11.drv, wintab32 and win32u together.
        return f"It needs the regular Wine 11.23 package. Found {version}."
    return f"It is for Wine 11.23. Found {version}."


def build(report=print):
    reason, dest = unavailable(), destination()
    if reason:
        raise RuntimeError("The pen fix is unavailable. " + reason)
    if (dest / UNIX / "winex11.so").is_file():
        report("The Wine pen fix is already active.")
        return
    for tool in ("gcc", "make", "bison", "flex", "tar", "strip"):
        if not shutil.which(tool):
            raise RuntimeError(f"Missing build tool {tool}. Install the development tools first.")
    archive = rt.fetch(SOURCE, SHA256, report)
    with tempfile.TemporaryDirectory(dir=rt.CACHE) as tmp:
        src = Path(tmp) / "wine-11.23"
        work = Path(tmp) / "build"
        work.mkdir()
        report("Preparing Wine 11.23 source")
        rt.command(["tar", "-xf", str(archive)], cwd=tmp, timeout=180)
        patch_tablet(src)
        report("Checking X11 and graphics development libraries")
        rt.command(["../wine-11.23/configure", "--enable-archs=i386,x86_64",
                    "--without-tests", "--prefix=/usr"], cwd=work, timeout=300)
        config = (work / "include/config.h").read_text()
        if "#define HAVE_X11_EXTENSIONS_XINPUT2_H " not in config:
            raise RuntimeError("Wine needs the XInput2 development headers.")
        for lib in ("LIBXI", "LIBX11", "LIBGL", "LIBVULKAN", "LIBXRANDR"):
            if f"#define SONAME_{lib} " not in config:
                raise RuntimeError(f"Wine needs the development files for {lib}.")
        report("Building the private X11 driver for Paint")
        target = "dlls/winex11.drv/winex11.so"
        rt.command(["make", f"-j{os.cpu_count() or 4}", target], cwd=work, timeout=1200)
        rt.command(["strip", "--strip-unneeded", "-o", "winex11.so", target], cwd=work)
        install_driver(work / "winex11.so", dest)
    report("Wine pen fix installed. Restart Paint to use it.")
