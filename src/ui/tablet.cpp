#include "tablet.h"

#include "common.h"
#include "tablets.h"

#include <QGuiApplication>
#include <QPainter>
#include <QProcess>
#include <QScreen>
#include <QTabletEvent>

namespace bridge {

namespace {

QString percent(double value)
{
    return QString::number(qRound(100 * value)) + "%";
}

} // namespace

QList<std::pair<QString, QStringList>> settingsPages()
{
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper();
    if (desktop.contains("KDE") && !which("kcmshell6").isEmpty())
        return {{"Tablet settings", {"kcmshell6", "kcm_tablet"}}, {"Display scaling", {"kcmshell6", "kcm_kscreen"}}};
    if (desktop.contains("GNOME") && !which("gnome-control-center").isEmpty())
        return {{"Tablet settings", {"gnome-control-center", "wacom"}}, {"Display scaling", {"gnome-control-center", "display"}}};
    if (desktop.contains("CINNAMON") && !which("cinnamon-settings").isEmpty())
        return {{"Tablet settings", {"cinnamon-settings", "wacom"}}, {"Display scaling", {"cinnamon-settings", "display"}}};
    return {};
}

ScreenChoices screenChoices(const QList<Display> &screens, const kde::Displays &displays)
{
    ScreenChoices result;
    QList<std::pair<const Display *, double>> seen;
    for (const Display &display : screens) {
        const double scale = displays.scales.value(display.name, display.ratio);
        const QString model = display.model.trimmed();
        QString title = display.name + "  ·  " + percent(scale);
        if (!model.isEmpty() && model != display.name)
            title += "  ·  " + model.left(20);
        result.items.append({title, display.name});
        for (const auto &[other, otherScale] : seen)
            if (other->origin == display.origin && otherScale != scale)
                result.warning = QString("%1 (%2) and %3 (%4) overlap at different scales. This can offset strokes. "
                                         "Use matching scales when mirroring or separate the screens.")
                                     .arg(other->name, percent(otherScale), display.name, percent(scale));
        seen.append({&display, scale});
    }
    if (!result.warning.isEmpty())
        return result;
    QStringList hints;
    for (const auto &[copy, source] : displays.mirrors.asKeyValueRange())
        if (std::any_of(screens.begin(), screens.end(), [&](const Display &d) { return d.name == source; }))
            hints += QString("%1 mirrors %2. Choose %2 for the pen on either display.").arg(copy, source);
    hints.sort();
    result.warning = hints.join(' ');
    return result;
}

Pad::Pad(QLabel *value) : value(value)
{
    setMinimumHeight(155);
    setCursor(Qt::CrossCursor);
    reset();
}

void Pad::reset()
{
    ink = {};
    last.reset();
    low = 1;
    high = 0;
    value->setText("Waiting for a pen");
    update();
}

void Pad::tabletEvent(QTabletEvent *event)
{
    event->accept();
    const double pressure = event->pressure();
    if (event->type() == QEvent::TabletRelease) {
        last.reset();
        if (!ink.isNull())
            value->setText("Pressure range   " + percent(low) + " – " + percent(high));
        return;
    }
    if (pressure <= 0)
        return;
    const QPointF position = event->position();
    low = std::min(low, pressure);
    high = std::max(high, pressure);
    draw(last.value_or(position), position, pressure);
    last = position;
    value->setText("Pen pressure   " + percent(pressure));
    update();
}

void Pad::draw(QPointF from, QPointF to, double pressure)
{
    const double ratio = devicePixelRatioF();
    const QSize pixels = size() * ratio;
    if (ink.size() != pixels) {
        QPixmap fresh(pixels);
        fresh.setDevicePixelRatio(ratio);
        fresh.fill(Qt::transparent);
        if (!ink.isNull())
            QPainter(&fresh).drawPixmap(0, 0, ink);
        ink = fresh;
    }
    QPainter painter(&ink);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#414365"), 1 + 18 * pressure, Qt::SolidLine, Qt::RoundCap));
    if (from == to)
        painter.drawPoint(to); // A line without a length is invisible.
    else
        painter.drawLine(from, to);
}

void Pad::mousePressEvent(QMouseEvent *)
{
    value->setText("Mouse input  ·  no pressure");
}

void Pad::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor("#f6f5f2"));
    painter.setPen(QColor("#dad8d4"));
    for (int x = 10; x < width(); x += 18)
        for (int y = 10; y < height(); y += 18)
            painter.drawPoint(x, y);
    if (!ink.isNull()) {
        painter.drawPixmap(0, 0, ink);
    } else {
        painter.setPen(QColor("#777583"));
        painter.drawText(rect(), Qt::AlignCenter, "Draw lightly, then press harder");
    }
}

