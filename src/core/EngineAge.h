/**
 * @file EngineAge.h
 * @brief Whether a web engine lacks security fixes, told from what this version of Comms Hub was made with. Nobody is asked.
 */
#pragma once

#include <QDate>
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

} // namespace hub
