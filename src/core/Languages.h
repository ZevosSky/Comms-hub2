/**
 * @file Languages.h
 * @brief Which languages web sites are told, made from those of the system.
 */
#pragma once

#include <QString>
#include <QStringList>

namespace hub
{

/**
 * What a site is told, best first: "de-AT", "de", "en-US", "en". `system` is what QLocale::uiLanguages() has with dashes: "de-Latn-AT",
 * "de-AT", "de-Latn", "de".
 *
 * Qt names the writing everywhere. Browsers do not where it goes without saying, and a site that compares names does not find "en-Latn-US" in
 * its list. It stays where the rest of the name would mean another one: "sr-Latn". For Chinese the web says it by the region, zh-CN or zh-TW.
 *
 * English comes last, as Chrome has it in most of its languages: a site without any of the others would take its own.
 */
QStringList languagesForSites(const QStringList& system);

/** The header Accept-Language for them: "de-AT,de;q=0.9,en-US;q=0.8,en;q=0.7". Without the numbers the first would be wanted no more than the last. */
QString acceptLanguage(const QStringList& languages);

} // namespace hub
