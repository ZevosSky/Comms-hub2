/**
 * @file PassphraseBox.h
 * @brief Asks for the passphrase: to set, change or remove it, and at the start to open the apps.
 *
 * It stays open while somebody else tries what was typed. That one then says succeed() or refuse(). What was typed stays in the field:
 * with "Show what I type" one sees that Caps Lock was on, or another keyboard layout.
 */
#pragma once

#include "boxes/Box.h"
#include "ui/HubUi.h"

class QGridLayout;

namespace hub
{

class Label;
class SwitchRow;

class PassphraseBox final : public Box
{
    Q_OBJECT

public:
    static constexpr int Shortest = 8;                      ///< Of a new one, in characters.

    /** `reason`: a sentence before the others, for a box that nobody has asked for. `isLastTime`: Unlock, and there is no encryption after it. */
    PassphraseBox(PassphraseStep step, QWidget* parent, const QString& reason = {}, bool isLastTime = false);

    void succeed();                                         ///< Closes it. The answer is that of the last button.
    void refuse(const QString& why);                        ///< One sentence. Now the user can go on typing.

    void done(int answer) override;

signals:
    /** `now` opens it today, `next` from now on. What the step does not ask for is empty. */
    void entered(const QString& now, const QString& next);
    void forgotten();                                       ///< Only at the start. The box stays.

private:
    QLineEdit* addField(QGridLayout& form, const QString& label, const QString& name);
    void refresh();
    void setWaiting(bool waiting);
    void say(const QString& text, bool isProblem);
    int go() const { return int(buttons().size()) - 1; }

    const PassphraseStep m_step;
    QWidget* m_fields;                                      // Children, like everything in a box.
    QLineEdit* m_now = nullptr;
    QLineEdit* m_next = nullptr;
    QLineEdit* m_again = nullptr;
    Label* m_message;
    bool m_isWaiting = false;
};

} // namespace hub
