/**
 * @file EngineAge.h
 * @brief What follows from the security fixes of a web engine: whether it lacks some, told from what this version of Comms Hub was made with,
 *        and which version Slack is told. Nobody is asked.
 */
#pragma once

#include "core/Types.h"

#include <QDate>
#include <QString>
#include <QStringView>

namespace hub
{

/** An engine as good as the one of the release is good enough for this long. New holes in Chromium become known every week. */
constexpr int EngineGoodForDays = 90;

/**
 * `fixes`: up to which Chromium the engine has the security fixes, "158.0.8127.89". `known` is the same of the engine that this
 * version of Comms Hub was made with, built on the day `since`. An engine says no date itself: of one with newer fixes than
 * `known` nobody can tell how old it is, so it counts as good.
 */
bool lacksSecurityFixes(QStringView fixes, QStringView known, QDate since, QDate today);

/**
 * The user agent for an app's pages. `own`: the engine's, "... Chrome/140.0.0.0 Safari/537.36". `fixes` as above.
 *
 * Slack's sign-in turns the engine away as too old by the number in this text alone: the client hints can go on naming the engine's own. So an
 * app whose address is on Slack's site, and no other, is told the number up to which the engine has the security fixes, if that is higher. It
 * says nothing of the features: those are still the ones of the engine's own number. Gmail, Calendar and Tasks share a profile and are never
 * told it, whatever address they have been given.
 */
QString userAgentFor(const Service& service, const QString& own, QStringView fixes);

} // namespace hub
