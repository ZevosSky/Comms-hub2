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
    const auto messenger = [&](const QString& title, int expected) { row(u"messenger"_s, u"https://www.facebook.com/messages/"_s, title, expected); };
    messenger(u"(1) Messenger | Facebook"_s, 1);
    messenger(u"Messenger | Facebook"_s, 0);
    messenger(u"Bob Smith messaged you"_s, Nothing);
    messenger(u"Bob sent you a message"_s, Nothing);
    messenger(u"Bob sent an attachment"_s, Nothing);
    messenger(u"New Messages!"_s, Nothing);
    messenger(u"Newsmessages"_s, 0);
    const auto teams = [&](const QString& title, int expected) { row(u"teams"_s, u"https://teams.microsoft.com/v2/"_s, title, expected); };
    teams(u"(2) Chat | Microsoft Teams"_s, 2);
    teams(u"Chat | Microsoft Teams"_s, 0);
    teams(u"Alice is calling"_s, Nothing);
    row(u"teams"_s, u"https://teams.cloud.microsoft/"_s, u"(2026) Chat"_s, 2026);
    row(u"custom"_s, u"https://web.whatsapp.com/"_s, u"(4) WhatsApp"_s, 4);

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
    // The format is chosen by host, and a look-alike host is just another site.
    row(u"custom"_s, u"https://notdiscord.com/"_s, u"(2026) Chat"_s, 0);
    row(u"custom"_s, u"https://discord.com.example.org/"_s, u"(2026) Chat"_s, 0);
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
    const Service slack = service(u"slack"_s, u"https://app.slack.com/client"_s);
    QCOMPARE(badges::parseTitle(u"Slack | general | Acme"_s, slack), std::nullopt);
    QCOMPARE(badges::parseTitle(u"(2) anything"_s, slack), std::nullopt);

    Service quiet = service(u"custom"_s, u"https://chat.example.com/"_s);
    QCOMPARE(badges::parseTitle(u"(2) anything"_s, quiet), std::optional<int>(2));
    quiet.badgeFromTitle = false;
    QCOMPARE(badges::parseTitle(u"(2) anything"_s, quiet), std::nullopt);
}

void CoreBadgesTest::onlyTheStartIsRead()
{
    // Matching repeats takes longer than linear time, so a page must not be able to hand over a title of megabytes.
    const Service site = service(u"custom"_s, u"https://chat.example.com/"_s);
    QCOMPARE(badges::parseTitle(u'(' + QString(400, u' ') + u"3) Chat"_s, site), std::optional<int>(3));
    QCOMPARE(badges::parseTitle(u'(' + QString(600, u' ') + u"3) Chat"_s, site), std::optional<int>(0));
    QCOMPARE(badges::parseTitle(u"(3) "_s + QString(5'000'000, u'('), site), std::optional<int>(3));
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
