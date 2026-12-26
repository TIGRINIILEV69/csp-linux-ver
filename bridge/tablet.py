"""Tablet diagnostics via Qt and optional KDE Wayland screen mapping."""
import json
import os
import re
import shutil
import subprocess as sp
from PyQt6.QtCore import Qt, QEvent
from PyQt6.QtGui import QColor, QGuiApplication, QPainter, QPen, QPixmap
from PyQt6.QtWidgets import QWidget

from .design import Combo, button, card, label, layout, row
from .runtime import command
from . import wintab


def kde_displays():
    # Qt may round a fractional Wayland scale up to the next integer.
    if not os.environ.get("WAYLAND_DISPLAY") or not shutil.which("kscreen-doctor"):
        return {}, {}
    try:
        outputs = json.loads(command(["kscreen-doctor", "-j"], timeout=3))["outputs"]
        enabled = [o for o in outputs if o.get("enabled")]
        names = {o["id"]: o["name"] for o in enabled}
        scales = {o["name"]: float(o["scale"]) for o in enabled}
        mirrors = {o["name"]: names[o["replicationSource"]] for o in enabled
                   if o.get("replicationSource") and o["replicationSource"] in names}
        return scales, mirrors
    except (OSError, RuntimeError, sp.SubprocessError, ValueError, TypeError, KeyError, AttributeError):
        return {}, {}


def screen_choices(screens, scales, mirrors):
    seen = {}
    choices = []
    warning = ""
    for screen in screens:
        name = screen.name()
        scale = scales.get(name, screen.devicePixelRatio())
        model = screen.model().strip()
        title = f"{name}  ·  {scale:.0%}"
        if model and model != name:
            title += f"  ·  {model[:20]}"
        choices.append((title, name))
        origin = screen.geometry().topLeft()
        key = (origin.x(), origin.y())
        if key in seen and seen[key][1] != scale:
            previous, other_scale = seen[key]
            warning = (f"{previous} ({other_scale:.0%}) and {name} ({scale:.0%}) overlap at different scales. "
                       "This can offset strokes. Use matching scales when mirroring or separate the screens.")
        seen[key] = (name, scale)
    if not warning:
        warning = " ".join(f"{copy} mirrors {source}. Choose {source} for the pen on either display."
                           for copy, source in mirrors.items() if source in {name for _, name in choices})
    return choices, warning


def text_property(name, description):
    # gdbus switches to double quotes if the text has an apostrophe.
    match = re.search(rf"\b{name} = (?:'([^']*)'|\"([^\"]*)\")", description)
    return match and (match[1] if match[1] is not None else match[2])


def devices():
    if not os.environ.get("WAYLAND_DISPLAY") or not shutil.which("gdbus"):
        return []
    bus = ["gdbus", "introspect", "--session", "--dest", "org.kde.KWin", "--object-path"]
    root = "/org/kde/KWin/InputDevice"
    paths = re.findall(r"node (event\d+)\b", command([*bus, root], timeout=3))
    result = []
    for path in paths:
        obj = root + "/" + path
        desc = command([*bus, obj], timeout=3)
        if "tabletTool = true" in desc:
            name, output = text_property("name", desc), text_property("outputName", desc)
            if name and output is not None:
                result.append((name, obj, output))
    return result


def map_screen(name, path, output):
    if (name, path) not in [(n, p) for n, p, _ in devices()]:
        raise RuntimeError("The pen changed. Refresh the tablet list.")
    if output and output not in [s.name() for s in QGuiApplication.screens()]:
        raise RuntimeError("The screen disconnected. Refresh the tablet list.")
    command(["gdbus", "call", "--session", "--dest", "org.kde.KWin", "--object-path", path,
             "--method", "org.freedesktop.DBus.Properties.Set", "org.kde.KWin.InputDevice",
             "outputName", "<'" + output + "'>"], timeout=4)
    if (name, path, output) not in devices():
        raise RuntimeError("KDE did not apply that mapping. Open Tablet settings.")


