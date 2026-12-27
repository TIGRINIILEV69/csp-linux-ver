#include "store.h"

#include "links.h"

#include <QDesktopServices>

namespace bridge {

namespace {

constexpr std::pair<const char *, const char *> Categories[] = {
    {"All materials", ""},
    {"Brushes", "search?type=brush&order=dl"},
    {"3D models", "search?type=other_3dmodel%2C3dhead%2C3dhand&order=dl"},
    {"Poses", "search?type=pose&order=dl"},
    {"My downloads", "download-list"},
};
constexpr char Hint[] = "Sign in to Assets and Clip Studio with the same account. Find materials in Paint → Material → Download.";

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

    auto *progress = new QProgressBar;
    progress->setTextVisible(false);
    progress->hide();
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
    if (view) {
        page->addLayout(row({button("", [this] { view->back(); }, {"back", "icon", "Back"}),
                             button("", [this] { view->forward(); }, {"next", "icon", "Forward"}),
                             button("", [this] { view->reload(); }, {"refresh", "icon", "Reload"}),
                             category, Stretch(), options, external}, 6));
        page->addWidget(notes);
        page->addWidget(progress);
        page->addWidget(view->widget(), 1);
    } else {
        progress->setParent(this);
        page->addWidget(label("Qt WebEngine is unavailable. Use the store in your default browser.", "h", true));
        page->addWidget(notes);
        page->addLayout(row({category, options, external, Stretch()}));
        page->addStretch();
    }
}

void Store::notice(const QString &text)
{
    notes->setText(text);
}

void Store::open(const QString &name)
{
    if (name.isEmpty() && started)
        return;
    started = true;
    category->setCurrentIndex(std::max(0, category->findText(name)));
    last = AssetsPage + category->currentData().toString();
    if (view)
        view->load(QUrl(last));
}

void Store::remember(const QUrl &url)
{
    static const QStringList pages{"", "search", "detail", "download-list", "ranking"};
    if (isTrusted(url) && url.host() == "assets.clip-studio.com" && pages.contains(url.path().section('/', -1)))
        last = url.toString();
}

void Store::openExternally()
{
    QDesktopServices::openUrl(QUrl(last));
}

} // namespace bridge
