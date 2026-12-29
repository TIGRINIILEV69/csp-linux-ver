# Testing

Three layers, from fast to complete. None needs an account, and only the last one needs Clip Studio Paint and a tablet.

| Layer | Needs | Time | Covers |
| --- | --- | --- | --- |
| Offline tests | CMake, Qt 6.4 with its test module (6.6 for all of them), a C and C++ compiler, XInput2 headers, `libubsan` on Fedora | 5 s | Launcher, interface and the driver's C code with a scripted X server |
| Simulated pen display | The driver, wineg++, Xwayland, wayland-scanner and wayland-protocols | 1 min | The real driver in real Wine |
| Checklist | Clip Studio Paint and a tablet | 10 min | Everything the simulation cannot know |

## Offline tests

```sh
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --parallel 8
```

Every test has a temporary home folder and fake programs, so nothing reaches your files, Wine, the desktop or the internet.

| Tests | Cover |
| --- | --- |
| `driver.*` | One process per scenario of the driver's click and pen handling |
| `core_test` | Files, commands, links, locks, installation, downloads, backups |
| `pendriver_test` | Patching, building, naming and choosing the private driver |
| `desktop_test` | Menu entries and handlers |
| `diagnostics_test`, `program_test` | The built program: the observer process, the command line |
| `ui_test`, `kde_test`, `web_test` | The window, a fake KWin on a private bus, the embedded catalogue with a local server |

`BRIDGE_WINE_SOURCE=/path/to/wine-11.23` also checks that the patch applies to the original source. `BRIDGE_WEB_TEST=1` loads a public catalogue page.

## Simulated pen display

`tests/rig` contains a small headless Wayland compositor with one mouse and one pen, a minimal window manager and a Windows application with a Wintab context. Xwayland connects to the compositor and creates its real pen device. The test sends the same protocol events as KWin and Mutter and then checks which clicks, pointer moves and pressure packets the application received.

```
test ── commands ──▶ compositor ── tablet-v2 ──▶ Xwayland ── XInput2 ──▶ Wine + private driver ──▶ canvas.exe
  ▲                                                                                                   │
  └────────────────────────── "down canvas 300 300", "packet canvas 1 30000 …" ◀─────────────────────┘
```

It does not touch the desktop session. The compositor has a private runtime folder, Xwayland picks a free display and Wine uses a temporary prefix.

```sh
build/csp-bridge pen-fix
export BRIDGE_RIG_WINE=$(build/csp-bridge status | sed -n 's/^Paint runner //p')
ctest --test-dir build --label-regex rig --parallel 6 --output-on-failure
```

`build/tests/rig/rig_test LostRelease` runs one group and `build/tests/rig/rig_test hoverDoesNotDrag` one test. Without a prefix each group creates its own of about 400 MB in the temporary folder.

| Variable | Effect |
| --- | --- |
| `BRIDGE_RIG_PREFIX` | Reuse a Wine prefix. Groups with the same prefix take turns. A prefix with Clip Studio in it is refused. |
| `BRIDGE_RIG_SEEDS`, `BRIDGE_RIG_FIRST_SEED` | Number of random sessions, 3 by default, and where to start |
| `BRIDGE_RIG_LOG` | Print the diagnostics log of the launcher test |

The `TitleBar` group has the test window issue a caption move on a press. The simulated window manager ignores delegated moves but handles explicit positions via `_NET_MOVERESIZE_WINDOW`. Mouse and pen drags must move the window by the expected offset, including past the left edge, end on release and allow another click. A mouse click on the title bar after using the pen must finish without touching the pen again.

The `Desktop` group creates a window with Paint’s frame class on a simulated display with a 30-pixel panel. It checks left and right tiling, maximisation, dragging away to restore, and pen release. It also opens Wine’s real Save As dialogue, checks Details view and the path before and after navigating up, resizes and cancels, then reopens it and verifies the returned filename, extension and filter. The test application does not write a drawing.

The `Frame` group has a window that draws its own title bar and cuts off its border as Paint does. It checks the size and shape of the window on the X server and inside Wine when it is maximised, in full screen from both states, and back. Clicks in the outermost corners must arrive in place. Revision 13 fails all four tests with the reported gap of 4 pixels.

When the runner contains the startup helper, `Launcher` checks three startup sequences. One window fills the entire monitor. The other two start at 800×600, pause during loading and then fill the 1920×1050 work area above a simulated KDE panel, with and without four-pixel resize borders. All three must end up maximised.

The first sequence also creates a layered 1×1 owner, a menu and a dialogue using Paint's actual window classes. Only the owner bypasses the window manager. The dialogue must point to the editor as its transient parent. KDE's skip-switcher hint must be set on the menu and clear on the dialogue.

A random session plays 40 actions: taps, strokes, clicks, lost releases, focus changes, pauses, and mouse clicks beside a resting pen or right after it. It then checks that no click was invented or moved, that every press ended, that packets came only while the pen was announced and that both devices still work. If one fails, the test prints the actions.

### Results for 0.3.0

Revision 14, once as the changed driver next to the Wine of Arch and once as the complete private Wine: all groups pass, and 300 of 300 random sessions each.

The real Clip Studio Paint 2.0.6 (trial, without an account) was started with both in a headless KWin 6.8.4 with a simulated pen, a mouse and a 44-pixel panel. Checked there: no pixel of the desktop at the edges when maximised, in full screen and back; the size after a restart; title bar drags to the edges and away; taking turns between pen and mouse; the companion app and its sign-in window; the diagnostics.

Bridge itself was built with its documented packages, and passed the offline tests, on the distributions in [build.yml](../.github/workflows/build.yml).

### Results for 0.2.1

Wine 11.23 from the Arch package, Xwayland 26.1.0, CachyOS, December 2026.

