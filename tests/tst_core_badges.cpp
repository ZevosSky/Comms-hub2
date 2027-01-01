/**
 * @file tst_core_badges.cpp
 * @brief Unread counts from page titles.
 */
#include "core/Badges.h"

#include <QTest>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

constexpr int Nothing = -1; ///< The title says nothing either way.

Service service(const QString& id, const QString& address)
{
    Service result;
    result.id = id;
    result.url = QUrl(address);
    return result;
}

} // namespace

class CoreBadgesTest : public QObject
{
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }
    void title_data();
    void title();
    void appsWithoutTitleCounts();
    void onlyTheStartIsRead();
    void mailProviders_data();
    void mailProviders();
    void format();
};

void CoreBadgesTest::title_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("title");
    QTest::addColumn<int>("expected");

    const auto row = [](const QString& id, const QString& address, const QString& title, int expected)
    {
        QTest::newRow(qPrintable(id + u": "_s + title + u" @ "_s + address)) << id << address << title << expected;
    };

    // Gmail: only the inbox count is trusted; thread and label pages say nothing.
    const auto gmail = [&](const QString& title, int expected) { row(u"gmail"_s, u"https://mail.google.com/mail/u/0/#inbox"_s, title, expected); };
    gmail(u"Inbox (3) - a@b.com - Gmail"_s, 3);
    gmail(u"Inbox (1,234) - a@b.com - Gmail"_s, 1234);
    gmail(u"Inbox (1.234) - someone@company.de - Gmail"_s, 1234);
    gmail(u"Boîte de réception (1\u202F234) - a@b.fr - Gmail"_s, 1234);
    gmail(u"Primary (12) - a@b.com - Gmail"_s, 12);
    gmail(u"Posteingang (5) - a@b.de - Gmail"_s, 5);
    gmail(u"Входящие (6) - a@b.ru - Gmail"_s, 6);
    gmail(u"受信トレイ (7) - a@b.jp - Gmail"_s, 7);
    gmail(u"Inbox - a@b.com - Gmail"_s, 0);
    gmail(u"INBOX - a@b.com - Gmail"_s, 0);
    gmail(u"Re: invoice (2) - a@b.com - Gmail"_s, Nothing);
    gmail(u"Re: plan (2025) - a@b.com - Gmail"_s, Nothing);
    gmail(u"Starred - a@b.com - Gmail"_s, Nothing);
    gmail(u"Gmail"_s, Nothing);
    gmail(QString(), Nothing);
    gmail(u"   "_s, Nothing);
    // A second Gmail account added as a custom app is read the same way.
    row(u"custom"_s, u"https://mail.google.com/mail/u/1/"_s, u"Inbox (7) - work@x.com - Gmail"_s, 7);
    row(u"custom"_s, u"https://mail.google.com/mail/u/1/"_s, u"(7) something"_s, Nothing);

    // A leading count that is dropped when everything is read.
    const auto discord = [&](const QString& title, int expected) { row(u"discord"_s, u"https://discord.com/app"_s, title, expected); };
    discord(u"(3) Discord | #general | Server"_s, 3);
    discord(u"Discord | #general | Server"_s, 0);
    discord(u"• Discord | #general"_s, 0);
    discord(u"(99+) Discord"_s, 99);
    discord(u"( 1 234 ) Discord"_s, 1234);
    discord(u"(2024) Discord"_s, 2024);
    discord(u"Discord (3)"_s, 0);
    discord(u"(99999999999999999999) Discord"_s, 99999);
    const auto whatsapp = [&](const QString& title, int expected) { row(u"custom"_s, u"https://web.whatsapp.com/"_s, title, expected); };
    whatsapp(u"(4) WhatsApp"_s, 4);
    whatsapp(u"WhatsApp"_s, 0);
    whatsapp(u"Bob Smith messaged you"_s, Nothing);
    whatsapp(u"Bob sent you a message"_s, Nothing);
    whatsapp(u"Bob sent an attachment"_s, Nothing);
    whatsapp(u"New Messages!"_s, Nothing);
    whatsapp(u"Newsmessages"_s, 0);
    const auto teams = [&](const QString& title, int expected) { row(u"teams"_s, u"https://teams.microsoft.com/v2/"_s, title, expected); };
    teams(u"(2) Chat | Microsoft Teams"_s, 2);
    teams(u"Chat | Microsoft Teams"_s, 0);
    teams(u"Alice is calling"_s, Nothing);
    row(u"teams"_s, u"https://teams.cloud.microsoft/"_s, u"(2026) Chat"_s, 2026);

    // Other apps: a leading count or an inbox count, never a number in the middle of a title.
    const auto site = [&](const QString& title, int expected) { row(u"custom"_s, u"https://chat.example.com/"_s, title, expected); };
    site(u"(5) Example Chat"_s, 5);
    site(u"[12] Mailbox"_s, 12);
    site(u"Inbox (8) | Example Mail"_s, 8);
    site(u"Example Chat"_s, 0);
    site(u"Quarterly report (2025) - Docs"_s, 0);
    site(u"[2026] Roadmap"_s, 0);
    site(u"(2024) Annual review"_s, 0);
    site(u"(1899) Example Chat"_s, 1899);
    site(u"(2101) Example Chat"_s, 2101);
    site(u"(2,024) Example Chat"_s, 2024);
    site(u"(2026+) Example Chat"_s, 2026);
    site(u"(0) Example Chat"_s, 0);
    site(u"Dana messaged you"_s, Nothing);
    // Nobody has seen yet what this one's title says of unread texts, so it is read like any other page's.
    row(u"custom"_s, u"https://messages.google.com/web/"_s, u"(2) Google Messages for web"_s, 2);
    row(u"custom"_s, u"https://messages.google.com/web/"_s, u"Google Messages for web"_s, 0);
    // Who is not in the address book is called by his number there, and that can begin like a count.
    const auto texts = [&](const QString& title, int expected) { row(u"custom"_s, u"https://messages.google.com/web/"_s, title, expected); };
    texts(u"(212) 555-0100"_s, 0);
    texts(u"(212) 555-0100 - Google Messages for web"_s, 0);
    texts(u"(212)\u00A0555\u20110100"_s, 0);
    texts(u"(212) 555-0100 sent you a message"_s, Nothing);
    texts(u"(212) Google Messages for web"_s, 212);
    texts(u"(2) (212) 555-0100"_s, 2);
    site(u"(212) 555 new things"_s, 212);
    // The format is chosen by host, and a look-alike host is just another site.
    row(u"custom"_s, u"https://notdiscord.com/"_s, u"(2026) Chat"_s, 0);
    row(u"custom"_s, u"https://discord.com.example.org/"_s, u"(2026) Chat"_s, 0);
    row(u"custom"_s, u"https://notfacebook.com/"_s, u"(3) Chat"_s, 3);
    row(u"custom"_s, u"https://team.me/"_s, u"(3) Chat"_s, 3);
}

