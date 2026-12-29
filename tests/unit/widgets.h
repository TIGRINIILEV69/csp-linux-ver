// For tests with windows: no real desktop, access to widgets and answers to modal dialogues.
#pragma once

#include "support.h"

#include <QApplication>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTimer>

namespace test {

/// Call before QApplication exists. A theme of the desktop could change the widgets.
/// Qt keeps its own settings, such as the last folder of a file dialogue, in a home that outlives the single tests.
inline void hideDesktop(const Sandbox &session)
{
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, session.path("config"));
    for (const char *name : {"QT_QPA_PLATFORMTHEME", "QT_STYLE_OVERRIDE", "QT_SCALE_FACTOR", "XDG_CURRENT_DESKTOP"})
        qunsetenv(name);
    qputenv("QT_QPA_PLATFORM", "offscreen");
}

/// A button by its text or accessible name.
inline QPushButton *findButton(const QWidget &parent, const QString &text)
{
    for (auto *button : parent.findChildren<QPushButton *>())
        if (button->text().trimmed() == text || button->accessibleName() == text)
            return button;
    qWarning("There is no button \"%s\".", qUtf8Printable(text));
    return nullptr;
}

/// Text of the first label with this style name.
inline QString labelText(const QWidget &parent, const QString &style)
{
    const auto *label = parent.findChild<QLabel *>(style);
    return label ? label->text() : "no label";
}

using Answer = std::function<void(QDialog *)>;

inline Answer press(QMessageBox::StandardButton which)
{
    return [which](QDialog *dialog) {
        const auto *box = qobject_cast<QMessageBox *>(dialog);
        QAbstractButton *button = box ? box->button(which) : nullptr;
        button ? button->click() : dialog->reject();
    };
}
/// Return, which a user can press by accident.
inline Answer pressReturn()
{
    return [](QDialog *dialog) { QTest::keyClick(dialog, Qt::Key_Return); };
}
inline Answer chooseFile(const QString &path)
{
    return [path](QDialog *dialog) {
        if (auto *name = dialog->findChild<QLineEdit *>("fileNameEdit")) // As if typed. The list can still be loading.
            name->setText(path);
        QMetaObject::invokeMethod(dialog, "accept");
    };
}
inline Answer chooseItem(const QString &text)
{
    return [text](QDialog *dialog) {
        if (auto *input = qobject_cast<QInputDialog *>(dialog))
            input->setTextValue(text);
        dialog->accept();
    };
}
inline Answer cancel()
{
    return [](QDialog *dialog) { dialog->reject(); };
}

/// Answers the next modal dialogues in order. Any further one is closed, so that no test can hang.
class Answers : public QObject {
public:
    explicit Answers(const QList<Answer> &answers) : answers(answers)
    {
        connect(&timer, &QTimer::timeout, this, [this] { look(); });
        timer.start(2);
    }
    /// Title and text of each dialogue so far.
    QStringList seen;

private:
    void look()
    {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog)
            return;
        if (dialog == last) { // It can stay for a moment after its answer.
            if (since.elapsed() > 3000)
                dialog->reject();
            return;
        }
        last = dialog;
        since.start();
        connect(dialog, &QObject::destroyed, this, [this] { last = nullptr; });
        const auto *box = qobject_cast<QMessageBox *>(dialog);
        seen += dialog->windowTitle() + (box ? ": " + box->text() : QString());
        (answers.isEmpty() ? cancel() : answers.takeFirst())(dialog);
    }

    QList<Answer> answers;
    QTimer timer;
    QObject *last = nullptr;
    QElapsedTimer since;
};

} // namespace test
