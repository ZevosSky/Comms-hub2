/**
 * @file Prompts.cpp
 * @brief QMessageBox without exec().
 */
#include "app/Prompts.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QEvent>
#include <QLabel>
#include <QPushButton>

namespace hub
{

namespace
{

constexpr int MaxOpen = 6;
constexpr int HoldMs = 500;

/**
 * Drops clicks and keys while a box has only just appeared or come to the front. A page decides when it asks, so it could
 * put the box under the second click of a double-click, or in the way of somebody typing.
 */
class InputHold : public QObject
{
public:
    explicit InputHold(QMessageBox& box) : QObject(&box)
    {
        m_since.start();
        box.installEventFilter(this);
        for (QWidget* child : box.findChildren<QWidget*>()) { child->installEventFilter(this); }
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        switch (event->type())
        {
        case QEvent::Show:
        case QEvent::WindowActivate:
            if (watched == parent()) { m_since.restart(); }
            return false;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
        case QEvent::Shortcut:
            return m_since.elapsed() < HoldMs;
        default:
            return false;
        }
    }

private:
    QElapsedTimer m_since;
};

} // namespace

Prompts::~Prompts()
{
    discardAll();
}

int Prompts::openCount() const
{
    int count = 0;
    for (const Open& open : m_open) { count += open.box ? 1 : 0; }
    return count;
}

QPointer<QMessageBox> Prompts::ask(QWidget* parent, const Question& question, QObject* context,
                                   std::function<void(const Answer&)> done)
{
    m_open.removeIf([](const Open& open) { return open.box.isNull(); });
    if (m_open.size() >= MaxOpen)
    {
        done({ question.safeButton, false });
        return {};
    }

    auto* box = new QMessageBox(parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    // Some desktops draw such boxes themselves, and then none of the rules below would hold.
    box->setOption(QMessageBox::Option::DontUseNativeDialog);
    box->setIcon(question.icon);
    box->setWindowTitle(question.title);
    box->setText(question.text);
    box->setInformativeText(question.detail);
    QList<QAbstractButton*> buttons;
    for (const QString& label : question.buttons)
    {
        QPushButton* button = box->addButton(label, QMessageBox::ActionRole);
        button->setAutoDefault(false);
        buttons.append(button);
    }
    if (question.safeButton >= 0 && question.safeButton < buttons.size())
    {
        box->setDefaultButton(static_cast<QPushButton*>(buttons.at(question.safeButton)));
        box->setEscapeButton(buttons.at(question.safeButton));
    }
    if (!question.checkbox.isEmpty())
    {
        auto* check = new QCheckBox(question.checkbox, box);
        check->setChecked(question.checked);
        box->setCheckBox(check);
    }
    // App names and addresses come from outside. The box would otherwise guess that a text with tags is rich text.
    for (QLabel* label : box->findChildren<QLabel*>()) { label->setTextFormat(Qt::PlainText); }

    // destroyed() covers a box that goes down with its parent window: the question is then answered safely, not lost.
    const auto pending = std::make_shared<Done>(std::move(done));
    const auto finish = [pending](const Answer& answer)
    {
        if (const auto run = std::exchange(*pending, nullptr)) { run(answer); }
    };
    QObject* receiver = context ? context : this;
    connect(box, &QMessageBox::finished, receiver, [box, buttons, finish, safe = question.safeButton]()
    {
        const int clicked = static_cast<int>(buttons.indexOf(box->clickedButton()));
        finish({ clicked < 0 ? safe : clicked, box->checkBox() && box->checkBox()->isChecked() });
    });
    connect(box, &QObject::destroyed, receiver, [finish, safe = question.safeButton]() { finish({ safe, false }); });

    m_open.append({ box, pending });
    if (parent) { box->setWindowModality(Qt::WindowModal); }
    new InputHold(*box); // Its child.
    // Brought to the top, but the keyboard is not taken from another program the user may be typing in.
    box->show();
    box->raise();
    return box;
}

void Prompts::discardAll()
{
    const QList<Open> all = std::exchange(m_open, {});
    for (const Open& open : all)
    {
        *open.done = nullptr; // First, because the box answers when it is destroyed.
        delete open.box.data();
    }
}

} // namespace hub
