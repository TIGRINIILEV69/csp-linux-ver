from importlib.resources import files
from PyQt6.QtCore import Qt, QSize, QRectF
from PyQt6.QtGui import QColor, QIcon, QPainter, QPen, QPixmap
from PyQt6.QtSvg import QSvgRenderer
from PyQt6.QtWidgets import (QComboBox, QFrame, QHBoxLayout, QLabel, QPushButton, QVBoxLayout, QWidget)

PATHS = {
    "home": "M3 10L12 3 21 10V21H15V14H9V21H3Z",
    "store": "M3 10L5 4H19L21 10Q18 15 15 10Q12 15 9 10Q6 15 3 10M5 13V21H19V13M10 20V16H14V20",
    "tablet": "M19 11V19H3V5H14M8 15L10 11 19 2 22 5 13 14Z",
    "settings": "M4 6H7M11 6H20M4 12H14M18 12H20M4 18H9M13 18H20M11 6a2 2 0 1 1-4 0a2 2 0 1 1 4 0M18 12a2 2 0 1 1-4 0a2 2 0 1 1 4 0M13 18a2 2 0 1 1-4 0a2 2 0 1 1 4 0",
    "brush": "M10 13L18 3Q22 1 21 5L13 16M11 13Q7 11 5 17Q5 19 2 20Q12 23 13 16Z",
    "cube": "M12 2L21 7V17L12 22 3 17V7ZM3 7L12 12 21 7M12 12V22M8 5L16 10",
    "download": "M12 3V16M7 11L12 16 17 11M4 16V21H20V16",
    "external": "M13 4H20V11M20 4L10 14M10 5H4V20H19V14",
    "refresh": "M4 10A8 8 0 1 1 5 17M4 4V10H10",
    "next": "M5 12H19M13 6L19 12 13 18",
    "back": "M19 12H5M11 6L5 12 11 18",
    "folder": "M3 5H9L11 7H21V20H3ZM3 10H21",
    "layers": "M2 7L12 2 22 7 12 12ZM2 12L12 17 22 12M2 17L12 22 22 17",
    "check": "M4 12L10 18 20 6",
    "close": "M6 6L18 18M6 18L18 6",
    "pen": "M3 21L6 10 14 6 18 10 14 18ZM3 21L10 14M10 14A2 2 0 1 1 13 11A2 2 0 1 1 10 14M15 3L21 9",
}
STYLE = """
QWidget {font-family:"Noto Sans","DejaVu Sans",sans-serif;font-size:14px;color:#262734;}
QMainWindow, #main {background:#f7f7f5;}
#rail {background:#20222c;}
#brand {color:white;font-size:19px;font-weight:700;}
#foot {color:#b4b6c1;font-size:12px;}
#label {font-size:12px;font-weight:600;color:#737582;}
#title {font-size:26px;font-weight:700;letter-spacing:-.7px;}
#big {font-size:32px;font-weight:700;letter-spacing:-1px;}
#sub {font-size:13px;color:#676975;}
#intro {font-size:14px;color:#504e56;}
#h {font-size:16px;font-weight:650;}
#card {background:white;border:1px solid #e3e3e5;border-radius:15px;}
#badge {background:#e2f2e9;color:#21624a;border-radius:11px;padding:4px 11px;font-size:12px;font-weight:600;}
#notice {background:#fdebdc;padding:9px;color:#74381b;border-radius:9px;}
#link {color:#414cab;font-weight:600;}
QPushButton, QComboBox {background:white;border:1px solid #dedfe4;border-radius:9px;color:#30313c;padding:9px 14px;font-weight:600;font-size:13px;}
QPushButton:hover, QComboBox:hover {background:#f0f0f5;border-color:#c3c4cf;}
QPushButton:pressed {background:#dedfe7;}
QPushButton#primary {background:#242531;color:#fff;border:1px solid #242531;padding:11px 18px;font-size:14px;}
QPushButton#primary:hover {background:#404357;}
QPushButton#nav {background:transparent;color:#c5c6cf;text-align:left;border:none;padding:13px 15px;font-size:14px;}
QPushButton#nav:hover {background:#30323e;}
QPushButton#nav:checked {background:#3a3b48;color:white;}
QPushButton#icon {padding:8px;}
QPushButton:disabled, QPushButton#primary:disabled {background:#ebebef;color:#888995;border-color:#e4e5e9;}
QComboBox {padding-right:26px;min-width:92px;}
QComboBox::drop-down {width:23px;border:none;}
QComboBox QAbstractItemView {background:white;selection-background-color:#eeeef6;selection-color:#222231;}
QProgressBar {background:#e6e5ec;border:none;border-radius:3px;max-height:6px;}
QProgressBar::chunk {background:#f36d45;border-radius:3px;}
QToolTip {color:white;background:#292b34;padding:5px;border:none;}
"""

