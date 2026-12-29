# Guide

`csp-bridge` stands for `~/.local/share/csp-bridge/csp-bridge` here. Run it with `--help` for all actions.

- [Download a brush or model](#download-a-brush-or-model)
- [Account and devices](#account-and-devices)
- [Saving and arranging Paint](#saving-and-arranging-paint)
- [Pressure and position](#pressure-and-position)
- [Diagnosing a freeze or loss of pressure](#diagnosing-a-freeze-or-loss-of-pressure)
- [Local files, backups and repair](#local-files-backups-and-repair)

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

## Account and devices

One Clip Studio account covers the store, your public profile, the cloud and your licenses. **Account** in Bridge opens these pages in your browser, in your language if CELSYS offers it: English, Japanese, Korean, Chinese, German, French or Spanish.

The Clip Studio app has a sign-in of its own, which is separate from the browser. It receives materials, activates licenses and syncs with the Clip Studio cloud. Open it with **Open Clip Studio**.

For CELSYS each release in Bridge is a Windows installation. Before you accept a device switch, read the [explanation by CELSYS](https://support.clip-studio.com/en-us/faq/articles/20190102), because another installation can lose its activation. Bridge never activates or deactivates anything.

## Saving and arranging Paint

Paint fills the screen when it is maximized, and also in the full screen mode of the window manager (on KDE: right-click the title bar in the task bar, **More Actions → Fullscreen**). Bridge starts Paint maximized unless you gave it a smaller size the last time.

Drag the title bar with the mouse or pen and release at the top to maximize, or at the left or right edge for half of that monitor’s work area. Drag it away again to restore the previous size. Releasing away from the edge still lets part of the window extend off screen. To turn this off for one launch, use `CSP_BRIDGE_WINDOWED=0 csp-bridge paint`.

**File → Save As** opens a resizable dialog with a copyable folder path, shortcuts and columns for size, type and modification date. Paint remembers its size during a session. The path uses Wine drive letters: `Z:\home` is `/home` on Linux. For one launch with the original dialog, use `CSP_BRIDGE_SAVE=0 csp-bridge paint`.

## Pressure and position

Connect the display and USB cables before you start Paint. Open **Drawing tablet**. Bridge lists the tablets that Linux reports and what they can do. If a tablet is connected but Linux has no pen for it, Bridge says so. Draw light and firm strokes on the pad. It shows what Linux receives. A mouse click reports no pressure.

- **KDE Plasma on Wayland:** select the pen and the screen under its tip, then choose **Apply**. This is a setting for the whole desktop. The confirmation names the previous screen, so you can go back.
- **GNOME and Cinnamon:** choose **Tablet settings** and map the tablet to a screen there.
- **Other desktops:** use their own settings, for example `map_to_output` in Sway or `xsetwacom` and `xinput` on X11.

If the pad works and Paint is offset, check **File → Preferences → Tablet → Wintab**. Try **Use mouse mode in tablet driver settings** if available. Use a brush with pen pressure enabled for size. Restart Paint after changing the display layout.

When KDE mirrors a display, it can expose only the source to applications. Select that source for the pen, even if its connector belongs to the main monitor. For mirrored displays with different scales, try matching the scales. Bridge warns about overlapping screens with mismatched scales. It does not change display scaling or install drivers.

The [optional desktop shortcut](../extras/paint-desktop/README.md) for KDE shows a mouse crosshair if the canvas cursor disappears.

## Diagnosing a freeze or loss of pressure

**Installation → Start diagnostics** starts a local observer for the selected profile, including an already running Paint window. Use **Open log** to view the timestamped entries. **Stop diagnostics** stops monitoring and leaves existing files available. New installations start with logging off. The choice persists for that profile. Equivalent terminal commands are `csp-bridge diagnostics on`, `diagnostics off` and `diagnostics` for the status and path.

Pen support brings the program that watches Paint. With an older one, or without it, the observer needs wineg++, a C++ compiler and the X11, Xi and XDamage development files. If something is missing, the log says `monitor_unavailable` with a reason. It runs separately from Paint, samples the window about every two seconds and records changes, pen activity and a periodic status line. It can miss brief stalls. Only pressure and event counts are kept. No stroke positions, screenshots, document names, sign-in links or raw Wine debug output are logged. Nothing is uploaded. Logs rotate at 512 KiB with two backups.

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

The additional Wine counters require [pen support](PEN_DRIVER.md). Start Paint again from Bridge with diagnostics enabled. A live session using the previous driver can still log input and response times. A small, temporary file holds up to sixteen integer counters for the running driver. On stopping diagnostics, the observer removes that file. Restart Paint to resume those driver counters after stopping.

## Local files, backups and repair

| Default path | Contents |
| --- | --- |
| `~/.local/share/csp-bridge/csp-bridge`, `csp-bridge-web.so` | Installed launcher and its embedded catalog |
| `~/.local/share/csp-2.0/prefix` | Existing or new 2.0 Wine installation |
| `~/.local/share/csp-bridge/prefixes/<profile>` | Other Wine installations |
| `~/.local/share/csp-bridge/runners/` | [Pen support](PEN_DRIVER.md): a changed driver (`wintab-…`) or a complete private Wine (`wine-…`). Another PC builds its own. |
| `~/.local/share/csp-bridge/backups/<profile>` | Local library snapshots |
| `~/.config/csp-bridge/` | Selected release, previous desktop handlers and locks |
| `~/.cache/csp-bridge/` | Downloaded installers, Wine source and compiled observer |
| `~/.local/state/csp-bridge/<profile>/paint.log` | Local diagnostics when enabled |
| `~/.local/share/applications/csp-bridge*.desktop` | Menu, draw and Assets actions |

Bridge respects XDG directory overrides except for the original 2.0 prefix. Switching to an installed profile also selects it for browser links and drawing files. Each profile has separate user data. The launcher applies Wine compatibility settings to Paint and Clip Studio in their own prefix. The 2.0.6 automatic installer and both Gecko 2.47.4 packages are SHA-256 checked. Other releases use version-specific HTTPS downloads without a pinned digest. A locally chosen installer is trusted by the user.

Close Paint and Clip Studio before maintenance. **Installation → Back up now** copies the default `drive_c/users/<user>/AppData/Roaming/CELSYSUserData` tree, skipping symbolic links. Backups can contain private files and recovery copies. Save artwork and external material folders separately. **Restore backup** takes another snapshot first. To migrate your own library, copy the dated snapshot to the same backup profile on the other computer, open and close Paint once, then restore it. Do not distribute account data, prefixes or downloaded content with the launcher.

**Repair** re-registers Wine HTML components and reapplies per-application Windows 8.1 compatibility. It does not reinstall missing Paint binaries or manage licenses. Desktop registration preserves custom default handlers unless you explicitly replace the Assets handler. Where an old default was replaced, its desktop ID is saved under `previous-handler` or `previous-clip-handler` in the Bridge config folder. `csp-bridge unregister` restores it.
