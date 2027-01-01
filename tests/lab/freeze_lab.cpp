/**
 * @file freeze_lab.cpp
 * @brief Brings about the freeze of Qt WebEngine with several pages, by chance or by force. Linux only.
 *
 *  freeze_lab [--ours] [--event open|site|select|empty] [--seconds 60] [--openings 0] [--every 250] [--hold 0] [--at both|bind|unbind]
 *             [--simulated] [--stay 0]
 *
 * The freeze: the engine has one lock for the table of all its pages. While Qt draws a page, the main thread holds it for reading and waits for a
 * small task on the engine's graphics thread, Chrome_InProcGp. When that thread is just entering a page in the table or taking one out
 * (Compositor::bind and unbind), it waits for the same lock for writing, and the task behind it never runs. Neither wait has a limit. There is
 * such a task only where the engine draws without "native buffers": above all with Nvidia's own driver, through Vulkan.
 *
 * Only entering a page is dangerous. When one is closed, the main thread waits for the graphics thread too, but it does not hold the lock then.
 *
 * So one window shows four pages in which something moves all the time, and a fifth place where the same thing happens again and again:
 *
 *  open    the page is closed and a new one opened
 *  site    the same page goes to another site, which has a process of its own
 *  select  the list of a <select> opens and closes
 *  empty   the page is put to sleep and woken up. In Qt's own view that means: emptied. In the program's it is destroyed
 *
 * Without --ours these are Qt's own views, without anything of Comms Hub. With it they are the program's, so that a repair there can be proved.
 *
 * By chance this may take long. --hold makes the graphics thread, and no other, wait so many milliseconds right before it asks for the lock:
 * the first instruction of the two functions is replaced in memory by a trap, for which see Hold. None of that is in the program.
 *
 * It ends after --seconds or --openings with one of these, and with their number as the exit code:
 *
 *  0  so many openings, not frozen
 *  3  frozen: the main thread has not answered for 10 seconds. It stays --stay seconds longer, so that somebody can look at the stacks. Only they
 *     say whether it is this freeze. freeze_lab.py does that
 *  4  not frozen, but the engine has drawn in a way that knows no such task, so that proves nothing
 *
 * The watch that the program has for this freeze runs here as well, only faster. It says when it has noticed something.
 *
 * --simulated is for a machine without a graphics card: Chromium refuses the one that Mesa computes, unless it is told not to look.
 */
#include "LoopWatch.h"
#include "core/Types.h"
#include "engine/Engine.h"
#include "engine/WebView.h"
#include "platform/FreezeWatch.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLoggingCategory>
#include <QMutex>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWebEnginePage>
#include <QWebEngineView>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>

#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <ucontext.h>
#include <unistd.h>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;
using namespace hub;

