/**
 * @file Badges.cpp
 * @brief Title formats. The title is page text: only its start is read, so a page cannot make matching slow.
 */
#include "core/Badges.h"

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

/** "(3) Discord | #general", "[12] Chat", "(99+) Messenger". */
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
        u"inbox", u"primary", u"posteingang", u"boîte de réception", u"recibidos", u"bandeja de entrada", u"posta in arrivo",
        u"caixa de entrada", u"postvak in", u"inkorgen", u"indbakke", u"innboks", u"saapuneet", u"odebrane",
        u"doručená pošta", u"входящие", u"受信トレイ", u"收件箱", u"받은편지함",
    };
    const QString lower = label.trimmed().toLower();
    return std::ranges::any_of(labels, [&](QStringView entry) { return lower == entry; });
}

/** "<label> (n) - <account> - Gmail", or without "(n)" when nothing is unread. A thread or another label can carry any
 *  number, so only the inbox is trusted. */
std::optional<int> parseGmail(const QString& title)
{
    static const QRegularExpression counted = pattern(uR"(^(.+?)\s*\(([0-9][0-9.,\s]*)\)$)"_s);
    const QString label = title.section(u" - "_s, 0, 0).trimmed();
    const QRegularExpressionMatch match = counted.match(label);
    if (match.hasMatch()) { return isInboxLabel(match.captured(1)) ? std::optional<int>(toCount(match.capturedView(2))) : std::nullopt; }
    return isInboxLabel(label) ? std::optional<int>(0) : std::nullopt;
}

/** Discord, Messenger, Teams and WhatsApp put the count first and drop it when everything is read. */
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

std::optional<int> parseGeneric(const QString& title)
{
    static const QRegularExpression inbox = pattern(uR"(^\s*inbox\s*\(([0-9][0-9.,\s]*)\))"_s);
    const QRegularExpressionMatch leading = matchLeading(title);
    if (leading.hasMatch() && !looksLikeYear(leading)) { return toCount(leading.capturedView(1)); }
    const QRegularExpressionMatch counted = inbox.match(title);
    return counted.hasMatch() ? std::optional<int>(toCount(counted.capturedView(1))) : zeroUnlessTransient(title);
}

/** Decided by address, so a second Gmail account added as a custom app is read like the first. */
Format formatFor(const Service& service)
{
    const QString host = service.url.host().toLower();
    const auto isOn = [&](QLatin1StringView domain)
    {
        return host == domain || (host.endsWith(domain) && host.at(host.size() - domain.size() - 1) == u'.');
    };
    if (host == "mail.google.com"_L1 || (host.isEmpty() && service.id == "gmail"_L1)) { return Format::Gmail; }
    if (isOn("slack.com"_L1) || (host.isEmpty() && service.id == "slack"_L1)) { return Format::None; }
    static constexpr QLatin1StringView leading[] { "discord.com"_L1, "facebook.com"_L1, "messenger.com"_L1, "teams.microsoft.com"_L1,
                                                   "teams.live.com"_L1, "teams.cloud.microsoft"_L1, "whatsapp.com"_L1 };
    return std::ranges::any_of(leading, isOn) ? Format::Leading : Format::Generic;
}

} // namespace

std::optional<int> parseTitle(const QString& title, const Service& service)
{
    const QString text = title.left(MaxTitle).trimmed();
    if (text.isEmpty() || !service.badgeFromTitle) { return std::nullopt; }
    switch (formatFor(service))
    {
    case Format::Gmail: return parseGmail(text);
    case Format::Leading: return parseLeading(text);
    case Format::Generic: return parseGeneric(text);
    case Format::None: break;
    }
    return std::nullopt;
}

QString format(int count)
{
    if (count <= 0) { return QString(); }
    return count > 99 ? u"99+"_s : QString::number(count);
}

} // namespace hub::badges
