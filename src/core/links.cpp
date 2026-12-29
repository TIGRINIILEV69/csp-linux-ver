#include "links.h"

#include "common.h"

#include <QLocale>
#include <QRegularExpression>

namespace bridge {

namespace {

QString language()
{
    static const QString result = siteLanguage(QLocale::system().uiLanguages());
    return result;
}

} // namespace

QString siteLanguage(const QStringList &languages)
{
    for (const QString &name : languages) {
        if (name.startsWith("zh"))
            return "zh-tw"; // The only Chinese one.
        for (const char *site : {"en-us", "ja-jp", "ko-kr", "de-de", "fr-fr", "es-es"})
            if (name.section('-', 0, 0) == QLatin1String(site, 2))
                return site;
    }
    return "en-us";
}

QString assetsPage(const QString &path)
{
    return "https://assets.clip-studio.com/" + language() + "/" + path;
}

QString profilePage()
{
    return "https://profile.clip-studio.com/" + language() + "/";
}

QString accountPage()
{
    return "https://accounts.clip-studio.com/account?ui_locales=" + language();
}

QString helpPage(int article)
{
    return QString("https://support.clip-studio.com/%1/faq/articles/%2").arg(language()).arg(article);
}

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