void CoreBadgesTest::title()
{
    QFETCH(QString, id);
    QFETCH(QString, address);
    QFETCH(QString, title);
    QFETCH(int, expected);
    QCOMPARE(badges::parseTitle(title, service(id, address)).value_or(Nothing), expected);
}

void CoreBadgesTest::appsWithoutTitleCounts()
{
    // Facebook's own notifications are in the number of its titles, and none of them is a message.
    for (const char* address : { "https://app.slack.com/client", "https://www.facebook.com/messages/", "https://www.facebook.com/messages/t/1", "https://www.facebook.com/",
                                 "https://facebook.com/messages/", "https://m.facebook.com/", "https://www.messenger.com/", "https://messenger.com/t/1",
                                 "https://fb.com/messages/", "https://www.fb.com/", "https://m.me/somebody", "https://fb.me/somebody",
                                 "https://outlook.live.com/mail/0/" })
    {
        const Service silent = service(u"custom"_s, QString::fromLatin1(address));
        QVERIFY2(!badges::isCounted(silent), address);
        for (const QString& title : { u"(2) anything"_s, u"(1) Messenger | Facebook"_s, u"(20+) Facebook"_s, u"Messenger | Facebook"_s, u"Slack | general | Acme"_s })
        {
            QCOMPARE(badges::parseTitle(title, silent), std::nullopt);
        }
    }
    for (const char* address : { "https://mail.google.com/mail/", "https://discord.com/app", "https://mail.yahoo.com/", "https://chat.example.com/" })
    {
        QVERIFY2(badges::isCounted(service(u"custom"_s, QString::fromLatin1(address))), address);
    }

    Service quiet = service(u"custom"_s, u"https://chat.example.com/"_s);
    QCOMPARE(badges::parseTitle(u"(2) anything"_s, quiet), std::optional<int>(2));
    quiet.badgeFromTitle = false;
    QCOMPARE(badges::parseTitle(u"(2) anything"_s, quiet), std::nullopt);
    QVERIFY(!badges::isCounted(quiet));
}

