/**
 * @file Catalog.h
 * @brief The ready-made apps: one row each for the seven that come with the program and for those that "+" offers.
 *
 * A row is found by the address somebody typed, as a whole host over https. Never by a name, a picture, an id, or by where a
 * page went. So an app that was added by hand has the same rules, and a look-alike has none.
 *
 * Nobody can look a provider's facts up from here, and they change. So each rule only adds: a row says nothing about what is
 * doubtful, and the app is then treated as any other page. Never in a row: a host that shows what strangers have put there,
 * or that sends links on.
 */
#pragma once

#include "core/Types.h"

#include <span>

namespace hub::catalog
{

/** A place on the web. `path`: empty = any, "/" = the start page only, else whole segments from the front ("/login"
 *  covers "/login/x", not "/login-help"). A first segment "*" stands for any one, such as a language ("en-us"). With "="
 *  in front it is this path and nothing below it. */
struct Place
{
    QLatin1StringView host {};
    QLatin1StringView path {};
};

/** What stands behind the "@" of the provider's mail addresses. Only the search asks. */
struct Mailbox
{
    QLatin1StringView domain {};
    QLatin1StringView front {};            ///< Where those begin. Empty: at the app's address.
};

/** How an app's title says what is unread. See Badges.cpp for each. */
enum class Title
{
    AsBefore,   ///< No format of its own: decided by Badges.cpp, as for any address.
    Gmail,      ///< "Inbox (3) - name@example.com - Gmail"
    Unread,     ///< "(3 unread) - name@example.com - <name>"
    InboxBar,   ///< "(3) Inbox | name@example.com | <name>"
    InboxFirst, ///< "(3) Inbox - ..."
    None,       ///< It does not, or its number counts other things, too. No number in it means anything.
};

struct App
{
    QLatin1StringView key {};              ///< Also the name of the picture: icons/<key>.svg.
    QString name {};                       ///< As its page writes it, where `title` looks for it.
    QUrl address {};                       ///< What picking it fills in.
    std::span<const Place> at {};          ///< The typed address must be here for the row to count.
    std::span<const QLatin1StringView> sisters {}; ///< Exact https origins that are the same product.
    std::span<const QLatin1StringView> windows {}; ///< Exact https origins whose new windows stay in the program.
    std::span<const Place> signIn {};      ///< Shown when nobody is signed in.
    std::span<const QStringView> words {}; ///< The search finds these too, such as an older name: "hotmail".
    std::span<const Mailbox> mailboxes {};
    Title title = Title::AsBefore;
    bool onlyNamed = false;                ///< Its site holds other things, too: only the hosts named here are its own.
    bool wakesAtHome = false;              ///< Inner addresses expire: a new page opens at the app's own address.
    bool offered = false;                  ///< In the resting list. The table's order is the list's order.
    bool isChat = false;                   ///< Messages and not mail: who looks for "mail" does not mean it.
    bool isChecked = false;                ///< May be opened out of sight for its number: the title says it, 0 too, and nobody notices. See Looks.h.
};

std::span<const App> all();
const App* forAddress(const QUrl& typed);  ///< The only look-up from outside. Null: not a ready-made one.
const App* byKey(QStringView key);         ///< For the seven built-in ids only.
const App* rowOf(const Service& service);  ///< A built-in app keeps its row when the user has changed its address.

/** Whether it can be checked every few minutes while it sleeps, see Looks.h. Only then the user has that choice. */
bool canBeChecked(const Service& service);
WhenUnused whenUnused(const Service& service); ///< What the user has chosen.
/** Whether it is checked. Everything asks here: the setting alone does not decide. */
bool checks(const Service& service);

bool isChoice(const App& app);             ///< Whether its picture is one of those to choose from in the form.
/** What is saved as its icon: that picture, or "builtin:globe". This means no picture of one's own, and then the address
 *  decides which is shown. So no name gets into the settings that an older version drops. */
QString iconOf(const App& app);

/** Where an app with this address begins: there, or at the front page where inner addresses expire. */
QUrl homeOf(const QUrl& typed);

/** https, the usual port, no user name, and one of `places`. */
bool isAt(const QUrl& url, std::span<const Place> places);
/** A page of the product itself, judged by its host alone. */
bool isHome(const QUrl& url, const App& app);

} // namespace hub::catalog
