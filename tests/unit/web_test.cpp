// The real browser module with a pretended Assets site on this computer, or the real site with BRIDGE_WEB_TEST=1.
#include "links.h"
#include "webview.h"
#include "widgets.h"
#include "window.h"

#include <QDesktopServices>
#include <QFontDatabase>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QTcpSocket>
#include <QWebEngineCertificateError>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineView>

using namespace bridge;
using namespace test;

namespace {

constexpr char Sample[] = "clipstudio://assets.clip-studio.com/materialdownload/0,0000000000-0000-0000-0000-0000000000?test=1";
constexpr char Detail[] = "https://assets.clip-studio.com/en-us/detail?id=1702962";
constexpr char OtherBrowser[] = "This sign-in page needs an external browser. Use Open in browser.";

// Made for this test only. Nothing trusts it.
constexpr char Key[] = R"(-----BEGIN PRIVATE KEY-----
MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQg44LJZrJi5NbzhLuh
hzD/ns1pqjBBWEacG+HJkspUYLihRANCAARmYAURuiNCm+T8sx2XLmaIvgaTfd6w
oxl3c7HsNsPpmKpk0N+7Xvtlv34saH7mXLPw3KysNNOt7pwFFnIUXPqq
-----END PRIVATE KEY-----
)";
constexpr char Certificate[] = R"(-----BEGIN CERTIFICATE-----
MIIBaTCCARCgAwIBAgIUCUaOSXfO875tBIaa9cov6VwWFjAwCgYIKoZIzj0EAwIw
GjEYMBYGA1UEAwwPQ1NQIEJyaWRnZSB0ZXN0MCAXDTI2MTIyNzAwMjgwM1oYDzIx
MjYxMjAzMDAyODAzWjAaMRgwFgYDVQQDDA9DU1AgQnJpZGdlIHRlc3QwWTATBgcq
hkjOPQIBBggqhkjOPQMBBwNCAARmYAURuiNCm+T8sx2XLmaIvgaTfd6woxl3c7Hs
NsPpmKpk0N+7Xvtlv34saH7mXLPw3KysNNOt7pwFFnIUXPqqozIwMDAdBgNVHQ4E
FgQUuUoDmOVDGpO1CUHIRHSbpy6CYiMwDwYDVR0TAQH/BAUwAwEB/zAKBggqhkjO
PQQDAgNHADBEAiANttlFv1OuG/3wLnYO2ajVVPHAm1D0QUrG0K1N1ZELFQIgHQKB
TQSFwkXG3gGkcFjbRgHXKczxC6q2q0n+6MqCqYQ=
-----END CERTIFICATE-----
)";

/// Answers for every host. Chromium is told to find all of them here.
class Site : public QSslServer {
public:
    Site()
    {
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setPrivateKey(QSslKey(Key, QSsl::Ec));
        configuration.setLocalCertificate(QSslCertificate(Certificate));
        setSslConfiguration(configuration);
        setProxy(QNetworkProxy::NoProxy);
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (QTcpSocket *socket = nextPendingConnection()) {
                connect(socket, &QIODevice::readyRead, this, [this, socket] { answer(socket); });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                answer(socket);
            }
        });
        listen(QHostAddress::LocalHost);
    }
    /// Such as "assets.clip-studio.com/en-us/".
    QStringList requests;

private:
    void answer(QTcpSocket *socket)
    {
        const QStringList lines = QString::fromLatin1(socket->readAll()).split("\r\n");
        const QString path = lines[0].section(' ', 1, 1), host = lines.filter("Host: ", Qt::CaseInsensitive).value(0).mid(6);
        if (path.isEmpty())
            return;
        requests += host + path;
        QByteArray header = "Content-Type: text/html", body = "<title>" + (host + path).toLatin1() + "</title><p>page";
        if (path == "/broken")
            return socket->abort();
        if (path == "/redirect") {
            socket->write("HTTP/1.1 302 Found\r\nLocation: https://example.com/x\r\nContent-Length: 0\r\n\r\n");
            return;
        }
        if (path == "/file.zip")
            header = "Content-Type: application/zip\r\nContent-Disposition: attachment; filename=brush.zip";
        if (path == "/frame")
            body += QByteArray("<script>onmessage = event => document.title = event.data</script><iframe src=/inner></iframe>");
        if (path == "/inner")
            body += QByteArray("<script>location.href = '") + Sample + "'; parent.postMessage('done', '*');</script>";
        socket->write("HTTP/1.1 200 OK\r\n" + header + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    }
};

