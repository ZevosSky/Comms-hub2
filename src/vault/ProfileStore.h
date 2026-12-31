/**
 * @file ProfileStore.h
 * @brief What keeps the profiles while no page has them, as the engine sees it: ProfileKeeper says when, SealedProfiles does it.
 *
 * Nothing in here waits. The work is done on other threads, and the answer comes later to the thread that has asked, never from inside the
 * call, and not at all once the store has gone. The caller asks for one thing at a time for each profile, and before GetBack was Done no
 * page may have the profile.
 */
#pragma once

#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <string_view>

namespace hub
{

/**
 * The host of the cookie by which ProfileKeeper recognises a profile. Every page of ours gives it one, so a file of cookies without it is none
 * that anybody has signed in with. "invalid" is reserved: no such host can exist, so none ever gets it. SQLite keeps it as it stands here.
 */
inline constexpr std::string_view MarkHost = "opened.comms-hub.invalid";

struct StoreResult
{
    enum class Outcome
    {
        Done,
        NotNow,                                             ///< Somebody has a file of it open, there is no profile yet, or none may be put away.
        Stopped,                                            ///< PutAway: see stop().
        NoRoom,                                             ///< `needed` bytes have to be free.
        Damaged,                                            ///< GetBack: the encrypted file cannot be read any more.
        NoKey,                                              ///< It needs a key that we don't have, or a later version. Hands off.
        Failed,                                             ///< `why` says more. Another try may work.
        TooLarge,                                           ///< PutAway: only at "Quit", because it would take too long to get it back.
    };

    Outcome outcome = Outcome::Done;
    std::uint64_t needed = 0;
    QString why {};                                         ///< Of the system, in English.
    /** PutAway was Done, but somebody has files open that were to be deleted after that. Another one deletes them. */
    bool isRestLeft = false;
    /** GetBack was Done, there is something to go back to, and our cookie is in the profile. Whoever does not find it there then has lost it. */
    bool hasOurs = false;
    bool hasWritten = false;                                ///< PutAway was not Done, but nearly all of the work was. So not again at once.
};

class ProfileStore
{
public:
    enum class Task
    {
        GetBack,                                            ///< Done: a page can have it, also one that has yet to be made.
        PutAway,                                            ///< Also when there is nothing to put away. Whatever the answer: GetBack comes next.
        Settle,                                             ///< It has proved good, and what it was made of is not needed any more.
        GoBack,                                             ///< It has not, and what it was made of takes its place. See canGoBack().
        Forget,                                             ///< The user wants it gone. The folder itself is the browser's until that has ended.
    };
    using Answer = std::function<void(const StoreResult& result)>;

    virtual ~ProfileStore() = default;
    virtual void run(Task task, const QString& profile, Answer answer) = 0;
    /** Somebody waits for a profile that is being put away. That answers as always, but soon. */
    virtual void stop(const QString& profile) = 0;
    /** Quick, and right while nothing runs for this profile. */
    virtual bool canGoBack(const QString& profile) const = 0;
    /** The browser has found our cookie: should it be gone once more, GoBack may help again. Quick, while nothing runs for this profile. */
    virtual void proved(const QString& profile) = 0;
    /** Those that are not encrypted, at the start: the last run did not get to them, or an older version made them. Whoever asks puts them away. */
    virtual QStringList inTheClear() const = 0;
    /** Where the browser says that it keeps it. */
    virtual void found(const QString& profile, const QString& folder) = 0;
    virtual int putAwayAfterMs() const = 0;                 ///< After the last page has gone.
    virtual int settleAfterMs() const = 0;                  ///< After GetBack, of a running PC.
};

} // namespace hub
