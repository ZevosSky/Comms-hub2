/**
 * @file main.cpp
 * @brief Command line, one copy per user, and the order in which the parts are created and destroyed.
 */
#include "app/AppPaths.h"
#include "app/HubApp.h"
#include "app/ProfileVault.h"
#include "app/SelfTest.h"
#include "app/SelfTestGuest.h"
#include "app/SingleInstance.h"
#include "app/SpareSignIns.h"
#include "app/VaultQuestion.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/Version.h"
#include "engine/Engine.h"
#ifdef __linux__
#include "platform/FreezeWatch.h"
#endif
#include "platform/InputMethod.h"
#include "platform/OwnMemory.h"
#include "platform/SureEnd.h"
#include "platform/dock/DockStage.h"
#include "ui/ThemeHost.h"
#include "ui/Words.h"
#include "update/Copy.h"
#include "update/Source.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QIcon>
#include <QScopeGuard>
#include <QSessionManager>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#ifdef __MINGW32__
#include <cxxabi.h>
#endif

#ifdef Q_OS_WIN
#include <QProcess>
#include <qt_windows.h>
#include <shellapi.h>
#else
#include <QSocketNotifier>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

constexpr char HelpText[] =
    "Usage: comms-hub [options]\n"
    "Comms Hub keeps your messaging web apps in one window.\n"
    "\n"
    "  --hidden              Start in the notification area.\n"
    "  --profile-dir <path>  Keep settings and sign-ins in this folder instead of the usual one.\n"
    "                        Choose one where only you can write.\n"
    "  --no-gpu              Draw without the graphics card, until the next start.\n"
    "  --self-test           Check the browser engine and the app on this PC, print the results and exit.\n"
    "  --encrypt             With --self-test: the same with encrypted sign-ins.\n"
    "  -v, --version         Print the version, on Linux also that of the web engine, and exit.\n"
    "  -h, --help            Print this help and exit.\n";

/** Set for the program that this one starts in its place, and taken away there at once: nobody else is to inherit it. */
constexpr auto GoesOn = "COMMSHUB_GOES_ON";                 // The starter for Windows knows the name as well.
constexpr auto AfterFailure = "after a failure";
constexpr auto AfterFreeze = "after a freeze";
constexpr auto AfterFreezes = "after two freezes";          ///< It only says so, and opens no page.

/** A new version has shown that it runs well when it has lived this long, or this long until the user quits it. */
constexpr int TrialMs = 30000;
constexpr int ShortTrialMs = 10000;

/** How this program goes on after its end. */
enum class Then { End, StartVisible, StartHidden, StartAfterFailure };

#ifdef Q_OS_WIN
/** From "everything is saved" to the end of the last page. It usually takes a fraction of a second. */
constexpr std::chrono::seconds LongestEnd(8);
/** Then the profiles are encrypted: a second for one of 20 MB on a slow PC, some ten for one of 300, and Edge may still be ending. What is not
 *  done by then is done after the next start, and that one says so. */
constexpr std::chrono::minutes LongestEncrypting(3);

/** Not while Windows itself ends, which waits for nobody. After the next start they are encrypted as well. */
void encryptAll(hub::ProfileVault& vault, const hub::SingleInstance& instance)
{
    if (GetSystemMetrics(SM_SHUTTINGDOWN) != 0) { return; }
    hub::endSurelyWithin(LongestEncrypting + LongestEnd);
    // Who has started the program again is not to wait for this.
    QObject::connect(&instance, &hub::SingleInstance::nextWaits, &vault, &hub::ProfileVault::stopEnd);
    vault.end(LongestEncrypting);
}

/** A Windows GUI program has no console. When it was started from one, this lets it print there. */
void attachConsole()
{
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output && output != INVALID_HANDLE_VALUE) { return; } // Redirected to a file or a pipe.
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) { return; }
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
}
#endif

/** Options that need neither a display nor a profile. Returns true when the program is done. */
bool answeredOnConsole(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        // The value of --profile-dir is not an option, whatever it looks like.
        if (std::strcmp(argv[i], "--profile-dir") == 0) { ++i; continue; }
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0)
        {
            const QByteArray mark(hub::update::Source::ours().mark); // Not the words themselves: they may be in no other build.
            std::puts(("Comms Hub " + QByteArray(hub::version()) + (mark.isEmpty() ? "" : " ") + mark).constData());
            // The scripts that make packages read this line as well.
            if (const QString engine = hub::Engine::installed(); !engine.isEmpty()) { std::puts(qUtf8Printable(engine)); }
            return true;
        }
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
        {
            std::fputs(HelpText, stdout);
            return true;
        }
    }
    return false;
}

