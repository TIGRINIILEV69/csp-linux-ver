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
    /// An empty category only raises this tab, without opening another browser.
    void open(const QString &category = {});
    void notice(const QString &text);

signals:
    void materialChosen(const QString &link);
    void browserLinkRequested();
    void downloadsRequested();

private:
    void remember(const QUrl &url);
    void openExternally();

    QString last;
    Combo *category;
    QLabel *notes;
    std::unique_ptr<WebView> view;
};

} // namespace bridge
