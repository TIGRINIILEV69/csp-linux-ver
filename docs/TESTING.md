# Testing

Three layers, from fast to complete. None needs Clip Studio Paint, a tablet or an account.

| Layer | Needs | Time | Covers |
| --- | --- | --- | --- |
| Offline tests | Python, PyQt6, a C compiler with XInput2 headers | 1 s | Launcher, interface and the driver's C code with a scripted X server |
| Simulated pen display | The driver, winegcc, Xwayland, wayland-scanner and wayland-protocols | 1 min | The real driver in real Wine |
| Checklist | Clip Studio Paint and a tablet | 10 min | Everything the simulation cannot know |

## Offline tests

```sh
python3 -m unittest discover -s tests
```

`BRIDGE_WINE_SOURCE=/path/to/wine-11.23` also checks that the patch applies to the original source. `BRIDGE_WEB_TEST=1` loads a public catalog page on a graphical session.

## Simulated pen display

`tests/rig` contains a small headless Wayland compositor with one mouse and one pen, a minimal window manager and a Windows application with a Wintab context. Xwayland connects to the compositor and creates its real pen device. The test sends the same protocol events as KWin and Mutter and then checks which clicks, pointer moves and pressure packets the application received.

```
test ── commands ──▶ compositor ── tablet-v2 ──▶ Xwayland ── XInput2 ──▶ Wine + private driver ──▶ canvas.exe
  ▲                                                                                                   │
  └────────────────────────── "down canvas 300 300", "packet canvas 1 30000 …" ◀─────────────────────┘
```

It does not touch the desktop session. The compositor has a private runtime folder, Xwayland picks a free display and Wine uses a temporary prefix.

```sh
python3 -m bridge pen-fix
BRIDGE_RIG_WINE=$(ls -d ~/.local/share/csp-bridge/runners/*-r7-*/bin/wine) python3 -m unittest tests.test_rig -v
```

| Variable | Effect |
| --- | --- |
| `BRIDGE_RIG_PREFIX` | Reuse a Wine prefix. Classes can run in parallel if each has its own. |
| `BRIDGE_RIG_SEEDS`, `BRIDGE_RIG_FIRST_SEED` | Number of random sessions, 3 by default, and where to start |
| `BRIDGE_RIG_LOG` | Print the diagnostics log of the launcher test |

A random session plays 40 actions: taps, strokes, clicks, lost releases, focus changes and pauses. It then checks that no click was invented or moved, that every press ended and that both devices still work.

### Results for 0.1.6

Wine 11.23 from the Arch package, Xwayland 26.1.0, CachyOS, December 2026.

| | Revision 6 | Revision 7 |
| --- | --- | --- |
| Ordinary use: taking turns, strokes, side button, light touch, popups | 6 of 6 | 6 of 6 |
| `LostRelease`: the pen's release never arrives | 1 of 11 | 11 of 11 |
| `StuckMouse`: the mouse's release never arrives | 0 of 2 | 2 of 2 |
| `Windows`: palettes, other applications, several contexts | 2 of 6 | 6 of 6 |
| `Busy`: input while the application is blocked | 2 of 2 | 2 of 2 |
| `Eraser` | 0 of 4 | 4 of 4 |
| `OriginalPath`: the workaround turned off | 1 of 1 | 1 of 1 |
| `Launcher`: Bridge, driver and diagnostics together | not applicable | 1 of 1 |
| Random sessions with strict checks | 4 of 48 | 120 of 120 |

### Limits

- Xwayland runs with one root window here. Desktops run it without one. The device code is the same, window focus is not.
- The order of events follows the source code of KWin and Mutter. A compositor can behave differently on a real tablet.
- The application is not Paint. How Paint reacts to the corrected events needs the checklist.

## Checklist with Clip Studio Paint

Update the pen fix, turn on **Installation → Start diagnostics** and open Paint from Bridge. Choose **File → Preferences → Tablet → Wintab** and a brush whose size follows the pressure. After each step click a menu with the mouse and draw one stroke with the pen.

1. Draw with the pen, then use the mouse. Repeat a few times, quickly.
2. Press the pen on the canvas and lift it over a window title bar, a desktop panel and a window of another application.
3. Tap a tool, a brush and a color, and draw right after each. The first stroke needs pressure.
4. Open a menu, a dropdown and a dialog with the pen. Close them with the mouse, and the other way around.
5. Move a floating palette and the Paint window with the pen, then with the mouse.
6. Switch to another application and back. Draw immediately.
7. Use both side buttons on the canvas and on a palette.
8. Turn the pen over if it has an eraser.
9. Keep a reference image from another application on top of the canvas and tap it. Nothing may appear below it.
10. Drag a slider with a very light touch.

If something fails, note the time, the step, the desktop (KDE or GNOME, and its version) and the tablet model. Send `paint.log`. It contains no positions, names or pictures. In the lines near that time, `lost_release` and `mouse_recovered` show whether the new code was involved. To compare with the original input path, start Paint with `CSP_BRIDGE_XI2=0 python3 csp-bridge.pyz paint`.
