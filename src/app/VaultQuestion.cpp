/**
 * @file VaultQuestion.cpp
 * @brief See VaultQuestion.h.
 */
#include "app/VaultQuestion.h"

#include "app/Tray.h"
#include "boxes/Box.h"
#include "ui/Words.h"
#include "ui/dialogs/PassphraseBox.h"
#include "vault/Passphrase.h"

#include <QApplication>
#include <QDir>
#include <QPushButton>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Mostly it takes a fraction of a second. */
constexpr int PatienceMs = 3000;

/** The program goes on by itself, so Enter means nothing here: it may be meant for the window that the user is waiting for. */
class WaitingBox final : public Box
{
public:
    WaitingBox() : Box(u"Comms Hub"_s, {}, {}, { u"Quit"_s }, nullptr)
    {
        QPushButton* const quit = buttons().constFirst();
        quit->setAutoDefault(false);
        quit->setDefault(false);
        setFocus(Qt::OtherFocusReason);
    }

    void tell(VaultState::Waits what)
    {
        switch (what)
        {
        case VaultState::Waits::ForKey:
#ifdef Q_OS_WIN
            setTexts(u"Waiting for Windows"_s, u"It keeps the key of your apps' data, and has not answered yet."_s);
#else
            setTexts(u"Waiting for your keyring"_s, u"Comms Hub keeps the key of your apps' data there, and it has not answered yet."_s);
#endif
            break;
        case VaultState::Waits::ForUser:
            setTexts(u"Waiting for your keyring"_s, u"Your desktop asks for its password. The key of your apps' data is in it."_s);
            break;
        case VaultState::Waits::ForMount:
            setTexts(u"Another Comms Hub is still ending"_s, u"It writes the last of your apps' data. Then this one goes on by itself."_s);
            break;
        case VaultState::Waits::ToGiveBack:
            setTexts(u"Decrypting your sign-ins"_s, u"This can take a few minutes. If you quit now, the next start does it."_s);
            break;
        }
    }
};

int ask(QWidget* parent, const QString& text, const QString& detail, const QStringList& buttons, int preferred)
{
    Box box(u"Comms Hub"_s, text, detail, buttons, parent);
    box.setWarning();
    box.setDefault(preferred);
    return box.exec();
}

} // namespace

VaultQuestion::VaultQuestion(ProfileVault& vault, bool hidden, int trayWaitMs) : m_vault(vault), m_isHidden(hidden), m_trayWaitMs(trayWaitMs)
{
    m_patience.setSingleShot(true);
    m_patience.setInterval(PatienceMs);
    connect(&m_patience, &QTimer::timeout, this, &VaultQuestion::showWaiting);
    connect(&m_vault, &ProfileVault::opened, this, &VaultQuestion::onOpened);
    connect(&m_vault, &ProfileVault::changed, this, &VaultQuestion::onChanged);
}

VaultQuestion::~VaultQuestion() = default;

bool VaultQuestion::open()
{
    m_isOpen = false;
    m_vault.open();
    m_patience.start();
    m_loop.exec();                                          // Also ends when the user logs out.
    return m_isOpen;
}

void VaultQuestion::end(bool isOpen)
{
    m_isOpen = isOpen;
    m_patience.stop();
    m_loop.quit();
}

void VaultQuestion::onOpened()
{
    m_patience.stop();
    m_waiting.reset();
    switch (m_vault.state().stage)
    {
    case VaultState::Stage::Opening: return;
    case VaultState::Stage::Ready:
        if (m_passphrase) { m_passphrase->succeed(); }
        end(true);
        return;
    case VaultState::Stage::NeedsPassphrase:
        if (m_passphrase) { m_passphrase->refuse(words::keyNotChanged(PassphraseStep::Unlock, true)); }
        else if (m_isHidden && m_reason.isEmpty()) { waitInTray(); }
        else { askForPassphrase(); }
        return;
    case VaultState::Stage::NoKey:
    case VaultState::Stage::Damaged:
    case VaultState::Stage::NoMount: break;
    }
    m_passphrase.reset();
    if (askWhatToDo())
    {
        m_vault.open();
        m_patience.start();
    }
    else { end(false); }
}

// ------------------------------------------------------------------------------------------------------------ waiting

void VaultQuestion::onChanged()
{
    if (m_vault.state().stage != VaultState::Stage::Opening) { return; }
    if (m_passphrase && m_vault.state().waits == VaultState::Waits::ToGiveBack)
    {
        m_passphrase->succeed();                            // It was right, and what comes now takes longer than a box can say "Opening…".
        m_passphrase.release()->deleteLater();
    }
    if (m_passphrase) { return; }
    if (m_vault.state().waits == VaultState::Waits::ForUser)
    {
        m_patience.stop();
        m_waiting.reset();                                  // The desktop's own window is there, and is not to be covered.
    }
    else if (m_waiting) { showWaiting(); }
    else if (!m_patience.isActive()) { m_patience.start(); }
}

