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
 * | `.coming`    | the folder, half written. Beside the profile if the profiles are on another disk by now               |
 * | `.open`      | the file that the folder was made of, until the folder has proved good and is surely on the disk      |
 * | `.code`      | compiled scripts and the like, never encrypted: see the list at the top of SealedProfile.cpp          |
 * | `.over`      | what the browser wrote where the folder had been                                                      |
 * | `.failed`    | an empty folder. It says that goBack() was here, and once is enough                                   |
 * | `.damaged`   | an encrypted file that could not be read: see setAside()                                              |
 * | `.slow`      | getting it back took longer than a second. How long is in it                                          |
 *
 * WHICH ONE COUNTS. No second truth is ever stored in another file. The first of these:
 *  1. The folder, if it has the file of the cookies, and our own cookie in there if one of the next two is there as well. It comes and goes by
 *     a single renaming, so it is always whole. That holds for one that an older Comms Hub has made, too, and then it has the newer sign-in.
 *     Without cookies it is only what the browser has written after the end. Without ours the browser has made it anew by itself: a new Edge
 *     opens every profile that was open when the last one was ended by force, whether its folder is there or not (seen on Windows).
 *  2. `.sealed`.
 *  3. `.rest`, if it has the file of the cookies, which is the first one to be deleted, and only once `.sealed` is there.
 *  4. `.open`.
 * "The encrypted file counts if it is there" would throw away a sign-in made with an older Comms Hub in between.
 * And before `.open` goes, or another file takes its place: if that one has our cookie and the folder has not, it is `.open` that is right.
 * That is asked once nobody can change the folder any more, and as long as there is no answer, nothing takes the place of `.open`.
 * The same goes for the folder. A browser that is ending has the cookies for itself, and until somebody can read them, they may be the newer
 * ones: then nothing takes the place of the folder, neither `.rest` nor what comes out of a file.
 *
 * LINKS are never followed, neither by what is deleted nor by what is written: another program may have put them there. A profile that is
 * one, or has one in it, is used as it is and never encrypted.
 *
 * NOT EVERYTHING IS ON THE DISK when the folder gets its name, or an app would take seconds to wake: the caches consist of hundreds of
 * files, and waiting for the disk with each of them is what takes the time. To do it later is no way out. Whoever writes a file of the
 * profile to the disk has to open it for that, and the browser would be refused its cookies if it came just then. So
 *  - everything goes to the disk before the renaming but the files of the caches that are written once and never changed;
 *  - those are left to the system, which takes seconds for them. `.open` stays for SettleMs. If it is still there at the next start, the
 *    PC may have gone off in between. Then the next getBack() or putAway() compares, and what the system had not written (it would be
 *    zeros) is written again. Which files the browser has changed since shows in their times, and those are left alone.
 *
 * WHO HAS IT is not asked before it is put away. The renaming of the folder is the question: Windows refuses it as long as anybody has a file
 * below open, however he shares it. Nobody can come in between, as he could between a question and the renaming, and afterwards nobody finds
 * the files any more. It costs nothing, while asking who has a file open can take 40 ms for each: a quarter of a minute for a profile. He may
 * let go between any two tries, so nothing may rest on an earlier one that was refused. Should the answer be wrong all the same, no sign-in is
 * lost by that:
 *  - Every file is opened twice after that, to be read and to be compared, both times so that Windows refuses it if anybody can write there.
 *    Then the folder goes back, and this is NotNow.
 *  - What is encrypted is compared with the files before it counts, and the files are deleted only after that.
 *  - Whoever still has a file in his memory but not open could write there unseen. Cookies and the pages' databases are not written that way.
 * Only the file of the cookies is asked for, and only if it has to be read before the renaming, once after a start: a browser that came just
 * then would be refused it.
 *
 * WHEN. tidy() at the start, for every profile. getBack() before the browser gets it. settle() SettleMs later, if the sign-in was there.
 * putAway() SealAfterMs after the last page has gone, unless isSlow(), and always at "Quit". The caller sees to it that no page has the
 * profile meanwhile, and that nobody opens one. All of them wait for the disk and belong on a thread of their own, for one profile one at
 * a time. Different profiles can be worked on at once.
 */
#pragma once

#include "vault/Disk.h"
#include "vault/ProfileStore.h"
#include "vault/SealedFile.h"

#include <QString>

