#include "store.h"

#include "links.h"

#include <QDesktopServices>
#include <QUrlQuery>

namespace bridge {

namespace {

constexpr std::pair<const char *, const char *> Categories[] = {
    {"All materials", ""},
    {"Brushes", "search?type=brush&order=dl"},
    {"3D models", "search?type=other_3dmodel%2C3dhead%2C3dhand&order=dl"},
    {"Poses", "search?type=pose&order=dl"},
    {"My downloads", "download-list"},
};
constexpr char Hint[] = "Sign in to Assets and Clip Studio with the same account. Use your browser for Google or Apple.";

} // namespace

Store::Store() : last(AssetsPage), category(new Combo), notes(label(Hint, "sub", true))
{
    auto *page = column(this, 0, 10);
    for (const auto &[name, address] : Categories)
        category->addItem(name, address);
    connect(category, &Combo::activated, this, [this] { open(category->currentText()); });
    auto *options = button("Browser link", [this] { emit browserLinkRequested(); },
                           {.icon = "settings", .tip = "Set CSP Bridge as the handler for Clip Studio material downloads"});
    auto *external = button("Open in browser", [this] { openExternally(); }, {.icon = "external"});
    auto *landing = new QWidget;
    auto *controls = new QWidget;
    controls->setLayout(row({button("", [this] { view->back(); }, {"back", "icon", "Back"}),
                             button("", [this] { view->forward(); }, {"next", "icon", "Forward"}),
                             button("", [this] { view->reload(); }, {"refresh", "icon", "Reload"})}, 6));
    controls->hide();
    external->hide();
    page->addLayout(row({controls, category, Stretch(), options, external}, 6));
    page->addWidget(notes);
    auto *progress = new QProgressBar;
    progress->setTextVisible(false);
    progress->hide();
    page->addWidget(progress);

    auto *close = button("", [this, landing, controls, external, progress] {
        view.reset();
        controls->hide();
        external->hide();
        progress->hide();
        notice(Hint);
        landing->show();
    }, {"close", "icon", "Close embedded shop"});
    controls->layout()->addWidget(close);

    auto *content = column(landing, 0, 14);
    auto *shop = card(content, "Shop in your browser", "Use your usual sign-in and saved session. Stay in the same browser to shop and download.", "store");
    shop->addLayout(row({button("Browse Assets", [this] { open("All materials"); }, {.icon = "external", .style = "primary"}),
                         button("Sign in / My downloads", [this] { open("My downloads"); }), Stretch()}));
    auto *transfer = card(content, "Get materials into Paint", "Open Clip Studio from the sidebar. For versions before 4.0, use your Clip Studio email and password there. "
                          "Choose Download or Re-download in the browser, allow it to open Bridge and confirm the material.", "download");
    transfer->addLayout(row({button("Check local downloads", [this] { emit downloadsRequested(); }),
                             button("Sign-in help", [] {
                                 QDesktopServices::openUrl(QUrl("https://support.clip-studio.com/en-us/faq/articles/20250003"));
                             }, {.icon = "external"}), Stretch()}));
    if (webViewAvailable()) {
        auto *embedded = button("Browse inside Bridge", [this, page, controls, external, progress, landing] {
            if (!view) {
                view = createWebView({
                    .link = [this](const QString &link) { emit materialChosen(link); },
                    .problem = [this](const QString &text) { notice(text); },
                    .address = [this](const QUrl &url) { remember(url); },
                    .progress = [progress](int percent) {
                        progress->setVisible(percent >= 0);
                        progress->setValue(percent);
                    },
                    .loaded = [this](bool ok) {
                        notice(ok ? Hint : "Could not load Assets. Check the connection or use Open in browser.");
                    },
                });
                page->addWidget(view->widget(), 1);
            }
            landing->hide();
            controls->show();
            external->show();
            view->load(QUrl(last));
        });
        auto *choice = row({embedded, label("Separate sign-in. Bridge keeps site cookies and cached files on this device.", "sub", true)});
        choice->setStretch(1, 1);
        content->addLayout(choice);
    } else {
        content->addWidget(label("Qt WebEngine is unavailable. Use the store in your default browser.", "sub", true));
    }
    content->addStretch();
    page->addWidget(landing, 1);
}

void Store::notice(const QString &text)
{
    notes->setText(text);
}

void Store::open(const QString &name)
{
    if (name.isEmpty())
        return;
    category->setCurrentIndex(std::max(0, category->findText(name)));
    last = AssetsPage + category->currentData().toString();
    if (view)
        view->load(QUrl(last));
    else
        openExternally();
}

void Store::remember(const QUrl &url)
{
    // Do not move sign-in redirects, fragments or authentication codes between browsers.
    static const QStringList pages{"", "search", "detail", "download-list", "ranking"};
    if (!isTrusted(url) || url.host() != "assets.clip-studio.com" || !pages.contains(url.path().section('/', -1)))
        return;
    QUrl safe(url.adjusted(QUrl::RemoveFragment | QUrl::RemoveQuery));
    QUrlQuery query;
    for (const auto &[key, value] : QUrlQuery(url).queryItems())
        if (QStringList{"id", "type", "order", "word", "page", "price"}.contains(key))
            query.addQueryItem(key, value);
    safe.setQuery(query);
    last = safe.toString();
}

void Store::openExternally()
{
    if (!QDesktopServices::openUrl(QUrl(last)))
        notice("Could not open Assets. Check your default web browser.");
}

} // namespace bridge
