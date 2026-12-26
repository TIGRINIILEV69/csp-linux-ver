"""CSP Bridge desktop launcher."""
import shutil
from PyQt6.QtCore import Qt, QThread, QTimer, QUrl, pyqtSignal
from PyQt6.QtGui import QDesktopServices, QPalette, QColor
from PyQt6.QtWidgets import (QApplication, QFileDialog, QFrame, QInputDialog,
    QLabel, QMainWindow, QMessageBox, QProgressBar, QStackedWidget, QWidget)
from . import __version__, runtime as rt, desktop, diagnostics, library, store, wintab
from .design import STYLE, Banner, Combo, button, card, icon, label, layout, row
from .tablet import Tablet


class Job(QThread):
    progress = pyqtSignal(str)

    def __init__(self, work, parent):
        super().__init__(parent)
        self.work = work
        self.error = None

    def run(self):
        try:
            self.work(self.progress.emit)
        except Exception as exc:
            self.error = str(exc)


def confirm(parent, title, text):
    return QMessageBox.question(parent, title, text, QMessageBox.StandardButton.Yes |
            QMessageBox.StandardButton.No, QMessageBox.StandardButton.No) == QMessageBox.StandardButton.Yes


def send_asset(parent, profile, url):
    mid = rt.material_id(url)
    if not profile.ready:
        raise RuntimeError(f"Install Clip Studio {profile.release} on the Home tab first.")
    if confirm(parent, "Open Clip Studio Assets?",
               f"Send material #{mid} to Clip Studio {profile.release}?\n\n"
               "Clip Studio will check your account and handle the download. "
               "Sign in there if prompted."):
        profile.start("asset", url)
        return True
    return False


