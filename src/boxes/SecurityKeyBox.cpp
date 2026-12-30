/**
 * @file SecurityKeyBox.cpp
 * @brief See SecurityKeyBox.h.
 */
#include "boxes/SecurityKeyBox.h"

#include <QApplication>
#include <QGridLayout>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>

#include <algorithm>
#include <chrono>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace hub
{

namespace
{

constexpr int Go = 1;                                       // The second button.
constexpr int MaxNameLength = 200;
constexpr int MaxPinLength = 63;                            // Of bytes, in the standard for these keys.

} // namespace

SecurityKeyBox::SecurityKeyBox(const QString& serviceName, const QString& site, QWidget* parent)
    : Box(u"Security key - %1"_s.arg(serviceName), {}, {}, { u"Cancel"_s, u"Continue"_s }, parent),
      m_site(site), m_fields(new QWidget(this)), m_pin(new QLineEdit(m_fields)), m_repeated(new QLineEdit(m_fields)),
      m_repeatedLabel(new PlainText(u"Repeat"_s, QPalette::WindowText, m_fields)), m_accounts(new QListWidget(this)),
      m_late(new QTimer(this))
{
    setObjectName(u"securityKeyBox"_s);
    setWindowModality(Qt::WindowModal);

    auto* form = new QGridLayout(m_fields);
    form->setContentsMargins(Reach, 14, Reach - Ring, 0);
    form->setVerticalSpacing(8);
    form->setHorizontalSpacing(12);
    form->setColumnStretch(1, 1);
    form->setColumnMinimumWidth(0, em(6));
    form->addWidget(new PlainText(u"PIN"_s, QPalette::WindowText, m_fields), 0, 0, Qt::AlignVCenter);
    form->addWidget(m_pin, 0, 1);
    form->addWidget(m_repeatedLabel, 1, 0, Qt::AlignVCenter);
    form->addWidget(m_repeated, 1, 1);
    m_pin->setAccessibleName(u"PIN"_s);
    m_repeated->setAccessibleName(u"Repeat the PIN"_s);
    for (QLineEdit* field : { m_pin, m_repeated })
    {
        field->setEchoMode(QLineEdit::Password);
        field->setMaxLength(MaxPinLength);
        connect(field, &QLineEdit::textChanged, this, &SecurityKeyBox::refresh);
    }
    body().addWidget(m_fields);

    m_accounts->setFrameShape(QFrame::NoFrame);
    m_accounts->setTextElideMode(Qt::ElideRight);
    m_accounts->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_accounts->setFixedHeight(em(9));
    m_accounts->setAccessibleName(u"Accounts on the key"_s);
    connect(m_accounts, &QListWidget::itemSelectionChanged, this, &SecurityKeyBox::refresh);
    m_aboveAccounts = new QSpacerItem(0, 0, QSizePolicy::Minimum, QSizePolicy::Fixed);
    body().addSpacerItem(m_aboveAccounts);
    body().addWidget(m_accounts);

    m_late->setSingleShot(true);
    m_late->setInterval(20s);
    connect(m_late, &QTimer::timeout, this, [this] { askForTouch(true); });

    setTabOrder(m_pin, m_repeated);
    setTabOrder(m_repeated, m_accounts);
    setTabOrder(m_accounts, buttons().constFirst());
    for (QPushButton* button : buttons()) { button->setAutoDefault(false); }
    setState({});
}

bool SecurityKeyBox::isOpen()
{
    return std::ranges::any_of(QApplication::topLevelWidgets(),
                               [](const QWidget* window) { return window->isVisible() && qobject_cast<const SecurityKeyBox*>(window); });
}

/** No engine tells whether a key is plugged in at all, so after a while this says what else there is to do. */
void SecurityKeyBox::askForTouch(bool late)
{
    if (late) { setTexts(u"No security key has answered yet"_s, u"%1 asks for one. Plug it in, then touch it. Or cancel, and choose another way to sign in on the page."_s.arg(m_site)); }
    else { setTexts(u"Touch your security key"_s, u"%1 asks for it. Plug it in if you have not yet."_s.arg(m_site)); }
}

void SecurityKeyBox::setState(const State& state)
{
    m_state = state;
    m_late->stop();
    const bool pin = state.step == Step::Pin || state.step == Step::NewPin;
    const bool accounts = state.step == Step::Account;
    const bool failed = state.step == Step::Failed;

    QString text;
    QString detail;
    switch (state.step)
    {
    case Step::Touch: m_late->start(); break;
    case Step::TouchAgain:
        text = u"Touch your security key once more"_s;
        detail = u"%1 asks for it."_s.arg(m_site);
        break;
    case Step::Account:
        text = u"Which account?"_s;
        detail = u"Your security key has more than one for %1."_s.arg(m_site);
        break;
    case Step::Pin:
        text = u"Enter the PIN of your security key"_s;
        detail = (state.problem.isEmpty() ? QString() : state.problem + u' ') + u"%1 asks for it."_s.arg(m_site);
        if (state.attempts > 0) { detail += state.attempts == 1 ? u" This is the last try before the key locks itself."_s : u" %1 tries are left."_s.arg(state.attempts); }
        break;
    case Step::NewPin:
        text = u"Choose a PIN for your security key"_s;
        detail = (state.problem.isEmpty() ? QString() : state.problem + u' ')
            + u"%1 wants the key to have one. It needs at least %2 characters, and nobody can tell you a PIN you forgot."_s.arg(m_site).arg(state.minimumLength);
        break;
    case Step::Failed:
        text = state.problem;
        detail = state.advice;
        break;
    }
    if (state.step == Step::Touch) { askForTouch(false); }
    else { setTexts(text, detail); }

    m_pin->clear();
    m_repeated->clear();
    m_fields->setVisible(pin);
    m_repeated->setVisible(state.step == Step::NewPin);
    m_repeatedLabel->setVisible(state.step == Step::NewPin);
    m_accounts->clear();
    for (const QString& name : state.accounts) { m_accounts->addItem(name.simplified().left(MaxNameLength)); }
    m_accounts->setVisible(accounts);
    m_aboveAccounts->changeSize(0, accounts ? 14 : 0, QSizePolicy::Minimum, QSizePolicy::Fixed); // As above the fields.
    body().invalidate();

    QPushButton* const go = buttons().at(Go);
    QPushButton* const leave = buttons().constFirst();
    const bool goesOn = pin || accounts || state.canRetry;
    go->setText(failed ? u"Try again"_s : u"Continue"_s);
    go->setVisible(goesOn);
    leave->setText(failed ? u"Close"_s : u"Cancel"_s);
    // Many keys type a line and press Enter when they are touched too early or too long. While they are to be touched, Enter
    // means nothing.
    go->setDefault(goesOn);
    leave->setDefault(failed && !goesOn);
    setWaiting(false);
    if (pin) { m_pin->setFocus(Qt::OtherFocusReason); }
    else if (accounts) { m_accounts->setFocus(Qt::OtherFocusReason); }
    else { setFocus(Qt::OtherFocusReason); }
}

void SecurityKeyBox::setWaiting(bool waiting)
{
    m_fields->setEnabled(!waiting);
    m_accounts->setEnabled(!waiting);
    refresh();
    if (waiting) { buttons().at(Go)->setEnabled(false); }
}

int SecurityKeyBox::chosenAccount() const
{
    // The one with the mark. The current one is where the keyboard is, and a screen reader chooses without going there.
    const QList<QListWidgetItem*> chosen = m_accounts->selectedItems();
    return chosen.isEmpty() ? -1 : m_accounts->row(chosen.constFirst());
}

void SecurityKeyBox::refresh()
{
    const bool complete = [this]
    {
        switch (m_state.step)
        {
        case Step::Account: return chosenAccount() >= 0;
        case Step::Pin: return !m_pin->text().isEmpty();
        case Step::NewPin: return m_pin->text().size() >= m_state.minimumLength && m_pin->text() == m_repeated->text();
        default: return true;
        }
    }();
    buttons().at(Go)->setEnabled(complete);
}

void SecurityKeyBox::done(int answer)
{
    if (answer != Go) { Box::done(answer); return; }
    if (!buttons().at(Go)->isVisible() || !buttons().at(Go)->isEnabled()) { return; }
    setWaiting(true); // Until the key has answered.
    switch (m_state.step)
    {
    case Step::Account: emit accountChosen(chosenAccount()); break;
    case Step::Pin:
    case Step::NewPin:
    {
        const QString pin = m_pin->text();
        m_pin->clear();
        m_repeated->clear();
        buttons().at(Go)->setEnabled(false);
        emit pinEntered(pin);
        break;
    }
    case Step::Failed: emit retried(); break;
    case Step::Touch:
    case Step::TouchAgain: break;
    }
}

} // namespace hub
