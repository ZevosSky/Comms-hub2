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
#include "app/VaultQuestion.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "engine/Engine.h"
#include "platform/InputMethod.h"
#include "platform/OwnMemory.h"
#include "platform/SureEnd.h"
#include "platform/dock/DockStage.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QIcon>
#include <QSessionManager>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#ifdef Q_OS_WIN
#include <qt_windows.h>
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

#ifdef Q_OS_WIN
/** From "everything is saved" to the end of the last page. It usually takes a fraction of a second. */
constexpr std::chrono::seconds LongestEnd(8);
/** Then the profiles are encrypted, which takes a second or two. What is not done by then is done after the next start. */
constexpr std::chrono::seconds LongestEncrypting(60);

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
            std::puts("Comms Hub " COMMSHUB_VERSION);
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
// Both are set for the program that startAgain() starts, and taken away there at once: nobody else is to inherit them.
constexpr auto GoesOn = "COMMSHUB_GOES_ON";
constexpr auto StoppedAt = "COMMSHUB_VAULT_STOPPED";        ///< When the folder with the profiles was lost, in seconds since the computer was started.

constexpr qint64 OftenSeconds = 60;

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

/** The user wants the program to end and start anew, or there is no other way to go on. */
struct Again
{
    bool isWanted = false;
    bool hidden = false;                                    ///< As it was. Otherwise the user is waiting for the window.
    qint64 stoppedAt = 0;                                   ///< See StoppedAt. 0: that was not why.
    bool stoppedTwice = false;                              ///< Not again, then.
};

struct Wishes
{
    QString problem;                                        ///< Why the command line makes no sense. Mostly empty.
    QString folder;                                         ///< Empty: the usual one.
    bool hidden = false;
    bool selfTest = false;
    std::optional<QStringList> guest;                       ///< See SelfTestGuest.h. Not in the help, for nobody has a use for it.
    bool namesPlatform = false;                             ///< One of Qt's, for example -platform wayland.
    // From startAgain(), not from the command line.
    bool goesOn = false;
    qint64 stoppedAt = 0;
};

Wishes readCommandLine(const QStringList& arguments)
{
    QCommandLineParser parser;
    const QCommandLineOption hidden(u"hidden"_s);
    const QCommandLineOption selfTest(u"self-test"_s);
    const QCommandLineOption profile(u"profile-dir"_s, {}, u"path"_s);
    const QCommandLineOption guest(u"self-test-guest"_s);
    parser.addOptions({ hidden, selfTest, guest, profile });
    Wishes wishes;
    if (!parser.parse(arguments)) { wishes.problem = parser.errorText(); }
    wishes.folder = parser.value(profile);
    wishes.hidden = parser.isSet(hidden);
    wishes.selfTest = parser.isSet(selfTest);
    if (parser.isSet(guest)) { wishes.guest = parser.positionalArguments(); }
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
 * process would then be called "exe".
 */
int startAgain(const QByteArray& program, QList<QByteArray> arguments, const Again& again)
{
    // The engine's helpers end when nobody talks to them any more, and the one that shows the profiles when it has written the last of
    // them. The program that starts now would never ask for them, and they would stay as dead entries of its own.
    for (const QString& open : QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System))
    {
        if (const int number = open.toInt(); number > STDERR_FILENO) { ::close(number); }
    }
    for (int i = 0; i < 100 && ::waitpid(-1, nullptr, WNOHANG) >= 0; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    arguments.removeAll("--hidden");
    if (again.hidden) { arguments.insert(1, "--hidden"); }
    std::vector<char*> pointers;
    for (QByteArray& argument : arguments) { pointers.push_back(argument.data()); }
    pointers.push_back(nullptr);
    qputenv(GoesOn, "1");
    if (again.stoppedAt != 0) { qputenv(StoppedAt, QByteArray::number(again.stoppedAt)); }
    hub::closeMemory();                                     // The new one is open again, but it inherits the limits.
    ::execv(program.constData(), pointers.data());
    ::execv("/proc/self/exe", pointers.data());             // The file is gone: an update is under way.
    std::fprintf(stderr, "Comms Hub: could not start again: %s\n", std::strerror(errno));
    return 1;
}
#endif

int failToStart(const QString& message, const QString& title = u"Comms Hub could not start"_s)
{
    std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(message));
    hub::Box box(u"Comms Hub"_s, title, message, { u"Close"_s }, nullptr);
    box.setWarning();
    box.exec();
    return 1;
}