void CoreBadgesTest::onlyTheStartIsRead()
{
    // Matching repeats takes longer than linear time, so a page must not be able to hand over a title of megabytes.
    const Service site = service(u"custom"_s, u"https://chat.example.com/"_s);
    QCOMPARE(badges::parseTitle(u'(' + QString(400, u' ') + u"3) Chat"_s, site), std::optional<int>(3));
    QCOMPARE(badges::parseTitle(u'(' + QString(600, u' ') + u"3) Chat"_s, site), std::optional<int>(0));
    QCOMPARE(badges::parseTitle(u"(3) "_s + QString(5'000'000, u'('), site), std::optional<int>(3));

    for (const QString& address : { u"https://mail.yahoo.com/"_s, u"https://mail.proton.me/"_s, u"https://app.fastmail.com/"_s })
    {
        const Service mail = service(u"app-1"_s, address);
        for (const QChar filler : { u'(', u'1', u' ', u'|', u'-', u'a' })
        {
            for (const QString& start : { QString(), u"(3 unread) - "_s, u"(3) Inbox "_s }) { badges::parseTitle(start + QString(100'000, filler), mail); }
        }
        // Too long to see its end: no claim.
        QCOMPARE(badges::parseTitle(QString(100'000, u'x') + u" - Yahoo Mail"_s, mail), std::nullopt);
    }
}

void CoreBadgesTest::mailProviders_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<QString>("title");
    QTest::addColumn<int>("expected");

    const auto rows = [](const char* address, std::initializer_list<std::pair<QString, int>> titles)
    {
        for (const auto& [title, expected] : titles)
        {
            QTest::newRow(qPrintable(title + u" @ "_s + QString::fromLatin1(address))) << QString::fromLatin1(address) << title << expected;
        }
    };
    rows("https://mail.yahoo.com/d/folders/1", {
        { u"(16 unread) - name@example.com - Yahoo Mail"_s, 16 },
        { u"(1,204 unread) - name@example.com - Yahoo Mail"_s, 1204 },
        { u"(1\u202F204 non lus) - name@example.com - Yahoo Mail"_s, 1204 },
        { u"(20 correos no leídos) - name@example.com - Yahoo Mail"_s, 20 },
        { u"(3 непрочитанных) - name@example.com - Yahoo Mail"_s, 3 },
        { u"(0 unread) - name@example.com - Yahoo Mail"_s, 0 },
        { u"(295 messages) - name@example.com - Yahoo Mail"_s, 0 },      // Perhaps all there are.
        { u"(295) - name@example.com - Yahoo Mail"_s, 0 },
        { u"(50 off) Big sale - Yahoo Mail"_s, 0 },                      // Subjects.
        { u"(50 unread) Big sale - Yahoo Mail"_s, 0 },
        { u"name@example.com - Yahoo Mail"_s, 0 },
        { u"Yahoo Mail"_s, 0 },
        { u"(3 unread) - name@example.com - AOL Mail"_s, Nothing },
        { u"(3) Something"_s, Nothing },
        { u"Yahoo"_s, Nothing },
        { u"Not Yahoo Mail"_s, Nothing },
    });
    rows("https://mail.aol.com/", {
        { u"(3 unread) - name@example.com - AOL Mail"_s, 3 },
        { u"AOL Mail (295)"_s, Nothing },
        { u"(3 unread) - name@example.com - Yahoo Mail"_s, Nothing },
    });
    rows("https://mail.proton.me/u/0/inbox", {
        { u"(3) Inbox | name@example.com | Proton Mail"_s, 3 },
        { u"(1.204) Posteingang | name@example.com | Proton Mail"_s, 1204 },
        { u"Inbox | name@example.com | Proton Mail"_s, 0 },
        { u"(3) Inbox | Proton Mail"_s, 3 },
        { u"Proton Mail"_s, 0 },
        { u"(7) Spam | name@example.com | Proton Mail"_s, Nothing },
        { u"Spam | name@example.com | Proton Mail"_s, Nothing },
        { u"(7) Inbox zero | name@example.com | Proton Mail"_s, Nothing },
        { u"(9) Inbox | a | b | Proton Mail"_s, Nothing },                 // Nobody knows such a title.
        { u"(3) Inbox | name@example.com | Proton Mail Bridge"_s, Nothing },
        { u"(3) Inbox"_s, Nothing },
        { u"(9) Primary | name@example.com | Proton Mail"_s, Nothing },    // Gmail's word.
    });
    rows("https://app.fastmail.com/mail/Inbox/", {
        { u"(3) Inbox – Fastmail"_s, 3 },
        { u"(3) Inbox"_s, 3 },
        { u"(3) Inbox | name@example.com"_s, 3 },
        { u"Inbox — Fastmail"_s, 0 },
        { u"(9) Archive – Fastmail"_s, Nothing },
        { u"(3) Inbox zero tips – Fastmail"_s, Nothing },
        { u"(3) Inbox – name@example.com – Fastmail"_s, 3 },
        { u"(5) Inbox – zero tips"_s, Nothing },                          // Subjects.
        { u"(5) Inbox – zero tips – Fastmail"_s, Nothing },
        { u"(5) Inbox - about Fastmail"_s, Nothing },
        { u"(2026) Inbox - annual report"_s, Nothing },
        { u"(5) Primary - why it matters"_s, Nothing },
        { u"(9) Primary"_s, Nothing },
        { u"(5) Inbox – a – b – Fastmail"_s, Nothing },
        { u"Fastmail"_s, Nothing },
    });
    for (const char* quiet : { "https://outlook.live.com/mail/0/", "https://outlook.office.com/mail/", "https://outlook.cloud.microsoft/mail/",
                               "https://www.icloud.com/mail/", "https://www.gmx.net/", "https://web.de/" })
    {
        rows(quiet, { { u"(3) anything"_s, Nothing }, { u"Mail - Name - Outlook"_s, Nothing }, { u"Inbox (3) | Mail"_s, Nothing } });
    }
    rows("https://mail.google.com/mail/", { { u"Inbox (3) - name@example.com - Gmail"_s, 3 }, { u"Primary (4) - name@example.com - Gmail"_s, 4 } });
    // Look-alikes are any other site.
    rows("https://mail.yahoo.com.evil.example/", { { u"(16 unread) - name@example.com - Yahoo Mail"_s, 0 } });
}

/** Upper or lower case and marks for the direction of writing change nothing. */
void CoreBadgesTest::mailProviders()
{
    QFETCH(QString, address);
    QFETCH(QString, title);
    QFETCH(int, expected);
    Service mail = service(u"app-1"_s, address);
    QString marked;
    for (const QChar c : title) { marked += c; if (c != u' ') { marked += u"\u200E\u2069"; } }
    QCOMPARE(badges::parseTitle(title, mail).value_or(Nothing), expected);
    QCOMPARE(badges::parseTitle(title.toUpper(), mail).value_or(Nothing), expected);
    QCOMPARE(badges::parseTitle(title.toLower(), mail).value_or(Nothing), expected);
    if (address != "https://mail.google.com/mail/"_L1 && !address.contains(u"evil"_s))
    {
        QCOMPARE(badges::parseTitle(marked, mail).value_or(Nothing), expected);
    }
    mail.badgeFromTitle = false;
    QCOMPARE(badges::parseTitle(title, mail), std::nullopt);
}

void CoreBadgesTest::format()
{
    QCOMPARE(badges::format(7), u"7"_s);
    QCOMPARE(badges::format(99), u"99"_s);
    QCOMPARE(badges::format(100), u"99+"_s);
    QCOMPARE(badges::format(0), QString());
    QCOMPARE(badges::format(-3), QString());
}

QTEST_GUILESS_MAIN(CoreBadgesTest)
#include "tst_core_badges.moc"
