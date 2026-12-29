# Contributing

## Report a bug

Look at [Troubleshooting](docs/TROUBLESHOOTING.md) first. Then [open an issue](https://github.com/TIGRINIILEV69/csp-linux-ver/issues) with:

- your distribution, desktop and tablet
- the versions of CSP Bridge and Clip Studio Paint
- what you did, what happened and what you expected
- for pen problems, the diagnostics log: choose **Installation → Start diagnostics**, repeat the problem and choose **Open log**. It contains no strokes, pictures, names or links.

Results with a real tablet help too, even if everything works. Use the checklist in [Testing](docs/TESTING.md).

## Build and test

`./install --packages` prints the command for the packages. Then:

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --parallel 8
```

The tests need neither Paint, Wine nor a tablet. [Testing](docs/TESTING.md) describes them, including a simulated pen display for the Wine driver. Run that one too if you change something in `driver`.

GitHub builds every pull request on Arch, Debian, Ubuntu, Fedora and openSUSE.

## Source code

| Folder | Contents |
| --- | --- |
| `src/core` | Everything that works without a display: `runtime` for downloads, Wine setup and starting apps, `pendriver` for building the corrected Wine, `tablets` for detection, `system` for distributions, `desktop` for menu entries and handlers, `library` for backups, `diagnostics` for the observer, `links` for official addresses |
| `src/ui` | The window and its pages, KDE's pens and displays |
| `src/web` | The store inside Bridge, a separate module that is only loaded when needed |
| `driver` | C code that becomes part of Wine on the user's computer. [Pen support](docs/PEN_DRIVER.md) explains it |
| `resources` | Pictures and the package names of the distributions |
| `extras` | An optional desktop shortcut for KDE |
| `tests` | Unit tests and the simulated pen display |

## Licences

CSP Bridge is free software under the [GNU Affero General Public License](LICENSE), version 3 or any later version. It comes without any warranty.

`driver/desktop/save.rc` is adapted from Wine and also available under the GNU Lesser General Public License, version 2.1 or later. Pen support is compiled on the user's computer from the source code of [Wine](https://www.winehq.org), which has the same licence.

Do not add software, accounts or materials of CELSYS to this repository.
