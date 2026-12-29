# Pen support

Paint runs under Wine, and Wine 11.23 has faults that matter for drawing. Bridge changes Wine's source code in a few places and builds it on the user's computer. The system's own Wine is never changed.

This happens without asking: during `./install`, before Paint is installed, and in the background when Bridge starts and the result is missing or older than Bridge. Until then Paint waits, or it uses the older one. If something is missing, **Drawing tablet** and the launch of Paint say what. `csp-bridge pen-fix` does the same in a terminal. There are two forms, and Bridge picks the quicker one that fits:

| | Changed files only | Complete private Wine |
| --- | --- | --- |
| Used when | the regular Wine 11.23 is installed in the layout of Arch Linux | anywhere else on x86-64: other versions, Wine Staging, Debian, Ubuntu, Fedora, openSUSE, or no Wine at all |
| Folder in `~/.local/share/csp-bridge/runners` | `wintab-11.23-r14-<build>` | `wine-11.23-r14` |
| Contains | `winex11.so`, `win32u.so`, `comdlg32.dll` and copies of Wine's loader, next to links to the system's Wine | everything |
| Build time | 1 to 5 minutes | 5 minutes to an hour. Measured: 4 minutes with 16 threads, 44 minutes of processor time in total |
| Space | 10 MB, 1 GiB while building | 0.4 to 0.5 GB, 3 GiB while building |
| Runs | Paint. The other programs use the system's Wine | everything in Bridge's Wine folders |
| After an update of the system's Wine | its parts no longer fit, so Bridge builds a new one | not affected |

`csp-bridge pen-fix complete` builds the complete one even where the changed files would do. `CSP_BRIDGE_SYSTEM_WINE=1 csp-bridge paint` starts Paint once with the system's Wine. Wine versions cannot share a running Wine folder, so close Paint and Clip Studio first.

The [source of Wine 11.23](https://dl.winehq.org/wine/source/11.x/wine-11.23.tar.xz) is checked against a fixed SHA-256. The steps are in `src/core/pendriver.cpp`. The complete Wine runs 32-bit programs without any 32-bit libraries of the system. Building needs a C++ compiler, make, bison, flex, a compiler for Windows programs (MinGW-w64 for 32 and 64 bits, or Clang with LLD) and development files. If something is missing, Bridge names it together with the command for Arch, Debian, Ubuntu, Fedora and openSUSE. For other distributions the names in [`resources/packages`](../resources/packages) are a good start.

Bridge distributes no compiled Wine.

## What it changes

- **The pen disappears.** The unmodified driver loses the stylus as soon as Wine looks at the mouse button mapping ([Wine bug 60550](https://list.winehq.org/hyperkitty/list/wine-bugs%40list.winehq.org/message/TIXMDCFCPW2GRKHAMMT7A7HJXP4MBYWO/)). The fix keeps the event selection.
- **No pressure on Wayland.** Paint could receive clicks without pressure. For the pens of Xwayland, Bridge creates Wintab packets from XInput2 motion and button data while Paint is in the foreground. Other pens keep Wine's way.
- **Lost clicks and releases.** KWin and Mutter may leave out the release of a pen that moves to another surface. Xwayland then keeps the button pressed: mouse clicks disappear, a hovering pen drags and a window move never ends. The driver notices the missing release, sends it and delivers the clicks that Xwayland holds back.
- **Going back to the mouse.** A desktop has one cursor per device, but the X server has a single pointer and never says that the pen has left. The driver tells Paint when the pen comes and goes, a pen that rests on the tablet does not pull the pointer away, and clicks land where the mouse is.
- **A gap around the window.** Paint draws its own frame. On Windows the resize border of a maximised window lies outside the monitor. Window managers for X11 fit the whole window to the screen instead, and Paint cuts its border off, so the desktop showed through at the edges. Wine now leaves the border out of the X window, for maximised windows and for the full screen of the window manager.
- **Moving and arranging.** The title bar works with the pen, snaps to the screen edges and can move partly off screen. Paint's helper windows stay out of the task switcher.
- **Save As** gets a larger, resizable dialogue with a folder path.

`CSP_BRIDGE_XI2=0 csp-bridge paint` turns the input changes off for one launch, `CSP_BRIDGE_WINDOWED=0` the window changes and `CSP_BRIDGE_SAVE=0` the dialogue.

## Revisions

The folder name has the revision. Bridge replaces an older one by itself. The [changelog](../CHANGELOG.md) has the details.

| Revision | Change |
| --- | --- |
| 1 | Keeps the tablet selection when Wine queries the button mapping |
| 3 | Pressure from XInput2 for the pens of Xwayland |
| 4 | The pen tip is the first Wintab button |
| 5, 6 | Supplies clicks and releases that Xwayland drops |
| 7, 8 | Completes releases that the compositor never sends |
| 9 | Pen to mouse and back |
| 10, 11 | Paint's title bar, a movable window at the start |
| 12 | Dragging past the screen edges, clean task switcher |
| 13 | Save As dialogue, snapping to screen edges |
| 14 | Paint fills the screen when maximised or in full screen. Complete private Wine for all distributions |
