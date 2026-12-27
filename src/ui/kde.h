// Displays and pens as KDE Plasma sees them. Both are empty on other desktops.
#pragma once

#include <QHash>
#include <QList>
#include <QString>

namespace bridge::kde {

struct Displays {
    QHash<QString, double> scales;   // Qt may round a fractional Wayland scale up to the next integer.
    QHash<QString, QString> mirrors; // copy to source
};
Displays displays();
/// Reads the answer of "kscreen-doctor -j".
Displays parseDisplays(const QByteArray &json);

struct Pen {
    QString name, path, output;
    bool operator==(const Pen &) const = default;
};
QList<Pen> pens();

/// Maps a pen to a display, or to all with an empty name. Throws Error if KDE did not do it.
void mapPen(const Pen &pen, const QString &output);

} // namespace bridge::kde
