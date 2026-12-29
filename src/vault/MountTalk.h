/**
 * @file MountTalk.h
 * @brief What Comms Hub and its helper comms-hub-vault (Linux) say to each other, over a pair of sockets nobody else has.
 *
 * Comms Hub sends one Order, and the helper answers with one Report. From then on the socket stands for the other side: once Comms Hub's
 * end is closed, by the end of its process or because it starts itself again, the helper takes the folder away, writes what is still on
 * its way and ends. Until then Comms Hub, which keeps no key, may ask for the Order again: see VaultKeeper::keepInFile().
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace hub::mount
{

/** The helper's end, as it finds it. Its arguments: the encrypted folder, the file that keeps a second helper out, and the places where
 *  the folder may be shown. The first one that works is taken. */
constexpr int SocketNumber = 3;
constexpr std::uint32_t Version = 1;
constexpr std::size_t MostKeys = 16;

/** The program that may mount, only where a system puts it: PATH belongs to whoever has set it. The last one is for NixOS. */
constexpr const char* Fusermounts[] { "/usr/bin/fusermount3", "/bin/fusermount3", "/run/wrappers/bin/fusermount3" };

struct Order
{
    std::uint32_t version = Version;
    std::uint32_t count = 0;
    struct Key
    {
        std::uint32_t id;
        std::uint8_t bytes[32];
    } keys[MostKeys];                                       ///< The last one is for new files.
};

/** The only thing that Comms Hub says after the Order. */
constexpr char AskForOrder = 'k';

enum class Outcome : std::uint32_t
{
    Serving = 1,
    /** Another helper still has the folder: one whose Comms Hub has just ended, or hangs. */
    InUse,
    /** The folder can't be used. */
    BadFolder,
    NoFuse,                                                 ///< No /dev/fuse, or no right to it.
    NoFusermount,                                           ///< The program that may mount is not installed.
    Refused,                                                ///< It is, and has said no.
    OldKernel,                                              ///< Without the cache that a killed Comms Hub needs, see FolderServer.h.
};

struct Report
{
    std::uint32_t version = Version;
    Outcome outcome = Outcome::Refused;
    std::int32_t error = 0;                                 ///< An errno, or 0.
    std::uint32_t place = 0;                                ///< Which of the places it was.
    char said[240] {};                                      ///< In the words of fusermount3, when it has refused.
};

} // namespace hub::mount
