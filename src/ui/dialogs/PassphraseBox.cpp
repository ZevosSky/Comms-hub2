/**
 * @file PassphraseBox.cpp
 * @brief See PassphraseBox.h.
 */
#include "ui/dialogs/PassphraseBox.h"

#include "boxes/PlainText.h"
#include "ui/Theme.h"
#include "ui/controls/Rows.h"
#include "ui/controls/Text.h"

#include <QBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QPushButton>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int Forgotten = 1;                                // The button between the other two.

struct Texts
{
    QString text;
    QString detail;
    QStringList buttons;
    QString meanwhile;
};

Texts textsOf(PassphraseStep step, bool isLastTime = false)
{
    switch (step)
    {
    case PassphraseStep::Set:
        return { u"Set a passphrase"_s, u"Comms Hub asks for it at every start. No app loads and no alert arrives until you have typed it. "
                                         "Nobody can recover it: if you forget it, you sign in to every app again."_s,
                 { u"Cancel"_s, u"Set passphrase"_s }, u"Setting it…"_s };
    case PassphraseStep::Change:
        return { u"Change the passphrase"_s, u"Comms Hub asks for the new one from the next start on. Nobody can recover it."_s,
                 { u"Cancel"_s, u"Change"_s }, u"Changing it…"_s };
    case PassphraseStep::Remove:
        return { u"Open without a passphrase"_s, u"This computer keeps the key again, and your apps load at the start without a question."_s,
                 { u"Cancel"_s, u"Remove passphrase"_s }, u"Removing it…"_s };
    case PassphraseStep::Unlock:
        return { u"Unlock Comms Hub"_s,
                 isLastTime ? u"Type it a last time. Comms Hub then decrypts your sign-ins and opens your apps."_s : u"Your apps open once you have typed your passphrase."_s,
                 { u"Quit"_s, u"Forgotten?"_s, u"Unlock"_s }, u"Opening…"_s };
    }
    return {};
}

/** A copied line brings its end along, and nobody would see it. */
QString typedIn(const QLineEdit* field)
{
    QString text = field ? field->text() : QString();
    text.removeIf([](QChar letter) { return letter.category() == QChar::Other_Control; });
    return text;
}

qsizetype length(const QString& text) { return text.toUcs4().size(); }

/** Qt takes the hints away with the dots. Without them a keyboard on the screen would remember what is typed, and suggest it. */
void setReadable(QLineEdit& field, bool isReadable)
{
    field.setEchoMode(isReadable ? QLineEdit::Normal : QLineEdit::Password);
    field.setInputMethodHints(field.inputMethodHints() | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase);
}

} // namespace

PassphraseBox::PassphraseBox(PassphraseStep step, QWidget* parent, const QString& reason, bool isLastTime)
    : Box(u"Comms Hub"_s, textsOf(step).text, (reason + u' ' + textsOf(step, isLastTime).detail).trimmed(), textsOf(step).buttons, parent),
      m_step(step), m_fields(new QWidget(this)), m_message(new Label(Text::Small, &Colours::quiet, m_fields))
{
    setObjectName(u"passphraseBox"_s);
    auto* form = new QGridLayout(m_fields);
    form->setContentsMargins(Reach, 14, Reach - Ring, 0);
    form->setVerticalSpacing(8);
    form->setHorizontalSpacing(12);
    form->setColumnStretch(1, 1);
    form->setColumnMinimumWidth(0, em(6));
    const bool isChange = step == PassphraseStep::Change;
    if (step != PassphraseStep::Set) { m_now = addField(*form, isChange ? u"Old"_s : u"Passphrase"_s, isChange ? u"Old passphrase"_s : u"Passphrase"_s); }
    if (step == PassphraseStep::Set || isChange)
    {
        m_next = addField(*form, isChange ? u"New"_s : u"Passphrase"_s, u"New passphrase"_s);
        m_again = addField(*form, u"Once more"_s, u"New passphrase once more"_s);
    }
    // Its line is there from the start, or the box would jump at the first word.
    m_message->setMinimumHeight(theme::current().line(Text::Small));
    m_message->setContentsMargins(Ring, 0, 0, 0);
    form->addWidget(m_message, form->rowCount(), 1);
    body().addWidget(m_fields);

    // Whoever types in another alphabet may need an input method, and that works only in a field that shows its text.
    auto* readable = new SwitchRow(u"Show what I type"_s, false, this);
    connect(readable, &QCheckBox::toggled, this, [this](bool on)
    {
        for (QLineEdit* field : { m_now, m_next, m_again }) { if (field) { setReadable(*field, on); } }
    });
    setCheckBox(readable);

    QWidget* before = nullptr;
    for (QWidget* field : { static_cast<QWidget*>(m_now), static_cast<QWidget*>(m_next), static_cast<QWidget*>(m_again), static_cast<QWidget*>(readable),
                            static_cast<QWidget*>(buttons().constFirst()) })
    {
        if (before && field) { setTabOrder(before, field); }
        if (field) { before = field; }
    }
    for (QPushButton* button : buttons()) { button->setAutoDefault(false); }
    setDefault(go());
    (m_now ? m_now : m_next)->setFocus(Qt::OtherFocusReason);
    refresh();
}

