// Which web addresses Bridge accepts from the Assets site.
#pragma once

#include <QString>
#include <QUrl>

namespace bridge {

inline constexpr char AssetsPage[] = "https://assets.clip-studio.com/en-us/";

/// Whether the embedded store may show this page.
bool isTrusted(const QUrl &url);

/// Number of the material in an official download link. Throws Error for anything else.
QString materialId(const QString &url);

} // namespace bridge
