// Addresses of the Clip Studio sites and which of them Bridge accepts.
#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

namespace bridge {

/// The language of these sites that suits the user best, such as "en-us".
QString siteLanguage(const QStringList &languages);

/// The store. Takes a path below its start page.
QString assetsPage(const QString &path = {});
/// Name, icon and portfolio that other users see.
QString profilePage();
/// Email, password, plans and licenses.
QString accountPage();
/// An article of the official help.
QString helpPage(int article);
inline constexpr int SignInHelp = 20250003, DeviceHelp = 20190102;

/// Whether the embedded store may show this page.
bool isTrusted(const QUrl &url);

/// Number of the material in an official download link. Throws Error for anything else.
QString materialId(const QString &url);

} // namespace bridge
