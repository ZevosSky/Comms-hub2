/**
 * @file tst_app_hub.cpp
 * @brief The application layer: its small classes, and HubApp driven by pages without an engine.
 *
 * Nothing here reaches the user's desktop: the platform is "offscreen" unless one is chosen, and the D-Bus session is
 * a private one that this program starts and ends.
 */
#include "FakeDockStage.h"
#include "FakeWebView.h"
#include "Helper.h"
#include "Screens.h"

#include "app/AppPaths.h"
#include "app/Autostart.h"
#include "app/DesktopMotion.h"
#include "app/DownloadGate.h"
#include "app/Downloads.h"
#include "app/HubApp.h"
#include "app/LinkOpener.h"
#include "app/MemoryStats.h"
#include "app/MemoryWatch.h"
#include "app/Notifier.h"
#include "app/PermissionBroker.h"
#include "app/PopupGate.h"
#include "app/PortalGreeting.h"
#include "app/Prompts.h"
#include "app/SingleInstance.h"
#include "app/Tray.h"
#include "app/UpdateChecker.h"
#include "app/WakeWatcher.h"
#include "boxes/Box.h"
#include "core/ConfigStore.h"
#include "core/Programs.h"
#include "core/UrlPolicy.h"
#include "core/Version.h"
#include "platform/OwnMemory.h"
#include "platform/SureEnd.h"
#include "platform/VirtualDesktop.h"
#include "ui/ClickRow.h"
#include "ui/Format.h"
#include "ui/Icons.h"
#include "ui/Motion.h"
#include "ui/RailModel.h"
#include "ui/ThemeHost.h"
#include "ui/Words.h"
#include "ui/controls/Text.h"
#include "ui/window/Messages.h"
#include "ui/window/PageFrame.h"
#include "ui/window/WindowHome.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QNetworkInformation>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QStandardPaths>
#include <QStyleHints>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QWindow>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifndef Q_OS_WIN
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <sys/un.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;
using namespace hub;

#if defined(__SANITIZE_ADDRESS__) && !defined(Q_OS_WIN)
// OpenSSL sets itself up once per process and never frees that (614 bytes, whatever is done with it). Leaked objects of
// ours or of Qt's are still reported: only the allocations made inside libcrypto are left out.
extern "C" const char* __lsan_default_suppressions();
extern "C" const char* __lsan_default_suppressions() { return "leak:libcrypto.so\n"; }
#endif

namespace
{

// ---------------------------------------------------------------------------------------------------- pages and engine

/** A page with a real widget, as HubApp needs one to show. */
class Page : public test::FakeWebView
{
public:
    using FakeWebView::FakeWebView;

    ~Page() override { delete m_widget; }

    QWidget* widget() override
    {
        if (!m_widget) { m_widget = new QWidget; }
        return m_widget;
    }
    void find(const QString& text, bool) override { searches.append(text); }
    void back() override { ++backs; }
    void focusPage() override { ++focuses; widget()->setFocus(Qt::OtherFocusReason); }
    void leaveFullScreen() override { if (std::exchange(inFullScreen, false)) { emit fullScreenChanged(false); } }
    void enterFullScreen() { inFullScreen = true; emit fullScreenChanged(true); }
    QList<qint64> processIds() const override { return { 1000 + serial }; }

    QStringList searches;
    int backs = 0;
    int focuses = 0;
    int serial = 0;
    bool inFullScreen = false;

private:
    QPointer<QWidget> m_widget;
};

struct EngineLog
{
    test::FakeWebViews views;
    QStringList released;
    QStringList deleted;
    int liveWhenDeleted = -1;
    bool engineOutlivedViews = false;
    bool reportsOrphanedDownloads = true;
    bool canSlowPages = true;
    bool lacksFixes = false;
    QString refused; ///< The app whose pages cannot be created.
    std::function<void(bool)> answerDeletion;
    QStringList forgotten;
    int writes = 0;
    bool holdsWrites = false;           ///< Then the test runs `answerWrite`.
    std::function<void()> answerWrite;
    bool outdated = false;
    int restarts = 0;
    int measured = 0; ///< How often the memory was to be measured.
    QStringList loadedAtRestart; ///< Must be empty: the old engine ends only when all its pages are gone.
};

class FakeEngine : public Engine
{
public:
    explicit FakeEngine(EngineLog& log) : m_log(log) {}
    ~FakeEngine() override { m_log.engineOutlivedViews = m_log.views.live == 0; }

    QString description() const override { return u"Test engine"_s; }
    bool reportsOrphanedDownloads() const override { return m_log.reportsOrphanedDownloads; }
    bool canSlowPages() const override { return m_log.canSlowPages; }
    bool lacksFixes() const override { return m_log.lacksFixes; }
    std::unique_ptr<WebView> createView(const Service& service, WebViewDelegate&) override
    {
        if (service.id == m_log.refused) { return nullptr; }
        auto page = std::make_unique<Page>(m_log.views, service);
        page->serial = m_log.views.created;
        return page;
    }
    void releaseProfile(const QString& id) override { m_log.released.append(id); }
    void deleteProfileData(const QString& id, std::function<void(bool)> done) override
    {
        m_log.deleted.append(id);
        m_log.answerDeletion = std::move(done);
    }
    void forgetSession(const QString& id) override { m_log.forgotten.append(id); }
    void writeSignIns(std::function<void()> done) override
    {
        ++m_log.writes;
        if (m_log.holdsWrites) { m_log.answerWrite = std::move(done); }
        else { done(); }
    }
    QList<qint64> sharedProcessIds() const override { ++m_log.measured; return {}; }
    bool isOutdated() const override { return m_log.outdated; }
    void restart() override { ++m_log.restarts; m_log.outdated = false; if (onRestart) { onRestart(); } }

    std::function<void()> onRestart;

private:
    EngineLog& m_log;
};

// -------------------------------------------------------------------------------------------------------- question boxes

QList<Box*> openQuestions()
{
    QList<Box*> boxes;
    for (QWidget* window : QApplication::allWidgets())
    {
        auto* box = qobject_cast<Box*>(window);
        if (box && box->isVisible()) { boxes.append(box); }
    }
    return boxes;
}

/** Asks again until it works: a window manager may hand the focus back to another window first. */
bool bringToFront(QWidget* window)
{
    return QTest::qWaitFor([window]()
    {
        if (!window->isActiveWindow()) { window->activateWindow(); QTest::qWait(30); }
        return window->isActiveWindow();
    });
}

bool press(const QString& label)
{
    for (const Box* box : openQuestions())
    {
        for (QAbstractButton* button : box->buttons())
        {
            if (button->text() == label) { button->click(); return true; }
        }
    }
    return false;
}

/** A desktop with a place for the dock. `stage`: null while there is no dock. */
void offerDock(HubOptions& options, QPointer<FakeDockStage>& stage)
{
    options.dockStage = [&stage](ScreenWatch& screens, QString*)
    {
        auto made = std::make_unique<FakeDockStage>(screens);
        stage = made.get();
        return made;
    };
    options.dockPlatform = [] { return QByteArray(); };
}

/** For a test that needs none: no page is made then. */
void withoutApps(HubConfig& config)
{
    for (Service& service : config.services) { service.enabled = false; }
}

/** The app with three apps of its own ("one", "two", "three") and every built-in one hidden. */
class Fixture
{
public:
    explicit Fixture(const std::function<void(HubConfig&)>& edit = {}, bool startHidden = false, bool desktop = false,
                     const std::function<void(HubOptions&)>& tune = {})
    {
        {
            ConfigStore store(folder.path(), {});
            store.load();
            store.update([&](HubConfig& config)
            {
                for (Service& service : config.services)
                {
                    service.enabled = false;
                    service.keepAlive = false;
                }
                for (const QString& id : { u"one"_s, u"two"_s, u"three"_s })
                {
                    Service service;
                    service.id = id;
                    service.name = id;
                    service.url = QUrl(u"https://%1.example.com/"_s.arg(id));
                    service.icon = u"builtin:globe"_s;
                    service.enabled = true;
                    service.badgeFromTitle = true;
                    config.services.append(service);
                }
                config.settings.activeServiceId = u"one"_s;
                config.settings.sidebarCollapsed = true;
                if (edit) { edit(config); }
            });
            store.flush();
        }
        HubOptions options;
        options.dataFolder = folder.path();
        options.downloadFolder = folder.filePath(u"downloads"_s);
        QDir().mkpath(options.downloadFolder);
        options.desktopIntegration = desktop;
        options.trayWaitMs = 200;
        options.startHidden = startHidden;
        options.launch = [this](const QUrl& url) { launched.append(url); return true; };
        options.quietCheckMs = 5;
        options.findProgram = [this](const programs::Program&) { return installed; };
        options.startProgram = [this](const FoundProgram& program, const QString&) { started.append(program.file); return programStarts; };
        if (tune) { tune(options); }
        auto made = std::make_unique<FakeEngine>(log);
        engine = made.get();
        engine->onRestart = [this]() { log.loadedAtRestart = app->services().loadedIds(); };
        app = std::make_unique<HubApp>(std::move(options), std::move(made));
        QObject::connect(app.get(), &HubApp::quitRequested, app.get(), [this]() { ++quits; });
        app->start();
        settle();
    }

    static void settle()
    {
        // Longer than one round of deferred deletions and queued calls.
        for (int i = 0; i < 5; ++i) { QTest::qWait(2); }
    }

    Page* page(const QString& id) { return static_cast<Page*>(app->services().view(id)); }

    /** A page of `id` calls window.open(). Returns the pop-out's page, or null when none was made. */
    Page* popup(const QString& id, const QUrl& url, WebView* source = nullptr, bool clicked = true, const std::optional<QRect>& asked = {})
    {
        WebView* made = nullptr;
        auto request = std::make_shared<NewWindowRequest>();
        request->url = url;
        request->userInitiated = clicked;
        request->requestedGeometry = asked;
        request->accept = [&made](WebView* view) { made = view; };
        app->newWindow(source ? *source : *page(id), request);
        return static_cast<Page*>(made);
    }

    /** The same without a click. */
    Page* unasked(const QString& id, const QUrl& url, WebView* source = nullptr) { return popup(id, url, source, false); }

    QString message() const { return app->mainWindow()->findChild<Messages*>()->text(); }
    /** Presses the button in the message that is showing. */
    bool pressInMessage(const QString& label) const
    {
        for (QPushButton* button : app->mainWindow()->findChildren<QPushButton*>())
        {
            if (button->isVisible() && button->text() == label) { button->click(); return true; }
        }
        return false;
    }

    int badge(const QString& id) const
    {
        const HubSnapshot shot = app->snapshot();
        const ServiceRow* row = shot.find(id);
        return row ? row->badge : -1;
    }

    /** Runs `action` inside an event loop, as an engine's callbacks do. Deferred deletions depend on it. */
    void inLoop(const std::function<void()>& action)
    {
        QEventLoop loop;
        QTimer::singleShot(0, &loop, [&]() { action(); loop.quit(); });
        loop.exec();
    }

    void notify(const QString& id, const QUrl& origin)
    {
        WebNotification notification;
        notification.title = u"New message"_s;
        notification.body = u"Hello"_s;
        notification.origin = origin;
        app->notification(*page(id), std::move(notification));
    }

    std::optional<bool> ask(const QString& id, const QUrl& origin, Permission permission)
    {
        const auto answer = std::make_shared<std::optional<bool>>();
        m_answers.append(answer);
        app->permission(*page(id), origin, permission, [answer](bool allowed) { *answer = allowed; });
        return *answer;
    }
    std::optional<bool> lastAnswer() const { return *m_answers.last(); }

    /** What Edge does when it has updated itself. */
    void updateEngine()
    {
        log.outdated = true;
        emit engine->outdated();
    }

    QTemporaryDir folder;
    EngineLog log; ///< Outlives the app.
    FakeEngine* engine = nullptr;
    QList<QUrl> launched;
    std::optional<FoundProgram> installed; ///< What stands for another program, whichever is looked for.
    QStringList started;
    bool programStarts = true;
    int quits = 0;
    std::unique_ptr<HubApp> app;

private:
    QList<std::shared_ptr<std::optional<bool>>> m_answers;
};

const QUrl OneHome(u"https://one.example.com/"_s);

WindowHome* homeOf(const QWidget* window)
{
    return window->findChild<WindowHome*>(QString(), Qt::FindDirectChildrenOnly);
}

#ifndef Q_OS_WIN
/** The window that `window` says it belongs to (WM_TRANSIENT_FOR). 0: to none. */
quint32 ownerOf(const QWidget& window)
{
    const auto* const x11 = qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    struct Cookie { unsigned int sequence; };
    struct Reply { quint8 type, format; quint16 sequence; quint32 length, atom, bytesAfter, count, pad[3], value; };
    QLibrary xcb(u"xcb"_s, 1);                              // Loaded already, by Qt.
    const auto get = reinterpret_cast<Cookie (*)(xcb_connection_t*, quint8, quint32, quint32, quint32, quint32, quint32)>(xcb.resolve("xcb_get_property"));
    const auto getReply = reinterpret_cast<Reply* (*)(xcb_connection_t*, Cookie, void*)>(xcb.resolve("xcb_get_property_reply"));
    if (!x11 || !get || !getReply) { return 0; }
    constexpr quint32 transientFor = 68;                    // The numbers of the oldest names are fixed.
    constexpr quint32 windowType = 33;
    const std::unique_ptr<Reply, decltype(&std::free)> reply(getReply(x11->connection(), get(x11->connection(), 0, quint32(window.winId()), transientFor, windowType, 0, 1), nullptr), &std::free);
    return reply && reply->count == 1 ? reply->value : 0;
}
#endif

#ifdef COMMSHUB_DBUS
/** org.freedesktop.Notifications as a desktop offers it, on a connection of its own. */
class NotificationServer : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    explicit NotificationServer(bool markup) : m_markup(markup), m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"server"_s))
    {
        m_bus.registerObject(u"/org/freedesktop/Notifications"_s, this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
        registered = m_bus.registerService(u"org.freedesktop.Notifications"_s);
    }
    ~NotificationServer() override
    {
        m_bus.unregisterService(u"org.freedesktop.Notifications"_s);
        m_bus.unregisterObject(u"/org/freedesktop/Notifications"_s);
        m_bus = QDBusConnection(QString());
        QDBusConnection::disconnectFromBus(u"server"_s);
    }

    bool registered = false;
    QStringList titles;
    QStringList bodies;
    QList<uint> replaced;
    QList<uint> withdrawn;
    uint lastId = 0;

public slots:
    QStringList GetCapabilities() { return m_markup ? QStringList { u"body"_s, u"body-markup"_s, u"actions"_s } : QStringList { u"body"_s }; }
    uint Notify(const QString&, uint replaces, const QString&, const QString& title, const QString& body, const QStringList&, const QVariantMap&, int)
    {
        titles.append(title);
        bodies.append(body);
        replaced.append(replaces);
        lastId = replaces ? replaces : lastId + 1;
        return lastId;
    }
    void CloseNotification(uint id) { withdrawn.append(id); }

signals:
    void ActionInvoked(uint id, const QString& action);
    void NotificationClosed(uint id, uint reason);

private:
    bool m_markup;
    QDBusConnection m_bus;
};

/** The settings a desktop tells to programs. */
class SettingsPortal : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.Settings")

public:
    SettingsPortal() : m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"portal"_s))
    {
        m_bus.registerObject(u"/org/freedesktop/portal/desktop"_s, this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
        registered = m_bus.registerService(u"org.freedesktop.portal.Desktop"_s);
    }
    ~SettingsPortal() override
    {
        m_bus.unregisterService(u"org.freedesktop.portal.Desktop"_s);
        m_bus.unregisterObject(u"/org/freedesktop/portal/desktop"_s);
        m_bus = QDBusConnection(QString());
        QDBusConnection::disconnectFromBus(u"portal"_s);
    }

    bool registered = false;
    QVariantMap values;

public slots:
    QDBusVariant Read(const QString&, const QString& key)
    {
        return QDBusVariant(QVariant::fromValue(QDBusVariant(values.value(key, 0u)))); // Packed twice, as the real one does.
    }

signals:
    void SettingChanged(const QString& group, const QString& key, const QDBusVariant& value);

private:
    QDBusConnection m_bus;
};

/** Looks at whoever asks it something, as the real one does. Here that is this program. */
class WatchfulPortal : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.NetworkMonitor")

public:
    WatchfulPortal() : m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"watchful"_s))
    {
        m_bus.registerObject(u"/org/freedesktop/portal/desktop"_s, this, QDBusConnection::ExportAllSlots);
        registered = m_bus.registerService(u"org.freedesktop.portal.Desktop"_s);
    }
    ~WatchfulPortal() override
    {
        m_bus.unregisterService(u"org.freedesktop.portal.Desktop"_s);
        m_bus = QDBusConnection(QString());
        QDBusConnection::disconnectFromBus(u"watchful"_s);
    }

    bool registered = false;
    QList<bool> couldLook; ///< For each question.

public slots:
    bool GetAvailable()
    {
        couldLook.append(isOpenToOthers(QCoreApplication::applicationPid()));
        return true;
    }

private:
    QDBusConnection m_bus;
};
#endif

#ifdef COMMSHUB_DBUS
/** The part of Linux that puts the computer to sleep. It waits until nobody has what Inhibit() has given out. */
class SleepManager : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.login1.Manager")

public:
    SleepManager() : m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"login"_s))
    {
        m_bus.registerObject(u"/org/freedesktop/login1"_s, this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
        registered = m_bus.registerService(u"org.freedesktop.login1"_s);
    }
    ~SleepManager() override
    {
        if (m_reads >= 0) { ::close(m_reads); }
        m_bus.unregisterService(u"org.freedesktop.login1"_s);
        m_bus.unregisterObject(u"/org/freedesktop/login1"_s);
        m_bus = QDBusConnection(QString());
        QDBusConnection::disconnectFromBus(u"login"_s);
    }

    bool isAskedToWait() const
    {
        char byte = 0;
        return m_reads >= 0 && ::read(m_reads, &byte, 1) < 0;   // Nothing to read yet, but somebody still has the other end.
    }

    bool registered = false;
    QStringList asked;

public slots:
    QDBusUnixFileDescriptor Inhibit(const QString& what, const QString&, const QString&, const QString& mode)
    {
        asked = { what, mode };
        if (m_reads >= 0) { ::close(m_reads); }
        int ends[2] = { -1, -1 };
        if (::pipe2(ends, O_NONBLOCK | O_CLOEXEC) != 0) { return {}; }
        m_reads = ends[0];
        QDBusUnixFileDescriptor given;
        given.giveFileDescriptor(ends[1]);
        return given;
    }

signals:
    void PrepareForSleep(bool sleeps);

private:
    QDBusConnection m_bus;
    int m_reads = -1;
};

/** The part of a desktop that offers a tray. Runs in a process of its own. */
class TrayHost : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")
    Q_PROPERTY(bool IsStatusNotifierHostRegistered READ isHostRegistered CONSTANT)
    Q_PROPERTY(int ProtocolVersion READ protocolVersion CONSTANT)

public:
    bool isHostRegistered() const { return true; }
    int protocolVersion() const { return 0; }
public slots:
    void RegisterStatusNotifierItem(const QString&) {}
};

int runTrayHost(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    TrayHost host;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.registerObject(u"/StatusNotifierWatcher"_s, &host, QDBusConnection::ExportAllContents) || !bus.registerService(u"org.kde.StatusNotifierWatcher"_s)) { return 1; }
    std::puts("ready");
    std::fflush(stdout);
    return QCoreApplication::exec();
}
#endif

/** For helpersEndWithTheTest(): the test, which has started a helper and is then killed. */
int runHolder(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QProcess helper;
    startSelf(helper, { u"--hang"_s, u"on"_s });
    if (!helper.waitForReadyRead(20000)) { return 1; }
    std::printf("%lld\n", static_cast<long long>(helper.processId()));
    std::fflush(stdout);
    return QCoreApplication::exec();
}

#ifdef Q_OS_LINUX
/** Whether sixteen of these letters in a row lie anywhere in what this process can write to, apart from the stack. */
bool isInMemory(char letter)
{
    const int memory = ::open("/proc/self/mem", O_RDONLY | O_CLOEXEC); // Through the system: some pages would end the program.
    std::ifstream maps("/proc/self/maps");
    std::array<char, 4096> page {};
    bool isThere = memory < 0;
    for (std::string line; std::getline(maps, line);)
    {
        unsigned long from = 0;
        unsigned long to = 0;
        char rights[3] {};
        if (std::sscanf(line.c_str(), "%lx-%lx %2s", &from, &to, rights) != 3 || rights != "rw"_ba || line.ends_with("[stack]")) { continue; }
        int inARow = 0;
        for (; from < to; from += page.size())
        {
            const ssize_t size = ::pread(memory, page.data(), page.size(), static_cast<off_t>(from));
            for (ssize_t i = 0; i < size; ++i)
            {
                inARow = page[static_cast<size_t>(i)] == letter ? inARow + 1 : 0;
                isThere = isThere || inARow == 16;          // Of the last eight bytes of a piece the C library makes its own use.
            }
        }
    }
    ::close(memory);
    return isThere;
}

/** One way to ask for a piece of memory and to give it back. */
struct Way
{
    void* (*take)(size_t size);
    void (*give)(void* piece, size_t size);
};

constexpr Way OfC { [](size_t size) { return std::malloc(size); }, [](void* piece, size_t) { std::free(piece); } };

constexpr auto Wide = std::align_val_t(64);

/** Every form of operator delete that there is. */
constexpr std::array OfCpp {
    Way { [](size_t size) { return ::operator new(size); }, [](void* piece, size_t) { ::operator delete(piece); } },
    Way { [](size_t size) { return ::operator new(size); }, [](void* piece, size_t size) { ::operator delete(piece, size); } },
    Way { [](size_t size) { return ::operator new(size); }, [](void* piece, size_t) { ::operator delete(piece, std::nothrow); } },
    Way { [](size_t size) { return ::operator new[](size); }, [](void* piece, size_t) { ::operator delete[](piece); } },
    Way { [](size_t size) { return ::operator new[](size); }, [](void* piece, size_t size) { ::operator delete[](piece, size); } },
    Way { [](size_t size) { return ::operator new[](size); }, [](void* piece, size_t) { ::operator delete[](piece, std::nothrow); } },
    Way { [](size_t size) { return ::operator new(size, Wide); }, [](void* piece, size_t) { ::operator delete(piece, Wide); } },
    Way { [](size_t size) { return ::operator new(size, Wide); }, [](void* piece, size_t size) { ::operator delete(piece, size, Wide); } },
    Way { [](size_t size) { return ::operator new(size, Wide); }, [](void* piece, size_t) { ::operator delete(piece, Wide, std::nothrow); } },
    Way { [](size_t size) { return ::operator new[](size, Wide); }, [](void* piece, size_t) { ::operator delete[](piece, Wide); } },
    Way { [](size_t size) { return ::operator new[](size, Wide); }, [](void* piece, size_t size) { ::operator delete[](piece, size, Wide); } },
    Way { [](size_t size) { return ::operator new[](size, Wide); }, [](void* piece, size_t) { ::operator delete[](piece, Wide, std::nothrow); } },
};

/** Many pieces of the size, full of the letter, and given back. Volatile, or the compiler leaves out what nobody reads. */
void giveBack(const Way& way, size_t size, char letter)
{
    std::array<void*, 40> pieces {};
    for (void*& piece : pieces)
    {
        piece = way.take(size);
        std::fill_n(static_cast<volatile char*>(piece), size, letter);
    }
    for (void* const piece : pieces) { way.give(piece, size); }
}

/** The forms after which something stays readable, a letter for each. "libraries": what those give back goes past the program's own operator. */
std::string leftByCpp()
{
    std::string left;
    for (char letter = 'a'; const Way& way : OfCpp)
    {
        for (const size_t size : { 100, 1000, 5000, 200000 }) { giveBack(way, size, letter); }
        if (isInMemory(letter)) { left += letter; }         // At once: the next ones get the same pieces.
        ++letter;
    }
    void (*const own)(void*) = &::operator delete;
    if (::dlsym(RTLD_DEFAULT, "_ZdlPv") != reinterpret_cast<void*>(own)) { left += " libraries"; }
    return left;
}

/** Whether memory is really there that somebody asks for and never uses. */
bool takesWhatNobodyUses()
{
    const qint64 own = QCoreApplication::applicationPid();
    const qint64 before = processMemory(own);
    std::array<void* volatile, 200> pieces {};              // Volatile, or the compiler asks for nothing.
    for (void* volatile& piece : pieces) { piece = std::malloc(100000); }
    const qint64 after = processMemory(own);
    for (void* const piece : pieces) { std::free(piece); }
    return after - before > 5000000;
}

/** Large pieces between small ones that stay, as a graphics driver asks for them. Whether the system has the large ones back. */
bool givesHolesBack()
{
    const qint64 own = QCoreApplication::applicationPid();
    const qint64 before = processMemory(own);
    std::array<std::pair<void*, void*>, 200> pieces {};
    for (auto& [large, small] : pieces)
    {
        large = std::malloc(200000);
        small = std::malloc(2000);
        for (size_t at = 0; at < 200000; at += 4096) { static_cast<volatile char*>(large)[at] = 1; }
    }
    for (const auto& [large, small] : pieces) { std::free(large); }
    const qint64 after = processMemory(own);
    for (const auto& [large, small] : pieces) { std::free(small); }
    return after - before < 5000000;
}

/** For leavesNothingInFreedMemory(): what the program does first, and later, tried out in a process of its own. */
int runGuarded()
{
    rlimit started {};
    rlimit now {};
    const rlimit wished { 4096, RLIM_INFINITY };
    if (::getrlimit(RLIMIT_CORE, &started) != 0 || (started.rlim_max == RLIM_INFINITY && ::setrlimit(RLIMIT_CORE, &wished) != 0)) { return 1; }
    ::getrlimit(RLIMIT_CORE, &started);

    guardMemory();
    ::getrlimit(RLIMIT_CORE, &now);
    std::fputs(now.rlim_cur == 0 && now.rlim_max == started.rlim_max ? "no core file, " : "core files, ", stdout);
    // Twice: after the first time the C library would keep pieces of that size, if nobody had told it otherwise.
    std::fputs(givesHolesBack() && givesHolesBack() ? "holes given back, " : "holes stay taken, ", stdout);
    std::fputs(takesWhatNobodyUses() ? "unused memory taken, " : "unused memory free, ", stdout);
    const std::string left = leftByCpp();
    std::fputs(left.empty() ? "C++ overwritten, " : ("C++ still there: " + left + ", ").c_str(), stdout);
    overwriteAllFreed();
    giveBack(OfC, 5000, 'm');
    giveBack(OfC, 200000, 'n');
    std::fputs(isInMemory('m') || isInMemory('n') ? "still there, " : "overwritten, ", stdout);
    closeMemory();                                          // Programs that are started from here now have what the user has set.
    ::getrlimit(RLIMIT_CORE, &now);
    std::puts(now.rlim_cur == started.rlim_cur ? "core files again" : "no core files for others");
    return 0;
}

/** Whoever has set these for his PC has another C library, so to speak. */
[[maybe_unused]] QProcessEnvironment withPlainHeap()          // The sanitizers bring a heap of their own.
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const QString& name : environment.keys()) { if (name.startsWith("MALLOC_"_L1) || name == "GLIBC_TUNABLES"_L1) { environment.remove(name); } }
    return environment;
}

/** For noticesWhatComesBackTwice(). A small piece, which the C library keeps for this thread. Volatile, or the compiler sees it. */
int runTwice()
{
    guardMemory();
    void* volatile piece = ::operator new(100);
    for (int i = 0; i < 2; ++i) { ::operator delete(piece); }
    return 0;
}
#endif

constexpr int LongMs = 120000; // Then a copy that nobody has ended does so itself.

/** The copy that runs, in a process of its own. It hangs for `ms`; a stubborn one does not end when asked to, a closed one has opened a page. */
int runOtherCopy(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    SingleInstance instance(QString::fromLocal8Bit(argv[2]));
    if (instance.claim() != SingleInstance::Role::Primary) { return 1; }
#ifndef Q_OS_WIN
    if (QByteArrayView(argv[4]).contains("stubborn")) { std::signal(SIGTERM, SIG_IGN); }
#endif
    if (QByteArrayView(argv[4]).contains("closed")) { closeMemory(); }
    std::puts("ready");
    std::fflush(stdout);
    QThread::msleep(QByteArrayView(argv[3]).toULong());
    QTimer::singleShot(LongMs, &app, &QCoreApplication::quit);
    return QCoreApplication::exec();
}

constexpr int HangMs = 300;

/** For theEndIsSure(): everything is saved, and then something never returns. */
int runHang(QByteArrayView how)
{
    if (how != "on")
    {
        setLastAct([] { std::puts("last act"); std::fflush(stdout); QThread::msleep(300); }); // To start a program takes a while, too.
        for (int i = 0; i < 2; ++i) { endSurelyWithin(std::chrono::milliseconds(HangMs)); }
    }
    if (how == "longer") { endSurelyWithin(std::chrono::milliseconds(3 * HangMs)); }
    std::puts("ready");
    std::fflush(stdout);
    QThread::sleep(60);
    return 1;
}

/**
 * For popupsAreWholeOnEveryScreen(), where the second of two screens has another scale than the first: a menu, a question and
 * a tooltip come up there, in front of a bright window. Prints what is wrong with them.
 */
int runPopups(int argc, char** argv)
{
    QApplication app(argc, argv);
    ThemeHost look;
    Settings settings;
    settings.theme = u"soft"_s;
    settings.appearance = Appearance::Light;
    look.apply(settings);
    motion::setReduced(true);
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.size() != 2 || screens[0]->devicePixelRatio() == screens[1]->devicePixelRatio()) { std::puts("no second screen of another scale"); return 0; }

    constexpr QColor Bright(255, 0, 255);
    QScreen* second = screens[1];
    QWidget behind;
    behind.setWindowFlag(Qt::FramelessWindowHint);
    behind.setPalette(QPalette(Bright));
    behind.setGeometry(QRect(second->geometry().topLeft() + QPoint(20, 20), QSize(500, 500)));
    behind.show();

    const auto check = [&](const char* name, const QWidget& popup)
    {
        const bool there = QTest::qWaitFor([&] { return popup.isVisible() && second->geometry().contains(popup.geometry()); }, 3000);
        QTest::qWait(300);
        const QImage image = second->grabWindow(0).toImage();
        const double scale = second->devicePixelRatio();
        const QRectF place = QRectF(popup.geometry()).translated(-second->geometry().topLeft());
        const auto at = [&](double x, double y) { return image.pixelColor(int(x * scale), int(y * scale)); };
        if (!there)
        {
            std::printf("%s: at %d %d, %d x %d\n", name, popup.x(), popup.y(), popup.width(), popup.height());
            return;
        }
        if (at(place.right() - 4, place.center().y()) == Bright || at(place.center().x(), place.bottom() - 4) == Bright) { std::printf("%s: cut off\n", name); }
        // A corner may show the window behind and the popup's own ground, but nothing darker.
        const int darkest = std::min(at(place.right() - 4, place.center().y()).lightness(), Bright.lightness());
        for (const QPointF& corner : { place.topLeft(), place.topRight() - QPointF(4, 0), place.bottomLeft() - QPointF(0, 4), place.bottomRight() - QPointF(4, 4) })
        {
            for (double x = 0; x < 4; x += 0.5)
            {
                for (double y = 0; y < 4; y += 0.5)
                {
                    if (at(corner.x() + x, corner.y() + y).lightness() < darkest) { std::printf("%s: dark in a corner\n", name); return; }
                }
            }
        }
    };
    QTest::qWait(300);
    QMenu menu;
    for (int i = 0; i < 9; ++i) { menu.addAction(u"One of the entries"_s); }
    menu.popup(behind.mapToGlobal(QPoint(200, 100)));
    check("menu", menu);
    menu.hide();
    Box box(u"Box"_s, u"A question"_s, u"With some words about it."_s, { u"Cancel"_s, u"OK"_s }, &behind);
    box.show();
    check("question", box);
    box.close();
    QTest::qWait(300);
    QToolTip::showText(behind.mapToGlobal(QPoint(40, 300)), u"A tooltip"_s, &behind);
    for (const QWidget* window : QApplication::topLevelWidgets()) { if (window->inherits("QTipLabel")) { check("tooltip", *window); } }
    std::puts("done");
    return 0;
}

/** Serves scripted answers over TLS on 127.0.0.1 with a certificate made for this run. */
class TlsServer
{
public:
    /** False when the openssl program is missing. */
    bool start()
    {
        const QString key = m_folder.filePath(u"key.pem"_s);
        const QString certificate = m_folder.filePath(u"cert.pem"_s);
        QProcess openssl;
        openssl.start(u"openssl"_s, { u"req"_s, u"-x509"_s, u"-newkey"_s, u"rsa:2048"_s, u"-nodes"_s, u"-days"_s, u"2"_s, u"-subj"_s, u"/CN=localhost"_s,
                                      u"-addext"_s, u"subjectAltName=DNS:localhost,IP:127.0.0.1"_s, u"-keyout"_s, key, u"-out"_s, certificate });
        if (!openssl.waitForFinished(30000) || openssl.exitCode() != 0) { return false; }
        QFile keyFile(key);
        QFile certificateFile(certificate);
        if (!keyFile.open(QIODevice::ReadOnly) || !certificateFile.open(QIODevice::ReadOnly)) { return false; }
        m_certificate = QSslCertificate(certificateFile.readAll());
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setLocalCertificate(m_certificate);
        configuration.setPrivateKey(QSslKey(keyFile.readAll(), QSsl::Rsa));
        m_server.setSslConfiguration(configuration);
        QObject::connect(&m_server, &QTcpServer::pendingConnectionAvailable, &m_server, [this]()
        {
            while (QTcpSocket* socket = m_server.nextPendingConnection())
            {
                QObject::connect(socket, &QTcpSocket::readyRead, &m_server, [this, socket]()
                {
                    if (!socket->peek(8192).contains("\r\n\r\n")) { return; }
                    const QByteArray path = socket->readLine().split(' ').value(1);
                    socket->readAll();
                    requests.append(QString::fromLatin1(path));
                    socket->write(answers.value(QString::fromLatin1(path), "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"));
                    socket->disconnectFromHost();
                });
            }
        });
        return !m_certificate.isNull() && m_server.listen(QHostAddress::LocalHost);
    }

    QUrl url(const QString& path) const { return QUrl(u"https://localhost:%1%2"_s.arg(QString::number(m_server.serverPort()), path)); }

    static QByteArray ok(const QByteArray& body)
    {
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    }
    static QByteArray redirect(const QByteArray& target)
    {
        return "HTTP/1.1 302 Found\r\nLocation: " + target + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    }

    void trust() const
    {
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.addCaCertificate(m_certificate);
        QSslConfiguration::setDefaultConfiguration(configuration);
    }

    QHash<QString, QByteArray> answers;
    QStringList requests;

private:
    QTemporaryDir m_folder;
    QSslCertificate m_certificate;
    QSslServer m_server;
};

} // namespace

class TestAppHub : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { QCOMPARE(openQuestions().size(), 0); }

    // Small classes
    void quotesExec_data();
    void quotesExec();
    void writesAutostart();
    void findsFreeDownloadNames();
    void neverSavesIntoTheHomeFolder();
    void escapesNotificationBodies();
    void comparesVersions();
    void acceptsOnlyReleasePages_data();
    void acceptsOnlyReleasePages();
    void readsReleases();
    void updateNeedsHttpsAndTrust();
    void updateFollowsOnlySafeRedirects();
    void looksForUpdatesOnceADay();
    void measuresMemory();
    void readsOwnMemory();
    void estimatesWhatIsClosed();
    void leavesNothingInFreedMemory();
    void noticesWhatComesBackTwice();
    void keepsOthersOutOfItsMemory();
    void theDesktopSeesWhoAsks();
    void deletesOldDumps();
    void measuresSeldomBesideAnotherWindow();
    void knowsWhenMemoryIsShort();
    void unusedAppsGoWhenMemoryRunsShort();
    void limitsPopups();
    void decidesPermissions();
#ifndef Q_OS_WIN
    void pickedFoldersArePrivate_data();
    void pickedFoldersArePrivate();
    void sharedGroupsGetAWarning();
    void foldersWithAListGetAWarning();
    void disksWithoutRightsAreNotRefused();
#else
    void foldersOutsideTheUsersOwnArePrivate();
#endif
    void saysOnceThatTheFolderIsOpen();
    void saysThatItHadFrozen();
    void runsOnce();
    void findsTheRunningCopyUnderAnyName();
    void passesTheActivationTokenOn();
    void ignoresOtherMessages();
    void survivesStaleSocket();
    void waitsForACopyThatIsEnding();
    void waitsUntilTheNetworkHasSettled();
    void linuxWaitsForTheSignInsBeforeItSleeps();
    void saysOnceThatThePcGoesToSleep();
    void aLockFromElsewhereStopsNobody_data();
    void aLockFromElsewhereStopsNobody();
    void severalStartsOnALeftLockFindEachOther();
    void aCopyThatHangsIsNoRunningCopy();
    void aCopyThatHangsCanBeEnded_data();
    void aCopyThatHangsCanBeEnded();
    void endsNothingButItsOwnKind();
    void aSlowCopyClosesTheQuestion();
    void opensLinksOnlyByTheRules();
    void clickedLinksGetMoreRoom();
    void answersPromptsOnce();
    void promptsIgnoreHastyInput();
    void aClickThatHadToWaitIsNotOlder();
    void clicksThatNobodyGetsAreStillClicks();
    void notifiesOverDBus();
    void nothingMovesWhereTheDesktopSaysSo();
    void notifierStaysBounded();

    // The app
    void loadsTheSelectedApp();
    void closingWithoutTrayQuits();
    void hiddenStartWithoutTrayStaysReachable();
    void hiddenStartKnowsAtOnceThatThereIsNoTray();
    void livesInTheTray();
    void aTrayThatGoesAwayBringsTheWindowBack();
    void aTrayThatReturnsTakesOnlyItsOwnWindowBack();
    void aLateTrayIsUsed();
    void aLockedTrayOnlyUnlocks();
    void theTitleBarIsOnTheScreen_data();
    void theTitleBarIsOnTheScreen();
    void aPlaceOnAMissingScreenIsNotForgotten();
    void startsMaximisedAndCanBeRestored();
    void aMoveJustBeforeTheEndIsSaved();
    void signInsAreWrittenBeforeTheEnd();
    void whatWasKeptOfASessionGoesWithTheAddressAndTheApp();
    void noWindowStaysBehindAScreenThatGoes();
    void aPageInFullScreenFollowsItsScreen();
    void comesToTheDesktopInUse();
    void theEndOfTheSessionEndsTheApp_data();
    void theEndOfTheSessionEndsTheApp();
    void followsTheLoginItem();
    void waitsForTheFirstDocument();
    void anArrivingPageTakesTheFocusOnlyFromWhereItWas();
    void anAppThatFallsAsleepLeavesTheKeyboard_data();
    void anAppThatFallsAsleepLeavesTheKeyboard();
    void aPageBehindTheSettingsWaits();
    void popupsAreWholeOnEveryScreen();
    void thePagesHearOfLightAndDarkFirst();
    void explainsAPageThatIsOffline();
    void saysWhyAPageDidNotLoad_data();
    void saysWhyAPageDidNotLoad();
    void offersAnotherBrowserWhereTheSiteRefusesThisOne();
    void nobodyLosesADamagedProfileByAccident();
    void saysThatSleepingCalendarsStaySilent();
    void welcomesUsersOfThePreviousApp();
    void selectionSurvivesRestart();
    void opensOwnPopups();
    void windowsOfTheDockAreVisible_data();
    void windowsOfTheDockAreVisible();
    void aWindowMayAskWhileTheDockIsFolded();
    void sendsOtherSitesToTheBrowser();
    void judgesTheFirstAddressOfAnEmptyPopup();
    void explainsPagesWithoutAnAddress();
    void backgroundAppsOpenNothing();
    void outsideNeedsAClick();
    void offersWhatItRefused();
    void linksToProgramsNeedAClick();
    void uninvitedPopupsStayAtHome();
    void closesPopupsWithTheirApp();
    void limitsPopupsOfAnApp();
    void asksOnceForTheOwnSite();
    void asksForOtherSites();
    void asksBeforeAPageTalksToThisComputer();
    void remembersABlock();
    void withdrawsQuestionsOnNavigation();
    void alwaysAsksForTheScreen();
    void theScreenPickerKeepsTheRules();
    void backgroundAppsCannotAsk();
    void popupsAskOnlyWithTheirApp();
    void setsUpUploadedIcons();
    void countsOnlyOwnNotifications();
    void countsWhatIsHeldBack();
    void aHiddenAppTakesItsAlertsAlong();
    void countsUnreadInTitles();
    void messengerCountsOnlyItsAlerts();
    void signingOutClearsTheUnreadNumber();
    void aProvidersTitlesAreReadAtHomeOnly();
    void showsWhereThePageReallyIs();
    void aPageThatGaveWayClosesUnseen();
    void downloadsKeepAnAppAwake();
    void saysWhyADownloadFailed_data();
    void saysWhyADownloadFailed();
    void saysThatADownloadWasRefused();
    void aPageSavesOneFileWithoutAClick();
    void aYesIsForTheSiteInTheLine();
    void waitingFilesAreOfferedAgain();
    void filesAfterAClickAreSaved();
    void edgeAsksAboutMoreFiles();
    void savedFilesNameTheirSender();
    void aPopupsDownloadOutlivesIt();
    void saveAsCanBeCancelled();
    void saveAsNamesTheAppAndNeedsItOnScreen();
    void savesApps();
    void removesApps();
    void hidesBuiltInApps();
    void anotherProgramIsOnlyStarted();
    void aProgramThatIsNotThere();
    void aProgramIsStartedOncePerPress();
    void aProgramKeepsItsPlaceInTheRail();
    void theDockStepsAsideForAnotherProgram();
    void theDockStaysForAnApp();
    void asksBeforeClosingPopupsForSleep();
    void refusesSleepInACall();
    void refusesSleepWithAnUnsavedPopup();
    void quittingAsksOnlyWhenSomethingWouldBeLost();
    void aHungFrameHidesNothingWhenQuitting();
    void quittingRemembersWhatASlowPageHolds();
    void quittingAsksWhenAPageWaitsForAnAnswer();
    void quittingWaitsForNoPage();
    void aQuestionAboutLeavingComesOnceAndIsSeen();
    void theQuestionComesInFrontOfWhatCoversIt();
    void quittingSavesFirst();
    void theEndIsSure();
    void helpersEndWithTheTest();
    void aFoldedDockUnfoldsToAsk();
    void noPageCanKeepTheQuestionAway();
    void closingAPopupAsksForWhatItHolds();
    void hidingAndRemovingAskForWhatIsOpen();
    void reloadingABackgroundAppAsksForWhatIsOpen();
    void aFormIsSentAgainOnlyWithAYes();
    void aFormInAWindowIsAskedAboutThere();
    void aNewAddressWaitsForTheAnswer();
    void theLastWishForAnAppCounts();
    void clearsTheDataOfABuiltInApp();
    void saysOnceThatAnAwakeAppWentSilent();
    void saysNothingAboutAppsNobodyWaitsFor();
    void handlesShortcuts();
    void aPressMeetsWhatIsTrueNow();
    void clearsTheSearchOfAHiddenPage();
    void refusesDockWithoutAWindowSystemForIt();
    void switchesToTheDockAndBack_data();
    void switchesToTheDockAndBack();
    void asksBeforeItRestartsForTheDock();
    void saysOnceThatAnUpdateIsReady();
    void saysItOnlyWhenNobodyIsDisturbed();
    void saysOnceThatAnAppFellAsleep();
    void anAppThatFellAsleepUnseenIsToldOfLater();
    void aCheckTellsOfNewMail();
    void theNumberStaysWhileItIsRead();
    void whatTakesTheNumberAway_data();
    void whatTakesTheNumberAway();
    void clearingEndsACheckAndItsNumber();
    void aCheckGetsNothingThatIsForTheUser();
    void aPageThatTellsOfItsMailIsEnough();
    void whatAnAppDoesWhenNobodyUsesIt();
    void aHiddenAppComesBackAsItWas();
    void whatPausesTheChecks_data();
    void whatPausesTheChecks();
    void nothingIsCheckedWithoutAnOpenApp();
    void nothingIsCheckedRightAfterTheStart();
    void openingAnAppTakesItsCheckOver_data();
    void openingAnAppTakesItsCheckOver();
    void checksThatReadNothingAreSaidOnce();
    void aCheckFindsTheAppSignedOut();
    void afterClearingNothingIsKnownOfTheAccount();
    void noCheckEndsWhileThePcSleeps();
    void noCheckBeginsWhileTheProgramEnds();
    void oneCheckAtATimeAndWhatEndsIt();
    void anAppThatIsNotCheckedIsLeftAlone_data();
    void anAppThatIsNotCheckedIsLeftAlone();
    void saysNothingOfASleepThatCostsNoAlerts();
    void theDockSaysThatAnAppFellAsleep();
    void restartsForAnUpdateTheWayItWas();
    void asksOnceAPackageIsInstalled();
    void theTrayOffersTheRestart();
    void saysOnceWhichVersionRunsNow();
    void doesNotAskTwiceForARestartThatDidNotHelp();
    void theDockStepsAsideForAPageInFullScreen();
    void whoAsksForTheDockGetsIt();
    void theDockTakesNoKeyboardByItself();
    void theDockIsAwayWhileAFilmFillsItsScreen();
    void aNewDockWindowIsPutBackAFewTimes();
    void theDockIsNotMinimisedWithAnotherWindow();
    void aQuestionStaysInFrontOfTheDock();
    void thePageStaysInFrontOfItsEdge();
    void aCalledWindowComesToThisDesktop();
    void theOpenAppIsTheOneThatIsSeen();
    void anAppThatGoesWhileItOpens_data();
    void anAppThatGoesWhileItOpens();
    void aPageBesideOtherWorkIsSlowed_data();
    void aPageBesideOtherWorkIsSlowed();
    void aPopOutIsSlowedOnItsOwn();
    void thePanelHearsOfAnOldEngine();
#ifdef Q_OS_LINUX
    void whatOpensALinkGetsNoneOfOurFiles();
#endif
    void keepsSettingsWithTheirOwnActions();
    void restartsAnOutdatedEngineWhenQuiet();
    void restartsNoEngineUnderSomethingUnsaved();
    void saysWhenAnOutdatedEngineCannotRestart();
    void endsWithEverythingOpen();
    void endsWhilePagesStillAsk();
    void endsWhileSaveAsIsOpen();
};

// ------------------------------------------------------------------------------------------------------- small classes

void TestAppHub::quotesExec_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("quoted");
    QTest::newRow("plain") << u"/opt/hub/hub"_s << u"\"/opt/hub/hub\""_s;
    QTest::newRow("space") << u"/opt/comms hub/hub"_s << u"\"/opt/comms hub/hub\""_s;
    QTest::newRow("quote") << u"/a\"b"_s << u"\"/a\\\\\"b\""_s;
    QTest::newRow("dollar and backtick") << u"/a$HOME`id`"_s << u"\"/a\\\\$HOME\\\\`id\\\\`\""_s;
    QTest::newRow("backslash") << u"/a\\b"_s << u"\"/a\\\\\\\\b\""_s;
    QTest::newRow("percent") << u"/a%fb"_s << u"\"/a%%fb\""_s;
    QTest::newRow("line break") << u"/a\nExec=evil"_s << QString();
}

void TestAppHub::quotesExec()
{
    QFETCH(QString, path);
    QFETCH(QString, quoted);
    QCOMPARE(autostart::quoteExecArgument(path), quoted);
}

void TestAppHub::writesAutostart()
{
#ifdef Q_OS_WIN
    QCOMPARE(autostart::runCommand(u"C:/Program Files/Comms Hub/comms-hub.exe"_s), u"\"C:\\Program Files\\Comms Hub\\comms-hub.exe\" --hidden"_s);
#else
    // main() points the configuration folder at a temporary one.
    const QString program = u"/opt/comms hub/comms-hub"_s;
    using Item = autostart::Item;
    QCOMPARE(autostart::item(program), Item::None);
    QCOMPARE(autostart::setEnabled(true, program), QString());
    QCOMPARE(autostart::item(program), Item::On);
    QCOMPARE(autostart::item(u"/opt/other/comms-hub"_s), Item::Foreign);
    QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/autostart/com.garyyang.commshub.native.desktop"_s);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArrayList lines = file.readAll().split('\n');
    QCOMPARE(lines.first(), "[Desktop Entry]");
    QVERIFY(lines.contains("Exec=\"/opt/comms hub/comms-hub\" --hidden"));
    QVERIFY(!autostart::setEnabled(true, u"/opt/a\nb"_s).isEmpty());
    // Switched off in the desktop's own settings, as GNOME and as KDE and Xfce do it.
    file.close();
    for (const QByteArray& line : { QByteArray("X-GNOME-Autostart-enabled=false"), QByteArray("Hidden=true") })
    {
        QByteArray entry = autostart::desktopEntry(program).toUtf8();
        entry.replace("X-GNOME-Autostart-enabled=true", line);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(entry) > 0);
        file.close();
        QCOMPARE(autostart::item(program), Item::Off);
    }
    QCOMPARE(autostart::setEnabled(false), QString());
    QCOMPARE(autostart::item(program), Item::None);
    QCOMPARE(autostart::setEnabled(false), QString());
#endif
}

void TestAppHub::findsFreeDownloadNames()
{
    QStringList taken { u"/d/a.txt"_s, u"/d/a (1).txt"_s };
    const auto isTaken = [&](const QString& path) { return taken.contains(path); };
    QCOMPARE(uniqueDownloadPath(u"/d"_s, u"b.txt"_s, isTaken), u"/d/b.txt"_s);
    QCOMPARE(uniqueDownloadPath(u"/d"_s, u"a.txt"_s, isTaken), u"/d/a (2).txt"_s);
    QCOMPARE(uniqueDownloadPath(u"/d"_s, u"a.txt"_s, [](const QString&) { return true; }), QString());

    // Two downloads that start before either has written anything must not get one name.
    QTemporaryDir folder;
    Downloads downloads;
    downloads.setFolder(folder.path());
    QObject page;
    const QString first = downloads.choosePath(&page, { u"one"_s, u"One"_s }, u"report.pdf"_s, false, nullptr);
    const QString second = downloads.choosePath(&page, { u"one"_s, u"One"_s }, u"report.pdf"_s, false, nullptr);
    QCOMPARE(QFileInfo(first).fileName(), u"report.pdf"_s);
    QCOMPARE(QFileInfo(second).fileName(), u"report (1).pdf"_s);
    const QString hostile = downloads.choosePath(&page, { u"one"_s, u"One"_s }, u"../../.bashrc"_s, false, nullptr);
    QCOMPARE(QFileInfo(hostile).absolutePath(), QFileInfo(folder.path()).absoluteFilePath());
    QCOMPARE(QFileInfo(hostile).fileName(), u"_bashrc"_s);

    // The engine may still be writing when the page that started the download is gone.
    auto closing = std::make_unique<QObject>();
    const QString running = downloads.choosePath(closing.get(), { u"one"_s, u"One"_s }, u"slow.bin"_s, false, nullptr);
    closing.reset();
    QCOMPARE_NE(downloads.choosePath(&page, { u"one"_s, u"One"_s }, u"slow.bin"_s, false, nullptr), running);
    downloads.finished(running);
    QCOMPARE(downloads.choosePath(&page, { u"one"_s, u"One"_s }, u"slow.bin"_s, false, nullptr), running);
}

void TestAppHub::neverSavesIntoTheHomeFolder()
{
#ifdef Q_OS_LINUX
    // A desktop whose settings name the home folder, as xdg-user-dirs does when there is no Downloads folder.
    QTemporaryDir home;
    const QString real = QDir(home.path()).canonicalPath();
    const QByteArray oldHome = qgetenv("HOME");
    const QByteArray oldConfig = qgetenv("XDG_CONFIG_HOME");
    const auto restore = qScopeGuard([&]()
    {
        qputenv("HOME", oldHome);
        if (oldConfig.isNull()) { qunsetenv("XDG_CONFIG_HOME"); } else { qputenv("XDG_CONFIG_HOME", oldConfig); }
    });
    qputenv("HOME", real.toUtf8());
    qputenv("XDG_CONFIG_HOME", (real + u"/.config"_s).toUtf8());
    QVERIFY(QDir(real).mkpath(u".config"_s));
    QFile folders(real + u"/.config/user-dirs.dirs"_s);
    QVERIFY(folders.open(QIODevice::WriteOnly));
    folders.write("XDG_DOWNLOAD_DIR=\"$HOME/\"\n");
    folders.close();
    const bool testMode = QStandardPaths::isTestModeEnabled();
    QStandardPaths::setTestModeEnabled(false);
    const QString standard = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    Downloads downloads;
    QObject page;
    const QString path = downloads.choosePath(&page, { u"one"_s, u"One"_s }, u".bash_profile"_s, false, nullptr);
    QStandardPaths::setTestModeEnabled(testMode);
    QCOMPARE(QDir(standard), QDir(real)); // What this is about.
    QCOMPARE(path, real + u"/Downloads/_bash_profile"_s);
    QVERIFY(QFileInfo(real + u"/Downloads"_s).isDir());
#else
    QSKIP("Linux only");
#endif
}

void TestAppHub::escapesNotificationBodies()
{
    QCOMPARE(Notifier::bodyFor(u"<a href=\"x\">&</a>"_s, true), u"&lt;a href=&quot;x&quot;&gt;&amp;&lt;/a&gt;"_s);
    QCOMPARE(Notifier::bodyFor(u"a < b"_s, false), u"a < b"_s);
}

void TestAppHub::comparesVersions()
{
    QCOMPARE(compareVersions(u"v2.0.1"_s, u"2.0.0"_s), 1);
    QCOMPARE(compareVersions(u"2.0"_s, u"2.0.0"_s), 0);
    QCOMPARE(compareVersions(u"1.10.0"_s, u"1.9.9"_s), 1);
    QCOMPARE(compareVersions(u"1.9.9"_s, u"1.10.0"_s), -1);
}

void TestAppHub::acceptsOnlyReleasePages_data()
{
    QTest::addColumn<QString>("address");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("tag") << u"https://github.com/ZevosSky/Comms-hub2/releases/tag/v2.1.0"_s << true;
    QTest::newRow("other spelling") << u"https://github.com/zevossky/comms-hub2/releases/tag/v2.1.0"_s << true; // GitHub answers with its own.
    QTest::newRow("other spelling of the rest") << u"https://github.com/ZevosSky/Comms-hub2/Releases/tag/v2.1.0"_s << false;
    QTest::newRow("http") << u"http://github.com/ZevosSky/Comms-hub2/releases/tag/v2.1.0"_s << false;
    QTest::newRow("other repository") << u"https://github.com/ZevosSky/other/releases/tag/v2"_s << false;
    QTest::newRow("climbs out") << u"https://github.com/ZevosSky/Comms-hub2/releases/../../evil"_s << false;
    QTest::newRow("encoded climb") << u"https://github.com/ZevosSky/Comms-hub2/releases/%2e%2e/%2e%2e/evil"_s << false;
    QTest::newRow("look-alike host") << u"https://github.com.evil.example/ZevosSky/Comms-hub2/releases/tag/v2"_s << false;
    QTest::newRow("user name") << u"https://github.com@evil.example/ZevosSky/Comms-hub2/releases/tag/v2"_s << false;
    QTest::newRow("port") << u"https://github.com:8443/ZevosSky/Comms-hub2/releases/tag/v2"_s << false;
}

void TestAppHub::acceptsOnlyReleasePages()
{
    QFETCH(QString, address);
    QFETCH(bool, accepted);
    QCOMPARE(isReleasePage(QUrl(address)), accepted);
}

void TestAppHub::readsReleases()
{
    const auto json = [](const QString& tag, const QString& page)
    {
        return QJsonDocument(QJsonObject { { u"tag_name"_s, tag }, { u"html_url"_s, page } }).toJson();
    };
    const QString good = u"https://github.com/ZevosSky/Comms-hub2/releases/tag/v2.1.0"_s;
    ReleaseAnswer answer = readRelease(json(u"v2.1.0"_s, good), u"2.0.0"_s);
    QCOMPARE(answer.info.status, UpdateInfo::Status::Available);
    QCOMPARE(answer.info.latestVersion, u"2.1.0"_s);
    QCOMPARE(answer.page, QUrl(good));
    QCOMPARE(readRelease(json(u"v2.0.0"_s, good), u"2.0.0"_s).info.status, UpdateInfo::Status::UpToDate);
    QVERIFY(readRelease(json(u"v9.0.0"_s, u"https://evil.example/x"_s), u"2.0.0"_s).page.isEmpty());
    QCOMPARE(readRelease("not json", u"2.0.0"_s).info.status, UpdateInfo::Status::Failed);
    QCOMPARE(readRelease(json(u"latest"_s, good), u"2.0.0"_s).info.status, UpdateInfo::Status::Failed);
}

void TestAppHub::updateNeedsHttpsAndTrust()
{
    UpdateChecker plain(nullptr, QUrl(u"http://127.0.0.1:9/"_s));
    plain.check();
    QCOMPARE(plain.info().status, UpdateInfo::Status::Failed);

    TlsServer server;
    if (!server.start()) { QSKIP("needs the openssl program"); }
    server.answers.insert(u"/latest"_s, TlsServer::ok(R"({"tag_name":"v99.0.0"})"));
    UpdateChecker untrusted(nullptr, server.url(u"/latest"_s));
    untrusted.check();
    QCOMPARE(untrusted.info().status, UpdateInfo::Status::Checking);
    QTRY_COMPARE(untrusted.info().status, UpdateInfo::Status::Failed);
    QVERIFY2(server.requests.isEmpty(), "a request was sent to a server with an unknown certificate");

    // Destroyed in the middle of a check: the sanitizers watch this.
    auto abandoned = std::make_unique<UpdateChecker>(nullptr, server.url(u"/latest"_s));
    abandoned->check();
    abandoned.reset();
    QTest::qWait(100); // Qt ends the request's thread in its own time.
}

void TestAppHub::updateFollowsOnlySafeRedirects()
{
    TlsServer server;
    if (!server.start()) { QSKIP("needs the openssl program"); }
    const QSslConfiguration before = QSslConfiguration::defaultConfiguration();
    server.trust();
    const auto restore = qScopeGuard([&]() { QSslConfiguration::setDefaultConfiguration(before); });

    const QByteArray release = R"({"tag_name":"v99.0.0","html_url":"https://github.com/ZevosSky/Comms-hub2/releases/tag/v99.0.0"})";
    server.answers.insert(u"/latest"_s, TlsServer::ok(release));
    server.answers.insert(u"/moved"_s, TlsServer::redirect(server.url(u"/latest"_s).toEncoded()));
    // Both targets would answer well, so only the rule about redirects can refuse them.
    QTcpServer plain;
    connect(&plain, &QTcpServer::newConnection, &plain, [&]()
    {
        QTcpSocket* socket = plain.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [socket, release]() { socket->readAll(); socket->write(TlsServer::ok(release)); socket->disconnectFromHost(); });
    });
    QVERIFY(plain.listen(QHostAddress::LocalHost));
    server.answers.insert(u"/plain"_s, TlsServer::redirect("http://localhost:" + QByteArray::number(plain.serverPort()) + "/latest"));
    QUrl other = server.url(u"/latest"_s);
    other.setHost(u"127.0.0.1"_s);
    server.answers.insert(u"/other"_s, TlsServer::redirect(other.toEncoded()));
    server.answers.insert(u"/huge"_s, TlsServer::ok(QByteArray(UpdateChecker::MaxReplyBytes + 1, ' ')));

    const auto outcome = [&](const QString& path)
    {
        UpdateChecker checker(nullptr, server.url(path));
        checker.check();
        if (!QTest::qWaitFor([&]() { return checker.info().status != UpdateInfo::Status::Checking; }, 10000)) { return UpdateInfo::Status::Checking; }
        return checker.info().status;
    };
    QCOMPARE(outcome(u"/latest"_s), UpdateInfo::Status::Available);
    QCOMPARE(outcome(u"/moved"_s), UpdateInfo::Status::Available);
    QCOMPARE(outcome(u"/plain"_s), UpdateInfo::Status::Failed);
    QCOMPARE(outcome(u"/other"_s), UpdateInfo::Status::Failed);
    QCOMPARE(outcome(u"/huge"_s), UpdateInfo::Status::Failed);
}

void TestAppHub::looksForUpdatesOnceADay()
{
    TlsServer server;
    if (!server.start()) { QSKIP("needs the openssl program"); }
    const QSslConfiguration before = QSslConfiguration::defaultConfiguration();
    server.trust();
    const auto restore = qScopeGuard([&]() { QSslConfiguration::setDefaultConfiguration(before); });
    server.answers.insert(u"/latest"_s, TlsServer::ok(R"({"tag_name":"v0.0.1"})"));
    constexpr qint64 Day = 24 * 60 * 60 * 1000;

    UpdateChecker checker(nullptr, server.url(u"/latest"_s));
    const auto idle = [&]() { return checker.info().status != UpdateInfo::Status::Checking; };
    checker.checkIfDue(0);
    QCOMPARE(checker.info().status, UpdateInfo::Status::NotChecked); // The first one has its own time, after the start.
    checker.check();
    QTRY_VERIFY(idle());
    QCOMPARE(checker.info().status, UpdateInfo::Status::UpToDate);
    checker.checkIfDue(Day);
    QVERIFY(idle());
    checker.checkIfDue(0);
    QVERIFY(!idle());
    QTRY_VERIFY(idle());
    QCOMPARE(server.requests.size(), 2);
    // Also when one was found: it may be taken back, or a better one come.
    server.answers.insert(u"/latest"_s, TlsServer::ok(R"({"tag_name":"v99.0.0"})"));
    checker.check();
    QTRY_VERIFY(idle());
    QCOMPARE(checker.info().status, UpdateInfo::Status::Available);
    checker.checkIfDue(0);
    QVERIFY(!idle());
    QTRY_VERIFY(idle());

    // In the app nothing runs for it at rest: coming back to the window is what asks.
    server.answers.clear();
    for (const bool asks : { false, true })
    {
        const int everyMs = asks ? 0 : static_cast<int>(Day);
        server.requests.clear();
        Fixture hub({}, false, false, [&](HubOptions& options)
        {
            options.standardProfile = true;
            options.updateEndpoint = server.url(u"/latest"_s);
            options.firstUpdateCheckMs = 1;
            options.updateCheckMs = everyMs;
        });
        const auto comeBack = [&]() { QEvent event(QEvent::WindowActivate); QCoreApplication::sendEvent(hub.app->mainWindow(), &event); };
        QTRY_VERIFY(!server.requests.isEmpty());
        QTRY_COMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Failed);
        QTest::qWait(100);
        const qsizetype sofar = server.requests.size();
        comeBack();
        QCOMPARE(hub.app->snapshot().update.status == UpdateInfo::Status::Checking, asks);
        QTRY_COMPARE(server.requests.size(), sofar + (asks ? 1 : 0));
        QTRY_COMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Failed);
    }
}

void TestAppHub::measuresMemory()
{
    const QHash<qint64, qint64> sizes { { 1, 10 }, { 2, 100 }, { 3, 1000 }, { 4, 10000 } };
    MemoryRequest request;
    request.services = { { u"one"_s, { 2, 3 } }, { u"two"_s, { 3, 99 } } };
    request.shared = { 4 };
    const MemorySample sample = measureMemory(request, 1, [&](qint64 pid) { return sizes.value(pid, -1); });
    QCOMPARE(sample.services.value(u"one"_s), 1100);
    QCOMPARE(sample.services.value(u"two"_s), 1000);
    QCOMPARE(sample.total, 11110); // The shared page process counts once.
    QCOMPARE(sample.shell, 10010);
}

void TestAppHub::readsOwnMemory()
{
    QCOMPARE_GT(processMemory(QCoreApplication::applicationPid()), 1024 * 1024);
    QCOMPARE(processMemory(-1), -1);
}

void TestAppHub::leavesNothingInFreedMemory()
{
#if defined(Q_OS_LINUX) && !defined(__SANITIZE_ADDRESS__)
    QProcess guarded;
    guarded.setProcessEnvironment(withPlainHeap());
    startSelf(guarded, { u"--guarded"_s });
    QVERIFY(guarded.waitForFinished(20000));
    QCOMPARE(guarded.readAllStandardOutput(), "no core file, holes given back, unused memory free, C++ overwritten, overwritten, core files again\n");
#else
    QSKIP("Linux only, and the sanitizers bring a heap of their own");
#endif
}

/** The C library ends a program that gives the same piece back twice. It must still see that under what overwrites the piece. */
void TestAppHub::noticesWhatComesBackTwice()
{
#if defined(__GLIBC__) && !defined(__SANITIZE_ADDRESS__)
    QProcess twice;
    twice.setProcessEnvironment(withPlainHeap());
    startSelf(twice, { u"--twice"_s });
    QVERIFY(twice.waitForFinished(20000));
    QCOMPARE(twice.exitStatus(), QProcess::CrashExit);
    QVERIFY2(twice.readAllStandardError().contains("double free"), "it ended, but for another reason");
#else
    QSKIP("Only for glibc's own allocator.");
#endif
}

/** On Windows, and from then on for this whole test. What a real second program gets is a matter of the self-test. */
void TestAppHub::keepsOthersOutOfItsMemory()
{
#ifdef Q_OS_WIN
    const qint64 own = QCoreApplication::applicationPid();
    QVERIFY(isOpenToOthers(own)); // Or the next answer would mean nothing.
    guardMemory();
    QVERIFY(!isOpenToOthers(own));
    QVERIFY(canBeEndedByOthers(own));
    QCOMPARE_GT(processMemory(own), 1024 * 1024);
#else
    QSKIP("On Linux the memory is closed later, see nobodyLooksIntoThisProgram() of the engine");
#endif
}

/** The portal refuses whom it can't look into. It looks once, at the first question on each connection to the bus. */
void TestAppHub::theDesktopSeesWhoAsks()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    if (::geteuid() == 0) { QSKIP("root may look into everybody"); }
    closeMemory();
    const auto isOpen = [] { return isOpenToOthers(QCoreApplication::applicationPid()); };
    auto portal = std::make_unique<WatchfulPortal>();
    QVERIFY(portal->registered);
    const PortalGreeting greeting;
    QTRY_VERIFY(!portal->couldLook.isEmpty());
    QCOMPARE(portal->couldLook, QList<bool>({ true }));
    QTRY_VERIFY(!isOpen());

    portal.reset();                                         // One that starts later has seen nobody.
    QTest::qWait(100);
    QVERIFY(!isOpen());
    portal = std::make_unique<WatchfulPortal>();
    QVERIFY(portal->registered);
    QTRY_VERIFY(!portal->couldLook.isEmpty());
    QCOMPARE(portal->couldLook, QList<bool>({ true }));
    QTRY_VERIFY(!isOpen());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::deletesOldDumps()
{
    QTemporaryDir folder;
    AppPaths paths = AppPaths::custom(folder.path());
    const QDir data(paths.data);
    const auto write = [&](const QString& name, const QByteArray& bytes)
    {
        QFile file(data.filePath(name));
        return QDir().mkpath(QFileInfo(file).path()) && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    const QByteArray dump = "\x7f""ELF"_ba.leftJustified(16, '\0') + QByteArray("\4\0rest", 6);
    const QByteArray program = "\x7f""ELF"_ba.leftJustified(16, '\0') + QByteArray("\3\0rest", 6);
    const QString reports = u"profiles/EBWebView/Crashpad/reports/"_s;
    const QStringList kept { u"core.txt"_s, u"core.7"_s, u"score"_s, u"hub-config.json"_s, u"core.d/core"_s, reports + u"metadata"_s };
    QVERIFY(write(u"core"_s, dump) && write(u"core.1234"_s, dump) && write(reports + u"a.dmp"_s, "MDMP"));
    for (const QString& name : kept) { QVERIFY(write(name, name == "core.7"_L1 ? program : name == "core.txt"_L1 ? "my notes"_ba : dump)); }

    paths.discardDumps();
    QVERIFY(!data.exists(reports + u"a.dmp"_s));
    QVERIFY(data.exists(u"core"_s) && data.exists(u"core.1234"_s));
    paths.isPicked = false;
    paths.discardDumps();
    QVERIFY(!data.exists(u"core"_s) && !data.exists(u"core.1234"_s));
    for (const QString& name : kept) { QVERIFY2(data.exists(name), qPrintable(name)); }
}

void TestAppHub::measuresSeldomBesideAnotherWindow()
{
    screens::set({ { u"desk"_s, { 0, 0, 1920, 1080 } } });   // On a small screen the panel with the figures starts closed.
    Fixture hub([](HubConfig& config)
    {
        config.settings.sidebarCollapsed = false;
        for (Service& service : config.services) { service.keepAlive = false; }
    });
    QWidget* const window = hub.app->mainWindow();
    window->activateWindow();
    QTRY_VERIFY(window->isActiveWindow() && hub.log.measured > 0);
    Fixture::settle();
    hub.log.measured = 0;
    QTRY_COMPARE_WITH_TIMEOUT(hub.log.measured, 1, 6000);

    QWidget other;
    other.show();
    other.activateWindow();
    QTRY_VERIFY(!window->isActiveWindow());
    QTest::qWait(5500);                                     // The look that was due still comes.
    hub.log.measured = 0;
    QTest::qWait(5500);
    QCOMPARE(hub.log.measured, 0);
    hub.app->selectService(u"two"_s);
    QVERIFY(hub.page(u"two"_s) && !window->isActiveWindow());
    QTRY_COMPARE_WITH_TIMEOUT(hub.log.measured, 1, 6000);   // An app that starts has its figure soon.
    window->activateWindow();
    QTRY_COMPARE(hub.log.measured, 2);                      // Whoever comes back sees no old figures.
}

void TestAppHub::knowsWhenMemoryIsShort()
{
    const SystemMemory here = systemMemory();
    QCOMPARE_GT(here.available, 1024 * 1024);
    QCOMPARE_GT(here.total, here.available);

    constexpr qint64 Gigabyte = 1024 * 1024 * 1024;
    QVERIFY(!isShort({}));                                  // Nothing is known.
    QVERIFY(!isShort({ 4 * Gigabyte, Gigabyte / 2 }));
    QVERIFY(isShort({ 4 * Gigabyte, Gigabyte / 3 }));
    QVERIFY(!isShort({ 64 * Gigabyte, Gigabyte }));
    QVERIFY(isShort({ 64 * Gigabyte, Gigabyte - 1 }));
}

void TestAppHub::unusedAppsGoWhenMemoryRunsShort()
{
    constexpr qint64 Gigabyte = 1024 * 1024 * 1024;
    SystemMemory memory { 8 * Gigabyte, 4 * Gigabyte };
    int looks = 0;
    Fixture hub({}, false, false, [&](HubOptions& options)
    {
        options.systemMemory = [&]() { ++looks; return memory; };
        options.memoryCheckMs = 10;
        options.spareAfterMs = 50;
    });
    const auto loaded = [&]() { return hub.app->services().loadedIds().size(); };
    QTest::qWait(60);
    QCOMPARE(looks, 0);                                     // The open app stays whatever happens, so nothing is looked at.

    hub.app->selectService(u"two"_s);
    hub.app->selectService(u"three"_s);
    QTRY_COMPARE_GT(looks, 8);
    QCOMPARE(loaded(), 3);
    memory.available = Gigabyte / 2;
    QTRY_COMPARE(hub.app->services().loadedIds(), QStringList { u"three"_s });
    Fixture::settle();
    looks = 0;
    QTest::qWait(60);
    QCOMPARE(looks, 0);

    memory.available = Gigabyte;
    hub.app->selectService(u"one"_s);
    QTRY_COMPARE_GT(looks, 8);
    QCOMPARE(loaded(), 2);
    memory.available = Gigabyte / 2;
    QTRY_COMPARE(hub.app->services().loadedIds(), QStringList { u"one"_s });
}

void TestAppHub::limitsPopups()
{
    PopupGate gate;
    for (int i = 0; i < PopupGate::MaxOpen; ++i) { QVERIFY(gate.admit(u"one"_s, i)); }
    QVERIFY(!gate.admit(u"one"_s, 10));
    QVERIFY(gate.admit(u"two"_s, 10)); // Each app has its own limits.
    for (int i = 0; i < PopupGate::MaxOpen; ++i)
    {
        gate.release(u"one"_s);
        QVERIFY(gate.admit(u"one"_s, 20 + i));
    }
    gate.release(u"one"_s);
    QVERIFY2(!gate.admit(u"one"_s, 100), "more than 10 windows in 30 seconds");
    QVERIFY(gate.admit(u"one"_s, 40000));
}

void TestAppHub::decidesPermissions()
{
    const QString own = u"https://one.example.com"_s;
    using enum PermissionVerdict;
    QCOMPARE(decidePermission(Permission::Camera, own, true, {}), Ask);
    QCOMPARE(decidePermission(Permission::Camera, own, true, { { u"camera"_s, true } }), Allow);
    QCOMPARE(decidePermission(Permission::Camera, own, true, { { u"camera"_s, false } }), Deny);
    QCOMPARE(decidePermission(Permission::Camera, own, false, {}), Ask);
    QCOMPARE(decidePermission(Permission::Camera, own, false, { { u"camera"_s, true } }), Allow);
    // Both halves are needed; one remembered Block is enough to refuse.
    QCOMPARE(decidePermission(Permission::CameraAndMicrophone, own, false, { { u"camera"_s, true } }), Ask);
    QCOMPARE(decidePermission(Permission::CameraAndMicrophone, own, true, { { u"microphone"_s, false } }), Deny);
    QCOMPARE(decidePermission(Permission::ScreenCapture, own, true, { { u"screen"_s, true } }), Ask);
    QCOMPARE(decidePermission(Permission::Notifications, own, true, {}), Allow);
    QCOMPARE(decidePermission(Permission::Notifications, own, false, {}), Deny);
    QCOMPARE(decidePermission(Permission::ClipboardRead, own, true, {}), Deny);
    QCOMPARE(decidePermission(Permission::Camera, {}, true, {}), Deny);
    // Servers on this computer and at home: not even the app's own site may just go there.
    for (const auto& [permission, key] : { std::pair(Permission::ThisComputer, u"this-computer"_s), std::pair(Permission::LocalNetwork, u"local-network"_s) })
    {
        QCOMPARE(permissionKeys(permission), QStringList { key });
        QCOMPARE(decidePermission(permission, own, true, {}), Ask);
        QCOMPARE(decidePermission(permission, own, false, {}), Ask);
        QCOMPARE(decidePermission(permission, own, false, { { u"camera"_s, true } }), Ask);
        QCOMPARE(decidePermission(permission, own, false, { { key, true } }), Allow);
        QCOMPARE(decidePermission(permission, own, true, { { key, false } }), Deny);
    }
}

#ifndef Q_OS_WIN
void TestAppHub::pickedFoldersArePrivate_data()
{
    QTest::addColumn<uint>("mode");
    QTest::addColumn<bool>("starts");
    QTest::newRow("only mine") << 0700u << true;
    QTest::newRow("others may look") << 0755u << true;
    QTest::newRow("everybody may write") << 0777u << false;
    QTest::newRow("others may write") << 0757u << false;
    QTest::newRow("everybody, but each his own, as in /tmp") << 01777u << true;
}

/** Whoever may write in the folder above can put a folder of his own in the place of ours, and gets every sign-in after that. */
void TestAppHub::pickedFoldersArePrivate()
{
    QFETCH(const uint, mode);
    QFETCH(const bool, starts);
    QTemporaryDir root;
    const QString above = root.filePath(u"above"_s);
    QVERIFY(QDir().mkpath(above + u"/between"_s));
    QCOMPARE(::chmod(QFile::encodeName(above).constData(), static_cast<mode_t>(mode)), 0);
    const auto shut = qScopeGuard([&] { ::chmod(QFile::encodeName(above).constData(), 0700); });
    const QString data = above + u"/between/hub"_s;
    QString warning;
    const QString problem = AppPaths::custom(data).prepare(&warning);
    QCOMPARE(problem.isEmpty(), starts);
    QVERIFY(starts || problem.contains(data));
    QCOMPARE(warning, QString());
    if (starts) { QCOMPARE(QFile::permissions(data) & (QFile::ReadGroup | QFile::ReadOther | QFile::ExeOther), QFile::Permissions()); }

    // A link that leads there, or one that lies there, is no way round it.
    const QString link = root.filePath(u"link"_s);
    QVERIFY(QFile::link(above + u"/between"_s, link));
    QCOMPARE(AppPaths::custom(link + u"/hub"_s).prepare().isEmpty(), starts);
    const QString safe = root.filePath(u"safe"_s);
    QVERIFY(QDir().mkpath(safe));
    QVERIFY(QFile::link(safe, above + u"/way"_s));
    QCOMPARE(AppPaths::custom(above + u"/way/hub"_s).prepare().isEmpty(), starts);

    // The usual place needs none of this.
    AppPaths usual;
    usual.data = above + u"/usual"_s;
    QCOMPARE(usual.prepare(&warning), QString());
    QCOMPARE(warning, QString());
}

void TestAppHub::sharedGroupsGetAWarning()
{
    gid_t groups[64];
    const int count = ::getgroups(64, groups);
    const gid_t* const other = std::find_if(groups, groups + std::max(count, 0), [](gid_t one) { return one != ::getegid() && one != 0; });
    if (count <= 0 || other == groups + count) { QSKIP("This user is in no other group."); }
    QTemporaryDir root;
    const QString above = root.filePath(u"team"_s);
    QVERIFY(QDir().mkpath(above));
    QCOMPARE(::chown(QFile::encodeName(above).constData(), ::geteuid(), *other), 0);
    QCOMPARE(::chmod(QFile::encodeName(above).constData(), 0770), 0);
    QString warning;
    QCOMPARE(AppPaths::custom(above + u"/hub"_s).prepare(&warning), QString());
    QVERIFY2(warning.startsWith(u"Other users of this computer may be able to open "_s), qPrintable(warning));
}

/** "setfacl -m u:somebody:rwx" on the folder above. */
void TestAppHub::foldersWithAListGetAWarning()
{
    QTemporaryDir root;
    const QString above = root.filePath(u"listed"_s);
    QVERIFY(QDir().mkpath(above));
    QCOMPARE(::chmod(QFile::encodeName(above).constData(), 0770), 0);
    struct Entry { quint16 tag; quint16 rights; quint32 id; };
    constexpr quint32 Nobody = ~0u;
    const struct { quint32 version; Entry entries[5]; } list { 2, { { 0x01, 7, Nobody }, { 0x02, 7, 12345 }, { 0x04, 0, Nobody }, { 0x10, 7, Nobody },
                                                                    { 0x20, 0, Nobody } } };
    if (::setxattr(QFile::encodeName(above).constData(), "system.posix_acl_access", &list, sizeof(list), 0) != 0) { QSKIP("No such lists here."); }
    QString warning;
    QCOMPARE(AppPaths::custom(above + u"/hub"_s).prepare(&warning), QString());
    QVERIFY2(warning.startsWith(u"Other users of this computer may be able to open "_s), qPrintable(warning));
}

/** A disk mounted for everybody says 0777 for each folder on it. That is worth a word and no reason not to start. */
void TestAppHub::disksWithoutRightsAreNotRefused()
{
    QTemporaryDir root;
    const QString above = root.filePath(u"disk"_s);
    QVERIFY(QDir().mkpath(above + u"/hub"_s));
    QCOMPARE(::chmod(QFile::encodeName(above).constData(), 0777), 0);
    QCOMPARE(reachAbove(above + u"/hub"_s, false), Reach::Certain);
    QCOMPARE(reachAbove(above + u"/hub"_s, true), Reach::Perhaps);
    // A link to it from another disk is a folder like any other there.
    struct stat here {};
    struct stat there {};
    QTemporaryDir other(u"/dev/shm/comms-hub-test-XXXXXX"_s);
    if (!other.isValid() || ::stat(QFile::encodeName(root.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0 || here.st_dev == there.st_dev) { QSKIP("There is no second disk."); }
    QVERIFY(QFile::link(above, other.filePath(u"link"_s)));
    QCOMPARE(::chmod(QFile::encodeName(other.path()).constData(), 0777), 0);
    QCOMPARE(reachAbove(other.filePath(u"link/hub"_s), true), Reach::Certain);
}
#else
/** Below the drive itself, where a new folder is open to everybody who signs in on the PC. */
void TestAppHub::foldersOutsideTheUsersOwnArePrivate()
{
    const QString drive = QDir::rootPath();
    const QString made = drive + u"comms-hub-test-%1"_s.arg(QCoreApplication::applicationPid());
    if (!QDir().mkdir(made)) { QSKIP("This user may not make a folder there."); }
    const auto tidy = qScopeGuard([&] { QDir(made).removeRecursively(); });
    QString warning;
    QCOMPARE(AppPaths::custom(made).prepare(&warning), QString());
    QVERIFY2(warning.startsWith(u"Other users of this computer may be able to open "_s), "a folder that the user made is let through without a word");
    // One that the program makes says nothing, neither then nor at the next start.
    for (int time = 0; time < 2; ++time)
    {
        warning.clear();
        QCOMPARE(AppPaths::custom(made + u"/inner"_s).prepare(&warning), QString());
        QCOMPARE(warning, QString());
    }
    QVERIFY(QDir(made + u"/inner"_s).mkpath(u"profiles"_s));
}
#endif

void TestAppHub::saysOnceThatTheFolderIsOpen()
{
    const QString warning = u"Others may look in here."_s;
    const auto warn = [&](HubOptions& options) { options.folderWarning = warning; };
    const auto told = [](HubConfig& config) { config.settings.toldOfOpenFolder = true; };
    const Fixture first({}, false, false, warn);
    QCOMPARE(first.message(), warning);
    QVERIFY(first.app->snapshot().settings.toldOfOpenFolder);
    const Fixture later(told, false, false, warn);
    QCOMPARE(later.message(), QString());
    QVERIFY(later.app->snapshot().settings.toldOfOpenFolder);
    // It was closed meanwhile, so the next time is news again.
    const Fixture closed(told);
    QCOMPARE(closed.message(), QString());
    QVERIFY(!closed.app->snapshot().settings.toldOfOpenFolder);
}

void TestAppHub::saysThatItHadFrozen()
{
    const Fixture hub({}, false, false, [](HubOptions& options) { options.hadFrozen = true; });
    QCOMPARE(hub.message(), words::hadFrozenBriefly());
}

void TestAppHub::runsOnce()
{
    QTemporaryDir folder;
    SingleInstance first(folder.path());
    QCOMPARE(first.claim(), SingleInstance::Role::Primary);
    QSignalSpy shown(&first, &SingleInstance::showRequested);

    // The second copy waits for its answer, so it needs a thread while this one serves the socket.
    std::unique_ptr<QThread> second(QThread::create([&]()
    {
        SingleInstance other(folder.path());
        if (other.claim() == SingleInstance::Role::Secondary) { QThread::currentThread()->setObjectName(u"secondary"_s); }
    }));
    second->start();
    QTRY_VERIFY(second->isFinished());
    QCOMPARE(second->objectName(), u"secondary"_s);
    QTRY_COMPARE(shown.size(), 1);

    QTemporaryDir elsewhere;
    SingleInstance other(elsewhere.path());
    QCOMPARE(other.claim(), SingleInstance::Role::Primary);

    // Of the program that was in this process before, so there is nobody to wait for.
    QTemporaryDir again;
    QVERIFY(QFile::copy(elsewhere.filePath(u"instance.lock"_s), again.filePath(u"instance.lock"_s)));
    QElapsedTimer time;
    time.start();
    SingleInstance next(again.path());
    QCOMPARE(next.claim(), SingleInstance::Role::Primary);
    QVERIFY2(time.elapsed() < 1000, qPrintable(QString::number(time.elapsed())));
}

void TestAppHub::findsTheRunningCopyUnderAnyName()
{
    // The lock is a file in the folder, so it is found however the folder is written. The socket has to be as well.
    QTemporaryDir root;
    const QString folder = root.filePath(u"Hub"_s);
    QVERIFY(QDir().mkpath(folder));
    SingleInstance first(folder);
    QCOMPARE(first.claim(), SingleInstance::Role::Primary);
#ifdef Q_OS_WIN
    const QString again = folder.toUpper();
#else
    const QString again = root.filePath(u"link"_s);
    QVERIFY(QFile::link(folder, again));
#endif
    QCOMPARE(SingleInstance(again).serverName(), first.serverName());
}

void TestAppHub::passesTheActivationTokenOn()
{
    // On Wayland only the program the user started may bring a window to the front, and only with this token.
    QTemporaryDir folder;
    SingleInstance instance(folder.path());
    QCOMPARE(instance.claim(), SingleInstance::Role::Primary);
    QSignalSpy shown(&instance, &SingleInstance::showRequested);
    const auto send = [&](const QByteArray& message)
    {
        QLocalSocket socket;
        socket.connectToServer(instance.serverName());
        QTRY_COMPARE(socket.state(), QLocalSocket::ConnectedState);
        socket.write(message);
        QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
    };
    send("show token=gnome-shell/app/1-2_TIME345\n");
    QCOMPARE(shown.size(), 1);
    QCOMPARE(shown.takeFirst().value(0).toByteArray(), "gnome-shell/app/1-2_TIME345");
    send("show token=" + QByteArray(512, 'x') + '\n');
    QCOMPARE(shown.size(), 1);
    shown.clear();
    for (const QByteArray& bad : { QByteArray("show token=\n"), QByteArray("show token=a b\n"), QByteArray("show token=a\x01\n"), QByteArray("show token=\xc3\xa4\n"),
                                   QByteArray("show token=a\nshow\n"), "show token=" + QByteArray(513, 'x') + '\n', QByteArray("show token=never ends") })
    {
        send(bad);
    }
    QCOMPARE(shown.size(), 0);

    // From one copy to the other.
    qputenv("XDG_ACTIVATION_TOKEN", "from-the-launcher");
    std::unique_ptr<QThread> second(QThread::create([&]() { SingleInstance(folder.path()).claim(); }));
    second->start();
    QTRY_VERIFY(second->isFinished());
    QTRY_COMPARE(shown.size(), 1);
    QCOMPARE(shown.first().value(0).toByteArray(), "from-the-launcher");
    qputenv("XDG_ACTIVATION_TOKEN", "not a\ntoken"); // Then without it: bringing the window back still matters.
    second.reset(QThread::create([&]() { SingleInstance(folder.path()).claim(); }));
    second->start();
    QTRY_VERIFY(second->isFinished());
    QTRY_COMPARE(shown.size(), 2);
    QCOMPARE(shown.last().value(0).toByteArray(), QByteArray());
    qunsetenv("XDG_ACTIVATION_TOKEN");
}

void TestAppHub::ignoresOtherMessages()
{
    QTemporaryDir folder;
    SingleInstance instance(folder.path());
    QCOMPARE(instance.claim(), SingleInstance::Role::Primary);
    QSignalSpy shown(&instance, &SingleInstance::showRequested);
    for (const QByteArray& message : { QByteArray("show me\n"), QByteArray("open https://evil.example\n"), QByteArray("SHOW\n"), QByteArray(100000, 'a') })
    {
        QLocalSocket socket;
        socket.connectToServer(instance.serverName());
        QTRY_COMPARE(socket.state(), QLocalSocket::ConnectedState);
        socket.write(message);
        QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState); // Thrown out.
    }
    // One that says nothing is thrown out as well.
    QLocalSocket silent;
    silent.connectToServer(instance.serverName());
    QTRY_COMPARE(silent.state(), QLocalSocket::ConnectedState);
    QTRY_COMPARE(silent.state(), QLocalSocket::UnconnectedState);
    QCOMPARE(shown.size(), 0);
}

void TestAppHub::survivesStaleSocket()
{
#ifdef Q_OS_WIN
    QSKIP("Windows removes a pipe with its process");
#else
    QTemporaryDir folder;
    QString name;
    {
        SingleInstance probe(folder.path());
        name = probe.serverName();
    }
    // A socket file nobody listens on, as a crash leaves it.
    const int socket = ::socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    const QByteArray path = QFile::encodeName(name);
    QVERIFY(path.size() < static_cast<qsizetype>(sizeof(address.sun_path)));
    std::copy(path.cbegin(), path.cend(), address.sun_path);
    QCOMPARE(::bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    ::close(socket);
    QVERIFY(QFileInfo::exists(name));

    SingleInstance instance(folder.path());
    QCOMPARE(instance.claim(), SingleInstance::Role::Primary);
    QLocalSocket client;
    client.connectToServer(name);
    QTRY_COMPARE(client.state(), QLocalSocket::ConnectedState);
    // Only this user may talk to it.
    QCOMPARE(QFile::permissions(name) & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther), QFile::Permissions());
#endif
}

void TestAppHub::waitsForACopyThatIsEnding()
{
    // It still has the lock while it writes its settings and closes its pages, but no window to show any more.
    QTemporaryDir folder;
    auto first = std::make_unique<SingleInstance>(folder.path());
    QCOMPARE(first->claim(), SingleInstance::Role::Primary);
    QSignalSpy shown(first.get(), &SingleInstance::showRequested);
    QSignalSpy awaited(first.get(), &SingleInstance::nextWaits);
    QVERIFY(QMetaObject::invokeMethod(qApp, "aboutToQuit"));
    const auto start = [&](int patienceMs)
    {
        std::unique_ptr<QThread> next(QThread::create([&folder, patienceMs]()
        {
            SingleInstance other(folder.path());
            if (other.claim(patienceMs) == SingleInstance::Role::Primary) { QThread::currentThread()->setObjectName(u"primary"_s); }
        }));
        next->start();
        return next;
    };
    std::unique_ptr<QThread> second = start(100);
    QTRY_COMPARE(awaited.size(), 1);
    QTest::qWait(500);                                      // It encrypts the profiles, and says so. Then the next one has more patience.
    QVERIFY(!second->isFinished());
    QCOMPARE(shown.size(), 0);
    first.reset();
    QTRY_VERIFY(second->isFinished());
    QCOMPARE(second->objectName(), u"primary"_s);

    // The end takes longer when something is still being printed. The question that comes then goes by itself.
    first = std::make_unique<SingleInstance>(folder.path());
    QCOMPARE(first->claim(), SingleInstance::Role::Primary);
    QVERIFY(QMetaObject::invokeMethod(qApp, "aboutToQuit"));
    SingleInstance other(folder.path());
    QCOMPARE(other.claim(300), SingleInstance::Role::Silent);
    QSignalSpy moved(&other, &SingleInstance::ownerMoved);
    QTRY_COMPARE(moved.size(), 1);                          // It has come to answering after all.
    first.reset();
    QCOMPARE(other.claim(300), SingleInstance::Role::Primary);
}

void TestAppHub::waitsUntilTheNetworkHasSettled()
{
    WakeWatcher watcher;
    QSignalSpy worthwhile(&watcher, &WakeWatcher::retryWorthwhile);
    QNetworkInformation* const network = QNetworkInformation::instance();
    if (!network) { QSKIP("This system says nothing about its network."); }
    for (int i = 0; i < 20; ++i)
    {
        emit network->reachabilityChanged(QNetworkInformation::Reachability::Disconnected);
        emit network->reachabilityChanged(QNetworkInformation::Reachability::Online);
        QTest::qWait(10);
    }
    QCOMPARE(worthwhile.size(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(worthwhile.size(), 1, 10000);
    QTest::qWait(100);
    QCOMPARE(worthwhile.size(), 1);
}

void TestAppHub::linuxWaitsForTheSignInsBeforeItSleeps()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::systemBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    SleepManager system;
    QVERIFY(system.registered);
    WakeWatcher watcher;
    QSignalSpy sleeps(&watcher, &WakeWatcher::goingToSleep);
    for (int night = 1; night <= 2; ++night)
    {
        QTRY_VERIFY(system.isAskedToWait());
        QCOMPARE(system.asked, (QStringList { u"sleep"_s, u"delay"_s }));
        emit system.PrepareForSleep(true);
        QTRY_COMPARE(sleeps.size(), night);
        QTest::qWait(50);
        QVERIFY(system.isAskedToWait());
        watcher.letSleep();
        QTRY_VERIFY(!system.isAskedToWait());
        emit system.PrepareForSleep(false);
    }
#endif
}

void TestAppHub::saysOnceThatThePcGoesToSleep()
{
    WakeWatcher watcher;
    QSignalSpy sleeps(&watcher, &WakeWatcher::goingToSleep);
    const auto tell = [&watcher](bool isGoing) { return QMetaObject::invokeMethod(&watcher, "onPrepareForSleep", Q_ARG(bool, isGoing)); };
    QVERIFY(tell(true));
    QVERIFY(tell(true)); // Windows tells every window.
    QCOMPARE(sleeps.size(), 1);
    QVERIFY(tell(false));
    QCOMPARE(sleeps.size(), 1);
    QVERIFY(tell(true));
    QCOMPARE(sleeps.size(), 2);
}

namespace
{

QString lockIn(const QTemporaryDir& folder) { return folder.filePath(u"instance.lock"_s); }

bool writeLock(const QString& path, const QByteArray& text)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

QByteArray lockText(qint64 id, const QString& program, const QString& computer)
{
    const bool here = computer == QSysInfo::machineHostName();
    return QByteArray::number(id) + '\n' + program.toUtf8() + '\n' + computer.toUtf8() + '\n' + (here ? QSysInfo::machineUniqueId() : QByteArray(32, '0')) + '\n'
        + (here ? QSysInfo::bootUniqueId() : QByteArray("00000000-0000-0000-0000-000000000000")) + '\n';
}

/** Starts one that hangs for `ms`. */
bool startOtherCopy(QProcess& process, const QTemporaryDir& folder, int ms, const QString& kind = u"closed"_s)
{
    startSelf(process, { u"--copy"_s, folder.path(), QString::number(ms), kind });
    return process.waitForReadyRead(20000) && process.readAllStandardOutput().startsWith("ready");
}

} // namespace

void TestAppHub::aLockFromElsewhereStopsNobody_data()
{
    QTest::addColumn<QByteArray>("text");
    QTest::newRow("another computer") << lockText(QCoreApplication::applicationPid(), u"comms-hub"_s, u"the-old-pc"_s);
    QTest::newRow("another computer, a number that is free here") << lockText(4999999, u"comms-hub"_s, u"the-old-pc"_s);
    QTest::newRow("emptied by a full disk") << QByteArray();
    QTest::newRow("garbage") << QByteArray(3000, '\0');
}

void TestAppHub::aLockFromElsewhereStopsNobody()
{
    QFETCH(QByteArray, text);
    QTemporaryDir folder;
    QVERIFY(writeLock(lockIn(folder), text));
    SingleInstance instance(folder.path());
    QCOMPARE(instance.claim(300), SingleInstance::Role::Primary);
    QCOMPARE(QDir(folder.path()).entryList(QDir::Files), QStringList { u"instance.lock"_s });
#ifndef Q_OS_WIN
    // The same words over a lock that a living copy holds: they do not matter, and nothing starts.
    QVERIFY(writeLock(lockIn(folder), text));
    std::unique_ptr<QThread> second(QThread::create([&]()
    {
        SingleInstance other(folder.path());
        if (other.claim(300) == SingleInstance::Role::Silent) { QThread::currentThread()->setObjectName(u"silent"_s); }
    }));
    second->start();
    QVERIFY(second->wait(20000)); // Without an event loop here, so nobody answers.
    QCOMPARE(second->objectName(), u"silent"_s);
    QVERIFY(QFile::exists(lockIn(folder)));
#endif
}

void TestAppHub::severalStartsOnALeftLockFindEachOther()
{
    // As after a power cut, when the login starts the app and the session brings it back. All wait for whoever left the lock,
    // and the one that takes it first is no copy that hangs.
    using Role = SingleInstance::Role;
    constexpr int Starts = 4;
    for (int round = 0; round < 3; ++round)
    {
        QTemporaryDir folder;
        QVERIFY(writeLock(lockIn(folder), {}));
        std::array<std::atomic<int>, Starts> roles;
        for (std::atomic<int>& role : roles) { role = -1; }
        std::vector<std::unique_ptr<QThread>> starts;
        for (std::atomic<int>& role : roles)
        {
            starts.emplace_back(QThread::create([&]()
            {
                SingleInstance instance(folder.path());
                role = static_cast<int>(instance.claim(2000)); // Time enough for the first of them on a busy computer.
                if (role == static_cast<int>(Role::Primary)) { QEventLoop().exec(); } // Until quit() below.
            }));
        }
        for (const auto& start : starts) { start->start(); }
        const bool allKnow = QTest::qWaitFor([&]() { return std::ranges::none_of(roles, [](const auto& role) { return role == -1; }); }, 20000);
        for (const auto& start : starts) { start->quit(); QVERIFY(start->wait(20000)); }
        QVERIFY(allKnow);
        QList<int> found(roles.begin(), roles.end());
        std::ranges::sort(found);
        QList<int> expected(Starts, static_cast<int>(Role::Secondary));
        expected.first() = static_cast<int>(Role::Primary);
        QCOMPARE(found, expected);
    }
}

void TestAppHub::aCopyThatHangsIsNoRunningCopy()
{
    // The system accepts the connection and the message for a program that hangs.
    QTemporaryDir folder;
    QLockFile lock(lockIn(folder));
    QVERIFY(lock.tryLock(0));
    SingleInstance instance(folder.path());
    QLocalServer server;
    QVERIFY(server.listen(instance.serverName()));
    QSignalSpy moved(&instance, &SingleInstance::ownerMoved);
    QCOMPARE(instance.claim(200), SingleInstance::Role::Silent);
    QVERIFY(!instance.canEndOwner()); // It is this very process.
    QVERIFY(!instance.endOwner());

    // When it comes to itself, that is heard.
    QTRY_VERIFY(server.hasPendingConnections());
    QCOMPARE(moved.size(), 0);
    QLocalSocket* late = server.nextPendingConnection();
    late->write("ok\n");
    QTRY_VERIFY(!moved.isEmpty());

    // An older Comms Hub reads and hangs up without a word. It is running.
    std::unique_ptr<QThread> second(QThread::create([&]()
    {
        SingleInstance other(folder.path());
        if (other.claim(500) == SingleInstance::Role::Secondary) { QThread::currentThread()->setObjectName(u"secondary"_s); }
    }));
    connect(&server, &QLocalServer::newConnection, &server, [&]()
    {
        while (QLocalSocket* client = server.nextPendingConnection()) { connect(client, &QLocalSocket::readyRead, client, &QLocalSocket::abort); }
    });
    second->start();
    QTRY_VERIFY(second->isFinished());
    QCOMPARE(second->objectName(), u"secondary"_s);
}

void TestAppHub::aCopyThatHangsCanBeEnded_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("ends when asked to") << u"closed"_s;
    QTest::newRow("has to be stopped") << u"closed, stubborn"_s;
    QTest::newRow("before its first page") << u"open"_s;
}

void TestAppHub::aCopyThatHangsCanBeEnded()
{
    QFETCH(QString, kind);
    QTemporaryDir folder;
    QProcess hanging;
    QVERIFY(startOtherCopy(hanging, folder, LongMs, kind));
    const auto answer = [](const QString& label)
    {
        auto* timer = new QTimer;
        QObject::connect(timer, &QTimer::timeout, timer, [timer, label]()
        {
            if (!press(label)) { return; }
            timer->stop(); // It is deleted later, and must not answer the next question before that.
            timer->deleteLater();
        });
        timer->start(20);
    };
    SingleInstance instance(folder.path());
    answer(u"Cancel"_s);
    QCOMPARE(claimOrAsk(instance), SingleInstance::Role::Secondary);
    QCOMPARE(hanging.state(), QProcess::Running);
    answer(u"End it and start again"_s);
    QCOMPARE(claimOrAsk(instance), SingleInstance::Role::Primary);
    QVERIFY(hanging.waitForFinished(10000));
    QVERIFY(hanging.exitStatus() == QProcess::CrashExit || hanging.exitCode() == 1); // The latter on Windows.
}

void TestAppHub::endsNothingButItsOwnKind()
{
#ifdef Q_OS_WIN
    QSKIP("A lock that is held can't be written over there");
#else
    QTemporaryDir folder;
    QProcess other;
    QVERIFY(startOtherCopy(other, folder, LongMs));
    const QString program = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    const QString here = QSysInfo::machineHostName();
    SingleInstance instance(folder.path());
    QProcess foreign; // It has the number that the file names, whatever name stands beside it.
    startHelper(foreign, u"sleep"_s, { u"120"_s });
    QVERIFY(foreign.waitForStarted());
    const auto stop = qScopeGuard([&]() { foreign.kill(); foreign.waitForFinished(10000); });
    for (const QByteArray& text : { lockText(foreign.processId(), program, here), lockText(foreign.processId(), u"sleep"_s, here),
                                    lockText(other.processId(), program, u"the-old-pc"_s), lockText(-1, program, here), lockText(0, program, here), QByteArray() })
    {
        QVERIFY(writeLock(lockIn(folder), text));
        QVERIFY(!instance.canEndOwner());
        QVERIFY(!instance.endOwner());
        QVERIFY(!foreign.waitForFinished(30));
        QCOMPARE(other.state(), QProcess::Running);
    }
    QVERIFY(writeLock(lockIn(folder), lockText(other.processId(), program, here)));
    QVERIFY(instance.canEndOwner());
    QVERIFY(instance.endOwner());
    QVERIFY(other.waitForFinished(10000));
#endif
}

void TestAppHub::aSlowCopyClosesTheQuestion()
{
    QTemporaryDir folder;
    QProcess slow;
    QVERIFY(startOtherCopy(slow, folder, 5000));
    SingleInstance instance(folder.path());
    bool asked = false;
    QTimer watch;
    connect(&watch, &QTimer::timeout, &watch, [&]() { asked = asked || !openQuestions().isEmpty(); });
    watch.start(20);
    QCOMPARE(claimOrAsk(instance), SingleInstance::Role::Secondary);
    QVERIFY(asked);
    QCOMPARE(slow.state(), QProcess::Running);
    slow.kill();
    QVERIFY(slow.waitForFinished(10000));
}

/** Two of the same kind and in the same state. One of them doesn't say what it has. */
void TestAppHub::estimatesWhatIsClosed()
{
#ifdef Q_OS_LINUX
    if (::geteuid() == 0) { QSKIP("root may look into everybody"); }
    QTemporaryDir folders[2];
    QProcess copies[2];
    QVERIFY(startOtherCopy(copies[0], folders[0], LongMs, u"open"_s));
    QVERIFY(startOtherCopy(copies[1], folders[1], LongMs, u"closed"_s));
    QVERIFY(!isOpenToOthers(copies[1].processId()));
    const double known = double(processMemory(copies[0].processId()));
    const double estimated = double(processMemory(copies[1].processId()));
    QVERIFY2(estimated > known * 0.75 && estimated < known * 1.25, qPrintable(u"%1 MB, and it is %2 MB"_s.arg(estimated / 1e6).arg(known / 1e6)));
#else
    QSKIP("Linux only");
#endif
}

void TestAppHub::clickedLinksGetMoreRoom()
{
    Prompts prompts;
    int launched = 0;
    LinkOpener opener(prompts, [&](const QUrl&) { ++launched; return true; });
    QSignalSpy refused(&opener, &LinkOpener::refused);
    LinkOpener::Context clicked { u"one"_s, u"One"_s, {}, true };
    const QUrl link(u"https://example.com/"_s);
    for (int i = 0; i < 10; ++i) { QCOMPARE(opener.open(link, clicked), LinkOpener::Outcome::Opened); }
    QCOMPARE(refused.size(), 0);
    for (int i = 0; i < 5; ++i) { QCOMPARE(opener.open(link, clicked), LinkOpener::Outcome::Dropped); }
    QCOMPARE(launched, 10);
    QCOMPARE(refused.size(), 1); // Said once.
    QCOMPARE(refused.first().first().toString(), u"Too many links at once. Try again in a moment."_s);

    // The same in the app: five quick clicks are five pages in the browser.
    Fixture hub;
    for (int i = 0; i < 5; ++i) { hub.app->externalLink(*hub.page(u"one"_s), link, true); }
    QCOMPARE(hub.launched.size(), 5);
    QCOMPARE(hub.message(), QString());
    for (int i = 0; i < 6; ++i) { hub.app->externalLink(*hub.page(u"one"_s), link, true); }
    QCOMPARE(hub.launched.size(), 10);
    QCOMPARE(hub.message(), u"Too many links at once. Try again in a moment."_s);
}

void TestAppHub::opensLinksOnlyByTheRules()
{
    Prompts prompts;
    QList<QUrl> launched;
    LinkOpener opener(prompts, [&](const QUrl& url) { launched.append(url); return true; });
    QSignalSpy refused(&opener, &LinkOpener::refused);
    using Outcome = LinkOpener::Outcome;

    const LinkOpener::Context one { u"one"_s, u"One"_s, {} };
    QCOMPARE(opener.open(QUrl(u"https://example.com/"_s), one), Outcome::Opened);
    QCOMPARE(opener.open(QUrl(u"file:///etc/passwd"_s), one), Outcome::Blocked);
    QCOMPARE(opener.open(QUrl(u"javascript:alert(1)"_s), one), Outcome::Blocked);
    QCOMPARE(refused.size(), 1); // A flood of refusals is one message.

    QCOMPARE(opener.open(QUrl(u"https://example.com/2"_s), one), Outcome::Opened);
    QCOMPARE(opener.open(QUrl(u"https://example.com/3"_s), one), Outcome::Opened);
    QCOMPARE(opener.open(QUrl(u"https://example.com/4"_s), one), Outcome::Dropped);
    QCOMPARE(opener.open(QUrl(u"https://example.com/5"_s), { u"two"_s, u"Two"_s, {} }), Outcome::Opened);
    QCOMPARE(launched.size(), 4);

    // An unknown app link asks, and Cancel is the default.
    const QUrl unknown(u"someapp://join/1"_s);
    QCOMPARE(opener.open(unknown, one), Outcome::Asking);
    QCOMPARE(opener.open(unknown, one), Outcome::Dropped); // One question at a time.
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(press(u"Cancel"_s));
    QCOMPARE(launched.size(), 4);
    QCOMPARE(opener.open(unknown, one), Outcome::Asking);
    QVERIFY(press(u"Open"_s));
    QCOMPARE(launched.last(), unknown);
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::answersPromptsOnce()
{
    Prompts prompts;
    Question question;
    question.text = u"<b>Text</b>"_s;
    question.buttons = { u"No"_s, u"Yes"_s };
    QList<int> answers;
    const auto note = [&](const Answer& answer) { answers.append(answer.button); };

    // Losing its parent window is the safe answer.
    auto parent = std::make_unique<QWidget>();
    QPointer<Box> box = prompts.ask(parent.get(), question, this, note);
    QVERIFY(box);
    for (const QLabel* label : box->findChildren<QLabel*>()) { QCOMPARE(label->textFormat(), Qt::PlainText); }
    parent.reset();
    QTRY_COMPARE(answers, QList<int> { 0 });

    // A context that is gone gets no answer, and neither does anyone after discardAll().
    auto context = std::make_unique<QObject>();
    box = prompts.ask(nullptr, question, context.get(), note);
    context.reset();
    if (box) { box->reject(); }
    prompts.ask(nullptr, question, this, note);
    prompts.discardAll();
    QTRY_COMPARE(openQuestions().size(), 0);
    QCOMPARE(answers.size(), 1);
    QCOMPARE(prompts.openCount(), 0);

    // A page cannot bury the user in questions.
    answers.clear();
    for (int i = 0; i < 20; ++i) { prompts.ask(nullptr, question, this, note); }
    QCOMPARE_LE(prompts.openCount(), 6);
    QCOMPARE(answers.size(), 20 - prompts.openCount());
    prompts.discardAll();
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::promptsIgnoreHastyInput()
{
    QWidget window;
    window.resize(600, 400);
    window.show();
    Prompts prompts;
    int answers = 0;
    Answer last;
    Question question;
    question.text = u"Allow?"_s;
    question.buttons = { u"Not now"_s, u"Allow"_s };
    question.checkbox = u"Always"_s;
    const QPointer<Box> box = prompts.ask(&window, question, nullptr, [&](const Answer& given) { ++answers; last = given; });
    QVERIFY(bringToFront(box));
    QCOMPARE(box->defaultButton(), box->buttons().first());
    QAbstractButton* allow = box->buttons().last();
    QCOMPARE(allow->text(), u"Allow"_s);

    // The second click of a double-click, and somebody typing, right after it has appeared.
    const auto poke = [&]()
    {
        QTest::mouseClick(allow, Qt::LeftButton);
        QTest::mouseDClick(allow, Qt::LeftButton);
        QTest::mouseClick(box->checkBox(), Qt::LeftButton);
        allow->setFocus();
        QTest::keyClick(allow, Qt::Key_Space);
        QTest::keyClick(box, Qt::Key_Return);
        QTest::keyClick(box, Qt::Key_Escape);
    };
    poke();
    Fixture::settle();
    QCOMPARE(answers, 0);
    QVERIFY(box && box->isVisible());
    QVERIFY(!box->checkBox()->isChecked());

    // A page that has somebody click fast, in a game for instance, and asks in the middle of it.
    for (int i = 0; i < 8; ++i)
    {
        QTest::qWait(120);
        QVERIFY(box && box->isVisible());
        QTest::mouseClick(allow, Qt::LeftButton);
    }
    Fixture::settle();
    QCOMPARE(answers, 0);

    // And when it comes to the front again.
    QTest::qWait(800);
    QWidget other;
    other.show();
    QVERIFY(bringToFront(&other));
    QVERIFY(bringToFront(box));
    poke();
    Fixture::settle();
    QCOMPARE(answers, 0);

    QTest::qWait(800);
    QTest::mouseClick(allow, Qt::LeftButton);
    QCOMPARE(answers, 1);
    QCOMPARE(last.button, 1);
    QTRY_VERIFY(!box);
}

/** The program is busy while a question comes, and gets round to a click long after it was made. */
void TestAppHub::aClickThatHadToWaitIsNotOlder()
{
    QWidget window;
    window.resize(600, 400);
    window.show();
    Prompts prompts;
    int answers = 0;
    Question question;
    question.text = u"Allow?"_s;
    question.buttons = { u"Not now"_s, u"Allow"_s };
    const QPointer<Box> box = prompts.ask(&window, question, nullptr, [&](const Answer&) { ++answers; });
    QVERIFY(bringToFront(box));
    QElapsedTimer clock;                                    // The desktop's.
    clock.start();
    const int before = QTest::lastMouseTimestamp + 100000;
    const auto stamp = [&] { return before + int(clock.elapsed()); };
    const auto pass = [&](QEvent::Type type, int when)
    {
        const QPoint at = box->buttons().last()->mapTo(box.data(), box->buttons().last()->rect().center());
        const bool down = type == QEvent::MouseButtonPress;
        qt_handleMouseEvent(box->windowHandle(), at, box->mapToGlobal(at), down ? Qt::LeftButton : Qt::NoButton, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type, {}, when);
    };
    const auto click = [&](int when) { for (const auto type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) { if (box) { pass(type, when); } } };
    const auto restore = qScopeGuard([&] { QTest::lastMouseTimestamp = stamp() + 1000; });

    pass(QEvent::MouseMove, stamp());                       // One that comes at once.
    const int made = stamp() + 200;
    QThread::msleep(1500);
    click(made);
    Fixture::settle();
    QCOMPARE(answers, 0);
    QVERIFY(box && box->isVisible());

    // Half a second later it has been read.
    QTest::qWait(800);
    pass(QEvent::MouseMove, stamp());
    click(stamp());
    QCOMPARE(answers, 1);
    QTRY_VERIFY(!box);
}

/** Somebody clicks fast on a button, and a question comes to lie under the pointer. ClickRow keeps the rest of the row from it. */
void TestAppHub::clicksThatNobodyGetsAreStillClicks()
{
    const int interval = QApplication::doubleClickInterval();
    QApplication::setDoubleClickInterval(3000);             // On a busy computer the row goes on as well.
    QWidget window;
    window.resize(600, 400);
    QPushButton worked(&window);
    worked.resize(window.size());
    window.show();
    QVERIFY(bringToFront(&window));
    QElapsedTimer clock;                                    // The desktop's.
    clock.start();
    const int before = QTest::lastMouseTimestamp + 100000;
    const auto stamp = [&] { return before + int(clock.elapsed()); };
    const auto click = [&](QWidget& on, QPoint place)
    {
        const QPointer<QWindow> handle = on.windowHandle();
        const QPoint at = on.mapFromGlobal(place);
        qt_handleMouseEvent(handle, at, place, Qt::NoButton, Qt::NoButton, QEvent::MouseMove, {}, stamp());
        qt_handleMouseEvent(handle, at, place, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress, {}, stamp());
        if (handle) { qt_handleMouseEvent(handle, at, place, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease, {}, stamp()); }
    };
    const auto restore = qScopeGuard([&]
    {
        QTest::lastMouseTimestamp = stamp() + 1000;
        QApplication::setDoubleClickInterval(interval);
    });

    const QPoint place = window.mapToGlobal(QPoint(300, 60));
    click(window, place);
    Prompts prompts;
    int answers = 0;
    Question question;
    question.text = u"Allow?"_s;
    question.buttons = { u"Not now"_s, u"Allow"_s };
    question.fromPage = true;
    const QPointer<Box> box = prompts.ask(&window, question, nullptr, [&](const Answer&) { ++answers; });
    QVERIFY(bringToFront(box));
    box->move(place - QPoint(20, 40));                      // On its ground, not on a button, with a frame around it or not.
    QTRY_VERIFY(box->geometry().contains(place));
    QVERIFY(!qobject_cast<QAbstractButton*>(box->childAt(box->mapFromGlobal(place))));
    for (int i = 0; i < 9; ++i)
    {
        QTest::qWait(120);
        click(*box, place);
    }
    QCOMPARE(ClickRow::current(), 10);

    // It has been there for long enough, but not in peace. Now the pointer goes on.
    const auto allow = [&] { return box->mapToGlobal(box->buttons().last()->mapTo(box.data(), box->buttons().last()->rect().center())); };
    click(*box, allow());
    Fixture::settle();
    QCOMPARE(answers, 0);
    QVERIFY(box && box->isVisible());
    QTest::qWait(800);
    click(*box, allow());
    QCOMPARE(answers, 1);
    QTRY_VERIFY(!box);
}

void TestAppHub::nothingMovesWhereTheDesktopSaysSo()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    SettingsPortal portal;
    QVERIFY(portal.registered);
    portal.values = { { u"enable-animations"_s, true }, { u"reduced-motion"_s, 1u } };
    motion::setReduced(false);
    if (motion::reduced()) { QSKIP("this desktop reduces motion"); }
    const DesktopMotion desktop;
    QTRY_VERIFY(motion::reduced());
    const auto change = [&](const QString& group, const QString& key, const QVariant& value) { emit portal.SettingChanged(group, key, QDBusVariant(value)); };
    change(u"org.freedesktop.appearance"_s, u"reduced-motion"_s, 0u);
    QTRY_VERIFY(!motion::reduced());
    change(u"org.gnome.desktop.interface"_s, u"enable-animations"_s, false);
    QTRY_VERIFY(motion::reduced());
    change(u"org.gnome.desktop.interface"_s, u"enable-animations"_s, true);
    QTRY_VERIFY(!motion::reduced());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::notifiesOverDBus()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(true);
    QVERIFY(server.registered);
    Notifier notifier(nullptr);
    int clicks = 0;
    int closes = 0;
    const auto toast = [&](const QString& tag, const QString& body)
    {
        return Toast { u"one"_s, tag, u"One"_s, body, false, [&]() { ++clicks; }, [&]() { ++closes; } };
    };
    notifier.show(toast(u"chat"_s, u"<img src=x>"_s));
    QTRY_COMPARE(server.bodies.size(), 1);
    QCOMPARE(server.bodies.first(), u"&lt;img src=x&gt;"_s);
    QTRY_COMPARE(notifier.trackedCount(), 1);

    // The same tag replaces, a click is delivered once, and an unknown id is nobody's.
    notifier.show(toast(u"chat"_s, u"second"_s));
    QTRY_COMPARE(server.bodies.size(), 2);
    QCOMPARE(server.replaced.last(), server.lastId);
    QCOMPARE(notifier.trackedCount(), 1);
    emit server.ActionInvoked(server.lastId + 7, u"default"_s);
    emit server.ActionInvoked(server.lastId, u"default"_s);
    emit server.ActionInvoked(server.lastId, u"default"_s);
    QTRY_COMPARE(clicks, 1);
    QCOMPARE(notifier.trackedCount(), 0);

    notifier.show(toast({}, u"third"_s));
    QTRY_COMPARE(notifier.trackedCount(), 1);
    emit server.NotificationClosed(server.lastId, 2);
    QTRY_COMPARE(closes, 1);
    QCOMPARE(notifier.trackedCount(), 0);

    notifier.show(toast({}, u"fourth"_s));
    QTRY_COMPARE(notifier.trackedCount(), 1);
    notifier.forget(u"one"_s);
    QCOMPARE(notifier.trackedCount(), 0);
    QTRY_VERIFY(server.withdrawn.contains(server.lastId));
    QCOMPARE(clicks, 1);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::notifierStaysBounded()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Notifier notifier(nullptr);
    for (int i = 0; i < 100; ++i) { notifier.show({ u"one"_s, {}, u"One"_s, u"waiting"_s, false, {}, {} }); }
    QCOMPARE_LE(notifier.trackedCount(), 20);
    QTRY_VERIFY(!server.bodies.isEmpty());
    for (int i = 0; i < 80; ++i)
    {
        const qsizetype before = server.bodies.size();
        notifier.show({ u"one"_s, {}, u"One"_s, u"a < b"_s, false, {}, {} });
        QTRY_VERIFY(server.bodies.size() > before);
    }
    QCOMPARE(server.bodies.last(), u"a < b"_s); // This server does not read markup.
    QTRY_COMPARE(notifier.trackedCount(), 50);
#else
    QSKIP("built without D-Bus");
#endif
}

// ------------------------------------------------------------------------------------------------------------- the app

void TestAppHub::loadsTheSelectedApp()
{
    Fixture hub;
    QVERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.page(u"one"_s)->loads, QList<QUrl> { OneHome });
    QVERIFY(!hub.page(u"two"_s));
    QVERIFY(hub.app->mainWindow()->isAncestorOf(hub.page(u"one"_s)->widget()));

    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    QTRY_VERIFY(hub.app->mainWindow()->isAncestorOf(hub.page(u"two"_s)->widget()));
    QVERIFY(!hub.app->mainWindow()->isAncestorOf(hub.page(u"one"_s)->widget()) || !hub.page(u"one"_s)->widget()->isVisible());
}

void TestAppHub::closingWithoutTrayQuits()
{
    Fixture hub([](HubConfig& config) { config.settings.closeToTray = true; });
    hub.app->mainWindow()->close();
    QTRY_COMPARE(hub.quits, 1); // Hiding it would leave a program nobody can reach.
}

void TestAppHub::hiddenStartWithoutTrayStaysReachable()
{
    if (QGuiApplication::platformName() != "offscreen"_L1) { QSKIP("this desktop may have a tray"); }
    Fixture hub({}, true, true);
#ifndef Q_OS_WIN // Windows says at once that there is none. A Linux desktop may still be starting its tray.
    QVERIFY(!hub.app->mainWindow()->isVisible());
#endif
    // No tray shows up, so the window goes to the taskbar instead of nowhere.
    QTRY_VERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(hub.app->mainWindow()->isMinimized());
    hub.app->reveal();
    QVERIFY(!hub.app->mainWindow()->isMinimized());
    hub.app->mainWindow()->close();
    QTRY_COMPARE(hub.quits, 1);
}

void TestAppHub::hiddenStartKnowsAtOnceThatThereIsNoTray()
{
    if (QGuiApplication::platformName() != "offscreen"_L1) { QSKIP("this desktop may have a tray"); }
    // No waiting, as without a session bus: the answer is there before start() is over.
    Fixture hub({}, true, true, [](HubOptions& options) { options.trayWaitMs = 0; });
    QVERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(hub.app->mainWindow()->isMinimized());
}

void TestAppHub::aTrayThatGoesAwayBringsTheWindowBack()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    QProcess tray;
    startSelf(tray, { u"--tray"_s });
    QVERIFY(tray.waitForReadyRead(10000));
    Fixture hub({}, true, true, [](HubOptions& options) { options.trayGuardMs = 200; });
    QTest::qWait(600);
    QVERIFY(!hub.app->mainWindow()->isVisible()); // The tray was there before the start.
    tray.kill();
    QVERIFY(tray.waitForFinished(5000));
    QTRY_VERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(hub.app->mainWindow()->isMinimized());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::aTrayThatReturnsTakesOnlyItsOwnWindowBack()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    // As GNOME does it with every locked screen.
    QProcess tray;
    const auto appears = [&tray]() { startSelf(tray, { u"--tray"_s }); return tray.waitForReadyRead(10000); };
    const auto goes = [&tray]() { tray.kill(); return tray.waitForFinished(5000); };
    QVERIFY(appears());
    Fixture hub([](HubConfig& config) { config.settings.closeToTray = true; }, true, true, [](HubOptions& options) { options.trayGuardMs = 200; });
    const MainWindow* window = hub.app->mainWindow();
    for (int round = 0; round < 2; ++round) // Watched again afterwards.
    {
        QVERIFY(!window->isVisible());
        QVERIFY(goes());
        QTRY_VERIFY(window->isVisible() && window->isMinimized());
        QTest::qWait(500);
        QVERIFY(window->isVisible());
        QVERIFY(appears());
        QTRY_VERIFY(!window->isVisible());
    }
    // It comes back as a window, not into the taskbar.
    hub.app->reveal();
    QTest::qWait(500);
    QVERIFY(window->isVisible() && !window->isMinimized());
    hub.app->mainWindow()->close(); // Into the tray again.
    QTRY_VERIFY(!window->isVisible());

    // Opened in between, it stays, also minimised again by hand.
    QVERIFY(goes());
    QTRY_VERIFY(window->isVisible() && window->isMinimized());
    hub.app->reveal();
    QTRY_VERIFY(!window->isMinimized());
    hub.app->mainWindow()->showMinimized();
    QTRY_VERIFY(window->isMinimized());
    QVERIFY(appears());
    QTest::qWait(600);
    QVERIFY(window->isVisible());

    // Nobody touches a window that is open.
    hub.app->reveal();
    QTRY_VERIFY(!window->isMinimized());
    QTest::qWait(300);
    QVERIFY(goes());
    QTest::qWait(500);
    QVERIFY(window->isVisible() && !window->isMinimized());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::aLateTrayIsUsed()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    Fixture hub([](HubConfig& config) { config.settings.closeToTray = true; }, true, true);
    QTRY_VERIFY(hub.app->mainWindow()->isMinimized() && hub.app->mainWindow()->isVisible()); // Waited, and gave up.
    hub.app->reveal();
    QProcess tray;
    startSelf(tray, { u"--tray"_s });
    QVERIFY(tray.waitForReadyRead(10000));
    QTest::qWait(300);
    hub.app->mainWindow()->close();
    QTRY_VERIFY(!hub.app->mainWindow()->isVisible());
    QCOMPARE(hub.quits, 0);
    tray.kill();
    QVERIFY(tray.waitForFinished(5000));
#else
    QSKIP("built without D-Bus");
#endif
}

/** Until the passphrase is typed there is nothing to open, and no dock. */
void TestAppHub::aLockedTrayOnlyUnlocks()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    QProcess host;
    startSelf(host, { u"--tray"_s });
    QVERIFY(host.waitForReadyRead(10000));
    Tray tray;
    tray.setLocked();
    QSignalSpy ready(&tray, &Tray::ready);
    QSignalSpy open(&tray, &Tray::openRequested);
    QSignalSpy quit(&tray, &Tray::quitRequested);
    tray.start(5000);
    QTRY_COMPARE(ready.size(), 1);
    QVERIFY(ready.at(0).at(0).toBool());
    QStringList names;
    for (QWidget* window : QApplication::topLevelWidgets())
    {
        const auto* menu = qobject_cast<QMenu*>(window);
        if (!menu) { continue; }
        for (QAction* action : menu->actions())
        {
            if (action->isSeparator()) { continue; }
            names.append(action->text());
            action->trigger();
        }
    }
    QCOMPARE(names, (QStringList { u"Unlock Comms Hub…"_s, u"Quit Comms Hub"_s }));
    QCOMPARE(open.size(), 1);
    QCOMPARE(quit.size(), 1);
    host.kill();
    QVERIFY(host.waitForFinished(5000));
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::theTitleBarIsOnTheScreen_data()
{
    QTest::addColumn<bool>("system");
    QTest::newRow("the system's") << true;
    QTest::newRow("our own") << false;
}

void TestAppHub::theTitleBarIsOnTheScreen()
{
    QFETCH(bool, system);
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs a window manager"); }
    const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
    // What a version that did not know about title bars has saved.
    Fixture hub([&](HubConfig& config)
    {
        config.mainWindow = WindowPlacement { area, false };
        config.settings.systemTitleBar = system;
    });
    const auto check = [&](const MainWindow& window)
    {
        QTest::qWait(700); // The window manager has framed it, and its place is saved.
        if (system && window.frameGeometry() == window.geometry()) { QSKIP("needs a window manager"); }
        if (!system) { QCOMPARE(window.frameGeometry(), window.geometry()); } // Nobody else frames it.
        QVERIFY(window.frameGeometry().top() >= area.top());
        QVERIFY(area.contains(window.geometry()));
    };
    check(*hub.app->mainWindow());
    if (QTest::currentTestFailed()) { return; }
    const QRect first = hub.app->mainWindow()->geometry();
    if (!system) { QCOMPARE(first, area); }
    QCOMPARE(hub.app->config().config().mainWindow->bounds, area); // Only the user gives it another one.
    hub.app.reset();

    HubOptions options;
    options.dataFolder = hub.folder.path();
    options.desktopIntegration = false;
    HubApp again(std::move(options), std::make_unique<FakeEngine>(hub.log));
    again.start();
    check(*again.mainWindow());
    QCOMPARE(again.mainWindow()->geometry(), first); // It does not wander.
}

void TestAppHub::aPlaceOnAMissingScreenIsNotForgotten()
{
    const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
    if (area.width() < 1000) { QSKIP("needs a larger screen"); }
    const WindowPlacement saved { QRect(5000, 100, 900, 600), false };
    Fixture hub([&](HubConfig& config) { config.mainWindow = saved; });
    QTest::qWait(700);
    QVERIFY(area.contains(hub.app->mainWindow()->geometry()));
    QCOMPARE(hub.app->mainWindow()->size(), saved.bounds.size());
    hub.app->saveNow();
    QCOMPARE(hub.app->config().config().mainWindow, std::optional(saved));
    hub.app.reset();

    ConfigStore store(hub.folder.path(), {});
    store.load();
    QCOMPARE(store.config().mainWindow, std::optional(saved));
}

void TestAppHub::startsMaximisedAndCanBeRestored()
{
    const QRect area = QGuiApplication::primaryScreen()->availableGeometry();
    if (area.width() < 1200) { QSKIP("needs a larger screen"); }
    const WindowPlacement saved { QRect(100, 80, 1000, 640), true };
    Fixture hub([&](HubConfig& config) { config.mainWindow = saved; });
    MainWindow* const window = hub.app->mainWindow();
    QTRY_VERIFY(window->isMaximized() && window->width() > saved.bounds.width());
    QTest::qWait(700);
    QCOMPARE(hub.app->config().config().mainWindow, std::optional(saved));
    const auto press = [window](const QString& name)
    {
        for (QAbstractButton* button : window->findChildren<QAbstractButton*>())
        {
            if (button->accessibleName() == name) { button->click(); return true; }
        }
        return false;
    };
    QVERIFY(press(u"Restore"_s));
    QTRY_COMPARE(window->geometry(), saved.bounds);
    QTRY_VERIFY(!hub.app->config().config().mainWindow->maximized);
    QVERIFY(press(u"Maximise"_s));
    QTRY_VERIFY(window->isMaximized() && window->width() > saved.bounds.width());
    QTRY_COMPARE(hub.app->config().config().mainWindow, std::optional(saved));
}

void TestAppHub::aMoveJustBeforeTheEndIsSaved()
{
    Fixture hub([](HubConfig& config) { config.mainWindow = WindowPlacement { QRect(100, 80, 900, 600), false }; });
    QTest::qWait(700);
    hub.app->mainWindow()->setGeometry(160, 120, 920, 610);
    QTRY_COMPARE(hub.app->mainWindow()->windowHandle()->geometry(), QRect(160, 120, 920, 610));
    hub.app->saveNow();
    QCOMPARE(hub.app->config().config().mainWindow, std::optional(WindowPlacement { QRect(160, 120, 920, 610), false }));
}

void TestAppHub::signInsAreWrittenBeforeTheEnd()
{
    Fixture hub;
    QCOMPARE(hub.log.writes, 0);
    hub.app->saveNow();
    QCOMPARE(hub.log.writes, 1);

    // The session ends: the program waits for the answer, but not for one that never comes.
    hub.log.holdsWrites = true;
    bool isAnswered = false;
    QTimer::singleShot(100, hub.app.get(), [&]() { isAnswered = true; hub.log.answerWrite(); });
    hub.app->saveNow();
    QVERIFY(isAnswered);
    QElapsedTimer waited;
    waited.start();
    hub.app->saveNow();
    QVERIFY(waited.elapsed() >= 900 && waited.elapsed() < 3000);
    hub.log.answerWrite(); // Too late, and harmless.
    QCOMPARE(hub.log.writes, 3);

    // Quitting does not hold the windows up.
    hub.app->quit();
    QTRY_COMPARE(hub.log.writes, 4);
    QCOMPARE(hub.quits, 0);
    hub.log.answerWrite();
    QCOMPARE(hub.quits, 1);
}

void TestAppHub::whatWasKeptOfASessionGoesWithTheAddressAndTheApp()
{
    Fixture hub;
    ServiceDraft draft;
    draft.id = u"one"_s;
    draft.name = u"Uno"_s;
    draft.address = u"https://one.example.com/"_s;
    draft.enabled = true;
    QCOMPARE(hub.app->saveService(draft), QString());
    hub.app->setServiceEnabled(u"two"_s, false);
    QTRY_VERIFY(!hub.page(u"two"_s));
    QCOMPARE(hub.log.forgotten, QStringList());
    draft.address = u"https://one.example.com/inbox"_s;     // The same site.
    QCOMPARE(hub.app->saveService(draft), QString());
    QTRY_COMPARE(hub.app->snapshot().find(u"one"_s)->service.url, QUrl(draft.address));
    QCOMPARE(hub.log.forgotten, QStringList());
    draft.address = u"https://uno.example.com/"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    QTRY_COMPARE(hub.log.forgotten, QStringList { u"one"_s });
    hub.app->removeService(u"two"_s, false); // Its data stay.
    QTRY_COMPARE(hub.log.forgotten, (QStringList { u"one"_s, u"two"_s }));
    QCOMPARE(hub.log.deleted, QStringList());
}

void TestAppHub::noWindowStaysBehindAScreenThatGoes()
{
    const screens::Screen desk { u"desk"_s, { 0, 0, 1920, 1080 } };
    const bool canUnplug = screens::set({ desk, { u"side"_s, { 1920, 0, 1920, 1080 } } });
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QVERIFY(homeOf(hub.app->mainWindow()));
    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    QVERIFY(homeOf(popup->widget()->window()));
    // Over a window, and on its own: nobody knows how long a question stays up.
    hub.ask(u"one"_s, QUrl(u"https://meet.example.org/"_s), Permission::Camera);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(homeOf(openQuestions().first()));
    QVERIFY(press(u"Not now"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
    hub.app->mainWindow()->hide();
    hub.app->externalLink(*hub.page(u"one"_s), QUrl(u"zoommtg://zoom.us/join"_s), true);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(!openQuestions().first()->parentWidget());
    QPointer<Box> box = openQuestions().first();
    QVERIFY(homeOf(box));
    if (canUnplug)
    {
        box->move(2500, 300);
        QTest::qWait(700);
        screens::set({ desk });
        QTRY_VERIFY(desk.area.contains(box->windowHandle()->geometry()));
    }
    QVERIFY(press(u"Cancel"_s));
    QTRY_VERIFY(!box);
}

/** As the engine for Windows shows it: a window of its own that nobody has told this program about. */
void TestAppHub::aPageInFullScreenFollowsItsScreen()
{
    const screens::Screen desk { u"desk"_s, { 0, 0, 1920, 1080 } };
    if (!screens::set({ desk })) { QSKIP("needs screens that change"); }
    Fixture hub;
    QWidget film(nullptr, Qt::Window | Qt::FramelessWindowHint);
    film.setGeometry(desk.area);
    film.showFullScreen();
    QTest::qWait(700);
    for (const QSize& mode : { QSize(640, 480), QSize(1920, 1080) })
    {
        screens::ordinary(*film.windowHandle(), { 0, 0, 640, 432 });
        screens::set({ { desk.name, { QPoint(0, 0), mode } } });
        QTRY_COMPARE_WITH_TIMEOUT(film.windowHandle()->geometry(), QRect(QPoint(0, 0), mode), 300);
        QTest::qWait(2300);                                 // The screens are at rest, and then the window.
        QCOMPARE(film.windowHandle()->geometry(), QRect(QPoint(0, 0), mode));
    }
}

void TestAppHub::comesToTheDesktopInUse()
{
#ifdef Q_OS_WIN
    QSKIP("Windows goes to the desktop of the window itself");
#else
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    Fixture hub;
    MainWindow* const window = hub.app->mainWindow();
    QTRY_VERIFY(window->windowHandle()->isExposed());
    QTest::qWait(700);
    const QRect place = window->geometry();
    if (!screens::goToDesktop(1)) { QSKIP("needs a window manager"); }
    if (!QTest::qWaitFor([&]() { return !window->windowHandle()->isExposed(); }, 2000)) { QSKIP("needs a window manager with several desktops"); }
    QVERIFY(window->isVisible());
    QTRY_VERIFY(!window->isActiveWindow());                 // Qt waits a moment for the next window with the keyboard.
    hub.app->reveal();
    QTRY_VERIFY(window->windowHandle()->isExposed());
    QTRY_VERIFY(window->isActiveWindow());
    QTRY_COMPARE(window->geometry(), place);
    screens::goToDesktop(0);
    QTRY_VERIFY(!window->windowHandle()->isExposed());      // It is on that desktop only.
#endif
}

void TestAppHub::theEndOfTheSessionEndsTheApp_data()
{
    QTest::addColumn<bool>("dock");
    QTest::newRow("window") << false;
    QTest::newRow("dock") << true;
}

void TestAppHub::theEndOfTheSessionEndsTheApp()
{
    QFETCH(bool, dock);
    QPointer<FakeDockStage> stage;
    Fixture hub([&](HubConfig& config)
    {
        config.settings.windowMode = dock ? WindowMode::Dock : WindowMode::Full;
        config.settings.closeToTray = true;
    }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    QCOMPARE(!stage.isNull(), dock);
    // What Qt makes of the session manager's last word. Every window may refuse a close; this must not depend on them.
    // Nobody is there to answer either, whatever is lost.
    hub.page(u"one"_s)->guest = { true, true, 1, true };
    QEvent quit(QEvent::Quit);
    QCoreApplication::sendEvent(qApp, &quit);
    QCOMPARE(hub.quits, 1);
    QCOMPARE(openQuestions().size(), 0);
}

void TestAppHub::followsTheLoginItem()
{
#ifdef Q_OS_WIN
    QSKIP("would change this user's registry");
#else
    using Item = autostart::Item;
    const auto start = [](bool wanted, bool standard = true)
    {
        Fixture hub([&](HubConfig& config) { config.settings.launchAtLogin = wanted; }, false, false,
                    [&](HubOptions& options) { options.standardProfile = standard; });
        return hub.app->config().config().settings.launchAtLogin;
    };
    QCOMPARE(autostart::item(), Item::None);
    QCOMPARE(start(true), false); // Someone removed the item. The switch must not claim otherwise.
    QCOMPARE(autostart::item(), Item::None);

    QCOMPARE(autostart::setEnabled(true, u"/opt/gone/bin/comms-hub"_s), QString());
    QCOMPARE(start(true, false), true); // A test profile has no login item and touches none.
    QCOMPARE(autostart::item(), Item::Foreign);
    QCOMPARE(start(false), false);      // Not ours to repair.
    QCOMPARE(autostart::item(), Item::Foreign);
    QCOMPARE(start(true), true);        // This program replaced the one it names.
    QCOMPARE(autostart::item(), Item::On);
    QCOMPARE(start(false), true);       // Switched on again in the desktop's settings.
    QCOMPARE(autostart::setEnabled(false), QString());
#endif
}

/** Words stand for a page until there is something of it to look at: an engine shows a white area until then. */
void TestAppHub::waitsForTheFirstDocument()
{
    Fixture hub;
    MainWindow* window = hub.app->mainWindow();
    const auto says = [&] { for (const Label* label : window->findChildren<Label*>()) { if (label->isVisible() && label->text().contains(u"ing "_s)) { return label->text(); } } return QString(); };
    Page* one = hub.page(u"one"_s);
    QVERIFY(window->isAncestorOf(one->widget())); // At its size already, but not shown.
    QVERIFY(!one->widget()->isVisible());
    QCOMPARE(says(), u"Opening one"_s);
    one->reportLoading(true);
    QVERIFY(!one->widget()->isVisible());
    one->reportCommit(one->url());
    QVERIFY(one->widget()->isVisible());
    QCOMPARE(says(), QString());

    // A page that is replaced by another stays in sight.
    one->reportLoading(true);
    QVERIFY(one->widget()->isVisible());
    one->reportCommit(one->url());

    // An address that only starts a download: no document, no error. An error comes after the end of loading.
    hub.app->selectService(u"two"_s);
    Page* two = hub.page(u"two"_s);
    two->reportLoading(true);
    two->reportLoading(false);
    QVERIFY(!two->widget()->isVisible());
    QTRY_VERIFY(two->widget()->isVisible());
    hub.app->selectService(u"three"_s);
    Page* three = hub.page(u"three"_s);
    three->reportLoading(true);
    three->reportLoading(false);
    three->reportFailure(LoadFailure::Other, u"net::ERR_FAILED"_s);
    hub.settle();
    QVERIFY(!three->widget()->isVisible());
    hub.app->selectService(u"one"_s);
    QVERIFY(one->widget()->isVisible());

    // The next one was asleep, not new.
    hub.app->sleepService(u"two"_s);
    QTRY_VERIFY(!hub.page(u"two"_s));
    hub.app->selectService(u"two"_s);
    QTRY_COMPARE(says(), u"Waking two"_s);
}

void TestAppHub::anArrivingPageTakesTheFocusOnlyFromWhereItWas()
{
    Fixture hub;
    MainWindow* window = hub.app->mainWindow();
    if (!QTest::qWaitForWindowActive(window, 2000)) { QSKIP("needs an active window"); }
    for (const QString& id : { u"one"_s, u"two"_s, u"three"_s })
    {
        hub.app->selectService(id);
        Page* page = hub.page(id);
        page->widget()->setFocusPolicy(Qt::StrongFocus);
        const bool stays = id == u"two"_s;
        auto* home = window->findChild<QAbstractButton*>();
        for (QAbstractButton* button : window->findChildren<QAbstractButton*>()) { if (button->accessibleName() == u"Home"_s) { home = button; } }
        if (stays) { home->setFocus(Qt::TabFocusReason); }
        page->reportCommit(page->url());
        QVERIFY(page->widget()->isVisible());
        QCOMPARE(page->focuses, stays ? 0 : 1);
        QCOMPARE(home->hasFocus(), stays);
    }
}

void TestAppHub::anAppThatFallsAsleepLeavesTheKeyboard_data()
{
    QTest::addColumn<QString>("theme");
    QTest::newRow("soft") << u"soft"_s;
    QTest::newRow("type") << u"type"_s;
}

void TestAppHub::anAppThatFallsAsleepLeavesTheKeyboard()
{
    QFETCH(const QString, theme);
    Fixture hub([&](HubConfig& config) { config.settings.theme = theme; config.settings.sidebarCollapsed = false; });
    MainWindow* window = hub.app->mainWindow();
    if (!QTest::qWaitForWindowActive(window, 2000)) { QSKIP("needs an active window"); }
    for (const QString& id : { u"one"_s, u"two"_s, u"three"_s })
    {
        hub.app->selectService(id);
        Page* page = hub.page(id);
        page->widget()->setFocusPolicy(Qt::StrongFocus);
        page->reportCommit(page->url());
        QVERIFY(page->widget()->isVisible());
    }
    hub.settle();                                           // The window has heard of the last change.
    Page* front = hub.page(u"three"_s);
    QTRY_VERIFY(front->widget()->hasFocus());
    const int focuses = front->focuses;

    // Somebody types into the search field when an app's time is up.
    window->openFind();
    const QPointer<QLineEdit> field = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    QVERIFY(field);
    QVERIFY(hub.app->services().sleep(u"one"_s));
    QTRY_VERIFY(!hub.page(u"one"_s));
    hub.settle();
    QVERIFY(field && field->hasFocus());
    QTest::keyClick(field, Qt::Key_Escape);

    // And puts one to sleep in the panel by hand: the keyboard goes on from there.
    QAbstractButton* sleep = nullptr;
    const auto find = [&]
    {
        for (QAbstractButton* button : window->findChildren<QAbstractButton*>())
        {
            if (button->isVisible() && button->accessibleName() == u"Put two to sleep"_s) { sleep = button; }
        }
        return sleep != nullptr;
    };
    QTRY_VERIFY(find());
    sleep->setFocus(Qt::TabFocusReason);
    const int before = front->focuses;
    QTest::keyClick(sleep, Qt::Key_Space);
    QTRY_VERIFY(!hub.page(u"two"_s));
    hub.settle();
    QCOMPARE(front->focuses, before);
    QVERIFY(!front->widget()->hasFocus());
    QVERIFY(QApplication::focusWidget());
    QVERIFY(before - focuses <= 1);                         // Closing the search gives the page its focus back.
}

/** In a very narrow window the open settings are in the place of the page. */
void TestAppHub::aPageBehindTheSettingsWaits()
{
    Fixture hub;
    MainWindow* window = hub.app->mainWindow();
    if (!QTest::qWaitForWindowActive(window, 2000)) { QSKIP("needs an active window"); }
    for (const QString& id : { u"one"_s, u"two"_s })
    {
        hub.app->selectService(id);
        Page* page = hub.page(id);
        page->widget()->setFocusPolicy(Qt::StrongFocus);
        page->reportCommit(page->url());
        QTRY_VERIFY(page->widget()->hasFocus());
    }
    window->resize(window->minimumSize());
    window->toggleSidebar();
    QTRY_VERIFY(window->isPageCovered() && !hub.page(u"two"_s)->widget()->hasFocus());

    // The open app is hidden in the settings. The next one is there then, and must not get what is typed.
    Page* one = hub.page(u"one"_s);
    const int focuses = one->focuses;
    hub.app->setServiceEnabled(u"two"_s, false);
    QTRY_VERIFY(hub.app->config().config().settings.activeServiceId == "one"_L1 && one->widget()->isVisible());
    hub.settle();
    QCOMPARE(one->focuses, focuses);
    QVERIFY(!one->widget()->hasFocus());
    QVERIFY(window->isPageCovered());

    // A key that is meant for it brings it back, and with it the keyboard.
    QTest::keyClick(window, Qt::Key_Left, Qt::AltModifier);
    QTRY_COMPARE(one->backs, 1);
    QVERIFY(!window->isPageCovered());
    QTRY_VERIFY(one->widget()->hasFocus());

    // And so does an app that has just been added.
    window->toggleSidebar();
    QTRY_VERIFY(window->isPageCovered());
    ServiceDraft draft;
    draft.name = u"four"_s;
    draft.address = u"https://four.example.com/"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    QVERIFY(!window->isPageCovered());
}

void TestAppHub::popupsAreWholeOnEveryScreen()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    const auto run = [](const QString& program, const QStringList& arguments)
    {
        QProcess process;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"QT_SCREEN_SCALE_FACTORS"_s, u"1;1.5"_s);
        process.setProcessEnvironment(environment);
        startHelper(process, program, arguments);
        return process.waitForFinished(30000) && process.exitCode() == 0 ? process.readAllStandardOutput().trimmed() : QByteArray();
    };
    const QSize all = QGuiApplication::primaryScreen()->virtualSize();
    const int half = all.width() / 2;
    const QString size = u"%1/250x%2/280"_s.arg(half).arg(all.height());
    const auto restore = qScopeGuard([&] { for (const QString& name : { u"hub-left"_s, u"hub-right"_s }) { run(u"xrandr"_s, { u"--delmonitor"_s, name }); } });
    run(u"xrandr"_s, { u"--setmonitor"_s, u"hub-left"_s, size + u"+0+0"_s, u"screen"_s, u"--setmonitor"_s, u"hub-right"_s, size + u"+%1+0"_s.arg(half), u"none"_s });
    if (!run(u"xrandr"_s, { u"--listmonitors"_s }).contains("hub-right")) { QSKIP("needs the xrandr program and a server that can split its screen"); }
    QCOMPARE(run(QCoreApplication::applicationFilePath(), { u"--popups"_s }), QByteArray("done"));
}

void TestAppHub::thePagesHearOfLightAndDarkFirst()
{
    // They take longer than the windows, and one after the other can be seen.
    Settings settings;
    settings.appearance = Appearance::Light;
    ThemeHost& host = ThemeHost::instance();
    host.apply(settings);
    QTest::qWait(100);
    QObject context;
    QStringList heard;
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &context, [&] { heard.append(u"page"_s); }, Qt::QueuedConnection); // As the engine does.
    connect(&host, &ThemeHost::changed, &context, [&] { heard.append(u"window"_s); });
    settings.appearance = Appearance::Dark;
    host.applyLater(settings);
    QTRY_VERIFY(heard.contains(u"window"_s));
    QVERIFY(host.theme().setting().dark);
    QTest::qWait(200);
    const bool scheme = heard.contains(u"page"_s);
    context.disconnect();
    host.apply(Settings());
    if (!scheme) { QSKIP("Qt can't change the scheme on this desktop."); }
    QCOMPARE(heard.mid(0, 2), (QStringList { u"page"_s, u"window"_s }));
}

void TestAppHub::explainsAPageThatIsOffline()
{
    Fixture hub;
    const auto shows = [&](const QString& text)
    {
        return std::ranges::any_of(hub.app->mainWindow()->findChildren<Label*>(), [&](const Label* label) { return label->isVisible() && label->text().contains(text); });
    };
    hub.page(u"one"_s)->reportFailure(LoadFailure::Network, u"net::ERR_NAME_NOT_RESOLVED"_s);
    Fixture::settle();
    QVERIFY(shows(u"Can't reach one"_s));
    QVERIFY(shows(u"You seem to be offline. Comms Hub keeps trying."_s));
    QVERIFY(!shows(u"net::"_s));
    hub.app->reload(false);
    hub.page(u"one"_s)->reportFailure(LoadFailure::Other, u"The site sent nothing."_s);
    Fixture::settle();
    QVERIFY(shows(u"one didn't load"_s));
    QVERIFY(shows(u"The site sent nothing."_s));
}

void TestAppHub::saysWhyAPageDidNotLoad_data()
{
    QTest::addColumn<LoadFailure>("kind");
    QTest::addColumn<QString>("error");
    QTest::addColumn<QString>("text");
    QTest::newRow("certificate") << LoadFailure::Certificate << u"net::ERR_CERT_DATE_INVALID"_s
                                 << u"The connection is not private. Check the computer's clock, or sign in to this network first."_s;
    QTest::newRow("redirects") << LoadFailure::Redirects << u"net::ERR_TOO_MANY_REDIRECTS"_s
                               << u"The site keeps sending the page in circles. Signing in again often helps."_s;
    QTest::newRow("refused") << LoadFailure::Refused << u"The site answered with error 403."_s
                             << u"The site has refused this page. It may still open in your own browser."_s;
    QTest::newRow("in use") << LoadFailure::InUse << u"Another program is using this app's sign-in data."_s
                            << u"Another program is using this app's sign-in data."_s;
    QTest::newRow("no room") << LoadFailure::NoRoom << u"1.2 GB"_s << u"There is no room on the disk to open one. It needs 1.2 GB."_s;
    QTest::newRow("no key") << LoadFailure::NoKey << QString()
                            << u"What one has stored is encrypted with a key that is not on this computer. Install the newest Comms Hub, then try again. "
                                "Nothing was changed."_s;
    QTest::newRow("in words") << LoadFailure::Other << u"The site refused the request."_s << u"The site refused the request."_s;
    QTest::newRow("a code") << LoadFailure::Other << u"net::ERR_INVALID_RESPONSE"_s << u"Comms Hub keeps trying."_s;
}

void TestAppHub::saysWhyAPageDidNotLoad()
{
    QFETCH(LoadFailure, kind);
    QFETCH(QString, error);
    QFETCH(QString, text);
    Fixture hub;
    hub.page(u"one"_s)->reportFailure(kind, error);
    Fixture::settle();
    const auto shown = [&](const QString& part)
    {
        return std::ranges::count_if(hub.app->mainWindow()->findChildren<Label*>(), [&](const Label* label) { return label->isVisible() && label->text().contains(part); });
    };
    QCOMPARE(shown(u"one didn't load"_s), 1);
    QCOMPARE(shown(text), 1);
    if (!error.isEmpty()) { QCOMPARE(shown(error), 1); }    // The engine's own reason, once.
    QCOMPARE(shown(u"Check your connection"_s), 0);
}

void TestAppHub::offersAnotherBrowserWhereTheSiteRefusesThisOne()
{
    Fixture hub;
    const auto button = [&](const QString& word) -> QPushButton*
    {
        const auto all = hub.app->mainWindow()->findChildren<QPushButton*>();
        const auto found = std::ranges::find_if(all, [&](const QPushButton* one) { return one->isVisible() && one->text() == word; });
        return found == all.end() ? nullptr : *found;
    };
    const auto words = [&]
    {
        return std::ranges::count_if(hub.app->mainWindow()->findChildren<Label*>(),
                                     [](const Label* one) { return one->isVisible() && one->text().startsWith(u"The site has refused this page"_s); });
    };
    hub.page(u"one"_s)->reportCommit(OneHome);
    Fixture::settle();
    QCOMPARE(words(), 0);
    hub.page(u"one"_s)->reportRefusal();
    Fixture::settle();
    QCOMPARE(words(), 1);

    QVERIFY(button(u"Open in browser"_s));
    button(u"Open in browser"_s)->click();
    Fixture::settle();
    QCOMPARE(hub.launched, QList<QUrl> { OneHome });
    QCOMPARE(words(), 1);

    button(u"Try again now"_s)->click();
    Fixture::settle();
    QCOMPARE(hub.page(u"one"_s)->reloads, 1);
    QCOMPARE(words(), 0);
    hub.page(u"one"_s)->reportLoading(true);
    hub.page(u"one"_s)->reportCommit(OneHome);              // It is let in now.
    Fixture::settle();
    QVERIFY(!button(u"Try again now"_s));
}

void TestAppHub::nobodyLosesADamagedProfileByAccident()
{
    Fixture hub;
    const auto fails = [&] { hub.page(u"one"_s)->reportFailure(LoadFailure::Damaged, {}); Fixture::settle(); };
    const auto button = [&]() -> QPushButton*
    {
        const auto all = hub.app->mainWindow()->findChildren<QPushButton*>();
        const auto found = std::ranges::find_if(all, [](const QPushButton* one) { return one->isVisible() && one->text() == u"Go on"_s; });
        return found == all.end() ? nullptr : *found;
    };
    fails();
    const auto labels = hub.app->mainWindow()->findChildren<Label*>();
    QCOMPARE(std::ranges::count_if(labels, [](const Label* label)
    {
        return label->isVisible() && label->text() == u"What one has stored is damaged and cannot be opened. Sign in again to go on. The damaged file is kept beside it."_s;
    }), 1);
    QVERIFY(button());
    const qsizetype loads = hub.page(u"one"_s)->loads.size();
    button()->click();
    Fixture::settle();
    QVERIFY(!button());                                     // It is being opened again.
    QCOMPARE(hub.page(u"one"_s)->loads.size(), loads + 1);
    // Only that button does it. To load the page again leaves everything where it is.
    fails();
    hub.app->reload(false);
    Fixture::settle();
    fails();
    QVERIFY(button());
}

void TestAppHub::saysThatSleepingCalendarsStaySilent()
{
    Fixture hub([](HubConfig& config)
    {
        for (Service& service : config.services) { if (service.id == "calendar"_L1) { service.enabled = true; } }
        config.settings.activeServiceId = u"calendar"_s;
    });
    hub.app->selectService(u"one"_s);
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->sleepService(u"calendar"_s);
    Fixture::settle();
    QVERIFY(!hub.page(u"calendar"_s));
    const QString said = hub.app->mainWindow()->findChild<Messages*>()->text();
    QVERIFY2(said.contains(u"reminders"_s) && said.contains(u"Stay awake for alerts"_s), qPrintable(said));
}

void TestAppHub::welcomesUsersOfThePreviousApp()
{
    // An old file with a custom calendar, or without; "start minimized" was on.
    const auto run = [](const QByteArray& services, const std::function<void(HubApp&)>& check)
    {
        QTemporaryDir root;
        const QString old = root.filePath(u"old"_s);
        QVERIFY(QDir().mkpath(old));
        QFile file(old + u"/comms-app-config.json"_s);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("{\"configVersion\":2,\"ui\":{\"startMinimized\":true},\"services\":[" + services + "]}") > 0);
        file.close();
        EngineLog log;
        for (const bool first : { true, false })
        {
            HubOptions options;
            options.dataFolder = root.filePath(u"new"_s);
            options.electronFolder = old;
            options.desktopIntegration = false;
            HubApp app(std::move(options), std::make_unique<FakeEngine>(log));
            app.start();
            Fixture::settle();
            QCOMPARE(app.mainWindow()->isVisible(), first); // The first start is by hand and has something to say.
            if (first) { check(app); }
            else { QCOMPARE(openQuestions().size(), 0); }
        }
    };
    const QByteArray gmail = "{\"id\":\"gmail\",\"name\":\"Gmail\",\"url\":\"https://mail.google.com/\"}";
    const auto shown = [](HubApp& app, const QString& id) { const HubSnapshot shot = app.snapshot(); return shot.find(id)->service.enabled; };

    run(gmail, [&](HubApp& app)
    {
        QCOMPARE(openQuestions().size(), 1);
        const QString said = openQuestions().first()->text() + openQuestions().first()->detail();
        QVERIFY(said.contains(u"Sign in to each app once"_s) && said.contains(u"Calendar and Tasks"_s));
        QVERIFY(!shown(app, u"calendar"_s));
        QVERIFY(press(u"Not now"_s));
        QVERIFY(!shown(app, u"calendar"_s) && !shown(app, u"tasks"_s));
    });
    run(gmail, [&](HubApp& app)
    {
        QVERIFY(press(u"Add them"_s));
        QVERIFY(shown(app, u"calendar"_s) && shown(app, u"tasks"_s));
    });
    const QByteArray both = gmail + ",{\"id\":\"c1\",\"name\":\"Calendar\",\"url\":\"https://calendar.google.com/\"},"
                                    "{\"id\":\"c2\",\"name\":\"Tasks\",\"url\":\"https://tasks.google.com/\"}";
    run(both, [&](HubApp& app)
    {
        QCOMPARE(openQuestions().size(), 0); // Nothing is new to them.
        QVERIFY(shown(app, u"calendar"_s) && shown(app, u"tasks"_s));
        QVERIFY(app.mainWindow()->findChild<Messages*>()->text().contains(u"Sign in to each app once"_s));
    });
}

void TestAppHub::livesInTheTray()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    // A program of its own, because Qt asks the tray with calls that wait for the answer.
    QProcess tray;
    startSelf(tray, { u"--tray"_s });
    QVERIFY(tray.waitForReadyRead(10000));
    {
        Fixture hub([](HubConfig& config) { config.settings.closeToTray = true; }, true, true);
        QTest::qWait(500);
        QVERIFY(!hub.app->mainWindow()->isVisible());
        QVERIFY(hub.page(u"one"_s)); // It works in the background.
        hub.app->reveal();
        QVERIFY(hub.app->mainWindow()->isVisible());
        hub.app->mainWindow()->close();
        QTRY_VERIFY(!hub.app->mainWindow()->isVisible());
        QCOMPARE(hub.quits, 0);

        // The tray goes away. Closing must not hide the window any more.
        hub.app->reveal();
        tray.kill();
        QVERIFY(tray.waitForFinished(5000));
        QTRY_VERIFY(!QDBusConnection::sessionBus().interface()->isServiceRegistered(u"org.kde.StatusNotifierWatcher"_s).value());
        hub.app->mainWindow()->close();
        QTRY_COMPARE(hub.quits, 1);
    }
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::selectionSurvivesRestart()
{
    Fixture hub;
    hub.app->selectService(u"three"_s);
    hub.app.reset();
    ConfigStore store(hub.folder.path(), {});
    store.load();
    QCOMPARE(store.config().settings.activeServiceId, u"three"_s);
}

void TestAppHub::opensOwnPopups()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    QCOMPARE(hub.app->popupCount(u"one"_s), 1);
    QCOMPARE(popup->service.id, u"one"_s); // It shares the app's session.
    QVERIFY(popup->widget()->window()->isVisible());

    // An app with a window open does not fall asleep, and the window may follow its own links.
    popup->reportCommit(QUrl(u"https://one.example.com/call"_s));
    QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://elsewhere.example/"_s), true));

    // window.close() closes a pop-out but never the app's own page.
    QPointer<Page> page = popup;
    popup->during([&]() { hub.app->closeRequested(*popup); });
    hub.app->closeRequested(*hub.page(u"one"_s));
    QTRY_VERIFY(!page);
    QCOMPARE(hub.app->popupCount(u"one"_s), 0);
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::windowsOfTheDockAreVisible_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<bool>("clicked");
    QTest::addColumn<bool>("onTheLeft");
    QTest::addColumn<bool>("folds");
    QTest::addColumn<bool>("isHere");
    QTest::newRow("small, clicked") << 500 << true << false << false << true;
    QTest::newRow("small, clicked, dock on the left") << 500 << true << true << false << true;
    QTest::newRow("small, by itself") << 500 << false << false << false << true;
    QTest::newRow("wide, clicked") << 1200 << true << false << true << true;
    QTest::newRow("wide, by itself") << 1200 << false << false << false << true;
    QTest::newRow("wide, clicked, and the user has gone to another program") << 1200 << true << false << false << false;
}

void TestAppHub::windowsOfTheDockAreVisible()
{
    if (QGuiApplication::platformName() != "xcb"_L1 && QGuiApplication::platformName() != "windows"_L1) { QSKIP("needs X11 or Windows"); }
    if (QGuiApplication::primaryScreen()->availableGeometry().width() < 1600) { QSKIP("needs a larger screen"); }
    QFETCH(int, width);
    QFETCH(bool, clicked);
    QFETCH(bool, onTheLeft);
    QFETCH(bool, folds);
    QFETCH(bool, isHere);
    Fixture hub([&](HubConfig& config)
    {
        config.settings.windowMode = WindowMode::Dock;
        config.settings.dockCorner = onTheLeft ? DockCorner::BottomLeft : DockCorner::BottomRight;
    });
    hub.page(u"one"_s)->reportCommit(OneHome);
    const QWidget* const dock = hub.page(u"one"_s)->widget()->window();
    const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();
    QTRY_VERIFY(dock->isVisible() && screen.bottom() - dock->geometry().bottom() < 40); // X11 says "in the corner" at first.
    if (isHere) { hub.app->reveal(); }
    QTRY_COMPARE(QGuiApplication::focusWindow() != nullptr, isHere);

    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s), nullptr, clicked, QRect(0, 0, width, 500));
    QVERIFY(popup);
    const QWidget* const window = popup->widget()->window();
    QCOMPARE(dock->isVisible(), !folds);
    QTRY_VERIFY(window->windowHandle()->isExposed());
    QTest::qWait(700);                                      // The window manager has placed it, and its place has been looked at.
    QCOMPARE(window->size(), QSize(width, 500));
    QVERIFY(screen.contains(window->frameGeometry()));
    const Messages* const messages = dock->findChild<Messages*>();
    if (width == 500 || folds)
    {
        QTRY_VERIFY(!dock->isVisible() || !dock->frameGeometry().intersects(window->frameGeometry()));
        QCOMPARE(messages->text(), QString());
        if (clicked) { QTRY_VERIFY(window->isActiveWindow()); }
        return;
    }
    // It is behind the dock, which stays: nobody waits for the window. But it says so.
    QCOMPARE(messages->text(), u"one opened a window."_s);
    if (!isHere) { QTest::qWait(200); QVERIFY(!QGuiApplication::focusWindow()); }
    for (QPushButton* button : dock->findChildren<QPushButton*>()) { if (button->text() == "Show"_L1 && button->isVisible()) { button->click(); break; } }
    QTRY_VERIFY(!dock->isVisible());
    QVERIFY(window->isVisible());
    QTRY_VERIFY(window->isActiveWindow());
}

void TestAppHub::aWindowMayAskWhileTheDockIsFolded()
{
    if (QGuiApplication::platformName() != "xcb"_L1 && QGuiApplication::platformName() != "windows"_L1) { QSKIP("needs X11 or Windows"); }
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
    hub.page(u"one"_s)->reportCommit(OneHome);
    const QUrl call(u"https://one.example.com/call"_s);
    hub.app->reveal();
    QTRY_VERIFY(QGuiApplication::focusWindow());
    Page* popup = hub.popup(u"one"_s, call, nullptr, true, QRect(0, 0, 4000, 700)); // Wider than any screen: the dock folds.
    QVERIFY(popup);
    QVERIFY(!hub.page(u"one"_s)->widget()->isVisible());
    std::optional<bool> answer;
    const auto share = [&](WebView& page) { hub.app->permission(page, OneHome, Permission::ScreenCapture, [&answer](bool allowed) { answer = allowed; }); };
    share(*popup);
    QVERIFY(!answer.has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->parentWidget(), popup->widget()->window());
    QVERIFY(press(u"Don't share"_s));
    QTRY_COMPARE(answer, std::optional(false));
    // The app's own page is folded away, and nobody would know who asks.
    answer.reset();
    share(*hub.page(u"one"_s));
    QCOMPARE(answer, std::optional(false));
    QCOMPARE(openQuestions().size(), 0);
}

void TestAppHub::sendsOtherSitesToTheBrowser()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QVERIFY(!hub.popup(u"one"_s, QUrl(u"https://news.example.org/story"_s)));
    QCOMPARE(hub.launched, QList<QUrl> { QUrl(u"https://news.example.org/story"_s) });
    QVERIFY(!hub.popup(u"one"_s, QUrl(u"file:///etc/passwd"_s)));
    QVERIFY(!hub.popup(u"one"_s, QUrl(u"javascript:alert(1)"_s)));
    QCOMPARE(hub.launched.size(), 1);
}

void TestAppHub::judgesTheFirstAddressOfAnEmptyPopup()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    // Many apps open an empty window first and then send it somewhere.
    QPointer<Page> link = hub.popup(u"one"_s, QUrl(u"about:blank"_s));
    QVERIFY(link);
    link->reportCommit(QUrl(u"about:blank"_s));
    bool allowed = true;
    link->during([&]() { allowed = hub.app->allowNavigation(*link, QUrl(u"https://news.example.org/story"_s), false); });
    QVERIFY(!allowed);
    QCOMPARE(hub.launched, QList<QUrl> { QUrl(u"https://news.example.org/story"_s) });
    QTRY_VERIFY(!link);

    QPointer<Page> own = hub.popup(u"one"_s, QUrl());
    QVERIFY(own);
    QVERIFY(hub.app->allowNavigation(*own, QUrl(u"https://one.example.com/call"_s), false));
    own->reportCommit(QUrl(u"https://one.example.com/call"_s));
    Fixture::settle();
    QVERIFY(own);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::explainsPagesWithoutAnAddress()
{
    const QUrl blob(u"blob:https://one.example.com/0b4c"_s);
    {
        // The engine shows it neither, so an empty window would stay empty.
        Fixture hub;
        hub.page(u"one"_s)->reportCommit(OneHome);
        QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"about:blank"_s));
        QVERIFY(popup);
        QCOMPARE(hub.message(), QString());
        QVERIFY(!hub.app->allowNavigation(*popup, blob, false));
        QCOMPARE(hub.message(), u"Blocked a page that has no address of its own (\"blob:\")."_s);
        QTRY_VERIFY(!popup);
    }
    {
        Fixture hub;
        hub.page(u"one"_s)->reportCommit(OneHome);
        QVERIFY(!hub.popup(u"one"_s, blob));
        QVERIFY(hub.message().contains("\"blob:\""_L1));
        QCOMPARE(hub.launched.size(), 0);
        QCOMPARE(openQuestions().size(), 0);
    }
    {
        Fixture hub;
        hub.page(u"one"_s)->reportCommit(OneHome);
        QVERIFY(!hub.app->allowNavigation(*hub.page(u"one"_s), QUrl(u"data:text/html,x"_s), true));
        QVERIFY(hub.message().contains("\"data:\""_L1));
    }
}

void TestAppHub::backgroundAppsOpenNothing()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    for (const char* address : { "https://news.example.org/story", "https://one.example.com/call", "https://accounts.google.com/", "about:blank", "mailto:a@b.example" })
    {
        QVERIFY2(!hub.unasked(u"one"_s, QUrl(QString::fromLatin1(address))), address);
    }
    hub.app->externalLink(*hub.page(u"one"_s), QUrl(u"mailto:a@b.example"_s), false);
    QCOMPARE(hub.launched.size(), 0);
    QCOMPARE(hub.app->popupCount(u"one"_s), 0);
    QCOMPARE(openQuestions().size(), 0);
    // The user is busy with something else, so nothing is said about it either. It is counted.
    QCOMPARE(hub.message(), QString());
    QCOMPARE(hub.app->refusedCount(u"one"_s), 6);

    // A window nobody can see is not on screen either.
    hub.app->mainWindow()->showMinimized();
    QVERIFY(!hub.unasked(u"two"_s, QUrl(u"https://two.example.com/call"_s)));
    QCOMPARE(hub.app->refusedCount(u"two"_s), 1);

    // With a click it works as ever: the user may have changed apps while the page was thinking.
    QVERIFY(hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s)));
}

void TestAppHub::outsideNeedsAClick()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    // What stays in the app may open, but takes nobody's keyboard away.
    QVERIFY(bringToFront(hub.app->mainWindow()));
    const Page* own = hub.unasked(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(own);
    QVERIFY(const_cast<Page*>(own)->widget()->window()->testAttribute(Qt::WA_ShowWithoutActivating));
    QVERIFY(hub.unasked(u"one"_s, QUrl(u"https://accounts.google.com/signin"_s)));
    QCOMPARE(hub.message(), QString());
    QCOMPARE(hub.app->refusedCount(u"one"_s), 0);

    QVERIFY(!hub.unasked(u"one"_s, QUrl(u"https://news.example.org/story"_s)));
    QVERIFY(!hub.unasked(u"one"_s, QUrl(u"steam://run/1"_s)));
    QVERIFY(!hub.unasked(u"one"_s, QUrl(u"tel:+123"_s)));
    QVERIFY(!hub.unasked(u"one"_s, QUrl()));
    QCOMPARE(hub.launched.size(), 0);
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.app->refusedCount(u"one"_s), 4);
    // One message for all of them, about the first.
    QCOMPARE(hub.message(), u"one tried to open news.example.org without a click."_s);
}

void TestAppHub::offersWhatItRefused()
{
    {
        Fixture hub;
        hub.page(u"one"_s)->reportCommit(OneHome);
        QVERIFY(!hub.unasked(u"one"_s, QUrl(u"https://news.example.org/story"_s)));
        QVERIFY(hub.pressInMessage(u"Open"_s));
        QCOMPARE(hub.launched, QList<QUrl> { QUrl(u"https://news.example.org/story"_s) });
        QCOMPARE(hub.message(), QString());
    }
    {
        // The question that other programs need is still asked.
        Fixture hub;
        QVERIFY(!hub.unasked(u"one"_s, QUrl(u"steam://run/1"_s)));
        QVERIFY(hub.pressInMessage(u"Open"_s));
        QTRY_COMPARE(openQuestions().size(), 1);
        QVERIFY(press(u"Cancel"_s));
        QCOMPARE(hub.launched.size(), 0);
        QTRY_COMPARE(openQuestions().size(), 0);
    }
    {
        // An empty window: the page has been told no already, so the next one may open. Only the next one.
        Fixture hub;
        hub.page(u"one"_s)->reportCommit(OneHome);
        QVERIFY(!hub.unasked(u"one"_s, QUrl()));
        QVERIFY(hub.message().contains("an empty window"_L1));
        QVERIFY(hub.pressInMessage(u"Allow once"_s));
        QPointer<Page> popup = hub.unasked(u"one"_s, QUrl());
        QVERIFY(popup);
        QVERIFY(!hub.unasked(u"one"_s, QUrl()));
        // From here on it is like one that was clicked for: the first address is judged, sign-in steps are not.
        QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://accounts.google.com/signin"_s), false));
        popup->reportCommit(QUrl(u"https://accounts.google.com/signin"_s));
        QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://sso.example.org/"_s), false));
    }
    {
        // An address that may never leave the app is not offered.
        Fixture hub;
        QVERIFY(!hub.unasked(u"one"_s, QUrl(u"ms-settings:display"_s)));
        QVERIFY(!hub.pressInMessage(u"Open"_s));
        QCOMPARE(hub.launched.size(), 0);
    }
}

void TestAppHub::linksToProgramsNeedAClick()
{
    Fixture hub;
    const QUrl mail(u"mailto:a@b.example"_s);
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->externalLink(*hub.page(u"one"_s), mail, true);
    QCOMPARE(hub.launched, QList<QUrl> { mail });
    hub.app->externalLink(*hub.page(u"one"_s), mail, false);
    QCOMPARE(hub.launched.size(), 1);
    QVERIFY(hub.message().contains("\"mailto:\""_L1));
    QVERIFY(hub.pressInMessage(u"Open"_s));
    QCOMPARE(hub.launched.size(), 2);

    // An empty window that somebody clicked for, and that then turns out to be such a link. One click, one link.
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl());
    QVERIFY(popup);
    hub.app->externalLink(*popup, mail, false);
    QCOMPARE(hub.launched.size(), 3);
    hub.app->externalLink(*popup, mail, false);
    QCOMPARE(hub.launched.size(), 3);
    QTRY_VERIFY(!popup);
}

void TestAppHub::uninvitedPopupsStayAtHome()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    const QUrl call(u"https://one.example.com/call"_s);
    const QUrl elsewhere(u"https://elsewhere.example/"_s);
    QPointer<Page> popup = hub.unasked(u"one"_s, call);
    QVERIFY(popup);
    QVERIFY(hub.app->allowNavigation(*popup, call, false));
    popup->reportCommit(call);
    // An advert opened it with the app's own address and now takes it somewhere else.
    QVERIFY(!hub.app->allowNavigation(*popup, elsewhere, false));
    QCOMPARE(hub.launched.size(), 0);
    QVERIFY(hub.message().contains("elsewhere.example"_L1));
    QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://one.example.com/next"_s), false));
    QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://accounts.google.com/signin"_s), false));
    Fixture::settle();
    QVERIFY(popup);
    // Once somebody has used the window, it follows its links and sign-in steps like any other.
    QVERIFY(hub.app->allowNavigation(*popup, elsewhere, true));
    QVERIFY(hub.app->allowNavigation(*popup, QUrl(u"https://sso.example.org/"_s), false));

    // One that is sent away before it has shown anything has nothing left to show.
    popup = hub.unasked(u"one"_s, call);
    QVERIFY(popup);
    QVERIFY(!hub.app->allowNavigation(*popup, elsewhere, false));
    QTRY_VERIFY(!popup);
}

void TestAppHub::closesPopupsWithTheirApp()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    hub.app->setServiceEnabled(u"one"_s, false);
    QTRY_VERIFY(!popup);
    QTRY_VERIFY(!hub.page(u"one"_s));
    QCOMPARE(hub.app->popupCount(u"one"_s), 0);
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"two"_s);

    // A crashed pop-out goes on its own.
    hub.page(u"two"_s)->reportCommit(QUrl(u"https://two.example.com/"_s));
    popup = hub.popup(u"two"_s, QUrl(u"https://two.example.com/call"_s));
    QVERIFY(popup);
    popup->reportCrash(u"crashed"_s);
    QTRY_VERIFY(!popup);
    QCOMPARE(hub.app->popupCount(u"two"_s), 0);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::limitsPopupsOfAnApp()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    int opened = 0;
    for (int i = 0; i < 12; ++i) { opened += hub.popup(u"one"_s, QUrl(u"https://one.example.com/%1"_s.arg(i))) ? 1 : 0; }
    QCOMPARE(opened, 5);
    QCOMPARE_LE(hub.launched.size(), 3); // The rest falls back to the browser, which has a limit too.
    QCOMPARE(hub.message(), u"Too many links at once. Try again in a moment."_s);
    QVERIFY(!hub.popup(u"one"_s, QUrl(u"about:blank"_s)));
    QCOMPARE(hub.message(), u"one has too many windows open. Close a window first."_s);
}

void TestAppHub::asksOnceForTheOwnSite()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QVERIFY(!hub.ask(u"one"_s, OneHome, Permission::CameraAndMicrophone).has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"one wants to use your camera and microphone"_s);
    QVERIFY(!openQuestions().first()->checkBox());
    QVERIFY(press(u"Not now"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(false));
    QVERIFY(hub.app->config().config().permissions.isEmpty());

    // A yes is kept without more, for both and for each of them, but not for another app.
    QVERIFY(!hub.ask(u"one"_s, OneHome, Permission::CameraAndMicrophone).has_value());
    QVERIFY(press(u"Allow"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(true));
    for (const Permission one : { Permission::CameraAndMicrophone, Permission::Camera, Permission::Microphone })
    {
        QCOMPARE(hub.ask(u"one"_s, OneHome, one), std::optional(true));
    }
    QCOMPARE(hub.app->config().config().permissions.size(), 1);
    QCOMPARE(hub.app->services().state(u"one"_s).status, ServiceStatus::Active);
    QCOMPARE(hub.ask(u"one"_s, OneHome, Permission::ClipboardRead), std::optional(false));
    hub.app->selectService(u"two"_s);
    // It is in a call as far as anyone knows, so it may not be put to sleep.
    QTRY_COMPARE(hub.app->services().state(u"one"_s).protection, Protection::Capture);

    hub.app->selectService(u"one"_s);
    hub.app->resetPermissions(u"one"_s);
    QVERIFY(!hub.ask(u"one"_s, OneHome, Permission::Microphone).has_value());
    QVERIFY(press(u"Block"_s));
    QCOMPARE(hub.ask(u"one"_s, OneHome, Permission::Microphone), std::optional(false));
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::asksForOtherSites()
{
    Fixture hub;
    const QUrl other(u"https://meet.example.org/"_s);
    QVERIFY(!hub.ask(u"one"_s, other, Permission::Camera).has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(openQuestions().first()->detail().contains("https://meet.example.org"_L1));
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Not now"_s);
    // The safe answer has the same place in every question, and so has the one a page is after.
    QCOMPARE(openQuestions().first()->buttons().first()->text(), u"Not now"_s);
    QCOMPARE(openQuestions().first()->buttons().last()->text(), u"Allow"_s);
    QVERIFY(openQuestions().first()->isAskedByPage());
    QVERIFY(press(u"Not now"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(false));
    QVERIFY(hub.app->config().config().permissions.isEmpty()); // "Not now" is not remembered.

    // A yes holds for this once, unless the user says more.
    QVERIFY(!hub.ask(u"one"_s, other, Permission::Camera).has_value());
    QVERIFY(!openQuestions().first()->checkBox()->isChecked());
    QVERIFY(press(u"Allow"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(true));
    QVERIFY(hub.app->config().config().permissions.isEmpty());

    QVERIFY(!hub.ask(u"one"_s, other, Permission::Camera).has_value());
    openQuestions().first()->checkBox()->setChecked(true);
    QVERIFY(press(u"Allow"_s));
    QCOMPARE(hub.ask(u"one"_s, other, Permission::Camera), std::optional(true)); // Remembered.
    // Three questions in a minute are enough.
    QCOMPARE(hub.ask(u"one"_s, QUrl(u"https://fourth.example/"_s), Permission::Camera), std::optional(false));
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::asksBeforeAPageTalksToThisComputer()
{
    Fixture hub;
    const QUrl company(u"https://company.okta.example/"_s);
    hub.page(u"one"_s)->reportCommit(OneHome);
    QVERIFY(!hub.ask(u"one"_s, OneHome, Permission::LocalNetwork).has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"one wants to talk to other devices in your network"_s);
    QVERIFY(press(u"Not now"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(false));

    QVERIFY(!hub.ask(u"one"_s, company, Permission::ThisComputer).has_value());
    QCOMPARE(openQuestions().first()->text(), u"one wants to talk to programs on this computer"_s);
    QVERIFY(openQuestions().first()->detail().contains("https://company.okta.example"_L1));
    openQuestions().first()->checkBox()->setChecked(true);
    QVERIFY(press(u"Allow"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(true));
    QCOMPARE(hub.ask(u"one"_s, company, Permission::ThisComputer), std::optional(true)); // Remembered, for this alone.
    QVERIFY(!hub.ask(u"one"_s, company, Permission::LocalNetwork).has_value());
    QVERIFY(press(u"Not now"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
    // It is no call: the app may sleep.
    hub.app->selectService(u"two"_s);
    hub.app->sleepService(u"one"_s);
    QTRY_VERIFY(!hub.page(u"one"_s));
    // It is still there after a restart.
    ConfigStore store(hub.folder.path(), {});
    hub.app->saveNow();
    store.load();
    QCOMPARE(store.config().permissions.value(u"one"_s).value(u"https://company.okta.example"_s), (QHash<QString, bool> { { u"this-computer"_s, true } }));
}

void TestAppHub::remembersABlock()
{
    {
        Fixture hub;
        const QUrl other(u"https://meet.example.org/"_s);
        QVERIFY(!hub.ask(u"one"_s, other, Permission::Camera).has_value());
        openQuestions().first()->checkBox()->setChecked(true);
        QVERIFY(press(u"Allow"_s));
        QVERIFY(!hub.ask(u"one"_s, other, Permission::Microphone).has_value()); // The yes was for the camera only.
        QVERIFY(press(u"Not now"_s));
        QTRY_COMPARE(openQuestions().size(), 0);
    }
    Fixture hub;
    const QUrl other(u"https://meet.example.org/"_s);
    QVERIFY(!hub.ask(u"one"_s, other, Permission::Microphone).has_value());
    QVERIFY(press(u"Block"_s));
    QCOMPARE(hub.lastAnswer(), std::optional(false));
    QCOMPARE(hub.ask(u"one"_s, other, Permission::CameraAndMicrophone), std::optional(false));
    QVERIFY(hub.app->snapshot().find(u"one"_s)->hasRememberedPermissions);
    hub.app->resetPermissions(u"one"_s);
    QVERIFY(!hub.app->snapshot().find(u"one"_s)->hasRememberedPermissions);
    QCOMPARE(hub.page(u"one"_s)->forgotten, 1); // Its engine keeps answers too, also when nothing is written down.
    const Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    hub.app->resetPermissions(u"one"_s);
    QCOMPARE(hub.page(u"one"_s)->forgotten, 2);
    QCOMPARE(popup->forgotten, 1);
    QVERIFY(!hub.ask(u"one"_s, other, Permission::Microphone).has_value());
    QVERIFY(press(u"Not now"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::withdrawsQuestionsOnNavigation()
{
    Fixture hub;
    QVERIFY(!hub.ask(u"one"_s, QUrl(u"https://meet.example.org/"_s), Permission::Camera).has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    // Whatever page comes next must not receive an answer that was meant for this one.
    hub.page(u"one"_s)->reportCommit(QUrl(u"https://one.example.com/next"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.lastAnswer(), std::optional(false));
    QVERIFY(hub.app->config().config().permissions.isEmpty());

    // And the page itself may go while the question is open.
    QVERIFY(!hub.ask(u"one"_s, QUrl(u"https://meet.example.org/"_s), Permission::Camera).has_value());
    hub.app->removeService(u"one"_s, false);
    QTRY_VERIFY(!hub.page(u"one"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
    QVERIFY(!hub.lastAnswer().value_or(false));
}

void TestAppHub::alwaysAsksForTheScreen()
{
    Fixture hub;
    for (int i = 0; i < 2; ++i)
    {
        QVERIFY(!hub.ask(u"one"_s, OneHome, Permission::ScreenCapture).has_value());
        QTRY_COMPARE(openQuestions().size(), 1);
        QVERIFY(!openQuestions().first()->checkBox());
        QVERIFY(openQuestions().first()->detail().contains("or by a page inside it"_L1));
        QVERIFY(openQuestions().first()->detail().contains("Next you choose"_L1)); // In Edge's own picker.
        QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Don't share"_s);
        QVERIFY(press(u"Choose…"_s));
        QCOMPARE(hub.lastAnswer(), std::optional(true));
        QTRY_COMPARE(openQuestions().size(), 0);
    }
}

/** Where our own picker asks, it comes up by the same rules, and nothing else asks besides. */
void TestAppHub::theScreenPickerKeepsTheRules()
{
    Fixture hub;
    const QUrl other(u"https://meet.example.org/call"_s);
    // An old answer, from a file that somebody has edited, changes nothing.
    hub.app->config().update([&](HubConfig& config) { config.permissions[u"one"_s][u"https://meet.example.org"_s] = { { u"screen"_s, true }, { u"camera"_s, true } }; });
    const auto asker = [&](const QString& id, const QUrl& origin) { return hub.app->screenAsker(*hub.page(id), origin); };
    QVERIFY(asker(u"one"_s, OneHome).startsWith(u"Requested by the page at https://one.example.com, or by a page inside it."_s));
    QCOMPARE(asker(u"one"_s, other), u"Requested by https://meet.example.org, which is not part of this app's own site."_s);
    QVERIFY(asker(u"one"_s, QUrl(u"data:text/html,x"_s)).isEmpty());
    QCOMPARE(openQuestions().size(), 0);
    QVERIFY(!asker(u"one"_s, OneHome).isEmpty());
    QVERIFY(asker(u"one"_s, OneHome).isEmpty());            // Three within a minute, and no more.
    // Only for whoever looks at the app, and a refusal for that does not count.
    const QUrl twoHome(u"https://two.example.com/"_s);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->selectService(u"one"_s);
    for (int time = 0; time < 4; ++time) { QVERIFY(asker(u"two"_s, twoHome).isEmpty()); }
    hub.app->selectService(u"two"_s);
    for (int time = 0; time < 3; ++time) { QVERIFY(!asker(u"two"_s, twoHome).isEmpty()); }

    // An app that shares stays awake, and one that has only asked does not.
    const auto heldBy = [&hub] { return hub.app->services().state(u"one"_s).protection; };
    QCOMPARE(heldBy(), Protection::None);
    hub.app->screenChosen(*hub.page(u"one"_s));
    QCOMPARE(heldBy(), Protection::Capture);
}

void TestAppHub::backgroundAppsCannotAsk()
{
    Fixture hub;
    const QUrl other(u"https://meet.example.org/"_s);
    hub.app->selectService(u"two"_s);
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.ask(u"one"_s, other, Permission::Camera), std::optional(false));
    QCOMPARE(hub.ask(u"one"_s, OneHome, Permission::ScreenCapture), std::optional(false));
    QCOMPARE(openQuestions().size(), 0);
    QVERIFY(hub.app->config().config().permissions.isEmpty());

    hub.app->mainWindow()->hide();
    QCOMPARE(hub.ask(u"two"_s, other, Permission::Camera), std::optional(false));
    hub.app->reveal();
    // The refusals did not use up the app's questions, and nothing keeps it from asking in front.
    hub.app->selectService(u"one"_s);
    QVERIFY(!hub.ask(u"one"_s, other, Permission::Camera).has_value());
    QVERIFY(press(u"Not now"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::popupsAskOnlyWithTheirApp()
{
    Fixture hub;
    const QUrl other(u"https://meet.example.org/"_s);
    hub.page(u"one"_s)->reportCommit(OneHome);
    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    QWidget* window = popup->widget()->window();
    std::optional<bool> answer;
    const auto ask = [&](const QUrl& origin, Permission permission)
    {
        answer.reset();
        hub.app->permission(*popup, origin, permission, [&answer](bool allowed) { answer = allowed; });
    };

    ask(other, Permission::Microphone);
    QVERIFY(!answer.has_value());
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->parentWidget(), window);
    QVERIFY(press(u"Not now"_s));

    // Over another app its question would look like that app's.
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    QVERIFY(bringToFront(hub.app->mainWindow()));
    ask(other, Permission::Microphone);
    QCOMPARE(answer, std::optional(false));
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.message(), QString());
    hub.app->config().update([](HubConfig& config)
    {
        config.permissions[u"one"_s][u"https://one.example.com"_s] = { { u"camera"_s, true }, { u"microphone"_s, true } };
    });
    ask(OneHome, Permission::CameraAndMicrophone); // A call in the app's own window goes on.
    QCOMPARE(answer, std::optional(true));

    // Somebody who works in that window is told why nothing happens, and how to change it.
    QVERIFY(bringToFront(window));
    ask(OneHome, Permission::ScreenCapture);
    QCOMPARE(answer, std::optional(false));
    QVERIFY(hub.message().startsWith("one may ask"_L1));
    QVERIFY(hub.pressInMessage(u"Show one"_s));
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);
    ask(OneHome, Permission::ScreenCapture);
    QVERIFY(!answer.has_value());
    QVERIFY(press(u"Don't share"_s));
    QTRY_COMPARE(openQuestions().size(), 0);

    window->showMinimized();
    ask(other, Permission::Microphone);
    QCOMPARE(answer, std::optional(false));
}

void TestAppHub::setsUpUploadedIcons()
{
    Fixture hub;
    QImage picture(40, 40, QImage::Format_RGB32);
    picture.fill(Qt::red);
    const QString file = hub.folder.filePath(u"mine.png"_s);
    QVERIFY(picture.save(file));
    QCOMPARE(hub.app->saveService({ u"one"_s, u"one"_s, OneHome.toString(), {}, file, true }), QString());
    const Service saved = hub.app->snapshot().find(u"one"_s)->service; // A copy: the snapshot is gone after this line.
    QVERIFY(!saved.icon.startsWith("builtin:"_L1));
    // The widgets look where the settings put it, not only the code that is handed the folder.
    QCOMPARE(iconsFolder(), hub.app->config().iconsFolder());
    QCOMPARE(QColor(servicePixmap(saved, iconsFolder(), 32, 1.0, {}).toImage().pixel(16, 16)), QColor(Qt::red));
}

void TestAppHub::countsOnlyOwnNotifications()
{
    Fixture hub;
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.notify(u"one"_s, QUrl(u"https://ads.example.org/"_s));
    QCOMPARE(hub.badge(u"one"_s), 0);
    hub.notify(u"one"_s, OneHome);
    QCOMPARE(hub.badge(u"one"_s), 1);
    QVERIFY(hub.app->snapshot().find(u"one"_s)->badgeIsAlerts);
    // A flood cannot count without limit, and looking at the app settles it.
    for (int i = 0; i < 1000; ++i) { hub.notify(u"one"_s, OneHome); }
    QCOMPARE_LT(hub.badge(u"one"_s), 1000);
    hub.app->selectService(u"one"_s);
    QCOMPARE(hub.badge(u"one"_s), 0);
}

void TestAppHub::countsWhatIsHeldBack()
{
    // Past the limits on what pops up, the number is the only thing that tells.
    Fixture hub;
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    for (int i = 1; i <= 100; ++i) { hub.notify(u"one"_s, OneHome); QCOMPARE(hub.badge(u"one"_s), i); }
}

void TestAppHub::aHiddenAppTakesItsAlertsAlong()
{
    const auto hides = [](Fixture& hub)
    {
        hub.app->selectService(u"two"_s);
        QTRY_VERIFY(hub.page(u"two"_s));
        for (int i = 0; i < 8; ++i) { hub.notify(u"one"_s, OneHome); }
        QCOMPARE(hub.badge(u"one"_s), 8);
    };
    for (const bool inForm : { false, true })
    {
        Fixture hub;
        hides(hub);
        ServiceDraft draft;
        draft.id = u"one"_s;
        draft.name = u"one"_s;
        draft.address = OneHome.toString();
        draft.enabled = false;
        if (inForm) { QCOMPARE(hub.app->saveService(draft), QString()); }
        else { hub.app->setServiceEnabled(u"one"_s, false); }
        QCOMPARE(hub.badge(u"one"_s), 0);
        hub.app->setServiceEnabled(u"one"_s, true);
        QCOMPARE(hub.badge(u"one"_s), 0);
    }
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Fixture hub({}, false, true);
    hides(hub);
    QTRY_VERIFY(server.lastId >= 5);
    const uint last = server.lastId;
    QTest::qWait(50); // The answers with the numbers are on their way.
    hub.app->setServiceEnabled(u"one"_s, false);
    for (uint id = 1; id <= last; ++id) { QTRY_VERIFY2(server.withdrawn.contains(id), qPrintable(QString::number(id))); }
#endif
}

void TestAppHub::signingOutClearsTheUnreadNumber()
{
    Fixture hub;
    Page* page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    page->reportTitle(u"Inbox (3)"_s);
    QCOMPARE(hub.badge(u"one"_s), 3);
    page->reportCommit(QUrl(u"https://accounts.google.com/v3/signin/identifier"_s));
    QCOMPARE(hub.badge(u"one"_s), 0);
    page->reportTitle(u"(1) Sign in"_s);
    QCOMPARE(hub.badge(u"one"_s), 0);
    page->reportCommit(OneHome);
    page->reportTitle(u"Inbox (4)"_s);
    QCOMPARE(hub.badge(u"one"_s), 4);
}

void TestAppHub::aProvidersTitlesAreReadAtHomeOnly()
{
    const QUrl home(u"https://mail.yahoo.com/"_s);
    const QString three = u"(3 unread) - name@example.com - Yahoo Mail"_s;
    const QString nine = u"(9 unread) - name@example.com - Yahoo Mail"_s;
    Fixture hub([&](HubConfig& config) { for (Service& one : config.services) { if (one.id == u"one"_s) { one.url = home; } } });
    Page* page = hub.page(u"one"_s);
    page->reportCommit(QUrl(u"https://login.yahoo.com/config/login"_s));
    page->reportTitle(nine);
    QCOMPARE(hub.badge(u"one"_s), 0);
    page->reportCommit(home);
    page->reportTitle(three);
    QCOMPARE(hub.badge(u"one"_s), 3);
    // Pages on the way: another part of the company, a company's own sign-in, a copy. What is unread nobody knows there.
    for (const QString& address : { u"https://login.yahoo.com/account/security"_s, u"https://login.company.example/"_s, u"https://mail.yahoo.com.evil.example/"_s })
    {
        page->reportCommit(QUrl(address));
        QCOMPARE(hub.badge(u"one"_s), 0);
        page->reportTitle(nine);
        QCOMPARE(hub.badge(u"one"_s), 0);
        page->reportCommit(home);
        page->reportTitle(three);
        QCOMPARE(hub.badge(u"one"_s), 3);
    }
    page->reportTitle(u"name@example.com - Yahoo Mail"_s);
    QCOMPARE(hub.badge(u"one"_s), 0);

    // An app nobody knows about may live anywhere, so its titles are read there, as ever.
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.page(u"two"_s)->reportCommit(QUrl(u"https://chat.other.example/"_s));
    hub.page(u"two"_s)->reportTitle(u"(4) Chat"_s);
    QCOMPARE(hub.badge(u"two"_s), 4);
}

void TestAppHub::countsUnreadInTitles()
{
    Fixture hub;
    Page* page = hub.page(u"one"_s);
    page->reportTitle(u"(3) Chat"_s);
    QCOMPARE(hub.badge(u"one"_s), 3);
    QVERIFY(!hub.app->snapshot().find(u"one"_s)->badgeIsAlerts);
    NotificationSettings off;
    off.badgeEnabled = false;
    hub.app->setServiceNotifications(u"one"_s, off);
    QCOMPARE(hub.badge(u"one"_s), 0);
    hub.app->setServiceNotifications(u"one"_s, {});
    QCOMPARE(hub.badge(u"one"_s), 3);

    // The count belongs to the page: once the app sleeps, nobody keeps it up to date.
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->sleepService(u"one"_s);
    QTRY_VERIFY(!hub.page(u"one"_s));
    QTRY_COMPARE(hub.badge(u"one"_s), 0);
    QTRY_VERIFY(hub.log.released.contains(u"one"_s));
}

/** The number in Facebook's titles has its own notifications in it. */
void TestAppHub::messengerCountsOnlyItsAlerts()
{
    Fixture hub([](HubConfig& config)
    {
        for (Service& own : config.services) { if (own.id == u"messenger"_s) { own.enabled = true; } }
        config.settings.activeServiceId = u"messenger"_s;
    });
    Page* page = hub.page(u"messenger"_s);
    const QUrl home(u"https://www.facebook.com/messages/"_s);
    page->reportCommit(home);
    page->reportTitle(u"(3) Messenger | Facebook"_s);
    QCOMPARE(hub.badge(u"messenger"_s), 0);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    page->reportTitle(u"(4) Messenger | Facebook"_s);
    QCOMPARE(hub.badge(u"messenger"_s), 0);
    hub.notify(u"messenger"_s, home);
    QCOMPARE(hub.badge(u"messenger"_s), 1);
    QVERIFY(hub.app->snapshot().find(u"messenger"_s)->badgeIsAlerts);
}

void TestAppHub::showsWhereThePageReallyIs()
{
    Fixture hub;
    Page* page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    QVERIFY(!hub.app->snapshot().find(u"one"_s)->pageIsForeign);
    page->reportCommit(QUrl(u"https://accounts.google.com/signin"_s)); // On the way to signing in.
    QVERIFY(!hub.app->snapshot().find(u"one"_s)->pageIsForeign);

    // A link has led to a copy of the sign-in page.
    page->reportCommit(QUrl(u"https://one-example.com.evil.example/signin"_s));
    QCOMPARE(hub.app->snapshot().find(u"one"_s)->pageOrigin, QUrl(u"https://one-example.com.evil.example"_s));
    QVERIFY(hub.app->snapshot().find(u"one"_s)->pageIsForeign);
    const auto says = [&](QLatin1StringView text)
    {
        for (const Label* label : hub.app->mainWindow()->findChildren<Label*>())
        {
            if (label->isVisible() && label->text().contains(text)) { return true; }
        }
        return false;
    };
    QTRY_VERIFY(says("This page is on one-example.com.evil.example, which is not part of one's own site."_L1));
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(!says("This page is on"_L1));
    hub.app->selectService(u"one"_s);
    QTRY_VERIFY(says("This page is on"_L1));
    page->reportCommit(OneHome);
    QTRY_VERIFY(!says("This page is on"_L1));
}

/** For a moment it is still in the window, below the page that is on show now. That one must not even blink. */
void TestAppHub::aPageThatGaveWayClosesUnseen()
{
    struct Blinks : QObject
    {
        bool eventFilter(QObject*, QEvent* event) override { count += event->type() == QEvent::Hide; return false; }
        int count = 0;
    } blinks;
    Fixture hub;
    for (const QString& id : { u"one"_s, u"two"_s })
    {
        hub.app->selectService(id);
        QTRY_VERIFY(hub.page(id));
        hub.page(id)->reportCommit(hub.page(id)->url());
        QTRY_VERIFY(hub.page(id)->widget()->isVisible());
    }
    QWidget* const shown = hub.page(u"two"_s)->widget();
    shown->installEventFilter(&blinks);
    QVERIFY(hub.app->mainWindow()->isAncestorOf(hub.page(u"one"_s)->widget()));
    hub.app->sleepService(u"one"_s);
    QTRY_VERIFY(!hub.page(u"one"_s));
    Fixture::settle();
    QVERIFY(shown->isVisible());
    QCOMPARE(blinks.count, 0);

    // The one on show does leave the window when it closes.
    hub.app->setServiceEnabled(u"two"_s, false);
    QTRY_VERIFY(!hub.page(u"two"_s));
    QCOMPARE(blinks.count, 1);
}

void TestAppHub::downloadsKeepAnAppAwake()
{
    Fixture hub;
    const QString path = hub.app->downloadPath(*hub.page(u"one"_s), u"report.pdf"_s);
    QCOMPARE(path, hub.folder.filePath(u"downloads/report.pdf"_s));
    hub.app->selectService(u"two"_s);
    hub.app->sleepService(u"one"_s);
    Fixture::settle();
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.app->services().state(u"one"_s).protection, Protection::Popup);

    hub.app->downloadFinished(*hub.page(u"one"_s), path, true);
    QTRY_VERIFY(hub.app->services().state(u"one"_s).protection != Protection::Popup);
    hub.app->sleepService(u"one"_s);
    QTRY_VERIFY(!hub.page(u"one"_s));

    // A page that goes away in the middle of a download does not stay protected for ever.
    hub.app->downloadPath(*hub.page(u"two"_s), u"a.bin"_s);
    hub.app->setServiceEnabled(u"two"_s, false);
    QTRY_VERIFY(!hub.page(u"two"_s));
    Fixture::settle();
    hub.app->setServiceEnabled(u"two"_s, true);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->selectService(u"three"_s);
    hub.app->sleepService(u"two"_s);
    QTRY_VERIFY(!hub.page(u"two"_s));
}

void TestAppHub::saysWhyADownloadFailed_data()
{
    QTest::addColumn<DownloadProblem>("problem");
    QTest::addColumn<QString>("text");
    QTest::newRow("unknown") << DownloadProblem::Unknown << u"The download of a.txt failed."_s;
    QTest::newRow("connection") << DownloadProblem::ConnectionLost << u"The download of a.txt failed. The connection was lost."_s;
    QTest::newRow("disk") << DownloadProblem::DiskFull << u"The download of a.txt failed. The disk is full."_s;
    QTest::newRow("folder") << DownloadProblem::NotWritable << u"The download of a.txt failed. The folder cannot be written to."_s;
}

void TestAppHub::saysWhyADownloadFailed()
{
    QFETCH(DownloadProblem, problem);
    QFETCH(QString, text);
    Fixture hub;
    const QString path = hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s);
    QVERIFY(!path.isEmpty());
    hub.app->downloadFinished(*hub.page(u"one"_s), path, false, problem);
    QCOMPARE(hub.message(), text);
}

void TestAppHub::saysThatADownloadWasRefused()
{
    {
        Fixture hub;
        Page& page = *hub.page(u"one"_s);
        QStringList paths;
        const DownloadOrigin own { OneHome, false, {} };
        for (int i = 0; i < 40; ++i)
        {
            if (const QString path = hub.app->downloadPath(page, u"a.txt"_s, own); !path.isEmpty()) { paths.append(path); }
        }
        QCOMPARE(paths.size(), 30);
        QCOMPARE(hub.message(), u"A download from one was refused. Too many started at once. Try again in a moment."_s);
        // A page that goes on says nothing new.
        hub.app->mainWindow()->findChild<Messages*>()->dismiss();
        QCOMPARE(hub.app->downloadPath(page, u"a.txt"_s, own), QString());
        QCOMPARE(hub.message(), QString());
    }
#ifndef Q_OS_WIN
    if (::geteuid() != 0) // Root may write everywhere.
    {
        Fixture hub;
        const QString downloads = hub.folder.filePath(u"downloads"_s);
        QVERIFY(QFile::setPermissions(downloads, QFile::ReadOwner | QFile::ExeOwner));
        QCOMPARE(hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s), QString());
        QCOMPARE(hub.message(), u"A download from one was refused. The folder cannot be written to."_s);
        QVERIFY(QFile::setPermissions(downloads, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
#endif
    // A folder that can't be made, because a file is in the way.
    Fixture hub({}, false, false, [](HubOptions& options) { options.downloadFolder = options.dataFolder + u"/hub-config.json/downloads"_s; });
    QCOMPARE(hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s), QString());
    QCOMPARE(hub.message(), u"A download from one was refused. The folder cannot be written to."_s);
}

void TestAppHub::aPageSavesOneFileWithoutAClick()
{
    Fixture hub;
    const QUrl stranger(u"https://ads.example/a.exe"_s);
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    int started = 0;
    const DownloadOrigin unasked { stranger, true, [&]() { ++started; } };
    const auto save = [&](const DownloadOrigin& from) { return !hub.app->downloadPath(*page, u"a.exe"_s, from).isEmpty(); };
    QVERIFY(save(unasked));
    QCOMPARE(hub.message(), QString());
    for (int i = 0; i < 3; ++i) { QVERIFY(!save(unasked)); }
    QCOMPARE(hub.message(), u"one wants to save more files from ads.example."_s);
    QCOMPARE(started, 0);
    // One yes is for those that wait and for what follows from there, however much it is.
    QVERIFY(hub.pressInMessage(u"Save"_s));
    QCOMPARE(started, 3);
    for (int i = 0; i < 25; ++i) { QVERIFY(save(unasked)); }

    // Nor does it run out: a page may need an hour for all its files.
    DownloadGate gate;
    gate.allow(u"a"_s, u"ads.example"_s);
    for (int i = 0; i < 25; ++i) { QVERIFY(gate.admit(u"a"_s, u"ads.example"_s, true, i * 3600000)); }

    // It was for that page.
    page->reportCommit(OneHome);
    QVERIFY(save(unasked));
    QVERIFY(!save(unasked));
    page->reportCommit(OneHome);
    QVERIFY(hub.pressInMessage(u"Save"_s));
    QCOMPARE(started, 3);
    QVERIFY(save(unasked));
    QVERIFY(!save(unasked));
}

/** The line names one site, so the yes is for no other. */
void TestAppHub::aYesIsForTheSiteInTheLine()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    QStringList started;
    const auto save = [&](const QString& address)
    {
        return !hub.app->downloadPath(*page, u"a.bin"_s, { QUrl(address), true, [&started, address]() { started.append(address); } }).isEmpty();
    };
    // A stranger does not use up what the app itself may save.
    const QString ads = u"https://ads.example/a"_s;
    const QString own = u"https://files.one.example.com/a"_s;
    QVERIFY(save(ads) && save(own));
    QVERIFY(!save(ads));
    QCOMPARE(hub.message(), u"one wants to save more files from ads.example."_s);
    QVERIFY(!save(own));
    QCOMPARE(hub.message(), u"one wants to save more files from files.one.example.com."_s);
    QVERIFY(!save(u"https://cdn.ads.example/b"_s) && !save(u"https://third.example/c"_s));
    QCOMPARE(hub.message(), u"one wants to save more files from third.example."_s);
    QVERIFY(started.isEmpty());

    QVERIFY(hub.pressInMessage(u"Save"_s));
    QCOMPARE(started, QStringList(u"https://third.example/c"_s));
    QVERIFY(hub.pressInMessage(u"Save"_s));
    QCOMPARE(started.mid(1), QStringList(own));
    QVERIFY(save(own) && !save(ads));
    // All hosts of a site are one.
    QVERIFY(hub.pressInMessage(u"Save"_s));
    QCOMPARE(started.mid(2), QStringList({ ads, u"https://cdn.ads.example/b"_s, ads }));
    QVERIFY(save(u"https://more.ads.example/d"_s));
}

/** The line goes by itself after a while. Whoever was elsewhere then finds it when he comes back. */
void TestAppHub::waitingFilesAreOfferedAgain()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    QWidget* const window = hub.app->mainWindow();
    auto* const messages = window->findChild<Messages*>();
    const auto save = [&]() { return !hub.app->downloadPath(*page, u"a.bin"_s, { QUrl(u"https://ads.example/a"_s), true, {} }).isEmpty(); };
    const QString line = u"one wants to save more files from ads.example."_s;
    QWidget other;
    other.show();
    if (QGuiApplication::platformName() == "offscreen"_L1) { other.activateWindow(); }
    QTRY_VERIFY(other.isActiveWindow() || (other.activateWindow(), false));
    QVERIFY(save() && !save());
    QCOMPARE(hub.message(), line);
    messages->dismiss();
    QCOMPARE(hub.message(), QString());
    window->activateWindow();
    QTRY_COMPARE(hub.message(), line);
    // Once seen it is not said again at each change of windows.
    messages->dismiss();
    other.activateWindow();
    QTRY_VERIFY(!window->isActiveWindow());
    window->activateWindow();
    QTRY_VERIFY(window->isActiveWindow());
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
}

void TestAppHub::filesAfterAClickAreSaved()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    const auto save = [&](const QString& address, bool isUnasked)
    {
        return !hub.app->downloadPath(*page, u"a.bin"_s, { QUrl(address), isUnasked, {} }).isEmpty();
    };
    for (int i = 0; i < 15; ++i) { QVERIFY(save(u"https://files.one.example.com/a"_s, false)); }
    for (int i = 0; i < 10; ++i) { QVERIFY(save(u"https://cdn.example/a"_s, false)); }
    QCOMPARE(hub.message(), QString());

    // A frame of a stranger does not say that it was not meant by the clicks, so there is an end to it.
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    Page* const other = hub.page(u"two"_s);
    hub.app->selectService(u"one"_s);
    other->reportCommit(QUrl(u"https://two.example.com/"_s));
    int saved = 0;
    for (int i = 0; i < 28; ++i) { saved += hub.app->downloadPath(*other, u"a.bin"_s, { QUrl(u"https://cdn.example/a"_s), false, {} }).isEmpty() ? 0 : 1; }
    QCOMPARE(saved, 20);
    // The app is not on screen. It says so when it is.
    QCOMPARE(hub.message(), QString());
    hub.app->selectService(u"two"_s);
    QTRY_COMPARE(hub.message(), u"two wants to save more files from cdn.example."_s);
    // What the page has made itself is its own.
    QVERIFY(!hub.app->downloadPath(*other, u"b.bin"_s, { QUrl(u"blob:https://two.example.com/3f"_s), false, {} }).isEmpty());
    QVERIFY(hub.app->downloadPath(*other, u"b.bin"_s, { QUrl(u"blob:https://cdn.example/3f"_s), false, {} }).isEmpty());
}

/** Edge asks by itself, and says for which site. */
void TestAppHub::edgeAsksAboutMoreFiles()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    QList<bool> answers;
    const auto ask = [&](const QString& origin) { hub.app->moreDownloads(*page, QUrl(origin), [&](bool yes) { answers.append(yes); }); };
    ask(u"https://one.example.com"_s);
    QCOMPARE(answers, QList<bool> { true });
    ask(u"https://ads.example"_s);
    QCOMPARE(answers.size(), 1);
    QCOMPARE(hub.message(), u"one wants to save more files from ads.example."_s);
    page->reportCommit(OneHome);
    QCOMPARE(answers, (QList<bool> { true, false }));
    // A yes is good for the next time Edge asks.
    ask(u"https://third.example"_s);
    QCOMPARE(answers.size(), 2);
    QVERIFY(hub.pressInMessage(u"Save"_s));
    ask(u"https://third.example"_s);
    QCOMPARE(answers, (QList<bool> { true, false, true, true }));
}

void TestAppHub::savedFilesNameTheirSender()
{
#ifdef COMMSHUB_DBUS
    const bool hasBus = QDBusConnection::sessionBus().isConnected();
    NotificationServer server(false);
    Fixture hub({}, false, hasBus);
#else
    Fixture hub;
#endif
    struct Case { const char* url; const char* text; };
    for (const Case& one : { Case { "https://files.example/a", "Downloaded a.txt from files.example." },
                             Case { "blob:https://m\u00fcller.example/a", "Downloaded a.txt from xn--mller-kva.example." },
                             Case { "data:text/plain,a", "Downloaded a.txt." } })
    {
        const QString path = hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s, { QUrl(QString::fromUtf8(one.url)), false, {} });
        hub.app->downloadFinished(*hub.page(u"one"_s), path, true);
        QCOMPARE(hub.message(), QString::fromUtf8(one.text));
    }
#ifdef COMMSHUB_DBUS
    if (!hasBus) { return; }
    QTRY_COMPARE(server.bodies.size(), 3);
    QCOMPARE(server.bodies, QStringList({ words::savedFile(u"a.txt"_s, u"files.example"_s), words::savedFile(u"a.txt"_s, u"xn--mller-kva.example"_s),
                                          words::savedFile(u"a.txt"_s, {}) }));
#endif
}

void TestAppHub::aPopupsDownloadOutlivesIt()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    // An attachment that opens in a window of its own, which closes as soon as the download has begun.
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/file"_s));
    QVERIFY(popup);
    const QString path = hub.app->downloadPath(*popup, u"report.pdf"_s);
    QCOMPARE(path, hub.folder.filePath(u"downloads/report.pdf"_s));
    hub.app->closeRequested(*popup);
    QTRY_VERIFY(!popup);
    Fixture::settle();

    // The app stays awake, the name stays taken, and the end is reported.
    hub.app->selectService(u"two"_s);
    hub.app->sleepService(u"one"_s);
    Fixture::settle();
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.app->services().state(u"one"_s).protection, Protection::Popup);
    const QString second = hub.app->downloadPath(*hub.page(u"one"_s), u"report.pdf"_s);
    QCOMPARE(second, hub.folder.filePath(u"downloads/report (1).pdf"_s));
    hub.app->downloadFinished(*hub.page(u"one"_s), second, true);
    hub.app->downloadFinished(*hub.page(u"one"_s), path, false);
    QCOMPARE(hub.message(), u"The download of report.pdf failed."_s);
    QTRY_VERIFY(hub.app->services().state(u"one"_s).protection != Protection::Popup);
    hub.app->sleepService(u"one"_s);
    QTRY_VERIFY(!hub.page(u"one"_s));

    // An engine that says nothing more must not keep the app awake for ever. The name stays taken all the same.
    hub.log.reportsOrphanedDownloads = false;
    hub.page(u"two"_s)->reportCommit(QUrl(u"https://two.example.com/"_s));
    popup = hub.popup(u"two"_s, QUrl(u"https://two.example.com/file"_s));
    QVERIFY(popup);
    QCOMPARE(hub.app->downloadPath(*popup, u"other.pdf"_s), hub.folder.filePath(u"downloads/other.pdf"_s));
    hub.app->closeRequested(*popup);
    QTRY_VERIFY(!popup);
    QCOMPARE(hub.app->downloadPath(*hub.page(u"two"_s), u"other.pdf"_s), hub.folder.filePath(u"downloads/other (1).pdf"_s));
    hub.app->downloadFinished(*hub.page(u"two"_s), hub.folder.filePath(u"downloads/other (1).pdf"_s), true);
    hub.app->selectService(u"three"_s);
    hub.app->sleepService(u"two"_s);
    QTRY_VERIFY(!hub.page(u"two"_s));
}

void TestAppHub::saveAsNamesTheAppAndNeedsItOnScreen()
{
    Fixture hub([](HubConfig& config) { config.settings.askWhereToSave = true; });
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    QStringList titles;
    QTimer watch;
    connect(&watch, &QTimer::timeout, this, [&]()
    {
        for (QWidget* widget : QApplication::allWidgets())
        {
            if (auto* box = qobject_cast<QFileDialog*>(widget)) { titles.append(box->windowTitle()); box->reject(); return; }
        }
    });
    watch.start(20);
    // In the background there is no box: it would look like the box of the app on screen.
    QCOMPARE(hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s), hub.folder.filePath(u"downloads/a.txt"_s));
    QCOMPARE(titles, QStringList());
    QCOMPARE(hub.app->downloadPath(*hub.page(u"two"_s), u"b.txt"_s), QString());
    QCOMPARE(titles, QStringList { u"Save download from two"_s });
}

void TestAppHub::saveAsCanBeCancelled()
{
    Fixture hub([](HubConfig& config) { config.settings.askWhereToSave = true; });
    const auto dialog = []()
    {
        for (QWidget* window : QApplication::topLevelWidgets()) { if (auto* found = qobject_cast<QFileDialog*>(window)) { return found; } }
        QFileDialog* child = nullptr;
        for (QWidget* widget : QApplication::allWidgets()) { if (auto* found = qobject_cast<QFileDialog*>(widget)) { child = found; } }
        return child;
    };
    QTimer::singleShot(50, &*hub.app, [&]() { if (QFileDialog* box = dialog()) { box->reject(); } });
    QCOMPARE(hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s), QString());

    // The app is removed while its Save As box is open. The page must survive until the engine's call has returned.
    QPointer<Page> page = hub.page(u"one"_s);
    bool aliveInside = false;
    QTimer::singleShot(50, &*hub.app, [&]() { hub.app->removeService(u"one"_s, false); });
    QTimer::singleShot(300, &*hub.app, [&]() { aliveInside = !page.isNull(); if (QFileDialog* box = dialog()) { box->reject(); } });
    hub.inLoop([&]() { page->during([&]() { hub.app->downloadPath(*page, u"b.txt"_s); }); });
    QVERIFY(aliveInside);
    QTRY_VERIFY(!page);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::savesApps()
{
    Fixture hub;
    ServiceDraft draft;
    draft.name = u"  "_s;
    draft.address = u"chat.example.net"_s;
    QVERIFY(!hub.app->saveService(draft).isEmpty());
    draft.name = u"New   chat"_s;
    draft.address = u"file:///etc/passwd"_s;
    QVERIFY(!hub.app->saveService(draft).isEmpty());
    const qsizetype before = hub.app->config().config().services.size();

    draft.address = u"chat.example.net"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    const Service added = hub.app->config().config().services.last();
    QCOMPARE(hub.app->config().config().services.size(), before + 1);
    QCOMPARE(added.name, u"New chat"_s);
    QCOMPARE(added.url, QUrl(u"https://chat.example.net/"_s));
    QCOMPARE(hub.app->config().config().settings.activeServiceId, added.id);
    QTRY_VERIFY(hub.page(added.id));

    // Editing keeps the identity, and with it the session.
    draft.id = added.id;
    draft.name = u"Renamed"_s;
    draft.address = u"https://chat.example.net/"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    QCOMPARE(hub.app->config().config().services.size(), before + 1);
    QCOMPARE(hub.app->config().config().services.last().name, u"Renamed"_s);
    draft.id = u"gone"_s;
    QVERIFY(!hub.app->saveService(draft).isEmpty());
}

void TestAppHub::removesApps()
{
    Fixture hub;
    QPointer<Page> page = hub.page(u"one"_s);
    hub.app->removeService(u"one"_s, true);
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"two"_s);
    QCOMPARE(hub.log.deleted, QStringList { u"one"_s });
    QTRY_VERIFY(!page);
    // The engine may take its time, even longer than the app lives.
    hub.app.reset();
    QVERIFY(hub.log.answerDeletion);
    hub.log.answerDeletion(false);

    ConfigStore store(hub.folder.path(), {});
    store.load();
    for (const Service& service : store.config().services) { QVERIFY(service.id != "one"_L1); }
}

void TestAppHub::hidesBuiltInApps()
{
    Fixture hub;
    const Service builtIn = hub.app->config().config().services.first();
    QVERIFY(builtIn.builtIn);
    hub.app->setServiceEnabled(builtIn.id, true);
    hub.app->removeService(builtIn.id, true);
    const Service after = hub.app->config().config().services.first();
    QCOMPARE(after.id, builtIn.id);
    QVERIFY(!after.enabled);
    QVERIFY(hub.log.deleted.isEmpty());
}

/** One press on its button starts it. Nothing is loaded for it, and the open app stays the open one. */
void TestAppHub::anotherProgramIsOnlyStarted()
{
    const QString id = u"program:wechat"_s;
    Fixture hub;
    hub.installed = FoundProgram { u"/opt/wechat/wechat"_s, {}, u"/opt/wechat"_s };
    hub.app->openProgram(id);                               // It has no button yet.
    QVERIFY(hub.started.isEmpty());

    hub.app->addProgram(id);
    QCOMPARE(hub.message(), u"Added WeChat."_s);
    QCOMPARE(hub.app->config().config().programs, (QList<ProgramEntry> { { u"wechat"_s, int(hub.app->config().config().services.size()) } }));
    QVERIFY(hub.started.isEmpty());                         // Adding is not opening.
    const int unread = rail::unread(hub.app->snapshot());

    // With the number that it has in the rail, like an app.
    Page* const page = hub.page(u"one"_s);
    QVERIFY(hub.app->keyPressed(*page, Qt::Key_4, Qt::ControlModifier, false));
    QTRY_COMPARE(hub.started, QStringList { u"/opt/wechat/wechat"_s });
    QCOMPARE(hub.message(), u"Opening WeChat…"_s);
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);
    QCOMPARE(hub.app->services().loadedIds(), QStringList { u"one"_s });
    QCOMPARE(rail::unread(hub.app->snapshot()), unread);
    QVERIFY(hub.launched.isEmpty());

    // From app to app one passes it by, since nothing of it could be shown. Forward from the last one is the first one.
    hub.app->selectService(u"three"_s);
    QTRY_VERIFY(hub.page(u"three"_s));
    QVERIFY(hub.app->keyPressed(*hub.page(u"three"_s), Qt::Key_Tab, Qt::ControlModifier, false));
    QTRY_COMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);
    QCOMPARE(hub.started.size(), 1);

    hub.app->removeProgram(id);
    QVERIFY(hub.app->config().config().programs.isEmpty());
    hub.app->addProgram(u"program:other"_s);                // Only what the source code names.
    hub.app->addProgram(u"/bin/sh"_s);
    QVERIFY(hub.app->config().config().programs.isEmpty());
}

void TestAppHub::aProgramThatIsNotThere()
{
    const QString id = u"program:wechat"_s;
    Fixture hub(withoutApps);
    hub.app->addProgram(id);                                // The button comes all the same: it may be installed later.
    QCOMPARE(hub.message(), u"Added WeChat, but it is not installed on this computer."_s);
    QCOMPARE(hub.app->config().config().programs.size(), 1);
    QVERIFY(hub.launched.isEmpty());                        // The browser opens for a press only.
    QVERIFY(QTest::qWaitFor([&] { return hub.pressInMessage(u"Get WeChat"_s); }));
    QCOMPARE(hub.launched, QList<QUrl> { programs::byId(id)->page });
    QVERIFY(hub.launched.first().scheme() == "https"_L1);

    QTRY_VERIFY(!hub.pressInMessage(u"Get WeChat"_s));     // The line is done with.
    hub.launched.clear();
    hub.app->openProgram(id);                               // A press on the button says the same.
    QCOMPARE(hub.message(), u"WeChat is not installed on this computer."_s);
    QVERIFY(QTest::qWaitFor([&] { return hub.pressInMessage(u"Get WeChat"_s); }));
    QCOMPARE(hub.launched.size(), 1);
    QVERIFY(hub.started.isEmpty());

    // Meanwhile it is installed, but does not start. The next press tries again at once, and then the old line is over.
    hub.app->openProgram(id);
    QCOMPARE(hub.message(), u"WeChat is not installed on this computer."_s);
    hub.installed = FoundProgram { u"/usr/bin/wechat"_s, {}, u"/"_s };
    hub.programStarts = false;
    hub.app->openProgram(id);
    QTRY_COMPARE(hub.started.size(), 1);
    QCOMPARE(hub.message(), u"WeChat could not be started."_s);
    hub.programStarts = true;
    hub.app->openProgram(id);
    QTRY_COMPARE(hub.started.size(), 2);
    QCOMPARE(hub.message(), u"Opening WeChat…"_s);
    QCOMPARE(hub.log.views.created, 0);
}

void TestAppHub::aProgramIsStartedOncePerPress()
{
    Fixture hub(withoutApps);
    hub.installed = FoundProgram { u"/usr/bin/wechat"_s, {}, u"/"_s };
    hub.app->addProgram(u"program:wechat"_s);
    for (int press = 0; press < 5; ++press) { hub.app->openProgram(u"program:wechat"_s); }
    Fixture::settle();
    QCOMPARE(hub.started.size(), 1);
    // Somebody who sees nothing yet presses again. That says that it is on its way, and does not start a second one.
    hub.app->mainWindow()->findChild<Messages*>()->dismiss();
    QTest::qWait(2500);
    hub.app->openProgram(u"program:wechat"_s);
    QCOMPARE(hub.message(), u"Opening WeChat…"_s);
    Fixture::settle();
    QCOMPARE(hub.started.size(), 1);
    QTest::qWait(2700);
    hub.app->openProgram(u"program:wechat"_s);              // It is asked to show its window again.
    QTRY_COMPARE(hub.started.size(), 2);
    QCOMPARE(hub.log.views.created, 0);
}

void TestAppHub::aProgramKeepsItsPlaceInTheRail()
{
    Fixture hub;
    hub.app->addProgram(u"program:wechat"_s);
    const auto order = [&] { return format::railIds(hub.app->snapshot()).join(u' '); };
    QCOMPARE(order(), u"one two three program:wechat"_s);
    QStringList next;
    for (const Service& service : hub.app->config().config().services)
    {
        if (service.id == "three"_L1) { next.append(u"program:wechat"_s); }
        next.append(service.id);
    }
    hub.app->reorderServices(next);
    QCOMPARE(order(), u"one two program:wechat three"_s);
    hub.app->removeService(u"one"_s, true);
    QCOMPARE(order(), u"two program:wechat three"_s);
    hub.app->removeService(u"three"_s, true);
    QCOMPARE(order(), u"two program:wechat"_s);

    ConfigStore store(hub.folder.path(), {});
    hub.app.reset();
    store.load();
    QCOMPARE(store.config().programs, (QList<ProgramEntry> { { u"wechat"_s, int(store.config().services.size()) } }));
}

/** It lies above every other window, also above the one that is asked for. */
void TestAppHub::theDockStepsAsideForAnotherProgram()
{
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { withoutApps(config); config.settings.windowMode = WindowMode::Dock; }, false, false,
                [&](HubOptions& options) { offerDock(options, stage); });
    hub.installed = FoundProgram { u"/usr/bin/wechat"_s, {}, u"/"_s };
    hub.app->addProgram(u"program:wechat"_s);
    hub.app->reveal();
    const qsizetype open = stage->last().size();
    QVERIFY(open > 1);
    hub.programStarts = false;
    hub.app->openProgram(u"program:wechat"_s);
    QTRY_COMPARE(hub.started.size(), 1);
    QTest::qWait(1500);
    QCOMPARE(stage->last().size(), open);                   // It has to say why nothing came.
    hub.programStarts = true;
    hub.app->openProgram(u"program:wechat"_s);
    QTRY_COMPARE(hub.started.size(), 2);
    QTest::qWait(QApplication::doubleClickInterval());
    QCOMPARE(stage->last().size(), open);                   // The second half of a double click would go to what is behind it.
    QTRY_COMPARE(stage->last().size(), 1);

    // Too early for another start, but the dock is in the way as before.
    hub.app->reveal();
    QCOMPARE(stage->last().size(), open);
    hub.app->openProgram(u"program:wechat"_s);
    QTRY_COMPARE(stage->last().size(), 1);
    QCOMPARE(hub.started.size(), 2);
    QCOMPARE(hub.log.views.created, 0);
}

/** Whoever has gone on to an app in that second still has the dock before him. */
void TestAppHub::theDockStaysForAnApp()
{
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    hub.installed = FoundProgram { u"/usr/bin/wechat"_s, {}, u"/"_s };
    hub.app->addProgram(u"program:wechat"_s);
    hub.app->reveal();
    const qsizetype open = stage->last().size();
    hub.app->openProgram(u"program:wechat"_s);
    QTRY_COMPARE(hub.started.size(), 1);
    hub.app->selectService(u"two"_s);
    QTest::qWait(1500);
    QCOMPARE(stage->last().size(), open);
}

void TestAppHub::asksBeforeClosingPopupsForSleep()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    hub.app->selectService(u"two"_s);
    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QVERIFY(popup);

    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Close windows and sleep"_s));
    QTRY_VERIFY(!popup);
    QTRY_VERIFY(!hub.page(u"one"_s));
    QTRY_COMPARE(hub.app->services().state(u"one"_s).status, ServiceStatus::Sleeping);
}

void TestAppHub::refusesSleepInACall()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->selectService(u"two"_s);
    hub.page(u"one"_s)->guest = { true, false, 1, false };
    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(hub.message(), u"one can't sleep right now: it is in a call or sharing."_s);
    QVERIFY(hub.page(u"one"_s));
    hub.page(u"one"_s)->guest = { true, true, 0, false };
    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(hub.message(), u"one can't sleep right now: it holds an unsent message."_s);

    // With a window open there is a question first. Its windows stay when the app does.
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    hub.app->selectService(u"two"_s);
    const auto agree = [&]
    {
        hub.app->sleepService(u"one"_s);
        QTRY_COMPARE(openQuestions().size(), 1);
        QVERIFY(press(u"Close windows and sleep"_s));
    };
    hub.page(u"one"_s)->guest = { true, false, 2, false };
    agree();
    QTRY_COMPARE(hub.message(), u"one can't sleep right now: it is in a call or sharing."_s);
    QVERIFY(popup);
    hub.page(u"one"_s)->guest = {};                         // Silent, it still holds what it said before.
    agree();
    QTRY_COMPARE(hub.message(), u"one can't sleep right now: it holds an unsent message."_s);
    Fixture::settle();
    QVERIFY(popup);
    hub.page(u"one"_s)->guest = { true, false, 0, false };
    popup->guest = { true, false, 1, false };
    agree();
    QTRY_COMPARE(hub.message(), u"one can't sleep right now: one of its windows is in a call or sharing."_s);
    QVERIFY(popup);
    popup->guest = { true, false, 0, false };
    agree();
    QTRY_VERIFY(!popup);
    QTRY_VERIFY(!hub.page(u"one"_s));
}

void TestAppHub::refusesSleepWithAnUnsavedPopup()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/compose"_s));
    popup->guest = { true, true, 0, false };
    hub.app->selectService(u"two"_s);
    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Close windows and sleep"_s));
    Fixture::settle();
    QVERIFY(popup);
    QVERIFY(hub.page(u"one"_s));

    // The app may end while a window still owes its answer.
    popup->reply = test::FakeWebView::Reply::Later;
    hub.app->sleepService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Close windows and sleep"_s));
    QTRY_COMPARE(hub.log.views.unanswered.size(), 1);
    hub.app.reset();
    hub.log.views.unanswered.first()({ true, false, 0, false });
}

void TestAppHub::quittingAsksOnlyWhenSomethingWouldBeLost()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.quits, 1);

    hub.page(u"one"_s)->guest = { true, true, 0, false };
    hub.page(u"two"_s)->guest = { true, false, 1, true };
    Page* popup = hub.popup(u"two"_s, QUrl(u"https://two.example.com/call"_s));
    QVERIFY(popup);
    popup->guest = { true, false, 1, false };
    const QString path = hub.app->downloadPath(*hub.page(u"two"_s), u"a.bin"_s);
    QVERIFY(!path.isEmpty());
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 1);
    const Box* question = openQuestions().first();
    QCOMPARE(question->text(), u"Quit Comms Hub?"_s);
    // What cannot come back first, and nothing twice.
    QCOMPARE(question->detail(), u"two is in a call or sharing.\none holds an unsent message.\nA download is running."_s);
    QCOMPARE(question->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(hub.quits, 1);
    QCOMPARE(hub.app->popupCount(u"two"_s), 1);

    hub.page(u"one"_s)->guest = {};
    hub.page(u"two"_s)->guest = { true, false, 0, true };
    popup->guest = { true, false, 0, false };
    hub.app->downloadFinished(*hub.page(u"two"_s), path, true);
    // The window's own cross means quitting too when there is no tray.
    hub.app->mainWindow()->close();
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->detail(), u"two says it has something unsaved."_s);
    QVERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(press(u"Quit"_s));
    QTRY_COMPARE(hub.quits, 2);
}

void TestAppHub::aHungFrameHidesNothingWhenQuitting()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.page(u"one"_s)->guest = { false, true, 0, false };  // One frame hangs, another holds a mail.
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->detail(), u"one holds an unsent message."_s);
    QVERIFY(press(u"Cancel"_s));
    hub.page(u"one"_s)->guest = {};                         // Nothing heard is no reason to ask.
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.quits, 1);
}

/** The list of apps says "unsent message", and the page is too slow to say it once more. */
void TestAppHub::quittingRemembersWhatASlowPageHolds()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->selectService(u"two"_s);
    for (const auto& [guest, words] : { std::pair(GuestState { true, true, 0, false }, u"one holds an unsent message."_s),
                                        std::pair(GuestState { true, false, 0, true }, u"one says it has something unsaved."_s) })
    {
        hub.page(u"one"_s)->guest = guest;
        hub.app->sleepService(u"one"_s);
        QTRY_VERIFY(hub.message().startsWith(u"one can't sleep right now"_s));
        hub.page(u"one"_s)->guest = {};
        hub.app->quit();
        QCOMPARE(openQuestions().size(), 1);
        QCOMPARE(openQuestions().first()->detail(), words);
        QVERIFY(press(u"Cancel"_s));
        Fixture::settle();
        QCOMPARE(hub.quits, 0);
    }

    // Its own word counts more, and so does the page that came after it.
    hub.page(u"one"_s)->guest = { true, false, 0, false };
    hub.app->quit();
    QCOMPARE(hub.quits, 1);
    hub.page(u"one"_s)->guest = {};
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.quits, 2);
}

/** It stands still behind its box, perhaps "Leave this page?", and cannot say what it holds. */
void TestAppHub::quittingAsksWhenAPageWaitsForAnAnswer()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.page(u"one"_s)->guest = { .heldByBox = true };
    hub.app->quit();
    QCOMPARE(hub.quits, 0);
    QCOMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->detail(), u"one is waiting for an answer."_s);
    QVERIFY(press(u"Cancel"_s));

    hub.page(u"one"_s)->guest = { .draft = true, .heldByBox = true };
    hub.app->quit();
    QCOMPARE(openQuestions().first()->detail(), u"one holds an unsent message."_s);
    QVERIFY(press(u"Cancel"_s));

    hub.page(u"one"_s)->guest = { .answered = true, .heldByBox = true }; // It has gone on since.
    hub.app->quit();
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.quits, 1);
}

void TestAppHub::quittingWaitsForNoPage()
{
    Fixture hub;
    hub.page(u"one"_s)->reply = test::FakeWebView::Reply::Later;
    hub.app->quit();
    hub.app->quit();
    QCOMPARE(hub.quits, 0);
    QCOMPARE(hub.log.views.unanswered.size(), 1); // Asked once.
    hub.log.views.unanswered.takeFirst()({}); // What an engine says for a page that hangs.
    QCOMPARE(hub.quits, 1);
    QCOMPARE(openQuestions().size(), 0);

    // Not a word, as from a page that is destroyed meanwhile.
    hub.app->quit();
    QTRY_COMPARE_WITH_TIMEOUT(hub.quits, 2, 6000);
    hub.log.views.unanswered.takeFirst()({ true, true, 0, false }); // Far too late.
    Fixture::settle();
    QCOMPARE(hub.quits, 2);
    QCOMPARE(openQuestions().size(), 0);

    // The app may end before the answer.
    hub.app->quit();
    hub.app.reset();
    hub.log.views.unanswered.takeFirst()({ true, true, 0, false });
    QCOMPARE(hub.quits, 2);
}

void TestAppHub::aQuestionAboutLeavingComesOnceAndIsSeen()
{
    Fixture hub;
    hub.page(u"one"_s)->guest = { true, true, 0, false };
    // Chosen in the tray's menu, with the window hidden or minimised.
    for (const bool minimized : { false, true })
    {
        if (minimized) { hub.app->mainWindow()->showMinimized(); }
        else { hub.app->mainWindow()->hide(); }
        Fixture::settle();
        hub.app->quit();
        QTRY_COMPARE(openQuestions().size(), 1);
        Box* question = openQuestions().first();
        QVERIFY(question->parentWidget() && question->parentWidget()->isVisible() && !question->parentWidget()->isMinimized());
        QCOMPARE(question->parentWidget()->window(), hub.app->mainWindow());
        hub.app->quit();
        hub.app->quit();
        Fixture::settle();
        QCOMPARE(openQuestions(), QList<Box*> { question });
        QVERIFY(press(u"Cancel"_s));
        QTRY_COMPARE(openQuestions().size(), 0);
    }
    QCOMPARE(hub.quits, 0);
}

/** Quit in the tray's menu, while the main window is there but behind another one, or behind its own page in full screen. */
void TestAppHub::theQuestionComesInFrontOfWhatCoversIt()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->guest = { true, true, 0, false };
    page->enterFullScreen();
    QWidget other;
    other.setGeometry(hub.app->mainWindow()->geometry());
    other.show();
    QVERIFY(bringToFront(&other));
    hub.app->quit();
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(!page->inFullScreen);
    QTRY_VERIFY(!other.isActiveWindow());
    QVERIFY(hub.app->mainWindow()->isActiveWindow() || openQuestions().first()->isActiveWindow());

    // The same when it is asked a second time.
    QVERIFY(bringToFront(&other));
    hub.app->quit();
    QTRY_VERIFY(!other.isActiveWindow());
    QCOMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Cancel"_s));
    QCOMPARE(hub.quits, 0);
}

/** An engine that hangs from here on costs no settings. */
void TestAppHub::quittingSavesFirst()
{
    Fixture hub;
    hub.log.holdsWrites = true;
    hub.app->selectService(u"two"_s);
    hub.app->quit();
    QTRY_COMPARE(hub.log.writes, 1);
    QCOMPARE(hub.quits, 0);
    QFile saved(hub.folder.filePath(u"hub-config.json"_s));
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(QJsonDocument::fromJson(saved.readAll())["settings"_L1]["activeServiceId"_L1].toString(), u"two"_s);
    hub.log.answerWrite();
    QCOMPARE(hub.quits, 1);
}

/** A program that hangs on its way out ends all the same. One that does not is gone before. */
void TestAppHub::theEndIsSure()
{
    for (const bool isLonger : { false, true })
    {
        QProcess hanging;
        QElapsedTimer waited;
        waited.start();
        startSelf(hanging, isLonger ? QStringList { u"--hang"_s, u"longer"_s } : QStringList { u"--hang"_s });
        QVERIFY(hanging.waitForFinished(30000));
        QCOMPARE_GE(waited.elapsed(), isLonger ? 3 * HangMs : HangMs);
        QCOMPARE(hanging.exitStatus(), QProcess::NormalExit);
        QCOMPARE(hanging.exitCode(), 0);
        // Starting again after an update on Windows is such an act: also when the end is forced, and never two of them.
        QCOMPARE(hanging.readAllStandardOutput().count("last act"), 1);
    }
}

/** Runs that were ended from outside have left theirs behind, for days. */
void TestAppHub::helpersEndWithTheTest()
{
    QProcess holder;
    startSelf(holder, { u"--holder"_s });
    QVERIFY(holder.waitForReadyRead(20000));
    const qint64 helper = holder.readLine().trimmed().toLongLong();
#ifdef Q_OS_WIN
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(helper));
    const auto letGo = qScopeGuard([process] { CloseHandle(process); });
    const auto isRunning = [process] { return WaitForSingleObject(process, 0) == WAIT_TIMEOUT; };
#else
    const auto isRunning = [helper]
    {
        QFile file(u"/proc/%1/stat"_s.arg(helper));
        const QByteArray stat = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        const char state = stat.mid(stat.lastIndexOf(')') + 2).left(1).append('X').front();
        return state != 'X' && state != 'Z';                // Nobody may have asked how it ended.
    };
#endif
    QVERIFY(helper > 0 && isRunning());
    holder.kill();
    QVERIFY(holder.waitForFinished(5000));
    QTRY_VERIFY(!isRunning());
}

void TestAppHub::aFoldedDockUnfoldsToAsk()
{
    if (QGuiApplication::platformName() != "xcb"_L1 && QGuiApplication::platformName() != "windows"_L1) { QSKIP("needs X11 or Windows"); }
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, true);
    QTRY_VERIFY(hub.page(u"one"_s));
    hub.page(u"one"_s)->guest = { true, false, 1, false };
    hub.app->quit();
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(openQuestions().first()->parentWidget() && openQuestions().first()->parentWidget()->isVisible());
    QVERIFY(press(u"Quit"_s));
    QTRY_COMPARE(hub.quits, 1);
}

void TestAppHub::noPageCanKeepTheQuestionAway()
{
    Fixture hub;
    for (const QString& id : { u"one"_s, u"two"_s })
    {
        hub.app->selectService(id);
        QTRY_VERIFY(hub.page(id));
        hub.page(id)->reportCommit(hub.page(id)->service.url);
        for (int i = 0; i < 5; ++i) { hub.ask(id, QUrl(u"https://%1.example.org/"_s.arg(i)), Permission::Camera); }
    }
    QCOMPARE(openQuestions().size(), 6); // There is no room for more of theirs.
    hub.page(u"one"_s)->guest = { true, true, 0, false };
    const auto leaving = []()
    {
        const QList<Box*> open = openQuestions();
        return std::any_of(open.cbegin(), open.cend(), [](const Box* box) { return box->text() == u"Quit Comms Hub?"_s; });
    };
    QVERIFY(!leaving());
    hub.app->quit();
    QTRY_VERIFY(leaving());
    QVERIFY(press(u"Quit"_s));
    QTRY_COMPARE(hub.quits, 1);
}

void TestAppHub::closingAPopupAsksForWhatItHolds()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.page(u"one"_s)->guest = { true, true, 0, false }; // Stays open, so it is no reason.
    QPointer<Page> popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/a"_s));
    popup->widget()->window()->close();
    QCOMPARE(openQuestions().size(), 0);
    QTRY_VERIFY(!popup);

    popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    popup->guest = { true, false, 2, false };
    QWidget* window = popup->widget()->window();
    window->showMinimized();
    window->close();
    window->close();
    QCOMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Close this window?"_s);
    QCOMPARE(openQuestions().first()->detail(), u"one is in a call or sharing."_s);
    QCOMPARE(openQuestions().first()->parentWidget(), window);
    QVERIFY(window->isVisible() && !window->isMinimized());
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QVERIFY(popup);
    window->close();
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Close"_s));
    QTRY_VERIFY(!popup);
    QCOMPARE(hub.app->popupCount(u"one"_s), 0);

    // The page itself may close its window, also under the question.
    popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    popup->guest = { true, false, 2, false };
    popup->widget()->window()->close();
    QTRY_COMPARE(openQuestions().size(), 1);
    hub.app->closeRequested(*popup);
    QTRY_VERIFY(!popup);
    QTRY_COMPARE(openQuestions().size(), 0);

    // A window that does not answer closes, and one that is gone when the time is up is none any more.
    popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/b"_s));
    popup->reply = test::FakeWebView::Reply::Later;
    popup->widget()->window()->close();
    QCOMPARE(hub.log.views.unanswered.size(), 1);
    hub.app->closeRequested(*popup);
    QTRY_VERIFY(!popup);
    QTest::qWait(1300);
    QCOMPARE(openQuestions().size(), 0);
    hub.log.views.unanswered.clear();
    QVERIFY(hub.page(u"one"_s));
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::hidingAndRemovingAskForWhatIsOpen()
{
    Fixture hub;
    hub.app->setWhenUnused(u"one"_s, WhenUnused::StayAwake);
    const auto one = [&]()
    {
        const QList<Service>& all = hub.app->config().config().services;
        const auto found = std::find_if(all.cbegin(), all.cend(), [](const Service& service) { return service.id == u"one"_s; });
        return found == all.cend() ? Service {} : *found;
    };
    hub.page(u"one"_s)->guest = { true, true, 0, false };
    hub.app->setServiceEnabled(u"one"_s, false);
    QCOMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Hide one?"_s);
    QCOMPARE(openQuestions().first()->detail(), u"one holds an unsent message."_s);
    QVERIFY(one().enabled);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QVERIFY(one().enabled && one().keepAlive && hub.page(u"one"_s));
    hub.app->setServiceEnabled(u"one"_s, false);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Hide"_s));
    QTRY_VERIFY(!one().enabled);
    // Nothing stays open for it. What was chosen for it does stay, and holds again when it is shown.
    QVERIFY(one().keepAlive);
    Fixture::settle();
    QVERIFY(!hub.page(u"one"_s));

    // A download goes on without its page where the engine still tells of it, and counts only where it does not.
    hub.app->setServiceEnabled(u"one"_s, true);
    hub.app->selectService(u"one"_s);
    QTRY_VERIFY(hub.page(u"one"_s));
    QVERIFY(!hub.app->downloadPath(*hub.page(u"one"_s), u"a.bin"_s).isEmpty());
    hub.log.reportsOrphanedDownloads = false;
    hub.app->setServiceEnabled(u"one"_s, false);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->detail(), u"A download is running."_s);
    QVERIFY(press(u"Cancel"_s));
    hub.log.reportsOrphanedDownloads = true;
    hub.app->removeService(u"one"_s, false);
    QCOMPARE(openQuestions().size(), 0);
    QVERIFY(one().id.isEmpty());

    // With its data it takes the download along.
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    QVERIFY(!hub.app->downloadPath(*hub.page(u"two"_s), u"b.bin"_s).isEmpty());
    hub.app->removeService(u"two"_s, true);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Remove two?"_s);
    QVERIFY(hub.log.deleted.isEmpty());
    QVERIFY(press(u"Remove"_s));
    QTRY_COMPARE(hub.log.deleted, QStringList { u"two"_s });
}

void TestAppHub::reloadingABackgroundAppAsksForWhatIsOpen()
{
    Fixture hub;
    hub.app->setWhenUnused(u"one"_s, WhenUnused::StayAwake);
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    const auto reloads = [&] { return hub.page(u"one"_s)->reloads; };
    const auto before = reloads();

    hub.page(u"one"_s)->guest = { true, true, 0, false };
    hub.app->reloadService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Reload one?"_s);
    QCOMPARE(openQuestions().first()->detail(), u"one holds an unsent message."_s);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(reloads(), before);
    hub.app->reloadService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Reload"_s));
    QTRY_COMPARE(reloads(), before + 1);

    // With nothing to lose there is nothing to ask. The app in front asks for itself.
    hub.page(u"one"_s)->guest = { true, false, 0, false };
    hub.app->reloadService(u"one"_s);
    QTRY_COMPARE(reloads(), before + 2);
    QCOMPARE(openQuestions().size(), 0);
}

void TestAppHub::aFormIsSentAgainOnlyWithAYes()
{
    Fixture hub;
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    page->cameFromForm = true;
    const int before = page->reloads;

    // The button, the shortcut and the row in the panel, always with the safe answer first.
    const auto ways = std::to_array<std::function<void()>>({ [&] { hub.app->reload(false); }, [&] { hub.app->reloadService(u"one"_s); },
                                                             [&] { hub.app->keyPressed(*page, Qt::Key_F5, Qt::NoModifier, false); } });
    for (const auto& way : ways)
    {
        way();
        QTRY_COMPARE(openQuestions().size(), 1);
        const Box* const box = openQuestions().first();
        QCOMPARE(box->text(), u"Reload one?"_s);
        QVERIFY(box->detail().contains(u"form"_s));
        QCOMPARE(box->defaultButton()->text(), u"Cancel"_s);
        QCOMPARE(box->buttons().constLast()->text(), u"Reload"_s);
        way();                                              // Pressing it again asks nothing new.
        Fixture::settle();
        QCOMPARE(openQuestions().size(), 1);
        QVERIFY(press(u"Cancel"_s));
        Fixture::settle();
        QCOMPARE(openQuestions().size(), 0);
    }
    QCOMPARE(page->formsSent, QList<bool>());
    hub.app->reload(true);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Reload"_s));
    QTRY_COMPARE(page->formsSent, QList<bool> { true });
    QCOMPARE(page->reloads, before);
    Fixture::settle();
    QCOMPARE(openQuestions().size(), 0);

    // A film would lie over the question.
    page->enterFullScreen();
    hub.app->reload(false);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(!page->inFullScreen);

    // The question is about this page. Nobody says yes to it and gets the form of the next one sent.
    const QPointer<Box> open = openQuestions().first();
    page->reportCommit(OneHome);
    QTRY_VERIFY(!open || !open->isVisible());
    QCOMPARE(page->formsSent.size(), 1);

    // It may lie behind another app, whose reload was asked for in the panel. That app stays in front.
    hub.app->setWhenUnused(u"one"_s, WhenUnused::StayAwake);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->reloadService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Reload one?"_s);
    QVERIFY(press(u"Reload"_s));
    QTRY_COMPARE(page->formsSent, (QList<bool> { true, false }));
    hub.app->reloadService(u"one"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    hub.app->setServiceEnabled(u"one"_s, false);            // With its page goes the question.
    QTRY_VERIFY(!hub.page(u"one"_s));
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::aFormInAWindowIsAskedAboutThere()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    Page* const popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/pay"_s));
    QVERIFY(popup);
    popup->reportCommit(QUrl(u"https://one.example.com/pay"_s));
    popup->cameFromForm = true;
    const auto ask = [&]
    {
        hub.app->keyPressed(*popup, Qt::Key_F5, Qt::NoModifier, false);
        QTRY_COMPARE(openQuestions().size(), 1);
        QCOMPARE(openQuestions().first()->text(), u"Reload this window?"_s);
        QVERIFY(qobject_cast<PopupWindow*>(openQuestions().first()->parentWidget()->window()));
    };
    ask();
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(popup->formsSent, QList<bool>());
    ask();
    QVERIFY(press(u"Reload"_s));
    QTRY_COMPARE(popup->formsSent, QList<bool> { false });
    ask();
    popup->reportCrash(u"gone"_s);
    QTRY_COMPARE(openQuestions().size(), 0);
}

void TestAppHub::aNewAddressWaitsForTheAnswer()
{
    Fixture hub;
    hub.page(u"one"_s)->guest = { true, true, 0, false };
    const auto one = [&]()
    {
        const QList<Service>& all = hub.app->config().config().services;
        return *std::find_if(all.cbegin(), all.cend(), [](const Service& service) { return service.id == u"one"_s; });
    };
    ServiceDraft draft;
    draft.id = u"one"_s;
    draft.name = u"Uno"_s;
    draft.address = u"https://uno.example.com/"_s;
    draft.enabled = true;
    QCOMPARE(hub.app->saveService(draft), QString());
    QCOMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Change the address of Uno?"_s);
    QCOMPARE(one().name, u"Uno"_s); // Costs nothing, so it does not wait.
    QCOMPARE(one().url, OneHome);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(one().url, OneHome);

    QCOMPARE(hub.app->saveService(draft), QString());
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Change it"_s));
    QTRY_COMPARE(one().url, QUrl(draft.address));
    // Hidden in the same box, and with nothing to lose: at once.
    draft.enabled = false;
    QCOMPARE(hub.app->saveService(draft), QString());
    QCOMPARE(openQuestions().size(), 0);
    QVERIFY(!one().enabled);
}

void TestAppHub::theLastWishForAnAppCounts()
{
    Fixture hub;
    const GuestState writing { true, true, 0, false };
    hub.page(u"one"_s)->guest = writing;
    const auto one = [&]()
    {
        const QList<Service>& all = hub.app->config().config().services;
        const auto found = std::find_if(all.cbegin(), all.cend(), [](const Service& service) { return service.id == u"one"_s; });
        return found == all.cend() ? Service {} : *found;
    };
    ServiceDraft draft;
    draft.id = u"one"_s;
    draft.name = u"one"_s;
    draft.address = u"https://uno.example.com/"_s;
    draft.enabled = true;

    // While "Hide" is asked about, the address is changed: the new question takes its place, and its answer is not the old one's.
    hub.app->setServiceEnabled(u"one"_s, false);
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Hide one?"_s);
    QCOMPARE(hub.app->saveService(draft), QString());
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Change the address of one?"_s);
    QVERIFY(press(u"Change it"_s));
    QTRY_COMPARE(one().url, QUrl(draft.address));
    QVERIFY(one().enabled);
    QCOMPARE(openQuestions().size(), 0);

    // The same question with another address: the later one.
    QTRY_VERIFY(hub.page(u"one"_s));
    hub.page(u"one"_s)->guest = writing;
    draft.address = u"https://first.example.com/"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    QTRY_COMPARE(openQuestions().size(), 1);
    const Box* const question = openQuestions().first();
    draft.address = u"https://second.example.com/"_s;
    QCOMPARE(hub.app->saveService(draft), QString());
    Fixture::settle();
    QCOMPARE(openQuestions(), QList<Box*> { const_cast<Box*>(question) });
    QVERIFY(press(u"Change it"_s));
    QTRY_COMPARE(one().url, QUrl(draft.address));

    // Also while the page is still being asked. Its late answer belongs to a question that nobody waits for.
    QTRY_VERIFY(hub.page(u"one"_s));
    hub.page(u"one"_s)->reply = test::FakeWebView::Reply::Later;
    hub.app->setServiceEnabled(u"one"_s, false);
    QCOMPARE(hub.log.views.unanswered.size(), 1);
    hub.app->removeService(u"one"_s, false);
    QCOMPARE(hub.log.views.unanswered.size(), 2);
    for (const auto& answer : std::exchange(hub.log.views.unanswered, {})) { answer(writing); }
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->text(), u"Remove one?"_s);
    QVERIFY(one().enabled);
    QVERIFY(press(u"Remove"_s));
    QTRY_VERIFY(one().id.isEmpty());
    QTest::qWait(1300);
    QCOMPARE(openQuestions().size(), 0);
}

void TestAppHub::clearsTheDataOfABuiltInApp()
{
    Fixture hub([&](HubConfig& config)
    {
        for (Service& service : config.services)
        {
            if (service.id == u"gmail"_s || service.id == u"calendar"_s) { service.enabled = true; }
            if (service.id == u"calendar"_s) { service.keepAlive = true; }
        }
        config.settings.activeServiceId = u"gmail"_s;
    }, false, false, [](HubOptions& options) { options.signedOutMs = 30; });
    const Service gmail = hub.page(u"gmail"_s)->service;
    hub.page(u"gmail"_s)->reportCommit(gmail.url);
    hub.page(u"gmail"_s)->reportUrl(QUrl(u"https://mail.google.com/mail/u/1/#inbox"_s));
    hub.app->config().update([&](HubConfig& config) { config.permissions[u"gmail"_s][u"https://meet.example.org"_s][u"camera"_s] = false; });
    QTRY_VERIFY(hub.page(u"calendar"_s));

    hub.app->clearData(u"one"_s); // The user's own apps are removed instead.
    QCOMPARE(openQuestions().size(), 0);
    hub.app->clearData(u"gmail"_s);
    QCOMPARE(openQuestions().size(), 1); // Always, even with nothing open.
    QCOMPARE(openQuestions().first()->text(), u"Sign out of Gmail and clear its data?"_s);
    QVERIFY(openQuestions().first()->detail().endsWith(u"\nCalendar uses the same sign-in and is signed out as well."_s));
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QVERIFY(hub.log.deleted.isEmpty());
    QVERIFY(hub.page(u"gmail"_s));

    QPointer<Page> popup = hub.popup(u"calendar"_s, QUrl(u"https://calendar.google.com/calendar/event"_s));
    QVERIFY(popup);
    popup->guest = { true, true, 0, false };
    hub.app->clearData(u"gmail"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(openQuestions().first()->detail().endsWith(u"\nCalendar holds an unsent message."_s));
    QVERIFY(press(u"Sign out and clear"_s));
    QTRY_COMPARE(hub.log.deleted, QStringList { u"gmail"_s });
    // Until the old sign-in is gone no page may use the profile, whatever the user does.
    QTRY_COMPARE(hub.log.views.live, 0);
    hub.app->clearData(u"calendar"_s);
    hub.app->reload(false);
    hub.app->selectService(u"calendar"_s);
    hub.app->selectService(u"gmail"_s);
    hub.app->goHome();
    Fixture::settle();
    QCOMPARE(openQuestions().size(), 0);
    QCOMPARE(hub.log.views.live, 0);
    QVERIFY(hub.app->config().config().permissions.isEmpty());

    std::exchange(hub.log.answerDeletion, {})(true);
    QTRY_VERIFY(hub.page(u"gmail"_s) && hub.page(u"calendar"_s));
    QTRY_COMPARE(hub.page(u"gmail"_s)->loads, QList<QUrl> { gmail.url });
    QTRY_COMPARE(hub.message(), u"Signed out of Gmail and cleared its data."_s);
    // It is kept awake for its reminders, but nobody has to be told that it is signed out now.
    hub.page(u"calendar"_s)->reportCommit(QUrl(u"https://accounts.google.com/signin"_s));
    QTest::qWait(150);
    QCOMPARE(hub.message(), u"Signed out of Gmail and cleared its data."_s);
    const HubSnapshot shot = hub.app->snapshot();
    QVERIFY(shot.find(u"gmail"_s) && shot.find(u"gmail"_s)->service.enabled);

    hub.app->clearData(u"gmail"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Sign out and clear"_s));
    QTRY_VERIFY(hub.log.answerDeletion);
    std::exchange(hub.log.answerDeletion, {})(false);
    QTRY_COMPARE(hub.message(), u"Some data of Gmail could not be deleted. Try again."_s);
    QTRY_VERIFY(hub.page(u"gmail"_s));

    // The app may end before the engine is done.
    hub.app->clearData(u"gmail"_s);
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Sign out and clear"_s));
    QTRY_VERIFY(hub.log.answerDeletion);
    hub.app.reset();
    std::exchange(hub.log.answerDeletion, {})(true);
}

void TestAppHub::saysOnceThatAnAwakeAppWentSilent()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    QVERIFY(server.registered);
    Fixture hub([](HubConfig& config) { for (Service& service : config.services) { service.keepAlive = service.id == u"two"_s; } },
                false, true, [](HubOptions& options) { options.signedOutMs = 60; });
    QTRY_VERIFY(hub.page(u"two"_s));
    const QUrl home(u"https://two.example.com/"_s);
    const QUrl signIn(u"https://accounts.google.com/signin"_s);

    // A session that is renewed passes the sign-in page by.
    hub.page(u"two"_s)->reportCommit(signIn);
    hub.page(u"two"_s)->reportCommit(home);
    QTest::qWait(150);
    QCOMPARE(server.bodies, QStringList());

    hub.page(u"two"_s)->reportCommit(signIn);
    QTRY_COMPARE(server.bodies, QStringList { u"two is signed out. Messages do not arrive."_s });
    hub.page(u"two"_s)->reportLoading(true);
    hub.page(u"two"_s)->reportCommit(signIn);
    QTest::qWait(150);
    QCOMPARE(server.bodies.size(), 1);

    // It worked in between, so this is news again. A failure counts once it did not pass at the third attempt.
    hub.page(u"two"_s)->reportCommit(home);
    for (int attempt = 1; attempt <= 5; ++attempt)
    {
        hub.page(u"two"_s)->reportFailure(LoadFailure::Network, u"net::ERR_TIMED_OUT"_s);
        QTest::qWait(50);
        QCOMPARE(server.bodies.size(), attempt < 3 ? 1 : 2);
        // The next attempt, without the wait before it: somebody has a short look.
        hub.app->selectService(u"two"_s);
        hub.app->selectService(u"one"_s);
        hub.page(u"two"_s)->reportLoading(true);
        hub.page(u"two"_s)->reportLoading(false);
    }
    QCOMPARE(server.bodies.last(), u"two didn't load. Messages do not arrive."_s);

    // One that is not tried again says so at once.
    hub.app->setServiceEnabled(u"two"_s, false);
    hub.log.refused = u"two"_s;
    hub.app->setServiceEnabled(u"two"_s, true);
    QCOMPARE(server.bodies.size(), 2);
    hub.app->setWhenUnused(u"two"_s, WhenUnused::StayAwake);
    QTRY_COMPARE(server.bodies.size(), 3);
    QCOMPARE(server.bodies.last(), u"two didn't load. Messages do not arrive."_s);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::saysNothingAboutAppsNobodyWaitsFor()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    QVERIFY(server.registered);
    Fixture hub([](HubConfig& config) { for (Service& service : config.services) { service.keepAlive = service.id == u"one"_s; } },
                false, true, [](HubOptions& options) { options.signedOutMs = 30; });
    const QUrl signIn(u"https://accounts.google.com/signin"_s);
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->selectService(u"one"_s);
    QVERIFY(bringToFront(hub.app->mainWindow()));
    hub.page(u"one"_s)->reportCommit(signIn);  // The user is looking at it.
    hub.page(u"two"_s)->reportCommit(signIn);  // Nobody asked for its messages.
    QTest::qWait(200);
    QCOMPARE(server.bodies, QStringList());

    // Alerts that are off stay off.
    hub.app->selectService(u"two"_s);
    hub.app->setServiceNotifications(u"one"_s, { false, true });
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.page(u"one"_s)->reportCommit(signIn);
    QTRY_COMPARE(hub.message(), u"one is signed out. Messages do not arrive."_s);
    QCOMPARE(server.bodies, QStringList());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::handlesShortcuts()
{
    Fixture hub;
    Page* page = hub.page(u"one"_s);
    bool handled = false;
    page->during([&]() { handled = hub.app->keyPressed(*page, Qt::Key_2, Qt::ControlModifier, false); });
    QVERIFY(handled);
    QTRY_COMPARE(hub.app->config().config().settings.activeServiceId, u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    // A page in the background does not steer the window, and typing stays with the page.
    QVERIFY(!hub.app->keyPressed(*page, Qt::Key_3, Qt::ControlModifier, false));
    QVERIFY(!hub.app->keyPressed(*hub.page(u"two"_s), Qt::Key_A, Qt::NoModifier, false));

    // The same key pressed on the window around the page.
    QTest::keyClick(hub.app->mainWindow(), Qt::Key_1, Qt::ControlModifier);
    QTRY_COMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);

    // Ctrl+F opens our bar, and pressed there once more it goes to the page, which may have a search of its own.
    const auto typesInBar = [&] { return qobject_cast<QLineEdit*>(hub.app->mainWindow()->focusWidget()) != nullptr; };
    page->reportCommit(OneHome);
    QTRY_COMPARE(hub.app->mainWindow()->focusWidget(), page->widget());
    QVERIFY(hub.app->keyPressed(*page, Qt::Key_F, Qt::ControlModifier, false));
    QTRY_VERIFY(typesInBar());
    QCOMPARE(page->findKeys, 0);
    QTest::keyClick(hub.app->mainWindow()->focusWidget(), Qt::Key_F, Qt::ControlModifier);
    QTRY_COMPARE(page->findKeys, 1);
    QVERIFY(!typesInBar());
    QVERIFY(hub.app->keyPressed(*page, Qt::Key_F, Qt::ControlModifier, false));
    QTRY_VERIFY(typesInBar());
    page->widget()->setFocus(); // From the page it leads back to the bar.
    QVERIFY(hub.app->keyPressed(*page, Qt::Key_F, Qt::ControlModifier, false));
    QTRY_VERIFY(typesInBar());
    QCOMPARE(page->findKeys, 1);

    // Right after the change to another app it is that one's bar, and stays.
    page->widget()->setFocus();
    QTest::keyClick(hub.app->mainWindow(), Qt::Key_2, Qt::ControlModifier);
    QTest::keyClick(hub.app->mainWindow(), Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(typesInBar());
    QTest::qWait(200);
    QVERIFY(typesInBar());
    QTest::keyClick(hub.app->mainWindow(), Qt::Key_1, Qt::ControlModifier);
    QTRY_COMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);

    // In a pop-out they concern the pop-out.
    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(!hub.app->keyPressed(*popup, Qt::Key_2, Qt::ControlModifier, false));
    QVERIFY(hub.app->keyPressed(*popup, Qt::Key_Left, Qt::AltModifier, false));
    QTRY_COMPARE(popup->backs, 1);
    QCOMPARE(page->backs, 0);
}

void TestAppHub::clearsTheSearchOfAHiddenPage()
{
    Fixture hub;
    QPointer<Page> page = hub.page(u"one"_s);
    hub.app->find(u"needle"_s, true);
    QCOMPARE(page->searches, QStringList { u"needle"_s });
    hub.app->selectService(u"two"_s);
    QTRY_COMPARE(page->searches, (QStringList { u"needle"_s, QString() }));
}

void TestAppHub::refusesDockWithoutAWindowSystemForIt()
{
    // Saved by a session where it did work.
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [](HubOptions& options)
    {
        options.dockStage = [](ScreenWatch&, QString* problem) { *problem = u"No place for it."_s; return std::unique_ptr<DockStage>(); };
        options.dockPlatform = [] { return QByteArray(); };
    });
    QVERIFY(hub.app->mainWindow());
    QVERIFY(hub.app->mainWindow()->isVisible());
    QVERIFY(!hub.app->snapshot().dockSupported);
    QCOMPARE(hub.app->snapshot().dockUnavailableReason, u"No place for it."_s);
    QVERIFY(hub.app->snapshot().dockNote.isEmpty());
    hub.app->enterDockMode();
    QVERIFY(hub.app->mainWindow());
    QCOMPARE(hub.message(), u"No place for it."_s);
    // And will again: tomorrow's session may be that one.
    QCOMPARE(hub.app->config().config().settings.windowMode, WindowMode::Dock);
    hub.app->reveal();
    QVERIFY(hub.app->mainWindow()->isVisible());
}

void TestAppHub::switchesToTheDockAndBack_data()
{
    QTest::addColumn<bool>("real");
    QTest::newRow("test desktop") << false;
    QTest::newRow("this desktop") << true;
}

void TestAppHub::switchesToTheDockAndBack()
{
    QFETCH(bool, real);
    if (real && QGuiApplication::platformName() != "xcb"_L1 && QGuiApplication::platformName() != "windows"_L1) { QSKIP("needs X11 or Windows"); }
    QPointer<FakeDockStage> stage;
    Fixture hub({}, false, false, [&](HubOptions& options) { if (!real) { offerDock(options, stage); } });
    QPointer<Page> page = hub.page(u"one"_s);
    page->reportCommit(page->url());
    for (int round = 0; round < 3; ++round)
    {
        QPointer<MainWindow> window = hub.app->mainWindow();
        hub.app->enterDockMode();
        QVERIFY(!hub.app->mainWindow());
        QTRY_VERIFY(!window); // The full window's memory is given back.
        QVERIFY(page);        // The page is the same one, still running.
        QTRY_VERIFY(page->widget()->isVisible());
        QCOMPARE(!stage.isNull(), !real);
        hub.app->enterFullMode();
        QVERIFY(hub.app->mainWindow());
        QTRY_VERIFY(hub.app->mainWindow()->isAncestorOf(page->widget()));
        QTRY_VERIFY(!stage);  // Nothing listens to the desktop for a dock that is not there.
    }
    // There and back before the first one is gone.
    hub.app->enterDockMode();
    hub.app->enterFullMode();
    hub.app->enterDockMode();
    Fixture::settle();
    QCOMPARE(!stage.isNull(), !real);
    QTRY_VERIFY(page->widget()->isVisible());
    hub.app.reset(); // From inside the dock.
    QVERIFY(!page);
    QVERIFY(hub.log.engineOutlivedViews);
}

void TestAppHub::asksBeforeItRestartsForTheDock()
{
    Fixture hub({}, false, false, [](HubOptions& options)
    {
        // GNOME: Wayland has no way for the dock, X11 has.
        options.dockStage = [](ScreenWatch&, QString* problem) { *problem = u"No place for it."_s; return std::unique_ptr<DockStage>(); };
        options.dockPlatform = [] { return "xcb"_ba; };
    });
    int restarts = 0;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&] { ++restarts; });
    QVERIFY(hub.app->snapshot().dockSupported);
    QVERIFY(hub.app->snapshot().dockNote.contains(u"X11 programs can read"_s));
    QVERIFY(openQuestions().isEmpty());

    hub.page(u"one"_s)->guest = { true, false, 1, false };  // In a call.
    hub.app->enterDockMode();
    hub.app->enterDockMode();
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(openQuestions().first()->detail().contains(u"X11 programs can read"_s));
    QVERIFY(openQuestions().first()->detail().contains(u"one is in a call"_s));
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(restarts, 0);
    QCOMPARE(savedSettings(hub.folder.path()).windowMode, WindowMode::Full);
    QVERIFY(hub.app->mainWindow()->isVisible());

    hub.app->enterDockMode();
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Restart"_s));
    QTRY_COMPARE(restarts, 1);
    QCOMPARE(savedSettings(hub.folder.path()).windowMode, WindowMode::Dock); // On the disk before the program ends.
    QCOMPARE(hub.quits, 0);
    Fixture::settle();
}

namespace
{

/** A version is prepared already, as after a check in the background. */
class PreparedWay : public UpdateWay
{
public:
    /** What the system's package manager does with one that needs a password. */
    struct Package
    {
        std::atomic_int installed = 0;
        std::atomic_bool waits = true;
    };
    explicit PreparedWay(std::shared_ptr<Package> asPackage = {}) : m_package(std::move(asPackage)) {}

    update::Package package() const override { return m_package ? update::Package::Deb : update::Package::Archive; }
    bool isByItself() const override { return !m_package; }
    QString finish(const std::atomic_bool& stop, bool&) override
    {
        while (m_package->waits && !stop) { QThread::msleep(5); }
        ++m_package->installed;
        return {};
    }
    qint64 maxBytes() const override { return 0; }
    bool refuses(const QString&) const override { return false; }
    QString prepared() const override { return m_prepared; }
    QString open(const QString&, const QByteArray&) override { return u"no"_s; }
    QIODevice* file() override { return nullptr; }
    QString folder() const override { return {}; }
    QString prepare(const QString&, const QByteArray&, const std::atomic_bool&, bool&) override { return u"no"_s; }
    void close() override {}
    void drop() override { m_prepared.clear(); }

private:
    std::shared_ptr<Package> m_package;
    QString m_prepared = u"9.1.0"_s;
};

void offerUpdate(HubOptions& options)
{
    options.updateParts = []()
    {
        Updater::Parts parts;
        parts.way = std::make_unique<PreparedWay>();
        return parts;
    };
}

void comeBack(const Fixture& hub)
{
    QEvent event(QEvent::WindowActivate);
    QCoreApplication::sendEvent(hub.app->mainWindow(), &event);
}

} // namespace

void TestAppHub::saysOnceThatAnUpdateIsReady()
{
    Fixture hub({}, false, false, offerUpdate);
    QTRY_COMPARE(hub.message(), u"Comms Hub 9.1.0 is ready."_s);
    QCOMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Ready);
    hub.app->mainWindow()->showStatus(u"Something else."_s, Tone::Info, {});
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), u"Something else."_s);

    // Nor in the next start, which could not take it: another copy runs. Everything else still offers it.
    Fixture next([](HubConfig& config) { config.settings.readyUpdate = u"9.1.0"_s; }, false, false, offerUpdate);
    Fixture::settle();
    QCOMPARE(next.message(), QString());
    QCOMPARE(next.app->snapshot().update.status, UpdateInfo::Status::Ready);

    // With the setting off, what is prepared does not come.
    Settings settings = hub.app->snapshot().settings;
    settings.installUpdates = false;
    hub.app->changeSettings(settings);
    QCOMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Available);
    int restarts = 0;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&] { ++restarts; });
    hub.app->restartForUpdate();
    Fixture::settle();
    QCOMPARE(restarts, 0);
}

void TestAppHub::saysItOnlyWhenNobodyIsDisturbed()
{
    Fixture hub({}, true, false, offerUpdate);              // Hidden at the start: nobody would read it.
    Fixture::settle();
    hub.app->reveal();
    hub.page(u"one"_s)->guest = { true, false, 1, false };  // In a call.
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
    hub.page(u"one"_s)->guest = {};
    hub.page(u"one"_s)->enterFullScreen();
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
    hub.page(u"one"_s)->leaveFullScreen();
    comeBack(hub);
    QTRY_COMPARE(hub.message(), u"Comms Hub 9.1.0 is ready."_s);
}

namespace
{

/** Opens `id`. All others fall asleep by themselves, the one unused for longest first. */
void sleepAllBut(const QString& id, const Fixture& hub)
{
    hub.app->selectService(id);
    for (qsizetype others = hub.app->services().loadedIds().size() - 1; others > 0; --others) { hub.app->services().sleepOldest(0); }
    Fixture::settle();
    QCOMPARE(hub.app->services().loadedIds(), QStringList { id });
}

bool isToldOf(const QString& id, const Fixture& hub)
{
    const HubSnapshot shot = hub.app->snapshot();
    return shot.find(id)->service.toldOfSleep;
}

void dismissMessage(const Fixture& hub)
{
    hub.app->mainWindow()->findChild<Messages*>()->dismiss();
    QCOMPARE(hub.message(), QString());
}

} // namespace

void TestAppHub::saysOnceThatAnAppFellAsleep()
{
    Fixture hub;
    QVERIFY(bringToFront(hub.app->mainWindow()));
    hub.app->selectService(u"two"_s);
    sleepAllBut(u"three"_s, hub);
    // Two at once make one line.
    QCOMPARE(hub.message(), u"one is asleep. No alerts until you open it."_s);
    QVERIFY(isToldOf(u"one"_s, hub) && !isToldOf(u"two"_s, hub));
    dismissMessage(hub);
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), QString());

    // Later it is the other one's turn, and nobody hears of the first again.
    Fixture later([](HubConfig& config) { for (Service& service : config.services) { service.toldOfSleep = service.id == "one"_L1; } },
                  false, false, [](HubOptions& options) { options.sleepLineMs = 0; });
    QVERIFY(bringToFront(later.app->mainWindow()));
    later.app->selectService(u"two"_s);
    sleepAllBut(u"three"_s, later);
    QCOMPARE(later.message(), u"two is asleep. No alerts until you open it."_s);
    QVERIFY(later.pressInMessage(u"Stay awake"_s));
    Fixture::settle();
    QCOMPARE(later.app->services().loadedIds(), QStringList({ u"three"_s, u"two"_s }));
    const HubSnapshot shot = later.app->snapshot();
    QVERIFY(shot.find(u"two"_s)->service.keepAlive && !shot.find(u"one"_s)->service.keepAlive);
}

void TestAppHub::anAppThatFellAsleepUnseenIsToldOfLater()
{
    Fixture hub;
    MainWindow* const window = hub.app->mainWindow();
    QWidget other;
    other.show();
    QVERIFY(bringToFront(&other));
    hub.app->selectService(u"two"_s);
    sleepAllBut(u"three"_s, hub);
    QCOMPARE(hub.message(), QString());
    QVERIFY(!isToldOf(u"one"_s, hub));
    hub.app->selectService(u"one"_s);                       // It is awake again, so there is nothing to say about it any more.

    hub.page(u"one"_s)->guest = { true, false, 1, false };  // In a call.
    QVERIFY(bringToFront(window));
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
    hub.page(u"one"_s)->guest = {};
    window->showStatus(u"Something else."_s, Tone::Info, {});
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), u"Something else."_s);
    dismissMessage(hub);
    hub.app->selectService(u"three"_s);
    hub.app->sleepService(u"one"_s);                        // This time by the user's hand.
    Fixture::settle();
    dismissMessage(hub);
    comeBack(hub);
    QTRY_COMPARE(hub.message(), u"two is asleep. No alerts until you open it."_s);
    QVERIFY(isToldOf(u"two"_s, hub) && !isToldOf(u"one"_s, hub));
}

// ------------------------------------------------------------------------------------------------------- short checks

namespace
{

const QUrl MailInbox(u"https://mail.google.com/mail/u/0/"_s);
const QUrl MailSignIn(u"https://accounts.google.com/v3/signin/identifier"_s);

/** "mail" is a second Gmail, and its number is read while it sleeps. "one" stays open. */
void withMail(HubConfig& config)
{
    Service mail;
    mail.id = u"mail"_s;
    mail.name = u"Mail"_s;
    mail.url = QUrl(u"https://mail.google.com/mail/"_s);
    mail.icon = u"builtin:globe"_s;
    mail.shortChecks = true;
    config.services.append(mail);
}

/** One check after the other, and each is over as soon as its page has loaded and has said a number. Without one it goes on and on. */
void checkAllTheTime(HubOptions& options)
{
    options.lookTimes = { .afterStart = 0, .afterPage = 0, .every = 20, .whenStuck = 3'600'000, .settled = 0, .steady = 0, .limit = 3'600'000,
                          .nobodyHere = 3'600'000, .beat = 5, .fastBeat = 5 };
    options.surroundings = [] { return Surroundings(); };
}

QString inboxTitle(int unread)
{
    return (unread > 0 ? u"Inbox (%1)"_s.arg(unread) : u"Inbox"_s) + u" - name@example.com - Gmail"_s;
}

/** The page of the check that is going on, or else of the next one. Null: there is none. */
Page* checkOf(const Fixture& hub, const QString& id = u"mail"_s, int waitMs = 5000)
{
    if (!QTest::qWaitFor([&] { return hub.app->services().isLooking(id); }, waitMs)) { return nullptr; }
    return static_cast<Page*>(hub.log.views.last());
}

/** The next check finds this number. False: there was none, or it did not end. */
bool reads(const Fixture& hub, int unread, const QString& id = u"mail"_s)
{
    const QPointer<Page> page = checkOf(hub, id);
    if (!page) { return false; }
    page->onDestroy = [last = static_cast<test::FakeWebView*>(page)] { last->reportTitle(inboxTitle(99)); }; // Too late to count.
    page->reportCommit(MailInbox);
    page->reportTitle(inboxTitle(unread));
    return QTest::qWaitFor([&] { return page.isNull(); });
}

/** Whether anything in the window that can be pressed is called that. */
bool shows(const Fixture& hub, const QString& name)
{
    const QList<QAbstractButton*> all = hub.app->mainWindow()->findChildren<QAbstractButton*>();
    return std::ranges::any_of(all, [&](const QAbstractButton* button) { return button->accessibleName() == name; });
}

/** What the next page of the app is asked to load. */
QUrl opensAt(const Fixture& hub, const QString& id)
{
    hub.app->selectService(id);
    const WebView* const page = hub.app->services().view(id);
    return page ? static_cast<const Page*>(page)->loads.value(0) : QUrl();
}

} // namespace

void TestAppHub::aCheckTellsOfNewMail()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Fixture hub(withMail, false, true, checkAllTheTime);
    struct Step { int found; int shown; const char* alert; };
    QStringList alerts;
    for (const Step& step : { Step { 3, 3, "" }, Step { 3, 3, "" }, Step { 7, 7, "7 unread" }, Step { 7, 7, "" }, Step { 5, 5, "" }, Step { 0, 5, "" },
                              Step { 6, 6, "6 unread" }, Step { 0, 6, "" }, Step { 0, 0, "" }, Step { 132, 132, "132 unread" } })
    {
        const int before = hub.badge(u"mail"_s);
        Page* const page = checkOf(hub);
        QVERIFY(page);
        page->reportCommit(MailInbox);
        page->reportTitle(inboxTitle(step.found));
        QCOMPARE(hub.badge(u"mail"_s), before);             // Not before the page has had its time.
        // For everybody else the app is asleep.
        QVERIFY(!hub.page(u"mail"_s));
        QCOMPARE(hub.app->services().state(u"mail"_s).status, ServiceStatus::Unloaded);
        QCOMPARE(hub.app->services().loadedIds(), QStringList { u"one"_s });
        QVERIFY(reads(hub, step.found));
        QCOMPARE(hub.badge(u"mail"_s), step.shown);
        if (*step.alert) { alerts.append(QString::fromLatin1(step.alert)); }
        QTRY_COMPARE(server.bodies, alerts);
    }
    QCOMPARE(server.titles, (QStringList { u"Mail"_s, u"Mail"_s, u"Mail"_s }));
    QCOMPARE(server.replaced.last(), server.lastId);        // There is never more than one of them.
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);

    emit server.ActionInvoked(server.lastId, u"default"_s);
    QTRY_COMPARE(hub.app->config().config().settings.activeServiceId, u"mail"_s);
    QVERIFY(hub.page(u"mail"_s));
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::theNumberStaysWhileItIsRead()
{
    const QUrl deep(u"https://mail.google.com/mail/u/0/#inbox/42"_s);
    Surroundings now;
    Fixture hub(withMail, false, false, [&](HubOptions& options) { checkAllTheTime(options); options.surroundings = [&] { return now; }; });
    const auto readsOnce = [&](int unread)
    {
        now.isOffline = false;
        const bool hasBegun = checkOf(hub);
        now.isOffline = true;                               // Or the next one would be there before we look at anything.
        return hasBegun && reads(hub, unread);
    };
    QVERIFY(readsOnce(9));
    const auto leaveIt = [&](int unread)
    {
        hub.app->selectService(u"mail"_s);
        hub.page(u"mail"_s)->reportCommit(MailInbox);
        hub.page(u"mail"_s)->reportTitle(inboxTitle(unread));
        QCOMPARE(hub.badge(u"mail"_s), unread);
        hub.page(u"mail"_s)->reportUrl(deep);
        hub.page(u"mail"_s)->reportTitle(u"A subject - name@example.com - Gmail"_s);
        hub.app->selectService(u"two"_s);
        hub.page(u"two"_s)->reportCommit(QUrl(u"https://two.example.com/"_s));
        hub.page(u"two"_s)->reportTitle(u"(2) Two"_s);
        QCOMPARE(hub.badge(u"two"_s), 2);
        hub.app->selectService(u"one"_s);
        hub.app->sleepService(u"mail"_s);
        hub.app->sleepService(u"two"_s);
        QCOMPARE(hub.app->services().loadedIds(), QStringList { u"one"_s });
        QCOMPARE(hub.badge(u"two"_s), 0);                   // Of this one nobody reads anything any more.
        QCOMPARE(hub.badge(u"mail"_s), unread);
    };
    leaveIt(5);
    QVERIFY(readsOnce(5));
    QCOMPARE(hub.badge(u"mail"_s), 5);
    QCOMPARE(opensAt(hub, u"mail"_s), deep);                // Nothing new, so the user finds what he has left.
    leaveIt(5);
    QVERIFY(readsOnce(6));
    QCOMPARE(hub.badge(u"mail"_s), 6);
    QCOMPARE(opensAt(hub, u"mail"_s), QUrl(u"https://mail.google.com/mail/"_s));

    // Nobody misses an alert, so it can fall asleep without a word.
    hub.app->config().update([](HubConfig& config) { for (Service& service : config.services) { service.toldOfSleep = service.id != "mail"_L1; } });
    QVERIFY(bringToFront(hub.app->mainWindow()));
    while (!hub.message().isEmpty()) { hub.app->mainWindow()->findChild<Messages*>()->dismiss(); }
    sleepAllBut(u"one"_s, hub);
    comeBack(hub);
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
    QVERIFY(!isToldOf(u"mail"_s, hub));
}

void TestAppHub::whatTakesTheNumberAway_data()
{
    using Change = std::function<void(HubApp&)>;
    QTest::addColumn<Change>("change");
    const auto edit = [](const std::function<void(HubConfig&, Service&)>& what) -> Change
    {
        return [what](HubApp& app)
        {
            app.config().update([&](HubConfig& config)
            {
                for (Service& service : config.services) { if (service.id == "mail"_L1) { what(config, service); } }
            });
        };
    };
    QTest::newRow("it is not checked any more") << edit([](HubConfig&, Service& mail) { mail.shortChecks = false; });
    QTest::newRow("there is nothing to check for") << edit([](HubConfig&, Service& mail) { mail.notifications = { false, false }; });
    QTest::newRow("no alerts for all") << edit([](HubConfig& config, Service& mail)
    {
        config.settings.notificationsEnabled = false;
        mail.notifications.badgeEnabled = false;
    });
    QTest::newRow("hidden") << Change([](HubApp& app) { app.setServiceEnabled(u"mail"_s, false); });
    QTest::newRow("another mailbox") << Change([](HubApp& app)
    {
        ServiceDraft draft;
        draft.id = u"mail"_s;
        draft.name = u"Mail"_s;
        draft.address = u"https://mail.google.com/mail/u/1/"_s;
        QCOMPARE(app.saveService(draft), QString());
    });
}

void TestAppHub::whatTakesTheNumberAway()
{
    QFETCH(const std::function<void(HubApp&)>, change);
    Fixture hub(withMail, false, false, checkAllTheTime);
    QVERIFY(reads(hub, 5));
    QCOMPARE(hub.badge(u"mail"_s), 5);
    change(*hub.app);
    Fixture::settle();
    // Shown again or not, this number means nothing any more.
    hub.app->config().update([](HubConfig& config)
    {
        for (Service& service : config.services)
        {
            if (service.id == "mail"_L1) { service.enabled = true; service.notifications.badgeEnabled = true; }
        }
    });
    QCOMPARE(hub.badge(u"mail"_s), 0);
}

void TestAppHub::clearingEndsACheckAndItsNumber()
{
    Fixture hub([](HubConfig& config)
    {
        for (Service& service : config.services) { if (service.id == "gmail"_L1) { service.enabled = true; service.shortChecks = true; } }
    }, false, false, checkAllTheTime);
    QVERIFY(reads(hub, 5, u"gmail"_s));
    QCOMPARE(hub.badge(u"gmail"_s), 5);
    const QPointer<Page> page = checkOf(hub, u"gmail"_s);
    QVERIFY(page);
    hub.app->clearData(u"gmail"_s);
    QVERIFY(press(u"Sign out and clear"_s));
    QTRY_COMPARE(hub.log.deleted, QStringList { u"gmail"_s });
    QTRY_VERIFY(!page);
    QCOMPARE(hub.badge(u"gmail"_s), 0);
    const int made = hub.log.views.created;
    QTest::qWait(60);
    QCOMPARE(hub.log.views.created, made);                  // The old sign-in is not gone yet.
    std::exchange(hub.log.answerDeletion, {})(true);
    QVERIFY(checkOf(hub, u"gmail"_s));
}

void TestAppHub::aCheckGetsNothingThatIsForTheUser()
{
    Fixture hub(withMail, false, false, checkAllTheTime);
    const QUrl own(u"https://mail.google.com"_s);
    Page* const page = checkOf(hub);
    QVERIFY(page);
    page->reportCommit(MailInbox);
    const auto isGiven = [&](Permission permission)
    {
        std::optional<bool> given;
        hub.app->permission(*page, own, permission, [&given](bool yes) { given = yes; });
        if (given) { return *given; }
        QTest::qFail("It was asked about.", __FILE__, __LINE__);
        return true;
    };
    const auto saves = [&](bool isUnasked) { return hub.app->downloadPath(*page, u"a.pdf"_s, { own, isUnasked, {} }); };
    const auto savesMore = [&]
    {
        std::optional<bool> given;
        hub.app->moreDownloads(*page, own, [&given](bool yes) { given = yes; });
        return given.value_or(false);
    };
    hub.app->config().update([&own](HubConfig& config)
    {
        config.permissions[u"mail"_s][url::originOf(own)] = { { u"camera"_s, true }, { u"microphone"_s, true } };
    });
    for (const Permission one : { Permission::Camera, Permission::Microphone, Permission::CameraAndMicrophone, Permission::ScreenCapture,
                                  Permission::ClipboardRead, Permission::ThisComputer, Permission::LocalNetwork })
    {
        QVERIFY2(!isGiven(one), qPrintable(QString::number(static_cast<int>(one))));
    }
    QVERIFY(isGiven(Permission::Notifications));
    QCOMPARE(hub.app->screenAsker(*page, own), QString());
    QCOMPARE(saves(false), QString());
    QCOMPARE(saves(true), QString());
    QVERIFY(!savesMore());
    QVERIFY(!hub.app->isDownloading(u"mail"_s));
    for (const char* const address : { "https://mail.google.com/mail/u/0/popout", "https://example.org/", "about:blank" })
    {
        QVERIFY2(!hub.unasked(u"mail"_s, QUrl(QString::fromLatin1(address)), page), address);
    }
    hub.app->externalLink(*page, QUrl(u"mailto:name@example.com"_s), false);
    Fixture::settle();
    QCOMPARE(hub.launched, QList<QUrl>());
    QCOMPARE(hub.app->popupCount(u"mail"_s), 0);
    QCOMPARE(openQuestions().size(), 0);

    // All that was only for the check. Of what it has refused nobody hears later, either.
    hub.app->selectService(u"mail"_s);
    QCOMPARE(hub.page(u"mail"_s), page);
    Fixture::settle();
    QCOMPARE(hub.message(), QString());
    QVERIFY(isGiven(Permission::Camera));
    QVERIFY(savesMore());
    QVERIFY(!saves(false).isEmpty());
}

void TestAppHub::aPageThatTellsOfItsMailIsEnough()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Fixture hub(withMail, false, true, checkAllTheTime);
    QVERIFY(reads(hub, 3));
    Page* const page = checkOf(hub);
    QVERIFY(page);
    page->reportCommit(MailInbox);
    WebNotification notification;
    notification.title = u"Somebody"_s;
    notification.body = u"Hello"_s;
    notification.origin = QUrl(u"https://mail.google.com"_s);
    hub.app->notification(*page, std::move(notification));
    QVERIFY(reads(hub, 4));
    QCOMPARE(hub.badge(u"mail"_s), 4);
    QVERIFY(reads(hub, 5));
    QTRY_COMPARE(server.bodies, (QStringList { u"Hello"_s, u"5 unread"_s }));

    // With a message open the title says no number, so the alert comes alone. Nor is that one told twice.
    const int alerts = static_cast<int>(server.bodies.size());
    hub.app->selectService(u"mail"_s);
    hub.page(u"mail"_s)->reportCommit(MailInbox);
    hub.page(u"mail"_s)->reportTitle(inboxTitle(5));
    hub.page(u"mail"_s)->reportTitle(u"A subject - name@example.com - Gmail"_s);
    hub.app->selectService(u"one"_s);
    hub.notify(u"mail"_s, QUrl(u"https://mail.google.com"_s));
    hub.app->sleepService(u"mail"_s);
    QVERIFY(reads(hub, 6));
    QCOMPARE(hub.badge(u"mail"_s), 6);
    QTest::qWait(50);
    QCOMPARE(server.bodies.size(), alerts + 1);
    QVERIFY(reads(hub, 7));
    QTRY_COMPARE(server.bodies.mid(alerts), (QStringList { u"Hello"_s, u"7 unread"_s }));
    server.bodies.resize(alerts);
    QVERIFY(reads(hub, 5));

    // The switches for alerts hold for these as well.
    hub.app->setServiceNotifications(u"mail"_s, { .desktopEnabled = false, .badgeEnabled = true });
    QVERIFY(reads(hub, 6));
    hub.app->setServiceNotifications(u"mail"_s, { .desktopEnabled = true, .badgeEnabled = true });
    hub.app->config().update([](HubConfig& config) { config.settings.notificationsEnabled = false; });
    QVERIFY(reads(hub, 7));
    QCOMPARE(hub.badge(u"mail"_s), 7);
    QTest::qWait(50);
    QCOMPARE(server.bodies.size(), 2);
#else
    QSKIP("built without D-Bus");
#endif
}

/** One choice sets two fields of the settings, and never both of them. */
void TestAppHub::whatAnAppDoesWhenNobodyUsesIt()
{
    Surroundings now;
    Fixture hub([](HubConfig& config) { withMail(config); config.services.last().shortChecks = false; }, false, false,
                [&](HubOptions& options) { options.surroundings = [&] { return now; }; });
    const auto fields = [&]
    {
        const Service& mail = hub.app->config().config().services.last();
        return (mail.keepAlive ? u"awake "_s : QString()) + (mail.shortChecks ? u"check"_s : QString());
    };
    const auto asleep = [&]
    {
        hub.app->selectService(u"mail"_s);
        hub.app->selectService(u"one"_s);
        hub.app->sleepService(u"mail"_s);
        return QTest::qWaitFor([&] { return !hub.page(u"mail"_s); });
    };
    QVERIFY(asleep());
    QTRY_COMPARE(hub.message(), u"Mail is asleep. No alerts until you open it."_s);
    QTRY_VERIFY(shows(hub, u"Mail: asleep, no alerts"_s));

    hub.app->setWhenUnused(u"mail"_s, WhenUnused::Check);
    QCOMPARE(fields(), u"check"_s);
    QTRY_VERIFY(shows(hub, u"Mail: checked every 5 min"_s));
    QVERIFY(asleep());
    QTRY_COMPARE(hub.message(), u"Mail is asleep and checked every 5 min."_s);

    hub.app->setWhenUnused(u"mail"_s, WhenUnused::StayAwake);
    QCOMPARE(fields(), u"awake "_s);
    hub.app->setWhenUnused(u"mail"_s, WhenUnused::Sleep);
    QCOMPARE(fields(), QString());

    // Why it has to wait is known at once, and not only when the next check is due.
    now.isMetered = true;
    hub.app->setWhenUnused(u"mail"_s, WhenUnused::Check);
    QCOMPARE(hub.app->lookPause(), LookPause::Metered);
    QVERIFY(asleep());
    QTRY_COMPARE(hub.message(), u"Mail is asleep. Checks paused: metered network."_s);
    QTRY_VERIFY(shows(hub, u"Mail: checks paused"_s));

    // With both of its switches off there is nothing to check for.
    hub.app->setServiceNotifications(u"mail"_s, { false, false });
    QCOMPARE(fields(), u"check"_s);
    QVERIFY(!hub.app->snapshot().find(u"mail"_s)->isChecked);
    QTRY_VERIFY(shows(hub, u"Mail: asleep, no alerts"_s));
}

void TestAppHub::aHiddenAppComesBackAsItWas()
{
    Fixture hub(withMail, false, false, checkAllTheTime);
    const auto mail = [&] { return hub.app->config().config().services.last(); };
    ServiceDraft draft;
    draft.id = u"mail"_s;
    draft.name = mail().name;
    draft.address = mail().url.toString();
    draft.enabled = false;
    for (const WhenUnused way : { WhenUnused::Check, WhenUnused::StayAwake, WhenUnused::Sleep })
    {
        for (const bool byEditing : { false, true })
        {
            hub.app->setWhenUnused(u"mail"_s, way);
            const Service before = mail();
            if (byEditing) { QCOMPARE(hub.app->saveService(draft), QString()); }
            else { hub.app->setServiceEnabled(u"mail"_s, false); }
            QTRY_VERIFY(!mail().enabled);
            QTRY_VERIFY(!hub.page(u"mail"_s));
            QVERIFY(!checkOf(hub, u"mail"_s, 60));          // Hidden is hidden.
            QVERIFY(!hub.page(u"mail"_s));
            hub.app->setServiceEnabled(u"mail"_s, true);
            QCOMPARE(mail(), before);
            if (way == WhenUnused::Check) { QVERIFY(checkOf(hub)); }
            else { QCOMPARE(hub.page(u"mail"_s) != nullptr, way == WhenUnused::StayAwake); }
        }
    }
}

void TestAppHub::whatPausesTheChecks_data()
{
    QTest::addColumn<Surroundings>("computer");
    QTest::addColumn<bool>("isMemoryShort");
    QTest::addColumn<LookPause>("pause");
    QTest::newRow("no network") << Surroundings { .isOffline = true } << false << LookPause::NoNetwork;
    QTest::newRow("a network that costs") << Surroundings { .isMetered = true } << false << LookPause::Metered;
    QTest::newRow("battery saver") << Surroundings { .savesBattery = true } << false << LookPause::BatterySaver;
    QTest::newRow("nobody is there") << Surroundings { .unusedFor = 3'600'000 } << false << LookPause::Unsaid;
    QTest::newRow("little memory") << Surroundings {} << true << LookPause::LittleMemory;
}

void TestAppHub::whatPausesTheChecks()
{
    QFETCH(const Surroundings, computer);
    QFETCH(const bool, isMemoryShort);
    QFETCH(const LookPause, pause);
    constexpr qint64 Gigabyte = 1024 * 1024 * 1024;
    Surroundings now = computer;
    SystemMemory memory { 8 * Gigabyte, isMemoryShort ? Gigabyte / 2 : 4 * Gigabyte };
    Fixture hub(withMail, false, false, [&](HubOptions& options)
    {
        checkAllTheTime(options);
        options.surroundings = [&] { return now; };
        options.systemMemory = [&] { return memory; };
    });
    QTRY_COMPARE(hub.app->lookPause(), pause);
    const QString said = pause == LookPause::Unsaid ? u"checked every 5 min"_s : u"checks paused"_s;
    QTRY_VERIFY(shows(hub, u"Mail: "_s + said));
    QVERIFY(!checkOf(hub, u"mail"_s, 60));
    QCOMPARE(hub.log.views.created, 1);

    now = {};
    memory.available = 4 * Gigabyte;
    QVERIFY(checkOf(hub));
    QCOMPARE(hub.app->lookPause(), LookPause::None);
    QTRY_VERIFY(shows(hub, u"Mail: checked every 5 min"_s));
    // One that has begun is not cut short.
    now = computer;
    if (isMemoryShort) { memory.available = Gigabyte / 2; }
    QTest::qWait(30);
    QVERIFY(reads(hub, 5));
    QCOMPARE(hub.badge(u"mail"_s), 5);
    QTRY_COMPARE(hub.app->lookPause(), pause);
    QCOMPARE(hub.badge(u"mail"_s), 5);                      // It stays what it was.
    QTRY_VERIFY(shows(hub, u"Mail: 5 unread, "_s + said));
}

void TestAppHub::nothingIsCheckedWithoutAnOpenApp()
{
    Surroundings now { .isOffline = true };
    Fixture hub(withMail, false, false, [&](HubOptions& options) { checkAllTheTime(options); options.surroundings = [&] { return now; }; });
    hub.log.refused = u"one"_s;
    hub.page(u"one"_s)->reportCrash(u"killed"_s);
    hub.app->reload(false);                                 // After this one nobody tries again by himself.
    QTRY_COMPARE(hub.log.views.live, 0);
    now = {};
    QTRY_COMPARE(hub.app->lookPause(), LookPause::Unsaid);
    QVERIFY(!checkOf(hub, u"mail"_s, 60));
    hub.log.refused.clear();
    hub.app->reload(false);
    QVERIFY(checkOf(hub));
}

void TestAppHub::nothingIsCheckedRightAfterTheStart()
{
    QElapsedTimer since;
    since.start();
    Fixture hub(withMail, false, false, [](HubOptions& options) { checkAllTheTime(options); options.lookTimes.afterStart = 700; });
    QVERIFY(checkOf(hub));
    QCOMPARE_GE(since.elapsed(), 700);
    // Nor after the app's own page.
    Fixture later(withMail, false, false, [](HubOptions& options) { checkAllTheTime(options); options.lookTimes.afterPage = 700; });
    later.app->selectService(u"mail"_s);
    later.app->selectService(u"one"_s);
    QTest::qWait(1000);
    later.app->sleepService(u"mail"_s);
    since.start();
    QVERIFY(!later.page(u"mail"_s));
    QVERIFY(checkOf(later));
    QCOMPARE_GE(since.elapsed(), 690);                      // The two clocks do not tick together.
}

void TestAppHub::openingAnAppTakesItsCheckOver_data()
{
    QTest::addColumn<bool>("isOpened");
    QTest::newRow("opened") << true;
    QTest::newRow("stays awake") << false;
}

void TestAppHub::openingAnAppTakesItsCheckOver()
{
    QFETCH(const bool, isOpened);
    Fixture hub(withMail, false, false, [](HubOptions& options) { checkAllTheTime(options); options.lookTimes.settled = 3'600'000; });
    Page* const page = checkOf(hub);
    QVERIFY(page);
    page->reportCommit(MailInbox);
    page->reportTitle(inboxTitle(3));
    QCOMPARE(hub.badge(u"mail"_s), 0);
    const int made = hub.log.views.created;
    if (isOpened) { hub.app->selectService(u"mail"_s); }
    else { hub.app->setWhenUnused(u"mail"_s, WhenUnused::StayAwake); }
    QCOMPARE(hub.page(u"mail"_s), page);
    QCOMPARE(hub.badge(u"mail"_s), 3);
    QCOMPARE(page->mutes, (QList<bool> { true, false }));
    QCOMPARE(page->widget()->window() == hub.app->mainWindow(), isOpened);
    page->reportTitle(inboxTitle(4));                       // From now on it is a page like any other.
    QCOMPARE(hub.badge(u"mail"_s), 4);
    QTest::qWait(60);
    QCOMPARE(hub.log.views.created, made);
    QCOMPARE(hub.page(u"mail"_s), page);

    const QPointer<Page> own = page;
    hub.app->selectService(u"one"_s);
    hub.app->setWhenUnused(u"mail"_s, WhenUnused::Check);
    hub.app->sleepService(u"mail"_s);
    QTRY_VERIFY(!own);
    QCOMPARE(hub.badge(u"mail"_s), 4);
    QVERIFY(checkOf(hub));
}

void TestAppHub::checksThatReadNothingAreSaidOnce()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected() || !QDBusConnection::systemBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    SleepManager system;
    QVERIFY(server.registered && system.registered);
    Fixture hub(withMail, false, true, checkAllTheTime);
    const QString text = u"Mail can't be checked right now. Comms Hub keeps trying."_s;
    QVERIFY(reads(hub, 5));
    const auto fails = [&]
    {
        const QPointer<Page> page = checkOf(hub);
        if (!page) { return false; }
        page->reportFailure(LoadFailure::Network, u"net::ERR_TIMED_OUT"_s);
        return QTest::qWaitFor([&] { return page.isNull(); });
    };
    for (int i = 1; i <= 3; ++i)
    {
        QCOMPARE(hub.badge(u"mail"_s), 5);
        QCOMPARE(server.bodies, QStringList());
        QVERIFY(fails());
    }
    QTRY_COMPARE(server.bodies, QStringList { text });
    QCOMPARE(hub.badge(u"mail"_s), 0);
    QTRY_VERIFY(shows(hub, u"Mail: can't be checked right now"_s));
    QCOMPARE(hub.app->services().state(u"mail"_s).status, ServiceStatus::Unloaded); // Nobody has opened it, so nothing is wrong with it.
    QVERIFY(!checkOf(hub, u"mail"_s, 100));                 // Now it has an hour.

    // The PC goes to sleep and comes back: one at once, as soon as there is a network again.
    const auto nextAfterSleep = [&]
    {
        if (!QTest::qWaitFor([&] { return system.isAskedToWait(); })) { return false; }
        emit system.PrepareForSleep(true);
        if (!QTest::qWaitFor([&] { return hub.app->lookPause() == LookPause::Unsaid; })) { return false; }
        emit system.PrepareForSleep(false);
        return !checkOf(hub, u"mail"_s, 1000) && checkOf(hub, u"mail"_s, 20000);
    };
    QVERIFY(nextAfterSleep());
    QVERIFY(fails());
    QTest::qWait(50);
    QCOMPARE(server.bodies.size(), 1);

    // One that reads something, though the number is the same.
    QVERIFY(nextAfterSleep());
    QVERIFY(reads(hub, 0));
    QTRY_VERIFY(shows(hub, u"Mail: checked every 5 min"_s));

    // An app that may not send alerts says it in the window.
    Fixture quiet([](HubConfig& config)
    {
        withMail(config);
        config.services.last().notifications.desktopEnabled = false;
    }, false, false, checkAllTheTime);
    for (int i = 1; i <= 2; ++i)
    {
        Page* const page = checkOf(quiet);
        QVERIFY(page);
        page->reportCrash(u"killed"_s);
        QTRY_VERIFY(!quiet.app->services().isLooking(u"mail"_s));
    }
    QCOMPARE(quiet.message(), QString());
    quiet.log.refused = u"mail"_s;                          // This one fails before it has begun.
    QTRY_COMPARE(quiet.message(), text);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::aCheckFindsTheAppSignedOut()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Fixture hub(withMail, false, true, [](HubOptions& options)
    {
        checkAllTheTime(options);
        options.lookTimes.limit = 1500;
        options.signedOutMs = 30;
    });
    QVERIFY(reads(hub, 5));
    const QPointer<Page> page = checkOf(hub);
    QVERIFY(page);
    page->reportCommit(MailSignIn);
    page->reportTitle(u"(1) Sign in"_s);
    QTest::qWait(100);
    QCOMPARE(hub.badge(u"mail"_s), 5);                      // It may be renewing its sign-in, so not before the end.
    QVERIFY(page && server.bodies.isEmpty());
    QTRY_VERIFY(!page);
    QTRY_COMPARE(server.bodies, QStringList { u"Mail is signed out. Messages do not arrive."_s });
    QCOMPARE(hub.badge(u"mail"_s), 0);
    QVERIFY(hub.app->services().state(u"mail"_s).signedOut);
    QVERIFY(!checkOf(hub, u"mail"_s, 200));
    QCOMPARE(server.bodies.size(), 1);

    // As soon as somebody has signed in, all is as before.
    hub.app->selectService(u"mail"_s);
    hub.page(u"mail"_s)->reportCommit(MailSignIn);
    hub.app->selectService(u"one"_s);
    hub.app->sleepService(u"mail"_s);
    QTRY_COMPARE(hub.message(), u"Mail is asleep. Signed out: no alerts until you sign in."_s); // Nothing of checks, for there are none.
    QVERIFY(!checkOf(hub, u"mail"_s, 100));
    hub.app->selectService(u"mail"_s);
    hub.page(u"mail"_s)->reportCommit(MailSignIn);
    hub.page(u"mail"_s)->reportCommit(MailInbox);
    hub.page(u"mail"_s)->reportTitle(inboxTitle(2));
    hub.app->selectService(u"one"_s);
    hub.app->sleepService(u"mail"_s);
    QVERIFY(reads(hub, 4));
    QCOMPARE(hub.badge(u"mail"_s), 4);
    QTRY_COMPARE(server.bodies.value(1), u"4 unread"_s);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::afterClearingNothingIsKnownOfTheAccount()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::sessionBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    NotificationServer server(false);
    Fixture hub([](HubConfig& config)
    {
        for (Service& service : config.services)
        {
            if (service.id == "gmail"_L1) { service.enabled = true; service.shortChecks = true; }
            if (service.id == "calendar"_L1) { service.enabled = true; }
        }
    }, false, true, [](HubOptions& options)
    {
        checkAllTheTime(options);
        options.lookTimes.limit = 1500;
        options.signedOutMs = 30;
    });
    QVERIFY(reads(hub, 3, u"gmail"_s));
    hub.app->clearData(u"gmail"_s);
    QVERIFY(press(u"Sign out and clear"_s));
    QTRY_COMPARE(hub.log.deleted, QStringList { u"gmail"_s });
    std::exchange(hub.log.answerDeletion, {})(true);

    // Somebody else signs in, and that through the calendar: Gmail has no page that could tell of it.
    QVERIFY(reads(hub, 40, u"gmail"_s));
    QCOMPARE(hub.badge(u"gmail"_s), 40);
    QVERIFY(reads(hub, 41, u"gmail"_s));
    QTRY_COMPARE(server.bodies, QStringList { u"41 unread"_s });

    // The next time nobody has asked to be signed out.
    Page* const page = checkOf(hub, u"gmail"_s);
    QVERIFY(page);
    page->reportCommit(MailSignIn);
    QTRY_COMPARE(server.bodies.value(1), u"Gmail is signed out. Messages do not arrive."_s);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::noCheckEndsWhileThePcSleeps()
{
#ifdef COMMSHUB_DBUS
    if (!QDBusConnection::systemBus().isConnected()) { QSKIP("needs the dbus-daemon program"); }
    SleepManager system;
    QVERIFY(system.registered);
    Fixture hub(withMail, false, true, [](HubOptions& options) { checkAllTheTime(options); options.lookTimes.limit = 1000; });
    QTRY_VERIFY(system.isAskedToWait());
    const QPointer<Page> page = checkOf(hub);
    QVERIFY(page);
    emit system.PrepareForSleep(true);
    QTRY_VERIFY(!system.isAskedToWait());                   // The program has heard of it.
    page->reportCommit(MailInbox);
    page->reportTitle(inboxTitle(3));
    QTest::qWait(1500);
    QVERIFY(page);
    emit system.PrepareForSleep(false);
    QTest::qWait(1000);
    QVERIFY(page);                                          // There is no network yet.
    QTRY_VERIFY_WITH_TIMEOUT(!page, 20000);
    QCOMPARE(hub.badge(u"mail"_s), 3);
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::noCheckBeginsWhileTheProgramEnds()
{
    Surroundings now { .isOffline = true };
    Fixture hub(withMail, false, false, [&](HubOptions& options) { checkAllTheTime(options); options.surroundings = [&] { return now; }; });
    hub.log.holdsWrites = true;
    // The session is ending, or somebody else has kept it from that.
    QTimer::singleShot(0, hub.app.get(), [&]
    {
        now = {};
        QTest::qWait(60);
        QVERIFY(!hub.app->services().isLooking(u"mail"_s));
        hub.log.answerWrite();
    });
    hub.app->saveNow();
    QVERIFY(reads(hub, 3));
    now.isOffline = true;
    if (const QPointer<Page> last = checkOf(hub, u"mail"_s, 50)) { QVERIFY(reads(hub, 3)); }

    hub.app->quit();
    QTRY_COMPARE(hub.log.writes, 2);
    now = {};
    QVERIFY(!checkOf(hub, u"mail"_s, 60));
    QCOMPARE(hub.quits, 0);
    hub.log.answerWrite();
    QCOMPARE(hub.quits, 1);
}

void TestAppHub::oneCheckAtATimeAndWhatEndsIt()
{
    Fixture hub([](HubConfig& config)
    {
        withMail(config);
        withMail(config);
        config.services.last().id = u"second"_s;
    }, false, false, checkAllTheTime);
    // In turns, whoever has waited longest. Never both.
    for (int i = 0; i < 3; ++i)
    {
        QVERIFY(reads(hub, 1, u"mail"_s));
        QVERIFY(reads(hub, 2, u"second"_s));
        QCOMPARE_LE(hub.log.views.live, 2);
    }
    // One that is open is left out, and nobody waits for it.
    hub.app->selectService(u"mail"_s);
    for (int i = 0; i < 3; ++i) { QVERIFY(reads(hub, 2, u"second"_s)); }
    hub.app->selectService(u"one"_s);
    hub.app->sleepService(u"mail"_s);
    while (!checkOf(hub, u"mail"_s, 50)) { QVERIFY(reads(hub, 2, u"second"_s)); } // Whose turn it still is.
    const auto endsIt = [&](const QString& id, const std::function<void()>& what)
    {
        const QPointer<Page> page = checkOf(hub, id);
        if (!page) { return false; }
        what();
        return QTest::qWaitFor([&] { return page.isNull() && !hub.app->services().isLooking(id); });
    };
    QVERIFY(endsIt(u"mail"_s, [&] { hub.app->setServiceEnabled(u"mail"_s, false); }));
    QVERIFY(endsIt(u"second"_s, [&] { hub.app->removeService(u"second"_s, true); }));
    QCOMPARE(hub.log.deleted, QStringList { u"second"_s });
    hub.app->setServiceEnabled(u"mail"_s, true);
    QVERIFY(reads(hub, 3));

    // A newer engine has to begin without any page of the old one, and it can wait.
    QPointer<Page> page = checkOf(hub);
    QVERIFY(page);
    bool wasLooking = true;
    hub.engine->onRestart = [&] { wasLooking = hub.app->services().isLooking(u"mail"_s); };
    hub.app->mainWindow()->hide();
    hub.updateEngine();
    QTest::qWait(200);
    QVERIFY(page);
    QCOMPARE(hub.log.restarts, 0);
    QVERIFY(reads(hub, 3));
    for (int i = 0; i < 50 && hub.log.restarts == 0; ++i) { QVERIFY(reads(hub, 3)); }
    QCOMPARE(hub.log.restarts, 1);
    QVERIFY(!wasLooking);
    QVERIFY(reads(hub, 4));
    QCOMPARE(hub.badge(u"mail"_s), 4);

    // The program ends in the middle of one, and the page has a last word.
    page = checkOf(hub);
    QVERIFY(page);
    page->onDestroy = [last = static_cast<test::FakeWebView*>(page)]
    {
        last->reportCommit(MailSignIn);
        last->reportTitle(inboxTitle(99));
    };
    hub.app.reset();
    QVERIFY(!page);
    QCOMPARE(hub.log.views.live, 0);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::anAppThatIsNotCheckedIsLeftAlone_data()
{
    using Edit = std::function<void(HubConfig&, Service&)>;
    QTest::addColumn<Edit>("edit");
    QTest::addColumn<bool>("isAsked");                      ///< Whether anything goes on at all.
    QTest::newRow("as it always was") << Edit([](HubConfig&, Service& mail) { mail.shortChecks = false; }) << false;
    QTest::newRow("stays awake") << Edit([](HubConfig&, Service& mail) { mail.keepAlive = true; }) << false;
    QTest::newRow("not one of these") << Edit([](HubConfig&, Service& mail) { mail.url = QUrl(u"https://discord.com/app"_s); }) << false;
    QTest::newRow("hidden") << Edit([](HubConfig&, Service& mail) { mail.enabled = false; }) << false;
    QTest::newRow("nothing to check for") << Edit([](HubConfig& config, Service& mail)
    {
        config.settings.notificationsEnabled = false;
        mail.notifications.badgeEnabled = false;
    }) << true;
}

void TestAppHub::anAppThatIsNotCheckedIsLeftAlone()
{
    using Edit = std::function<void(HubConfig&, Service&)>;
    QFETCH(const Edit, edit);
    QFETCH(const bool, isAsked);
    int asked = 0;
    Fixture hub([&](HubConfig& config)
    {
        withMail(config);
        Service mail = config.services.takeLast();
        edit(config, mail);
        config.services.append(mail);
    }, false, false, [&](HubOptions& options)
    {
        checkAllTheTime(options);
        options.surroundings = [&asked] { ++asked; return Surroundings(); };
    });
    const bool isAwake = hub.app->services().view(u"mail"_s);
    const int made = hub.log.views.created;
    QVERIFY(!checkOf(hub, u"mail"_s, 150));
    QCOMPARE(hub.log.views.created, made);
    QCOMPARE(asked > 0, isAsked);
    QCOMPARE(hub.app->lookPause(), LookPause::None);
    if (isAwake || !hub.app->snapshot().find(u"mail"_s)->service.enabled) { return; }

    // Its number goes with its page.
    hub.app->selectService(u"mail"_s);
    hub.page(u"mail"_s)->reportCommit(hub.page(u"mail"_s)->service.url);
    hub.page(u"mail"_s)->reportTitle(hub.page(u"mail"_s)->service.url.host() == "discord.com"_L1 ? u"(5) Discord"_s : inboxTitle(5));
    hub.app->selectService(u"one"_s);
    hub.app->setServiceNotifications(u"mail"_s, { .desktopEnabled = !isAsked, .badgeEnabled = true });
    QCOMPARE(hub.badge(u"mail"_s), 5);
    hub.app->setServiceNotifications(u"mail"_s, { .desktopEnabled = true, .badgeEnabled = !isAsked });
    hub.app->sleepService(u"mail"_s);
    hub.app->setServiceNotifications(u"mail"_s, { .desktopEnabled = true, .badgeEnabled = true });
    QCOMPARE(hub.badge(u"mail"_s), 0);
}

void TestAppHub::saysNothingOfASleepThatCostsNoAlerts()
{
    for (const bool forAll : { false, true })
    {
        Fixture hub([&](HubConfig& config)
        {
            for (Service& service : config.services)
            {
                if (service.id == "tasks"_L1) { service.enabled = true; }
                if (service.id == "two"_L1) { service.notifications.desktopEnabled = forAll; }
            }
            config.settings.notificationsEnabled = !forAll;
        });
        QVERIFY(bringToFront(hub.app->mainWindow()));
        for (const QString& id : { u"two"_s, u"tasks"_s, u"three"_s }) { hub.app->selectService(id); }
        hub.app->sleepService(u"one"_s);
        QCOMPARE(hub.message(), u"one is asleep. No alerts until you open it."_s);
        QVERIFY(!hub.pressInMessage(u"Stay awake"_s));      // The user has just said what he wants.
        dismissMessage(hub);
        sleepAllBut(u"three"_s, hub);
        comeBack(hub);
        Fixture::settle();
        QCOMPARE(hub.message(), QString());
        for (const QString& id : { u"one"_s, u"two"_s, u"tasks"_s }) { QVERIFY(!isToldOf(id, hub)); }
    }
}

void TestAppHub::theDockSaysThatAnAppFellAsleep()
{
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    hub.app->selectService(u"two"_s);
    sleepAllBut(u"three"_s, hub);
    hub.app->reveal();
    QWidget* const bubble = hub.page(u"three"_s)->widget()->window();
    QVERIFY(bringToFront(bubble));
    QTRY_COMPARE(bubble->findChild<Messages*>()->text(), u"one is asleep. No alerts until you open it."_s);
}

void TestAppHub::restartsForAnUpdateTheWayItWas()
{
    Fixture hub({}, false, false, offerUpdate);
    QList<bool> restarts;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&](bool hidden) { restarts.append(hidden); });
    QTRY_COMPARE(hub.message(), u"Comms Hub 9.1.0 is ready."_s);
    hub.page(u"one"_s)->guest = { true, true, 0, false };   // Unsent text.
    QVERIFY(hub.pressInMessage(u"Restart now"_s));
    QTRY_COMPARE(openQuestions().size(), 1);
    QCOMPARE(openQuestions().first()->defaultButton()->text(), u"Cancel"_s);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QVERIFY(restarts.isEmpty());
    hub.app->restartForUpdate();
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Restart"_s));
    QTRY_COMPARE(restarts, QList<bool> { false });
    QCOMPARE(hub.quits, 0);

    // From the tray's menu, with no window open: it stays that way.
    Fixture hidden({}, true, false, offerUpdate);
    restarts.clear();
    connect(hidden.app.get(), &HubApp::restartRequested, hidden.app.get(), [&](bool isHidden) { restarts.append(isHidden); });
    hidden.app->restartForUpdate();
    QTRY_COMPARE(restarts, QList<bool> { true });
}

void TestAppHub::asksOnceAPackageIsInstalled()
{
    const auto package = std::make_shared<PreparedWay::Package>();
    Fixture hub({}, false, false, [&](HubOptions& options)
    {
        options.updateParts = [package]()
        {
            Updater::Parts parts;
            parts.way = std::make_unique<PreparedWay>(package);
            return parts;
        };
    });
    int restarts = 0;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&]() { ++restarts; });
    QTRY_COMPARE(hub.message(), u"Comms Hub 9.1.0 is ready."_s);
    QVERIFY(hub.pressInMessage(u"Install now"_s));
    QCOMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Installing);
    Fixture::settle();
    QVERIFY(openQuestions().isEmpty());
    hub.page(u"one"_s)->guest = { true, true, 0, false };   // Written while the package manager was at work.
    package->waits = false;
    QTRY_COMPARE(openQuestions().size(), 1);
    QVERIFY(press(u"Cancel"_s));
    Fixture::settle();
    QCOMPARE(restarts, 0);
    QVERIFY(hub.app->snapshot().update.isInstalled);
    QCOMPARE(hub.app->snapshot().update.status, UpdateInfo::Status::Ready);

    hub.page(u"one"_s)->guest = { true, false, 0, false };
    hub.app->restartForUpdate();
    QTRY_COMPARE(restarts, 1);
    QCOMPARE(package->installed.load(), 1);                 // No second password.
}

void TestAppHub::theTrayOffersTheRestart()
{
#ifdef COMMSHUB_DBUS
    if (QGuiApplication::platformName() != "xcb"_L1 || !QDBusConnection::sessionBus().isConnected()) { QSKIP("needs X11 and the dbus-daemon program"); }
    QProcess tray;
    startSelf(tray, { u"--tray"_s });
    QVERIFY(tray.waitForReadyRead(10000));
    const auto entry = []() -> QAction*
    {
        for (const QWidget* widget : QApplication::topLevelWidgets())
        {
            for (QAction* action : widget->actions()) { if (action->text().startsWith(u"Restart for"_s)) { return action; } }
        }
        return nullptr;
    };
    Fixture hub({}, true, true, offerUpdate);
    QList<bool> restarts;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&](bool hidden) { restarts.append(hidden); });
    QTRY_VERIFY(entry());
    QCOMPARE(entry()->text(), u"Restart for 9.1.0"_s);
    entry()->trigger();
    QTRY_COMPARE(restarts, QList<bool> { true });

    // With the setting off there is nothing to restart for.
    Settings settings = hub.app->snapshot().settings;
    settings.installUpdates = false;
    hub.app->changeSettings(settings);
    QTRY_VERIFY(!entry());
#else
    QSKIP("built without D-Bus");
#endif
}

void TestAppHub::saysOnceWhichVersionRunsNow()
{
    const auto standard = [](HubOptions& options) { options.standardProfile = true; options.firstUpdateCheckMs = 1000000; options.launch = [](const QUrl&) { return true; }; };
    const auto last = [](const QString& version) { return [version](HubConfig& config) { config.settings.lastVersion = version; }; };
    const QString current = QString::fromLatin1(version());
    Fixture updated(last(u"1.0.0"_s), false, false, standard);
    QTRY_COMPARE(updated.message(), u"Comms Hub is now %1."_s.arg(current));
    // The words are painted. A screen reader has to find them as well.
    QVERIFY(std::ranges::any_of(updated.app->mainWindow()->findChildren<QWidget*>(), [&](const QWidget* one) { return one->isVisible() && one->accessibleName() == updated.message(); }));
    QCOMPARE(updated.app->snapshot().settings.lastVersion, current);
    for (const QString& nothingNew : { current, QString(), u"99.0.0"_s })
    {
        Fixture hub(last(nothingNew), false, false, standard);
        Fixture::settle();
        QCOMPARE(hub.message(), QString());
        QCOMPARE(hub.app->snapshot().settings.lastVersion, current);
    }
    // And whoever has "Start in the tray" on still gets the window back that he had before a restart.
    Fixture hub([](HubConfig& config) { config.settings.startMinimized = true; }, false, false, [](HubOptions& options) { options.startShown = true; });
    QVERIFY(hub.app->mainWindow()->isVisible());
}

/** The windows are drawn when the event loop comes round again. Two presses can arrive before that. */
void TestAppHub::aPressMeetsWhatIsTrueNow()
{
    const auto click = [](const QWidget* button)
    {
        QVERIFY(button);
        const QPoint inWindow = button->mapTo(button->window(), button->rect().center());
        const QPoint onScreen = button->mapToGlobal(button->rect().center());
        for (const bool down : { true, false })             // As the window system hands it over, and nothing else in between.
        {
            QMouseEvent event(down ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease, inWindow, onScreen, Qt::LeftButton, down ? Qt::LeftButton : Qt::NoButton, {});
            QCoreApplication::sendEvent(button->window()->windowHandle(), &event);
        }
    };
    const auto named = [](const QWidget* window, const QString& name) -> const QWidget*
    {
        for (const auto* button : window->findChildren<const QAbstractButton*>()) { if (button->isVisible() && button->accessibleName().startsWith(name)) { return button; } }
        return nullptr;
    };
    {
        Fixture hub;
        MainWindow* window = hub.app->mainWindow();
        window->resize(1280, 700);                          // A narrow window does not ask the settings.
        const auto collapsed = [&] { return hub.app->config().config().settings.sidebarCollapsed; };
        QVERIFY(collapsed());
        const QWidget* const gear = named(window, u"Settings"_s);
        click(gear);
        QVERIFY(!collapsed());
        click(gear);
        QVERIFY(collapsed());
        hub.settle();
        QVERIFY(collapsed() && !window->isSidebarOpen());
    }
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    QVERIFY(stage);
    const qsizetype open = stage->last().size();
    const QWidget* strip = nullptr;
    for (const DockStage::Piece& piece : stage->last()) { if (named(piece.window, u"two"_s)) { strip = piece.window; } }
    QVERIFY(strip);
    click(named(strip, u"two"_s));
    click(named(strip, u"one"_s));                          // It was the open one until just now, and a press on that folds the dock.
    QCOMPARE(hub.app->config().config().settings.activeServiceId, u"one"_s);
    QCOMPARE(stage->last().size(), open);
}

/** Without Qt's part for X11, or with an X server that does not work, the restart ends on Wayland again. */
void TestAppHub::doesNotAskTwiceForARestartThatDidNotHelp()
{
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [](HubOptions& options)
    {
        options.dockStage = [](ScreenWatch&, QString* problem) { *problem = u"No place for it."_s; return std::unique_ptr<DockStage>(); };
        options.dockPlatform = [] { return "xcb"_ba; };
    });
    int restarts = 0;
    connect(hub.app.get(), &HubApp::restartRequested, hub.app.get(), [&] { ++restarts; });
    QVERIFY(hub.app->mainWindow() && hub.app->mainWindow()->isVisible());
    QVERIFY(!hub.app->snapshot().dockSupported);
    QVERIFY(hub.app->snapshot().dockUnavailableReason.contains(u"X11 did not start"_s));
    QVERIFY(hub.app->snapshot().dockNote.isEmpty());
    hub.app->enterDockMode();
    Fixture::settle();
    QVERIFY(openQuestions().isEmpty());
    QCOMPARE(restarts, 0);
    QCOMPARE(hub.message(), hub.app->snapshot().dockUnavailableReason);
}

void TestAppHub::theDockStepsAsideForAPageInFullScreen()
{
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    QVERIFY(stage);
    QVERIFY(!hub.app->mainWindow());
    Page* page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    const qsizetype open = stage->last().size();
    QVERIFY(open > 1);
    page->enterFullScreen();
    QVERIFY(stage->last().isEmpty());
    page->leaveFullScreen();
    QCOMPARE(stage->last().size(), open);

    // Two at once, one of them in a window of its own.
    Page* popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/call"_s));
    QVERIFY(popup);
    hub.app->reveal();                                      // On this small screen the pop-out has folded the dock.
    page->enterFullScreen();
    popup->enterFullScreen();
    popup->leaveFullScreen();
    QVERIFY(stage->last().isEmpty());

    // It asks something: the dock is there before the question is, or that would lie under it.
    bool wasThere = false;
    connect(stage, &DockStage::dialogOpens, stage, [&] { wasThere = !stage->last().isEmpty(); });
    hub.app->externalLink(*page, QUrl(u"zoommtg://example.com/join"_s), true);
    QCOMPARE(openQuestions().size(), 1);
    QVERIFY(!page->inFullScreen && wasThere);
    openQuestions().first()->reject();
    QTRY_VERIFY(openQuestions().isEmpty());

    // Another app is opened: the film of the one before must not stay in front of it.
    page->enterFullScreen();
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(!page->inFullScreen);
    QCOMPARE(stage->last().size(), open);

    // A page that ends in full screen leaves no hole.
    Page* two = hub.page(u"two"_s);
    two->reportCommit(two->url());
    two->enterFullScreen();
    QVERIFY(stage->last().isEmpty());
    hub.app->sleepService(u"two"_s);
    hub.app->selectService(u"three"_s);
    QTRY_COMPARE(stage->last().size(), open);
}

void TestAppHub::whoAsksForTheDockGetsIt()
{
    QPointer<FakeDockStage> stage;
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; }, true, false, [&](HubOptions& options) { offerDock(options, stage); });
    QVERIFY(stage);
    QCOMPARE(stage->last().size(), 1);                      // Hidden means folded.
    QVERIFY(!stage->isCalled() && stage->keysGiven.isEmpty());
    Page* page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    page->enterFullScreen();
    hub.app->reveal();                                      // "Show dock", a second start, a click on an alert.
    QVERIFY(!page->inFullScreen);
    QVERIFY(stage->isCalled());
    QCOMPARE(stage->keysGiven.size(), 1);
    QVERIFY(stage->last().size() > 1);
}

/** On a real desktop with a window manager: the one place where all parts of it come together. */
void TestAppHub::theDockTakesNoKeyboardByItself()
{
    if (QGuiApplication::platformName() != "xcb"_L1 && QGuiApplication::platformName() != "windows"_L1) { QSKIP("needs X11 or Windows"); }
    QWidget other;
    other.setGeometry(900, 100, 300, 300);
    other.show();
    if (!bringToFront(&other)) { QSKIP("needs a window manager"); }
    Fixture hub([](HubConfig& config) { config.settings.windowMode = WindowMode::Dock; });
    QWidget* const page = hub.page(u"one"_s)->widget();
    hub.page(u"one"_s)->reportCommit(OneHome);
    QTRY_VERIFY(page->isVisible());
    QTest::qWait(500);
    QVERIFY(other.isActiveWindow());
    QTest::mouseClick(page->window()->windowHandle(), Qt::LeftButton, {}, page->mapTo(page->window(), page->rect().center()));
    QTRY_VERIFY(page->window()->isActiveWindow());
    QVERIFY(bringToFront(&other));
    hub.app->reveal();
    QTRY_VERIFY(page->window()->isActiveWindow());
}

void TestAppHub::theDockIsAwayWhileAFilmFillsItsScreen()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); } // tst_ui_windows does it on Windows.
    QWidget film;                                           // The stage knows only the windows of the dock. This one is a stranger.
    film.show();
    if (!bringToFront(&film)) { QSKIP("needs a window manager"); }
    ScreenWatch screens;
    const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QVERIFY(stage);
    QWidget page;
    DockStage::dress(page, true);
    const QList<DockStage::Piece> pieces { { .window = &page, .spot = { {}, DockCorner::BottomRight }, .size = { 300, 200 }, .inset = {}, .takesKeys = true } };
    stage->arrange(pieces);
    QTest::qWait(200);
    QVERIFY(page.isVisible());                              // A window of common size is nothing to step aside for.

    film.hide();                                            // Shown anew, because windows of this program are not listened to.
    film.showFullScreen();
    QTRY_VERIFY(!page.isVisible());
    stage->arrange(pieces);
    QVERIFY(!page.isVisible());
    film.hide();
    QTRY_VERIFY(page.isVisible());

    film.showFullScreen();
    QTRY_VERIFY(!page.isVisible());
    stage->call();
    QVERIFY(page.isVisible());
    QTRY_VERIFY(page.isActiveWindow());
}

void TestAppHub::aNewDockWindowIsPutBackAFewTimes()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    ScreenWatch screens;
    const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QVERIFY(stage);
    QWidget strip;
    DockStage::dress(strip, false);
    stage->arrange({ { .window = &strip, .spot = { {}, DockCorner::BottomRight }, .size = { 60, 200 }, .inset = {} } });
    QVERIFY(strip.isVisible());
    QTest::qWait(300);
    const QRect place = strip.geometry();
    strip.setGeometry(place.adjusted(-90, -20, 0, 0));      // As i3 does with a narrow window, at any time after showing it.
    QTRY_COMPARE(strip.geometry(), place);
    // One that insists has its way.
    const auto insist = [&] { strip.setGeometry(place.translated(-50, 0)); QTest::qWait(50); return strip.geometry() != place; };
    QTRY_VERIFY(insist());
}

/** What the user sees of a real desktop in the middle of `window`. */
static QColor onTheScreen(const QWidget& window)
{
    const QPoint at = window.geometry().center();
    return window.screen()->grabWindow(0, at.x(), at.y(), 1, 1).toImage().pixelColor(0, 0);
}

static void fill(QWidget& window, Qt::GlobalColor colour)
{
    QPalette palette = window.palette();
    palette.setColor(QPalette::Window, colour);
    window.setPalette(palette);
    window.setAutoFillBackground(true);
}

void TestAppHub::theDockIsNotMinimisedWithAnotherWindow()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    QWidget other;                                          // One of this program: a pop-out, or the full window just before the dock comes.
    other.setGeometry(700, 100, 300, 200);
    other.show();
    if (!bringToFront(&other)) { QSKIP("needs a window manager"); }
    ScreenWatch screens;
    const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QVERIFY(stage);
    QWidget page;
    DockStage::dress(page, true);
    const QList<DockStage::Piece> pieces { { .window = &page, .spot = { {}, DockCorner::BottomRight }, .size = { 300, 200 }, .inset = {}, .takesKeys = true } };
    stage->arrange(pieces);
    QTest::qWait(300);
#ifndef Q_OS_WIN
    QCOMPARE(ownerOf(page), 0u);                            // Qt says "to all windows of the program", and KWin minimises it with any of them.
#endif
    other.showMinimized();
    QTest::qWait(500);
    QVERIFY(other.isMinimized());
    QVERIFY(!page.isMinimized());

    // "Show the desktop" may take it all the same. It is in no taskbar, so whoever calls it has no other way to get it.
    page.showMinimized();
    QTest::qWait(300);
    QVERIFY(page.isMinimized());
    stage->call();
    QTRY_VERIFY(!page.isMinimized());
    QTRY_VERIFY(page.windowHandle()->isExposed());
}

void TestAppHub::aQuestionStaysInFrontOfTheDock()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    ScreenWatch screens;
    const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QVERIFY(stage);
    QWidget page;
    QWidget strip;
    QWidget handle;
    DockStage::dress(page, true);
    DockStage::dress(strip, false);
    DockStage::dress(handle, false);
    fill(page, Qt::blue);
    fill(strip, Qt::green);
    const DockSpot spot { {}, DockCorner::BottomRight };
    const QList<DockStage::Piece> open { { .window = &page, .spot = spot, .size = { 600, 500 }, .inset = {}, .takesKeys = true },
                                         { .window = &strip, .spot = spot, .size = { 500, 400 }, .inset = {} } }; // As if they met.
    const QList<DockStage::Piece> folded { { .window = &handle, .spot = spot, .size = { 20, 100 }, .inset = {} } };
    stage->arrange(open);
    QTest::qWait(300);
    QDialog question(&page);
    question.setWindowFlag(Qt::FramelessWindowHint);
    fill(question, Qt::red);
    question.resize(300, 200);
    question.open();
    question.move(page.geometry().center() - question.rect().center());
    QTRY_COMPARE(onTheScreen(question), QColor(Qt::red));
    QDialog above(&question);
    above.setWindowFlag(Qt::FramelessWindowHint);
    fill(above, Qt::yellow);
    above.resize(100, 100);
    above.open();
    above.move(question.geometry().center() - above.rect().center());
    QTRY_COMPARE(onTheScreen(above), QColor(Qt::yellow));

    stage->arrange(folded);
    QTest::qWait(300);
    stage->arrange(open);
    QTest::qWait(500);
    QCOMPARE(onTheScreen(above), QColor(Qt::yellow));
    above.close();
    QTRY_COMPARE(onTheScreen(question), QColor(Qt::red));
}

void TestAppHub::thePageStaysInFrontOfItsEdge()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    ScreenWatch screens;
    const std::unique_ptr<DockStage> stage = DockStage::create(screens, nullptr);
    QVERIFY(stage);
    QWidget edge;
    QWidget page;
    DockStage::dress(edge, false);
    DockStage::dress(page, true);
    fill(edge, Qt::green);
    fill(page, Qt::blue);
    const DockSpot spot { {}, DockCorner::BottomRight };
    stage->arrange({ { .window = &edge, .spot = spot, .size = { 400, 300 }, .inset = {} },
                     { .window = &page, .spot = spot, .size = { 400, 300 }, .inset = {}, .takesKeys = true } });
    QTRY_COMPARE(onTheScreen(page), QColor(Qt::blue));
    QTest::qWait(300);
    edge.raise();                                           // As GNOME's window manager does when a window of the program closes.
    onTheScreen(edge);                                      // Qt sends it with the next question.
    QTest::qWait(300);
    QCOMPARE(onTheScreen(page), QColor(Qt::blue));
}

void TestAppHub::aCalledWindowComesToThisDesktop()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs X11"); }
    Fixture hub;
    if (!bringToFront(hub.app->mainWindow())) { QSKIP("needs a window manager"); }
    QVERIFY(!desktops::isElsewhere(*hub.app->mainWindow()));
    desktops::send(*hub.app->mainWindow(), 1);
    if (!QTest::qWaitFor([&] { return desktops::isElsewhere(*hub.app->mainWindow()); }, 2000)) { QSKIP("this window manager has one desktop"); }
    hub.app->reveal();
    QTRY_VERIFY(!desktops::isElsewhere(*hub.app->mainWindow()));
    QTRY_VERIFY(hub.app->mainWindow()->isActiveWindow());
}

void TestAppHub::theOpenAppIsTheOneThatIsSeen()
{
    Fixture hub([](HubConfig& config) { for (Service& service : config.services) { service.keepAlive = service.id == u"two"_s; } });
    Page* const one = hub.page(u"one"_s);
    QTRY_VERIFY(hub.page(u"two"_s));                        // It waits for the open one.
    Page* const two = hub.page(u"two"_s);
    QCOMPARE(one->paces, QList<Pace> { Pace::Full });
    QCOMPARE(two->paces, QList<Pace> { Pace::Hidden });
    hub.app->selectService(u"two"_s);
    Fixture::settle();
    QCOMPARE(one->paces, (QList<Pace> { Pace::Full, Pace::Hidden }));
    QCOMPARE(two->paces, (QList<Pace> { Pace::Hidden, Pace::Full }));

    // Home is no app, and covers the page.
    hub.app->selectService(QString());
    Fixture::settle();
    for (const auto& page : hub.log.views.all) { QCOMPARE(page->paces.last() != Pace::Hidden, page == hub.app->services().activeView()); }
}

void TestAppHub::anAppThatGoesWhileItOpens_data()
{
    QTest::addColumn<bool>("removed");
    QTest::newRow("removed") << true;
    QTest::newRow("hidden") << false;
}

/** The one that is open then has its page on the screen, and keeps it when the other one's page has gone. */
void TestAppHub::anAppThatGoesWhileItOpens()
{
    QFETCH(const bool, removed);
    Fixture hub;
    Page* const one = hub.page(u"one"_s);
    one->reportCommit(OneHome);
    Fixture::settle();
    const auto* const area = hub.app->mainWindow()->findChild<PageArea*>();
    QVERIFY(area);
    hub.app->selectService(u"two"_s);
    Fixture::settle();
    QVERIFY(area->showsState());                            // "Opening two"
    if (removed) { hub.app->removeService(u"two"_s, false); }
    else { hub.app->setServiceEnabled(u"two"_s, false); }
    QTRY_COMPARE(hub.log.views.live, 1);
    Fixture::settle();
    QCOMPARE(hub.app->snapshot().activeId, u"one"_s);
    QCOMPARE(area->page(), one->widget());
    QVERIFY(one->widget()->isVisible());
    QVERIFY(!area->showsState());
}

void TestAppHub::aPageBesideOtherWorkIsSlowed_data()
{
    QTest::addColumn<bool>("dock");
    QTest::newRow("window") << false;
    QTest::newRow("dock") << true;
}

/** The whole way: the desktop, the windows, the switch and the page. The rules themselves are tested in tst_core_pace and tst_app_pace. */
void TestAppHub::aPageBesideOtherWorkIsSlowed()
{
    QFETCH(bool, dock);
    constexpr int Soon = int(UseGraceMs) + 3000;
    QPointer<FakeDockStage> stage;
    Fixture hub([&](HubConfig& config)
    {
        config.settings.windowMode = dock ? WindowMode::Dock : WindowMode::Full;
    }, false, false, [&](HubOptions& options) { offerDock(options, stage); });
    Page* const page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    QTRY_VERIFY(page->widget()->isVisible());
    QWidget other;
    other.setGeometry(20, 20, 200, 200);
    other.show();
    if (!bringToFront(&other)) { QSKIP("needs an active window"); }
    QTRY_COMPARE_WITH_TIMEOUT(page->paces.last(), Pace::Slow, Soon);
    QVERIFY(page->widget()->isVisible());

    const auto change = [&](bool slow)
    {
        Settings settings = hub.app->config().config().settings;
        settings.slowUnusedPages = slow;
        hub.app->changeSettings(settings);
    };
    change(false);
    QCOMPARE(page->paces.last(), Pace::Full);
    change(true);
    QTRY_COMPARE(page->paces.last(), Pace::Slow);

    // An alert of its own is news in the page as well.
    hub.notify(u"one"_s, OneHome);
    QCOMPARE(page->paces.last(), Pace::Full);
    QTRY_COMPARE_WITH_TIMEOUT(page->paces.last(), Pace::Slow, Soon);

    // Its film stays smooth on this screen while the work goes on beside it. The dock steps aside for it.
    page->enterFullScreen();
    QCOMPARE(page->paces.last(), Pace::Full);
    QTest::qWait(300);
    QCOMPARE(page->widget()->isVisible(), !dock);           // This page has no window of its own for that.
    QCOMPARE(page->paces.last(), Pace::Full);
    page->leaveFullScreen();
    QTRY_VERIFY(page->widget()->isVisible());

    // Folded up, or minimised.
    if (dock)
    {
        QAbstractButton* fold = nullptr;
        for (const DockStage::Piece& piece : stage->last())
        {
            for (QAbstractButton* button : piece.window->findChildren<QAbstractButton*>()) { if (button->accessibleName().startsWith(u"Collapse"_s)) { fold = button; } }
        }
        QVERIFY(fold);
        fold->click();
    }
    else { hub.app->mainWindow()->showMinimized(); }
    QTRY_COMPARE(page->paces.last(), Pace::Hidden);
    hub.app->reveal();
    QTRY_VERIFY(page->widget()->isVisible());
    QTRY_COMPARE(page->paces.last(), Pace::Full);
}

void TestAppHub::aPopOutIsSlowedOnItsOwn()
{
    constexpr int Soon = int(UseGraceMs) + 3000;
    Fixture hub;
    Page* const one = hub.page(u"one"_s);
    one->reportCommit(OneHome);
    Page* const popup = hub.popup(u"one"_s, QUrl(u"https://one.example.com/thread"_s));
    QVERIFY(popup);
    popup->reportCommit(QUrl(u"https://one.example.com/thread"_s));
    if (!bringToFront(popup->widget()->window())) { QSKIP("needs an active window"); }
    QTRY_COMPARE_WITH_TIMEOUT(one->paces.last(), Pace::Slow, Soon);
    QCOMPARE(popup->paces.last(), Pace::Full);
    if (!bringToFront(hub.app->mainWindow())) { QSKIP("needs a window manager"); }
    QTRY_COMPARE(one->paces.last(), Pace::Full);
    QTRY_COMPARE_WITH_TIMEOUT(popup->paces.last(), Pace::Slow, Soon);

    // It can be seen whatever app is open in the window.
    hub.app->selectService(u"two"_s);
    QTRY_COMPARE(one->paces.last(), Pace::Hidden);
    QCOMPARE(popup->paces.last(), Pace::Slow);

    // An engine that can't do it is not asked to.
    hub.log.canSlowPages = false;
    QVERIFY(!hub.app->snapshot().canSlowPages);
}

void TestAppHub::thePanelHearsOfAnOldEngine()
{
    Fixture hub;
    QVERIFY(!hub.app->snapshot().engineLacksFixes);
    hub.log.lacksFixes = true;
    QVERIFY(hub.app->snapshot().engineLacksFixes);
}

#ifdef Q_OS_LINUX
/** The engine has the files of the profiles open in a way that lets every program we start have them. */
void TestAppHub::whatOpensALinkGetsNoneOfOurFiles()
{
    if (QGuiApplication::platformName() != "xcb"_L1) { QSKIP("needs a desktop that opens links"); }
    QTemporaryDir folder;
    const QString heard = folder.filePath(u"heard"_s);
    QFile program(folder.filePath(u"xdg-open"_s));
    QVERIFY(program.open(QIODevice::WriteOnly));
    program.write("#!/bin/sh\nls -l /proc/$$/fd > '" + heard.toLocal8Bit() + ".new'\nmv '" + heard.toLocal8Bit() + ".new' '" + heard.toLocal8Bit() + "'\n");
    program.close();
    QVERIFY(program.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    const auto restore = qScopeGuard([before = qgetenv("PATH")] { qputenv("PATH", before); });
    qputenv("PATH", folder.path().toLocal8Bit() + ':' + qgetenv("PATH"));
    const int secret = ::open(folder.filePath(u"secret"_s).toLocal8Bit().constData(), O_RDWR | O_CREAT, 0600);
    QVERIFY(secret > STDERR_FILENO);
    const auto close = qScopeGuard([secret] { ::close(secret); });

    QVERIFY(openOutside(QUrl(u"https://example.com/"_s)));
    QTRY_VERIFY(QFile::exists(heard));
    QFile list(heard);
    QVERIFY(list.open(QIODevice::ReadOnly));
    const QByteArray files = list.readAll();
    QVERIFY(files.contains("xdg-open"));                    // The program itself, as the shell reads it.
    QVERIFY2(!files.contains("secret"), files);
    QCOMPARE(::write(secret, "x", 1), 1);                   // It is still ours.
}
#endif

void TestAppHub::keepsSettingsWithTheirOwnActions()
{
    Fixture hub;
    Settings settings = hub.app->config().config().settings;
    hub.app->selectService(u"two"_s);
    // A settings page drawn before the selection changed sends the old one back.
    settings.sleepAfterMinutes = 30;
    settings.launchAtLogin = true;
    hub.app->changeSettings(settings);
    const Settings& after = hub.app->config().config().settings;
    QCOMPARE(after.activeServiceId, u"two"_s);
    QCOMPARE(after.sleepAfterMinutes, 30);
    QVERIFY2(!after.launchAtLogin, "a test profile must not register a login item");
}

void TestAppHub::restartsAnOutdatedEngineWhenQuiet()
{
    Fixture hub;
    hub.app->selectService(u"two"_s);
    const QUrl deep(u"https://two.example.com/#chat/7"_s);
    hub.page(u"one"_s)->reportCommit(OneHome);
    hub.page(u"two"_s)->reportCommit(deep);
    hub.app->mainWindow()->activateWindow();
    QTRY_VERIFY(hub.app->mainWindow()->isActiveWindow());
    const QPointer<Page> before = hub.page(u"two"_s);

    hub.updateEngine();
    QTest::qWait(200);
    QCOMPARE(hub.log.restarts, 0); // Never under the user's hands.
    QCOMPARE(hub.page(u"two"_s), before.data());

    hub.app->mainWindow()->hide();
    QTRY_COMPARE(hub.log.restarts, 1);
    QCOMPARE(hub.log.loadedAtRestart, QStringList());
    QTRY_VERIFY(!before);
    QCOMPARE(hub.app->services().loadedIds(), (QStringList { u"one"_s, u"two"_s }));
    QCOMPARE(hub.page(u"two"_s)->loads, QList<QUrl> { deep });
    QCOMPARE(hub.log.views.live, 2);
    QTest::qWait(200);
    QCOMPARE(hub.log.restarts, 1);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
}

void TestAppHub::restartsNoEngineUnderSomethingUnsaved()
{
    Fixture hub;
    hub.app->mainWindow()->hide();
    Page* page = hub.page(u"one"_s);
    page->reportCommit(OneHome);
    page->guest.draft = true;
    hub.updateEngine();
    QTRY_COMPARE_GE(page->questions, 2);
    page->guest = { false, false, 0, false }; // A hung page may hold a draft as well.
    const int asked = page->questions;
    QTRY_COMPARE_GE(page->questions, asked + 2);
    page->guest = { true, false, 0, false };
    QVERIFY(hub.popup(u"one"_s, QUrl(u"https://one.example.com/pop"_s)));
    for (QWidget* window : QApplication::topLevelWidgets()) { if (qobject_cast<PopupWindow*>(window)) { window->hide(); } }
    QTest::qWait(200);
    QCOMPARE(hub.log.restarts, 0);
    QCOMPARE(hub.page(u"one"_s), page);

    // Every page happened to sleep, so the engine moved on without help.
    hub.log.outdated = false;
    QTest::qWait(50);
    const int last = page->questions;
    QTest::qWait(150);
    QCOMPARE(page->questions, last);
}

void TestAppHub::saysWhenAnOutdatedEngineCannotRestart()
{
    Fixture hub({}, false, false, [](HubOptions& options) { options.outdatedWarningMs = 1000; });
    const auto told = [&]()
    {
        const auto* messages = hub.app->mainWindow()->findChild<Messages*>();
        return messages && messages->text().contains(u"security update"_s);
    };
    hub.updateEngine();
    QTest::qWait(30);
    QVERIFY(!told());
    QTRY_VERIFY(told());
}

void TestAppHub::endsWithEverythingOpen()
{
    Fixture hub;
    hub.page(u"one"_s)->reportCommit(OneHome);
    QVERIFY(hub.popup(u"one"_s, QUrl(u"https://one.example.com/a"_s)));
    Page* second = hub.popup(u"one"_s, QUrl(u"https://one.example.com/b"_s));
    QVERIFY(second);
    QVERIFY(!hub.ask(u"one"_s, QUrl(u"https://meet.example.org/"_s), Permission::Camera).has_value());
    hub.app->mainWindow()->editService({});
    hub.app->downloadPath(*hub.page(u"one"_s), u"a.bin"_s);
    // One window that is closed but not deleted yet.
    second->widget()->window()->close();
    hub.app.reset();
    QCOMPARE(hub.log.views.live, 0);
    QVERIFY(hub.log.engineOutlivedViews);
    QCOMPARE(hub.log.views.destroyedWhileBusy, 0);
    QCOMPARE(openQuestions().size(), 0);
    Fixture::settle();
}

void TestAppHub::endsWhilePagesStillAsk()
{
    Fixture hub;
    hub.app->selectService(u"two"_s);
    QTRY_VERIFY(hub.page(u"two"_s));
    hub.app->selectService(u"one"_s);
    HubApp* app = hub.app.get();
    Page* one = hub.page(u"one"_s);
    one->reportCommit(OneHome);
    const QString path = app->downloadPath(*one, u"a.bin"_s);
    QVERIFY(!path.isEmpty());
    // Destroying a page with developer tools runs whatever the engine still has to do for the others.
    int asked = 0;
    bool allowed = true;
    hub.page(u"two"_s)->onDestroy = [&]()
    {
        ++asked;
        auto request = std::make_shared<NewWindowRequest>();
        request->url = OneHome;
        request->userInitiated = true;
        app->newWindow(*one, request);
        app->permission(*one, OneHome, Permission::Notifications, [&](bool given) { allowed = given; });
        WebNotification notification;
        notification.origin = OneHome;
        app->notification(*one, std::move(notification));
        app->externalLink(*one, QUrl(u"mailto:a@b.example"_s), true);
        app->allowNavigation(*one, OneHome, true);
        QCOMPARE(app->downloadPath(*one, u"b.bin"_s), QString());
        app->downloadFinished(*one, path, true);
        app->keyPressed(*one, Qt::Key_2, Qt::ControlModifier, false);
        app->closeRequested(*one);
    };
    hub.app.reset();
    QCOMPARE(asked, 1);
    QVERIFY(!allowed);
    QCOMPARE(hub.launched.size(), 0);
    QVERIFY(hub.log.engineOutlivedViews);
}

void TestAppHub::endsWhileSaveAsIsOpen()
{
    Fixture hub([](HubConfig& config) { config.settings.askWhereToSave = true; });
    // As in main.cpp. The box is closed before that, because Windows' own runs a loop that exit() does not end.
    bool boxWasClosed = false;
    connect(hub.app.get(), &HubApp::quitRequested, hub.app.get(), [&]()
    {
        const QWidgetList widgets = QApplication::allWidgets();
        boxWasClosed = std::none_of(widgets.cbegin(), widgets.cend(), [](const QWidget* widget) { return qobject_cast<const QFileDialog*>(widget) && widget->isVisible(); });
        QCoreApplication::exit(0);
    });
    QTimer::singleShot(100, &*hub.app, [&]() { QVERIFY(QApplication::activeModalWidget()); hub.app->quit(); });
    QTimer::singleShot(0, &*hub.app, [&]()
    {
        QCOMPARE(hub.app->downloadPath(*hub.page(u"one"_s), u"a.txt"_s), QString());
    });
    QCoreApplication::exec();
    QVERIFY(boxWasClosed);
    hub.app.reset();
    QVERIFY(hub.log.engineOutlivedViews);
}

int main(int argc, char** argv)
{
#ifdef COMMSHUB_DBUS
    if (argc == 2 && qstrcmp(argv[1], "--tray") == 0) { return runTrayHost(argc, argv); }
#endif
    if (argc == 5 && qstrcmp(argv[1], "--copy") == 0) { return runOtherCopy(argc, argv); }
    if (argc >= 2 && qstrcmp(argv[1], "--hang") == 0) { return runHang(argc > 2 ? argv[2] : ""); }
    if (argc == 2 && qstrcmp(argv[1], "--holder") == 0) { return runHolder(argc, argv); }
#ifdef Q_OS_LINUX
    if (argc == 2 && qstrcmp(argv[1], "--guarded") == 0) { return runGuarded(); }
    if (argc == 2 && qstrcmp(argv[1], "--twice") == 0) { return runTwice(); }
#endif
    if (argc == 2 && qstrcmp(argv[1], "--popups") == 0) { return runPopups(argc, argv); }
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM") && !qEnvironmentVariableIsSet("DISPLAY")) { qputenv("QT_QPA_PLATFORM", "offscreen"); }
#ifdef Q_OS_LINUX
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORMTHEME")) { qputenv("QT_QPA_PLATFORMTHEME", "gnome"); } // As in main.cpp: this one can change to dark.
#endif
    // Nothing may touch the user's own settings or desktop.
    QTemporaryDir settings;
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(settings.path()));
    qunsetenv("DBUS_SESSION_BUS_ADDRESS");
    QProcess bus;
#ifdef COMMSHUB_DBUS
    startHelper(bus, u"dbus-daemon"_s, { u"--session"_s, u"--nofork"_s, u"--print-address"_s });
    const QByteArray address = bus.waitForReadyRead(5000) ? bus.readLine().trimmed() : "unix:path=/nonexistent"_ba;
    qputenv("DBUS_SESSION_BUS_ADDRESS", address);
    qputenv("DBUS_SYSTEM_BUS_ADDRESS", address);
#endif
    int result = 0;
    {
        QApplication app(argc, argv);
        QApplication::setQuitOnLastWindowClosed(false);
        const ThemeHost look;
        TestAppHub test;
        result = QTest::qExec(&test, argc, argv);
    }
    bus.kill();
    bus.waitForFinished(5000);
    return result;
}

#include "tst_app_hub.moc"
