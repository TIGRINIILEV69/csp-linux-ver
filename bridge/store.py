"""Embedded official store. CELSYS handles catalog access, sign-in and installation."""
from PyQt6 import sip
from PyQt6.QtCore import QTimer, QUrl
from PyQt6.QtGui import QDesktopServices
from PyQt6.QtWidgets import QProgressBar, QWidget

from .design import Combo, button, label, layout, row
from .runtime import ASSETS, material_id

try:
    from PyQt6.QtWebEngineCore import (QWebEnginePage, QWebEngineProfile,
                                       QWebEngineSettings, QWebEngineUrlScheme,
                                       QWebEngineUrlSchemeHandler)
    from PyQt6.QtWebEngineWidgets import QWebEngineView
    WEB = True
except ImportError:
    WEB = False

CATEGORIES = {
    "All materials": "", "Brushes": "search?type=brush&order=dl",
    "3D models": "search?type=other_3dmodel%2C3dhead%2C3dhand&order=dl",
    "Poses": "search?type=pose&order=dl", "My downloads": "download-list",
}


def trusted(url):
    host = url.host().lower()
    return (url.scheme() == "https" and not url.userInfo() and url.port(443) == 443
            and (host == "clip-studio.com" or host.endswith(".clip-studio.com")
                 or host in ("www.clipstudio.net", "www.celsys.com")))


def setup_scheme():
    if WEB:
        scheme = QWebEngineUrlScheme(b"clipstudio")
        scheme.setSyntax(QWebEngineUrlScheme.Syntax.Host)
        QWebEngineUrlScheme.registerScheme(scheme)


if WEB:
    class MaterialScheme(QWebEngineUrlSchemeHandler):
        # Chromium won't route the scheme to acceptNavigationRequest unless
        # this profile has a handler. Only top-level navigations may dispatch.
        def requestStarted(self, job):
            job.fail(job.Error.RequestAborted)

    class StorePage(QWebEnginePage):
        def __init__(self, profile, parent, on_link, on_error):
            super().__init__(profile, parent)
            self.scheme = MaterialScheme(profile)
            profile.installUrlSchemeHandler(b"clipstudio", self.scheme)
            self.on_link, self.on_error = on_link, on_error
            self.newWindowRequested.connect(self.popup)
            self.settings().setAttribute(QWebEngineSettings.WebAttribute.LocalContentCanAccessFileUrls, False)
            self.settings().setUnknownUrlSchemePolicy(QWebEngineSettings.UnknownUrlSchemePolicy.DisallowUnknownUrlSchemes)

        def javaScriptConsoleMessage(self, *args):
            pass  # Store error messages can include transient sign-in URLs.

        def popup(self, request):
            url = request.requestedUrl()
            if trusted(url):
                self.setUrl(url)
            elif url.scheme() == "clipstudio":
                self.handoff(url)
            elif request.isUserInitiated() and url.scheme() == "https":
                QDesktopServices.openUrl(url)

        def handoff(self, url):
            if self.url().host() != "assets.clip-studio.com" or not trusted(self.url()):
                self.on_error("Open the material on Clip Studio Assets first.")
                return
            raw = bytes(url.toEncoded()).decode("ascii")
            try:
                material_id(raw)
            except ValueError as e:
                self.on_error(str(e))
                return
            QTimer.singleShot(0, lambda: self.on_link(raw))

        def acceptNavigationRequest(self, url, kind, main):
            if url.scheme() == "clipstudio":
                if main:
                    self.handoff(url)
                return False
            if not main:
                return url.scheme() in ("https", "about", "data", "blob")
            if trusted(url) or url.toString() == "about:blank":
                return True
            if url.scheme() == "https" and kind == self.NavigationType.NavigationTypeLinkClicked:
                QDesktopServices.openUrl(url)
            else:
                self.on_error("This sign-in page needs an external browser. Use Open in browser.")
            return False


class Store(QWidget):
    def __init__(self, window):
        super().__init__()
        self.window = window
        self.view = None
        self.last = ASSETS
        v = layout(self, gap=10)
        self.category = Combo()
        self.category.addItems(CATEGORIES)
        self.category.activated.connect(lambda: self.open(self.category.currentText()))
        self.options = button("Browser link", window.link_browser, "settings",
                              tip="Set CSP Bridge as the handler for Clip Studio material downloads")
        self.notes = label("Sign in to Assets and Clip Studio with the same account. Find materials in Paint → Material → Download.", "sub", True)
        if WEB:
            self.view = QWebEngineView()
            # An off-the-record profile leaves no persistent account cookies on disk.
            self.profile = QWebEngineProfile(self)
            self.page = StorePage(self.profile, self.view, window.handoff, self.notice)
            self.view.setPage(self.page)
            self.view.setZoomFactor(0.9)
            self.view.urlChanged.connect(self.remember)
            self.progress = QProgressBar()
            self.progress.setTextVisible(False)
            self.progress.hide()
            self.view.loadStarted.connect(self.progress.show)
            self.view.loadProgress.connect(self.progress.setValue)
            self.view.loadFinished.connect(self.progress.hide)
            self.page.loadingChanged.connect(self.loading_changed)
            self.profile.downloadRequested.connect(self.unsupported_file)
            v.addLayout(row(button("", self.view.back, "back", "icon", "Back"),
                            button("", self.view.forward, "next", "icon", "Forward"),
                            button("", self.view.reload, "refresh", "icon", "Reload"),
                            self.category, None, self.options,
                            button("Open in browser", self.external, "external"), gap=6))
            v.addWidget(self.notes)
            v.addWidget(self.progress)
            v.addWidget(self.view, 1)
        else:
            v.addWidget(label("Qt WebEngine is unavailable. Use the store in your default browser.", "h", True))
            v.addWidget(self.notes)
            v.addLayout(row(self.category, self.options, button("Open in browser", self.external, "external"), None))
            v.addStretch()

    def shut_down(self):
        """Qt needs the page to go before its profile. Its own order is the reverse."""
        if self.view:
            self.view.setPage(None)
            sip.delete(self.page)
            self.view = None

    def unsupported_file(self, request):
        request.cancel()
        self.notice("For standalone files use Open in browser. Clip Studio downloads open in the companion app.")

    def notice(self, text):
        self.notes.setText(text)

    def remember(self, url):
        if trusted(url) and url.host() == "assets.clip-studio.com" and url.path().split("/")[-1] in (
                "", "search", "detail", "download-list", "ranking"):
            self.last = url.toString()

    def external(self):
        QDesktopServices.openUrl(QUrl(self.last))

    def open(self, category):
        if category or not getattr(self, "started", False):
            self.started = True
            category = category or "All materials"
            self.category.setCurrentText(category)
            self.last = ASSETS + CATEGORIES[category]
            if self.view:
                self.view.load(QUrl(self.last))

    def loading_changed(self, info):
        if info.status() == info.LoadStatus.LoadFailedStatus and info.url().scheme() == "https":
            self.notice("Could not load Assets. Check the connection or use Open in browser.")
        elif info.status() == info.LoadStatus.LoadSucceededStatus:
            self.notice("Sign in to Assets and Clip Studio with the same account. Find materials in Paint → Material → Download.")