QtMessageHandler previousHandler = nullptr;
QStringList messages;

void remember(QtMsgType type, const QMessageLogContext &context, const QString &text)
{
    messages += text;
    previousHandler(type, context, text);
}

} // namespace

class WebTest : public QObject {
    Q_OBJECT

    const bool live = qgetenv("BRIDGE_WEB_TEST") == "1";
    std::unique_ptr<Site> site;
    std::unique_ptr<WebView> web;
    QStringList links, problems, opened;
    QList<QUrl> addresses;
    QList<int> progress;
    QList<bool> loaded;

    QWebEngineView *view() { return qobject_cast<QWebEngineView *>(web->widget()); }

    static void trustTheSite(QWebEnginePage *page)
    {
        connect(page, &QWebEnginePage::certificateError, page, [](QWebEngineCertificateError error) { error.acceptCertificate(); });
    }

    bool load(const QString &address)
    {
        loaded.clear();
        web->load(QUrl(address));
        return QTest::qWaitFor([&] { return !loaded.isEmpty(); }, 30000) && loaded.last();
    }

    /// Runs a script like a click on the page would and returns when Chromium has done it.
    void run(const QString &script)
    {
        bool done = false;
        view()->page()->runJavaScript(script + "; 1", [&](const QVariant &) { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
    }

private slots:
    void openUrl(const QUrl &url) { opened += url.toString(); } // for QDesktopServices

    void initTestCase()
    {
        QDesktopServices::setUrlHandler("https", this, "openUrl");
        if (live)
            return;
        if (!QSslSocket::supportsSsl())
            QSKIP("Qt has no TLS backend.");
        site = std::make_unique<Site>();
        QVERIFY(site->isListening());
        // Chromium reads this when the first page appears. No name is looked up and nothing leaves this computer.
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
                "--disable-gpu --log-level=3 --host-resolver-rules=\"MAP * 127.0.0.1:" + QByteArray::number(site->serverPort()) + '"');
        qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1"); // It needs rights that containers do not have.
    }

    void init()
    {
        const bool isLiveTest = !qstrcmp(QTest::currentTestFunction(), "liveHandoff");
        if (live && !isLiveTest)
            QSKIP("For the pretended site.");
        if (!live && isLiveTest)
            QSKIP("Set BRIDGE_WEB_TEST=1 to load a public catalogue page.");
        links.clear();
        problems.clear();
        opened.clear();
        addresses.clear();
        progress.clear();
        web = createWebView({.link = [this](const QString &link) { links += link; },
                             .problem = [this](const QString &text) { problems += text; },
                             .address = [this](const QUrl &url) { addresses += url; },
                             .progress = [this](int percent) { progress += percent; },
                             .loaded = [this](bool ok) { loaded += ok; }});
        QVERIFY2(web && view(), "csp-bridge-web.so is missing next to this test.");
        view()->resize(815, 595);
        view()->show();
        if (!live)
            trustTheSite(view()->page());
    }

    void cleanup() { web.reset(); }

    void settings()
    {
        auto *profile = view()->page()->profile();
        QVERIFY(!profile->isOffTheRecord());
        QCOMPARE(profile->persistentCookiesPolicy(), QWebEngineProfile::ForcePersistentCookies);
        QCOMPARE(profile->httpCacheType(), QWebEngineProfile::DiskHttpCache);
        QCOMPARE(profile->httpCacheMaximumSize(), 128 * 1024 * 1024);
        QVERIFY(!view()->page()->settings()->testAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls));
        QCOMPARE(view()->zoomFactor(), 0.9);
        QVERIFY(view()->page()->profile()->urlSchemeHandler("clipstudio"));
    }

    void remembersSession()
    {
        QVERIFY(load(assetsPage()));
        run("document.cookie = 'login=test; SameSite=Lax; Secure'");
        // Chromium saves cookies in the background after the view is gone, which takes a moment on a slow disk.
        const auto remembered = [this] {
            web.reset();
            web = createWebView({.link = [](const QString &) {}, .problem = [](const QString &) {},
                                 .address = [](const QUrl &) {}, .progress = [](int) {},
                                 .loaded = [this](bool ok) { loaded += ok; }});
            trustTheSite(view()->page());
            QVariant cookies;
            if (load(assetsPage()))
                view()->page()->runJavaScript("document.cookie", [&](const QVariant &result) { cookies = result; });
            return QTest::qWaitFor([&] { return cookies.isValid(); }, 20000) && cookies.toString().contains("login=test");
        };
        QVERIFY(QTest::qWaitFor(remembered, 20000));
    }

