/**
 * @file Processes.cpp
 * @brief Sandbox check, the engine command line, and the helper process list.
 */
#include "engine/qtwebengine/Processes.h"

#include "core/Languages.h"
#include "engine/Engine.h"
#include "engine/common/GraphicsCard.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QLocale>
#include <QQuickWindow>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

#ifdef Q_OS_LINUX
#include <cerrno>
#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

namespace
{

/**
 * The whole Chromium command line of this app. None of it weakens the sandbox.
 *  --site-per-process: every site gets its own renderer, also on machines where Chromium would economise on that.
 *  SpareRendererForSitePerProcess off: do not keep an extra, empty renderer process waiting for the next page.
 *  IntensiveWakeUpThrottling off: else the timers of a page that nobody has seen for a minute run once a minute. One that
 *   looks for news with a timer would have it that late. They run once a second.
 *  FileSystemAccessLocal off: no showOpenFilePicker() and the like. The app refuses what they ask for anyway, and when the
 *  page goes while their file dialog is open, the engine crashes. <input type=file> and a site's private files stay.
 *  LocalNetworkAccess...: a page from the internet, or a frame in one, gets no answer from a server on this computer or in the
 *   home network. Browsers ask the user, but Qt has no such question, so it is a no. An app whose own address is there goes on
 *   working. The part behind the colon makes it more than a warning. Older engines, such as Qt 6.10's, don't know these names.
 *  --no-unsandboxed-zygote: no helper outside the sandbox that waits to start others outside it. The few processes that would
 *   come from it are started directly. The helper that all page processes come from stays, and that one is in the sandbox.
 */
constexpr char EngineFlags[] = "--site-per-process --disable-features=SpareRendererForSitePerProcess,FileSystemAccessLocal,IntensiveWakeUpThrottling"
                                " --enable-features=LocalNetworkAccessChecks:LocalNetworkAccessChecksWarn/false,LocalNetworkAccessForNavigations,"
                                "LocalNetworkAccessForSubframeNavigations,LocalNetworkAccessForWorkers"
                                " --no-unsandboxed-zygote";

/** Read by Qt WebEngine or Chromium at start; each can weaken the engine or record its secrets. */
constexpr const char* DangerousVariables[] = {
    "QTWEBENGINE_CHROMIUM_FLAGS",  // Any switch at all.
    "QTWEBENGINE_REMOTE_DEBUGGING", // A port that controls every page.
    "QTWEBENGINE_DISABLE_SANDBOX",
    "CHROME_DEVEL_SANDBOX",        // Path of a replacement sandbox helper.
    "SSLKEYLOGFILE",               // Writes the TLS keys of every connection to a file.
};

/** Command line switches meant for the engine. The app itself uses none that start like these. */
constexpr const char* EngineSwitches[] = {
    "--remote-debugging", "--remote-allow-origins", "--no-sandbox", "--no-zygote", "--disable-", "--enable-", "--allow-",
    "--ignore-", "--unsafely-", "--single-process", "--in-process", "--process-per", "--renderer-", "--utility-", "--gpu-",
    "--js-flags", "--user-data-dir", "--load-extension", "--proxy-", "--no-proxy", "--host-r", "--ssl-", "--log-net-log",
    "--net-log", "--test-type", "--type=", "--auto-", "--use-", "--force-", "--webview-", "--headless",
};

/** Whoever has set one of these wants to decide how Qt draws. */
constexpr const char* DrawingVariables[] = { "QT_QUICK_BACKEND", "QMLSCENE_DEVICE", "QSG_RHI_BACKEND", "QT_XCB_GL_INTEGRATION" };

QList<const char*> startVariables; ///< See clearStartEnvironment().

bool isEngineSwitch(const char* argument)
{
    for (const char* prefix : EngineSwitches)
    {
        if (std::strncmp(argument, prefix, std::strlen(prefix)) == 0) { return true; }
    }
    return false;
}

#ifdef Q_OS_LINUX
bool userNamespacesWork()
{
    const pid_t child = fork();
    if (child < 0) { return true; } // Cannot tell. The engine will find out.
    if (child == 0)
    {
        // Only async-signal-safe calls between fork and _exit. The second one needs a privilege inside the new
        // namespace: Ubuntu's AppArmor rule lets a program create the namespace and then takes its privileges away.
        _exit(unshare(CLONE_NEWUSER) == 0 && unshare(CLONE_NEWNET) == 0 ? 0 : 1);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0)
    {
        if (errno != EINTR) { return true; }
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/**
 * The packages' own program for page processes, see helper/main.cpp. Empty when it would be of no use: it closes a page only as
 * long as the user can't read the file. It calls into the engine past its headers, and a later Qt may have changed those places.
 */
QByteArray ownHelper()
{
    const QFileInfo helper(QFileInfo(QFile::symLinkTarget(u"/proc/self/exe"_s)).path() + u"/" COMMSHUB_HELPER ""_s);
    if (!helper.isFile() || !helper.isExecutable() || helper.isReadable()) { return {}; }
    QLibrary engine(u"Qt6WebEngineCore"_s, 6);
    const auto isThere = [&engine](const char* symbol) { return engine.resolve(symbol) != nullptr; };
    const bool fits = isThere("_ZN15QtWebEngineCore11processMainEiPPKc") && isThere("_ZN7sandbox18localtime_overrideEPKl")
        && isThere("_ZN7sandbox20localtime_r_overrideEPKlP2tm");
    return fits ? QFile::encodeName(helper.canonicalFilePath()) : QByteArray();
}
#endif

} // namespace

QString sandboxProblem()
{
#ifdef Q_OS_LINUX
    if (geteuid() == 0) { return u"Comms Hub does not run as root: web pages could not be kept in a sandbox."_s; }
    if (!userNamespacesWork())
    {
        return u"This system does not let Comms Hub put web pages in a sandbox, so it will not open any. "
               u"Unprivileged user namespaces are switched off, or AppArmor has no profile for the program in this "
               u"folder. Comms Hub's README says how to add one."_s;
    }
#endif
    return {};
}

bool usesSoftwareDrawing(const QString& devices)
{
    if (std::ranges::any_of(DrawingVariables, [](const char* name) { return qEnvironmentVariableIsSet(name); })) { return false; }
    // What a graphics card is drawn with: Mesa, Nvidia's own driver, Windows' Linux, and two kinds of ARM chips.
    const QDir folder(devices);
    const auto exists = [&](const QString& name) { return folder.exists(name); };
    return !std::ranges::any_of(QStringList { u"nvidiactl"_s, u"dxg"_s, u"mali0"_s, u"kgsl-3d0"_s }, exists)
        && QDir(folder.filePath(u"dri"_s)).entryList({ u"renderD*"_s }, QDir::Files | QDir::System).isEmpty();
}

void clearStartEnvironment()
{
    for (const char* name : std::exchange(startVariables, {})) { qunsetenv(name); }
}

QList<qint64> engineProcessIds()
{
    QList<qint64> found;
#ifdef Q_OS_LINUX
    struct Process
    {
        qint64 parent = 0;
        bool isHelper = false;
    };
    // The kernel keeps the first 15 characters of a process name.
    const QByteArray helperName = QByteArray(qWebEngineProcessName()).left(15);

    QHash<qint64, Process> processes;
    const QStringList folders = QDir(u"/proc"_s).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& folder : folders)
    {
        bool isPid = false;
        const qint64 pid = folder.toLongLong(&isPid);
        if (!isPid) { continue; }
        QFile file(u"/proc/%1/stat"_s.arg(pid));
        if (!file.open(QIODevice::ReadOnly)) { continue; }
        // "pid (name) state parent ...". The name may hold spaces and brackets, so split at the last one.
        const QByteArray stat = file.readAll();
        const qsizetype open = stat.indexOf('(');
        const qsizetype close = stat.lastIndexOf(')');
        const QList<QByteArray> rest = stat.mid(close + 2).split(' ');
        if (open < 0 || close < open || rest.size() < 2 || rest[0] == "Z" || rest[0] == "X") { continue; }
        processes.insert(pid, { rest[1].toLongLong(), stat.mid(open + 1, close - open - 1) == helperName });
    }

    const qint64 self = QCoreApplication::applicationPid();
    for (auto it = processes.cbegin(); it != processes.cend(); ++it)
    {
        if (!it->isHelper) { continue; }
        // Renderers are started by helpers of helpers. The list changes while it is read, so do not trust it to end.
        qint64 ancestor = it->parent;
        for (int step = 0; step < 16 && ancestor > 1 && ancestor != self; ++step)
        {
            ancestor = processes.value(ancestor).parent;
        }
        if (ancestor == self) { found.append(it.key()); }
    }
#endif
    return found;
}

void Engine::prepareProcess(int& argc, char** argv)
{
    // QTWEBENGINEPROCESS_PATH and the resource paths stay: packages set them, and whoever can choose the programs this
    // process starts does not need the engine's help.
    for (const char* name : DangerousVariables) { qunsetenv(name); }
    // While this variable is set, Qt WebEngine takes no switches from the program's own command line.
    startVariables.append("QTWEBENGINE_CHROMIUM_FLAGS");
    // Service workers hear of no other language than the engine's own. Qt calls that "en" where the page hears "en-US", and "en-POSIX" where it does
    // not know the language of the system. The others keep Qt's short name: with "ar-EG" in place of "ar" the pages would write other digits.
    const bool isAmerican = languagesForSites(QLocale::system().uiLanguages(QLocale::TagSeparator::Dash)).constFirst() == "en-US"_L1
        || QLocale().bcp47Name() == "en-POSIX"_L1;
    qputenv(startVariables.constLast(), EngineFlags + QByteArray(isAmerican ? " --lang=en-US" : ""));
#ifdef Q_OS_LINUX
    if (const QByteArray helper = ownHelper(); !helper.isEmpty() && !qEnvironmentVariableIsSet("QTWEBENGINEPROCESS_PATH"))
    {
        startVariables.append("QTWEBENGINEPROCESS_PATH");
        qputenv(startVariables.constLast(), helper);
    }
    if (refusesGraphicsCard(argc, argv) || usesSoftwareDrawing(u"/dev"_s))
    {
        QQuickWindow::setSceneGraphBackend(u"software"_s);  // The engine goes by this and leaves OpenGL alone as well.
        startVariables.append("QT_XCB_GL_INTEGRATION");
        qputenv(startVariables.constLast(), "none");
    }
#endif
#ifdef __GLIBC__
    // The C library gives every busy thread a heap of its own, and what is free in one is of no use to the others. Page
    // processes take the setting from the helper they come from, this one takes it here.
    if (!qEnvironmentVariableIsSet("MALLOC_ARENA_MAX"))
    {
        startVariables.append("MALLOC_ARENA_MAX");
        qputenv(startVariables.constLast(), "1");
        mallopt(M_ARENA_MAX, 2);
    }
#endif

    int kept = argc > 0 ? 1 : 0;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--webEngineArgs") == 0) { break; } // Everything after it is for Chromium.
        if (!isEngineSwitch(argv[i])) { argv[kept++] = argv[i]; }
    }
    argc = kept;
    argv[argc] = nullptr;

    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
}

} // namespace hub
