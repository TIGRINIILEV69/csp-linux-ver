// The launcher window.
#pragma once

#include "runtime.h"
#include "store.h"
#include "tablet.h"

#include <QMainWindow>
#include <QListWidget>
#include <QStackedWidget>
#include <QThread>

#include <optional>

namespace bridge {

/// Runs something slow outside the interface thread.
class Job : public QThread {
    Q_OBJECT
public:
    Job(std::function<void(const Report &)> work, QObject *parent) : QThread(parent), work(std::move(work)) {}
    QString error;

signals:
    void progress(const QString &text);

protected:
    void run() override;

private:
    std::function<void(const Report &)> work;
};

/// Asks before it passes a material link to Clip Studio. Returns whether it did.
bool sendAsset(QWidget *parent, const Profile &profile, const QString &link);

class Window : public QMainWindow {
    Q_OBJECT
public:
    enum Tab { Home, Assets, DownloadsTab, Pen, Account, Installation };
    explicit Window(const Profile &profile);
    void activate(bool assets, const QString &version);
    void showTab(int tab, const QString &category = {});
    /// Builds the private Wine for pens in the background if it is missing or old.
    void preparePens();
    /// Starts Paint, or as soon as its pens work.
    void startPaint(const QString &drawing = {});

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QWidget *navigation();
    QWidget *homePage();
    QWidget *downloadsPage();
    void refreshDownloads();
    QWidget *accountPage();
    QWidget *installationPage();
    void updateStatus();
    void status(const QString &text);
    void changeRelease();
    void openApp(const QString &app, const QString &drawing = {});
    void openOrInstall();
    void chooseDrawing();
    void openFolder(const QString &path, const QString &missing);
    void handOff(const QString &link);
    void work(std::function<void(const Report &)> job);
    void finished();
    void install(const QString &installer = {});
    void chooseInstaller();
    void repair();
    void restore();
    void toggleDiagnostics();
    void openLog();
    void linkBrowser();
    void installShortcuts();
    void uninstall();
    void openPage(const QString &address);
    void pensFinished();
    void showPens();
    void stopPreparing();

    Profile profile;
    Job *job = nullptr;
    Job *preparation = nullptr;
    QString pensProgress, pensProblem;
    std::optional<QString> waiting; // The drawing, possibly empty, that Paint opens after the preparation
    Store *store = nullptr;
    Tablet *tablet;
    QList<QPushButton *> tabs;
    QStackedWidget *stack;
    Combo *release;
    QLabel *title, *info, *pens, *state, *detail, *location;
    QPushButton *launch, *file, *studioButton, *signInButton, *installButton, *localButton, *repairButton, *logButton;
    QProgressBar *busy;
    QLabel *downloadSummary;
    QListWidget *materials;
};

/// Shows the window, or only the question for a material link. Returns the exit code.
int runInterface(const Profile &profile, const QString &action, const QString &argument);
/// For errors of a desktop entry, which has no terminal.
void showError(const QString &text);

} // namespace bridge