class Window(QMainWindow):
    sections = [("Home", "home"), ("Clip Studio Assets", "store"),
                ("Drawing tablet", "tablet"), ("Installation", "settings")]

    def __init__(self, profile):
        super().__init__()
        self.profile, self.job, self.store = profile, None, None
        self.setWindowTitle("CSP Bridge")
        self.setMinimumSize(930, 650)
        self.resize(1110, 735)
        main = QWidget()
        main.setObjectName("main")
        self.setCentralWidget(main)
        root = layout(main, True, gap=0)
        rail = QFrame()
        rail.setObjectName("rail")
        rail.setFixedWidth(220)
        root.addWidget(rail)
        nav = layout(rail, pad=15, gap=6)
        logo = QLabel()
        logo.setPixmap(icon("mark", size=37).pixmap(37, 37))
        nav.addSpacing(10)
        nav.addLayout(row(logo, label("CSP Bridge", "brand"), None))
        nav.addSpacing(34)
        self.buttons = []
        for i, (name, sym) in enumerate(self.sections):
            b = button(name, lambda i=i: self.show_tab(i), sym, "nav")
            b.setCheckable(True)
            self.buttons.append(b)
            nav.addWidget(b)
        nav.addStretch()
        nav.addWidget(button("Open Clip Studio", lambda: self.open_app("studio"), "external", "nav"))
        self.studio_button = nav.itemAt(nav.count() - 1).widget()
        nav.addSpacing(10)
        nav.addWidget(label(f"   CSP Bridge   /   {__version__}", "foot"))
        nav.addSpacing(4)

        self.body = layout(pad=28, gap=19)
        root.addLayout(self.body, 1)
        self.title = label("Home", "title")
        self.version = Combo()
        for v in sorted(rt.RELEASES):
            self.version.addItem("Ver. " + rt.RELEASES[v], v)
        self.version.setCurrentIndex(self.version.findData(profile.version))
        self.version.currentIndexChanged.connect(self.change_version)
        self.body.addLayout(row(self.title, None, label("Release", "sub"), self.version))
        self.stack = QStackedWidget()
        self.body.addWidget(self.stack, 1)
        self.stack.addWidget(self.home_page())
        self.stack.addWidget(QWidget())
        self.tablet = Tablet(self)
        self.stack.addWidget(self.tablet)
        self.stack.addWidget(self.settings_page())
        self.info = label("", "notice", True)
        self.info.hide()
        self.body.addWidget(self.info)
        self.busy = QProgressBar()
        self.busy.setRange(0, 0)
        self.busy.hide()
        self.body.addWidget(self.busy)
        self.update_status()
        self.show_tab(0)

    def home_page(self):
        page = QWidget()
        v = layout(page, gap=20)
        hero = Banner()
        v.addWidget(hero, 4)
        h = layout(hero, pad=28, gap=9)
        self.state = label("", "badge")
        h.addStretch()
        h.addLayout(row(self.state, None))
        h.addWidget(label("Clip Studio Paint", "big"))
        self.detail = label("", "intro")
        h.addWidget(self.detail)
        h.addSpacing(8)
        self.launch = button("Launch Paint", self.open_or_install, "pen", "primary")
        self.file = button("Open file", self.choose_drawing, "folder")
        h.addLayout(row(self.launch, self.file, None))
        h.addStretch()
        v.addLayout(row(label("Explore Assets", "h"), None, button("All materials", lambda: self.show_tab(1, "All materials"), "next")))
        cards = layout(horizontal=True, gap=14)
        v.addLayout(cards, 3)
        for title, symbol, hint, action in [
                ("Brushes", "brush", "Pens, textures and brush sets", "Browse brushes"),
                ("3D models", "cube", "Objects, heads and hands", "Browse 3D"),
                ("My downloads", "download", "Your Assets account history", "View downloads")]:
            item = card(cards, title, hint, symbol)
            item.addStretch()
            item.addWidget(button(action, lambda t=title: self.show_tab(1, t)))
            cards.setStretch(cards.count() - 1, 1)
        v.addWidget(label("In Paint, open Window → Material → Download. Drag brushes to Sub Tool and 3D models onto the canvas.", "sub", True))
        return page

    def settings_page(self):
        page = QWidget()
        v = layout(page, gap=14)
        setup = card(v, "Wine installation", "Each release keeps its own settings, materials and activation.", "layers")
        self.paths = label("", "sub", True)
        self.paths.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        setup.addWidget(self.paths)
        self.install_btn = button("Install", self.install, "download")
        self.local_btn = button("Choose installer", self.local)
        self.repair_btn = button("Repair", self.repair, "refresh")
        setup.addLayout(row(self.install_btn, self.local_btn, self.repair_btn,
                            button("Open folder", self.folder, "folder"), None))
        lib = card(v, "Library backups", "Copy Paint settings, brushes and materials from CELSYSUserData. Save your drawings separately. Close both apps first.", "folder")
        lib.addLayout(row(button("Back up now", lambda: self.work(lambda report: library.backup(self.profile, report))),
                          button("Restore backup", self.restore),
                          button("Show backups", self.show_backups), None))
        self.log_button = button("", self.toggle_diagnostics)
        v.addLayout(row(self.log_button, button("Open log", self.open_log, "folder"),
                        label("Record local pressure counts and Paint response times. No stroke coordinates or artwork.", "sub", True)))
        v.addLayout(row(button("Install desktop shortcuts", self.install_desktop, "external"),
                        label("Add CSP Bridge to the app menu and enable browser downloads.", "sub", True)))
        v.addWidget(label("Use a release covered by your license. Wine is unofficial. Switching the active device can deactivate another installation.", "sub", True))
        v.addStretch()
        return page

    def update_status(self):
        p = self.profile
        self.log_button.setText("Stop diagnostics" if diagnostics.enabled(p) else "Start diagnostics")
        ready = p.ready
        self.state.setText("Installed" if ready else "Setup needed")
        self.launch.setText("  Launch Paint" if ready else "  Install Paint")
        self.file.setVisible(ready)
        self.install_btn.setVisible(not ready)
        self.local_btn.setVisible(not ready)
        self.repair_btn.setVisible(ready)
        self.studio_button.setEnabled(ready)
        detail = "Experimental" if p.version != "2.0" else "Windows via Wine"
        if wintab.runner():
            detail += "   /   Pen fix active"
        self.detail.setText("Version " + p.release + "   /   " + detail)
        try:
            wine = rt.command(["wine", "--version"], timeout=8) if shutil.which("wine") else "Wine missing"
        except (RuntimeError, OSError):
            wine = "Wine unavailable"
        self.paths.setText(f"{wine}   ·   {self.state.text()}\n{p.prefix}")

    def toggle_diagnostics(self):
        on = not diagnostics.enabled(self.profile)
        self.safe(lambda: diagnostics.set_enabled(self.profile, on))
        self.update_status()
        if diagnostics.enabled(self.profile) == on:
            self.status("Diagnostics enabled for Paint. Restart Paint for driver counts." if on else
                        "Diagnostics stopped. Existing local logs are preserved.")

    def open_log(self):
        path = diagnostics.logfile(self.profile)
        if not path.is_file():
            self.status("Start diagnostics and open Paint to create a local log.")
        elif not QDesktopServices.openUrl(QUrl.fromLocalFile(str(path))):
            self.status(str(path))

    def change_version(self):
        self.profile = rt.Profile(self.version.currentData())
        self.info.hide()
        if self.profile.ready:
            self.safe(lambda: rt.select(self.profile.version))
        else:
            self.status("Install this release to use it for browser downloads and .clip files.")
        self.update_status()

    def show_tab(self, n, category=None):
        self.info.hide()
        if n == 1:
            if not self.store:
                self.store = store.Store(self)
                self.stack.removeWidget(self.stack.widget(1))
                self.stack.insertWidget(1, self.store)
            self.store.open(category)
        if n == 2:
            self.tablet.refresh()
        self.stack.setCurrentIndex(n)
        self.title.setText(self.sections[n][0])
        for i, b in enumerate(self.buttons):
            b.setChecked(i == n)

    def safe(self, fn):
        try:
            return fn()
        except Exception as exc:
            QMessageBox.warning(self, "CSP Bridge", str(exc))

    def confirm(self, title, msg):
        return confirm(self, title, msg)

    def status(self, text):
        self.info.setText(text)
        self.info.show()

    def open_app(self, app, path=None):
        if self.safe(lambda: self.profile.start(app, path)):
            self.status("Opening " + ("Paint…" if app == "paint" else "Clip Studio…"))
            QTimer.singleShot(4000, self.clear_launch)

    def clear_launch(self):
        if self.info.text().startswith("Opening ") and not self.job:
            self.info.hide()

    def open_or_install(self):
        if self.profile.ready:
            self.open_app("paint")
        else:
            self.install()

    def choose_drawing(self):
        path, _ = QFileDialog.getOpenFileName(self, "Open in Paint", str(rt.HOME),
            "Drawing files (*.clip *.lip *.psd *.psb *.jpg *.jpeg *.png *.tif *.tiff *.bmp);;All files (*)")
        if path:
            self.open_app("paint", path)

    def handoff(self, url):
        if self.safe(lambda: send_asset(self, self.profile, url)):
            self.store.notice("Request sent to Clip Studio. Check its transfer indicator, then Paint → Material → Download.")

    def link_browser(self):
        if self.confirm("Browser integration", "Open Clip Studio Assets download links with the active CSP Bridge installation? This replaces your default clipstudio:// handler."):
            result = self.safe(lambda: desktop.register(True))
            if result:
                self.status(result)

    def install_desktop(self):
        if self.confirm("Install CSP Bridge for this user?",
                "Install the launcher in your applications menu and connect the default Wine links for Assets and .clip files?"):
            result = self.safe(desktop.register)
            if result:
                self.status(result)

    def work(self, fn):
        if self.job:
            return
        self.job = Job(fn, self)
        self.job.progress.connect(self.status)
        self.job.finished.connect(self.done)
        self.centralWidget().setEnabled(False)
        self.busy.show()
        self.status("Preparing…")
        self.job.start()

    def done(self):
        self.centralWidget().setEnabled(True)
        self.busy.hide()
        if self.job.error:
            self.status(self.job.error)
        self.job.deleteLater()
        self.job = None
        self.update_status()
        if self.stack.currentWidget() == self.tablet:
            self.tablet.refresh_fix()

    def install(self, local=None):
        p = self.profile
        prompt = (f"Run {local}?" if local else "Download the Windows installer directly from CELSYS?")
        prompt += f"\n\nThis installs Clip Studio {p.release} and Wine Gecko in a separate Wine environment. Allow at least 4 GiB. You will handle sign-in and activation."
        if p.version != "2.0":
            prompt += "\n\nExperimental release. Complete the installer with the default folder."
        if self.confirm("Install Clip Studio", prompt):
            self.work(lambda report: p.setup(report, local=local))

    def local(self):
        path, _ = QFileDialog.getOpenFileName(self, "Select a trusted CELSYS installer", str(rt.HOME / "Downloads"), "Installer (CSP_*w_setup.exe)")
        if path:
            self.install(path)

    def repair(self):
        if self.confirm("Repair compatibility settings", "Re-register Wine HTML components and reset the Wine compatibility settings for these apps? Close Paint and Clip Studio first."):
            self.work(lambda report: self.profile.setup(report, repair=True))

    def restore(self):
        names = sorted((p.name for p in self.profile.backups.glob("*/") if (p / "CELSYS").is_dir()), reverse=True)
        if not names:
            self.status("No backups for this version yet.")
            return
        name, ok = QInputDialog.getItem(self, "Restore materials", "Local backup", names, 0, False)
        if ok and self.confirm("Replace your library?", "Your current settings and materials will be backed up before restoring this snapshot."):
            self.work(lambda report: library.restore(self.profile, name, report))

    def folder(self):
        if self.profile.prefix.exists():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(self.profile.prefix)))
        else:
            self.status("Install this release to create its folder.")

    def show_backups(self):
        if self.profile.backups.exists():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(self.profile.backups)))
        else:
            self.status("No backups for this version yet.")

    def closeEvent(self, e):
        if self.job:
            e.ignore()
            self.status("Wait for the current operation to finish before closing.")
        else:
            if self.store:
                self.store.shut_down()
            super().closeEvent(e)


def run(profile, action, arg):
    store.setup_scheme()
    app = QApplication(["csp-bridge"])
    app.setApplicationName("CSP Bridge")
    app.setDesktopFileName("csp-bridge")
    app.setWindowIcon(icon("mark", size=64))
    app.setStyle("Fusion")
    palette = app.palette()
    for role, color in [("Window", "#f7f7f5"), ("Base", "#ffffff"), ("Text", "#22232f"),
                        ("WindowText", "#22232f"), ("Button", "#fff"), ("ButtonText", "#22232f")]:
        palette.setColor(getattr(QPalette.ColorRole, role), QColor(color))
    app.setPalette(palette)
    app.setStyleSheet(STYLE)
    if action == "asset":
        try:
            send_asset(None, profile, arg)
            return 0
        except Exception as e:
            QMessageBox.warning(None, "Clip Studio Assets", str(e))
            return 1
    window = Window(profile)
    if action == "assets":
        window.show_tab(1)
    window.show()
    return app.exec()