void VaultQuestion::showWaiting()
{
    if (m_isHidden || m_passphrase || m_vault.state().stage != VaultState::Stage::Opening) { return; }
    if (!m_waiting)
    {
        m_waiting = std::make_unique<WaitingBox>();
        connect(m_waiting.get(), &Box::finished, this, [this] { end(false); });
    }
    static_cast<WaitingBox&>(*m_waiting).tell(m_vault.state().waits);
    m_waiting->show();
}

void VaultQuestion::call()
{
    m_isHidden = false;
    if (m_tray) { askForPassphrase(); return; }
    if (!m_patience.isActive()) { showWaiting(); }          // Otherwise it comes when it is time, if it is still needed by then.
    QWidget* const box = QApplication::activeModalWidget() ? QApplication::activeModalWidget() : m_passphrase ? m_passphrase.get() : m_waiting.get();
    if (!box) { return; }
    box->raise();
    box->activateWindow();
}

// --------------------------------------------------------------------------------------------------------- passphrase

void VaultQuestion::waitInTray()
{
    m_tray = std::make_unique<Tray>();
    m_tray->setLocked();
    connect(m_tray.get(), &Tray::openRequested, this, &VaultQuestion::call);
    connect(m_tray.get(), &Tray::quitRequested, this, [this] { end(false); });
    connect(m_tray.get(), &Tray::ready, this, [this](bool isThere) { if (!isThere) { askForPassphrase(); } });
    m_tray->start(m_trayWaitMs);
}

void VaultQuestion::askForPassphrase()
{
    m_isHidden = false;
    if (m_tray) { m_tray.release()->deleteLater(); }        // It may be its own signal that has led here.
    m_passphrase = std::make_unique<PassphraseBox>(PassphraseStep::Unlock, nullptr, m_reason, m_vault.state().isLeaving);
    connect(m_passphrase.get(), &PassphraseBox::entered, this, [this](const QString& now) { m_vault.open(secretFrom(now)); });
    connect(m_passphrase.get(), &PassphraseBox::finished, this, [this](int answer) { if (answer == 0) { end(false); } });
    connect(m_passphrase.get(), &PassphraseBox::forgotten, this, [this]
    {
        if (!startAfresh(m_passphrase.get())) { return; }
        m_passphrase->hide();
        m_passphrase.release()->deleteLater();
        m_vault.open();
        m_patience.start();
    });
    m_passphrase->show();
    m_passphrase->raise();
    m_passphrase->activateWindow();
}

// ---------------------------------------------------------------------------------------------------- it can't be opened

bool VaultQuestion::askWhatToDo()
{
    m_isHidden = false;
    enum Way { Quit, StartAfresh, TryAgain };
    // Where the system can't show the folder nothing is lost, but not everybody can change that. While another one still writes, only time helps.
    const bool isInUse = m_vault.state().stage == VaultState::Stage::NoMount && m_vault.state().mountProblem == VaultMount::Problem::InUse;
    for (;;)
    {
        QStringList buttons { u"Quit"_s, u"Start afresh"_s, u"Try again"_s };
        if (isInUse) { buttons.removeAt(StartAfresh); }
        const int last = int(buttons.size()) - 1;
        const int answer = ask(nullptr, u"Comms Hub can't open your apps' data"_s, m_vault.problem(), buttons, last);
        const Way way = answer == Quit ? Quit : answer == last ? TryAgain : StartAfresh;
        if (way != StartAfresh || startAfresh(nullptr)) { return way != Quit; }
    }
}

bool VaultQuestion::startAfresh(QWidget* parent)
{
    const QString folder = m_vault.folder();
    const QString place = QDir::toNativeSeparators(asidePlaceFor(folder));
    QString text = u"You sign in to all your apps again. "_s;
    if (!m_vault.isToEncryptAfresh()) { text += u"From then on your sign-ins are not encrypted. "_s; }
    text += u"The encrypted data is not deleted: it moves to %1."_s.arg(place);
    if (ask(parent, u"Start afresh?"_s, text, { u"Cancel"_s, u"Start afresh"_s }, 0) == 0) { return false; }
    if (!m_vault.putAside().isEmpty()) { return true; }
    ask(parent, u"The encrypted data could not be moved"_s,
        u"Another program may be using the folder %1. Nothing was changed."_s.arg(QDir::toNativeSeparators(folder)), { u"Close"_s }, 0);
    return false;
}

} // namespace hub
