/**
 * @file VaultQuestion.h
 * @brief What is encrypted can't be opened, and no engine may start. The user decides how to go on, and there always is a way.
 *
 * It happens to honest people: an administrator has set a new password for the account, the folder was copied to another PC, the keyring was
 * reset, a file is damaged. Whoever only read "could not start" then would never get into the program again.
 */
#pragma once

#include <QString>

namespace hub
{

class ProfileVault;

/** "Start afresh" gives the encrypted folder another name and deletes nothing: whoever finds the key again gives it back its old one.
 *  True: open the vault once more. False: the program ends. */
bool askAboutVault(const ProfileVault& vault);

} // namespace hub
