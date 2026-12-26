"""Run headless by default. Set BRIDGE_WEB_TEST=1 under X11 for live catalog checks."""
import os
import unittest
from unittest.mock import Mock, patch

if os.environ.get("BRIDGE_WEB_TEST") != "1":
    os.environ["QT_QPA_PLATFORM"] = "offscreen"

from PyQt6 import sip
from PyQt6.QtCore import QEvent, QEventLoop, QPointF, QRect, QTimer, Qt, QUrl, qInstallMessageHandler
from PyQt6.QtTest import QTest
from PyQt6.QtWidgets import QApplication, QLabel
from bridge import store, tablet, ui

SAMPLE = "clipstudio://assets.clip-studio.com/materialdownload/0,0000000000-0000-0000-0000-0000000000?test=1"


def setUpModule():
    global app
    store.setup_scheme()
    app = QApplication(["csp-bridge-test"])


class Interface(unittest.TestCase):
    def test_requires_confirmation(self):
        profile = Mock(ready=True, release="2.0.6")
        with patch.object(ui, "confirm", return_value=False) as confirm:
            self.assertFalse(ui.send_asset(None, profile, SAMPLE))
            profile.start.assert_not_called()
            confirm.return_value = True
            self.assertTrue(ui.send_asset(None, profile, SAMPLE))
            profile.start.assert_called_once_with("asset", SAMPLE)
            self.assertNotIn("?test=", confirm.call_args.args[-1])

    def test_trusted_origins(self):
        self.assertTrue(store.trusted(QUrl("https://assets.clip-studio.com/en-us/")))
        for value in ("https://clip-studio.com.example/", "http://assets.clip-studio.com/",
                      "https://assets.clip-studio.com:8443", "https://bad@clip-studio.com", "file:///tmp/x"):
            self.assertFalse(store.trusted(QUrl(value)))

    def test_pad(self):
        label = QLabel()
        pad = tablet.Pad(label)
        QTest.mouseClick(pad, Qt.MouseButton.LeftButton)
        self.assertIn("Mouse input", label.text())
        event = Mock()
        event.type.return_value = QEvent.Type.TabletMove
        for position, pressure in [(12, 0.1), (18, 0.9)]:
            event.position.return_value = QPointF(position, 20)
            event.pressure.return_value = pressure
            pad.tabletEvent(event)
        event.type.return_value = QEvent.Type.TabletRelease
        pad.tabletEvent(event)
        self.assertIn("10% – 90%", label.text())
        self.assertIsNone(pad.last)
        ink = pad.ink.toImage()
        self.assertGreater(ink.pixelColor(15, 20).alpha(), 0)
        self.assertEqual(ink.pixelColor(60, 60).alpha(), 0)
        pad.resize(pad.width() + 50, pad.height() + 50)
        pad.draw(QPointF(90, 90), QPointF(99, 90), 0.5)
        self.assertGreater(pad.ink.toImage().pixelColor(15, 20).alpha(), 0, "Resizing keeps the strokes")
        pad.grab()
        pad.reset()
        self.assertIsNone(pad.ink)

    def test_detect_kde_pen(self):
        with patch.dict(os.environ, WAYLAND_DISPLAY="wayland-test"), \
                patch.object(tablet.shutil, "which", return_value="gdbus"), \
                patch.object(tablet, "command", side_effect=["node event3 { }; node event5 { };",
                    "tabletTool = false;", "name = 'Kamvas Pen'; tabletTool = true; outputName = 'HDMI-A-1';"]):
            self.assertEqual(tablet.devices(), [("Kamvas Pen", "/org/kde/KWin/InputDevice/event5", "HDMI-A-1")])

    def test_pen_name_with_an_apostrophe(self):
        text = """readonly s name = "Mia's Pen"; readonly s sysName = 'event5'; readwrite s outputName = '';"""
        self.assertEqual(tablet.text_property("name", text), "Mia's Pen")
        self.assertEqual(tablet.text_property("outputName", text), "")
        self.assertIsNone(tablet.text_property("missing", text))

    def test_reason_for_a_missing_pen_fix(self):
        window = Mock()
        with patch.object(tablet.wintab, "runner", return_value=None), \
                patch.object(tablet.wintab, "destination", return_value=None), \
                patch.object(tablet.wintab, "unavailable", return_value="It is for Wine 11.23.") as reason:
            page = tablet.Tablet(window)
            page.refresh_fix()
            self.assertTrue(page.fix.isHidden())
            self.assertFalse(page.fix_note.isHidden())
            self.assertIn("11.23", page.fix_note.text())
            reason.return_value = ""
            page.refresh_fix()
            self.assertFalse(page.fix.isHidden())
            self.assertTrue(page.fix_note.isHidden())

    @unittest.skipUnless(store.WEB, "Requires WebEngine")
    def test_browser_shutdown_order(self):
        messages = []
        previous = qInstallMessageHandler(lambda kind, context, text: messages.append(text))
        try:
            page = store.Store(Mock())
            page.shut_down()
            page.shut_down()
            sip.delete(page)
            app.processEvents()
        finally:
            qInstallMessageHandler(previous)
        self.assertEqual([m for m in messages if "profile" in m], [])

    def test_fractional_scale_and_mirror(self):
        screen, pen = Mock(), Mock()
        screen.name.return_value = "HDMI-A-1"
        screen.model.return_value = "Monitor"
        pen.name.return_value = "DP-2"
        pen.model.return_value = "GS1562"
        screen.geometry.return_value = QRect(0, 0, 1920, 1080)
        pen.geometry.return_value = QRect(0, 0, 1422, 800)
        pen.devicePixelRatio.return_value = 2
        scales = {"HDMI-A-1": 1, "DP-2": 1.35}
        choices, warning = tablet.screen_choices([screen, pen], scales, {})
        self.assertIn("135%", choices[1][0])
        self.assertIn("GS1562", choices[1][0])
        self.assertIn("overlap", warning)
        pen.geometry.return_value = QRect(1920, 0, 1422, 800)
        self.assertEqual(tablet.screen_choices([screen, pen], scales, {})[1], "")
        _, message = tablet.screen_choices([screen], scales, {"DP-2": "HDMI-A-1"})
        self.assertIn("Choose HDMI-A-1", message)

@unittest.skipUnless(os.environ.get("BRIDGE_WEB_TEST") == "1" and store.WEB, "Requires WebEngine and BRIDGE_WEB_TEST=1")
class Browser(unittest.TestCase):
    def test_live_handoff(self):
        # Use the same navigation as the Assets page, intercepting it before
        # any app is launched. Never sign in or request an actual material.
        view = store.QWebEngineView()
        profile = store.QWebEngineProfile(app)
        received = []
        loop = QEventLoop()
        timer = QTimer()
        timer.setSingleShot(True)
        timer.timeout.connect(loop.quit)

        def handoff(url):
            received.append(url)
            loop.quit()

        page = store.StorePage(profile, view, handoff, lambda error: loop.quit())
        view.setPage(page)

        def loaded(ok):
            if ok:
                page.loadFinished.disconnect(loaded)
                QTimer.singleShot(100, lambda: page.runJavaScript("location.href='" + SAMPLE + "'"))

        page.loadFinished.connect(loaded)
        view.resize(815, 595)
        view.show()
        view.load(QUrl("https://assets.clip-studio.com/en-us/detail?id=1702962"))
        timer.start(30000)
        try:
            loop.exec()
            self.assertEqual(received, [SAMPLE])
        finally:
            timer.stop()
            sip.delete(view)
            sip.delete(profile)