class Combo(QComboBox):
    def paintEvent(self, event):
        super().paintEvent(event)
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(QPen(QColor("#58596d"), 1.7))
        x, y = self.width() - 16, self.height() // 2
        p.drawLine(x - 4, y - 2, x, y + 2)
        p.drawLine(x, y + 2, x + 4, y - 2)
        p.end()


def svg(name):
    return files("bridge").joinpath(name + ".svg").read_bytes()


def icon(name, color="#3e4051", size=22):
    data = svg("mark") if name == "mark" else (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
        f'<path d="{PATHS[name]}" stroke="{color}" fill="none" stroke-width="1.8" '
        f'stroke-linejoin="round" stroke-linecap="round"/></svg>').encode()
    px = QPixmap(size * 2, size * 2)
    px.fill(Qt.GlobalColor.transparent)
    p = QPainter(px)
    QSvgRenderer(data).render(p)
    p.end()
    px.setDevicePixelRatio(2)
    return QIcon(px)


def label(text, style="sub", wrap=False):
    w = QLabel(text)
    w.setTextFormat(Qt.TextFormat.PlainText)
    w.setObjectName(style)
    w.setWordWrap(wrap)
    return w


def button(text, fn, sym=None, style="", tip=""):
    w = QPushButton(text)
    w.setObjectName(style)
    if style == "icon":
        w.setFixedWidth(40)
    w.setCursor(Qt.CursorShape.PointingHandCursor)
    if sym:
        w.setIcon(icon(sym, "#fff" if style == "primary" else "#c6c7d2" if style == "nav" else "#454657"))
        w.setIconSize(QSize(19, 19))
        if text:
            w.setText("  " + text)
    if tip:
        w.setToolTip(tip)
        w.setAccessibleName(tip)
    w.clicked.connect(lambda: fn())
    return w


def layout(parent=None, horizontal=False, pad=0, gap=12):
    l = (QHBoxLayout if horizontal else QVBoxLayout)(parent)
    l.setContentsMargins(pad, pad, pad, pad)
    l.setSpacing(gap)
    return l


def row(*items, gap=10):
    l = layout(horizontal=True, gap=gap)
    for w in items:
        if w is None:
            l.addStretch()
        elif isinstance(w, QWidget):
            l.addWidget(w)
        else:
            l.addLayout(w)
    return l


def card(parent, title, caption, symbol):
    c = QFrame()
    c.setObjectName("card")
    parent.addWidget(c)
    v = layout(c, pad=20, gap=10)
    image = QLabel()
    image.setPixmap(icon(symbol, "#b94c32", 25).pixmap(25, 25))
    v.addLayout(row(image, label(title, "h"), None))
    v.addWidget(label(caption, "sub", True))
    return v


class Banner(QWidget):
    def __init__(self):
        super().__init__()
        self.art = QSvgRenderer(svg("landscape"))
        self.art.setAspectRatioMode(Qt.AspectRatioMode.IgnoreAspectRatio)
        self.setMinimumHeight(232)
        self.setMaximumHeight(300)

    def paintEvent(self, e):
        from PyQt6.QtGui import QPainterPath
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        path = QPainterPath()
        path.addRoundedRect(QRectF(self.rect()), 17, 17)
        p.setClipPath(path)
        self.art.render(p, QRectF(self.rect()))
        p.end()
