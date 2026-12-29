// Graphics tablets that Linux sees. Works on every desktop and without extra tools.
#pragma once

#include <QList>
#include <QString>

namespace bridge {

struct TabletDevice {
    QString name; // "Huion KAMVAS 16 GS1562", or the name from the kernel
    QString id;   // USB vendor and product, "256c:006d"
    bool pen = false; // Without one the tablet is connected, but Linux has no driver for it.
    bool pressure = false, tilt = false, eraser = false, screen = false;

    bool operator==(const TabletDevice &) const = default;
};

/// Folders of sysfs and of libwacom's tablet names. CSP_BRIDGE_SYSFS and CSP_BRIDGE_LIBWACOM replace them for tests.
QList<TabletDevice> connectedTablets();

/// One line about a tablet: "Wacom Intuos Pro M  ·  pressure, tilt, eraser".
QString describe(const TabletDevice &tablet);

} // namespace bridge
