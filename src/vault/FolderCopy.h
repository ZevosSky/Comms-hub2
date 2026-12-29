/**
 * @file FolderCopy.h
 * @brief Copies a profile and compares the copy byte by byte: into the encrypted folder (TakeOver) and out of it again (GiveBack). Linux.
 *
 * What is downloaded again anyway is left out. Everything here waits for the disk.
 */
#pragma once

#include <QString>

#include <filesystem>
#include <functional>
#include <string>
#include <utility>

namespace hub
{

class FolderCopy
{
public:
    using Path = std::filesystem::path;

    /** `goOn` is asked again and again. False: stop where you are. */
    explicit FolderCopy(std::function<bool()> goOn) : m_goOn(std::move(goOn)) {}

    /** False: see error(). What is there so far is left. */
    bool copy(const Path& from, const Path& to) { return copy(from, to, 0); }
    /** Whether `to` has everything that was copied, as the disk gives it back: whatever is not there yet is best sent there before. */
    bool compare(const Path& from, const Path& to) { return compare(from, to, 0); }
    bool rename(const Path& from, const Path& to);
    /** Out of the way in one step. Deleting comes later and may break off. `root`: where `folder` is in. */
    bool throwAway(const Path& root, const Path& folder);

    void begin() { fail({}, 0); }                           ///< Forgets what went wrong so far.
    bool fail(const Path& path, int error);                 ///< Always false.
    bool isFull() const;                                    ///< That is why it did not work.
    QString why() const { return QString::fromStdString(m_why); }

    struct Size
    {
        qint64 bytes = 0;
        qint64 files = 0;
        int error = 0;                                      ///< Not 0: something could not be looked at, and there may be more.
        /** So much has to be free for a copy. The disk is never filled to the last byte: the browser wants to write as well. */
        qint64 needed() const { return bytes + files * PerFileBytes + SpareBytes; }
        Size& operator+=(const Size& more);
    };
    /** Of what would be copied. `any`: it is enough to know whether there is a file at all. */
    static Size sizeOf(const Path& folder, bool any = false) { return sizeOf(folder, any, 0); }
    static bool hasRoom(const Path& folder, qint64 bytes);
    /** Everything written so far. */
    bool syncDisk(const Path& folder);
    /** Which names are in it. Some network disks can't do that with folders, and nothing better is to be had there. */
    bool syncFolder(const Path& path);

    static bool isThere(const Path& path);                  ///< Also true when nobody can say.
    /** Whether this profile is to be deleted. Not when nobody can say. */
    static bool isMarked(const Path& profile);
    static Path pathOf(const QString& path);
    /** A folder, or what a link leads to. `error`: nobody can say what it is. */
    static std::filesystem::file_type kindOf(const std::filesystem::directory_entry& entry, int& error);
    /** The engine never makes a profile with a dot in its name. What lies between them has one. */
    static bool isProfileName(const std::string& name) { return !name.empty() && name.find('.') == std::string::npos; }

    /** An empty file with this name in a profile: it is to be deleted. The engine does the same. */
    static constexpr const char* DeleteMark = "delete-me";
    static constexpr const char* Trash = ".trash";

private:
    static constexpr qint64 SpareBytes = 200 * 1024 * 1024;
    static constexpr qint64 PerFileBytes = 8192;            ///< What a file takes beyond its contents, encrypted or not, at most.

    static bool isLeftOut(const Path& name, int depth);
    static Size sizeOf(const Path& folder, bool any, int depth);
    bool copy(const Path& from, const Path& to, int depth);
    bool copyFile(const Path& from, const Path& to);
    bool compare(const Path& from, const Path& to, int depth);
    bool compareFile(const Path& from, const Path& to);

    const std::function<bool()> m_goOn;
    int m_error = 0;
    std::string m_why;
};

} // namespace hub
