/**
 * @file Badges.cpp
 * @brief Title formats. The title is page text: only its start is read, so a page cannot make matching slow.
 */
#include "core/Badges.h"

#include "core/Catalog.h"

#include <QRegularExpression>

#include <algorithm>
#include <iterator>

namespace hub::badges
{

using namespace Qt::StringLiterals;

namespace
{

constexpr int MaxCount = 99999;
constexpr qsizetype MaxTitle = 512;

enum class Format { Gmail, Leading, None, Generic };

QRegularExpression pattern(const QString& text)
{
    // Unicode properties: French Gmail groups digits with a narrow no-break space, which \s must match.
    return QRegularExpression(text, QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
}

/** "1,234", "1.234" and "1 234" are all 1234. */
int toCount(QStringView digits)
{
    int count = 0;
    for (const QChar c : digits)
    {
        if (c >= u'0' && c <= u'9') { count = std::min(MaxCount, count * 10 + (c.unicode() - u'0')); }
    }
    return count;
}

/** "(3) Discord | #general", "[12] Chat", "(99+) WhatsApp". */
QRegularExpressionMatch matchLeading(const QString& title)
{
    static const QRegularExpression leading = pattern(uR"(^\s*[(\[]\s*([0-9][0-9.,\s]*)\+?\s*[)\]])"_s);
    return leading.match(title);
}

/** Titles some apps flash while a message is waiting. They say nothing about the count. */
bool isTransient(const QString& title)
{
    static const QRegularExpression transient = pattern(
        uR"(\bmessaged you\b|\bsent (?:you )?an? \w+|\bis calling\b|\bcalling you\b|\bnew messages?\b|\bwants to\b)"_s);
    return transient.match(title).hasMatch();
}

std::optional<int> zeroUnlessTransient(const QString& title)
{
    return isTransient(title) ? std::nullopt : std::optional<int>(0);
}

bool isInboxLabel(const QString& label)
{
    static constexpr QStringView labels[] {
        u"inbox", u"posteingang", u"boîte de réception", u"recibidos", u"bandeja de entrada", u"posta in arrivo",
        u"caixa de entrada", u"postvak in", u"inkorgen", u"indbakke", u"innboks", u"saapuneet", u"odebrane",
        u"doručená pošta", u"входящие", u"受信トレイ", u"收件箱", u"받은편지함",
    };
    const QString lower = label.trimmed().toLower();
    return std::ranges::any_of(labels, [&](QStringView entry) { return lower == entry; });
}

/** "<label> (n) - <account> - Gmail", or without "(n)" when nothing is unread. A thread or another label can carry any
 *  number, so only the inbox is trusted. "Primary" is what Gmail calls the first part of its own. */
std::optional<int> parseGmail(const QString& title)
{
    const auto isInbox = [](const QString& text) { return isInboxLabel(text) || text.compare("primary"_L1, Qt::CaseInsensitive) == 0; };
    static const QRegularExpression counted = pattern(uR"(^(.+?)\s*\(([0-9][0-9.,\s]*)\)$)"_s);
    const QString label = title.section(u" - "_s, 0, 0).trimmed();
    const QRegularExpressionMatch match = counted.match(label);
    if (match.hasMatch()) { return isInbox(match.captured(1).trimmed()) ? std::optional<int>(toCount(match.capturedView(2))) : std::nullopt; }
    return isInbox(label) ? std::optional<int>(0) : std::nullopt;
}

/** Discord, Teams and WhatsApp put the count first and drop it when everything is read. */
std::optional<int> parseLeading(const QString& title)
{
    const QRegularExpressionMatch match = matchLeading(title);
    return match.hasMatch() ? std::optional<int>(toCount(match.capturedView(1))) : zeroUnlessTransient(title);
}

/** "[2026] Roadmap", "(2024) Annual review": a year in brackets, not an unread count. */
bool looksLikeYear(const QRegularExpressionMatch& match)
{
    const QStringView digits = match.capturedView(1).trimmed();
    const bool plain = std::ranges::all_of(digits, [](QChar c) { return c >= u'0' && c <= u'9'; });
    const int year = toCount(digits);
    return !match.capturedView(0).contains(u'+') && plain && digits.size() == 4 && year >= 1900 && year <= 2100;
}

/** "(212) 555-0100", as a phone number is written in America, and what a page of texts may well be called: an area code, not a count. */
bool looksLikePhone(const QString& title)
{
    static const QRegularExpression phone = pattern(uR"(^\s*\([0-9]{3}\)\s*[0-9]{3}[-.\s\x{2010}-\x{2015}][0-9]{4}\b)"_s);
    return phone.match(title).hasMatch();
}

std::optional<int> parseGeneric(const QString& title)
{
    static const QRegularExpression inbox = pattern(uR"(^\s*inbox\s*\(([0-9][0-9.,\s]*)\))"_s);
    const QRegularExpressionMatch leading = matchLeading(title);
    if (leading.hasMatch() && !looksLikeYear(leading) && !looksLikePhone(title)) { return toCount(leading.capturedView(1)); }
    const QRegularExpressionMatch counted = inbox.match(title);
    return counted.hasMatch() ? std::optional<int>(toCount(counted.capturedView(1))) : zeroUnlessTransient(title);
}

/** Yahoo's and AOL's own word for it, in the languages of their sites. "(295 messages)" may be all there are. */
bool saysUnread(const QString& words)
{
    static constexpr QStringView stems[] {
        u"unread", u"no leíd", u"ungelesen", u"non lu", u"non lett", u"não lid", u"ongelezen", u"oläst", u"ulæst", u"ulest", u"lukemat",
        u"nieprzeczytan", u"nepřečten", u"непрочитан", u"未読", u"未读", u"未讀",
    };
    return std::ranges::any_of(stems, [&](QStringView stem) { return words.contains(stem, Qt::CaseInsensitive); });
}

/**
 * "(16 unread) - name@example.com - Yahoo Mail". Any other title of the app itself, such as an open message, counts as
 * nothing unread: if the format ever changes, no number is better than the last one for ever.
 */
std::optional<int> parseUnread(const QString& title, const QString& app)
{
    static const QRegularExpression counted = pattern(uR"(^\(([0-9][0-9.,\s]*)\s([^()]{1,40})\) - \S+@\S+$)"_s);
    const QString ending = u" - "_s + app;
    if (title.compare(app, Qt::CaseInsensitive) == 0) { return 0; }
    if (!title.endsWith(ending, Qt::CaseInsensitive)) { return std::nullopt; }
    const QRegularExpressionMatch match = counted.match(title.chopped(ending.size()));
    return match.hasMatch() && saysUnread(match.captured(2)) ? toCount(match.capturedView(1)) : 0;
}

/** "(3) Inbox" and "Inbox". Another folder's number is not what the rail shows. */
std::optional<int> parseCountedInbox(const QString& folder)
{
    static const QRegularExpression counted = pattern(uR"(^(?:\(([0-9][0-9.,\s]*)\)\s*)?(.+)$)"_s);
    const QRegularExpressionMatch match = counted.match(folder);
    return match.hasMatch() && isInboxLabel(match.captured(2)) ? std::optional<int>(toCount(match.capturedView(1))) : std::nullopt;
}

/** "(3) Inbox | name@example.com | Proton Mail". */
std::optional<int> parseInboxBar(const QString& title, const QString& app)
{
    const QStringList parts = title.split(u" | "_s);
    if (parts.size() > 3 || parts.last().trimmed().compare(app, Qt::CaseInsensitive) != 0) { return std::nullopt; }
    return parts.size() == 1 ? std::optional<int>(0) : parseCountedInbox(parts.first().trimmed());
}

/** "(3) Inbox – Fastmail" with any dash or bar, a mail address between the two, or nothing behind the folder. Any other words
 *  there can be a message's, and a stranger chose those. */
std::optional<int> parseInboxFirst(const QString& title, const QString& app)
{
    static const QRegularExpression separator = pattern(uR"(\s+[|–—-]\s+)"_s);
    static const QRegularExpression mailAddress = pattern(uR"(^\S+@\S+$)"_s);
    const QStringList parts = title.split(separator);
    const QStringList rest = parts.sliced(1);
    const bool named = !rest.isEmpty() && rest.last().compare(app, Qt::CaseInsensitive) == 0;
    const qsizetype between = rest.size() - (named ? 1 : 0);
    if (between > 1 || (between == 1 && !mailAddress.match(rest.first()).hasMatch())) { return std::nullopt; }
    return parseCountedInbox(parts.first());
}

/** Marks for the direction of writing can stand anywhere and mean nothing here. */
QString withoutMarks(QString text)
{
    text.removeIf([](QChar c)
    {
        const char16_t u = c.unicode();
        return u == 0x061C || u == 0x200E || u == 0x200F || (u >= 0x202A && u <= 0x202E) || (u >= 0x2066 && u <= 0x2069);
    });
    return text.trimmed();
}

/** Decided by address, so a second Gmail account added as a custom app is read like the first. For apps whose row in the
 *  catalog leaves it open, and addresses without a row. */
Format formatFor(const Service& service)
{
    const QString host = service.url.host().toLower();
    const auto isOn = [&](QLatin1StringView domain)
    {
        return host == domain || (host.endsWith(domain) && host.at(host.size() - domain.size() - 1) == u'.');
    };
    if (host == "mail.google.com"_L1 || (host.isEmpty() && service.id == "gmail"_L1)) { return Format::Gmail; }
    // The number in Facebook's titles has its own notifications in it, on the page with the messages as well. Its other addresses lead there.
    static constexpr QLatin1StringView silent[] { "slack.com"_L1, "facebook.com"_L1, "messenger.com"_L1, "fb.com"_L1, "fb.me"_L1, "m.me"_L1 };
    if (std::ranges::any_of(silent, isOn) || (host.isEmpty() && service.id == "slack"_L1)) { return Format::None; }
    static constexpr QLatin1StringView leading[] { "discord.com"_L1, "teams.microsoft.com"_L1, "teams.live.com"_L1, "teams.cloud.microsoft"_L1,
                                                   "whatsapp.com"_L1 };
    return std::ranges::any_of(leading, isOn) ? Format::Leading : Format::Generic;
}

} // namespace

std::optional<int> parseTitle(const QString& title, const Service& service)
{
    const QString text = title.left(MaxTitle).trimmed();
    if (text.isEmpty() || !service.badgeFromTitle) { return std::nullopt; }
    const catalog::App* const app = catalog::forAddress(service.url);
    switch (app ? app->title : catalog::Title::AsBefore)
    {
    case catalog::Title::Gmail: return parseGmail(text);
    case catalog::Title::Unread: return parseUnread(withoutMarks(text), app->name);
    case catalog::Title::InboxBar: return parseInboxBar(withoutMarks(text), app->name);
    case catalog::Title::InboxFirst: return parseInboxFirst(withoutMarks(text), app->name);
    case catalog::Title::None: return std::nullopt;
    case catalog::Title::AsBefore: break;
    }
    switch (formatFor(service))
    {
    case Format::Gmail: return parseGmail(text);
    case Format::Leading: return parseLeading(text);
    case Format::Generic: return parseGeneric(text);
    case Format::None: break;
    }
    return std::nullopt;
}

bool isCounted(const Service& service)
{
    const catalog::App* const app = catalog::forAddress(service.url);
    const catalog::Title title = app ? app->title : catalog::Title::AsBefore;
    const bool hasFormat = title == catalog::Title::AsBefore ? formatFor(service) != Format::None : title != catalog::Title::None;
    return service.badgeFromTitle && hasFormat;
}

QString format(int count)
{
    if (count <= 0) { return QString(); }
    return count > 99 ? u"99+"_s : QString::number(count);
}

} // namespace hub::badges