namespace
{

constexpr int SilentMs = 10000; ///< The engine's own longest wait here is 5 s.
constexpr int StartAndEndSeconds = 120;
constexpr FreezeWatch::Pace NoticePace { 1s, 1s, 5s }; ///< Before SilentMs.
constexpr int SettleMs = 2000;    ///< By then all pages are there, and something moves in them.
constexpr int SteadyPages = 4;
constexpr QSize PageSize { 420, 400 };

enum Result { NotFrozen = 0, Failed = 1, WrongOptions = 2, Frozen = 3, ProvesNothing = 4 };

constexpr char PageHtml[] = R"html(<!doctype html>
<meta charset="utf-8"><title>Page</title>
<style>
body { margin: 0; background: #fff; overflow: hidden }
div { position: absolute; top: 40px; width: 160px; height: 160px; background: #27c; pointer-events: none }
select { position: absolute; top: 240px; width: 100%; height: 100px }
</style>
<select><option>one<option>two<option>three</select><div></div>
<script>
const box = document.querySelector("div");
const step = (now) => { box.style.left = (now / 4) % 300 + "px"; requestAnimationFrame(step); };
requestAnimationFrame(step);
</script>
)html";

void print(const QString& line)
{
    std::fputs(qUtf8Printable(line + u'\n'), stdout);
    std::fflush(stdout);
}

void runLoop(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// --- How the engine draws --------------------------------------------------------------------------------------------

/** The engine says it itself in its log, in threads of its own, for each picture of a page that it sets up. */
class Way
{
public:
    static void listen()
    {
        QLoggingCategory::setFilterRules(u"qt.webengine.compositor.debug=true"_s);
        s_before = qInstallMessageHandler(note);
    }

    static QString words()
    {
        const QMutexLocker lock(&s_lock);
        if (s_kind.isEmpty()) { return u"The engine has not said how it draws"_s; }
        if (s_kind != "Native"_L1) { return u"The engine draws without a graphics card"_s; }
        return u"The engine draws through %1, native buffers: %2. %3 pages and lists set up"_s.arg(s_through, s_buffers).arg(s_count);
    }

    static bool canFreeze()
    {
        const QMutexLocker lock(&s_lock);
        return s_kind == "Native"_L1 && s_buffers == "no"_L1;
    }

private:
    static void note(QtMsgType type, const QMessageLogContext& context, const QString& text)
    {
        if (type != QtDebugMsg || std::strcmp(context.category, "qt.webengine.compositor") != 0)
        {
            // Said again for every picture where the window cannot show what the engine has drawn.
            const QMutexLocker lock(&s_lock);
            if (s_said.contains(text)) { return; }
            s_said.append(text);
            s_before(type, context, text);
            return;
        }
        const QMutexLocker lock(&s_lock);
        const QString value = text.section(u": "_s, 1);
        if (text.startsWith("Compositor Type:"_L1)) { s_kind = value; ++s_count; }
        else if (text.startsWith("Skia Graphics Context Type:"_L1)) { s_through = value; }
        else if (text.startsWith("Native Buffer Supported:"_L1)) { s_buffers = value; }
    }

    static inline QMutex s_lock;
    static inline QtMessageHandler s_before = nullptr;
    static inline QString s_kind;
    static inline QString s_through;
    static inline QString s_buffers;
    static inline QStringList s_said;
    static inline int s_count = 0;
};

// --- Holding the graphics thread -------------------------------------------------------------------------------------

/**
 * Both functions are exported, but the engine calls them directly, so no other library can stand in for them. They begin with a mark for the
 * processor and `push %rbp`, one byte, before they ask for the lock. A trap takes the place of that byte. The system then calls onTrap() in the
 * very thread, which waits there, does what the byte would have done, and goes on behind it.
 */
class Hold
{
public:
    enum Place { Bind, Unbind };

    /** Before the engine has any threads. Returns what is in the way, or nothing. */
    static QString begin(int ms, bool atBind, bool atUnbind)
    {
#ifdef __x86_64__
        s_wait = ms;
        s_holds = { atBind, atUnbind };
        struct sigaction action {};
        action.sa_sigaction = onTrap;
        action.sa_flags = SA_SIGINFO;
        sigaction(SIGTRAP, &action, nullptr);
        static constexpr std::array names { "_ZN15QtWebEngineCore10Compositor4bindENS0_2IdE", "_ZN15QtWebEngineCore10Compositor6unbindEv" };
        static constexpr unsigned char mark[] = { 0xf3, 0x0f, 0x1e, 0xfa };
        const auto page = quintptr(sysconf(_SC_PAGESIZE));
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            auto* at = static_cast<unsigned char*>(dlsym(RTLD_DEFAULT, names[i]));
            if (!at) { return u"This engine does not export what is to be held"_s; }
            if (std::memcmp(at, mark, sizeof mark) == 0) { at += sizeof mark; }
            if (*at != PushRbp) { return u"This engine was compiled in another way and cannot be held like this"_s; }
            void* const start = reinterpret_cast<void*>(quintptr(at) / page * page);
            if (mprotect(start, page, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) { return u"The system does not let the engine be changed"_s; }
            s_places[i] = at;
            *at = Trap;
            mprotect(start, page, PROT_READ | PROT_EXEC);
        }
        return {};
#else
        Q_UNUSED(ms) Q_UNUSED(atBind) Q_UNUSED(atUnbind)
        return u"The graphics thread can only be held on x86-64"_s;
#endif
    }

    /** Not before all pages are there, or it would freeze with the first of them and never come to what is to be tried. */
    static void start() { s_isOn = true; }

    static QString words()
    {
        return u"Held before entering a page: %1 times, before taking one out: %2 times"_s.arg(s_times[Bind].load()).arg(s_times[Unbind].load());
    }

private:
#ifdef __x86_64__
    static constexpr unsigned char PushRbp = 0x55;
    static constexpr unsigned char Trap = 0xcc;

    /** Not checked for memory errors: the sanitizer does not know whose stack this writes to. */
    __attribute__((no_sanitize("address", "undefined"))) static void onTrap(int, siginfo_t*, void* context)
    {
        const int error = errno;
        auto& registers = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
        const auto* const place = reinterpret_cast<unsigned char*>(registers[REG_RIP]) - 1;
        const int which = place == s_places[Bind] ? Bind : place == s_places[Unbind] ? Unbind : -1;
        // Chromium ends itself this way when it finds a mistake.
        if (which < 0) { signal(SIGTRAP, SIG_DFL); raise(SIGTRAP); return; }
        registers[REG_RSP] -= 8;
        *reinterpret_cast<greg_t*>(registers[REG_RSP]) = registers[REG_RBP];
        char name[16] = {};
        prctl(PR_GET_NAME, name);
        if (s_isOn && s_holds[std::size_t(which)] && std::strcmp(name, "Chrome_InProcGp") == 0)
        {
            ++s_times[which];
            timespec left { s_wait / 1000, s_wait % 1000 * 1000000L };
            while (nanosleep(&left, &left) != 0 && errno == EINTR) {}
        }
        errno = error;
    }
#endif

    static inline int s_wait = 0;
    static inline std::atomic<bool> s_isOn = false;
    static inline std::array<bool, 2> s_holds {};
    static inline std::array<unsigned char*, 2> s_places {};
    static inline std::atomic<int> s_times[2] {};
};

// --- The pages -------------------------------------------------------------------------------------------------------

/** On 127.0.0.1, in this thread. Under its other name, localhost, it is another site. */
class PageServer : public QTcpServer
{
public:
    PageServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this]
        {
            while (QTcpSocket* socket = nextPendingConnection())
            {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [socket]
                {
                    if (!socket->readAll().contains("\r\n\r\n")) { return; }
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\nContent-Length: "
                                  + QByteArray::number(qsizetype(sizeof PageHtml - 1)) + "\r\n\r\n" + PageHtml);
                    socket->disconnectFromHost();
                });
            }
        });
    }

    QUrl address(bool isOther = false) const { return QUrl(u"http://%1:%2/"_s.arg(isOther ? u"localhost"_s : u"127.0.0.1"_s).arg(serverPort())); }
};

