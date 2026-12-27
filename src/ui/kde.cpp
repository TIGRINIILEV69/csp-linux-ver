#include "kde.h"

#include "common.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScreen>

namespace bridge::kde {

namespace {

constexpr char Devices[] = "/org/kde/KWin/InputDevice";
constexpr char Device[] = "org.kde.KWin.InputDevice";
constexpr char Properties[] = "org.freedesktop.DBus.Properties";

QDBusMessage call(const QString &path, const char *interface, const char *method, const QVariantList &arguments = {})
{
    QDBusMessage message = QDBusMessage::createMethodCall("org.kde.KWin", path, interface, method);
    message.setArguments(arguments);
    message.setAutoStartService(false);
    return QDBusConnection::sessionBus().call(message, QDBus::Block, 3000);
}

bool isWayland()
{
    return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
}

} // namespace

Displays parseDisplays(const QByteArray &json)
{
    Displays result;
    QHash<int, QString> names;
    const QJsonArray outputs = QJsonDocument::fromJson(json).object()["outputs"].toArray();
    for (const QJsonValue &output : outputs)
        if (output["enabled"].toBool() && output["scale"].toDouble() > 0) {
            names[output["id"].toInt()] = output["name"].toString();
            result.scales[output["name"].toString()] = output["scale"].toDouble();
        }
    for (const QJsonValue &output : outputs) {
        const int source = output["replicationSource"].toInt();
        if (source && names.contains(source) && names.contains(output["id"].toInt()))
            result.mirrors[output["name"].toString()] = names[source];
    }
    return result;
}

Displays displays()
{
    if (!isWayland() || which("kscreen-doctor").isEmpty())
        return {};
    try {
        return parseDisplays(command({"kscreen-doctor", "-j"}, {.folder = {}, .seconds = 3}).toUtf8());
    } catch (const Error &) {
        return {};
    }
}

QList<Pen> pens()
{
    QList<Pen> result;
    if (!isWayland())
        return result;
    static const QRegularExpression node("<node name=\"(event\\d+)\"");
    const QString tree = call(Devices, "org.freedesktop.DBus.Introspectable", "Introspect").arguments().value(0).toString();
    for (const auto &match : node.globalMatch(tree)) {
        const QString path = QString(Devices) + "/" + match.captured(1);
        const QDBusMessage answer = call(path, Properties, "GetAll", {QString(Device)});
        if (answer.type() != QDBusMessage::ReplyMessage)
            continue;
        const QVariantMap device = qdbus_cast<QVariantMap>(answer.arguments().value(0));
        if (device["tabletTool"].toBool() && !device["name"].toString().isEmpty())
            result.append({device["name"].toString(), path, device["outputName"].toString()});
    }
    return result;
}

void mapPen(const Pen &pen, const QString &output)
{
    const QList<Pen> current = pens();
    if (std::none_of(current.begin(), current.end(), [&](const Pen &p) { return p.name == pen.name && p.path == pen.path; }))
        throw Error("The pen changed. Refresh the tablet list.");
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (!output.isEmpty() && std::none_of(screens.begin(), screens.end(), [&](const QScreen *s) { return s->name() == output; }))
        throw Error("The screen disconnected. Refresh the tablet list.");
    call(pen.path, Properties, "Set", {QString(Device), "outputName", QVariant::fromValue(QDBusVariant(output))});
    if (!pens().contains(Pen{pen.name, pen.path, output}))
        throw Error("KDE did not apply that mapping. Open Tablet settings.");
}

} // namespace bridge::kde
