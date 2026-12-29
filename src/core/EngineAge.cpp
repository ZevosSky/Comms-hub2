/**
 * @file EngineAge.cpp
 * @brief See EngineAge.h.
 */
#include "core/EngineAge.h"

#include <QRegularExpression>
#include <QVersionNumber>

using namespace Qt::StringLiterals;

namespace hub
{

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
    if (service.id != "slack"_L1) { return own; }           // Only the built-in app can have this id.
    static const QRegularExpression chrome(u"\\bChrome/(\\d+)"_s);
    const QRegularExpressionMatch version = chrome.match(own);
    const int fixed = QVersionNumber::fromString(fixes).majorVersion(); // 0 for what is no version.
    if (!version.hasMatch() || version.capturedView(1).toInt() >= fixed) { return own; }
    return QString(own).replace(version.capturedStart(1), version.capturedLength(1), QString::number(fixed));
}

} // namespace hub