| | Revision 6 | Revision 7 | Revision 8 | Revision 9 |
| --- | --- | --- | --- | --- |
| `Ordinary`: taking turns, strokes, side button, light touch, popups | 6 of 7 | 6 of 7 | 7 of 7 | 7 of 7 |
| `Switching`: from the pen to the mouse and back | | | 2 of 9 | 9 of 9 |
| `LostRelease`: the pen's release never arrives | 1 of 11 | 11 of 11 | 11 of 11 | 11 of 11 |
| `StuckMouse`: the mouse's release never arrives | 0 of 2 | 2 of 2 | 2 of 2 | 2 of 2 |
| `Windows`: palettes, other applications, several contexts | 2 of 6 | 6 of 6 | 6 of 6 | 6 of 6 |
| `Busy`: input while the application is blocked | 2 of 2 | 2 of 2 | 2 of 2 | 2 of 2 |
| `Eraser` | 0 of 4 | 4 of 4 | 4 of 4 | 4 of 4 |
| `OriginalPath`: the workaround turned off | 1 of 1 | 1 of 1 | 1 of 1 | 1 of 1 |
| `Launcher`: Bridge, driver and diagnostics together | not applicable | not applicable | 1 of 1 | 1 of 1 |
| Random sessions with strict checks, before 0.2.1 | 5 of 48 | 468 of 480 | 960 of 960 | |
| The same with the resting pen and clicks right after the pen | | | | 600 of 600 |

The launcher test needs the revision that belongs to the launcher.

### Real KWin

The same situations were played in KWin 6.8.4 with rootless Xwayland 26.1, which is what a KDE desktop uses. It ran headless with software rendering, and a small KWin plugin stood in for the mouse and the tablet. The setup is not part of this repository, because it needs KWin's own headers.

| Random sessions in KWin | Revision 8 | Revision 9 |
| --- | --- | --- |
| Default settings | 0 of 50 | 200 of 200 |
| With `SyncWithMouse=true` | | 100 of 100 |

### Delay

Time from the input device to the application's message, measured in that KWin session. The two drivers and Wine without the workaround differ less than two runs of the same driver.

| | Revision 8 | Revision 9 |
| --- | --- | --- |
| Mouse movement, median | 0.4 to 0.7 ms | 0.4 to 0.7 ms |
| Mouse press or release, median | 0.5 to 0.9 ms | 0.5 to 0.9 ms |
| Pen stroke, median | 0.4 to 0.7 ms | 0.5 to 0.7 ms |
| Pen stroke at 1000 reports a second, median and 99th percentile | 0.2 and 0.8 ms | 0.2 and 1.0 ms |

### Limits

- In the simulated pen display Xwayland runs with one root window. Desktops run it without one. The device code is the same, window focus is not. The KWin sessions above cover that case.
- The order of events follows the source code of KWin and Mutter. A compositor can behave differently on a real tablet.
- Wine's Wintab queue holds a limited number of packets. If an application is blocked during a stroke, the newest packets are lost. The random sessions accept that if Wine reports it, and check that the next stroke is complete.
- The application is not Paint. How Paint reacts to the corrected events needs the checklist.

## Checklist with Clip Studio Paint

On KDE with a dark theme, open **Open file** in Bridge. Check normal, alternate and selected rows. Launch Paint 2.0.6 and leave Bridge open. Verify distinct Bridge and Paint icons, no blank Alt+Tab entries and a working **File → New** dialogue. Drag Paint partly off the left, right and bottom edges and back. Check that the next click works.

Paint has to fill the screen when maximised, and in the full screen of KDE (**More Actions → Fullscreen** in its window menu). Nothing of the desktop may show at the edges. Drag the title bar to the top, then back down. Drop it on each side edge with the mouse and pen. Check the panel remains visible, the floating size returns and palettes stay independent. On a second monitor, repeat using that monitor’s edges. In **File → Save As**, check the folder path, visit Pictures and a subfolder, then go up. Change format and cancel. Reopen, save a new test drawing as `.clip`, then check the overwrite prompt and cancel it.

Check that **Drawing tablet** lists the tablet and says that pen support is ready. Turn on **Installation → Start diagnostics** and open Paint from Bridge. Choose **File → Preferences → Tablet → Wintab** and a brush whose size follows the pressure. After each step click a menu with the mouse and draw one stroke with the pen.

1. Draw with the pen, then use the mouse. Repeat a few times, quickly.
2. Press the pen on the canvas and lift it over a window title bar, a desktop panel and a window of another application.
3. Tap a tool, a brush and a colour, and draw right after each. The first stroke needs pressure.
4. Open a menu, a dropdown and a dialogue with the pen. Close them with the mouse, and the other way around.
5. Move a floating palette and the Paint window with the pen, then with the mouse.
6. Switch to another application and back. Draw immediately.
7. Use both side buttons on the canvas and on a palette.
8. Turn the pen over if it has an eraser.
9. Keep a reference image from another application on top of the canvas and tap it. Nothing may appear below it.
10. Drag a slider with a very light touch.
11. Draw with the pen and lay it down on the tablet. Use the mouse on menus, on palettes and for a stroke on the canvas. Then pick the pen up and draw.
12. Draw with the pen, take it away and click with the mouse without moving it. The click belongs where the mouse cursor is.

If something fails, note the time, the step, the desktop (KDE or GNOME, and its version) and the tablet model. Send `paint.log`. It contains no positions, names or pictures. In the lines near that time, `lost_release`, `mouse_recovered`, `mouse_placed`, `pen_in` and `pen_out` show whether the new code was involved. To compare with the original input path, start Paint with `CSP_BRIDGE_XI2=0 ~/.local/share/csp-bridge/csp-bridge paint`.
