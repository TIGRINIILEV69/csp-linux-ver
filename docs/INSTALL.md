# Installation

- [Requirements](#requirements)
- [Install](#install)
- [First start](#first-start)
- [Update](#update)
- [Remove](#remove)

## Requirements

| | |
| --- | --- |
| Computer | 64-bit Intel or AMD processor, 4 GiB of free space for Paint, 3 GiB more while pen support is built |
| System | A distribution with Qt 6.4 or later: Arch, CachyOS, Debian 13, Ubuntu 24.04, Linux Mint 22, Fedora, openSUSE Tumbleweed and their relatives |
| Desktop | Any, on Wayland (with Xwayland) or X11. The pen was tested most on KDE Plasma and GNOME |
| Tablet | One that Linux supports. If the pen moves the cursor and the pad in Bridge shows pressure, it works in Paint |
| Clip Studio Paint | Your own license or the trial |

You do not need to install Wine. Bridge brings its own unless the one of your distribution fits.

## Install

1. Get the source code:

   ```sh
   git clone https://github.com/TIGRINIILEV69/csp-linux-ver.git
   cd csp-linux-ver
   ```

2. Print the command that installs the needed packages, and run that command:

   ```sh
   ./install --packages
   ```

   On a distribution that Bridge does not know, look up the names for the others in [`resources/packages`](../resources/packages) and install their counterparts.

3. Build and install Bridge as your normal user, without `sudo`:

   ```sh
   ./install
   ```

The last step also builds [pen support](PEN_DRIVER.md). It takes from a few minutes to an hour, depending on the processor and on whether the Wine of your distribution fits.

## First start

Open **CSP Bridge** in the application menu.

1. **Home → Install Paint.** Select the release that your license covers. Version 2.0.6 is the one that was tested. The others are experimental. Several releases can be installed side by side.
2. **Launch Paint.** To try it without a license, choose the trial. You sign in and activate in Paint or Clip Studio yourself.
3. In Paint, check that **File → Preferences → Tablet** is set to **Wintab**.

The [user guide](GUIDE.md) continues from here. If something does not work, see [Troubleshooting](TROUBLESHOOTING.md).

## Update

Run this in the same folder, then restart Bridge and Paint:

```sh
git pull && ./install
```

Your installations, settings and backups stay. If an update of your distribution changes its Wine, Bridge adapts pen support by itself.

## Remove

Choose **Installation → Remove CSP Bridge** or run:

```sh
~/.local/share/csp-bridge/csp-bridge unregister
```

This keeps Paint, your materials and backups and tells you where they are.
