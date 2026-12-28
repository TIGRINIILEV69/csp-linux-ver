// Embedded official store. CELSYS handles catalog access, sign-in and installation.
#include "common.h"
#include "links.h"
#include "webview.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QTimer>
#include <QWebEngineDownloadRequest>
#include <QWebEngineLoadingInfo>
#include <QWebEngineNewWindowRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QWebEngineView>

namespace bridge {

namespace {

/// Chromium won't route the scheme to acceptNavigationRequest unless this profile
/// has a handler. Only top-level navigations may dispatch.
class MaterialScheme : public QWebEngineUrlSchemeHandler {
public:
    using QWebEngineUrlSchemeHandler::QWebEngineUrlSchemeHandler;
    void requestStarted(QWebEngineUrlRequestJob *job) override { job->fail(QWebEngineUrlRequestJob::RequestAborted); }
};

class StorePage : public QWebEnginePage {
public:
    StorePage(QWebEngineProfile *profile, const WebEvents &events) : QWebEnginePage(profile), events(events)
    {
        connect(this, &QWebEnginePage::newWindowRequested, this, &StorePage::popup);
        settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
        settings()->setUnknownUrlSchemePolicy(QWebEngineSettings::DisallowUnknownUrlSchemes);
    }

protected:
    // Store error messages can include transient sign-in URLs.
    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString &, int, const QString &) override {}

    bool acceptNavigationRequest(const QUrl &url, NavigationType type, bool isMainFrame) override
    {
        if (url.scheme() == "clipstudio") {
            if (isMainFrame)
                handOff(url);
            return false;
        }
        if (!isMainFrame)
            return QStringList{"https", "about", "data", "blob"}.contains(url.scheme());
        if (browserSignIn(url))
            return false;
        if (isTrusted(url) || url.toString() == "about:blank")
            return true;
        if (url.scheme() == "https" && type == NavigationTypeLinkClicked)
            QDesktopServices::openUrl(url);
        else
            events.problem("This sign-in page needs an external browser. Use Open in browser.");
        return false;
    }

private:
    // A provider redirect belongs to the session that created it. Start a
    // fresh sign-in at Assets in the system browser without copying its state.
    bool browserSignIn(const QUrl &target)
    {
        if (target.scheme() != "https" || !QStringList{"accounts.google.com", "appleid.apple.com",
                                                       "account.apple.com"}.contains(target.host()))
            return false;
        const bool ok = QDesktopServices::openUrl(QUrl(QString(AssetsPage) + "download-list"));
        events.problem(ok ? "Choose Google or Apple in your browser and continue shopping there."
                          : "Could not open the sign-in page. Check your default browser.");
        return true;
    }

    void popup(QWebEngineNewWindowRequest &request)
    {
        const QUrl target = request.requestedUrl();
        if (request.isUserInitiated() && browserSignIn(target))
            return;
        if (isTrusted(target))
            setUrl(target);
        else if (target.scheme() == "clipstudio")
            handOff(target);
        else if (request.isUserInitiated() && target.scheme() == "https")
            QDesktopServices::openUrl(target);
    }

    void handOff(const QUrl &link)
    {
        if (url().host() != "assets.clip-studio.com" || !isTrusted(url())) {
            events.problem("Open the material on Clip Studio Assets first.");
            return;
        }
        const QString text = QString::fromLatin1(link.toEncoded());
        try {
            materialId(text);
        } catch (const Error &error) {
            events.problem(error.text());
            return;
        }
        // The question must not hold up the browser.
        QTimer::singleShot(0, this, [this, text] { events.link(text); });
    }

    const WebEvents events;
};

class EmbeddedStore : public WebView {
public:
    explicit EmbeddedStore(const WebEvents &events) : profile(new QWebEngineProfile("assets")), view(new QWebEngineView)
    {
        profile->setPersistentCookiesPolicy(QWebEngineProfile::ForcePersistentCookies);
        profile->setHttpCacheType(QWebEngineProfile::DiskHttpCache);
        profile->setHttpCacheMaximumSize(128 * 1024 * 1024);
        profile->installUrlSchemeHandler("clipstudio", &scheme);
        page = std::make_unique<StorePage>(profile.get(), events);
        view->setPage(page.get());
        view->setZoomFactor(0.9);
        QObject::connect(view, &QWebEngineView::urlChanged, view, events.address);
        QObject::connect(view, &QWebEngineView::loadStarted, view, [events] { events.progress(0); });
        QObject::connect(view, &QWebEngineView::loadProgress, view, events.progress);
        QObject::connect(view, &QWebEngineView::loadFinished, view, [events] { events.progress(-1); });
        QObject::connect(page.get(), &QWebEnginePage::loadingChanged, view, [events](const QWebEngineLoadingInfo &info) {
            if (info.status() == QWebEngineLoadingInfo::LoadSucceededStatus)
                events.loaded(true);
            else if (info.status() == QWebEngineLoadingInfo::LoadFailedStatus && info.url().scheme() == "https")
                events.loaded(false);
        });
        QObject::connect(profile.get(), &QWebEngineProfile::downloadRequested, view, [events](QWebEngineDownloadRequest *request) {
            request->cancel();
            events.problem("For standalone files use Open in browser. Clip Studio downloads open in the companion app.");
        });
    }
    // Then the page, then its profile. Qt warns about any other order.
    ~EmbeddedStore() override { delete view; }

    QWidget *widget() override { return view; }
    void load(const QUrl &url) override { view->load(url); }
    void back() override { view->back(); }
    void forward() override { view->forward(); }
    void reload() override { view->reload(); }

private:
    MaterialScheme scheme;
    std::unique_ptr<QWebEngineProfile> profile;
    std::unique_ptr<StorePage> page;
    QWebEngineView *view;
};

} // namespace

} // namespace bridge

extern "C" Q_DECL_EXPORT const char *const csp_bridge_web_version = BRIDGE_VERSION;

extern "C" Q_DECL_EXPORT void csp_bridge_web_prepare()
{
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    QWebEngineUrlScheme scheme("clipstudio");
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    QWebEngineUrlScheme::registerScheme(scheme);
}

extern "C" Q_DECL_EXPORT bridge::WebView *csp_bridge_web_create(const bridge::WebEvents &events)
{
    return new bridge::EmbeddedStore(events);
}