#ifndef Q_OS_WIN
constexpr auto StoppedAt = "COMMSHUB_VAULT_STOPPED";        ///< Set like GoesOn: when the folder with the profiles was lost, in seconds since the computer was started.

constexpr qint64 OftenSeconds = 60;

int signalSockets[2] = { -1, -1 };
volatile std::sig_atomic_t isToldToEnd = 0;

/** Only write() is allowed in a signal handler. The event loop reads the other end. */
void onSignal(int)
{
    const int error = errno;
    isToldToEnd = 1;
    const char byte = 1;
    [[maybe_unused]] const ssize_t written = ::write(signalSockets[0], &byte, 1);
    errno = error;
}

/** Ctrl+C, `kill` and the end of a session close the app the way its own Quit does. */
void exitOnSignals(QObject* context)
{
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, signalSockets) != 0) { return; }
    auto* notifier = new QSocketNotifier(signalSockets[1], QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [notifier]()
    {
        notifier->setEnabled(false);
        QCoreApplication::exit(0);
    });
    struct sigaction action {};
    action.sa_handler = onSignal;
    action.sa_flags = SA_RESTART;
    sigemptyset(&action.sa_mask);
    for (const int number : { SIGINT, SIGTERM, SIGHUP }) { sigaction(number, &action, nullptr); }
}

/** The event loop has ended, and nobody hears of them any more. */
void endOnSignals()
{
    for (const int number : { SIGINT, SIGTERM, SIGHUP }) { std::signal(number, SIG_DFL); }
}
#endif

#ifndef Q_OS_WIN
/**
 * On a desktop that Qt has no plugin for, its plainest one takes over, and that one can't change between light and dark:
 * neither this app's windows nor its pages would follow the user's choice. The GNOME one can. True: the variable was set
 * for this and is not meant for the programs that are started from here.
 */
