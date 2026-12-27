#include "tablet.h"

#include "common.h"
#include "pendriver.h"

#include <QFileInfo>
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

Tablet::Tablet() : pen(new Combo), screen(new Combo), warning(label("", "notice", true)), fixNote(label("", "sub", true))
{
    auto *page = column(this, 0, 15);
    auto *tools = card(page, "Pen mapping", "Choose the screen under the pen. This setting affects all KDE apps.", "tablet");
    pen->setMinimumWidth(170);
    connect(pen, &Combo::currentIndexChanged, this, &Tablet::showMapping);
    apply = button("Apply", [this] { applyMapping(); }, {.style = "primary"});
    tools->addLayout(row({pen, screen, apply, button("", [this] { refresh(); }, {"refresh", "icon", "Refresh devices"})}));
    warning->hide();
    tools->addWidget(warning);
    auto *actions = row({});
    if (!which("kcmshell6").isEmpty())
        for (const auto &[text, module] : {std::pair{"Display scaling", "kcm_kscreen"}, {"Tablet settings", "kcm_tablet"}})
            actions->addWidget(button(text, [module] { QProcess::startDetached("kcmshell6", {module}); }, {.icon = "external"}));
    fix = button("Enable pen fix", [this] { emit fixRequested(); }, {.icon = "pen"});
    fix->setAccessibleName("Pen fix");
    fix->hide();
    actions->addWidget(fix);
    actions->addStretch();
    tools->addLayout(actions);
    fixNote->hide();
    tools->addWidget(fixNote);

    auto *test = card(page, "Pressure test", "This pad tests Linux input. In Paint use File → Preferences → Tablet → Wintab.", "pen");
    auto *value = label("", "h");
    auto *pad = new Pad(value);
    test->addWidget(pad, 1);
    test->addLayout(row({value, Stretch(), button("Clear", [pad] { pad->reset(); })}));
    test->addWidget(label("If only Paint is offset, try “Use mouse mode in tablet driver settings” under Wintab.", "sub", true));
    page->setStretch(1, 1);
}

void Tablet::refreshFix()
{
    const QString current = pendriver::runner();
    const bool active = !current.isEmpty();
    const bool upgrade = active && QFileInfo(current).path() != pendriver::destination() + "/bin";
    const QString reason = active ? QString() : pendriver::unavailable();
    fixNote->setText(reason.isEmpty() ? "" : "Pen fix unavailable. " + reason);
    fixNote->setVisible(!reason.isEmpty());
    fix->setVisible(reason.isEmpty());
    fix->setEnabled(!active || upgrade);
    setIconText(fix, upgrade ? "Update pen fix" : active ? "Pen fix active" : "Enable pen fix");
}

void Tablet::showMapping()
{
    if (pen->currentData().isValid())
        screen->setCurrentIndex(std::max(0, screen->findData(pen->currentData().value<kde::Pen>().output)));
}

void Tablet::refresh()
{
    refreshFix();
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
    apply->setEnabled(pen->count());
    if (!pen->count())
        pen->addItem("No KDE pen detected");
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