    void providerSignIn()
    {
        QVERIFY(load("https://accounts.clip-studio.com/login"));
        for (const QString provider : {"accounts.google.com", "appleid.apple.com"}) {
            opened.clear();
            run("location.href = 'https://" + provider + "/authorize?state=private'");
            QTRY_COMPARE(opened, QStringList({"https://assets.clip-studio.com/en-us/download-list"}));
            QVERIFY(site->requests.filter(provider).isEmpty());
        }
    }

    void shutdownOrder()
    {
        // Qt warns if a page outlives its profile.
        messages.clear();
        previousHandler = qInstallMessageHandler(remember);
        const auto restore = qScopeGuard([] { qInstallMessageHandler(previousHandler); });
        web.reset();
        {
            Window window(Profile("2.0"));
            window.show();
            window.showTab(Window::Assets);
            findButton(window, "Browse inside Bridge")->click();
            QTest::qWait(50);
            QVERIFY(window.close());
        }
        delete new Store;
        QCoreApplication::processEvents();
        QCOMPARE(messages.filter("profile", Qt::CaseInsensitive), QStringList());
    }

    void page()
    {
        QVERIFY(load(Detail));
        QVERIFY(site->requests.contains("assets.clip-studio.com/en-us/detail?id=1702962"));
        QCOMPARE(addresses, QList<QUrl>{QUrl(Detail)});
        QCOMPARE(progress.first(), 0);
        QVERIFY(progress.contains(100));
        QCOMPARE(progress.last(), -1);
        QVERIFY(load(assetsPage()));
        loaded.clear();
        web->back();
        QTRY_COMPARE(view()->url(), QUrl(Detail));
        QTRY_COMPARE(loaded.size(), 1);
        web->forward();
        QTRY_COMPARE(view()->url(), QUrl(assetsPage()));
        QTRY_COMPARE(loaded.size(), 2);
        const auto count = [&] { return site->requests.count("assets.clip-studio.com/en-us/"); };
        const qsizetype before = count();
        web->reload();
        QTRY_VERIFY(count() > before);
        QTRY_COMPARE(loaded.size(), 3);
        QVERIFY(!load("https://assets.clip-studio.com/broken"));
        QCOMPARE(problems, QStringList());
    }

    void navigation_data()
    {
        QTest::addColumn<QString>("page");
        QTest::addColumn<QString>("target");
        QTest::addColumn<QString>("link");
        QTest::addColumn<QString>("problem");
        QTest::addColumn<QString>("external"); // in the default browser
        QTest::addColumn<QString>("shown"); // The page afterwards, if it changes.
        const QString start = assetsPage(), account = "https://accounts.clip-studio.com/login", outside = "https://example.com/x";
        QTest::newRow("material") << start << QString(Sample) << QString(Sample) << "" << "" << "";
        const QString signedIn = QString(Link) + LoginSharing;
        QTest::newRow("signed-in material") << start << signedIn << signedIn << "" << "" << "";
        QTest::newRow("material on another page")
            << account << QString(Sample) << "" << "Open the material on Clip Studio Assets first." << "" << "";
        QTest::newRow("other link of the scheme") << start << "clipstudio://assets.clip-studio.com/delete/1" << ""
                                                  << "Only official Clip Studio Assets material download links are supported." << "" << "";
        QTest::newRow("sign-in") << start << account << "" << "" << "" << account;
        QTest::newRow("another site") << start << outside << "" << "" << outside << "";
        QTest::newRow("redirect to another site") << start << "https://assets.clip-studio.com/redirect" << "" << OtherBrowser << "" << "";
        QTest::newRow("no encryption") << start << "http://assets.clip-studio.com/en-us/" << "" << OtherBrowser << "" << "";
        QTest::newRow("download") << start << "https://assets.clip-studio.com/file.zip" << ""
                                  << "For standalone files use Open in browser. Clip Studio downloads open in the companion app." << ""
                                  << "";
    }
    void navigation()
    {
        QFETCH(QString, page);
        QFETCH(QString, target);
        QFETCH(QString, link);
        QFETCH(QString, problem);
        QFETCH(QString, external);
        QFETCH(QString, shown);
        QVERIFY(load(page));
        run("location.href = '" + target + "'");
        QTRY_VERIFY(!links.isEmpty() || !problems.isEmpty() || !opened.isEmpty() || view()->url() != QUrl(page));
        QTest::qWait(50);
        QCOMPARE(links, link.isEmpty() ? QStringList() : QStringList(link));
        QCOMPARE(problems, problem.isEmpty() ? QStringList() : QStringList(problem));
        QCOMPARE(opened, external.isEmpty() ? QStringList() : QStringList(external));
        QCOMPARE(view()->url(), QUrl(shown.isEmpty() ? page : shown));
        QVERIFY(site->requests.filter("example.com").isEmpty());
    }