bool choosePlatformTheme()
{
    if (qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")) { return false; }
    const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toUpper().split(u':', Qt::SkipEmptyParts);
    const QStringList known { u"KDE"_s, u"GNOME"_s, u"X-CINNAMON"_s, u"PANTHEON"_s, u"UNITY"_s, u"MATE"_s, u"XFCE"_s, u"LXDE"_s, u"LXQT"_s };
    const auto isKnown = [&](const QString& desktop) { return known.contains(desktop); };
    return std::ranges::none_of(desktops, isKnown) && qputenv("QT_QPA_PLATFORMTHEME", "gnome");
}
#endif

struct Again
{
    Then then = Then::End;
    qint64 stoppedAt = 0;                                   ///< See StoppedAt. 0: that was not why.
    bool stoppedTwice = false;                              ///< Not again, then.
    bool wasFrozen = false;                                 ///< The engine was why.
    bool isStuck = false;                                   ///< It still is, for good. So another thread than the main one starts the next program.
};

/** startAgain(), for a program that will never come to the end of run(). Empty on Windows. */
using StartNow = std::function<void(const Again&)>;

struct Wishes
{
    QString problem;                                        ///< Why the command line makes no sense. Mostly empty.
    QString folder;                                         ///< Empty: the usual one.
    bool hidden = false;
    bool selfTest = false;
    bool encrypts = false;                                  ///< The self-test does. For everything else there is a switch in the settings.
    std::optional<QStringList> guest;                       ///< See SelfTestGuest.h. Not in the help, for nobody has a use for it.
    bool namesPlatform = false;                             ///< One of Qt's, for example -platform wayland.
    bool goesOn = false;                                    ///< Started by itself, see Then. Not from the command line.
    bool hasFailed = false;                                 ///< Started because a new version could not go on.
    qint64 stoppedAt = 0;                                   ///< The same, see StoppedAt.
    bool wasFrozen = false;                                 ///< The same, and the reason was not the folder but the engine.
    bool wasFrozenTwice = false;
};

Wishes readCommandLine(const QStringList& arguments)
{
    QCommandLineParser parser;
    const QCommandLineOption hidden(u"hidden"_s);
    const QCommandLineOption selfTest(u"self-test"_s);
    const QCommandLineOption encrypt(u"encrypt"_s);
    const QCommandLineOption profile(u"profile-dir"_s, {}, u"path"_s);
    const QCommandLineOption guest(u"self-test-guest"_s);
    const QCommandLineOption noGpu(u"no-gpu"_s);            // Of the engine, see GraphicsCard.h. Here it only has to be known.
    parser.addOptions({ hidden, selfTest, encrypt, guest, profile, noGpu });
    Wishes wishes;
    if (!parser.parse(arguments)) { wishes.problem = parser.errorText(); }
    wishes.folder = parser.value(profile);
    wishes.hidden = parser.isSet(hidden);
    wishes.selfTest = parser.isSet(selfTest);
    wishes.encrypts = parser.isSet(encrypt);
    if (parser.isSet(guest)) { wishes.guest = parser.positionalArguments(); }
    // A forgotten path would make the next option the name of a folder.
    if (wishes.problem.isEmpty() && parser.isSet(profile) && (wishes.folder.isEmpty() || wishes.folder.startsWith(u'-')))
    {
        wishes.problem = u"--profile-dir needs a folder."_s;
    }
    if (wishes.problem.isEmpty() && wishes.encrypts && !wishes.selfTest) { wishes.problem = u"--encrypt belongs to --self-test. The settings have a switch for it."_s; }
    return wishes;
}

hub::AppPaths pathsFor(const QString& folder)
{
    return folder.isEmpty() ? hub::AppPaths::standard() : hub::AppPaths::custom(folder);
}

/** The user has decided for the dock as well. */
bool namesPlatform(const QList<QByteArray>& arguments)
{
    return arguments.contains("-platform") || arguments.contains("--platform");
}

#ifndef Q_OS_WIN
/**
 * On some Wayland desktops the dock works only through X11, and Qt has to know that before it starts. As an argument, because
 * the programs that are started from here would inherit a variable. The full window stays with Wayland.
 */
void choosePlatform(QList<QByteArray>& arguments)
{
    QStringList readable;
    for (const QByteArray& argument : std::as_const(arguments)) { readable.append(QString::fromLocal8Bit(argument)); }
    const Wishes wishes = readCommandLine(readable);
    if (wishes.selfTest || hub::savedSettings(pathsFor(wishes.folder).data).windowMode != hub::WindowMode::Dock) { return; }
    const QByteArray platform = hub::DockStage::platformForDock();
    if (platform.isEmpty()) { return; }
    arguments.insert(1, "-platform");
    arguments.insert(2, platform + ";wayland");
}

/**
 * For a program that goes on in the process of another one. The engine's helpers end when nobody talks to them any more, and the one that shows
 * the profiles when it has written the last of them. Nobody else would ever ask for them, and they would stay as dead entries.
 */
void awaitHelpers()
{
    for (int i = 0; i < 100 && ::waitpid(-1, nullptr, WNOHANG) >= 0; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
}

/**
 * The same program once more, in the same process and as it was started. `program` is its file. The link leads there, too, but the
 * process would then be called "exe", and an update has put another file at that path.
 */
[[noreturn]] void startAgain(const QByteArray& program, QList<QByteArray> arguments, const Again& again)
{
    for (const QString& open : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System))
    {
        const int number = open.toInt();
        if (number <= STDERR_FILENO) { continue; }
        // Of a stuck program other threads still write, and the next file to be opened would get the number of one that they write to. So the
        // system closes them all when it ends the threads, and the next program waits for the helpers.
        if (again.isStuck) { ::fcntl(number, F_SETFD, FD_CLOEXEC); }
        else { ::close(number); }
    }
    if (!again.isStuck) { awaitHelpers(); }
    endOnSignals();
    // Only now, when it was to start again already. The session ends, for example. And at once: libraries that tidy up behind us would wait
    // for threads that have lost their files above.
    if (isToldToEnd) { ::_exit(0); }
    if (again.then != Then::StartAfterFailure) { arguments.removeAll("--hidden"); }
    if (again.then == Then::StartHidden) { arguments.append("--hidden"); }
    std::vector<char*> pointers;
    for (QByteArray& argument : arguments) { pointers.push_back(argument.data()); }
    pointers.push_back(nullptr);
    qputenv(GoesOn, again.wasFrozen ? (again.stoppedTwice ? AfterFreezes : AfterFreeze) : again.then == Then::StartAfterFailure ? AfterFailure : "1");
    if (again.stoppedAt != 0) { qputenv(StoppedAt, QByteArray::number(again.stoppedAt)); }
    hub::closeMemory();                                     // The new one is open again, but it inherits the limits.
    ::execv(program.constData(), pointers.data());
    ::execv("/proc/self/exe", pointers.data());             // The file is gone: an update is under way.
    std::fprintf(stderr, "Comms Hub: could not start again: %s\n", std::strerror(errno));
    ::_exit(1);
}
#else
/** The same program once more, as it was started, and as the very last thing that this one does: the new one waits only a while for it. */
void startAtTheEnd(Then then)
{
    QStringList arguments;
    int count = 0;
    if (LPWSTR* const given = CommandLineToArgvW(GetCommandLineW(), &count)) // Qt has taken its own out of what it says.
    {
        for (int i = 1; i < count; ++i) { arguments.append(QString::fromWCharArray(given[i])); }
        LocalFree(given);
    }
    if (then != Then::StartAfterFailure) { arguments.removeAll(u"--hidden"_s); }
    if (then == Then::StartHidden) { arguments.append(u"--hidden"_s); }
    std::wstring program(32768, L'\0');                     // Not from Qt, which may be gone already.
    program.resize(GetModuleFileNameW(nullptr, program.data(), static_cast<DWORD>(program.size())));
    hub::setLastAct([program = QString::fromStdWString(program), arguments, then]()
    {
        qputenv(GoesOn, then == Then::StartAfterFailure ? AfterFailure : "1");
        QProcess::startDetached(program, arguments);
    });
}
#endif

int failToStart(const QString& message)
{
    std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(message));
    hub::Box box(u"Comms Hub"_s, u"Comms Hub could not start"_s, message, { u"Close"_s }, nullptr);
    box.setWarning();
    box.exec();
    return 1;
}

