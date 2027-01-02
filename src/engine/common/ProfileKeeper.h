/**
 * @file ProfileKeeper.h
 * @brief Opens and closes the pages of each profile in such a way that its sign-ins survive.
 *
 * THE TROUBLE. Edge gives a profile up with its last page and takes up to seconds over it. A page that opens meanwhile gets
 * the profile without its cookies, because the old one still holds their file. Edge does not say so: the app only looks
 * signed out, and a new sign-in is not kept either. Session cookies go with the last page in any case.
 *
 * A PAGE OPENS
 *  - at once beside another page of its profile. It shares what that one has, once THE SECOND LOOK has shown that it does.
 *  - THE GATE. Else only when nobody has the cookie file open, nor what the pages store themselves. To find out, this opens
 *    the files itself for a moment, and Edge would be the one refused if it came just then. So it never looks between asking
 *    for a page and its end, and there is only one page on its way for each profile. The others wait for it.
 *  - THE KNOCK. The first page is asked for a cookie of ours before it goes anywhere. If that was there and is not, the
 *    file was not opened after all (a virus scanner, a file of another name in a future Edge): close, wait, once more.
 *    Nothing else counts, not even other cookies that last. If somebody still has the file after all that, nobody gets the
 *    page: one would sign in to it for nothing, while the old sign-in is safe on the disk.
 *  - Then it gets the session cookies back that were kept, and only then its owner gets it.
 *
 * A PAGE CLOSES
 *  - NEW BEFORE OLD. Not before the next one is there, if somebody is waiting for that. So the profile lives on, with
 *    everything in it. The old page is told to close before the new one is handed out: the two never load a site together. A
 *    page whose process has crashed waits a minute for its successor, unless there is another one. It costs nothing.
 *  - in any case after its session cookies have been read. That may take ReadMs, longer than one might expect: the page has
 *    left the screen, so nobody waits, and the answer comes from the browser and not from the page, also from one that hangs.
 *
 * THE SECOND LOOK. The session cookies should live for as long as any page of the profile does. Once they did not: a page that
 * hung was closed beside the window that it had opened, and the next page had lost every one of them, and no other cookie. So
 * whenever a page has closed beside others, and whenever one was made beside others, one of the others is asked for the
 * session cookie of ours. If that has gone, Edge has dropped them all, and those that were read right before are put back.
 * A page that has no other one beside it is asked as well: the one before it may have gone while Edge was making it.
 *
 * THE BROWSER ENDS by itself, and every page with it. Nobody can ask it any more, so a copy of the session cookies is taken
 * now and then while a page is open.
 *
 * THE LAST BROWSER takes no page any more in its last moments, and is still there. That is so after an end by force as well. Whoever asks for a
 * page then gets a new one, and that opens by itself what the last one had open (LastOpened.h). It makes an encrypted profile anew, and keeps it.
 * So with a store nobody asks for the first page before the last browser has gone. If that stays, nobody gets a page. And not before that list is
 * empty: a virus scanner may have the file just then. But if the list stays as it is, the page comes all the same after ListMs. Nobody knows that
 * the browser will find an encrypted profile in it, and a file that can never be written must not keep every app shut.
 *
 * NOBODY HAS THE PROFILE, and for a while nobody has wanted it: then World::store encrypts it, if there is one.
 *  - Nothing opens in a profile before the store has said that it is there. Whoever wants one that is being put away gets it back at once.
 *    That time counts for no other limit in here.
 *  - One that does not come back is refused, and never opened empty: the first sign-in there would be a second truth.
 *  - The knock tells the store as well. Found, and once more in a while: what the profile was made of may go. Missing to the last, and
 *    nobody else has the file: then the profile itself is broken, and what it was made of takes its place, once, until our cookie is found
 *    again. The store looks into the file before that, and leaves one alone that has the cookie. As long as somebody has one of its files
 *    open, nobody gets a page.
 *  - To delete a profile is to delete what the store has first, or it would come back.
 *
 * No Windows in here: clock, file and pages come from outside, so that the tests can play Edge.
 */
#pragma once

#include "engine/common/SessionCookies.h"
#include "vault/ProfileStore.h"

