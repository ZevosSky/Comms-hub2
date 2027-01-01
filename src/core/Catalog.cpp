/**
 * @file Catalog.cpp
 * @brief The table of ready-made apps, and how an address finds its row.
 */
#include "core/Catalog.h"

#include "core/ConfigStore.h"

#include <algorithm>

namespace hub::catalog
{

using namespace Qt::StringLiterals;

namespace
{

constexpr Place GoogleSignIn[] { { "workspace.google.com"_L1 } }; // Signed-out visitors get the product's own page.

constexpr Place GmailAt[] { { "mail.google.com"_L1 } };
constexpr QLatin1StringView GmailSisters[] { "https://mail.google.com"_L1 };
constexpr QStringView GmailWords[] { u"google mail", u"googlemail" };
constexpr Mailbox GmailMailboxes[] { { "gmail.com"_L1 }, { "googlemail.com"_L1 } };
constexpr QStringView GoogleWords[] { u"google" };
constexpr QStringView MicrosoftWords[] { u"microsoft", u"ms" };
constexpr QStringView FacebookWords[] { u"facebook" };

constexpr Place OutlookAt[] { { "outlook.live.com"_L1 } };
constexpr Place OutlookSignIn[] { { "login.microsoft.com"_L1 }, { "www.microsoft.com"_L1, "/*/microsoft-365/outlook"_L1 } };
constexpr QLatin1StringView OutlookWindows[] { "https://login.microsoft.com"_L1 };
constexpr QStringView OutlookWords[] { u"hotmail", u"live", u"msn", u"microsoft", u"ms" };
// Of the countries only those that are known to exist: a host that merely begins like one can be anybody's.
constexpr Mailbox OutlookMailboxes[] {
    { "outlook.com"_L1 }, { "hotmail.com"_L1 }, { "live.com"_L1 }, { "msn.com"_L1 }, { "passport.com"_L1 },
    { "outlook.at"_L1 }, { "outlook.be"_L1 }, { "outlook.cl"_L1 }, { "outlook.com.ar"_L1 }, { "outlook.com.au"_L1 },
    { "outlook.de"_L1 }, { "outlook.dk"_L1 }, { "outlook.es"_L1 }, { "outlook.fr"_L1 }, { "outlook.it"_L1 }, { "outlook.pt"_L1 },
    { "hotmail.ca"_L1 }, { "hotmail.co.uk"_L1 }, { "hotmail.de"_L1 }, { "hotmail.es"_L1 }, { "hotmail.fr"_L1 }, { "hotmail.it"_L1 },
    { "live.ca"_L1 }, { "live.co.uk"_L1 }, { "live.de"_L1 }, { "live.fr"_L1 }, { "live.it"_L1 }, { "live.nl"_L1 },
};

constexpr Place OutlookWorkAt[] { { "outlook.office.com"_L1 }, { "outlook.cloud.microsoft"_L1 }, { "outlook.office365.com"_L1 } };
constexpr QLatin1StringView OutlookWorkSisters[] { "https://outlook.office.com"_L1, "https://outlook.cloud.microsoft"_L1,
                                                   "https://outlook.office365.com"_L1 };
constexpr Place OutlookWorkSignIn[] { { "login.microsoft.com"_L1 } };
constexpr QStringView OutlookWorkWords[] { u"office", u"microsoft", u"microsoft 365", u"ms", u"exchange", u"school" };

constexpr Place YahooAt[] { { "mail.yahoo.com"_L1 } };
constexpr Place YahooSignIn[] { { "login.yahoo.com"_L1, "/"_L1 }, { "login.yahoo.com"_L1, "/config/login"_L1 },
                                { "login.yahoo.com"_L1, "/account/challenge"_L1 } };
constexpr QStringView YahooWords[] { u"ymail", u"rocketmail" };
// Never "yahoo.co.jp": that is another company.
constexpr Mailbox YahooMailboxes[] {
    { "yahoo.com"_L1 }, { "ymail.com"_L1 }, { "rocketmail.com"_L1 }, { "myyahoo.com"_L1 }, { "yahoo.ca"_L1 }, { "yahoo.co.in"_L1 },
    { "yahoo.co.nz"_L1 }, { "yahoo.co.uk"_L1 }, { "yahoo.com.au"_L1 }, { "yahoo.com.br"_L1 }, { "yahoo.de"_L1 }, { "yahoo.es"_L1 },
    { "yahoo.fr"_L1 }, { "yahoo.ie"_L1 }, { "yahoo.in"_L1 }, { "yahoo.it"_L1 },
};

// It signs in inside a frame, so its address does not tell whether anybody is.
constexpr Place ICloudAt[] { { "www.icloud.com"_L1, "/mail"_L1 } };
constexpr QStringView ICloudWords[] { u"apple" };
constexpr Mailbox ICloudMailboxes[] { { "icloud.com"_L1 }, { "me.com"_L1 }, { "mac.com"_L1 } };

constexpr Place ProtonAt[] { { "mail.proton.me"_L1 }, { "mail.protonmail.com"_L1 } };
// The settings are on this host, too. Signed out one lands on "/mail" itself, and below it they begin.
constexpr Place ProtonSignIn[] { { "account.proton.me"_L1, "/login"_L1 }, { "account.proton.me"_L1, "=/mail"_L1 } };
constexpr QLatin1StringView ProtonWindows[] { "https://account.proton.me"_L1, "https://calendar.proton.me"_L1 };
constexpr QStringView ProtonWords[] { u"protonmail" };
constexpr Mailbox ProtonMailboxes[] { { "proton.me"_L1 }, { "protonmail.com"_L1 }, { "pm.me"_L1 }, { "protonmail.ch"_L1 } };

constexpr Place AolAt[] { { "mail.aol.com"_L1 } };
constexpr Place AolSignIn[] { { "login.aol.com"_L1, "/"_L1 }, { "login.aol.com"_L1, "/config/login"_L1 },
                              { "login.aol.com"_L1, "/account/challenge"_L1 } };
constexpr Mailbox AolMailboxes[] { { "aol.com"_L1 }, { "aim.com"_L1 }, { "aol.co.uk"_L1 }, { "aol.de"_L1 }, { "aol.fr"_L1 } };

// The front page leads into the mailbox, whose own address carries the number of a session.
constexpr Place GmxAt[] { { "www.gmx.net"_L1 }, { "gmx.net"_L1 }, { "www.gmx.com"_L1 }, { "www.gmx.at"_L1 }, { "www.gmx.ch"_L1 },
                          { "navigator.gmx.net"_L1 }, { "bap.navigator.gmx.net"_L1 } };
constexpr Mailbox GmxMailboxes[] {
    { "gmx.net"_L1 }, { "gmx.de"_L1 }, { "gmx.at"_L1, "https://www.gmx.at/"_L1 }, { "gmx.ch"_L1, "https://www.gmx.ch/"_L1 },
    { "gmx.com"_L1, "https://www.gmx.com/"_L1 }, { "gmx.co.uk"_L1, "https://www.gmx.com/"_L1 },
    { "gmx.us"_L1, "https://www.gmx.com/"_L1 }, { "gmx.fr"_L1, "https://www.gmx.com/"_L1 },
};

constexpr Place WebdeAt[] { { "web.de"_L1 }, { "www.web.de"_L1 }, { "navigator.web.de"_L1 }, { "bap.navigator.web.de"_L1 } };
constexpr QStringView WebdeWords[] { u"webde" };
constexpr Mailbox WebdeMailboxes[] { { "web.de"_L1 } };

constexpr Place FastmailAt[] { { "app.fastmail.com"_L1 } };
constexpr Place FastmailSignIn[] { { "app.fastmail.com"_L1, "/login"_L1 } };
constexpr Mailbox FastmailMailboxes[] { { "fastmail.com"_L1 }, { "fastmail.fm"_L1 } };

constexpr Place GoogleMessagesAt[] { { "messages.google.com"_L1 } };
// "/web/welcome" has nothing but "Sign in" in the United States, where Google has ended the pairing by a picture (seen in December 2026).
// Of "/web/authentication", where that picture is elsewhere, others have written. Google's own sign-in is known to every app.
constexpr Place GoogleMessagesSignIn[] { { "messages.google.com"_L1, "/web/welcome"_L1 }, { "messages.google.com"_L1, "/web/authentication"_L1 } };
constexpr QStringView GoogleMessagesWords[] { u"messages", u"texts", u"text messages", u"texting", u"sms", u"mms", u"rcs", u"android", u"phone" };

constexpr Place CalendarAt[] { { "calendar.google.com"_L1 } };
constexpr QLatin1StringView CalendarSisters[] { "https://calendar.google.com"_L1 };

constexpr Place TasksAt[] { { "tasks.google.com"_L1 } };
constexpr QLatin1StringView TasksSisters[] { "https://tasks.google.com"_L1 };

constexpr Place DiscordAt[] { { "discord.com"_L1 } };
constexpr QLatin1StringView DiscordSisters[] { "https://discord.com"_L1 };
constexpr Place DiscordSignIn[] { { "discord.com"_L1, "/login"_L1 }, { "discord.com"_L1, "/register"_L1 } };

constexpr Place MessengerAt[] { { "www.messenger.com"_L1 }, { "www.facebook.com"_L1, "/messages"_L1 } };
constexpr QLatin1StringView MessengerSisters[] { "https://www.facebook.com"_L1, "https://www.messenger.com"_L1 };
constexpr Place MessengerSignIn[] {
    { "www.facebook.com"_L1, "/login"_L1 }, { "www.facebook.com"_L1, "/login.php"_L1 }, { "www.facebook.com"_L1, "/checkpoint"_L1 },
    { "facebook.com"_L1, "/login"_L1 }, { "facebook.com"_L1, "/login.php"_L1 }, { "facebook.com"_L1, "/checkpoint"_L1 },
    { "www.messenger.com"_L1, "/login"_L1 }, { "www.messenger.com"_L1, "/login.php"_L1 }, { "www.messenger.com"_L1, "/checkpoint"_L1 },
};

constexpr Place SlackAt[] { { "app.slack.com"_L1 } };
constexpr QLatin1StringView SlackSisters[] { "https://app.slack.com"_L1 };
constexpr Place SlackSignIn[] {
    { "slack.com"_L1, "/signin"_L1 }, { "slack.com"_L1, "/workspace-signin"_L1 }, { "slack.com"_L1, "/get-started"_L1 },
    { "app.slack.com"_L1, "/signin"_L1 }, { "app.slack.com"_L1, "/workspace-signin"_L1 }, { "app.slack.com"_L1, "/get-started"_L1 },
};

constexpr Place TeamsAt[] { { "teams.microsoft.com"_L1 }, { "teams.cloud.microsoft"_L1 }, { "teams.live.com"_L1 } };
constexpr QLatin1StringView TeamsSisters[] { "https://teams.microsoft.com"_L1, "https://teams.cloud.microsoft"_L1, "https://teams.live.com"_L1 };

bool covers(QLatin1StringView place, QStringView path)
{
    if (place.isEmpty()) { return true; }
    if (place.startsWith(u'=')) { return path == place.sliced(1) || (path.endsWith(u'/') && path.chopped(1) == place.sliced(1)); }
    if (place == "/"_L1) { return path.isEmpty() || path == "/"_L1; }
    if (place.startsWith("/*/"_L1))
    {
        const qsizetype second = path.indexOf(u'/', 1);
        if (second < 2) { return false; }
        place = place.sliced(2);
        path = path.sliced(second);
    }
    return path.startsWith(place) && (path.size() == place.size() || path.at(place.size()) == u'/');
}

/** Lower case and in Punycode, as the engines report it. Empty for an address no row can be about. */
QString hostOf(const QUrl& url)
{
    const bool plain = url.isValid() && url.scheme() == "https"_L1 && (url.port() == -1 || url.port() == 443)
        && url.userInfo(QUrl::FullyEncoded).isEmpty();
    return plain ? url.host(QUrl::FullyEncoded).toLower() : QString();
}

} // namespace

std::span<const App> all()
{
    static const App apps[] {
        { .key = "gmail"_L1, .name = u"Gmail"_s, .address = QUrl(u"https://mail.google.com/mail/"_s), .at = GmailAt, .sisters = GmailSisters,
          .signIn = GoogleSignIn, .words = GmailWords, .mailboxes = GmailMailboxes, .title = Title::Gmail, .offered = true, .isChecked = true },
        { .key = "outlook"_L1, .name = u"Outlook"_s, .address = QUrl(u"https://outlook.live.com/mail/0/"_s), .at = OutlookAt,
          .windows = OutlookWindows, .signIn = OutlookSignIn, .words = OutlookWords, .mailboxes = OutlookMailboxes, .title = Title::None,
          .onlyNamed = true, .offered = true },
        { .key = "outlook-work"_L1, .name = u"Outlook for work"_s, .address = QUrl(u"https://outlook.office.com/mail/"_s), .at = OutlookWorkAt,
          .sisters = OutlookWorkSisters, .windows = OutlookWindows, .signIn = OutlookWorkSignIn, .words = OutlookWorkWords,
          .title = Title::None, .onlyNamed = true, .offered = true },
        { .key = "yahoo"_L1, .name = u"Yahoo Mail"_s, .address = QUrl(u"https://mail.yahoo.com/"_s), .at = YahooAt, .signIn = YahooSignIn,
          .words = YahooWords, .mailboxes = YahooMailboxes, .title = Title::Unread, .onlyNamed = true, .offered = true },
        { .key = "icloud"_L1, .name = u"iCloud Mail"_s, .address = QUrl(u"https://www.icloud.com/mail/"_s), .at = ICloudAt,
          .words = ICloudWords, .mailboxes = ICloudMailboxes, .title = Title::None, .onlyNamed = true, .offered = true },
        { .key = "proton"_L1, .name = u"Proton Mail"_s, .address = QUrl(u"https://mail.proton.me/"_s), .at = ProtonAt, .windows = ProtonWindows,
          .signIn = ProtonSignIn, .words = ProtonWords, .mailboxes = ProtonMailboxes, .title = Title::InboxBar, .onlyNamed = true, .offered = true },
        { .key = "aol"_L1, .name = u"AOL Mail"_s, .address = QUrl(u"https://mail.aol.com/"_s), .at = AolAt, .signIn = AolSignIn,
          .mailboxes = AolMailboxes, .title = Title::Unread, .onlyNamed = true, .offered = true },
        { .key = "gmx"_L1, .name = u"GMX"_s, .address = QUrl(u"https://www.gmx.net/"_s), .at = GmxAt, .mailboxes = GmxMailboxes,
          .title = Title::None, .onlyNamed = true, .wakesAtHome = true, .offered = true },
        { .key = "webde"_L1, .name = u"WEB.DE"_s, .address = QUrl(u"https://web.de/"_s), .at = WebdeAt, .words = WebdeWords,
          .mailboxes = WebdeMailboxes, .title = Title::None, .onlyNamed = true, .wakesAtHome = true, .offered = true },
        { .key = "fastmail"_L1, .name = u"Fastmail"_s, .address = QUrl(u"https://app.fastmail.com/"_s), .at = FastmailAt,
          .signIn = FastmailSignIn, .mailboxes = FastmailMailboxes, .title = Title::InboxFirst, .onlyNamed = true, .offered = true },
        // It has a sign-in of its own, like every app that is added: the phone may belong to another account than Gmail.
        { .key = "google-messages"_L1, .name = u"Google Messages"_s, .address = QUrl(u"https://messages.google.com/web/"_s), .at = GoogleMessagesAt,
          .signIn = GoogleMessagesSignIn, .words = GoogleMessagesWords, .onlyNamed = true, .offered = true, .isChat = true },

        { .key = "calendar"_L1, .name = u"Calendar"_s, .address = QUrl(u"https://calendar.google.com/calendar/u/0/r"_s), .at = CalendarAt,
          .sisters = CalendarSisters, .signIn = GoogleSignIn, .words = GoogleWords },
        { .key = "tasks"_L1, .name = u"Tasks"_s, .address = QUrl(u"https://tasks.google.com/"_s), .at = TasksAt, .sisters = TasksSisters,
          .signIn = GoogleSignIn, .words = GoogleWords },
        { .key = "discord"_L1, .name = u"Discord"_s, .address = QUrl(u"https://discord.com/app"_s), .at = DiscordAt, .sisters = DiscordSisters,
          .signIn = DiscordSignIn },
        { .key = "messenger"_L1, .name = u"Messenger"_s, .address = QUrl(u"https://www.facebook.com/messages/"_s), .at = MessengerAt,
          .sisters = MessengerSisters, .signIn = MessengerSignIn, .words = FacebookWords, .title = Title::None },
        { .key = "slack"_L1, .name = u"Slack"_s, .address = QUrl(u"https://app.slack.com/client"_s), .at = SlackAt, .sisters = SlackSisters,
          .signIn = SlackSignIn },
        // Signs in at login.microsoftonline.com, which every app knows.
        { .key = "teams"_L1, .name = u"Teams"_s, .address = QUrl(u"https://teams.microsoft.com/v2/"_s), .at = TeamsAt, .sisters = TeamsSisters,
          .words = MicrosoftWords },
    };
    return apps;
}

const App* forAddress(const QUrl& typed)
{
    const std::span<const App> apps = all();
    const auto found = std::ranges::find_if(apps, [&](const App& app) { return isAt(typed, app.at); });
    return found == apps.end() ? nullptr : &*found;
}

const App* byKey(QStringView key)
{
    const std::span<const App> apps = all();
    const auto found = std::ranges::find_if(apps, [&](const App& app) { return key == app.key; });
    return found == apps.end() ? nullptr : &*found;
}

const App* rowOf(const Service& service)
{
    return service.builtIn ? byKey(service.id) : forAddress(service.url);
}

bool canBeChecked(const Service& service)
{
    // By its address, or a built-in app that now leads elsewhere would be opened there.
    const App* const app = forAddress(service.url);
    return app && app->isChecked && service.badgeFromTitle;
}

WhenUnused whenUnused(const Service& service)
{
    if (service.keepAlive) { return WhenUnused::StayAwake; }
    return service.shortChecks && canBeChecked(service) ? WhenUnused::Check : WhenUnused::Sleep;
}

bool checks(const Service& service)
{
    const bool hasUse = service.notifications.desktopEnabled || service.notifications.badgeEnabled;
    return hasUse && whenUnused(service) == WhenUnused::Check;
}

QUrl homeOf(const QUrl& typed)
{
    const App* app = forAddress(typed);
    if (!app || !app->wakesAtHome) { return typed; }
    if (typed.host().contains("navigator."_L1)) { return app->address; } // The mailbox itself, behind the front page.
    QUrl front = typed;                                     // Of the country that was typed.
    front.setPath(u"/"_s);
    front.setQuery(QString());
    front.setFragment(QString());
    return front;
}

bool isChoice(const App& app)
{
    return std::ranges::any_of(iconLibrary(), [&](const IconChoice& choice) { return choice.key == app.key; });
}

QString iconOf(const App& app)
{
    return u"builtin:"_s + (isChoice(app) ? app.key : "globe"_L1);
}

bool isAt(const QUrl& url, std::span<const Place> places)
{
    const QString host = hostOf(url);
    if (host.isEmpty()) { return false; }
    const QString path = url.path(QUrl::FullyEncoded);
    return std::ranges::any_of(places, [&](const Place& place) { return host == place.host && covers(place.path, path); });
}

bool isHome(const QUrl& url, const App& app)
{
    const QString host = hostOf(url);
    if (host.isEmpty()) { return false; }
    return std::ranges::any_of(app.at, [&](const Place& place) { return host == place.host; })
        || std::ranges::any_of(app.sisters, [origin = "https://"_L1 + host](QLatin1StringView sister) { return origin == sister; });
}

} // namespace hub::catalog
