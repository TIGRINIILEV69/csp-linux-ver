#include "webview.h"

#include <QFile>
#include <QFileInfo>
#include <QLibrary>

#include <cstring>

namespace bridge {

namespace {
WebCreate *create = nullptr;
}

void prepareWebView()
{
    // QCoreApplication cannot tell the program's folder yet.
    const QString module = QFileInfo(QFile::symLinkTarget("/proc/self/exe")).path() + "/csp-bridge-web.so";
    if (create || !QFileInfo::exists(module))
        return;
    QLibrary library(module); // Stays loaded.
    const auto prepare = reinterpret_cast<WebPrepare *>(library.resolve("csp_bridge_web_prepare"));
    create = reinterpret_cast<WebCreate *>(library.resolve("csp_bridge_web_create"));
    const auto version = reinterpret_cast<const char *const *>(library.resolve("csp_bridge_web_version"));
    // The interface between both files can change with every version.
    if (prepare && create && version && !std::strcmp(*version, BRIDGE_VERSION))
        prepare();
    else
        create = nullptr;
}

bool webViewAvailable()
{
    return create != nullptr;
}

std::unique_ptr<WebView> createWebView(const WebEvents &events)
{
    return std::unique_ptr<WebView>(create ? create(events) : nullptr);
}

} // namespace bridge
