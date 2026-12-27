// Tablet page: a pressure test, KDE screen mapping and the pen fix.
#pragma once

#include "design.h"
#include "kde.h"

#include <QPixmap>
#include <QPoint>

#include <optional>

namespace bridge {

struct Display {
    QString name, model;
    QPoint origin;
    double ratio;
};
struct ScreenChoices {
    QList<std::pair<QString, QString>> items; // title and name
    QString warning;
};
ScreenChoices screenChoices(const QList<Display> &screens, const kde::Displays &displays);

/// A drawing area. Strokes go into a picture, so a long test does not slow down the next one.
class Pad : public QWidget {
    Q_OBJECT
public:
    explicit Pad(QLabel *value);
    void reset();
    void draw(QPointF from, QPointF to, double pressure);
    const QPixmap &picture() const { return ink; }

protected:
    void tabletEvent(QTabletEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QLabel *value;
    QPixmap ink;
    std::optional<QPointF> last;
    double low = 1, high = 0;
};

class Tablet : public QWidget {
    Q_OBJECT
public:
    Tablet();
    void refresh();
    /// Only the state of the pen fix.
    void refreshFix();

signals:
    void fixRequested();

private:
    void showMapping();
    void applyMapping();

    Combo *pen, *screen;
    QPushButton *apply, *fix;
    QLabel *warning, *fixNote;
};

} // namespace bridge