class Pad(QWidget):
    """Strokes go into a picture, so a long test does not slow down the next one."""

    def __init__(self, value):
        super().__init__()
        self.setMinimumHeight(155)
        self.value = value
        self.reset()
        self.setCursor(Qt.CursorShape.CrossCursor)

    def reset(self):
        self.ink, self.last = None, None
        self.low, self.high = 1.0, 0.0
        self.value.setText("Waiting for a pen")
        self.update()

    def tabletEvent(self, e):
        e.accept()
        if e.type() == QEvent.Type.TabletRelease:
            self.last = None
            if self.ink:
                self.value.setText(f"Pressure range   {self.low:.0%} – {self.high:.0%}")
            return
        if e.pressure() <= 0:
            return
        p = e.position()
        self.low, self.high = min(self.low, e.pressure()), max(self.high, e.pressure())
        self.draw(self.last or p, p, e.pressure())
        self.last = p
        self.value.setText(f"Pen pressure   {e.pressure():.0%}")
        self.update()

    def draw(self, a, b, pressure):
        ratio = self.devicePixelRatioF()
        size = self.size() * ratio
        if self.ink is None or self.ink.size() != size:
            old, self.ink = self.ink, QPixmap(size)
            self.ink.setDevicePixelRatio(ratio)
            self.ink.fill(Qt.GlobalColor.transparent)
        else:
            old = None
        p = QPainter(self.ink)
        if old:
            p.drawPixmap(0, 0, old)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(QPen(QColor("#414365"), 1 + 18 * pressure, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
        p.drawLine(a, b)
        p.end()

    def mousePressEvent(self, e):
        self.value.setText("Mouse input  ·  no pressure")

    def paintEvent(self, e):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.fillRect(self.rect(), QColor("#f6f5f2"))
        p.setPen(QColor("#dad8d4"))
        for x in range(10, self.width(), 18):
            for y in range(10, self.height(), 18):
                p.drawPoint(x, y)
        if self.ink:
            p.drawPixmap(0, 0, self.ink)
        else:
            p.setPen(QColor("#777583"))
            p.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter, "Draw lightly, then press harder")
        p.end()


class Tablet(QWidget):
    def __init__(self, window):
        super().__init__()
        self.window = window
        v = layout(self, gap=15)
        tools = card(v, "Pen mapping", "Choose the screen under the pen. This setting affects all KDE apps.", "tablet")
        self.pen = Combo()
        self.pen.setMinimumWidth(170)
        self.screen = Combo()
        self.pen.currentIndexChanged.connect(self.sync)
        self.apply = button("Apply", self.set_mapping, style="primary")
        tools.addLayout(row(self.pen, self.screen, self.apply, button("", self.refresh, "refresh", "icon", "Refresh devices")))
        self.warning = label("", "notice", True)
        self.warning.hide()
        tools.addWidget(self.warning)
        actions = []
        if shutil.which("kcmshell6"):
            actions += [button("Display scaling", lambda: sp.Popen(["kcmshell6", "kcm_kscreen"]), "external"),
                        button("Tablet settings", lambda: sp.Popen(["kcmshell6", "kcm_tablet"]), "external")]
        self.fix = button("Enable pen fix", self.fix_wine, "pen")
        self.fix.hide()
        tools.addLayout(row(*actions, self.fix, None))
        self.fix_note = label("", "sub", True)
        self.fix_note.hide()
        tools.addWidget(self.fix_note)
        v2 = card(v, "Pressure test", "This pad tests Linux input. In Paint use File → Preferences → Tablet → Wintab.", "pen")
        value = label("", "h")
        self.pad = Pad(value)
        v2.addWidget(self.pad, 1)
        v2.addLayout(row(value, None, button("Clear", self.pad.reset)))
        v2.addWidget(label("If only Paint is offset, try “Use mouse mode in tablet driver settings” under Wintab.", "sub", True))
        v.setStretch(1, 1)

    def fix_wine(self):
        if self.window.confirm("Build the Wine 11.23 pen fix?",
                "Download verified Wine 11.23 source and build a private X11 driver for Paint? "
                "This needs development tools, about 1 GiB of free space and a few minutes. "
                "System Wine stays unchanged. Restart Paint after installation."):
            self.window.work(wintab.build)

    def refresh_fix(self):
        current = wintab.runner()
        enabled = bool(current)
        upgrade = enabled and current.parent.parent != wintab.destination()
        reason = "" if enabled else wintab.unavailable()
        self.fix_note.setText(reason and "Pen fix unavailable. " + reason)
        self.fix_note.setVisible(bool(reason))
        self.fix.setVisible(not reason)
        self.fix.setEnabled(not enabled or upgrade)
        self.fix.setText("  Update pen fix" if upgrade else "  Pen fix active" if enabled else "  Enable pen fix")

    def sync(self):
        data = self.pen.currentData()
        if data:
            self.screen.setCurrentIndex(max(0, self.screen.findData(data[2])))

    def refresh(self):
        self.refresh_fix()
        self.pen.clear()
        self.screen.clear()
        self.screen.addItem("Automatic", "")
        choices, warning = screen_choices(QGuiApplication.screens(), *kde_displays())
        self.warning.setText(warning)
        self.warning.setVisible(bool(warning))
        for title, name in choices:
            self.screen.addItem(title, name)
        try:
            for info in devices():
                self.pen.addItem(info[0], info)
        except (RuntimeError, OSError, sp.SubprocessError):
            pass
        self.apply.setEnabled(bool(self.pen.count()))
        if not self.pen.count():
            self.pen.addItem("No KDE pen detected")
        self.sync()

    def set_mapping(self):
        name, path, previous = self.pen.currentData()
        output = self.screen.currentData()
        if output != previous and self.window.confirm("Change pen mapping?",
                f"Map {name} to {output or 'Automatic'} in KDE? To undo, select {previous or 'Automatic'} again."):
            self.window.safe(lambda: map_screen(name, path, output))
            self.refresh()