int runHub(QApplication& app, const Wishes& wishes, hub::VaultMount* mount, Again& again)
{
    const bool standard = wishes.folder.isEmpty();
    const hub::AppPaths paths = pathsFor(wishes.folder);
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

    // Somebody may click on the icon before there is a window.
    bool isWanted = false;
    hub::ProfileVault vault(paths.profiles(), hub::VaultPlaces::standard(paths.data), mount);
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &vault, [&isWanted]
    {
        isWanted = true;
        if (QWidget* const box = QApplication::activeModalWidget()) { box->raise(); box->activateWindow(); }
    });
    QEventLoop opening;
    QObject::connect(&vault, &hub::ProfileVault::opened, &opening, &QEventLoop::quit);
    for (;;)
    {
        vault.open();
        opening.exec();
        if (vault.state().stage == hub::VaultState::Stage::Opening) { return 0; } // The user logs out.
        if (vault.problem().isEmpty()) { break; }
        if (!hub::askAboutVault(vault)) { return 1; }
    }

    QString error;
    const auto rootOf = [&vault](const QString& folder) { return vault.rootOf(folder); };
    std::unique_ptr<hub::Engine> engine = hub::Engine::create({ vault.root(), wishes.goesOn, rootOf, vault.store() }, &error);
    if (!engine) { return failToStart(error); }

    hub::HubOptions options;
    options.dataFolder = paths.data;
    options.folderWarning = warning;
    options.electronFolder = paths.electron;
    options.vault = &vault;
    options.startHidden = wishes.hidden && !isWanted;
    options.standardProfile = standard;
    if (wishes.namesPlatform) { options.dockPlatform = [] { return QByteArray(); }; } // Started again, it would name the same one.
    // Declared after everything it needs, so it is gone before any of that, and before QApplication.
    auto owned = std::make_unique<hub::HubApp>(std::move(options), std::move(engine));
    hub::HubApp& hub = *owned;
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &hub, &hub::HubApp::reveal);
    // exit() and not quit(): quit() asks every window to close first, and closing the main window means "to the tray".
    QObject::connect(&hub, &hub::HubApp::quitRequested, &app, []()
    {
#ifdef Q_OS_WIN
        // Everything is saved. What is left are calls into Edge and Explorer, and each of them can hang.
        hub::endSurelyWithin(LongestEnd);
#endif
        QCoreApplication::exit(0);
    });
    QObject::connect(&hub, &hub::HubApp::restartRequested, &app, [&again]() { again.isWanted = true; QCoreApplication::exit(0); });
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &hub, [&hub](QSessionManager& session)
    {
        hub.saveNow();
        // The login item starts the app when the user wants that; the session manager must not add a second start.
        session.setRestartHint(QSessionManager::RestartNever);
    });
#ifdef Q_OS_LINUX
    QObject::connect(&vault, &hub::ProfileVault::stopped, &app, [&]()
    {
        // The browser gets an error for each of its files, and nothing that a page does now can be kept.
        const qint64 now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const QWidgetList windows = QApplication::topLevelWidgets();
        again.stoppedAt = std::max<qint64>(now, 1);
        again.stoppedTwice = wishes.stoppedAt != 0 && now - wishes.stoppedAt < OftenSeconds;
        again.isWanted = !again.stoppedTwice;
        again.hidden = std::ranges::none_of(windows, &QWidget::isVisible);
        QCoreApplication::exit(0);
    });