class Page
{
public:
    virtual ~Page() = default;
    virtual QWidget& widget() = 0;
    virtual void load(const QUrl& address) = 0;
};

class BarePage final : public Page
{
public:
    QWidget& widget() override { return m_view; }
    void load(const QUrl& address) override { m_view.load(address); }
    void empty()
    {
        m_view.hide();                                      // The engine empties no page that is in view.
        m_view.page()->setLifecycleState(QWebEnginePage::LifecycleState::Discarded);
    }

private:
    QWebEngineView m_view;
};

/** Whatever a page asks for, nobody is there to say yes. */
class Nobody final : public WebViewDelegate
{
public:
    void newWindow(WebView&, std::shared_ptr<NewWindowRequest>) override {}
    void permission(WebView&, const QUrl&, Permission, std::function<void(bool)>) override {}
    QString screenAsker(WebView&, const QUrl&) override { return {}; }
    void screenChosen(WebView&) override {}
    void notification(WebView&, WebNotification) override {}
    void externalLink(WebView&, const QUrl&, bool) override {}
    bool allowNavigation(WebView&, const QUrl&, bool) override { return true; }
    QString downloadPath(WebView&, const QString&, const DownloadOrigin&) override { return {}; }
    void moreDownloads(WebView&, const QUrl&, std::function<void(bool)> answer) override { answer(false); }
    void downloadFinished(WebView&, const QString&, bool, DownloadProblem) override {}
    void closeRequested(WebView&) override {}
    bool keyPressed(WebView&, int, Qt::KeyboardModifiers, bool) override { return false; }
};

