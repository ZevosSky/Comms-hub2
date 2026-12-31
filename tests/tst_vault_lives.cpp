/**
 * @file tst_vault_lives.cpp
 * @brief Random lives of two profiles that are encrypted while their apps sleep. They are woken, signed in to, emptied by the browser, held by
 *        others, put away, ended by force at any step, and started again. Two things must hold:
 *  - The last sign-in comes back. A profile that the browser has emptied is not worth more than the one that it was made of.
 *  - Whatever can still be read is named, by the settings while the app sleeps, or by the next start after "Quit". And nothing else is.
 *
 * Linux only: every start of the program is a process of its own, and nothing else can make hundreds of them in a few seconds.
 * COMMSHUB_LIVES=2000 and COMMSHUB_SEED=100 try others.
 */
#include <QtTest>

#ifdef Q_OS_LINUX
#include "InTheWay.h"
#include "vault/SealedProfiles.h"

#include <QDirIterator>
#include <QRandomGenerator>
#include <QTemporaryDir>

#include <atomic>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>

#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

/** Whoever has a file here lets go of it far sooner than a virus scanner, so all the pauses before new tries are shorter as well. */
extern "C" int nanosleep(const timespec* time, timespec* rest)
{
    const long long all = (time->tv_sec * 1'000'000'000LL + time->tv_nsec) / 20;
    const timespec now { time_t(all / 1'000'000'000LL), long(all % 1'000'000'000LL) };
    return int(::syscall(SYS_nanosleep, &now, rest));
}

using namespace hub;
using namespace Qt::StringLiterals;
using Task = ProfileStore::Task;
using Outcome = StoreResult::Outcome;

namespace
{

const QStringList Names { u"app-mail"_s, u"app-chat"_s };
const QString Cookies = u"Network/Cookies"_s;
const QString Storage = u"Local Storage/000003.log"_s;

/** What has to come back. `isExact` false: the browser has emptied the profile, and then an earlier one is as good as it gets, but none before `least`. */
struct Expected
{
    int least = 0;
    bool isExact = true;
    int sealed = 0;                                         ///< The one that was surely encrypted last.
};

/** One start of the program. Its own process, so whatever it finds goes into files. */
class Start
{
public:
    enum class End { Quit, ByForce, Quiet };                ///< Quiet: nobody is in the way, and everything has to be encrypted.

    Start(const QString& folder, quint32 seed, End how) : m_folder(folder), m_random(seed), m_how(how) {}

    /** What it ends with: 0 after "Quit". */
    int run(bool isAfterQuit)
    {
        int count = 1;
        char name[] = "life";
        char* words[] { name, nullptr };
        const QCoreApplication app(count, words);
        QLoggingCategory::setFilterRules(u"hub.signins=false"_s);
        for (const QString& one : Names) { m_expected.insert(one, recall(one)); }
        // Whoever had the cookies when the last start was ended by force has let go of them.
        for (QDirIterator all(m_folder, { u"Cookies"_s }, QDir::Files, QDirIterator::Subdirectories); all.hasNext();)
        {
            QFile::setPermissions(all.next(), QFile::ReadOwner | QFile::WriteOwner);
        }

        const QStringList told = SealedProfiles::leftAtEnd(places()).names;
        note(u"start, and it names \"%1\""_s.arg(told.join(u' ')));
        for (const QString& one : Names) { if (isAfterQuit) { compare(one, told.contains(one), u"the next start"_s); } }

        m_store = std::make_unique<SealedProfiles>(places(), someKeys(), SealedProfiles::Times { .giveUpAfterMs = 150 });
        const int last = m_how == End::ByForce ? 1 + upTo(isOneIn(2) ? 25 : 90) : 0;
        m_store->reached = [this, last](SealedProfile::Step) { if (last > 0 && ++m_steps == last) { ::_exit(2); } };
        if (m_how != End::Quiet && isOneIn(3)) { somebodyComes(); }
        m_store->tidy();
        if (m_how == End::Quiet) { for (const QString& one : m_store->inTheClear()) { putAway(one); } }
        else { for (int left = 1 + upTo(6); left > 0; --left) { doSomething(); } }

        bool isDone = false;
        note(u"quit"_s);
        m_store->end(std::chrono::seconds(15), [&] { isDone = true; });
        if (!QTest::qWaitFor([&] { return isDone; }, 20'000)) { fault(u"\"Quit\" never ends"_s); }
        m_store.reset();
        m_inTheWay.reset();
        letCookiesGo();
        return 0;
    }

    static void lay(const QString& folder, const QString& name, int signIn)
    {
        const Start one(folder, 0, End::Quiet);
        one.signIn(name, signIn);
        one.remember(name, { signIn });
    }
    /** Everything is encrypted by now. */
    static QStringList left(const QString& folder)
    {
        const Start one(folder, 0, End::Quiet);
        QStringList files;
        for (const QString& name : Names) { files += one.readable(name); }
        return files;
    }
    static QString story(const QString& folder, int seed, const QString& otherwise)
    {
        const QByteArray fault = read(folder + u"/fault"_s);
        return u"Life %1: %2\n%3"_s.arg(seed).arg(fault.isEmpty() ? otherwise : QString::fromUtf8(fault), QString::fromUtf8(read(folder + u"/log"_s)));
    }

private:
    int upTo(int most) { return m_random.bounded(most + 1); }
    bool isOneIn(int many) { return m_random.bounded(many) == 0; }

    SealedProfiles::Places places() const { return { m_folder + u"/profiles"_s, u"WV2Profile_"_s, m_folder + u"/vault"_s }; }
    QString live(const QString& name) const { return m_folder + u"/profiles/WV2Profile_"_s + name; }
    QString beside(const QString& name, const char* ending) const { return m_folder + u"/vault/"_s + name + QLatin1StringView(ending); }
    static MasterKeys someKeys()
    {
        MasterKeys keys(1);
        keys[0].id = 1;
        std::memset(keys[0].key.data(), 5, SecretKey::Bytes);
        return keys;
    }

    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static void write(const QString& path, const QByteArray& bytes, QIODevice::OpenMode how = QIODevice::WriteOnly)
    {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        if (!file.open(how) || file.write(bytes) != bytes.size()) { qFatal("cannot write"); }
    }
    static QByteArray signInOf(const QString& name) { return "sign-in of " + name.toUtf8() + ' '; }
    void signIn(const QString& name, int number) const
    {
        const QByteArray text = signInOf(name) + QByteArray::number(number) + ' ';
        write(live(name) + u'/' + Cookies, "SQLite format 3 " + text + QByteArray(MarkHost.data(), qsizetype(MarkHost.size())));
        write(live(name) + u'/' + Storage, text + QByteArray(20'000, 'x'));
        write(live(name) + u"/Preferences"_s, "{}");
    }
    /** 0: none is there. */
    int signInThere(const QString& name) const
    {
        const QByteArray bytes = read(live(name) + u'/' + Cookies);
        const qsizetype at = bytes.indexOf(signInOf(name));
        return at < 0 ? 0 : bytes.sliced(at + signInOf(name).size()).split(' ').constFirst().toInt();
    }
    bool isReadable(const QString& name) const { return !readable(name).isEmpty(); }
    QStringList readable(const QString& name) const
    {
        QStringList files;
        for (QDirIterator all(m_folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); all.hasNext();)
        {
            const QString path = all.next();
            if (path.contains(name) && read(path).contains(signInOf(name))) { files.append(path.sliced(m_folder.size())); }
        }
        return files;
    }

    void note(const QString& what) const { write(m_folder + u"/log"_s, what.toUtf8() + '\n', QIODevice::Append); }
    [[noreturn]] void fault(const QString& what) const
    {
        write(m_folder + u"/fault"_s, what.toUtf8());
        ::_exit(3);
    }
    void remember(const QString& name, const Expected& what) const
    {
        write(m_folder + u'/' + name + u".expected"_s, u"%1 %2 %3"_s.arg(what.least).arg(int(what.isExact)).arg(what.sealed).toUtf8());
    }
    Expected recall(const QString& name) const
    {
        const QList<QByteArray> parts = read(m_folder + u'/' + name + u".expected"_s).split(' ');
        return { parts.value(0).toInt(), parts.value(1).toInt() != 0, parts.value(2).toInt() };
    }

    StoreResult ask(Task task, const QString& name)
    {
        std::optional<StoreResult> got;
        m_store->run(task, name, [&](const StoreResult& result) { got = result; });
        if (!QTest::qWaitFor([&] { return got.has_value(); }, 20'000)) { fault(u"no answer"_s); }
        return *got;
    }

    /** Has one file for a moment: nobody can move or delete it, or the cookies cannot even be read. */
    void somebodyComes()
    {
        const QString name = Names[upTo(1)];
        const int ms = isOneIn(4) ? 400 : 1 + upTo(60);
        if (isOneIn(3) && m_held == -1)
        {
            m_held = ::open(QFile::encodeName(live(name) + u'/' + Cookies).constData(), O_RDONLY | O_CLOEXEC);
            if (m_held == -1) { return; }
            ::fchmod(m_held, 0);
            QTimer::singleShot(ms, qApp, [this] { letCookiesGo(); });
            note(u"a browser that is ending has the cookies of %1 for %2 ms"_s.arg(name).arg(ms));
            return;
        }
        const QStringList folders { live(name), beside(name, ".rest"), beside(name, ".coming"), beside(name, ".over") };
        const QString file = folders[upTo(3)] + u'/' + (isOneIn(2) ? Cookies : Storage);
        m_inTheWay.reset();
        m_inTheWay.emplace(file);
        m_inTheWay->letGoAfter(std::chrono::milliseconds(ms));
        note(u"somebody has %1 for %2 ms"_s.arg(file.sliced(m_folder.size())).arg(ms));
    }
    void letCookiesGo()
    {
        if (m_held == -1) { return; }
        ::fchmod(m_held, 0600);
        ::close(std::exchange(m_held, -1));
    }

    void doSomething()
    {
        if (isOneIn(3)) { somebodyComes(); }
        const QString name = Names[upTo(1)];
        if (!m_awake.contains(name)) { if (isOneIn(4)) { putAway(name); } else { wake(name); } return; }
        const int what = upTo(7);
        if (what <= 2) { signInAnew(name); }
        else if (what == 3) { breaks(name); }
        else if (what == 4)
        {
            // ProfileKeeper has asked a page for our cookie right before that, so it never does this with an empty one that nobody can look into.
            if (m_held != -1 && !m_expected[name].isExact) { return; }
            note(u"settled "_s + name);
            ask(Task::Settle, name);
        }
        else { putAway(name); }
    }

    /** The browser, and what ProfileKeeper does with it. */
    void wake(const QString& name)
    {
        const StoreResult result = ask(Task::GetBack, name);
        note(u"wake %1: %2 %3"_s.arg(name).arg(int(result.outcome)).arg(result.why));
        if (result.outcome != Outcome::Done) { return; }
        letCookiesGo();                                     // Or the page would not open.
        // The browser finds nothing. Now and then it only did not get at the file, and all is still in there.
        if ((signInThere(name) == 0 || isOneIn(4)) && m_store->canGoBack(name))
        {
            const Outcome outcome = ask(Task::GoBack, name).outcome;
            note(u"go back with %1: %2"_s.arg(name).arg(int(outcome)));
            if (outcome != Outcome::Failed) { return; }     // The next page, or nobody gets one.
        }
        const int there = signInThere(name);
        Expected& expected = m_expected[name];
        if (there < expected.least || (expected.isExact && there != expected.least))
        {
            fault(u"%1 has the sign-in %2, and it was %3"_s.arg(name).arg(there).arg(expected.least));
        }
        expected = { there, true, expected.sealed };
        remember(name, expected);
        m_store->proved(name);
        m_awake.insert(name);
    }

    void signInAnew(const QString& name)
    {
        letCookiesGo();
        Expected& expected = m_expected[name];
        if (!expected.isExact) { return; }                  // Nobody gets a page in an empty one.
        ++expected.least;
        // First what is expected: this program may be ended by another thread, but never between these two.
        remember(name, expected);
        signIn(name, expected.least);
        note(u"signed in to %1: %2"_s.arg(name).arg(expected.least));
    }

    /** The browser makes its cookies anew. Without anything to go back to nobody can help that. */
    void breaks(const QString& name)
    {
        letCookiesGo();
        if (!m_store->canGoBack(name) || QFileInfo::exists(beside(name, ".failed"))) { return; }
        Expected& expected = m_expected[name];
        expected = { std::max(expected.sealed, 1), false, expected.sealed };
        remember(name, expected);
        write(live(name) + u'/' + Cookies, "SQLite format 3 made anew");
        note(u"emptied "_s + name);
    }

    void putAway(const QString& name)
    {
        m_awake.remove(name);
        const StoreResult result = ask(Task::PutAway, name);
        note(u"put away %1: %2 %3%4"_s.arg(name).arg(int(result.outcome)).arg(result.why, result.isRestLeft ? u", something is left"_s : QString()));
        Expected& expected = m_expected[name];
        if (result.outcome == Outcome::Done && expected.isExact)
        {
            expected.sealed = expected.least;
            remember(name, expected);
        }
        const SealedProfiles::State& now = m_store->state();
        compare(name, (now.noRoom + now.failed + now.inUse + now.onlyAtEnd).contains(name), u"while it sleeps"_s);
    }

    void compare(const QString& name, bool isNamed, const QString& when) const
    {
        // One that nobody can read now may be the newer one, so it is named, and here it looks as if there were nothing.
        const bool canBeRead = isReadable(name) || m_held != -1;
        if (isReadable(name) && !isNamed) { fault(u"%1 can be read, and nobody says so: %2"_s.arg(name, when)); }
        if (!canBeRead && isNamed) { fault(u"%1 cannot be read, and somebody says so: %2"_s.arg(name, when)); }
    }

    const QString m_folder;
    QRandomGenerator m_random;
    const End m_how;
    QHash<QString, Expected> m_expected;
    QSet<QString> m_awake;
    std::unique_ptr<SealedProfiles> m_store;
    std::atomic<int> m_steps = 0;
    std::optional<InTheWay> m_inTheWay;
    int m_held = -1;
};

} // namespace
#endif

class tst_vault_lives : public QObject
{
    Q_OBJECT

private slots:
    void losesNothingAndSaysWhatIsLeft();
};

void tst_vault_lives::losesNothingAndSaysWhatIsLeft()
{
#ifdef Q_OS_LINUX
    if (::geteuid() == 0) { QSKIP("Everybody lets root read"); }
    const int count = qEnvironmentVariableIsSet("COMMSHUB_LIVES") ? qEnvironmentVariableIntValue("COMMSHUB_LIVES") : 20;
    // The 25th has lost a sign-in, and the 39th has left one in the clear without a word, before both were put right.
    const int first = qEnvironmentVariableIsSet("COMMSHUB_SEED") ? qEnvironmentVariableIntValue("COMMSHUB_SEED") : 25;
    int ended = 0;
    int byForce = 0;
    for (int seed = first; seed < first + count; ++seed)
    {
        const QTemporaryDir folder;
        QVERIFY(folder.isValid() && QDir().mkpath(folder.filePath(u"vault"_s)));
        for (const QString& name : Names) { Start::lay(folder.path(), name, 1); }
        QRandomGenerator random { quint32(seed) };
        const int most = 3 + int(random.bounded(5));
        bool isAfterQuit = false;
        for (int n = 0; n < most + 2; ++n)
        {
            using End = Start::End;
            const End how = n >= most ? End::Quiet : random.bounded(2) == 0 ? End::Quit : End::ByForce;
            const quint32 next = random.generate();
            std::fflush(nullptr);
            const pid_t child = ::fork();
            QVERIFY(child != -1);
            if (child == 0) { ::_exit(Start(folder.path(), next, how).run(isAfterQuit)); }
            int status = 0;
            QCOMPARE(::waitpid(child, &status, 0), child);
            const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            isAfterQuit = code == 0;
            ended += code == 0 ? 1 : 0;
            byForce += code == 2 ? 1 : 0;
            QVERIFY2(code == 0 || code == 2, qPrintable(Start::story(folder.path(), seed, u"it has crashed"_s)));
        }
        const QStringList left = Start::left(folder.path());
        QVERIFY2(left.isEmpty(), qPrintable(Start::story(folder.path(), seed, u"for ever in the clear: "_s + left.join(u' '))));
    }
    // Or it would prove nothing.
    QVERIFY(ended > count && byForce > count / 2);
#else
    QSKIP("Hundreds of processes in a few seconds are possible only on Linux.");
#endif
}

int main(int argc, char** argv)
{
    // Without a QCoreApplication: every child makes its own.
    tst_vault_lives test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_vault_lives.moc"
