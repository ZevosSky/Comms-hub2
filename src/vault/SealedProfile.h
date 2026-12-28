/**
 * @file SealedProfile.h
 * @brief A profile that is one encrypted file while its app sleeps. On Windows: Linux has TakeOver.h and VaultMount.h for that, and
 *        compiles this one only for its tests.
 *
 * WHAT LIES WHERE. The profile has its folder, as the browser wants it. Everything else lies beside each other, with the name of the
 * encrypted file and one of these endings:
 *
 * |              |                                                                                                       |
 * | ------------ | ----------------------------------------------------------------------------------------------------- |
 * | `.sealed`    | the profile, encrypted                                                                                |
 * | `.rest`      | the folder on its way into the file                                                                   |
 * | `.new`       | the file, half written                                                                                |
 * | `.coming`    | the folder, half written                                                                              |
 * | `.open`      | the file that the folder was made of, until the folder has proved good and is surely on the disk      |
 * | `.code`      | compiled scripts and the like, never encrypted: see the list at the top of SealedProfile.cpp          |
 * | `.over`      | what the browser wrote where the folder had been                                                      |
 * | `.failed`    | a folder that did not work: see goBack()                                                              |
 * | `.damaged`   | an encrypted file that could not be read: see setAside()                                              |
 * | `.slow`      | getting it back took longer than a second. How long is in it                                          |
 *
 * WHICH ONE COUNTS. No second truth is ever stored in another file. The first of these:
 *  1. The folder, if it has the file of the cookies. It comes and goes by a single renaming, so it is always whole. That holds for one
 *     that an older Comms Hub has made, too, and then it has the newer sign-in. Without cookies it is only what the browser has written
 *     after the end.
 *  2. `.sealed`.
 *  3. `.rest`, if it has the file of the cookies, which is the first one to be deleted, and only once `.sealed` is there.
 *  4. `.open`.
 * "The encrypted file counts if it is there" would throw away a sign-in made with an older Comms Hub in between.
 *
 * NOT EVERYTHING IS ON THE DISK when the folder gets its name, or an app would take seconds to wake: the caches consist of hundreds of
 * files, and waiting for the disk with each of them is what takes the time. To do it later is no way out. Whoever writes a file of the
 * profile to the disk has to open it for that, and the browser would be refused its cookies if it came just then. So
 *  - everything goes to the disk before the renaming but the files of the caches that are written once and never changed;
 *  - those are left to the system, which takes seconds for them. `.open` stays for SettleMs. If it is still there at the next start, the
 *    PC may have gone off in between. Then the next getBack() or putAway() compares, and what the system had not written (it would be
 *    zeros) is written again. Which files the browser has changed since shows in their times, and those are left alone.
 *
 * WHEN. tidy() at the start, for every profile. getBack() before the browser gets it. settle() SettleMs later, if the sign-in was there.
 * putAway() SealAfterMs after the last page has gone, unless isSlow(), and always at "Quit". The caller sees to it that no page has the
 * profile meanwhile, and that nobody opens one. All of them wait for the disk and belong on a thread of their own, for one profile one at
 * a time. Different profiles can be worked on at once.
 */
#pragma once

#include "vault/Disk.h"
#include "vault/SealedFile.h"