    void newWindows_data()
    {
        QTest::addColumn<QString>("target");
        QTest::addColumn<QString>("link");
        QTest::addColumn<QString>("external");
        QTest::addColumn<QString>("shown");
        QTest::newRow("material") << QString(Sample) << QString(Sample) << "" << assetsPage();
        QTest::newRow("trusted page") << Detail << "" << "" << Detail;
        QTest::newRow("another site") << "https://example.com/x" << "" << "https://example.com/x" << assetsPage();
    }
    void newWindows()
    {
        QFETCH(QString, target);
        QFETCH(QString, link);
        QFETCH(QString, external);
        QFETCH(QString, shown);
        if (QFontDatabase::families().isEmpty())
            QSKIP("Without any font, Chromium ignores clicks.");
        QVERIFY(load(assetsPage()));
        run("document.body.innerHTML = '<a target=_blank style=\"position:fixed;inset:0\" href=\"" + target + "\">x</a>'");
        // Chromium wants a real click for a new window.
        QTest::mouseClick(view()->focusProxy(), Qt::LeftButton, {}, {200, 200});
        QTRY_VERIFY(!links.isEmpty() || !opened.isEmpty() || view()->url() != QUrl(assetsPage()));
        QTest::qWait(50);
        QCOMPARE(links, link.isEmpty() ? QStringList() : QStringList(link));
        QCOMPARE(opened, external.isEmpty() ? QStringList() : QStringList(external));
        QCOMPARE(view()->url(), QUrl(shown));
        QCOMPARE(problems, QStringList());
        QVERIFY(site->requests.filter("example.com").isEmpty());
    }

    void clickOnAnotherSite()
    {
        if (QFontDatabase::families().isEmpty())
            QSKIP("Without any font, Chromium ignores clicks.");
        QVERIFY(load(assetsPage()));
        run("document.body.innerHTML = '<a style=\"position:fixed;inset:0\" href=\"https://example.com/x\">x</a>'");
        QTest::mouseClick(view()->focusProxy(), Qt::LeftButton, {}, {200, 200});
        QTRY_COMPARE(opened, QStringList("https://example.com/x"));
        QCOMPARE(problems, QStringList());
        QCOMPARE(view()->url(), QUrl(assetsPage()));
    }

    void framesCannotSendMaterials()
    {
        QVERIFY(load("https://assets.clip-studio.com/frame"));
        QTRY_COMPARE(view()->title(), "done"); // The inner page has tried it.
        QTest::qWait(100);
        QCOMPARE(links, QStringList());
        QCOMPARE(problems, QStringList());
    }

    void liveHandoff()
    {
        // The same navigation as on the Assets page, but nothing is launched. Never sign in or request an actual material.
        QVERIFY(load(Detail));
        QTest::qWait(100);
        view()->page()->runJavaScript(QString("location.href='") + Sample + "'");
        QTRY_COMPARE_WITH_TIMEOUT(links, QStringList(Sample), 30000);
        QCOMPARE(problems, QStringList());
    }
};

/// Read by the leak sanitizer, if there is one. Chromium does not free everything at the end.
extern "C" const char *__lsan_default_suppressions()
{
    return "leak:libQt6WebEngineCore";
}

int main(int argc, char **argv)
{
    const Sandbox session;
    hideDesktop(session);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy); // Chromium would use it, too.
    prepareWebView(); // Before QApplication, as in the launcher.
    QApplication application(argc, argv);
    WebTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "web_test.moc"
