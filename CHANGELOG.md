# Changelog

## 0.3.0

Ready for more than one computer: Bridge now works on every current x86-64 distribution.

- Paint fills the screen. A maximised window left a gap of 4 pixels in which the desktop showed, and the full screen mode of the window manager left a frame on all sides. Bridge also no longer starts Paint at 90% of the screen. It opens maximised or at the size you chose.
- Pen support needs no switch any more. `./install` builds it, and Bridge builds it in the background if it is missing, older than Bridge, or if an update of the system’s Wine has changed the files it was made for. The button on the tablet page is gone.
- Pen support works with any distribution and any version of Wine, or without Wine. Where the changed driver does not fit, Bridge builds a complete private Wine 11.23.
- The picture on the Home page keeps its proportions at every window size.
- **Drawing tablet** lists the connected tablets with their features, recognises them by libwacom’s names and says so if Linux has no pen for a tablet. It opens the tablet settings of GNOME and Cinnamon as well as those of KDE.
- New **Account** page for the account, public profile, downloads, sign-in help and devices. Store, help and account pages open in your language if CELSYS has it.
- **Remove CSP Bridge** and `csp-bridge unregister` remove the launcher and give links and drawings back to the previous programs. Paint and your data stay.
- If a package is missing, Bridge shows the command that installs it on Arch, Debian, Ubuntu, Fedora or openSUSE. `./install --packages` does the same for building Bridge.
- Bridge builds with Qt 6.4 (Ubuntu 24.04, Linux Mint 22). It needed 6.6 before.
- Fixed a crash of Paint at its first start if the session ended within seconds after the installation. Wine had not saved Paint’s settings yet.
- Build errors show the actual compiler error, and long builds show their progress.
- The diagnostics no longer need Wine’s development tools.
- CSP Bridge is licensed under the AGPL, version 3 or later.
- To update, run `./install` and restart Bridge and Paint.

## 0.2.5

- Paint’s standard **Save As** dialogue opens larger with a copyable folder path, sidebar shortcuts, larger text and a detailed file list. Resizing carries over within a session.
- Drag the Paint 2.0.6 title bar to the top to maximise, or to either side for half of the work area. Drag away to restore the floating size. Mouse and pen use the same release handling.
- Both changes use private Wine runner revision 13. Run `./install`, reopen Bridge, select **Drawing tablet → Update pen fix** and restart Paint.

## 0.2.4

- The drawing and installer file pickers follow the desktop theme, including alternate rows and selections.
- The hidden `.clip` file handler leaves Paint's window class to the Paint shortcut. On KDE the running launcher and Paint have separate icons.
- Wine runner revision 12 keeps Paint 2.0.6's invisible helper windows and temporary menus out of the task switcher. Real dialogues remain attached to Paint. Title-bar drags can move the frame partly off screen on KDE with a mouse or pen.
- To update an existing installation, run `./install`, select **Drawing tablet → Update pen fix** and reopen Paint from Bridge.

## 0.2.3

- Bridge accepts signed-in Assets download links with a trailing slash and bracketed query parameters. It preserves the original link for Clip Studio and clears the query from Bridge’s process arguments while asking for confirmation.
- Wine runner revision 11 waits for Paint’s workspace to load before checking the window size. It restores windows that fill the desktop above a panel as well as those that cover the entire monitor.
- Run `./install`, choose **Drawing tablet → Update pen fix**, then reopen Paint from Bridge. The optional KDE shortcut now leaves window sizing to Bridge.

## 0.2.2

- Repeated launcher requests reuse the running window. Repeated links for a material share one confirmation while it is open.
- Assets uses the default browser for shopping and social sign-in. The optional embedded store retains cookies and a disk cache.
- **Downloads** distinguishes the installed release’s local catalogue from account history. Installed releases have a check mark.
- Private Wine driver revision 10 handles Paint 2.0.6 title-bar drags in Wine and restores a movable startup window when built with wineg++. Choose **Drawing tablet → Update pen fix** and reopen Paint from Bridge.

## 0.2.1

