// The launcher window.
#pragma once

#include "runtime.h"
#include "store.h"
#include "tablet.h"

#include <QMainWindow>
#include <QListWidget>
#include <QStackedWidget>
#include <QThread>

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
    enum Tab { Home, Assets, DownloadsTab, Pen, Installation };
    explicit Window(const Profile &profile);
    void activate(bool assets, const QString &version);
    void showTab(int tab, const QString &category = {});

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QWidget *navigation();
    QWidget *homePage();
    QWidget *downloadsPage();
    void refreshDownloads();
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
    void buildFix();

    Profile profile;
    Job *job = nullptr;
    Store *store = nullptr;
    Tablet *tablet;
    QList<QPushButton *> tabs;
    QStackedWidget *stack;
    Combo *release;
    QLabel *title, *info, *state, *detail, *location;
    QPushButton *launch, *file, *studioButton, *installButton, *localButton, *repairButton, *logButton;
    QProgressBar *busy;
    QLabel *downloadSummary;
    QListWidget *materials;
};

/// Shows the window, or only the question for a material link. Returns the exit code.
int runInterface(const Profile &profile, const QString &action, const QString &argument);
/// For errors of a desktop entry, which has no terminal.
void showError(const QString &text);

} // namespace bridge
