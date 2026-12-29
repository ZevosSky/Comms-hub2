/**
 * @file PrivateFile.h
 * @brief Small files that nobody else may read and that are whole at any time, also after a power cut.
 */
#pragma once

#include "engine/common/SecretText.h"

#include <QByteArrayView>
#include <QString>

#include <string>

namespace hub
{

/** Bytes that are overwritten when they go. Longer than the few that lie in the object itself. */
using SecretBytes = std::basic_string<char, std::char_traits<char>, WipingAllocator<char>>;

/** Creates the folder for this user alone, and what is missing above it. An existing one is left as it is. */
bool makePrivateFolder(const QString& path);

/** So that no power cut brings back what was renamed or deleted in it. */
void sendFolderToDisk(const QString& path);

/** Beside it first, to the disk, in its place, and the folder to the disk as well. False: what was there before is still there.
 *  True: it has been read again and is the same. Waits for the disk, on a slow one for seconds. */
bool writePrivateFile(const QString& path, QByteArrayView bytes);

enum class FileReading { Ok, Missing, Failed };

/** `limit`: more is a failure. So is everything that is not a file. */
FileReading readPrivateFile(const QString& path, qsizetype limit, SecretBytes& bytes);

/** True when it is gone, whoever has done that. */
bool deletePrivateFile(const QString& path);

} // namespace hub