#ifdef Q_OS_LINUX
/**
 * Chromium writes a cookie half a minute after it has come. Twenty seconds of that have passed when the freeze is certain, and the threads that
 * write are not a part of it.
 */
constexpr std::chrono::seconds LastWrites(11);

/** The helper of the encrypted folder has gone: the browser gets an error for each of its files, and nothing that a page does now can be kept.
 *  Or the engine has frozen. */
Again afterStopping(const Wishes& wishes, bool isHidden)
{
    const qint64 now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    Again again;
    again.stoppedAt = std::max<qint64>(now, 1);
    again.stoppedTwice = wishes.stoppedAt != 0 && now - wishes.stoppedAt < OftenSeconds;
    again.then = again.stoppedTwice ? Then::End : isHidden ? Then::StartHidden : Then::StartVisible;
    return again;
}
#endif

int runHub(QApplication& app, const Wishes& wishes, hub::VaultMount* mount, [[maybe_unused]] const StartNow& startNow, Again& again)
{
    const bool standard = wishes.folder.isEmpty();
    const hub::AppPaths paths = pathsFor(wishes.folder);
    // Whatever ends the program before the engine is asked for has nothing to do with a new version.
    auto tooEarly = qScopeGuard([] { hub::update::saidNothing(); });
    QString warning;
    if (const QString problem = paths.prepare(&warning); !problem.isEmpty()) { return failToStart(problem); }
    if (!warning.isEmpty()) { std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(warning)); }

    // From here on, for it may have to wait for the user.
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &app, [](QSessionManager& session)
    {
        hub::update::saidNothing();                         // The system may end this process at any moment now.
        // The login item starts the app when the user wants that; the session manager must not add a second start.
        session.setRestartHint(QSessionManager::RestartNever);
    });

    // Before the engine touches the profiles: two browsers on one profile damage it.
    hub::SingleInstance instance(paths.data);
    switch (hub::claimOrAsk(instance))
    {
    case hub::SingleInstance::Role::Primary: break;
    case hub::SingleInstance::Role::Secondary: return 0;
    case hub::SingleInstance::Role::Silent:
        return failToStart(u"It is already running but does not answer. End it in the task manager, then try again."_s);
    case hub::SingleInstance::Role::Failed:
        return failToStart(u"The folder %1 cannot be written."_s.arg(QDir::toNativeSeparators(paths.data)));
    }
    paths.discardDumps();

    // Somebody may click on the icon before there is a window.
    bool isWanted = false;
    hub::ProfileVault vault(paths.profiles(), hub::VaultPlaces::standard(paths.data), mount);
    if (hub::update::isOnTrial()) { vault.leaveForNextTime(); }
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &vault, [&isWanted] { isWanted = true; });
    if (vault.isThere())                                    // Whatever the settings say: they may be older than what lies on the disk.
    {
        hub::ThemeHost::instance().apply(hub::savedSettings(paths.data)); // What is asked before the program is there looks like the program.
        hub::VaultQuestion question(vault, wishes.hidden);
        if (wishes.stoppedAt != 0) { question.setReason(wishes.wasFrozen ? hub::words::hadFrozen() : hub::words::folderHadStopped()); }
        QObject::connect(&instance, &hub::SingleInstance::showRequested, &question, &hub::VaultQuestion::call);
        if (!question.open())
        {
            // The one before may still have a helper that works.
            if (vault.state().stage == hub::VaultState::Stage::NoMount) { tooEarly.dismiss(); }
            return 0;
        }
        isWanted = isWanted || question.isCalled();
    }
    tooEarly.dismiss();