QLineEdit* PassphraseBox::addField(QGridLayout& form, const QString& label, const QString& name)
{
    auto* field = new QLineEdit(m_fields);
    field->setAccessibleName(name);
    setReadable(*field, false);
    connect(field, &QLineEdit::textChanged, this, &PassphraseBox::refresh);
    const int row = form.count() == 0 ? 0 : form.rowCount();
    form.addWidget(new PlainText(label, QPalette::WindowText, m_fields), row, 0, Qt::AlignVCenter);
    form.addWidget(field, row, 1);
    return field;
}

void PassphraseBox::say(const QString& text, bool isProblem)
{
    m_message->setColour(isProblem ? &Colours::bad : &Colours::quiet);
    m_message->setPlain(text);
}

void PassphraseBox::refresh()
{
    const QString next = typedIn(m_next);
    const QString again = typedIn(m_again);
    const bool isLong = length(next) >= Shortest;
    const bool isComplete = (!m_now || !typedIn(m_now).isEmpty()) && (!m_next || (isLong && next == again));
    buttons().at(go())->setEnabled(isComplete && !m_isWaiting);
    if (!m_next || isComplete) { say({}, false); }
    else if (!isLong) { say(u"At least %1 characters."_s.arg(Shortest), false); }
    else { say(next.startsWith(again) ? QString() : u"The two are not the same."_s, true); }
    // What is below the fields belongs to the last one, for whoever does not see it.
    if (QLineEdit* const last = m_again ? m_again : m_now) { last->setAccessibleDescription(m_message->text()); }
}

void PassphraseBox::setWaiting(bool waiting)
{
    m_isWaiting = waiting;
    m_fields->setEnabled(!waiting);
    // "Quit" works at any time. But what is being written now is not taken back by a "Cancel".
    if (m_step != PassphraseStep::Unlock) { buttons().constFirst()->setEnabled(!waiting); }
    else { buttons().at(Forgotten)->setEnabled(!waiting); }
    refresh();
}

void PassphraseBox::succeed()
{
    m_isWaiting = false;
    Box::done(go());
}

void PassphraseBox::refuse(const QString& why)
{
    setWaiting(false);
    say(why, true);
    QLineEdit* const field = m_now ? m_now : m_next;
    field->setAccessibleDescription(why);
    field->setFocus(Qt::OtherFocusReason);
    field->selectAll();
    theme::announce(this, why, true);
}

void PassphraseBox::done(int answer)
{
    if (m_isWaiting && (answer != 0 || m_step != PassphraseStep::Unlock)) { return; }
    if (answer != go())
    {
        if (answer == Forgotten) { emit forgotten(); }
        else { Box::done(answer); }
        return;
    }
    if (!buttons().at(go())->isEnabled()) { return; }
    const QString now = typedIn(m_now);
    const QString next = typedIn(m_next);
    setWaiting(true);
    say(textsOf(m_step).meanwhile, false);
    emit entered(now, next);
}

} // namespace hub