Pen driver revision 9. Run `./install`, select **Drawing tablet → Update pen fix**, then reopen Paint from Bridge.

This fixes going back to the mouse after using the pen. Each case was reproduced with revision 8. The first three appeared in the simulated pen display and in a headless KWin 6.8.4 with a virtual pen, the last one with the scripted X server.

| Before | Now | Test |
| --- | --- | --- |
| Paint never heard that the pen had left. Xwayland does not say so. An application can then keep waiting for the pen while the mouse is used | The driver sends the Wintab message for a pen that comes or leaves (`WT_PROXIMITY`), at the latest before the first mouse movement | `applicationHearsThatThePenLeft`, `mouseMovesAfterASilentPen`, `penTurnedOver` |
| A pen lying on the tablet reports small movements. Each one took the pointer away from the mouse. Mouse clicks landed at the pen, a click on a palette hit the canvas, and mouse strokes jumped to the pen | While the mouse is in use, the pen counts again when it touches, when a side button is pressed, or when it moves about 15 pixels | `penRestsOnTheTabletWhileTheMouseWorks`, `penIsPickedUpAgain` |
| A mouse click right after the pen, without moving the mouse, landed where the pen had been | It lands at the mouse. The wheel and the cursor position that Paint asks for are corrected as well | `clickWithoutMovingTheMouse`, `clickInAnotherApplicationWithoutMoving` |
| Holding a side button with a still hand could release it, on tablets without tilt that report the distance | The button stays pressed | `side_button_without_tilt` |

