/**
 * @file LastOpened.h
 * @brief Keeps a new Edge from opening the profiles of the last one by itself.
 *
 * In a file for all profiles Edge has a list of those that are open, and the name of the one that was used last. The next Edge opens every one
 * of the list at its start, or the last one if the list is empty. After an end by force this was seen on Windows with Edge 158
 * (tests/lab/disk_lab.cpp, questions C and N):
 *  - Edge has the files of an app that nobody has asked for, and gives them back only after the first page of that app has closed. Until now
 *    whoever opened the app waited ten seconds for them.
 *  - If the app is encrypted at that moment, its folder is not there. Edge makes it anew, without any sign-in, and won't let go of it.
 * With neither a list nor a name it opens the profile "Default", which no app has.
 */
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace hub
{

/** The same text without both. Nothing: neither is there, or this is not what we know. */
std::optional<QByteArray> withoutLastOpened(const QByteArray& localState);

/** Before a browser starts for this folder, and never while one runs. In this file lies the key of all cookies, so it is written only when
 *  it has to be, in one step, and nothing else in it may change. False: a list is there, and somebody else has the file, so once more may help.
 *  True as well if there is nothing to forget, or nothing that we know. */
bool forgetLastOpened(const QString& userDataFolder);

} // namespace hub
