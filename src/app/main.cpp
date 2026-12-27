/**
 * @file main.cpp
 * @brief Command line, one copy per user, and the order in which the parts are created and destroyed.
 */
#include "app/AppPaths.h"
#include "app/HubApp.h"
#include "app/SelfTest.h"
#include "app/SingleInstance.h"
#include "engine/Engine.h"
#include "ui/ThemeHost.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QIcon>
#include <QMessageBox>
#include <QSessionManager>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <QSocketNotifier>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <sys/socket.h>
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
    "  --self-test           Check the browser engine and the app on this PC, print the results and exit.\n"
    "  -v, --version         Print the version and exit.\n"
    "  -h, --help            Print this help and exit.\n";

#ifdef Q_OS_WIN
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

int failToStart(const QString& message)
{
    std::fprintf(stderr, "Comms Hub: %s\n", qUtf8Printable(message));
    QMessageBox box(QMessageBox::Critical, u"Comms Hub"_s, u"Comms Hub could not start."_s, QMessageBox::Close);
    box.setInformativeText(message);
    box.setTextFormat(Qt::PlainText);
    box.exec();
    return 1;
}

int runHub(QApplication& app, const QString& profileFolder, bool hidden)
{
    const bool standard = profileFolder.isEmpty();
    const hub::AppPaths paths = standard ? hub::AppPaths::standard() : hub::AppPaths::custom(profileFolder);
    if (const QString problem = paths.prepare(); !problem.isEmpty()) { return failToStart(problem); }

    // Before the engine touches the profiles: two browsers on one profile damage it.
    hub::SingleInstance instance(paths.data);
    switch (instance.claim())
    {
    case hub::SingleInstance::Role::Primary: break;
    case hub::SingleInstance::Role::Secondary: return 0;
    case hub::SingleInstance::Role::Silent:
        return failToStart(u"It is already running but does not answer. End it in the task manager, then try again."_s);
    case hub::SingleInstance::Role::Failed:
        return failToStart(u"The folder %1 cannot be written."_s.arg(QDir::toNativeSeparators(paths.data)));
    }

    QString error;
    std::unique_ptr<hub::Engine> engine = hub::Engine::create({ paths.profiles() }, &error);
    if (!engine) { return failToStart(error); }

    hub::HubOptions options;
    options.dataFolder = paths.data;
    options.electronFolder = paths.electron;
    options.startHidden = hidden;
    options.standardProfile = standard;
    // Declared after everything it needs, so it is gone before any of that, and before QApplication.
    hub::HubApp hub(std::move(options), std::move(engine));
    QObject::connect(&instance, &hub::SingleInstance::showRequested, &hub, &hub::HubApp::reveal);
    // exit() and not quit(): quit() asks every window to close first, and closing the main window means "to the tray".
    QObject::connect(&hub, &hub::HubApp::quitRequested, &app, []() { QCoreApplication::exit(0); });
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &hub, [&hub](QSessionManager& session)
    {
        hub.saveNow();
        // The login item starts the app when the user wants that; the session manager must not add a second start.
        session.setRestartHint(QSessionManager::RestartNever);
    });
#ifndef Q_OS_WIN
    exitOnSignals(&hub);
#endif
    hub.start();
    return QCoreApplication::exec();
}

} // namespace

int main(int argc, char** argv)
{
#ifdef Q_OS_WIN
    // No library is ever loaded from the folder the program happens to be started in.
    SetDllDirectoryW(L"");
    attachConsole();
#endif
    if (answeredOnConsole(argc, argv)) { return 0; }

#ifndef Q_OS_WIN
    const bool themeChosen = choosePlatformTheme();
#endif
    hub::Engine::prepareProcess(argc, argv);
    QApplication app(argc, argv);
#ifndef Q_OS_WIN
    if (themeChosen) { qunsetenv("QT_QPA_PLATFORMTHEME"); }
#endif
    QCoreApplication::setApplicationName(u"Comms Hub Native"_s);
    QCoreApplication::setApplicationVersion(QStringLiteral(COMMSHUB_VERSION));
    QGuiApplication::setApplicationDisplayName(u"Comms Hub"_s);
    QGuiApplication::setDesktopFileName(u"com.garyyang.commshub.native"_s);
    // The app lives on in the notification area and in the dock; it ends only through quitRequested.
    QApplication::setQuitOnLastWindowClosed(false);
    QApplication::setWindowIcon(QIcon(u":/icon.png"_s));
    const hub::ThemeHost look; // Outlives every window: they are gone when runHub() returns.

    QCommandLineParser parser;
    const QCommandLineOption hidden(u"hidden"_s);
    const QCommandLineOption selfTest(u"self-test"_s);
    const QCommandLineOption profile(u"profile-dir"_s, {}, u"path"_s);
    parser.addOptions({ hidden, selfTest, profile });
    const bool understood = parser.parse(QCoreApplication::arguments());
    const QString folder = parser.value(profile);
    // A forgotten path would make the next option the name of a folder.
    if (!understood || (parser.isSet(profile) && (folder.isEmpty() || folder.startsWith(u'-'))))
    {
        const QString problem = understood ? u"--profile-dir needs a folder."_s : parser.errorText();
        std::fprintf(stderr, "Comms Hub: %s\n\n%s", qUtf8Printable(problem), HelpText);
        return 2;
    }
    if (parser.isSet(selfTest)) { return hub::runSelfTest(); }
    return runHub(app, folder, parser.isSet(hidden));
}