#include <atomic>
#include <functional>
#include <map>
#include <optional>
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

    using Result = StoreResult;
    using Outcome = Result::Outcome;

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

    // These are quick, and right as long as none of the others is running.
    /** getBack() has something to do, and before that no page may get the profile. */
    bool needsGettingBack() const;
    bool isSealed() const { return !counts() && disk::exists(m_sealed); }
    bool isOnlyHere() const { return !counts() && (disk::exists(m_sealed) || restCounts()); } ///< Whoever deletes what lies beside loses it.
    /** It is worth putAway(). */
    bool isInTheClear() const { return counts(); }
    /** Or something of it is, wherever it lies: on its way into the file or out of it, or it was to be deleted and somebody had it open. */
    bool isReadable() const;
    /** Or else there is what the browser has made in its place, which has no sign-in. For putAway() as well, but no reason to warn anybody. */
    bool isUntidy() const { return isReadable() || (disk::exists(m_sealed) && hasCookies()); }
    /** There is something in the folder, whether that counts or not. */
    bool hasFolder() const { return hasFiles(m_live); }
    /** Only at "Quit": whoever wakes it would wait for longer than a second. */
    bool isSlow() const { return disk::exists(m_slow); }
    /** False: getBack() was here, and settle() is still to come. */
    bool isSettled() const { return !disk::exists(m_open) && !(counts() && disk::exists(m_sealed)); }

    std::uint64_t bytes() const;                            ///< Of the folder.

    /** NotNow: somebody has a file of it open, which takes most of a second to see, and then there is a reason in it, or there is no profile
     *  yet. Everything but Done: the folder is as it was, or getBack() brings it, or the next putAway() goes on with it. `goOn` is asked before
     *  every file. False: undo it, now, and it has to stay with that. Then this is Stopped. */
    Result putAway(const std::function<bool()>& goOn = {});
    /** Done: the browser can have the profile, also one that it has yet to make. Damaged: see setAside(). */
    Result getBack();

    /**
     * For a user who wants no encryption any more, while nobody has the profile: as getBack(), but what comes out of the file is compared with it
     * before it counts, and when this is Done all of it is on the disk, and what is encrypted has nothing that the folder has not. That file
     * stays, as `.open`.
     */
    Result giveBack();
    /** Undoes giveBack(), before anybody has used the profile: it is encrypted as it was. */
    void undoGiveBack();
    std::uint64_t encryptedBytes() const { return counts() ? 0 : disk::size(m_sealed); } ///< What giveBack() needs about as much room for.

    /** SettleMs after getBack(), if the browser finds our cookie: then `.open` is not needed any more. A page may have the profile meanwhile.
     *  Does nothing if the cookie is not in the file, because the browser may only have it in its memory. */
    void settle();
    /**
     * The browser does not find our cookie in the folder any more: the one before it takes its place, once. NotNow: somebody has it open, or it
     * has not worked yet. Failed: there is none before it, or the cookie is in the file all the same, and then the folder is the newer one.
     */
    Outcome goBack();
    /** The browser has found it: should it be gone once more, goBack() may help again. Quick, and nothing that a page has is touched. */
    void proved() { disk::remove(m_failed, true); }
    /** After Damaged, and with the user's word: the next getBack() makes room for an empty profile. The file is kept. */
    bool setAside();

    /** At the start of the program, for every profile. */
    void tidy();
    /** Deletes what is left of the folder, because somebody was reading it. True: something isReadable() all the same. */
    bool clearAway(const std::function<bool()>& goOn = {});
    /** The user wants everything gone. The folder itself is the browser's. True: nothing is left beside it. */
    bool forget();
    /** And that folder as well, once the browser has ended. True: nothing is left. */
    bool erase();

    const Cost& cost() const { return m_cost; }             ///< Of the last getBack().

    /** For the tests, which end the program at every one of them, and the lab. Several threads call it at once. */
    enum class Step
    {
        Asked,                                                                                                // Next, who has a file open.
        Searched,                                                                                             // Next, `.open` for our cookie.
        WentBack,                                                                                             // It is `.open` that counts now.
        Emptied, PutAside, Taken, CodeMoved, FileRead, Written, Compared, Sealed, OldDeleted, FileDeleted,  // putAway()
        Begun, FileWritten, Unpacked, HandedOver, Renamed, Kept, Repaired,                                    // getBack()
        Cleared,
        GivenBack,                                                                                            // giveBack()
    };
    std::function<void(Step)> reached;

    enum class Flush { Nothing, Lasting, Everything };      ///< Before the renaming.
    /** Only the lab tries others. */
    struct Way
    {
        int threads = 8;
        Flush flush = Flush::Lasting;
        bool isCompared = false;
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

    bool counts() const { return hasCookies() && (m_isKnown || !(disk::exists(m_sealed) || restCounts()) || isMarked(m_live).value_or(false)); }
    bool hasCookies() const { return disk::exists(m_live / Proof); }
    static bool hasFiles(const Path& folder);
    /** Whether our cookie is in there. Not set: somebody else has the file. */
    static std::optional<bool> isMarked(const Path& folder, disk::File::For how = disk::File::For::Reading);
    /** Not set: it cannot be read now, or not with our keys. Then fail() was here, as for the next one. */
    std::optional<bool> isMarkedInside(const Path& sealed);
    /** The browser has lost what is in `.open`, or never had it open. Not set: nobody can say that now, and `.open` has to stay. */
    std::optional<bool> isWorse(const Path& folder);
    bool preferTheOneBefore();
    bool restCounts() const { return !isLinked(m_rest) && disk::exists(m_rest / Proof); }
    /** It was taken, and could neither be encrypted nor get its name back. */
    bool isHalfway() const { return !counts() && !disk::exists(m_sealed) && restCounts(); }
    /** Its cookies are somebody else's. */
    static bool isLinked(const Path& folder) { return disk::isLink(folder) || disk::isLink((folder / Proof).parent_path()); }

    Result write(const std::function<bool()>& goOn);
    /** Whether the encrypted file holds what is in the folder. */
    bool compare(const Path& sealed, const Index& written, const Path& folder, const std::function<bool()>& goOn);
    bool toDisk(const Path& folder);
    static bool isSame(disk::File& file, const SealedReader::Part& part, bool isLast, ClearBytes& there);
    Result bringBack();
    Result getBackOver(const Path& coming);
    bool unpack(SealedReader& reader, const Path& into);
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
    Result refused() const { return failed(disk::isInUse(m_error) ? Outcome::NotNow : Outcome::Failed); }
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
    const Path m_beside;                                    ///< Instead of `.coming`, where the profiles are on another disk.

    std::atomic<bool> m_isKnown = false;                    ///< The folder is whole: made or checked since the program began.
    bool m_isGiven = false;                                 ///< giveBack() has made the folder.
    std::atomic<bool> m_hasSlept = false;                   ///< putAway() was. What takes long at a start says nothing about waking.
    std::uint64_t m_needed = 0;
    int m_error = 0;
    std::string m_why;
    Cost m_cost;
};

} // namespace hub
