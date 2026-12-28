#include "links.h"

#include "common.h"

#include <QRegularExpression>

namespace bridge {

bool isTrusted(const QUrl &url)
{
    const QString host = url.host().toLower();
    return url.scheme() == "https" && url.userInfo().isEmpty() && url.port(443) == 443
           && (host == "clip-studio.com" || host.endsWith(".clip-studio.com") || host == "www.clipstudio.net"
               || host == "www.celsys.com");
}

QString materialId(const QString &url)
{
    // Signed-in downloads can end in /?commonparametertype[]=login_sharing&...
    // The browser may escape the brackets. Pass the original URL to Clip Studio.
    static const QRegularExpression link(QRegularExpression::anchoredPattern(
        R"(clipstudio://assets\.clip-studio\.com/materialdownload/([0-9]{1,14}))"
        R"((?:,|%2[cC])([a-fA-F0-9-]{32,40})/?(?:\?[a-zA-Z0-9._~%&=+,:/@?\[\]-]{1,4096})?)"));
    static const QRegularExpression badEscape("%(?![0-9a-fA-F]{2})");
    static const QRegularExpression unsafe(R"([\x{00}-\x{1f}\x{7f}"\\])");
    const auto match = link.match(url);
    if (!match.hasMatch() || match.captured(2).remove('-').size() != 32 || url.contains(badEscape)
        || QString::fromUtf8(QByteArray::fromPercentEncoding(url.toUtf8())).contains(unsafe))
        throw Error("Only official Clip Studio Assets material download links are supported.");
    return match.captured(1);
}

} // namespace bridge
