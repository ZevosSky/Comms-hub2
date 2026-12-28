/**
 * @file WaylandOffers.cpp
 * @brief Speaks the four messages of Wayland's wire format that this needs, so that the program does not depend on its library.
 *
 * A message is: object (32 bit), length in bytes and opcode (16 bit each), arguments in words of 32 bit. That format and the
 * numbers of wl_display and wl_registry cannot change any more (https://wayland.freedesktop.org/docs/html/ch04.html).
 */
#include "platform/dock/WaylandOffers.h"

#include <QElapsedTimer>
#include <QSysInfo>

#include <xcb/xcb.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace hub
{

namespace
{

constexpr int MaxNames = 1000;                              // A desktop has about 60.
constexpr qsizetype MaxName = 200;

class Connection
{
public:
    explicit Connection(const sockaddr_un& address) : m_socket(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0))
    {
        m_good = m_socket >= 0 && ::connect(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof address) == 0;
    }
    ~Connection() { if (m_socket >= 0) { ::close(m_socket); } }
    Q_DISABLE_COPY_MOVE(Connection)

    bool isGood() const { return m_good; }
    bool send(const void* data, size_t size) const { return ::send(m_socket, data, size, MSG_NOSIGNAL) == ssize_t(size); }

    /** Appends what comes within that time. False at the end of the connection and when nothing comes. */
    bool receive(QByteArray& into, qint64 withinMs) const
    {
        pollfd wait { .fd = m_socket, .events = POLLIN, .revents = 0 };
        int ready = -1;
        do { ready = withinMs > 0 ? ::poll(&wait, 1, int(withinMs)) : 0; } while (ready < 0 && errno == EINTR);
        char buffer[4096];
        const ssize_t got = ready == 1 ? ::recv(m_socket, buffer, sizeof buffer, 0) : 0;
        if (got > 0) { into.append(buffer, got); }
        return got > 0;
    }

private:
    int m_socket;
    bool m_good;
};

std::optional<sockaddr_un> addressOf(const QByteArray& path)
{
    sockaddr_un address {};
    address.sun_family = AF_UNIX;
    if (path.size() >= qsizetype(sizeof address.sun_path)) { return {}; }
    std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
    return address;
}

std::optional<sockaddr_un> addressOfDesktop()
{
    if (qEnvironmentVariableIsSet("WAYLAND_SOCKET")) { return {}; } // Meant for one connection only: Qt's.
    QByteArray path = qgetenv("WAYLAND_DISPLAY");
    if (path.isEmpty()) { path = "wayland-0"; }
    if (!path.startsWith('/'))
    {
        const QByteArray folder = qgetenv("XDG_RUNTIME_DIR");
        if (folder.isEmpty()) { return {}; }
        path = folder + '/' + path;
    }
    return addressOf(path);
}

/** For a DISPLAY like :1 or :1.0, or the path of a socket. One on another computer is no use for a dock on this desktop. */
std::optional<sockaddr_un> addressOfXServer()
{
    QByteArray name = qgetenv("DISPLAY");
    if (name.startsWith("unix:")) { name.remove(0, 4); }
    if (name.startsWith('/')) { return addressOf(name); }
    bool isNumber = false;
    const uint number = name.startsWith(':') ? name.sliced(1).split('.').first().toUInt(&isNumber) : 0;
    return isNumber ? addressOf("/tmp/.X11-unix/X" + QByteArray::number(number)) : std::nullopt;
}

} // namespace

std::optional<QList<QByteArray>> waylandOffers(int timeoutMs)
{
    const std::optional<sockaddr_un> address = addressOfDesktop();
    if (!address) { return {}; }
    const Connection desktop(*address);

    constexpr quint32 display = 1;
    constexpr quint32 registry = 2;
    constexpr quint32 done = 3;
    const quint32 ask[] = { display, 12u << 16 | 1, registry,   // wl_display.get_registry
                            display, 12u << 16 | 0, done };     // wl_display.sync: answered after all names.
    if (!desktop.isGood() || !desktop.send(ask, sizeof ask)) { return {}; }

    QList<QByteArray> names;
    QByteArray received;                                    // Never more than one message, of at most 64 KiB, and one buffer.
    const auto word = [&](qsizetype at) { quint32 value; std::memcpy(&value, received.constData() + at, sizeof value); return value; };
    QElapsedTimer clock;
    clock.start();
    while (desktop.receive(received, timeoutMs - clock.elapsed()))
    {
        while (received.size() >= 8)
        {
            const quint32 object = word(0);
            const qsizetype length = word(4) >> 16;
            const quint32 opcode = word(4) & 0xFFFF;
            if (length < 8 || (object == display && opcode == 0)) { return {}; } // Nonsense, or wl_display.error.
            if (received.size() < length) { break; }
            if (object == done) { return names; }
            if (object == registry && opcode == 0 && length >= 20)
            {
                const qsizetype size = word(12);            // wl_registry.global: number, name with its final zero, version.
                if (size > 0 && 16 + size <= length) { names.append(received.mid(16, std::min(size - 1, MaxName))); }
                if (names.size() > MaxNames) { return {}; }
            }
            received.remove(0, length);
        }
    }
    return {};
}

bool hasXServer(int timeoutMs)
{
    const std::optional<sockaddr_un> address = addressOfXServer();
    if (!address) { return false; }
    // xcb_connect() waits for ever for a server that says nothing. So it is asked in our own words first: byte order, version 11.0
    // and no password. Any answer will do; the first byte says whether it lets us in like that.
    {
        const Connection server(*address);
        const quint16 ask[] = { QSysInfo::ByteOrder == QSysInfo::LittleEndian ? quint16('l') : quint16('B' << 8), 11, 0, 0, 0, 0 };
        QByteArray received;
        if (!server.isGood() || !server.send(ask, sizeof ask) || !server.receive(received, timeoutMs)) { return false; }
        if (received.front() == 1) { return true; }
    }
    xcb_connection_t* const connection = xcb_connect(nullptr, nullptr);
    const bool good = connection && xcb_connection_has_error(connection) == 0;
    xcb_disconnect(connection);
    return good;
}

} // namespace hub
