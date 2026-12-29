# CSP Bridge

Clip Studio Paint on Linux, with working pen pressure. CSP Bridge installs the Windows version under Wine, repairs the parts of Wine that drawing tablets need, and connects the official [Clip Studio Assets](https://assets.clip-studio.com/) store and your Clip Studio account.

![The Home page of CSP Bridge](docs/home.png)

CSP Bridge is an independent project. CELSYS neither makes nor supports it. You need your own license or the trial of Clip Studio Paint. No software, account or material of CELSYS is part of this repository.

## What it does

- **Installs Paint** straight from CELSYS into its own Wine environment. Several releases can live side by side.
- **Makes pens work.** Pressure, tilt and eraser, no lost stroke or click when you switch between pen and mouse, and a window that fills the screen without a gap. Bridge builds the corrected Wine for this on your computer, without any setting.
- **Tablets.** Recognizes tablets from Wacom, Huion, Gaomon, XP-Pen, UGEE, Veikk and others, tests their pressure, and on KDE maps the pen to a screen.
- **Assets.** Browse the store in your browser or inside Bridge. *Download* on the website hands the material to Clip Studio.
- **Account.** Direct ways to your account, profile, downloads and device list.
- **Backups** of your brushes, materials and settings.

## Requirements

| | |
| --- | --- |
| Computer | 64-bit Intel or AMD processor, 4 GiB of free space for Paint, 3 GiB more while pen support is built |
| System | A distribution with Qt 6.4 or later: Arch, CachyOS, Debian 13, Ubuntu 24.04, Linux Mint 22, Fedora, openSUSE Tumbleweed and their relatives |
| Desktop | Any, on Wayland (with Xwayland) or X11. The pen was tested most on KDE Plasma and GNOME |
| Tablet | One that Linux supports. If the pen moves the cursor and the pad in Bridge shows pressure, it works in Paint |

You do not need to install Wine. Bridge brings its own unless the one of your distribution fits.

## Install

```sh
git clone https://github.com/TIGRINIILEV69/csp-linux-ver.git
cd csp-linux-ver
./install --packages   # prints the command that installs what is needed. Run that command.
./install              # as your normal user, without sudo
```

The second step also builds pen support. It takes from a few minutes to an hour, depending on the processor and on whether the Wine of your distribution fits. Then open **CSP Bridge** in the application menu:

1. **Home → Install Paint.** Select the release that your license covers. Version 2.0.6 is the one that was tested. The others are experimental.
2. **Launch Paint.** To try it without a license, choose the trial. You sign in and activate in Paint or Clip Studio yourself.
3. In Paint, check that **File → Preferences → Tablet** is set to **Wintab**.

[docs/GUIDE.md](docs/GUIDE.md) explains the store, pen settings, backups, diagnostics and where everything is stored.

## Update and remove

To update, run `git pull && ./install` in the same folder and restart Bridge and Paint. Your installations, settings and backups stay. If an update of your distribution changes its Wine, Bridge adapts pen support by itself.

To remove Bridge, choose **Installation → Remove CSP Bridge** or run `~/.local/share/csp-bridge/csp-bridge unregister`. This keeps Paint, your materials and backups and tells you where they are.

## If something does not work

| Problem | Try this |
| --- | --- |
| Bridge does not build | Run the command from `./install --packages`. The message above it names what is missing. |
| "No tablet found" | Reconnect the tablet. Pair it first if it uses Bluetooth. For models that Linux does not support, [OpenTabletDriver](https://opentabletdriver.net) can help. |
| The pad in Bridge shows no pressure | The problem is outside of Paint: check the tablet settings of your desktop, and remove the manufacturer's driver if you installed one. |
| The pad works, Paint has no pressure | **Drawing tablet** should say that pen support is ready. Start Paint from Bridge or its menu entry, and check that its tablet service is Wintab and that the brush uses pen pressure. |
| Strokes are offset | Select the right screen for the pen. In Paint, try *Use mouse mode in tablet driver settings*. More in the [guide](docs/GUIDE.md#pressure-and-position). |
| Pen support is not ready | **Drawing tablet** shows the reason, usually missing packages with the command that installs them. Then launch Paint again. |
| Something else | Choose **Installation → Start diagnostics**, repeat the problem and open an issue with the log. It contains no strokes, pictures, names or links. |

## Known limits

- Clip Studio's own store page can stay empty under Wine. Use the store in your browser or in Bridge.
- Paint for Windows does not follow the display scaling of Linux. On high-resolution screens, choose a larger interface in Paint’s own preferences.
- Touch gestures and tablet buttons are what your desktop makes of them. Assign keyboard shortcuts there.

## Privacy

Bridge has no telemetry and no account of its own. It downloads the installer from CELSYS and Wine from WineHQ, checks fixed checksums where they exist, and opens the pages that you choose. Passwords are only entered on the pages and in the apps of CELSYS. Diagnostics are off by default and stay on your computer.

## Development

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --parallel 8
```

The tests need neither Paint, Wine nor a tablet. [docs/TESTING.md](docs/TESTING.md) describes them, including a simulated pen display for the Wine driver, and has a checklist for real tablets. [docs/PEN_DRIVER.md](docs/PEN_DRIVER.md) explains the changes to Wine.

| Folder | Contents |
| --- | --- |
| `src/core` | Everything that works without a display: `runtime` for downloads, Wine setup and starting apps, `pendriver` for building the corrected Wine, `tablets` for detection, `system` for distributions, `desktop` for menu entries and handlers, `library` for backups, `diagnostics` for the observer, `links` for official addresses |
| `src/ui` | The window and its pages, KDE's pens and displays |
| `src/web` | The store inside Bridge, a separate module that is only loaded when needed |
| `driver` | C code that becomes part of Wine on the user's computer |
| `extras` | An optional desktop shortcut for KDE |
| `tests` | Unit tests and the simulated pen display |

## License

Copyright © 2026 the CSP Bridge authors.

CSP Bridge is free software under the [GNU Affero General Public License](LICENSE), version 3 or any later version. It comes without any warranty. `driver/desktop/save.rc` is adapted from Wine and also available under the GNU Lesser General Public License, version 2.1 or later. Pen support is compiled on your computer from the source code of [Wine](https://www.winehq.org), which has the same license.

CLIP STUDIO PAINT and CLIP STUDIO are trademarks of CELSYS, Inc. Wine, Wacom, Huion, XP-Pen and other names belong to their owners.