#include <QSet>
#include <QString>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace hub
{

enum class CookieFile { Free, Held, Missing, Unknown };
enum class LastBrowser { Gone, There, Listed };             ///< Listed: it has gone, and the next one still opens by itself what it had open.

/** An open page, as far as its profile goes. Answers may never come, and none comes after close(). */
class KeptPage
{
public:
    using Answer = std::function<void(bool ok, std::u16string_view result)>;

    virtual ~KeptPage() = default;
    virtual void findMark(std::function<void(std::optional<bool> found)> answer) = 0; ///< Not set: the browser does not say.
    virtual void setMark() = 0;                             ///< Our cookie, once more for as long as a cookie may last.
    virtual void devTools(const char16_t* method, const SecretText& parameters, Answer answer) = 0;
    virtual void refuseAll() = 0;                           ///< It has no owner any more: whatever it asks for is refused.
    virtual void close() = 0;
};

/** Which profiles have our cookie. Outside of the cookie store, or it would be lost together with it. */
class ProfileMarks
{
public:
    explicit ProfileMarks(QString file);
    bool contains(const QString& profile) const { return m_profiles.contains(profile); }
    void add(const QString& profile);
    void remove(const QString& profile);

private:
    void save() const;

    const QString m_file;
    QSet<QString> m_profiles;
};

class ProfileKeeper
{
public:
    struct World
    {
        std::function<qint64()> now;                        ///< Milliseconds, without those that the computer has slept.
        std::function<void(int ms, std::function<void()> then)> after; ///< Never from inside the call, not even with 0.
        std::function<CookieFile(const QString& profile)> look; ///< Opens it for a moment. See THE GATE.
        SessionVault::Cipher cipher;
        QString marksFile;
        ProfileStore* store = nullptr;                      ///< Null: the profiles stay as they are.
        std::function<LastBrowser()> last = nullptr;        ///< See THE LAST BROWSER. Empties its list if it can.
    };

    enum class Purpose { Page, Erasing };                   ///< Erasing: to delete what is in the profile. Nothing opens beside it.
    enum class End { Closed, Crashed, Lost };               ///< Lost: with the whole browser process.
    using Created = std::function<void(long result, std::shared_ptr<KeptPage> page)>; ///< `result` as Windows does it: negative is an error.

    /** Somebody else has the file of the sign-ins. Windows calls it ERROR_SHARING_VIOLATION. */
    static constexpr long InUse = -2'147'024'864;
    /** The store could not get the profile back, see trouble(). Windows calls it ERROR_FILE_CORRUPT. */
    static constexpr long NotBack = -2'147'023'504;
    /** The last browser has not gone. Edge says it with the same number, E_UNEXPECTED. */
    static constexpr long LastThere = -2'147'418'113;

    struct Wish
    {
        QString profile;
        const void* browser = nullptr;                      ///< Only pages of the same browser process share a profile.
        Purpose purpose = Purpose::Page;
        std::function<void(Created)> create;                ///< Asks the browser for a page. It has to answer.
        std::function<void(long result, KeptPage* page)> opened; ///< Runs once at most, and never from inside open().
    };

    static constexpr qint64 GateMs = 10'000;                ///< Somebody else may keep the file for hours. The knock then decides.
    static constexpr qint64 ListMs = 2'000;                 ///< For the list of the last browser. A virus scanner is done by then.
    static constexpr int KnockMs = 10'000;                  ///< Edge has read the whole file before it answers. A slow computer took three seconds.
    static constexpr int MaxTries = 3;                      ///< After the first.
    static constexpr int MaxRenewals = 5;                   ///< Of a page that has a session nobody may go on with.
    static constexpr qint64 RetryUntilMs = 20'000;          ///< At the gate and for the knock, in all. No new try after that.
    static constexpr int GiveUpMs = 10'000;                 ///< For a page that Edge does not make, once whoever asked for it has gone.
    static constexpr int RestoreMs = 5'000;
    static constexpr int ReadMs = 10'000;
    static constexpr int ChangeMs = 3'000;                  ///< For each of the two answers that a page beside others waits for.
    static constexpr int LookSoonMs = 100;                  ///< After a page has closed beside others, should Edge take its time to drop them,
    static constexpr int LookAgainMs = 1'000;               ///< and for the last time.
    static constexpr int MaxGivesBack = 2;                  ///< In a row. Edge may drop them once more while they are given back.
    static constexpr int FreshMs = 2'000;                   ///< What was read longer ago may have been deleted by its site since.
    static constexpr int CrashedMs = 65'000;                ///< An app opens its next page a minute after a crash at the latest.
    static constexpr int SignedInMs = 5'000;
    static constexpr int CopyMs = 300'000;
    static constexpr int WriteMs = 900;
    static constexpr int WriteAgainMs = 60'000;             ///< A browser that was too slow is not waited for a second time.
    static constexpr int PutAwayAgainMs = 10'000;           ///< When somebody had one of its files open. A try costs next to nothing.
    static constexpr int GoBackMs = 10'000;                 ///< For the browser to let go of a profile that is broken.
    static constexpr int GoBackAgainMs = 250;

    explicit ProfileKeeper(World world);
    ~ProfileKeeper();                                       ///< Closes every page at once.
    ProfileKeeper(const ProfileKeeper&) = delete;
    ProfileKeeper& operator=(const ProfileKeeper&) = delete;

    /** From now on there is a store. Every profile lies in the clear so far, and some are in use. */
    void keepWith(ProfileStore& store);

    quint64 open(Wish wish);                                ///< Names the wish, and then its page.
    bool cancel(quint64 id);                                ///< Nothing is opened for it any more. False: it has its page, or never was.
    void close(quint64 id, End end);

    /** What is kept for the next page is dropped, and nothing more is kept until there is one. */
    void forget(const QString& profile);
    void emptied(const QString& profile);                   ///< Its cookies were deleted, ours with them.
    void lost(const void* browser);                         ///< Its process has ended, and every page with it.
    void letCrashedGo();                                    ///< They no longer wait for a successor.
    struct Closed
    {
        QString profile;
        qint64 agoMs = 0;
    };
    std::optional<Closed> lastClosed() const;               ///< The page that Edge was last told to close. Should its browser break, that may be why.

    /** Edge takes up to half a minute to write new cookies. This has every open profile write now, and copies. `done` runs once. */
    void writeAll(std::function<void()> done);
    void signInLeft(const QString& profile);                ///< A page has left a sign-in page: written and copied once, a little later.

    /** Whoever wants a page there waits for the store and not for the browser. A large profile can take longer than any page. */
    bool isWithStore(const QString& profile) const;
    StoreResult trouble(const QString& profile) const;      ///< Of the last time that it was to come back.

private:
    using Task = ProfileStore::Task;
    enum class Stage { Gate, Creating, Knocking, Restoring, Changing };
    enum class State { InUse, Crashed, Leaving, Reading };

    struct Page
    {
        quint64 id = 0;
        std::shared_ptr<KeptPage> page;
        const void* browser = nullptr;
        Purpose purpose = Purpose::Page;
        State state = State::InUse;
        qint64 madeAt = 0;
        quint64 reading = 0;                                ///< The last one. An answer to an earlier one is too late.
        bool lost = false;
        bool isForgotten = false;                           ///< Nobody may go on with what it has.
    };
    struct Named
    {
        quint64 id = 0;
        Wish wish;
    };
    /** The one page that is on its way. It is for whoever is first in the queue when it is ready. */
    struct Opening
    {
        Stage stage = Stage::Gate;
        quint64 step = 0;                                   ///< An answer to an earlier one is too late.
        const void* browser = nullptr;
        qint64 waited = 0;                                  ///< Without the time that Edge took to make the pages.
        qint64 waitedHere = 0;                              ///< At the gate since the last try.
        CookieFile file = CookieFile::Unknown;              ///< When the gate was passed.
        LastBrowser last = LastBrowser::Gone;               ///< At the last look,
        std::optional<qint64> listedAt;                     ///< and when there was first only its list.
        int tries = 0;
        quint64 askedFor = 0;                               ///< The wish that Edge was asked for a page for, and when.
        qint64 askedAt = 0;
        std::shared_ptr<KeptPage> page;
        qint64 madeAt = 0;
        quint64 knock = 0;                                  ///< Until there is an answer to it. That one is never too late.
        qint64 knockedAt = 0;
        bool isShared = false;                              ///< It goes on with what the profile had in memory,
        bool isForgotten = false;                           ///< and that was to be forgotten.
        bool isBesideLate = false;                          ///< A page came meanwhile that nobody wanted any more. What Edge says then may be of that one.
        int renewals = 0;                                   ///< How many had such a session before this one.
    };
    /** Edge makes it, and nobody can take that back. */
    struct Asked
    {
        const void* browser = nullptr;
        qint64 at = 0;
        bool isForgotten = false;                           ///< As in Opening.
    };
    struct Profile
    {
        std::deque<Named> wishes;
        std::optional<Opening> opening;
        std::vector<Page> pages;
        std::map<quint64, Asked> asked;                     ///< The pages that have not come yet, by step.
        qint64 notBefore = 0;                               ///< Nobody looks at the file before this.
        std::optional<qint64> keptAt;                       ///< When the session in the vault was read,
        const void* keptFrom = nullptr;                     ///< and in which browser.
        std::optional<qint64> gaveAt;                       ///< When session cookies were last put back beside other pages.
        quint64 signIn = 0;

        // What the store does with it. Nothing, without one:
        std::optional<Task> task;
        bool isHere = false;                                ///< It has come back, and was not put away since.
        bool isInTheClear = false;                          ///< It is worth putting away.
        std::optional<qint64> putAwayAt;                    ///< While nobody has it.
        bool isResting = false;                             ///< Somebody will look at that.
        quint64 away = 0;                                   ///< How often it was put away. For the next two, which are about the folder since.
        bool hasOurs = false;                               ///< The store has seen our cookie in it when it came back.
        bool isMarked = false;                              ///< It has got one, so it has what is new.
        bool willSettle = false;
        bool hasGoneBack = false;                           ///< Once is enough.
        qint64 waited = 0;                                  ///< What the one before it has cost whoever waits.
        bool isToForget = false;                            ///< That did not work, and it may not come back.
        quint64 forgotten = 0;                              ///< Wishes up to this one were made before it was forgotten.
        StoreResult trouble;
    };

    void later(int ms, std::function<void()> then) const;
    bool hasPage(const QString& name, const void* browser) const; ///< So that another one shares the profile with it.
    static const Page* oldPage(const Profile& profile, const void* browser); ///< One that nobody has any more.
    /** Takes the first of these pages out of the list and closes it. */
    bool closeFirst(const QString& name, const std::function<bool(const Page& page)>& which);
    void closeNow(const QString& name, KeptPage& page);
    Opening* current(const QString& name, quint64 step);
    quint64 nextStep(Opening& opening);

    void putAwayWhatIsNot();
    void serve(const QString& name);
    bool passesGate(const QString& name, Profile& profile, Opening& opening);
    void created(const QString& name, const void* browser, quint64 step, long result, const std::shared_ptr<KeptPage>& page);
    void fail(const QString& name, quint64 askedFor, long result);
    LastBrowser lastBrowser() const;
    void refuse(const QString& name, long result = InUse);
    void refuseAll(const QString& name, long result);
    void knock(const QString& name);
    void knocked(const QString& name, quint64 knock, std::optional<bool> found);
    void beginAgain(const QString& name, int pauseMs);
    void mark(const QString& name);
    void restore(const QString& name);
    void compare(const QString& name, quint64 step, const std::shared_ptr<const SessionCookies>& cookies);
    void change(const QString& name);
    void changed(const QString& name);
    void ready(const QString& name);
    void closeUnused(const QString& name, const std::shared_ptr<KeptPage>& page, const void* browser, bool isForgotten);

    // Nobody holds `page` for these. Closed, it answers no more, and then `then` never runs.
    void give(KeptPage* page, const std::shared_ptr<const SessionCookies>& cookies, const std::function<bool()>& mayGoOn, const std::function<void()>& then);
    void lookAfter(const QString& name, KeptPage* page, const std::function<void()>& then);
    void read(const QString& name, KeptPage* page, const std::function<void(bool ok)>& then, int given = 0);
    void giveBack(const QString& name, KeptPage* page, const void* browser, const SessionCookies& now, const std::function<void()>& then);
    void lookAfterOthers(const QString& name, const void* browser);
    void lookAgain(const QString& name, const void* browser);
    std::shared_ptr<KeptPage> anyPage(const QString& name, const void* browser) const;
    bool isFresh(const QString& name, const void* browser) const;
    std::optional<const void*> browserOf(const QString& name, const KeptPage* page) const;
    void keep(const QString& name, const void* browser, const SessionCookies& cookies);
    void drop(const QString& name);

    bool isBack(const QString& name);
    void start(const QString& name, Task task);
    void done(const QString& name, Task task, const StoreResult& result);
    void expectNoMark(const QString& name);
    void proved(const QString& name);
    void settleIfGood(const QString& name);
    void goBack(const QString& name, qint64 until);
    void rest(const QString& name);

    void settle(const QString& name);
    void settleSoon(const QString& name);
    void haveRead(const QString& name, quint64 reading, bool ok, bool isLate);
    void write(const QString& name, std::function<void()> done);
    void copy(const QString& name);
    void copyAgain(const QString& name, quint64 id);

    const World m_world;
    ProfileStore* m_store;                                  ///< That of the world, or the one that came later.
    std::shared_ptr<int> m_alive = std::make_shared<int>(0); ///< Whether answers still find this object.
    ProfileMarks m_marks;
    SessionVault m_vault;
    std::map<QString, Profile> m_profiles;                  ///< One entry for each profile that was ever used. None goes, so references stay good.
    quint64 m_last = 0;                                     ///< Names wishes, pages and steps.
    std::optional<qint64> m_slowSince;                      ///< When a browser was last too slow to write.
    QString m_lastClosed;                                   ///< The profile of that page, and when.
    qint64 m_lastClosedAt = 0;
};

} // namespace hub