#ifndef Q_OS_WIN
    for (const QString& folder : QSet<QString> { vault.root(), paths.profiles() }) // Some may still lie in the clear.
    {
        if (hub::update::isOnTrial())
        {
            const hub::update::State state = hub::update::readState(hub::update::ownCopy().root);
            hub::spare::keep(folder, QString::fromStdString(state.before));
        }
        else { hub::spare::settle(folder, QString::fromLatin1(hub::version())); }
    }
#endif

    QString error;
    const auto rootOf = [&vault](const QString& folder) { return vault.rootOf(folder); };
    std::unique_ptr<hub::Engine> engine = hub::Engine::create({ vault.root(), wishes.goesOn, rootOf, vault.store(), vault.isMounted() }, &error);
#ifdef Q_OS_LINUX
    if (!engine && vault.hasStopped())
    {
        hub::update::saidNothing();
        again = afterStopping(wishes, wishes.hidden && !isWanted);
        return 0;
    }
#endif
    if (!engine)
    {
        // The version from before could do it, so nobody has to start this one three times. Once: that one may fail as well.
        if (wishes.hasFailed || !hub::update::giveUp()) { return failToStart(error); }
        std::fprintf(stderr, "Comms Hub: %s Going back to the version before.\n", qUtf8Printable(error));
        again.then = Then::StartAfterFailure;
        return 1;
    }

    hub::HubOptions options;
    options.dataFolder = paths.data;
    options.folderWarning = warning;
    options.electronFolder = paths.electron;
    options.vault = &vault;
    options.vaultHadStopped = wishes.stoppedAt != 0 && !wishes.wasFrozen;
    options.hadFrozen = wishes.wasFrozen;
    options.startHidden = wishes.hidden && !isWanted;
    options.startShown = wishes.goesOn && !wishes.hidden;
    options.standardProfile = standard;
    if (wishes.namesPlatform) { options.dockPlatform = [] { return QByteArray(); }; } // Started again, it would name the same one.
    [[maybe_unused]] hub::Engine* const used = engine.get();
    // Declared after everything it needs, so it is gone before any of that, and before QApplication.
    auto owned = std::make_unique<hub::HubApp>(std::move(options), std::move(engine));
    hub::HubApp& hub = *owned;
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &hub, &hub::HubApp::reveal);
    const auto end = [&again](Then wanted)
    {
        again.then = wanted;
#ifdef Q_OS_WIN
        if (wanted != Then::End) { startAtTheEnd(wanted); }
        // Everything is saved. What is left are calls into Edge and Explorer, and each of them can hang.
        hub::endSurelyWithin(LongestEnd);
#endif
        // exit() and not quit(): quit() asks every window to close first, and closing the main window means "to the tray".
        QCoreApplication::exit(0);
    };
    QObject::connect(&hub, &hub::HubApp::quitRequested, &app, [end]() { end(Then::End); });
    QObject::connect(&hub, &hub::HubApp::restartRequested, &app, [end](bool hidden) { end(hidden ? Then::StartHidden : Then::StartVisible); });
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &hub, [&hub] { hub.saveNow(); });
#ifdef Q_OS_LINUX
    QObject::connect(&vault, &hub::ProfileVault::stopped, &app, [&]()
    {
        const QWidgetList windows = QApplication::topLevelWidgets();
        again = afterStopping(wishes, std::ranges::none_of(windows, &QWidget::isVisible));
        QCoreApplication::exit(0);
    });
