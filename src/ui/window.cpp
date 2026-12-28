#include "window.h"

#include "desktop.h"
#include "diagnostics.h"
#include "instance.h"
#include "library.h"
#include "pendriver.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QLockFile>
#include <QTimer>

#include <algorithm>

namespace bridge {

namespace {

constexpr const char *Sections[][2] = {
    {"Home", "home"}, {"Clip Studio Assets", "store"}, {"Downloads", "download"},
    {"Drawing tablet", "tablet"}, {"Installation", "settings"}};

/// QApplication keeps references to these.
struct Application {
    int count = 1;
    char name[11] = "csp-bridge";
    char *arguments[2] = {name, nullptr};
    QApplication app{count, arguments};

    Application()
    {
        QApplication::setApplicationName("CSP Bridge");
        QApplication::setDesktopFileName("csp-bridge");
    }
};

} // namespace

void Job::run()
{
    try {
        work([this](const QString &text) { emit progress(text); });
    } catch (const std::exception &problem) {
        error = QString::fromUtf8(problem.what());
    }
}

bool sendAsset(QWidget *parent, const Profile &profile, const QString &link)
{
    const QString id = materialId(link);
    if (!profile.ready())
        throw Error("Install Clip Studio " + profile.release + " on the Home tab first.");
    if (!confirm(parent, "Open Clip Studio Assets?",
                 QString("Send material #%1 to Clip Studio %2?\n\nClip Studio will check your account and handle the download. "
                         "Sign in there if prompted.").arg(id, profile.release)))
        return false;
    profile.start("asset", link);
    return true;
}

Window::Window(const Profile &profile) : profile(profile)
{
    setWindowTitle("CSP Bridge");
    setMinimumSize(930, 650);
    resize(1110, 735);
    auto *main = new QWidget;
    main->setObjectName("main");
    // File pickers are children of the window, outside this widget. Let KDE
    // supply their entire palette, including alternate rows and selections.
    QPalette palette(QColor("#ffffff"));
    palette.setColor(QPalette::Window, QColor("#f7f7f5"));
    palette.setColor(QPalette::Text, QColor("#22232f"));
    palette.setColor(QPalette::WindowText, QColor("#22232f"));
    palette.setColor(QPalette::ButtonText, QColor("#22232f"));
    palette.setColor(QPalette::AlternateBase, QColor("#f0f0f5"));
    palette.setColor(QPalette::Highlight, QColor("#414cab"));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    main->setPalette(palette);
    main->setStyleSheet(Style);
    setCentralWidget(main);
    auto *root = row({navigation()}, 0);
    main->setLayout(root);
    auto *body = column(nullptr, 28, 19);
    root->addLayout(body, 1);

    title = label("Home", "title");
    release = new Combo;
    release->setAccessibleName("Release");
    for (const Release &r : Releases)
        release->addItem(QString("Ver. ") + r.number, r.version);
    release->model()->sort(0);
    release->setCurrentIndex(release->findData(profile.version));
    connect(release, &Combo::currentIndexChanged, this, &Window::changeRelease);
    body->addLayout(row({title, Stretch(), label("Release"), release}));

    stack = new QStackedWidget;
    body->addWidget(stack, 1);
    tablet = new Tablet;
    connect(tablet, &Tablet::fixRequested, this, &Window::buildFix);
    stack->addWidget(homePage());
    stack->addWidget(new QWidget); // The store follows when it is needed.
    stack->addWidget(downloadsPage());
    stack->addWidget(tablet);
    stack->addWidget(installationPage());

    info = label("", "notice", true);
    info->hide();
    body->addWidget(info);
    busy = new QProgressBar;
    busy->setRange(0, 0);
    busy->hide();
    body->addWidget(busy);
    updateStatus();
    showTab(Home);
}

QWidget *Window::navigation()
{
    auto *rail = new QFrame;
    rail->setObjectName("rail");
    rail->setFixedWidth(220);
    auto *items = column(rail, 15, 6);
    auto *logo = new QLabel;
    logo->setPixmap(icon("mark", {}, 37).pixmap(37, 37));
    items->addSpacing(10);
    items->addLayout(row({logo, label("CSP Bridge", "brand"), Stretch()}));
    items->addSpacing(34);
    for (const auto &[name, symbol] : Sections) {
        auto *tab = button(name, [this, n = int(tabs.size())] { showTab(n); }, {.icon = symbol, .style = "nav"});
        tab->setCheckable(true);
        tabs.append(tab);
        items->addWidget(tab);
    }
    items->addStretch();
    studioButton = button("Open Clip Studio", [this] { openApp("studio"); }, {.icon = "external", .style = "nav"});
    items->addWidget(studioButton);
    items->addSpacing(10);
    items->addWidget(label("   CSP Bridge   /   " BRIDGE_VERSION, "foot"));
    items->addSpacing(4);
    return rail;
}

QWidget *Window::homePage()
{
    auto *page = new QWidget;
    auto *content = column(page, 0, 20);
    auto *hero = new Banner;
    content->addWidget(hero, 4);
    auto *front = column(hero, 28, 9);
    state = label("", "badge");
    front->addStretch();
    front->addLayout(row({state, Stretch()}));
    front->addWidget(label("Clip Studio Paint", "big"));
    detail = label("", "intro");
    front->addWidget(detail);
    front->addSpacing(8);
    launch = button("Launch Paint", [this] { openOrInstall(); }, {.icon = "pen", .style = "primary"});
    file = button("Open file", [this] { chooseDrawing(); }, {.icon = "folder"});
    front->addLayout(row({launch, file, Stretch()}));
    front->addStretch();

    content->addLayout(row({label("Explore Assets", "h"), Stretch(),
                            button("All materials", [this] { showTab(Assets, "All materials"); }, {.icon = "next"})}));
    auto *cards = row({}, 14);
    content->addLayout(cards, 3);
    struct Shortcut {
        const char *title, *symbol, *hint, *action;
        Tab tab = Assets;
    };
    for (const auto &[category, symbol, hint, action, tab] : {
             Shortcut{"Brushes", "brush", "Pens, textures and brush sets", "Browse brushes"},
             Shortcut{"3D models", "cube", "Objects, heads and hands", "Browse 3D"},
             Shortcut{"Downloads", "download", "Local and online materials", "View downloads", DownloadsTab}}) {
        auto *panel = card(cards, category, hint, symbol);
        panel->addStretch();
        panel->addWidget(button(action, [this, category, tab] { showTab(tab, category); }));
        cards->setStretch(cards->count() - 1, 1);
    }
    content->addWidget(label("In Paint, open Window → Material → Download. Drag brushes to Sub Tool and 3D models onto the canvas.", "sub", true));
    return page;
}

QWidget *Window::downloadsPage()
{
    auto *page = new QWidget;
    auto *content = column(page, 0, 14);
    auto *local = card(content, "On this computer", "In Paint, open Window → Material → Download. "
                       "Drag brushes to Sub Tool or models onto the canvas.", "folder");
    downloadSummary = label("", "sub", true);
    downloadSummary->setAccessibleName("Local downloads");
    auto *summary = row({downloadSummary, button("Refresh", [this] { refreshDownloads(); }, {.icon = "refresh"})});
    summary->setStretch(0, 1);
    local->addLayout(summary);
    materials = new QListWidget;
    materials->setStyleSheet("QListWidget {background: white; border: 0;} QListWidget::item {padding: 5px;}");
    local->addWidget(materials, 1);
    auto *online = card(content, "Assets account history", "Items can appear online before Clip Studio finishes installing them. "
                        "Sign in with the same account in both places. Choose Re-download online, confirm in Bridge, then check "
                        "Data Transfers in Clip Studio.", "download");
    online->addLayout(row({button("My downloads online", [this] {
        if (!QDesktopServices::openUrl(QUrl(QString(AssetsPage) + "download-list")))
            status("Could not open Assets. Check your default web browser.");
    }, {.icon = "external", .style = "primary"}), Stretch()}));
    content->addStretch();
    return page;
}

void Window::refreshDownloads()
{
    materials->clear();
    QString summary;
    if (!profile.ready()) {
        summary = "Install this release or select an installed release above.";
    } else {
        try {
            const Downloads downloads = localDownloads(profile);
            materials->addItems(downloads.names);
            summary = downloads.names.isEmpty() ? "No downloads registered in Paint " + profile.release + "."
                                                : QString("Paint %1  ·  %2 downloaded").arg(profile.release).arg(downloads.names.size());
            if (downloads.incomplete)
                summary += QString("  ·  %1 incomplete").arg(downloads.incomplete);
        } catch (const Error &error) {
            summary = error.text();
        }
    }
    materials->setVisible(materials->count() > 0);
    downloadSummary->setText(summary);
}

QWidget *Window::installationPage()
{
    auto *page = new QWidget;
    auto *content = column(page, 0, 14);
    auto *setup = card(content, "Wine installation", "Each release keeps its own settings, materials and activation.", "layers");
    location = label("", "sub", true);
    location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    setup->addWidget(location);
    installButton = button("Install", [this] { install(); }, {.icon = "download"});
    localButton = button("Choose installer", [this] { chooseInstaller(); });
    repairButton = button("Repair", [this] { repair(); }, {.icon = "refresh"});
    auto *folder = button("Open folder", [this] { openFolder(profile.prefix, "Install this release to create its folder."); }, {.icon = "folder"});
    setup->addLayout(row({installButton, localButton, repairButton, folder, Stretch()}));

    auto *library = card(content, "Library backups", "Copy Paint settings, brushes and materials from CELSYSUserData. "
                                                     "Save your drawings separately. Close both apps first.", "folder");
    library->addLayout(row({button("Back up now", [this] { work([p = this->profile](const Report &report) { backupLibrary(p, report); }); }),
                            button("Restore backup", [this] { restore(); }),
                            button("Show backups", [this] { openFolder(profile.backups, "No backups for this version yet."); }), Stretch()}));
    logButton = button("", [this] { toggleDiagnostics(); });
    content->addLayout(row({logButton, button("Open log", [this] { openLog(); }, {.icon = "folder"}),
                            label("Record local pressure counts and Paint response times. No stroke coordinates or artwork.", "sub", true)}));
    content->addLayout(row({button("Install desktop shortcuts", [this] { installShortcuts(); }, {.icon = "external"}),
                            label("Add CSP Bridge to the app menu and enable browser downloads.", "sub", true)}));
    content->addWidget(label("Use a release covered by your license. Wine is unofficial. Switching the active device can deactivate another installation.", "sub", true));
    content->addStretch();
    return page;
}

void Window::updateStatus()
{
    const bool ready = profile.ready();
    for (int i = 0; i < release->count(); ++i) {
        const bool installed = Profile(release->itemData(i).toString()).ready();
        release->setItemIcon(i, installed ? icon("check", "#21624a") : QIcon());
        release->setItemData(i, installed ? "Installed" : "Setup needed", Qt::ToolTipRole);
    }
    if (stack->currentIndex() == DownloadsTab)
        refreshDownloads();
    logButton->setText(diagnostics::enabled(profile) ? "Stop diagnostics" : "Start diagnostics");
    state->setText(ready ? "Installed" : "Setup needed");
    setIconText(launch, ready ? "Launch Paint" : "Install Paint");
    file->setVisible(ready);
    installButton->setVisible(!ready);
    localButton->setVisible(!ready);
    repairButton->setVisible(ready);
    studioButton->setEnabled(ready);
    detail->setText("Version " + profile.release + "   /   " + (profile.version == "2.0" ? "Windows via Wine" : "Experimental")
                    + (pendriver::runner().isEmpty() ? "" : "   /   Pen fix active"));
    QString wine = "Wine missing";
    if (!which("wine").isEmpty()) {
        try {
            wine = command({"wine", "--version"}, {.folder = {}, .seconds = 8});
        } catch (const Error &) {
            wine = "Wine unavailable";
        }
    }
    location->setText(wine + "   ·   " + state->text() + "\n" + profile.prefix);
}

void Window::status(const QString &text)
{
    info->setText(text);
    info->show();
}

void Window::showTab(int tab, const QString &category)
{
    info->hide();
    if (tab == Assets) {
        if (!store) {
            store = new Store;
            connect(store, &Store::downloadsRequested, this, [this] { showTab(DownloadsTab); });
            connect(store, &Store::materialChosen, this, &Window::handOff);
            connect(store, &Store::browserLinkRequested, this, &Window::linkBrowser);
            QWidget *empty = stack->widget(Assets);
            stack->removeWidget(empty);
            delete empty;
            stack->insertWidget(Assets, store);
        }
        store->open(category);
    }
    if (tab == DownloadsTab)
        refreshDownloads();
    if (tab == Pen)
        tablet->refresh();
    stack->setCurrentIndex(tab);
    title->setText(Sections[tab][0]);
    for (int i = 0; i < tabs.size(); ++i)
        tabs[i]->setChecked(i == tab);
}

void Window::changeRelease()
{
    profile = Profile(release->currentData().toString());
    info->hide();
    if (profile.ready())
        attempt(this, [this] { selectRelease(profile.version); });
    else
        status("Install this release to use it for browser downloads and .clip files.");
    updateStatus();
}

void Window::openApp(const QString &app, const QString &drawing)
{
    if (!attempt(this, [&] { profile.start(app, drawing); }))
        return;
    status(app == "paint" ? "Opening Paint…" : "Opening Clip Studio…");
    QTimer::singleShot(4000, this, [this] {
        if (info->text().startsWith("Opening ") && !job)
            info->hide();
    });
}

void Window::openOrInstall()
{
    if (profile.ready())
        openApp("paint");
    else
        install();
}

void Window::chooseDrawing()
{
    const QString path = QFileDialog::getOpenFileName(this, "Open in Paint", paths().home,
        "Drawing files (*.clip *.lip *.psd *.psb *.jpg *.jpeg *.png *.tif *.tiff *.bmp);;All files (*)");
    if (!path.isEmpty())
        openApp("paint", path);
}

void Window::openFolder(const QString &path, const QString &missing)
{
    if (QFileInfo::exists(path))
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    else
        status(missing);
}

void Window::handOff(const QString &link)
{
    bool sent = false;
    attempt(this, [&] { sent = sendAsset(this, profile, link); });
    if (sent)
        store->notice("Request sent to Clip Studio. Check its transfer indicator, then Paint → Material → Download.");
}

void Window::work(std::function<void(const Report &)> task)
{
    if (job)
        return;
    job = new Job(std::move(task), this);
    connect(job, &Job::progress, this, &Window::status);
    connect(job, &Job::finished, this, &Window::finished);
    centralWidget()->setEnabled(false);
    busy->show();
    status("Preparing…");
    job->start();
}

void Window::finished()
{
    centralWidget()->setEnabled(true);
    busy->hide();
    if (!job->error.isEmpty())
        status(job->error);
    job->deleteLater();
    job = nullptr;
    updateStatus();
    if (stack->currentWidget() == tablet)
        tablet->refreshFix();
}

void Window::install(const QString &installer)
{
    QString question = installer.isEmpty() ? QString("Download the Windows installer directly from CELSYS?") : "Run " + installer + "?";
    question += "\n\nThis installs Clip Studio " + profile.release + " and Wine Gecko in a separate Wine environment. "
                "Allow at least 4 GiB. You will handle sign-in and activation.";
    if (profile.version != "2.0")
        question += "\n\nExperimental release. Complete the installer with the default folder.";
    if (confirm(this, "Install Clip Studio", question))
        work([p = profile, installer](const Report &report) { p.install(report, installer); });
}

void Window::chooseInstaller()
{
    const QString path = QFileDialog::getOpenFileName(this, "Select a trusted CELSYS installer", paths().home + "/Downloads",
                                                      "Installer (CSP_*w_setup.exe)");
    if (!path.isEmpty())
        install(path);
}

void Window::repair()
{
    if (confirm(this, "Repair compatibility settings", "Re-register Wine HTML components and reset the Wine compatibility settings "
                                                       "for these apps? Close Paint and Clip Studio first."))
        work([p = profile](const Report &report) { p.repair(report); });
}

void Window::restore()
{
    const QStringList names = libraryBackups(profile);
    if (names.isEmpty()) {
        status("No backups for this version yet.");
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getItem(this, "Restore materials", "Local backup", names, 0, false, &ok);
    if (ok && confirm(this, "Replace your library?", "Your current settings and materials will be backed up before restoring this snapshot."))
        work([p = profile, name](const Report &report) { restoreLibrary(p, name, report); });
}

void Window::toggleDiagnostics()
{
    const bool on = !diagnostics::enabled(profile);
    const bool changed = attempt(this, [&] { diagnostics::setEnabled(profile, on); });
    updateStatus();
    if (changed)
        status(on ? "Diagnostics enabled for Paint. Restart Paint for driver counts."
                  : "Diagnostics stopped. Existing local logs are preserved.");
}

void Window::openLog()
{
    const QString path = diagnostics::logFile(profile);
    if (!QFileInfo(path).isFile())
        status("Start diagnostics and open Paint to create a local log.");
    else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        status(path);
}

void Window::linkBrowser()
{
    if (confirm(this, "Browser integration", "Open Clip Studio Assets download links with the active CSP Bridge installation? "
                                             "This replaces your default clipstudio:// handler."))
        attempt(this, [this] { status(registerDesktop(true)); });
}

void Window::installShortcuts()
{
    if (confirm(this, "Install CSP Bridge for this user?", "Install the launcher in your applications menu and connect the default "
                                                           "Wine links for Assets and .clip files?"))
        attempt(this, [this] { status(registerDesktop()); });
}

void Window::buildFix()
{
    if (confirm(this, "Build the Wine 11.23 pen fix?",
                "Download verified Wine 11.23 source and build a private X11 driver for Paint? This needs development tools, "
                "about 1 GiB of free space and a few minutes. System Wine stays unchanged. Restart Paint after installation."))
        work(pendriver::build);
}

void Window::activate(bool assets, const QString &version)
{
    if (windowState() & Qt::WindowMinimized)
        setWindowState(windowState() & ~Qt::WindowMinimized);
    QWidget *target = QApplication::activeModalWidget();
    if (!target && !job) {
        const int index = release->findData(version);
        if (index >= 0)
            release->setCurrentIndex(index);
        if (assets)
            showTab(Assets);
    }
    if (!target)
        target = this;
    target->raise();
    target->activateWindow();
}

void Window::closeEvent(QCloseEvent *event)
{
    if (job) {
        event->ignore();
        status("Wait for the current operation to finish before closing.");
    } else {
        QMainWindow::closeEvent(event);
    }
}

int runInterface(const Profile &profile, const QString &action, const QString &argument)
{
    if (action != "asset")
        prepareWebView();
    Application application;
    QApplication::setWindowIcon(icon("mark", {}, 64));
    if (action == "asset") {
        try {
            // Browsers can retry the same link while the first prompt is open.
            makeFolder(paths().config, true);
            QLockFile prompt(paths().config + "/asset-" + profile.version + "-" + materialId(argument) + ".lock");
            prompt.setStaleLockTime(0);
            if (!prompt.tryLock()) {
                if (prompt.error() == QLockFile::LockFailedError)
                    return 0;
                throw Error("Cannot open a material confirmation for this release.");
            }
            sendAsset(nullptr, profile, argument);
            return 0;
        } catch (const Error &error) {
            QMessageBox::warning(nullptr, "Clip Studio Assets", error.text());
            return 1;
        }
    }
    Instance instance;
    if (instance.forward(action, profile.version))
        return 0;
    Window window(profile);
    QObject::connect(&instance, &Instance::activate, &window, &Window::activate);
    if (action == "assets")
        window.showTab(Window::Assets);
    window.show();
    return QApplication::exec();
}

void showError(const QString &text)
{
    Application application;
    QMessageBox::warning(nullptr, "CSP Bridge", text);
}

} // namespace bridge
