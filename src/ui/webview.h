// The embedded browser, in a separate module so that commands and the diagnostics
// observer do not load Qt WebEngine. The launcher also works without the module.
#pragma once

#include <QUrl>
#include <QWidget>

#include <functional>
#include <memory>

namespace bridge {

struct WebEvents {
    std::function<void(const QString &)> link;    // a material link opened on the Assets site
    std::function<void(const QString &)> problem; // something to tell the user
    std::function<void(const QUrl &)> address;
    std::function<void(int)> progress; // per cent, or -1 at the end
    std::function<void(bool)> loaded;
};

class WebView {
public:
    virtual ~WebView() = default;
    /// Deleted together with this object.
    virtual QWidget *widget() = 0;
    virtual void load(const QUrl &url) = 0;
    virtual void back() = 0;
    virtual void forward() = 0;
    virtual void reload() = 0;
};

/// Loads the module. Must run before the QApplication exists.
void prepareWebView();
bool webViewAvailable();
/// Returns nothing if the module is missing.
std::unique_ptr<WebView> createWebView(const WebEvents &events);

// Exported by the module, with its BRIDGE_VERSION.
using WebPrepare = void();
using WebCreate = WebView *(const WebEvents &);

} // namespace bridge
