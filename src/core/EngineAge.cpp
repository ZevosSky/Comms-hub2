/**
 * @file EngineAge.cpp
 * @brief See EngineAge.h.
 */
#include "core/EngineAge.h"

#include "core/ConfigStore.h"

#include <QRegularExpression>
#include <QVersionNumber>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/** Not by a part of the text: "evilslack.com" and "slack.com.example" belong to others, and over http anybody can answer for it. */
bool isSlack(const QUrl& address)
{
    QString host = address.host(QUrl::FullyEncoded).toLower();
    if (host.endsWith(u'.')) { host.chop(1); }
    return address.scheme() == "https"_L1 && (host == "slack.com"_L1 || host.endsWith(".slack.com"_L1));
}

/** One profile has one user agent, so what one of these apps is told the pages of the others are told too, in the middle of their lives. */
bool sharesProfile(const Service& service)
{
    return std::ranges::count(builtInServices(), profileOf(service.id), [](const Service& one) { return profileOf(one.id); }) > 1;
}

} // namespace

bool lacksSecurityFixes(QStringView fixes, QStringView known, QDate since, QDate today)
{
    const auto has = QVersionNumber::fromString(fixes);
    const auto wanted = QVersionNumber::fromString(known);
    if (has.isNull() || wanted.isNull() || has > wanted) { return false; }
    return has < wanted || (since.isValid() && since.daysTo(today) > EngineGoodForDays);
}

QString userAgentFor(const Service& service, const QString& own, QStringView fixes)
{
    if (!service.userAgent.isEmpty()) { return service.userAgent; }
    if (!isSlack(service.url) || sharesProfile(service)) { return own; }
    static const QRegularExpression chrome(u"\\bChrome/(\\d+)"_s);
    const QRegularExpressionMatch version = chrome.match(own);
    const int fixed = QVersionNumber::fromString(fixes).majorVersion(); // 0 for what is no version.
    if (!version.hasMatch() || version.capturedView(1).toInt() >= fixed) { return own; }
    return QString(own).replace(version.capturedStart(1), version.capturedLength(1), QString::number(fixed));
}

} // namespace hub
