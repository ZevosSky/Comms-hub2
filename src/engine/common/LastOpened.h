/**
 * @file LastOpened.h
 * @brief Keeps a new Edge from opening the profiles of the last one by itself.
 *
 * Edge has a list of the profiles that are open, in a file for all of them. The next Edge opens every one of these at its start. After a
 * proper end the list is empty. After one by force it is not, and then (measured on Windows with Edge 158, tests/lab/disk_lab.cpp, question C):
 *  - Edge has the files of an app that nobody has asked for, and gives them back only after the first page of that app has closed. Until now
 *    whoever opened the app waited ten seconds for them.
 *  - If the app is encrypted at that moment, its folder is not there. Edge makes it anew, without any sign-in, and won't let go of it.
 * With an empty list it does neither, and every app finds its sign-in.
 */
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace hub
{

/** The same text with an empty list. Nothing: the list is empty, there is none, or this is not what we know. */
std::optional<QByteArray> withoutLastOpened(const QByteArray& localState);

/** Before a browser starts for this folder, and never while one runs. In this file lies the key of all cookies, so it is written only when
 *  the list is not empty, in one step, and nothing else in it may change. */
void forgetLastOpened(const QString& userDataFolder);

} // namespace hub
