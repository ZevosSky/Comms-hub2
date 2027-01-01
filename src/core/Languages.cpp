/**
 * @file Languages.cpp
 * @brief See Languages.h.
 */
#include "core/Languages.h"

#include <QLocale>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

constexpr int MaxLanguages = 10; // So many numbers there are, from 1 down to 0.1.

/** One of Qt's names as sites know it. Empty for what names no language: "C", or "eo-UTF", which Qt makes of "eo.UTF-8". */
QString nameForSites(const QString& name)
{
    static const QRegularExpression shape(u"^([a-z]{2,3})(-[A-Z][a-z]{3})?(-[A-Z]{2}|-[0-9]{3})?$"_s);
    const QRegularExpressionMatch parts = shape.match(name);
    if (!parts.hasMatch() || !parts.hasCaptured(2)) { return parts.captured(); }
    const QString plain = parts.captured(1) + parts.captured(3);
    if (QLocale(plain).script() == QLocale(name).script()) { return plain; }
    if (parts.capturedView(1) == "zh"_L1) { return parts.capturedView(2) == "-Hant"_L1 ? u"zh-TW"_s : u"zh-CN"_s; }
    return parts.captured();
}

} // namespace

QStringList languagesForSites(const QStringList& system)
{
    const QString american = u"en-US"_s;
    const QString english = u"en"_s;
    QStringList told;
    const auto tell = [&told](const QString& language)
    {
        if (!language.isEmpty() && !told.contains(language)) { told.append(language); }
    };
    for (const QString& name : system)
    {
        const QString language = nameForSites(name);
        tell(language);
        if (language == "nb"_L1 || language == "nn"_L1) { tell(u"no"_s); } // Many sites know Norwegian only by this name.
    }
    told = told.first(qMin(told.size(), MaxLanguages - 2));
    if (!told.contains(american)) { told.insert(told.contains(english) ? told.indexOf(english) : told.size(), american); }
    tell(english);
    return told;
}

QString acceptLanguage(const QStringList& languages)
{
    QStringList parts;
    for (const QString& language : languages)
    {
        const qsizetype tenths = qMax<qsizetype>(10 - parts.size(), 1);
        parts.append(tenths == 10 ? language : u"%1;q=0.%2"_s.arg(language).arg(tenths));
    }
    return parts.join(u',');
}

} // namespace hub
