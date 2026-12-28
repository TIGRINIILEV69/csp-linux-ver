# Paint desktop shortcut for KDE Wayland

Use this optional shortcut with CSP Bridge 0.2.5, Clip Studio Paint 2.0.6, Wine 11.23, pen driver revision 13 and Xwayland. The regular Bridge installer and application menu stay unchanged.

Start a new Paint session from the desktop shortcut. The wrapper passes the drawing path to Bridge, which chooses the Wine runner. If Paint is already running, the wrapper forwards the request without starting another helper.

- Bridge runs `paint-window.cpp` with `--windowed` to restore a maximized frame and reduce a monitor-sized or work-area-sized window to 90% of the available space. The shortcut uses `--cursor-only` to look up that window for the crosshair. This keeps the two helpers from resizing the same window.
- `paint-cursor.cpp` shows a crosshair when Xwayland reports a mouse over the main Paint window and the cursor is fully transparent. It leaves visible cursors alone, removes its crosshair for pen input and exits with the window. It sends no clicks.

The window class and pointer device names depend on the Paint version and Xwayland backend.

## Recreate the shortcut

[Install Bridge and Paint](../../README.md#use-on-another-computer) first. Use the 2.0 profile. If the Paint menu entry is missing, run `~/.local/share/csp-bridge/csp-bridge shortcuts`. The build uses wineg++, g++, X11, XFixes and Xi development files. The shortcut also needs pgrep, xdg-user-dir and desktop-file-utils.

Run these commands from this directory. They keep a backup of an existing desktop shortcut on the first install.

```sh
(
    set -eu
    data="${XDG_DATA_HOME:-$HOME/.local/share}"
    base="$data/csp-bridge"
    entry="$data/applications/csp-paint-2.desktop"
    desktop="$(xdg-user-dir DESKTOP)"
    target="$desktop/CLIP STUDIO PAINT 2.0.desktop"
    test -x "$base/csp-bridge"
    test -f "$entry"
    test -d "$desktop"
    out=$(mktemp -d)
    trap 'rm -rf -- "$out"' EXIT
    wineg++ -m64 -O2 -Wall paint-window.cpp -o "$out/paint-window.exe" -luser32
    g++ -O2 -Wall -Wextra paint-cursor.cpp -lX11 -lXfixes -lXi -o "$out/paint-cursor"
    cp "$entry" "$out/paint.desktop"
    desktop-file-edit --set-key=Exec --set-value="\"$base/launch-paint\" %f" "$out/paint.desktop"
    desktop-file-validate "$out/paint.desktop"
    if [ -f "$target" ] && [ ! -e "$base/paint-shortcut.original" ]; then
        cp -p "$target" "$base/paint-shortcut.original"
    fi
    install -m 755 launch-paint "$out/paint-window.exe.so" "$out/paint-cursor" "$base/"
    install -m 755 "$out/paint.desktop" "$target"
)
```

## Mouse and pen handoff

Pen driver revision 9 corrects mouse clicks after the pen, so the following desktop-wide setting is only a matter of taste. It makes the mouse pick up at the last pen position. While the pen lies on the tablet, KWin then keeps moving the mouse back to it. If the mouse sticks to the pen, turn the setting off. Record the current value first so you can restore it later.

```sh
kreadconfig6 --file kcminputrc --group Tablet --key SyncWithMouse --default unset
kwriteconfig6 --file kcminputrc --group Tablet --key SyncWithMouse --type bool --notify true
```

Save your work, close Paint and reopen it from the desktop shortcut. Drag the title bar and test pen pressure. Lift the pen, move the mouse across the canvas, then select another tool in the toolbar. Repeat several times. The crosshair should give way to the normal pointer over the toolbar. The helpers do not change menu hover behavior or guarantee recovery of dropped clicks. That is the job of the pen driver.

The canvas cursor may have been missing because Paint was never told that the pen had left. Revision 9 does that. Try Paint from the regular menu entry first. If the cursor stays visible there, you do not need `paint-cursor`.

## Undo

Close Paint after saving your work. If the setup saved `paint-shortcut.original` in the Bridge data directory, copy it back over the desktop shortcut. Otherwise remove the new shortcut. The regular menu entry still launches Paint through Bridge.

If you changed the KDE setting and it was previously unset, run `kwriteconfig6 --file kcminputrc --group Tablet --key SyncWithMouse --notify --delete`. If it had a value, repeat the write command with that value.
