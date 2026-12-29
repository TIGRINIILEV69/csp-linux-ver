# User guide

`csp-bridge` stands for `~/.local/share/csp-bridge/csp-bridge` here. Run it with `--help` for all actions.

- [Download a brush or model](#download-a-brush-or-model)
- [Account and devices](#account-and-devices)
- [Saving and arranging Paint](#saving-and-arranging-paint)
- [Pressure and position](#pressure-and-position)
- [Local files, backups and repair](#local-files-backups-and-repair)
- [Privacy](#privacy)

If something does not work, see [Troubleshooting](TROUBLESHOOTING.md).

## Download a brush or model

1. In **Clip Studio Assets**, choose **Sign in / My downloads**. Sign in with Google, Apple or email in your default browser. Keep shopping in that browser. **Browse Assets**, **Brushes** and **3D models** also use it by default.
2. Select an installed release (check mark) and click **Open Clip Studio**. Sign into that companion app with the same Clip Studio account. On 2.0.6 use the account email and Clip Studio password. CELSYS documents [social sign-in for app version 4.0 and later](https://support.clip-studio.com/en-us/faq/articles/20250003). Your browser session is separate.
3. Pick a compatible material. Check the price and terms before selecting **Download** or [**Re-download**](https://support.clip-studio.com/en-us/faq/articles/20200112). CELSYS handles purchases and entitlement checks. A site action may already have taken place by the time Bridge asks for confirmation.
4. Allow the browser to open CSP Bridge and confirm the material ID and release. Check **Data Transfers** in Clip Studio for progress or errors. A request can appear in the account history before the transfer finishes.
5. In Bridge choose **Downloads → Refresh**. This reads the selected release’s material catalogue in read-only mode. It lists entries flagged as downloaded, counts incomplete entries separately and excludes bundled materials. Use **My downloads online** to see account history. If a catalogue is unavailable or has a different format, check **Manage materials** in Clip Studio.
6. In Paint open **Window → Material → Download**. Drag a brush into the **Sub Tool** palette or a [3D object](https://support.clip-studio.com/en-us/faq/articles/20210074) onto the canvas. See the [CELSYS Assets guide](https://assets.clip-studio.com/en-us/help).

**Browse inside Bridge** starts the optional embedded shop. It saves site cookies including session cookies and caches up to 128 MiB of web content locally. Sign out on the website to end that session. CELSYS can expire a session or request another login. Google and Apple sign-in restart at Assets in your normal browser. No sign-in tokens are copied between browsers. Click the close icon to return to the browser options.

Wine may leave the companion app's original store panel blank or missing. Bridge provides the catalogue separately and hands the official material download link to the companion in the selected Wine installation. It does not patch CELSYS binaries or directly edit material databases.

If sign-in or a page fails, choose **Open in browser**. Use **Browser link** to explicitly replace a custom handler, then allow your browser to open CSP Bridge. The handler accepts only `clipstudio://assets.clip-studio.com/materialdownload/…` links and asks for confirmation. Other Clip Studio protocols and standalone files are outside this handler. Login links can contain private codes, so avoid sharing them.

## Account and devices

One Clip Studio account covers the store, your public profile, the cloud and your licences. **Account** in Bridge opens these pages in your browser, in your language if CELSYS offers it: English, Japanese, Korean, Chinese, German, French or Spanish.

The Clip Studio app has a sign-in of its own, which is separate from the browser. It receives materials, activates licences and syncs with the Clip Studio cloud. Open it with **Open Clip Studio**.

For CELSYS each release in Bridge is a Windows installation. Before you accept a device switch, read the [explanation by CELSYS](https://support.clip-studio.com/en-us/faq/articles/20190102), because another installation can lose its activation. Bridge never activates or deactivates anything.

## Saving and arranging Paint

Paint fills the screen when it is maximised, and also in the full screen mode of the window manager (on KDE: right-click the title bar in the task bar, **More Actions → Fullscreen**). Bridge starts Paint maximised unless you gave it a smaller size the last time.

Drag the title bar with the mouse or pen and release at the top to maximise, or at the left or right edge for half of that monitor’s work area. Drag it away again to restore the previous size. Releasing away from the edge still lets part of the window extend off screen. To turn this off for one launch, use `CSP_BRIDGE_WINDOWED=0 csp-bridge paint`.

**File → Save As** opens a resizable dialogue with a copyable folder path, shortcuts and columns for size, type and modification date. Paint remembers its size during a session. The path uses Wine drive letters: `Z:\home` is `/home` on Linux. For one launch with the original dialogue, use `CSP_BRIDGE_SAVE=0 csp-bridge paint`.

## Pressure and position

Connect the display and USB cables before you start Paint. Open **Drawing tablet**. Bridge lists the tablets that Linux reports and what they can do. If a tablet is connected but Linux has no pen for it, Bridge says so. Draw light and firm strokes on the pad. It shows what Linux receives. A mouse click reports no pressure.

- **KDE Plasma on Wayland:** select the pen and the screen under its tip, then choose **Apply**. This is a setting for the whole desktop. The confirmation names the previous screen, so you can go back.
- **GNOME and Cinnamon:** choose **Tablet settings** and map the tablet to a screen there.
- **Other desktops:** use their own settings, for example `map_to_output` in Sway or `xsetwacom` and `xinput` on X11.

If the pad works and Paint is offset, check **File → Preferences → Tablet → Wintab**. Try **Use mouse mode in tablet driver settings** if available. Use a brush with pen pressure enabled for size. Restart Paint after changing the display layout.

When KDE mirrors a display, it can expose only the source to applications. Select that source for the pen, even if its connector belongs to the main monitor. For mirrored displays with different scales, try matching the scales. Bridge warns about overlapping screens with mismatched scales. It does not change display scaling or install drivers.

The [optional desktop shortcut](../extras/paint-desktop/README.md) for KDE shows a mouse crosshair if the canvas cursor disappears.

## Local files, backups and repair

| Default path | Contents |
| --- | --- |
| `~/.local/share/csp-bridge/csp-bridge`, `csp-bridge-web.so` | Installed launcher and its embedded catalogue |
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

**Repair** re-registers Wine HTML components and reapplies per-application Windows 8.1 compatibility. It does not reinstall missing Paint binaries or manage licences. Desktop registration preserves custom default handlers unless you explicitly replace the Assets handler. Where an old default was replaced, its desktop ID is saved under `previous-handler` or `previous-clip-handler` in the Bridge config folder. `csp-bridge unregister` restores it.

## Privacy

Bridge has no telemetry and no account of its own. It downloads the installer from CELSYS and Wine from WineHQ, checks fixed checksums where they exist, and opens the pages that you choose. Passwords are only entered on the pages and in the apps of CELSYS. Diagnostics are off by default and stay on your computer.
