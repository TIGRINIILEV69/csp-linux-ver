<div align="center">

<img src="resources/mark.svg" alt="CSP Bridge logo" width="96">

# CSP Bridge

**Clip Studio Paint on Linux, with working pen pressure.**

[![Build](https://github.com/TIGRINIILEV69/csp-linux-ver/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/TIGRINIILEV69/csp-linux-ver/actions/workflows/build.yml)
[![Licence: AGPL v3+](https://img.shields.io/badge/licence-AGPL--3.0--or--later-blue)](LICENSE)
![Platform: Linux](https://img.shields.io/badge/platform-Linux-lightgrey)

[Installation](#installation) · [Documentation](#documentation) · [Report a bug](https://github.com/TIGRINIILEV69/csp-linux-ver/issues) · [Changelog](CHANGELOG.md)

<img src="docs/home.png" alt="The Home page of CSP Bridge" width="800">

</div>

## About

CSP Bridge installs the Windows version of Clip Studio Paint on Linux and starts it like any other app. It uses [Wine](https://www.winehq.org) and fixes the parts of it that get in the way of drawing.

## Features

- **Easy setup:** downloads Paint from CELSYS and installs it for you
- **Working pens:** pressure, tilt and eraser, and switching between pen and mouse
- **Many tablets:** Wacom, Huion, Gaomon, XP-Pen, UGEE, Veikk and others that Linux supports
- **Clip Studio Assets:** download brushes and 3D models from the official store
- **Your account:** quick links to your profile, downloads and devices
- **Backups:** save and restore your brushes, materials and settings

## Installation

You need a 64-bit PC with Arch, Debian 13, Ubuntu 24.04, Linux Mint 22, Fedora, openSUSE Tumbleweed or a distribution based on one of them.

1. Get the code and print the command that installs the needed packages:

   ```sh
   git clone https://github.com/TIGRINIILEV69/csp-linux-ver.git
   cd csp-linux-ver
   ./install --packages
   ```

2. Run the printed command.
3. Install Bridge as your normal user, without `sudo`:

   ```sh
   ./install
   ```

The last step can take from a few minutes to an hour. See the [installation guide](docs/INSTALL.md) for requirements, updating and removing.

## Usage

1. Open **CSP Bridge** from your application menu.
2. Click **Install Paint**. Version 2.0.6 is the tested one.
3. Click **Launch Paint** and sign in, or start the trial.

## Documentation

- [Installation](docs/INSTALL.md): requirements, setup, updating, removing
- [User guide](docs/GUIDE.md): store, account, tablet settings, backups, files, privacy
- [Troubleshooting](docs/TROUBLESHOOTING.md): common problems, known limits, diagnostics
- [Pen support](docs/PEN_DRIVER.md): what Bridge changes in Wine, and why
- [Testing](docs/TESTING.md): automatic tests and the checklist for real tablets

## Contributing

Bug reports, tablet test results and pull requests are welcome. [CONTRIBUTING.md](CONTRIBUTING.md) explains how to build and test.

## Licence

[AGPL-3.0-or-later](LICENSE) © 2026 the CSP Bridge authors. Parts adapted from Wine are listed in [CONTRIBUTING.md](CONTRIBUTING.md#licences).

CSP Bridge is an independent project, not made or supported by CELSYS. You need your own Clip Studio Paint licence or the trial. CLIP STUDIO PAINT and CLIP STUDIO are trademarks of CELSYS, Inc. Other names belong to their owners.
