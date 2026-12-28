/**
 * @file SpareSignIns.h
 * @brief Copies of the sign-ins for as long as a new version may still have to go back.
 *
 * A newer browser engine may change how the cookies are stored. An older one that finds such a file throws it away, and with it every
 * sign-in. Only the archive for Linux can go back to another engine by itself: on Windows it is Edge, whichever version runs.
 */
#pragma once

#include <QString>

namespace hub::spare
{

/** Before the engine opens anything, in each start of a version that is on trial. `before`: the version it would go back to. */
void keep(const QString& profilesFolder, const QString& before);
/**
 * Before the engine opens anything, in every other start. Copies for `own` version mean that the newer one has failed: they take the
 * place of what it has changed beyond recognition. All others are not needed any more.
 */
void settle(const QString& profilesFolder, const QString& own);

} // namespace hub::spare