#endif
#ifdef Q_OS_WIN
    // After a crash Windows starts it again, once it has run for a minute. After a restart of the computer the login item does.
    if (standard) { RegisterApplicationRestart(L"", RESTART_NO_PATCH | RESTART_NO_REBOOT); }
#else
    exitOnSignals(&hub);
#endif
#ifdef Q_OS_LINUX
    std::optional<hub::FreezeWatch> freezeWatch(std::in_place, [&wishes, &startNow, used]()
    {
        std::fputs("Comms Hub: the browser engine has frozen. Starting again.\n", stderr);
        used->endPages();
        std::this_thread::sleep_for(LastWrites);
        Again next = afterStopping(wishes, false);
        next.wasFrozen = next.isStuck = true;
        startNow(next);
    });
#endif
    hub.start();
    QElapsedTimer sinceStart;
    sinceStart.start();
    const auto ranWell = [&vault]
    {
        hub::update::ranWell();
        if (!hub::update::isOnTrial()) { vault.goOn(); }
    };
    QTimer::singleShot(TrialMs, &hub, ranWell);
    const int result = QCoreApplication::exec();
#ifdef Q_OS_LINUX
    freezeWatch.reset();
#endif
    if (sinceStart.hasExpired(ShortTrialMs)) { ranWell(); }
    else { hub::update::saidNothing(); }
    owned.reset();
#ifdef Q_OS_WIN
    if (again.then == Then::End && vault.store())
    {
        encryptAll(vault, instance);
        paths.discardDumps();                               // A page that has crashed in this run may have left one, with what it had in memory.
    }
#endif
    return result;
}

int run(int& argc, char** argv, bool platformIsNamed, hub::VaultMount* mount, const StartNow& startNow, Again& again)
{
    const QByteArray goesOn = qgetenv(GoesOn);
    qunsetenv(GoesOn);
#ifndef Q_OS_WIN
    const bool themeChosen = choosePlatformTheme();
    std::optional<hub::InputMethodForStart> inputMethod(std::in_place);
    const qint64 stoppedAt = qEnvironmentVariableIntegerValue(StoppedAt).value_or(0);
    qunsetenv(StoppedAt);
#endif
    QApplication app(argc, argv);
#ifndef Q_OS_WIN
    inputMethod.reset();
    if (themeChosen) { qunsetenv("QT_QPA_PLATFORMTHEME"); }
#endif
    QCoreApplication::setApplicationVersion(QString::fromLatin1(hub::version()));
    QGuiApplication::setApplicationDisplayName(u"Comms Hub"_s);
    QGuiApplication::setDesktopFileName(u"com.garyyang.commshub.native"_s);
    // The app lives on in the notification area and in the dock; it ends only through quitRequested.
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setWindowIcon(QIcon(u":/icon.png"_s));
    const hub::ThemeHost look; // Outlives every window: they are gone when runHub() returns.

    Wishes wishes = readCommandLine(QCoreApplication::arguments());
    wishes.namesPlatform = platformIsNamed;                 // Qt has taken it out.
    wishes.goesOn = !goesOn.isEmpty();
    wishes.hasFailed = goesOn == AfterFailure;
    wishes.wasFrozenTwice = goesOn == AfterFreezes;
    wishes.wasFrozen = wishes.wasFrozenTwice || goesOn == AfterFreeze;
#ifndef Q_OS_WIN
    wishes.stoppedAt = stoppedAt;
#endif
    if (!wishes.problem.isEmpty())
    {
        hub::update::saidNothing();
        std::fprintf(stderr, "Comms Hub: %s\n\n%s", qUtf8Printable(wishes.problem), HelpText);
        return 2;
    }
    // Neither is a try of a new version: the accounts are made up.
    if (wishes.selfTest || wishes.guest) { hub::update::saidNothing(); }
    if (wishes.selfTest) { return hub::runSelfTest(wishes.encrypts); }
    if (wishes.guest) { return hub::runSelfTestGuest(*wishes.guest); }
    const int result = wishes.wasFrozenTwice ? 1 : runHub(app, wishes, mount, startNow, again);
    if (!again.stoppedTwice && !wishes.wasFrozenTwice) { return result; }
#ifndef Q_OS_WIN
    endOnSignals();
#endif
    hub::Box box(u"Comms Hub"_s, u"Comms Hub had to end"_s,
                 wishes.wasFrozenTwice
                     ? u"It has stopped answering twice in a row. Your pages were closed, and unsent text may be gone."_s
                     : u"The encrypted folder with your apps' data has stopped twice. Your pages were closed to keep that data whole."_s,
                 { u"Quit"_s, u"Try again"_s }, nullptr);
    box.setWarning();
    box.setDefault(1);
    std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(box.detail()));
    again = { .then = box.exec() == 1 ? Then::StartVisible : Then::End, .wasFrozen = wishes.wasFrozenTwice };
    return 1;
}

} // namespace