class OurPage final : public Page
{
public:
    explicit OurPage(std::unique_ptr<WebView> view) : m_view(std::move(view)) {}
    ~OurPage() override { m_view->widget()->setParent(nullptr); } // It belongs to the view, not to the window.
    QWidget& widget() override { return *m_view->widget(); }
    void load(const QUrl& address) override { m_view->load(address); }

private:
    std::unique_ptr<WebView> m_view;
};

// --- What happens in the window --------------------------------------------------------------------------------------

struct Options
{
    bool isOurs = false;
    QString event;
    int seconds = 0;
    int openings = 0;
    int everyMs = 0;
};

class Lab
{
public:
    Lab(const Options& options, Engine* engine) : m_options(options), m_engine(engine) {}

    bool run(std::atomic<int>& openings)
    {
        if (!m_server.listen(QHostAddress::LocalHost)) { print(u"No port is free"_s); return false; }
        m_window.setFixedSize(PageSize.width() * 3, PageSize.height() * 2);
        m_window.show();
        for (int i = 0; i < SteadyPages; ++i) { m_steady[std::size_t(i)] = open(i); }
        m_changing = open(SteadyPages);
        runLoop(SettleMs);
        Hold::start();

        QElapsedTimer all;
        for (all.start(); !all.hasExpired(m_options.seconds * 1000LL) && (m_options.openings == 0 || openings < m_options.openings);)
        {
            ++openings;
            turn(openings);
        }
        return true;
    }

private:
    std::unique_ptr<Page> open(int place)
    {
        std::unique_ptr<Page> page;
        if (m_engine)
        {
            Service service;
            service.id = u"lab-%1"_s.arg(place);
            service.name = service.id;
            page = std::make_unique<OurPage>(m_engine->createView(service, m_nobody));
        }
        else { page = std::make_unique<BarePage>(); }
        page->widget().setParent(&m_window);
        page->widget().setGeometry(QRect(QPoint(place / 2 * PageSize.width(), place % 2 * PageSize.height()), PageSize));
        page->widget().show();
        page->load(m_server.address());
        return page;
    }

    void turn(int number)
    {
        if (m_options.event == "site"_L1) { m_changing->load(m_server.address(number % 2 == 1)); }
        else if (m_options.event == "select"_L1)
        {
            QWidget* input = &m_changing->widget();
            while (input->focusProxy()) { input = input->focusProxy(); }
            QTest::mouseClick(input, Qt::LeftButton, {}, QPoint(PageSize.width() / 2, 290));
            runLoop(m_options.everyMs);
            if (QWidget* list = QApplication::activePopupWidget()) { QTest::keyClick(list, Qt::Key_Escape); }
        }
        else if (m_options.event == "empty"_L1)
        {
            if (m_engine) { m_changing.reset(); }
            else { static_cast<BarePage&>(*m_changing).empty(); }
            runLoop(m_options.everyMs);
            if (m_engine) { m_changing = open(SteadyPages); }
            else { m_changing->widget().show(); }
        }
        else
        {
            m_changing.reset();
            m_changing = open(SteadyPages);
        }
        runLoop(m_options.everyMs);
    }

    const Options m_options;
    Engine* const m_engine;                                 ///< Null: Qt's own views.
    Nobody m_nobody;
    PageServer m_server;
    QWidget m_window;
    std::array<std::unique_ptr<Page>, SteadyPages> m_steady;
    std::unique_ptr<Page> m_changing;
};

int runAll(const Options& options, std::atomic<int>& openings)
{
    const QTemporaryDir profiles;
    std::unique_ptr<Engine> engine;
    if (options.isOurs)
    {
        QString error;
        engine = Engine::create({ .profileRoot = profiles.path() }, &error);
        if (!engine) { print(error); return Failed; }
    }
    return Lab(options, engine.get()).run(openings) ? NotFrozen : Failed;
}

} // namespace

