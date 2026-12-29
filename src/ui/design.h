// Colours, icons and small widgets shared by the pages.
#pragma once

#include <QBoxLayout>
#include <QComboBox>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSvgRenderer>

#include <functional>
#include <initializer_list>
#include <variant>

namespace bridge {

extern const char Style[];

/// One of the built-in line icons, or "mark" for the logo.
QIcon icon(const QString &name, const QString &color = "#3e4051", int size = 22);

QLabel *label(const QString &text, const char *style = "sub", bool wrap = false);

struct ButtonLook {
    QString icon = {};
    const char *style = "";
    QString tip = {};
};
QPushButton *button(const QString &text, std::function<void()> action, const ButtonLook &look = {});
/// Sets the text of a button that has an icon.
void setIconText(QPushButton *button, const QString &text);

QVBoxLayout *column(QWidget *parent = nullptr, int margin = 0, int gap = 12);

/// A widget, a layout or free space.
struct Stretch {};
using Item = std::variant<QWidget *, QLayout *, Stretch>;
QHBoxLayout *row(std::initializer_list<Item> items, int gap = 10);

/// Adds a white panel with a title and returns its layout.
QVBoxLayout *card(QBoxLayout *parent, const QString &title, const QString &caption, const QString &symbol);

/// Puts a page into a view that scrolls if the window is too small for it.
QWidget *scrolled(QWidget *page);

/// A combo box with an arrow that suits the style sheet.
class Combo : public QComboBox {
    Q_OBJECT
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent *event) override;
};

/// The landscape on the Home page.
class Banner : public QWidget {
    Q_OBJECT
public:
    Banner();
    /// Where to draw a picture so that it fills an area without being stretched.
    static QRectF placement(const QSizeF &picture, const QSizeF &area);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QSvgRenderer art;
};

/// Asks a question whose default answer is No.
bool confirm(QWidget *parent, const QString &title, const QString &text);
/// Shows an error. A command for the terminal in it can be copied.
/// Returns whether the user chose the way out instead of OK, if there is one.
bool showProblem(QWidget *parent, const QString &text, const QString &wayOut = {});
/// Runs something and shows its error, if any. Returns whether it worked.
bool attempt(QWidget *parent, const std::function<void()> &work);

} // namespace bridge
