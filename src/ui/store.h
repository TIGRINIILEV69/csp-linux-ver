// The Assets page around the embedded browser.
#pragma once

#include "design.h"
#include "webview.h"

#include <QProgressBar>

namespace bridge {

class Store : public QWidget {
    Q_OBJECT
public:
    Store();
    /// Goes to a category. Without one it only loads the first page once.
    void open(const QString &category = {});
    void notice(const QString &text);

signals:
    void materialChosen(const QString &link);
    void browserLinkRequested();

private:
    void remember(const QUrl &url);
    void openExternally();

    QString last;
    bool started = false;
    Combo *category;
    QLabel *notes;
    std::unique_ptr<WebView> view;
};

} // namespace bridge
