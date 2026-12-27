/**
 * @file TaskbarBadge.cpp
 * @brief Overlay icon and launcher signal.
 */
#include "app/TaskbarBadge.h"

#include "core/Badges.h"

#include <QPointer>
#include <QWidget>

#ifdef COMMSHUB_DBUS
#include <QDBusConnection>
#include <QDBusMessage>
#endif
#ifdef Q_OS_WIN
#include <QImage>
#include <QPainter>
#include <windows.h>
#include <shobjidl.h>
#endif

using namespace Qt::StringLiterals;

namespace hub
{

struct TaskbarBadge::Private
{
    int count = 0;
    QPointer<QWidget> window;
#ifdef Q_OS_WIN
    ITaskbarList3* taskbar = nullptr;
#endif
};

#ifdef Q_OS_WIN

namespace
{

QImage drawBadge(const QString& text)
{
    QImage image(32, 32, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xd9, 0x2d, 0x20));
    painter.drawEllipse(image.rect());
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(text.size() > 2 ? 14 : text.size() > 1 ? 18 : 22);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(image.rect(), Qt::AlignCenter, text);
    return image;
}

} // namespace

#endif

TaskbarBadge::TaskbarBadge(QObject* parent)
    : QObject(parent), d(std::make_unique<Private>())
{
#ifdef Q_OS_WIN
    // Qt has initialised COM on this thread.
    if (SUCCEEDED(::CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d->taskbar))))
    {
        if (FAILED(d->taskbar->HrInit())) { d->taskbar->Release(); d->taskbar = nullptr; }
    }
#endif
}

TaskbarBadge::~TaskbarBadge()
{
    // The launcher keeps the last count of a program that has gone, so it is cleared on the way out.
    setCount(0);
#ifdef Q_OS_WIN
    if (d->taskbar) { d->taskbar->Release(); }
#endif
}

void TaskbarBadge::setCount(int count)
{
    if (count == d->count) { return; }
    d->count = count;
    apply();
}

void TaskbarBadge::setWindow(QWidget* window)
{
    d->window = window;
#ifdef Q_OS_WIN
    if (d->count > 0) { apply(); }
#endif
}

void TaskbarBadge::apply()
{
#if defined(Q_OS_WIN)
    if (!d->taskbar || !d->window || !d->window->isVisible()) { return; }
    const HWND window = reinterpret_cast<HWND>(d->window->winId());
    if (d->count <= 0)
    {
        d->taskbar->SetOverlayIcon(window, nullptr, L"");
        return;
    }
    const std::wstring description = u"%1 unread"_s.arg(badges::format(d->count)).toStdWString();
    // The taskbar copies the icon.
    if (const HICON icon = drawBadge(badges::format(d->count)).toHICON())
    {
        d->taskbar->SetOverlayIcon(window, icon, description.c_str());
        ::DestroyIcon(icon);
    }
#elif defined(COMMSHUB_DBUS)
    QDBusMessage signal = QDBusMessage::createSignal(u"/com/garyyang/commshub/native"_s, u"com.canonical.Unity.LauncherEntry"_s,
                                                     u"Update"_s);
    const QVariantMap state { { u"count"_s, static_cast<qlonglong>(d->count) }, { u"count-visible"_s, d->count > 0 } };
    signal << u"application://com.garyyang.commshub.native.desktop"_s << state;
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) { bus.send(signal); }
#endif
}

} // namespace hub
