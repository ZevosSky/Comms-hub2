/**
 * @file tst_ui_wayland.cpp
 * @brief What the program asks a Wayland desktop before Qt starts, against desktops that answer well, badly and not at all.
 */
#include "platform/dock/DockStage.h"
#ifndef Q_OS_WIN
#include "platform/dock/LayerStage.h"
#include "platform/dock/WaylandOffers.h"
#endif

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#ifndef Q_OS_WIN

#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

using namespace hub;
using namespace Qt::StringLiterals;

namespace
{

QByteArray word(quint32 value) { return QByteArray(reinterpret_cast<const char*>(&value), sizeof value); }

QByteArray message(quint32 object, quint32 opcode, const QByteArray& body)
{
    return word(object) + word(quint32(8 + body.size()) << 16 | opcode) + body;
}

QByteArray offer(quint32 number, const QByteArray& name)
{
    QByteArray text = name + '\0';
    const quint32 size = quint32(text.size());
    while (text.size() % 4) { text.append('\0'); }
    return message(2, 0, word(number) + word(size) + text + word(1));
}

const QByteArray TheEnd = message(3, 0, word(0));

/** A desktop that says one thing to the first program that comes, and hangs up when told to. */
class Desktop
{
public:
    Desktop(const QString& path, const QList<QByteArray>& says, bool hangsUp)
    {
        const QByteArray name = path.toLocal8Bit();
        sockaddr_un address {};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, name.constData(), size_t(name.size()));
        m_listening = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (::bind(m_listening, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 || ::listen(m_listening, 1) != 0) { qFatal("no socket"); }
        m_thread = std::thread([this, says, hangsUp]
        {
            const int guest = ::accept(m_listening, nullptr, nullptr);
            if (guest < 0) { return; }
            char asked[64];
            m_asked = QByteArray(asked, std::max<ssize_t>(0, ::recv(guest, asked, sizeof asked, 0)));
            for (const QByteArray& part : says)
            {
                if (::send(guest, part.constData(), size_t(part.size()), MSG_NOSIGNAL) < 0) { break; }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            if (!hangsUp) { while (::recv(guest, asked, sizeof asked, 0) > 0) {} } // Until the guest leaves.
            ::close(guest);
        });
    }
    ~Desktop()
    {
        ::shutdown(m_listening, SHUT_RDWR);                 // Ends a wait for a guest that never came.
        m_thread.join();
        ::close(m_listening);
    }
    Q_DISABLE_COPY_MOVE(Desktop)

    QByteArray asked() { return m_asked; }

private:
    int m_listening;
    QByteArray m_asked;
    std::thread m_thread;
};

} // namespace

class TestWayland : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        QVERIFY(m_folder.isValid());
        qputenv("XDG_RUNTIME_DIR", m_folder.path().toLocal8Bit());
        qputenv("WAYLAND_DISPLAY", "desktop");
        qunsetenv("WAYLAND_SOCKET");
    }

    void whatADesktopOffers_data()
    {
        QTest::addColumn<QList<QByteArray>>("says");
        QTest::addColumn<bool>("hangsUp");
        QTest::addColumn<bool>("answers");
        QTest::addColumn<QList<QByteArray>>("offers");
        const QByteArray two = offer(1, "wl_compositor") + offer(2, "zwlr_layer_shell_v1");
        const QList<QByteArray> both { "wl_compositor", "zwlr_layer_shell_v1" };
        QTest::newRow("all at once") << QList<QByteArray> { two + TheEnd } << false << true << both;
        QTest::newRow("in bits") << QList<QByteArray> { two.left(3), two.mid(3, 20), two.mid(23), TheEnd.left(9), TheEnd.mid(9) } << false << true << both;
        QTest::newRow("something else between") << QList<QByteArray> { offer(1, "wl_compositor") + message(1, 1, word(3)) + message(2, 1, word(9)) + offer(2, "zwlr_layer_shell_v1") + TheEnd } << false << true << both;
        QTest::newRow("nothing") << QList<QByteArray> { TheEnd } << false << true << QList<QByteArray> {};
        QTest::newRow("a very long name") << QList<QByteArray> { offer(1, QByteArray(5000, 'a')) + TheEnd } << false << true << QList<QByteArray> { QByteArray(200, 'a') };
        QTest::newRow("an error") << QList<QByteArray> { two + message(1, 0, word(2) + word(1) + word(4) + "no!" + QByteArray(1, '\0')) + TheEnd } << false << false << QList<QByteArray> {};
        QTest::newRow("length 0") << QList<QByteArray> { two + word(2) + word(0) + TheEnd } << false << false << QList<QByteArray> {};
        QTest::newRow("hangs up at once") << QList<QByteArray> {} << true << false << QList<QByteArray> {};
        QTest::newRow("hangs up in the middle") << QList<QByteArray> { two.left(30) } << true << false << QList<QByteArray> {};
        QTest::newRow("silence") << QList<QByteArray> { two } << false << false << QList<QByteArray> {};
        // A name that claims to be longer than its message is left out, and nothing behind the message is read.
        QTest::newRow("a wrong length") << QList<QByteArray> { message(2, 0, word(1) + word(4000) + "wl_a" + word(1)) + offer(2, "wl_b") + TheEnd } << false << true << QList<QByteArray> { "wl_b" };
        QByteArray endless;
        for (quint32 i = 0; i < 1500; ++i) { endless += offer(i, "wl_a"); }
        QTest::newRow("no end of names") << QList<QByteArray> { endless + TheEnd } << false << false << QList<QByteArray> {};
    }

    void whatADesktopOffers()
    {
        QFETCH(QList<QByteArray>, says);
        QFETCH(bool, hangsUp);
        QFETCH(bool, answers);
        QFETCH(QList<QByteArray>, offers);
        std::optional<QList<QByteArray>> heard;
        QElapsedTimer clock;
        clock.start();
        {
            Desktop desktop(path(), says, hangsUp);
            heard = waylandOffers(300);
        }
        QFile::remove(path());
        QVERIFY2(clock.elapsed() < 2000, "It must not hold up the start of the program.");
        QCOMPARE(heard.has_value(), answers);
        if (answers) { QCOMPARE(*heard, offers); }
    }

    void withoutADesktopThereIsNoAnswer()
    {
        QVERIFY(!waylandOffers(300));                       // Nobody listens there.
        qunsetenv("XDG_RUNTIME_DIR");
        QVERIFY(!waylandOffers(300));
        qputenv("WAYLAND_DISPLAY", '/' + QByteArray(400, 'a'));
        QVERIFY(!waylandOffers(300));
        // A connection that was opened for this program can be used once, and that is Qt's.
        init();
        qputenv("WAYLAND_SOCKET", "3");
        QVERIFY(!waylandOffers(300));
    }

    /** Whoever reads that a part is missing looks for it. That must be worth the while. */
    void aMissingModuleIsTheReasonOnlyWhereItWouldHelp()
    {
        const auto reason = [this](const QByteArray& extra)
        {
            QString said;
            {
                Desktop desktop(path(), { offer(1, "wl_compositor") + extra + TheEnd }, false);
                said = moduleIsMissing();
            }
            QFile::remove(path());
            return said;
        };
        QCOMPARE(reason({}), u"This desktop does not let programs place their windows."_s);
        QVERIFY(reason(offer(2, "zwlr_layer_shell_v1")).contains("is missing"_L1));
    }

    void anXServerAnswersOrIsNone_data()
    {
        QTest::addColumn<QList<QByteArray>>("says");
        QTest::addColumn<bool>("hangsUp");
        QTest::addColumn<bool>("isThere");
        QTest::newRow("lets us in") << QList<QByteArray> { "\1" } << false << true;
        QTest::newRow("silence") << QList<QByteArray> {} << false << false;
        QTest::newRow("hangs up at once") << QList<QByteArray> {} << true << false;
    }

    /** Asked at every start on a desktop where the dock needs one. */
    void anXServerAnswersOrIsNone()
    {
        QFETCH(QList<QByteArray>, says);
        QFETCH(bool, hangsUp);
        QFETCH(bool, isThere);
        const QByteArray display = qgetenv("DISPLAY");
        const auto back = qScopeGuard([&] { if (display.isEmpty()) { qunsetenv("DISPLAY"); } else { qputenv("DISPLAY", display); } });
        qputenv("DISPLAY", path().toLocal8Bit());
        QElapsedTimer clock;
        clock.start();
        {
            Desktop server(path(), says, hangsUp);
            QCOMPARE(hasXServer(300), isThere);
        }
        QFile::remove(path());
        QVERIFY2(clock.elapsed() < 2000, "It must not hold up the start of the program.");
        for (const char* const nowhere : { "", ":", ":x", "elsewhere:0", "/", "nonsense" })
        {
            qputenv("DISPLAY", nowhere);
            QVERIFY(!hasXServer(300));
        }
    }

    /** X11 is chosen only where the dock needs it and something answers there. */
    void thePlatformForTheDock()
    {
        const QByteArray chosen = qgetenv("QT_QPA_PLATFORM");
        const QByteArray display = qgetenv("DISPLAY");
        const auto platform = [this](const QByteArray& extra)
        {
            QByteArray result;
            {
                Desktop desktop(path(), { offer(1, "wl_compositor") + extra + TheEnd }, false);
                result = DockStage::platformForDock();
            }
            QFile::remove(path());
            return result;
        };
        qunsetenv("QT_QPA_PLATFORM");
        qputenv("DISPLAY", ":987");                         // Nobody there.
        QCOMPARE(platform({}), QByteArray());
        qunsetenv("DISPLAY");
        QCOMPARE(platform({}), QByteArray());
        if (!display.isEmpty())
        {
            qputenv("DISPLAY", display);
            QCOMPARE(platform({}), "xcb"_ba);
            QCOMPARE(platform(offer(2, "zwlr_layer_shell_v1")), QByteArray());
            QCOMPARE(DockStage::platformForDock(), QByteArray()); // An X11 session has no Wayland desktop to ask.
            qputenv("QT_QPA_PLATFORM", "wayland");          // The user has decided.
            QCOMPARE(platform({}), QByteArray());
        }
        if (chosen.isEmpty()) { qunsetenv("QT_QPA_PLATFORM"); }
        else { qputenv("QT_QPA_PLATFORM", chosen); }
        if (display.isEmpty()) { QSKIP("The rest needs an X server."); }
    }

private:
    QString path() const { return m_folder.filePath(u"desktop"_s); }

    QTemporaryDir m_folder;
};

#else

class TestWayland : public QObject
{
    Q_OBJECT
};

#endif

QTEST_GUILESS_MAIN(TestWayland)
#include "tst_ui_wayland.moc"
