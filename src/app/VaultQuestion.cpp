/**
 * @file VaultQuestion.cpp
 * @brief See VaultQuestion.h.
 */
#include "app/VaultQuestion.h"

#include "app/ProfileVault.h"
#include "boxes/Box.h"

#include <QDir>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

enum Way { Quit, StartAfresh, TryAgain };

int ask(const QString& title, const QString& text, const QStringList& buttons, int preferred)
{
    Box box(u"Comms Hub"_s, title, text, buttons, nullptr);
    box.setWarning();
    box.setDefault(preferred);
    return box.exec();
}

} // namespace

bool askAboutVault(const ProfileVault& vault)
{
    std::fprintf(stderr, "Comms Hub can't open your apps' data. %s\n", qUtf8Printable(vault.problem()));
    for (;;)
    {
        const int way = ask(u"Comms Hub can't open your apps' data"_s, vault.problem(), { u"Quit"_s, u"Start afresh"_s, u"Try again"_s }, TryAgain);
        if (way == Quit) { return false; }
        if (way == TryAgain) { return true; }
        const QString folder = vault.folder();
        const QString place = QDir::toNativeSeparators(asidePlaceFor(folder));
        const QString text = u"You sign in to your apps again. The encrypted data is not deleted: it moves to %1."_s.arg(place);
        if (ask(u"Start afresh?"_s, text, { u"Cancel"_s, u"Start afresh"_s }, 0) == 0) { continue; }
        if (!putVaultAside(folder).isEmpty()) { return true; }
        const QString why = u"Another program may be using the folder %1. Nothing was changed."_s.arg(QDir::toNativeSeparators(folder));
        ask(u"The encrypted data could not be moved"_s, why, { u"Close"_s }, 0);
    }
}

} // namespace hub
