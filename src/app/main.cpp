/**
 * @file main.cpp
 * @brief Command line, one copy per user, and the order in which the parts are created and destroyed.
 */
#include "app/AppPaths.h"
#include "app/HubApp.h"
#include "app/SelfTest.h"
#include "app/SingleInstance.h"
#include "app/SpareSignIns.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/Version.h"
#include "engine/Engine.h"
#include "platform/InputMethod.h"
#include "platform/OwnMemory.h"
#include "platform/SureEnd.h"
#include "platform/dock/DockStage.h"
#include "ui/ThemeHost.h"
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
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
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
    "  --self-test           Check the browser engine and the app on this PC, print the results and exit.\n"
    "  -v, --version         Print the version, on Linux also that of the web engine, and exit.\n"
    "  -h, --help            Print this help and exit.\n";

/** Set for the program that this one starts in its place, and taken away there at once: nobody else is to inherit it. */
constexpr auto GoesOn = "COMMSHUB_GOES_ON";                 // The starter for Windows knows the name as well.
constexpr auto AfterFailure = "after a failure";

/** A new version has shown that it runs well when it has lived this long, or this long until the user quits it. */
constexpr int TrialMs = 30000;
constexpr int ShortTrialMs = 10000;

/** How this program goes on after its end. */
enum class Then { End, StartVisible, StartHidden, StartAfterFailure };

#ifdef Q_OS_WIN
/** From "everything is saved" to the end of the process. It usually takes a fraction of a second. */
constexpr std::chrono::seconds LongestEnd(8);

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
int signalSockets[2] = { -1, -1 };