Tablet::Tablet() : devices(label("", "", true)), mapping(new QWidget), pen(new Combo), screen(new Combo),
                   warning(label("", "notice", true)), support(label("", "sub", true))
{
    auto *page = column(this, 0, 15);
    auto *tools = card(page, "Your tablet", "Tablets that Linux reports. Paint uses the same input.", "tablet");
    devices->setAccessibleName("Connected tablets");
    auto *found = row({devices, button("", [this] { refresh(); }, {"refresh", "icon", "Refresh devices"})});
    found->setStretch(0, 1);
    tools->addLayout(found);

    // KDE lets other programs choose the screen. Elsewhere its settings do that.
    auto *choice = column(mapping, 0, 8);
    choice->addWidget(label("Screen under the pen. This setting affects all KDE apps."));
    pen->setMinimumWidth(170);
    connect(pen, &Combo::currentIndexChanged, this, &Tablet::showMapping);
    apply = button("Apply", [this] { applyMapping(); });
    choice->addLayout(row({pen, screen, apply, Stretch()}));
    tools->addWidget(mapping);
    warning->hide();
    tools->addWidget(warning);

    support->setAccessibleName("Pen support");
    support->setTextInteractionFlags(Qt::TextSelectableByMouse); // It can have a command for the terminal.
    tools->addWidget(support);
    auto *actions = row({});
    for (const auto &[text, command] : settingsPages())
        actions->addWidget(button(text, [command] { QProcess::startDetached(command.first(), command.mid(1)); }, {.icon = "external"}));
    actions->addStretch();
    tools->addLayout(actions);

    auto *test = card(page, "Pressure test", "This pad tests Linux input. In Paint use File → Preferences → Tablet → Wintab.", "pen");
    auto *value = label("", "h");
    auto *pad = new Pad(value);
    test->addWidget(pad, 1);
    test->addLayout(row({value, Stretch(), button("Clear", [pad] { pad->reset(); })}));
    test->addWidget(label("If only Paint is offset, try “Use mouse mode in tablet driver settings” under Wintab.", "sub", true));
    page->setStretch(1, 1);
}

void Tablet::showSupport(const QString &text)
{
    support->setText(text);
}

void Tablet::showMapping()
{
    if (pen->currentData().isValid())
        screen->setCurrentIndex(std::max(0, screen->findData(pen->currentData().value<kde::Pen>().output)));
}

void Tablet::refresh()
{
    QStringList lines;
    for (const TabletDevice &tablet : connectedTablets())
        lines += describe(tablet);
    devices->setText(lines.isEmpty() ? "No tablet found. Connect it and choose Refresh. Bluetooth tablets must be paired first." : lines.join('\n'));
    pen->clear();
    screen->clear();
    screen->addItem("Automatic", "");
    QList<Display> screens;
    for (const QScreen *s : QGuiApplication::screens())
        screens.append({s->name(), s->model(), s->geometry().topLeft(), s->devicePixelRatio()});
    const ScreenChoices choices = screenChoices(screens, kde::displays());
    warning->setText(choices.warning);
    warning->setVisible(!choices.warning.isEmpty());
    for (const auto &[title, name] : choices.items)
        screen->addItem(title, name);
    for (const kde::Pen &found : kde::pens())
        pen->addItem(found.name, QVariant::fromValue(found));
    mapping->setVisible(pen->count());
    showMapping();
}

void Tablet::applyMapping()
{
    const kde::Pen chosen = pen->currentData().value<kde::Pen>();
    const QString output = screen->currentData().toString();
    const auto name = [](const QString &text) { return text.isEmpty() ? QString("Automatic") : text; };
    if (output != chosen.output
        && confirm(this, "Change pen mapping?", QString("Map %1 to %2 in KDE? To undo, select %3 again.").arg(chosen.name, name(output), name(chosen.output)))) {
        attempt(this, [&] { kde::mapPen(chosen, output); });
        refresh();
    }
}

} // namespace bridge
