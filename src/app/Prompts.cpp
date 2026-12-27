/**
 * @file Prompts.cpp
 * @brief A Box without exec().
 */
#include "app/Prompts.h"

#include "engine/common/InputHold.h"
#include "ui/controls/Rows.h"

#include <QPushButton>

namespace hub
{

namespace
{

constexpr int MaxOpen = 6;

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

QPointer<Box> Prompts::ask(QWidget* parent, const Question& question, QObject* context, std::function<void(const Answer&)> done)
{
    m_open.removeIf([](const Open& open) { return open.box.isNull(); });
    if (m_open.size() >= MaxOpen && !question.byUser)
    {
        done({ question.safeButton, false });
        return {};
    }

    auto* box = new Box(question.title, question.text, question.detail, question.buttons, parent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setSafe(question.safeButton);
    for (QPushButton* button : box->buttons()) { button->setAutoDefault(false); } // Enter is the safe answer wherever the focus is.
    if (question.warning) { box->setWarning(); }
    if (!question.checkbox.isEmpty())
    {
        auto* check = new SwitchRow(question.checkbox, false, box);
        check->setOn(question.checked);
        box->setCheckBox(check);
    }

    // destroyed() covers a box that goes down with its parent window: the question is then answered safely, not lost.
    const auto pending = std::make_shared<Done>(std::move(done));
    const auto finish = [pending](const Answer& answer)
    {
        if (const auto run = std::exchange(*pending, nullptr)) { run(answer); }
    };
    QObject* receiver = context ? context : this;
    connect(box, &Box::finished, receiver, [box, finish](int button) { finish({ button, box->checkBox() && box->checkBox()->isChecked() }); });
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