/** Only write() is allowed in a signal handler. The event loop reads the other end. */
void onSignal(int)
{
    const int error = errno;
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

struct Wishes
{
    QString problem;                                        ///< Why the command line makes no sense. Mostly empty.
    QString folder;                                         ///< Empty: the usual one.
    bool hidden = false;
    bool selfTest = false;
    bool namesPlatform = false;                             ///< One of Qt's, for example -platform wayland.
    bool goesOn = false;                                    ///< Started by itself, see Then. Not from the command line.
    bool hasFailed = false;                                 ///< Started because a new version could not go on.
};

Wishes readCommandLine(const QStringList& arguments)
{
    QCommandLineParser parser;
    const QCommandLineOption hidden(u"hidden"_s);
    const QCommandLineOption selfTest(u"self-test"_s);
    const QCommandLineOption profile(u"profile-dir"_s, {}, u"path"_s);
    parser.addOptions({ hidden, selfTest, profile });
    Wishes wishes;
    if (!parser.parse(arguments)) { wishes.problem = parser.errorText(); }
    wishes.folder = parser.value(profile);
    wishes.hidden = parser.isSet(hidden);
    wishes.selfTest = parser.isSet(selfTest);
    // A forgotten path would make the next option the name of a folder.
    if (wishes.problem.isEmpty() && parser.isSet(profile) && (wishes.folder.isEmpty() || wishes.folder.startsWith(u'-')))
    {
        wishes.problem = u"--profile-dir needs a folder."_s;
    }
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
    if (wishes.selfTest || hub::savedWindowMode(pathsFor(wishes.folder).data) != hub::WindowMode::Dock) { return; }
    const QByteArray platform = hub::DockStage::platformForDock();
    if (platform.isEmpty()) { return; }
    arguments.insert(1, "-platform");
    arguments.insert(2, platform + ";wayland");
}

/**
 * The same program once more, in the same process and as it was started. `program` is its file. The link leads there, too, but the
 * process would then be called "exe", and an update has put another file at that path.
 */
int startAgain(const QByteArray& program, QList<QByteArray> arguments, Then then)
{
    // The engine's helpers end when nobody talks to them any more. The program that starts now would never ask for them, and they
    // would stay as dead entries of its own.
    for (const QString& open : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System))
    {
        if (const int number = open.toInt(); number > STDERR_FILENO) { ::close(number); }
    }
    for (int i = 0; i < 100 && ::waitpid(-1, nullptr, WNOHANG) >= 0; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    if (then != Then::StartAfterFailure) { arguments.removeAll("--hidden"); }
    if (then == Then::StartHidden) { arguments.append("--hidden"); }
    std::vector<char*> pointers;
    for (QByteArray& argument : arguments) { pointers.push_back(argument.data()); }
    pointers.push_back(nullptr);
    qputenv(GoesOn, then == Then::StartAfterFailure ? AfterFailure : "1");
    hub::closeMemory();                                     // The new one is open again, but it inherits the limits.
    ::execv(program.constData(), pointers.data());
    ::execv("/proc/self/exe", pointers.data());             // The file is gone: an update is under way.
    std::fprintf(stderr, "Comms Hub: could not start again: %s\n", std::strerror(errno));
    return 1;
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

int runHub(QApplication& app, const Wishes& wishes, Then& then)
{
    const bool standard = wishes.folder.isEmpty();
    const hub::AppPaths paths = pathsFor(wishes.folder);
    // Whatever ends the program before the engine is asked for has nothing to do with a new version.
    auto tooEarly = qScopeGuard([] { hub::update::saidNothing(); });
    QString warning;
    if (const QString problem = paths.prepare(&warning); !problem.isEmpty()) { return failToStart(problem); }
    if (!warning.isEmpty()) { std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(warning)); }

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
    tooEarly.dismiss();
#ifndef Q_OS_WIN
    if (hub::update::isOnTrial())
    {
        const hub::update::State state = hub::update::readState(hub::update::ownCopy().root);
        hub::spare::keep(paths.profiles(), QString::fromStdString(state.before));
    }
    else { hub::spare::settle(paths.profiles(), QString::fromLatin1(hub::version())); }
#endif

    QString error;
    std::unique_ptr<hub::Engine> engine = hub::Engine::create({ paths.profiles(), wishes.goesOn }, &error);
    if (!engine)
    {
        // The version from before could do it, so nobody has to start this one three times. Once: that one may fail as well.
        if (wishes.hasFailed || !hub::update::giveUp()) { return failToStart(error); }
        std::fprintf(stderr, "Comms Hub: %s Going back to the version before.\n", qUtf8Printable(error));
        then = Then::StartAfterFailure;
        return 1;
    }

    hub::HubOptions options;
    options.dataFolder = paths.data;
    options.folderWarning = warning;
    options.electronFolder = paths.electron;
    options.startHidden = wishes.hidden;
    options.startShown = wishes.goesOn && !wishes.hidden;
    options.standardProfile = standard;
    if (wishes.namesPlatform) { options.dockPlatform = [] { return QByteArray(); }; } // Started again, it would name the same one.
    // Declared after everything it needs, so it is gone before any of that, and before QApplication.
    hub::HubApp hub(std::move(options), std::move(engine));
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &hub, &hub::HubApp::reveal);
    const auto end = [&then](Then wanted)
    {
        then = wanted;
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
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &hub, [&hub](QSessionManager& session)
    {
        hub.saveNow();
        hub::update::saidNothing();                         // The system may end this process at any moment now.
        // The login item starts the app when the user wants that; the session manager must not add a second start.
        session.setRestartHint(QSessionManager::RestartNever);
    });
#ifdef Q_OS_WIN
    // After a crash Windows starts it again, once it has run for a minute. After a restart of the computer the login item does.
    if (standard) { RegisterApplicationRestart(L"", RESTART_NO_PATCH | RESTART_NO_REBOOT); }
#else
    exitOnSignals(&hub);
#endif
    hub.start();
    QElapsedTimer sinceStart;
    sinceStart.start();
    QTimer::singleShot(TrialMs, &hub, &hub::update::ranWell);
    const int result = QCoreApplication::exec();
    if (sinceStart.hasExpired(ShortTrialMs)) { hub::update::ranWell(); }
    else { hub::update::saidNothing(); }
    return result;
}

int run(int& argc, char** argv, bool platformIsNamed, Then& then)
{
    const QByteArray goesOn = qgetenv(GoesOn);
    qunsetenv(GoesOn);
#ifndef Q_OS_WIN
    const bool themeChosen = choosePlatformTheme();
    std::optional<hub::InputMethodForStart> inputMethod(std::in_place);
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
    if (!wishes.problem.isEmpty())
    {
        hub::update::saidNothing();
        std::fprintf(stderr, "Comms Hub: %s\n\n%s", qUtf8Printable(wishes.problem), HelpText);
        return 2;
    }
    if (wishes.selfTest)
    {
        hub::update::saidNothing();                         // It has made up accounts, so it is no try of a new version.
        return hub::runSelfTest();
    }
    return runHub(app, wishes, then);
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
    hub::update::startWhatCounts(argv, hub::version());     // Before anything is opened.
#endif
    hub::guardMemory();

    const QList<QByteArray> started(argv, argv + argc);     // Both the engine and Qt take out what is theirs.
    hub::Engine::prepareProcess(argc, argv);
    QCoreApplication::setApplicationName(u"Comms Hub Native"_s); // Names the folder of the settings as well.
    Then then = Then::End;
#ifdef Q_OS_WIN
    const int result = run(argc, argv, namesPlatform(started), then);
    if (then == Then::StartAfterFailure) { startAtTheEnd(then); }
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
    const int result = run(count, pointers.data(), namesPlatform(started), then);
    return then == Then::End ? result : startAgain(program, started, then);
#endif
}