#include <QString>

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace hub
{

class SealedProfile
{
public:
    struct Places
    {
        QString folder;                                     ///< The profile, as the browser has it.
        QString beside;                                     ///< "<vault>/<app-id>", without an ending. On the same disk.
    };

    enum class Outcome
    {
        Done,
        NotNow,                                             ///< putAway(): somebody has a file of it open, or there is no profile yet.
        Stopped,                                            ///< putAway(): `goOn` has said so.
        NoRoom,                                             ///< `needed` bytes have to be free.
        Damaged,                                            ///< getBack(): the encrypted file cannot be read any more. See setAside().
        NoKey,                                              ///< getBack(): it needs a key that we don't have, or a later version. Hands off.
        Failed,                                             ///< `why` says more. Another try may work.
    };
    struct Result
    {
        Outcome outcome = Outcome::Done;
        std::uint64_t needed = 0;
        QString why;                                        ///< Of the system, in English.
    };

    /** For the log and the lab, in milliseconds. Of several threads it is the sum. */
    struct Cost
    {
        double all = 0;
        double reading = 0;                                 ///< Out of the encrypted file.
        double opening = 0;
        double writing = 0;
        double handingOver = 0;                             ///< To the disk.
        double closing = 0;
        double renaming = 0;
        int files = 0;
        std::uint64_t bytes = 0;
        int repaired = 0;                                   ///< Files that the system had not written before the PC went off.
    };

    static constexpr int SealAfterMs = 600'000;             ///< After its last page has gone.
    static constexpr int SettleMs = 300'000;                ///< Of a running PC. The system writes what it holds back within seconds.
    static constexpr int SlowMs = 1'000;
    static constexpr std::uint64_t SpareBytes = 200 * 1024 * 1024; ///< The disk is never filled to the last byte.

    SealedProfile(const Places& places, MasterKeys keys);

    // These five are quick, and right as long as none of the others is running.
    /** getBack() has something to do, and before that no page may get the profile. */
    bool needsGettingBack() const;
    bool isSealed() const { return !counts() && disk::exists(m_sealed); }
    /** It is worth putAway(). */
    bool isInTheClear() const { return counts(); }
    /** Only at "Quit": whoever wakes it would wait for longer than a second. */
    bool isSlow() const { return disk::exists(m_slow); }
    /** False: getBack() was here, and settle() is still to come. */
    bool isSettled() const { return !disk::exists(m_open) && !(counts() && disk::exists(m_sealed)); }

    /** Whether anybody has a file of it open. They are not opened for that. A tenth of a second at most. */
    bool isTaken() const;

    /** Everything but Done: the folder is as it was, or getBack() brings it. `goOn` is asked before every file.
     *  False: undo it, now, and it has to stay with that. */
    Result putAway(const std::function<bool()>& goOn = {});
    /** Done: the browser can have the profile, also one that it has yet to make. */
    Result getBack();

    /** SettleMs after getBack(), if the profile has turned out to be good. Then `.open` is not needed any more. */
    void settle();
    /** The folder does not work, although nobody else has it: the one before it takes its place, once. False: there is none. */
    bool goBack();
    /** After Damaged, and with the user's word: the next getBack() makes room for an empty profile. The file is kept. */
    bool setAside();

    /** At the start of the program, for every profile. */
    void tidy();
    /** What is left of the folder after putAway(), because somebody was reading it. How many files still are. */
    int clearAway(const std::function<bool()>& goOn = {});
    /** The user wants everything gone. The folder itself is the browser's. True: nothing is left beside it. */
    bool forget();

    const Cost& cost() const { return m_cost; }             ///< Of the last getBack().

    /** For the tests, which end the program at every one of them, and the lab. Several threads call it at once. */
    enum class Step
    {
        Emptied, PutAside, Taken, CodeMoved, FileRead, Written, Compared, Sealed, OldDeleted, FileDeleted,  // putAway()
        Begun, FileWritten, Unpacked, HandedOver, Renamed, Kept, Repaired,                                    // getBack()
        Cleared,
    };
    std::function<void(Step)> reached;

    enum class Flush { Nothing, Lasting, Everything };      ///< Before the renaming.
    /** Only the lab tries others. */
    struct Way
    {
        int threads = 8;
        Flush flush = Flush::Lasting;
    };
    Way way;

    /** Whether the browser writes such a file once and never changes it. By its name alone. */
    static bool isWrittenOnce(const disk::Path& name);
    /** Whether it belongs to what is kept beside, not encrypted. The name is that below the profile. */
    static bool isCode(const disk::Path& name);

private:
    using Path = disk::Path;
    struct Item
    {
        std::u16string name;                                ///< Below the profile, with "/".
        bool isFolder = false;
        std::uint64_t size = 0;
        disk::Time changed = 0;
        bool operator==(const Item&) const = default;
    };
    using Index = std::vector<Item>;
    /** What the system may not have written, by their names. */
    struct Doubts
    {
        std::set<std::u16string> files;
        std::map<std::u16string, disk::Time> untouched;     ///< Folders in which nothing was added, deleted or renamed.
    };
    /** `isFirst` and `isLast`: a large file comes in several parts. False: enough. */
    using EachPart = std::function<bool(const Item& item, const SealedReader::Part& part, bool isFirst, bool isLast)>;

    bool counts() const { return disk::exists(m_live / Proof); }
    bool restCounts() const { return disk::exists(m_rest / Proof); }

    Result write(const std::function<bool()>& goOn);
    bool compare(const Index& written, const std::function<bool()>& goOn);
    static bool isSame(disk::File& file, const SealedReader::Part& part, bool isLast, ClearBytes& there);
    bool unpack(SealedReader& reader);
    void noteTime();
    void check();
    void repair(const Doubts& doubts);

    void moveCode(const Path& from, const Path& to);
    bool makeWay();
    bool takeBack();
    int wipeFolder(const Path& folder, const std::function<bool()>& goOn = {});
    static bool readIndex(SealedReader& reader, Index& index);
    static bool readContents(SealedReader& reader, const Index& index, const EachPart& each);

    void step(Step at) const { if (reached) { reached(at); } }
    bool fail(const Path& what, int error);
    Result failed(Outcome outcome = Outcome::Failed) const;
    Result failed(const SealedReader& reader, const Path& what);

    static const Path Proof;
    static const std::vector<Path> Code;

    const MasterKeys m_keys;
    const Path m_live;
    const Path m_sealed;
    const Path m_rest;
    const Path m_new;
    const Path m_coming;
    const Path m_open;
    const Path m_code;
    const Path m_over;
    const Path m_failed;
    const Path m_damaged;
    const Path m_slow;

    bool m_isKnown = false;                                 ///< The folder is whole: made or checked since the program began.
    bool m_hasSlept = false;                                ///< putAway() was. What takes long at a start says nothing about waking.
    std::uint64_t m_needed = 0;
    int m_error = 0;
    std::string m_why;
    Cost m_cost;
};

} // namespace hub
