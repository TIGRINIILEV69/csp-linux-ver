#include "tablets.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>

namespace bridge {

namespace {

// linux/input-event-codes.h
constexpr int ToolPen = 0x140, ToolRubber = 0x141, Pressure = 0x18, TiltX = 0x1a, DirectInput = 0x01;

struct Brand {
    const char *vendor, *name;
    bool only = true; // Everything from this vendor is a tablet.
};
constexpr Brand Brands[] = {
    {"056a", "Wacom"}, {"256c", "Huion"}, {"28bd", "XP-Pen"}, {"2feb", "Veikk"}, {"5543", "UC-Logic"}, {"172f", "Waltop"},
    {"0b57", "Hanvon"}, {"08ca", "Aiptek", false}, {"0458", "Genius", false}, {"0531", "Wacom", false}};

QString text(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

/// A bit of a sysfs bitmap: hexadecimal words of 64 bits, the highest first.
bool has(const QString &bitmap, int bit)
{
    const QStringList words = bitmap.split(' ', Qt::SkipEmptyParts);
    const qsizetype word = words.size() - 1 - bit / 64;
    return word >= 0 && words[word].toULongLong(nullptr, 16) >> (bit % 64) & 1;
}

/// Puts the maker first, unless the name has one already. Gaomon and UGEE use the numbers of their parent companies.
QString withMaker(const QString &maker, const QString &name)
{
    for (const char *known : {"Wacom", "Huion", "Gaomon", "XP-Pen", "XPPen", "UGEE", "UGTABLET", "Xencelabs", "Veikk", "UC-Logic", "Waltop",
                              "Hanvon", "LetSketch", "OpenTabletDriver"})
        if (name.contains(QLatin1String(known), Qt::CaseInsensitive))
            return name;
    return maker.isEmpty() ? name : maker + " " + name;
}

QString makerOfFile(const QString &file)
{
    for (const auto &[prefix, maker] : {std::pair{"huion-", "Huion"}, {"gaomon-", "Gaomon"}, {"xp-pen-", "XP-Pen"}, {"ugee-", "UGEE"},
                                        {"xencelabs-", "Xencelabs"}, {"waltop-", "Waltop"}, {"letsketch-", "LetSketch"}})
        if (file.startsWith(QLatin1String(prefix)))
            return maker;
    return {};
}

/// The product name in libwacom's database. Many Huion tablets share one USB number and differ in their firmware name.
QString productName(const QString &id, const QString &device, const QString &firmware)
{
    const QDir folder(qEnvironmentVariable("CSP_BRIDGE_LIBWACOM", "/usr/share/libwacom"));
    const QString wanted = id.toLower().replace(':', '|');
    QString general;
    for (const QString &file : folder.entryList({"*.tablet"}, QDir::Files, QDir::Name)) {
        const QString content = text(folder.filePath(file));
        if (!content.contains(wanted, Qt::CaseInsensitive))
            continue;
        static const QRegularExpression name("^Name=(.+)$", QRegularExpression::MultilineOption);
        static const QRegularExpression matches("^DeviceMatch=(.+)$", QRegularExpression::MultilineOption);
        const QString title = withMaker(makerOfFile(file), name.match(content).captured(1).simplified());
        for (const QString &match : matches.match(content).captured(1).split(';', Qt::SkipEmptyParts)) {
            const QStringList parts = match.trimmed().split('|'); // bus|vendor|product|device name|firmware
            if (parts.size() < 3 || (parts[1] + '|' + parts[2]).toLower() != wanted)
                continue;
            const QString deviceName = parts.value(3), firmwareName = parts.value(4);
            if (deviceName.isEmpty() && firmwareName.isEmpty())
                general = title;
            else if ((deviceName.isEmpty() || deviceName == device) && (firmwareName.isEmpty() || firmware.startsWith(firmwareName)))
                return title;
        }
    }
    return general;
}

QString displayName(const QString &id, const QString &device, const QString &firmware)
{
    QString name = productName(id, device, firmware);
    if (!name.isEmpty())
        return name;
    name = device.isEmpty() ? QString("tablet") : device;
    for (const char *suffix : {" Pen", " Stylus", " stylus"})
        if (name.endsWith(QLatin1String(suffix)))
            name.chop(qstrlen(suffix));
    for (const Brand &entry : Brands)
        if (id.startsWith(QLatin1String(entry.vendor)))
            return withMaker(entry.name, name);
    return name;
}

} // namespace

QList<TabletDevice> connectedTablets()
{
    const QString root = qEnvironmentVariable("CSP_BRIDGE_SYSFS", "/sys");
    QList<TabletDevice> result;
    QSet<QString> pens;
    const QDir inputs(root + "/class/input");
    for (const QString &node : inputs.entryList({"event*"}, QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString device = inputs.filePath(node) + "/device/";
        const QString keys = text(device + "capabilities/key"), axes = text(device + "capabilities/abs");
        if (!has(keys, ToolPen))
            continue;
        TabletDevice tablet;
        tablet.id = text(device + "id/vendor") + ":" + text(device + "id/product");
        tablet.name = displayName(tablet.id, text(device + "name"), text(device + "uniq"));
        tablet.pen = true;
        tablet.pressure = has(axes, Pressure);
        tablet.tilt = has(axes, TiltX);
        tablet.eraser = has(keys, ToolRubber);
        tablet.screen = has(text(device + "properties"), DirectInput);
        pens.insert(tablet.id);
        if (!result.contains(tablet))
            result.append(tablet);
    }
    const QDir usb(root + "/bus/usb/devices");
    for (const QString &node : usb.entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name)) {
        const QString vendor = text(usb.filePath(node) + "/idVendor"), id = vendor + ":" + text(usb.filePath(node) + "/idProduct");
        if (vendor.isEmpty() || pens.contains(id))
            continue;
        for (const Brand &entry : Brands)
            if (entry.only && vendor == QLatin1String(entry.vendor)) {
                TabletDevice tablet;
                tablet.id = id;
                tablet.name = displayName(id, text(usb.filePath(node) + "/product"), {});
                result.append(tablet);
            }
    }
    return result;
}

QString describe(const TabletDevice &tablet)
{
    if (!tablet.pen)
        return tablet.name + "  ·  Linux has no pen for it. Switch the tablet on, update your system or install OpenTabletDriver.";
    QStringList features;
    if (tablet.screen)
        features += "pen display";
    features += tablet.pressure ? "pressure" : "no pressure";
    if (tablet.tilt)
        features += "tilt";
    if (tablet.eraser)
        features += "eraser";
    return tablet.name + "  ·  " + features.join(", ");
}

} // namespace bridge
