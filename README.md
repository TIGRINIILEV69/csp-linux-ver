# CSP Bridge

A Linux desktop launcher for the Windows editions of Clip Studio Paint and Clip Studio. CSP Bridge runs them under Wine and opens the official [Clip Studio Assets](https://assets.clip-studio.com/en-us/) catalog in your browser or inside Bridge. It is an independent project. CELSYS software, accounts, licenses and materials are not bundled.

**Tested here** on x86-64 CachyOS with KDE Plasma, Wine 11.23 and [Clip Studio Paint PRO 2.0.6](https://www.clipstudio.net/en/dl/v20/). A clean installation reached an unactivated drawing canvas. A signed-in brush download from the external browser completed in Clip Studio and appeared in the local catalog. Live Kamvas 16 (2021) tests confirmed brush pressure and alignment in Paint. The local driver also handles missing clicks on menus and tool buttons. Using downloaded 3D content still needs verification. The other release profiles are experimental.

## Use on another computer

1. Install Wine with 32-bit Windows app support, xdg-utils, CMake, a C++20 compiler and Qt 6.6 or later with its SVG and SQL modules, the Qt SQLite plugin and optional Qt WebEngine. On CachyOS or Arch, run `sudo pacman -S --needed base-devel cmake wine xdg-utils qt6-base qt6-svg qt6-webengine`. Without WebEngine, Bridge is built without the embedded catalog and opens your external browser. KDE pen mapping needs a Plasma Wayland session.
2. Unpack the source archive or clone the repository, open a terminal in its folder and run `./install` as your regular user. It builds Bridge and installs a user-local copy. To try it without installing, build it as described under [Development](#development), start `build/csp-bridge` and select **Installation → Install desktop shortcuts** later.
3. Open **CSP Bridge** in the application menu. Select the release covered by your license. Click **Install Paint** or **Installation → Choose installer** for your own trusted CELSYS installer. The default 2.0 profile uses `CSP_206w_setup.exe`. Allow at least 4 GiB per installation and an internet connection for missing Wine Gecko components. Use the default directory if an installer asks.
4. Choose **Launch Paint**. To test 2.0.6 before activation, click **PRO** under **Try Clip Studio Paint** and dismiss the OS warning. Saving may be disabled. You control any login, activation or device switch. If CELSYS asks to switch devices, review its [activation guidance](https://support.clip-studio.com/en-us/faq/articles/20190102) before proceeding.

The program is built for the Qt version of your computer. Run `./install` again on another computer, and after an update to the next major Qt version. Updating from 0.1.6 works the same way. It keeps your installations, backups, settings and pen driver, replaces the menu entries and removes the old `csp-bridge.pyz`.

In the commands below, `csp-bridge` stands for `~/.local/share/csp-bridge/csp-bridge`. Run it with `--help` for all actions.

## Download a brush or model

1. In **Clip Studio Assets**, choose **Sign in / My downloads**. Sign in with Google, Apple or email in your default browser. Keep shopping in that browser. **Browse Assets**, **Brushes** and **3D models** also use it by default.
2. Select an installed release (check mark) and click **Open Clip Studio**. Sign into that companion app with the same Clip Studio account. On 2.0.6 use the account email and Clip Studio password. CELSYS documents [social sign-in for app version 4.0 and later](https://support.clip-studio.com/en-us/faq/articles/20250003). Your browser session is separate.
3. Pick a compatible material. Check the price and terms before selecting **Download** or [**Re-download**](https://support.clip-studio.com/en-us/faq/articles/20200112). CELSYS handles purchases and entitlement checks. A site action may already have taken place by the time Bridge asks for confirmation.
4. Allow the browser to open CSP Bridge and confirm the material ID and release. Check **Data Transfers** in Clip Studio for progress or errors. A request can appear in the account history before the transfer finishes.
5. In Bridge choose **Downloads → Refresh**. This reads the selected release’s material catalog in read-only mode. It lists entries flagged as downloaded, counts incomplete entries separately and excludes bundled materials. Use **My downloads online** to see account history. If a catalog is unavailable or has a different format, check **Manage materials** in Clip Studio.
6. In Paint open **Window → Material → Download**. Drag a brush into the **Sub Tool** palette or a [3D object](https://support.clip-studio.com/en-us/faq/articles/20210074) onto the canvas. See the [CELSYS Assets guide](https://assets.clip-studio.com/en-us/help).

**Browse inside Bridge** starts the optional embedded shop. It saves site cookies including session cookies and caches up to 128 MiB of web content locally. Sign out on the website to end that session. CELSYS can expire a session or request another login. Google and Apple sign-in restart at Assets in your normal browser. No sign-in tokens are copied between browsers. Click the close icon to return to the browser options.

Wine may leave the companion app's original store panel blank or missing. Bridge provides the catalog separately and hands the official material download link to the companion in the selected Wine installation. It does not patch CELSYS binaries or directly edit material databases.

If sign-in or a page fails, choose **Open in browser**. Use **Browser link** to explicitly replace a custom handler, then allow your browser to open CSP Bridge. The handler accepts only `clipstudio://assets.clip-studio.com/materialdownload/…` links and asks for confirmation. Other Clip Studio protocols and standalone files are outside this handler. Login links can contain private codes, so avoid sharing them.

## Saving and arranging Paint

With the private Wine runner at revision 13, **File → Save As** opens a resizable dialog with a copyable folder path, shortcuts and columns for size, type and modification date. The starting size is 1040 × 690 at 100% scaling, adjusted for the monitor. Paint remembers the size during a session. The path uses Wine drive letters. On the standard installation, `Z:\home` corresponds to `/home` on Linux. For one launch with the original dialog, use `CSP_BRIDGE_SAVE=0 csp-bridge paint`.

In Paint 2.0.6, drag the title bar with the mouse or pen and release at the top to maximize, or at the left or right edge for half of that monitor’s work area. Drag the title bar away again to restore the previous size. The desktop panel stays accessible. Releasing away from the edge still lets part of the window extend off screen.

To update an existing installation, run `./install`, reopen Bridge, choose **Drawing tablet → Update pen fix** and restart Paint. The [Wine build instructions](#optional-wine-1123-pen-fix) list the tools needed.

## Pressure and position

For Paint 2.0.6 with revision 13, launch Paint directly from Bridge for a movable window. The [optional desktop shortcut](extras/paint-desktop/README.md) also shows a mouse crosshair when the canvas cursor disappears.

Connect the display and USB data cables before starting Paint. Open **Drawing tablet**, refresh the device list and test light and firm strokes. The readout tests Linux input. A mouse click reports no pressure. On KDE Wayland, select the pen and the screen under its tip, then choose **Apply**. The confirmation shows the prior assignment. This is a desktop-wide setting, and you can reselect the old assignment to undo it.

If the pad works and Paint is offset, check **File → Preferences → Tablet → Wintab**. Try **Use mouse mode in tablet driver settings** if available. Use a brush with pen pressure enabled for size. For mirrored displays with different scales, check the output assignments and try matching the display scales. Restart Paint after changing the display layout. Bridge does not automatically change display scaling or install drivers.

When KDE mirrors a display, it can expose only the source to applications. Select that source for the pen, even when its connector belongs to the main monitor. The tablet tab shows the source and warns about overlapping screens with mismatched scales.

### Optional Wine 11.23 pen fix

On this CachyOS installation the unmodified driver lost the stylus as soon as the pen came into proximity. This matches [Wine bug 60550](https://list.winehq.org/hyperkitty/list/wine-bugs%40list.winehq.org/message/TIXMDCFCPW2GRKHAMMT7A7HJXP4MBYWO/). The local fix keeps the X11 Wintab event selection when Wine queries the mouse button mapping.

Revision 3 also handles a second failure. On KDE Wayland, the main window could still have all three legacy XInput subscriptions while Wine received no pressure. For Xwayland styluses, Bridge now uses the pen’s XInput2 motion and button data to create Wintab packets while the Paint window is in the foreground. This avoids querying the device on each button change. Other devices keep their existing Wine input path. Diagnostics are optional and independent of the fix.

Revision 4 maps the Xwayland pen tip to the first Wintab button. It also distinguishes Wintab tip events from ordinary left clicks in the local diagnostic log. During a test, check the File menu, switch tools and vary pressure on a stroke.

Revision 5 handles intermittent loss of ordinary pointer clicks even when pressure continues to work. Within Paint, it pairs XInput2 tip events with ordinary button events by direction and timestamp. At the end of the input batch it supplies any missing press or release. A matching late click is ignored. The fallback runs in the private Wine driver and works with diagnostics off.

Revision 6 pairs a release with a press that began in Paint even if focus changed and pen motion invalidated the coordinates. In that case the release carries no movement. Returning to the canvas requires fresh pen coordinates.

Revision 7 fixes switching between the pen and the mouse. When a pen that touches the tablet moves to another surface, KWin and Mutter can leave out the release. The tablet protocol allows this, but Xwayland then keeps the button pressed. After that every mouse click disappeared, a hovering pen dragged, the next tap was lost and a window move never ended. The driver now notices the missing release, sends it to Paint and delivers the mouse clicks that Xwayland holds back. The first stroke after using a palette or another application has pressure. Clicks reach the window under the pen, including palettes on top of the canvas, and never pass through a window of another application. Several Wintab contexts and the eraser end work. [CHANGELOG.md](CHANGELOG.md) has the details and [docs/TESTING.md](docs/TESTING.md) shows how each case was reproduced.

Revision 8 fixes three rarer cases that long random tests found in revision 7. Bridge pairs two reports of each click, and it overlooked a pair if Xwayland stamped the second one a millisecond later or Wine handled them in two steps. A release that got lost afterwards was then not noticed. A mouse press made while the pen was drawing could also send a release without a press.

Revision 9 fixes going back to the mouse after using the pen. KDE and GNOME show a cursor for each device, but Xwayland has one pointer for both and never says that the pen has left. The driver now tells Paint when the pen comes and leaves. A pen that lies on the tablet no longer pulls the pointer away from the mouse, and mouse clicks land at the mouse even if the pen was used last. The pen takes over again when it touches the tablet, when you press its side button or when it moves about 15 pixels.

Revision 10 uses Wine’s own title-bar drag handling for Paint 2.0.6. A startup helper built when wineg++ is available restores a maximized frame and reduces a monitor-sized frame to 90% of the work area. Smaller windows keep their size. To keep the original window behavior for one launch, use `CSP_BRIDGE_WINDOWED=0 csp-bridge paint`.

Revision 11 waits for Paint to load its workspace and also recognizes a window that fills the space above a KDE panel. On a 1920×1080 display with a 30-pixel panel, that window starts at 1728×945. You can move it by dragging the title bar with the mouse or pen.

Revision 12 lets you drag Paint partly past the screen edges on KDE. It keeps Paint's invisible helper windows and temporary menus out of Alt+Tab. Dialogs such as **New** stay linked to the editor. With Bridge and Paint both open, expect one task for each. The hidden file handler no longer overrides Paint's own icon.

To update an existing installation, select **Drawing tablet → Update pen fix**, then reopen Paint from Bridge. For a single launch with the older input path, run `CSP_BRIDGE_XI2=0 csp-bridge paint`.

On a matching x86-64 Arch layout with the regular Wine 11.23 package, choose **Drawing tablet → Enable pen fix** or run `csp-bridge pen-fix`. This compiles the X11 driver, window handling and common dialogs from the SHA-256 checked [Wine 11.23 source](https://dl.winehq.org/wine/source/11.x/wine-11.23.tar.xz). The build uses GCC, make, bison, flex, tar, binutils, a Windows cross-compiler (tested with Clang, LLD and LLVM), and X11, Xi with XInput2 headers, XRandR, OpenGL and Vulkan development libraries. Allow at least 1 GiB of temporary disk space. The build steps are in `src/core/pendriver.cpp`. Wine Staging is not supported because it changes the same files. No compiled Wine components are distributed with Bridge.

Close Paint and reopen it using **Launch Paint** once Home shows **Pen fix active**. The private Wine loader is used for direct Paint launches. Starting Paint inside the companion can use system Wine. If the installed Wine components change, Bridge falls back to system Wine. Test a new Wine version before trying another workaround. To bypass the fix once, run `CSP_BRIDGE_SYSTEM_WINE=1 csp-bridge paint`.

## Diagnosing a freeze or loss of pressure

**Installation → Start diagnostics** starts a local observer for the selected profile, including an already running Paint window. Use **Open log** to view the timestamped entries. **Stop diagnostics** stops monitoring and leaves existing files available. New installations start with logging off. The choice persists for that profile. Equivalent terminal commands are `csp-bridge diagnostics on`, `diagnostics off` and `diagnostics` for the status and path.

The observer needs Wine with wineg++, a C++ compiler and X11, Xi and XDamage development libraries. If something is missing, the log says `monitor_unavailable` with a reason. It runs separately from Paint, samples the window about every two seconds and records changes, pen activity and a periodic status line. It can miss brief stalls. Only pressure and event counts are kept. No stroke positions, screenshots, document names, sign-in links or raw Wine debug output are logged. Nothing is uploaded. Logs rotate at 512 KiB with two backups.

When a problem occurs, note its approximate time. Try a short stroke on a blank area with a pressure-sensitive brush, then check whether the mouse can open a menu. Avoid closing an unsaved drawing. To interpret the log, compare several consecutive samples.

| Field | What it means |
| --- | --- |
| `reply_ms` | Paint's message response time. −1 means no main window. −2 means a failed check or no response within the 700 ms limit. |
| `enabled`, `focused`, `focus_changes` | A disabled main window may be waiting for a dialog. Pen input is sampled while Paint is in front. |
| `pen_id`, `subscriptions` | Stylus ID and legacy XInput event count on the main window. A count of 0 is normal with XInput2 in revision 3 and later. −1 means unavailable. |
| `motion`, `pressure_samples`, `peak` | Linux stylus movements, nonzero pressure reports and highest reported value in the sample. Hover alone may show zero pressure. |
| `redraw` | Whether the foreground window updated during the sample. −1 means unavailable. This does not inspect canvas pixels. |
| `wine_motion`, `wine_pressure`, `tip_down`, `tip_up`, `wintab_reads`, `wintab_attach` | Private driver activity per interval. Reads show packets handed to Wine's Wintab layer. Brush settings and Paint's use of the packets still need a separate check. |
| `pointer_down`, `pointer_up` | Ordinary primary button events handled by Paint’s Wine driver, including mouse clicks and clicks generated by the tablet. Available from revision 4. |
| `recovered_down`, `recovered_up` | Clicks supplied by the pen fallback in revision 5. A rise during a drop in ordinary pointer events means the fallback ran. |
| `lost_release` | Pen releases that never arrived and were completed by revision 7. |
| `mouse_recovered` | Mouse clicks that Xwayland held back because of a lost pen release. Available from revision 7. |
| `pen_in`, `pen_out` | How often Paint was told that the pen came to its window or left. Available from revision 9. |
| `mouse_placed` | Mouse clicks that Xwayland reported at the pen and that were moved to the mouse. Available from revision 9. |
| `other_window_pressure` | Pressure on another foreground window on Paint’s UI thread, such as a menu. Revision 6 reports `other_window_input` when these samples account for the interval’s pressure and Wintab received none. |
| `VmRSS`, `Threads` | Paint's resident memory in KiB and number of threads. |

Repeated `pressure_missing_in_wine` entries mean Linux reports pressure while Wine reports none. The XInput2 path pauses Wintab delivery while a separate menu or dialog has focus, so test on the canvas. Compare several intervals because the observer and the driver can count a sample on different sides of an interval boundary. A `window_timeout` indicates that Paint did not answer a check within 700 ms. This can occur during startup as well as during a stall.

The additional Wine counters require the revised private Wine 11.23 driver. Select **Drawing tablet → Update pen fix** if offered, then start Paint again from Bridge with diagnostics enabled. A live session using the previous driver can still log input and response times. A small, temporary file holds up to sixteen integer counters for the running driver. On stopping diagnostics, the observer removes that file. Restart Paint to resume those driver counters after stopping.

## Local files, backups and repair

| Default path | Contents |
| --- | --- |
| `~/.local/share/csp-bridge/csp-bridge`, `csp-bridge-web.so` | Installed launcher and its embedded catalog |
| `~/.local/share/csp-2.0/prefix` | Existing or new 2.0 Wine installation |
| `~/.local/share/csp-bridge/prefixes/<profile>` | Other Wine installations |
| `~/.local/share/csp-bridge/runners/` | Machine-specific Wine loader and pen driver. Rebuild on another PC. |
| `~/.local/share/csp-bridge/backups/<profile>` | Local library snapshots |
| `~/.config/csp-bridge/` | Selected release, previous desktop handlers and locks |
| `~/.cache/csp-bridge/` | Downloaded installers, Wine source and compiled observer |
| `~/.local/state/csp-bridge/<profile>/paint.log` | Local diagnostics when enabled |
| `~/.local/share/applications/csp-bridge*.desktop` | Menu, draw and Assets actions |

Bridge respects XDG directory overrides except for the original 2.0 prefix. Switching to an installed profile also selects it for browser links and drawing files. Each profile has separate user data. The launcher applies Wine compatibility settings to Paint and Clip Studio in their own prefix. The 2.0.6 automatic installer and both Gecko 2.47.4 packages are SHA-256 checked. Other releases use version-specific HTTPS downloads without a pinned digest. A locally chosen installer is trusted by the user.

Close Paint and Clip Studio before maintenance. **Installation → Back up now** copies the default `drive_c/users/<user>/AppData/Roaming/CELSYSUserData` tree, skipping symbolic links. Backups can contain private files and recovery copies. Save artwork and external material folders separately. **Restore backup** takes another snapshot first. To migrate your own library, copy the dated snapshot to the same backup profile on the other computer, open and close Paint once, then restore it. Do not distribute account data, prefixes or downloaded content with the launcher.

**Repair** re-registers Wine HTML components and reapplies per-application Windows 8.1 compatibility. It does not reinstall missing Paint binaries or manage licenses. Desktop registration preserves custom default handlers unless you explicitly replace the Assets handler. To undo file associations, select your old apps in desktop settings. Where an old default was replaced, its desktop ID is saved under `previous-handler` or `previous-clip-handler` in the Bridge config folder.

## Development

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --parallel 8
build/csp-bridge
```

| Folder | Contents |
| --- | --- |
| `src/core` | Everything that works without a display: `runtime` for downloads, Wine setup and application startup, `library` for snapshots, `desktop` for menu entries and handlers, `diagnostics` for the observer, `pendriver` for patching and building the X11 driver, `links` for the accepted addresses |
| `src/ui` | The window, the Assets and tablet pages, KDE's pens and displays |
| `src/web` | The embedded catalog as a separate module, so that terminal commands and the observer do not load Qt WebEngine |
| `driver` | Code that is compiled on the user's machine: `probe.cpp` is the observer's Wine program. The `wintab_*.h` files become part of Wine's X11 driver, which is written in C, so they are C as well. `wintab_xi2.h` follows the pen and creates Wintab packets, `wintab_click.h` pairs raw input with ordinary clicks, `wintab_stats.h` counts and `wintab_shared.h` is the interface between them |
| `tests` | [docs/TESTING.md](docs/TESTING.md) describes them, including the simulated pen display that tests the driver in real Wine without a tablet or Clip Studio Paint |

`git archive --prefix=csp-bridge/ -o csp-bridge.tar.gz HEAD` packages the source.