The new code adds no measurable delay. See [docs/TESTING.md](docs/TESTING.md#delay).

`paint.log` has the new counters `pen_in`, `pen_out` and `mouse_placed`.

## 0.2.0

CSP Bridge is now a C++ program instead of a Python archive. Run `./install` to update. It keeps installations, backups, settings, logs and the pen driver. The pen driver is still revision 8. If you skipped 0.1.7, also select **Drawing tablet → Update pen fix**.

### Rewrite

- The launcher, the window, the observer and the simulated pen display are C++20 with Qt 6.6 or later, built with CMake. Python and PyQt6 are no longer needed.
- The files `driver/wintab_*.h` stay C, because they are compiled as part of Wine's own C driver. The test that runs them against a scripted X server is C for the same reason.
- The embedded catalogue is a separate module, `csp-bridge-web.so`. Commands and the observer start without loading Qt WebEngine. If the module is missing or from another version, the catalogue opens in your browser.
- The program is built for the Qt version of the computer. The portable `csp-bridge.pyz` is gone, and `register` removes an installed one.
- `csp-bridge shortcuts` replaces the scripts `install-shortcuts` and `launch-csp`. `register` updates menu entries that still use the old script.
- KDE's pens are read over D-Bus directly. `gdbus` is no longer needed.
- Diagnostics need `wineg++` instead of `winegcc`. If the observer cannot start, the log now says why.
- `status` prints `Installed yes` or `no`, and `none` without an Assets handler.

### Fixed on the way

- If `xdg-mime` failed to name the current link handler, `register` treated it as missing and could replace another program's handler. It now stops.
- A tap on the pressure pad leaves a dot.

### Tests

The Python tests are now `tests/unit`, `tests/driver` and `tests/rig`. The rig tests have the same names in another spelling, so `test_hover_does_not_drag` is `hoverDoesNotDrag`. [docs/TESTING.md](docs/TESTING.md) has the commands and the results.

## 0.1.7

Pen driver revision 8. Update with **Drawing tablet → Update pen fix**, then reopen Paint from Bridge.

Long random sessions with the simulated pen found three more cases. Each was reproduced on its own before the change.

| Before | Now | Test |
| --- | --- | --- |
| A mouse click could be overlooked if Xwayland stamped its two reports 1 ms apart. If its release then got lost, the button stayed pressed. Seen on the first click in about 1 of 4 fresh starts | Reports are paired by their order, with a small allowance in time | `ordinary_event_a_moment_later` |
| The same if Wine handled the two reports in separate steps | A report that ended one step is still expected in the next | `click_in_two_batches` |
| A mouse press made while drawing is hidden by the pen, but its release still arrived | The release is hidden as well | `click_hidden_by_the_pen` |

## 0.1.6

Pen driver revision 7. Update with **Drawing tablet → Update pen fix**, then reopen Paint from Bridge. Run `register` or **Installation → Install desktop shortcuts** again to get error windows for launches from the desktop.

### Pen and mouse

Every item was reproduced with the revision 6 driver in real Wine 11.23 and Xwayland 26.1 before it was changed. The tests are in `tests/test_rig.py`. They use a simulated pen and a test application, not Clip Studio Paint.

**Cause of most problems.** When a pen that is down moves to another surface, KWin and Mutter send `proximity_out` without a release. The [tablet protocol](https://wayland.app/protocols/tablet-v2) says a release "may not be sent until the button is actually released". If that happens over a window that is not an X11 one, Xwayland never hears about it and keeps the button pressed. The X server merges all pointer devices and reports a press only if no other device holds that button, so the pen blocks the mouse. The same happens in reverse if the pointer leaves with a mouse button down.

| Before | Now | Test |
| --- | --- | --- |
| Mouse clicks disappeared after the pen lost its release | Raw mouse clicks are delivered while the pen blocks them | `test_mouse_works_after_the_pen` |
| Right clicks disappeared after the pen's side button | Same for the middle and right buttons | `test_lost_barrel_button` |
| The returning pen dragged and drew while hovering | The missing release is sent to Paint | `test_hover_does_not_drag`, `test_release_consumed_without_leaving` |
| The next pen tap was lost | A tap is recognised by its pressure | `test_first_tap_after_return` |
| Moving a window never ended, because Wine waits for the release | Wine's wait ignores a button known to be stuck | `test_window_move_ends` |
| The first stroke after a palette click had no pressure | The stroke goes to the canvas under the pen | `test_stroke_right_after_a_palette` |
| The first stroke after another application had no Wintab button | The button state is followed at all times | `test_stroke_that_activates_the_application` |
| A recovered click on a palette hit the canvas behind it | The X server names the window under the pen | `test_pen_presses_a_palette_button_over_the_canvas` |
| Taps on another application's window on top of Paint also clicked the canvas | Same | `test_no_click_through_another_application` |
| A second Wintab context, such as a dialogue's, stopped pressure on the canvas for good | All windows with a context are tracked | `test_second_context_does_not_steal_the_pen` |
| The eraser end used the old path, with a different button number | It works like the tip | `test_eraser_and_pen` |
| Recovered clicks were up to one pixel off | The scaling is rounded correctly | `test_pen_click` |

Also changed without a reproduced failure: recovered positions use the current screen size instead of the size at startup, and a popup that closes on the press no longer leaves the button pressed.

A pen that reports no pressure at all while touching, for example because of a pressure curve in the system settings, still drags normally. Bumping the mouse while drawing does not interrupt the stroke.

### Launcher

- The pen fix stayed active only if `wine` was found as `/usr/bin/wine`. With `/bin` or `/usr/sbin` earlier in `PATH`, Bridge silently used system Wine.
- Backup, restore and repair were allowed during the first half second of a Paint launch, because the process is still called `wine` then.
- Failed commands with long logs, such as the driver build, showed an unrelated line instead of the reason.
- Errors of launches from the application menu or a `.clip` file were invisible. They now open a window.
- The drawing tablet page says why the pen fix is unavailable. Before, the button was just missing.
- Libraries of several Wine users in one installation gave misleading advice to open Paint once.
- Pens with an apostrophe in their name were not listed.
- Closing the window destroyed the browser profile before its page, which Qt warns can crash.
- `install-shortcuts` stopped with an error outside Plasma.

### Speed and structure

- The pressure pad repaints in about 1 ms instead of 18 ms after a long test, and no longer forgets old strokes.
- The driver build uses all processors. A full build took 30 seconds on 16 threads.
- The driver's C files are included by name, so compiler messages point to the right line. A patch that does not apply names the file and the place.
- 54 offline tests instead of 23, and 34 tests with simulated hardware.
