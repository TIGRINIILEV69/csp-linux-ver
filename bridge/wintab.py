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
REVISION = 6
UNIX = Path("lib/wine/x86_64-unix")
# Never combine locally copied loader components with an upgraded system ABI.
TRACK = ("bin/wine", "bin/wineserver", UNIX / "wine", UNIX / "wine-preloader",
         UNIX / "ntdll.so", UNIX / "win32u.so", UNIX / "winex11.so",
         "lib/wine/x86_64-windows/winex11.drv")


def destination():
    if platform.machine() != "x86_64" or shutil.which("wine") != str(SYSTEM / "bin/wine"):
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


def patch_tablet(src):
    event = src / "dlls/winex11.drv/event.c"
    code = event.read_text()
    flush = '    if (count) TRACE( "processed %d events\\n", count );'
    if code.count(flush) != 1:
        raise RuntimeError("Unexpected Wine event loop source.")
    event.write_text(code.replace(flush, flush + '\n'
        '    if (count) { extern void bridge_flush_click(void); bridge_flush_click(); }'))
    mouse = src / "dlls/winex11.drv/mouse.c"
    code = mouse.read_text()
    close = "pXCloseDevice( display, device );"
    hook = "    if (event->extension != xinput2_opcode) return FALSE;"
    if code.count(close) != 2 or code.count(hook) != 1:
        raise RuntimeError("Unexpected Wine mouse driver source.")
    anchor = '    NtUserSendHardwareInput( hwnd, SEND_HWMSG_RAWINPUT, &input, (LPARAM)raw );\n}'
    if code.count(anchor) != 1:
        raise RuntimeError("Unexpected Wine mouse input source.")
    code = code.replace(anchor, anchor + '\n' + files("bridge").joinpath("wintab_click.h").read_text())
    for action, index in (("down", 6), ("up", 7)):
        call = f"    send_mouse_input( hwnd, pt, MOUSEEVENTF_ABSOLUTE | flags, button_{action}_data[button], time, NULL );"
        if code.count(call) != 1:
            raise RuntimeError("Unexpected Wine button driver source.")
        down = "TRUE" if action == "down" else "FALSE"
        code = code.replace(call, f"    if (!button && bridge_native_click(event->time, {down})) return TRUE;\n"
                           f"    if (!button) bridge_count({index});\n" + call)
    # XCloseDevice drops the client's tablet event selections as well.
    mouse.write_text("extern void bridge_count(unsigned int);\n" + code.replace(close, "XFree( device );").replace(hook, hook + '\n'
        '    {\n        extern BOOL bridge_pen_event(XGenericEventCookie *);\n'
        '        if (bridge_pen_event(event)) return TRUE;\n    }'))
    driver = src / "dlls/winex11.drv/wintab.c"
    code = driver.read_text()
    # Report the same zero-based tip in WTInfo as in the XI2 packets.
    edits = [
        ('#include <X11/extensions/XInput.h>', '#include <X11/extensions/XInput.h>\n' +
         files("bridge").joinpath("wintab_stats.h").read_text() +
         files("bridge").joinpath("wintab_device.h").read_text()),
        ('cursor.NPBUTTON = 1;', 'cursor.NPBUTTON = bridge_is_pen(target) ? 0 : 1;'),
        ('cursor.BUTTONMAP[i] = map[i];',
         'cursor.BUTTONMAP[i] = bridge_is_pen(target) ? i : map[i];'),
        ('    state = pXQueryDeviceState(data->display,device);',
         '    if (!device) return;\n    state = pXQueryDeviceState(data->display,device);\n'
         '    XFree(device);\n    if (!state) return;'),
        ('            pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }',
         '            if (!bridge_select_pen(data->display, target, owner, cur_loop))\n'
         '                pXSelectExtensionEvent(data->display, win, event_list, event_number);\n        }\n'
         '        XFree(the_device);'),
        ('static BOOL tablet_attach_queue( HWND owner )',
         '#include <X11/extensions/XInput2.h>\n' +
         files("bridge").joinpath("wintab_pointer.h").read_text() +
         files("bridge").joinpath("wintab_xi2.h").read_text() + '\nstatic BOOL tablet_attach_queue( HWND owner )'),
        ('static BOOL button_event( HWND hwnd, XEvent *event )',
         'static BOOL tablet_button( HWND hwnd, XEvent *event, BOOL query_state )'),
        ('static BOOL key_event( HWND hwnd, XEvent *event )',
         'static BOOL button_event( HWND hwnd, XEvent *event )\n'
         '{\n    return tablet_button(hwnd, event, TRUE);\n}\n\nstatic BOOL key_event( HWND hwnd, XEvent *event )'),
        ('    case NtUserWintabAttach:', '    case NtUserWintabAttach:\n'
         '        pthread_once(&bridge_once, bridge_prepare);\n        bridge_count(5);'),
        ('    case NtUserWintabPacket:', '    case NtUserWintabPacket:\n        bridge_count(4);'),
        ('    gMsgPacket.pkNormalPressure = motion->axis_data[2];',
         '    gMsgPacket.pkNormalPressure = motion->axis_data[2];\n    bridge_count(0);\n'
         '    if (gMsgPacket.pkNormalPressure) bridge_count(1);'),
        ('    set_button_state(curnum, button->deviceid);',
         '    if (button->button == 1) bridge_count(event->type == button_press_type ? 2 : 3);\n'
         '    if (query_state) set_button_state(curnum, button->deviceid);'),
    ]
    for before, after in edits:
        if code.count(before) != 1:
            raise RuntimeError("Unexpected Wine tablet driver source.")
        code = code.replace(before, after)
    driver.write_text(code)


def build(report=print):
    dest = destination()
    if not dest or rt.command(["wine", "--version"]) != "wine-11.23":
        raise RuntimeError("This fix is for Wine 11.23 with the x86-64 Arch Linux layout.")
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
        rt.command(["make", "-j4", target], cwd=work, timeout=1200)
        rt.command(["strip", "--strip-unneeded", "-o", "winex11.so", target], cwd=work)
        install_driver(work / "winex11.so", dest)
    report("Wine pen fix installed. Restart Paint to use it.")