int main(int argc, char** argv)
{
    // The program takes such switches away before Qt reads them, so what it sets comes first.
    const bool isOurs = std::any_of(argv, argv + argc, [](const char* one) { return std::strcmp(one, "--ours") == 0; });
    const bool isSimulated = std::any_of(argv, argv + argc, [](const char* one) { return std::strcmp(one, "--simulated") == 0; });
    if (isOurs) { Engine::prepareProcess(argc, argv); }
    if (isSimulated) { qputenv("QTWEBENGINE_CHROMIUM_FLAGS", qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") + " --ignore-gpu-blocklist"); }
    Way::listen();
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.addOptions({
        { u"ours"_s, u"The program's own views"_s },
        { u"simulated"_s, u"The graphics card is one that Mesa computes"_s },
        { u"event"_s, u"open, site, select or empty"_s, u"event"_s, u"open"_s },
        { u"seconds"_s, u"At most"_s, u"seconds"_s, u"60"_s },
        { u"openings"_s, u"At most. 0: any number"_s, u"number"_s, u"0"_s },
        { u"every"_s, u"Between two steps"_s, u"ms"_s, u"250"_s },
        { u"hold"_s, u"The graphics thread waits before it asks for the lock"_s, u"ms"_s, u"0"_s },
        { u"at"_s, u"both, bind or unbind"_s, u"place"_s, u"both"_s },
        { u"stay"_s, u"After a freeze"_s, u"seconds"_s, u"0"_s },
    });
    if (!parser.parse(QApplication::arguments())) { print(parser.errorText()); return WrongOptions; }
    bool areNumbers = true;
    const auto number = [&](const QString& name)
    {
        bool isOne = false;
        const int value = parser.value(name).toInt(&isOne);
        areNumbers = areNumbers && isOne && value >= 0;
        return value;
    };
    const Options options { isOurs, parser.value(u"event"_s), number(u"seconds"_s), number(u"openings"_s), number(u"every"_s) };
    const QString at = parser.value(u"at"_s);
    const int hold = number(u"hold"_s);
    const int stay = number(u"stay"_s);
    const QStringList events { u"open"_s, u"site"_s, u"select"_s, u"empty"_s };
    const QStringList places { u"both"_s, u"bind"_s, u"unbind"_s };
    if (!areNumbers || !events.contains(options.event) || !places.contains(at)) { print(parser.helpText()); return WrongOptions; }
    // Whatever happens: the system ends it then.
    alarm(unsigned(options.seconds + stay + StartAndEndSeconds));
    if (hold > 0)
    {
        if (const QString problem = Hold::begin(hold, at != "unbind"_L1, at != "bind"_L1); !problem.isEmpty()) { print(problem); return Failed; }
    }

    std::atomic<int> openings = 0;
    const FreezeWatch noticing([] { print(u"The program's watch has noticed a freeze"_s); }, NoticePace);
    const auto tell = [&](const QString& what)
    {
        print(Way::words());
        if (hold > 0) { print(Hold::words()); }
        print(what);
    };
    // Till the end, because closing the pages can freeze as well.
    stress::LoopWatch watch(SilentMs, [&](int silentMs)
    {
        // The program closes its memory to others, and many systems let only a parent look at the stacks.
        prctl(PR_SET_DUMPABLE, 1);
        prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY);
        tell(u"frozen after %1 openings: no answer for %2 s"_s.arg(openings.load()).arg(silentMs / 1000));
        sleep(unsigned(stay));
        _exit(Frozen);
    });
    int result = Failed;
    // Inside the event loop, as in the app: a page is taken down in another way once there is none.
    QTimer::singleShot(0, &app, [&]
    {
        result = runAll(options, openings);
        QCoreApplication::quit();
    });
    QApplication::exec();
    if (result != NotFrozen) { return result; }
    tell(u"%1 openings, not frozen"_s.arg(openings.load()));
    return Way::canFreeze() ? NotFrozen : ProvesNothing;
}