#ifdef Q_OS_WIN
/**
 * What the starter (src/starter/main.cpp) calls in the version it has chosen. The starter on a PC may be older than this version, so
 * this stays as it is. `counted`: this start is one of the tries that a new version has.
 */
extern "C" Q_DECL_EXPORT int hubMain(int argc, char** argv, [[maybe_unused]] int starter, int counted)
#else
int main(int argc, char** argv)
#endif
{
#ifdef Q_OS_WIN
    hub::guardMemory();
    // No library is ever loaded from the folder the program happens to be started in.
    SetDllDirectoryW(L"");
    attachConsole();
#endif
#ifdef __MINGW32__
    // What is asked for first also comes first when a thread ends. Otherwise the runtime frees what Qt still needs for its own end of one.
    abi::__cxa_thread_atexit([](void*) {}, nullptr, nullptr);
#endif
    if (answeredOnConsole(argc, argv)) { return 0; }
#ifdef Q_OS_WIN
    hub::update::setCounted(counted != 0);
    // Qt would look beside the starter. In a build folder windeployqt puts them beside the libraries.
    const QString libraries = QString::fromStdWString(hub::update::ownCopy().folder.wstring());
    QCoreApplication::setLibraryPaths({ libraries + u"/plugins"_s, libraries });
#else
    if (const QByteArray goesOn = qgetenv(GoesOn); goesOn == AfterFreeze || goesOn == AfterFreezes) { awaitHelpers(); }
    hub::update::startWhatCounts(argv, hub::version());     // Before anything is opened.
    hub::guardMemory();                                     // Not before: what is started there inherits a limit.
#endif

    const QList<QByteArray> started(argv, argv + argc);     // Both the engine and Qt take out what is theirs.
    hub::Engine::prepareProcess(argc, argv);
    QCoreApplication::setApplicationName(u"Comms Hub Native"_s); // Names the folder of the settings as well.
    Again again;
#ifdef Q_OS_WIN
    const int result = run(argc, argv, namesPlatform(started), nullptr, {}, again);
    if (again.then == Then::StartAfterFailure) { startAtTheEnd(again.then); }
    hub::endNow(result);                                    // Every object of ours is gone by now.
    return result;
#else
    const QByteArray program = QFile::encodeName(QFile::symLinkTarget(u"/proc/self/exe"_s));
    QList<QByteArray> arguments(argv, argv + argc);
    if (!namesPlatform(started)) { choosePlatform(arguments); }
    std::vector<char*> pointers;
    for (QByteArray& argument : arguments) { pointers.push_back(argument.data()); }
    int count = int(pointers.size());
    pointers.push_back(nullptr);
#ifdef Q_OS_LINUX
    hub::VaultMount mount;                                  // Out here, because the browser writes until QApplication has gone.
    hub::VaultMount* const vault = &mount;
#else
    hub::VaultMount* const vault = nullptr;
#endif
    const auto startNow = [&](const Again& next) { startAgain(program, started, next); };
    const int result = run(count, pointers.data(), namesPlatform(started), vault, startNow, again);
    if (again.then != Then::End) { startAgain(program, started, again); }
    return result;
#endif
}