#endif
#ifdef Q_OS_WIN
    // After a crash Windows starts it again, once it has run for a minute. After a restart of the computer the login item does.
    if (standard) { RegisterApplicationRestart(L"", RESTART_NO_PATCH | RESTART_NO_REBOOT); }
#else
    exitOnSignals(&hub);
#endif
    hub.start();
    const int result = QCoreApplication::exec();
    owned.reset();
#ifdef Q_OS_WIN
    if (!again.isWanted) { encryptAll(vault, instance); }
#endif
    return result;
}

int run(int& argc, char** argv, bool platformIsNamed, hub::VaultMount* mount, Again& again)
{
#ifndef Q_OS_WIN
    const bool themeChosen = choosePlatformTheme();
    const bool goesOn = qEnvironmentVariableIsSet(GoesOn);
    const qint64 stoppedAt = qEnvironmentVariableIntegerValue(StoppedAt).value_or(0);
    qunsetenv(GoesOn);
    qunsetenv(StoppedAt);
    std::optional<hub::InputMethodForStart> inputMethod(std::in_place);
#endif
    QApplication app(argc, argv);
#ifndef Q_OS_WIN
    inputMethod.reset();
    if (themeChosen) { qunsetenv("QT_QPA_PLATFORMTHEME"); }
#endif
    QCoreApplication::setApplicationVersion(QStringLiteral(COMMSHUB_VERSION));
    QGuiApplication::setApplicationDisplayName(u"Comms Hub"_s);
    QGuiApplication::setDesktopFileName(u"com.garyyang.commshub.native"_s);
    // The app lives on in the notification area and in the dock; it ends only through quitRequested.
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setWindowIcon(QIcon(u":/icon.png"_s));
    const hub::ThemeHost look; // Outlives every window: they are gone when runHub() returns.

    Wishes wishes = readCommandLine(QCoreApplication::arguments());
    wishes.namesPlatform = platformIsNamed;                 // Qt has taken it out.
#ifndef Q_OS_WIN
    wishes.goesOn = goesOn;
    wishes.stoppedAt = stoppedAt;
#endif
    if (!wishes.problem.isEmpty())
    {
        std::fprintf(stderr, "Comms Hub: %s\n\n%s", qUtf8Printable(wishes.problem), HelpText);
        return 2;
    }
    if (wishes.selfTest) { return hub::runSelfTest(); }
    if (wishes.guest) { return hub::runSelfTestGuest(*wishes.guest); }
    const int result = runHub(app, wishes, mount, again);
    if (!again.stoppedTwice) { return result; }
#ifndef Q_OS_WIN
    for (const int number : { SIGINT, SIGTERM, SIGHUP }) { std::signal(number, SIG_DFL); } // Nobody hears of them any more.
#endif
    return failToStart(u"The protected folder with your apps' data has stopped twice. Your pages were closed so that nothing is lost."_s,
                       u"Comms Hub has ended"_s);
}

} // namespace

int main(int argc, char** argv)
{
    hub::guardMemory();
#ifdef Q_OS_WIN
    // No library is ever loaded from the folder the program happens to be started in.
    SetDllDirectoryW(L"");
    attachConsole();
#endif
    if (answeredOnConsole(argc, argv)) { return 0; }

    const QList<QByteArray> started(argv, argv + argc);     // Both the engine and Qt take out what is theirs.
    hub::Engine::prepareProcess(argc, argv);
    QCoreApplication::setApplicationName(u"Comms Hub Native"_s); // Names the folder of the settings as well.
    Again again;
#ifdef Q_OS_WIN
    const int result = run(argc, argv, namesPlatform(started), nullptr, again);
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
    const int result = run(count, pointers.data(), namesPlatform(started), vault, again);
    return again.isWanted ? startAgain(program, started, again) : result;
#endif
}
