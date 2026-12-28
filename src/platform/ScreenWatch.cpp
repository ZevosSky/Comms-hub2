/**
 * @file ScreenWatch.cpp
 * @brief See ScreenWatch.h.
 */
#include "platform/ScreenWatch.h"

#include "core/Geometry.h"
#ifndef Q_OS_WIN
#include "platform/dock/X11Desktop.h"
#endif

#include <QApplication>
#include <QHash>
#include <QScreen>
#include <QWidget>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace hub
{

namespace
{

constexpr int SettleMs = 1500;

/** What the system says about a screen. */
ScreenId told(const QScreen& screen)
{
    const QString monitor = screen.manufacturer() + u'/' + screen.model() + u'/' + screen.serialNumber();
    return { screen.name(), monitor.size() > 2 ? monitor : QString() };
}

/** A menu stays where it was opened, and nothing brings it back. One that no longer fits on a screen would hold every press. */
void closeLostMenus()
{
    while (QWidget* const menu = QApplication::activePopupWidget())
    {
        const QRect place = menu->frameGeometry();
        const bool isWhole = std::ranges::any_of(QGuiApplication::screens(), [&place](const QScreen* screen) { return screen->geometry().contains(place); });
        if (isWhole || !menu->close()) { return; }
    }
}

} // namespace

ScreenWatch::ScreenWatch()
{
    m_now.setSingleShot(true);
    connect(&m_now, &QTimer::timeout, this, &closeLostMenus);
    connect(&m_now, &QTimer::timeout, this, &ScreenWatch::changed);
    // Monitors that wake up or are plugged in come one by one, and Windows moves windows in between.
    m_settle.setSingleShot(true);
    m_settle.setInterval(SettleMs);
    connect(&m_settle, &QTimer::timeout, this, &ScreenWatch::settled);

    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen* screen) { watch(screen); note(); });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen* screen) { note(); emit leaving(screen); });
    connect(qGuiApp, &QGuiApplication::primaryScreenChanged, this, &ScreenWatch::note);
    for (QScreen* screen : QGuiApplication::screens()) { watch(screen); }
#ifdef Q_OS_WIN
    qApp->installNativeEventFilter(this);
#endif
}

ScreenWatch::~ScreenWatch()
{
#ifdef Q_OS_WIN
    if (qApp) { qApp->removeNativeEventFilter(this); }
#endif
}

void ScreenWatch::watch(QScreen* screen)
{
    connect(screen, &QScreen::geometryChanged, this, &ScreenWatch::note);
    connect(screen, &QScreen::availableGeometryChanged, this, &ScreenWatch::note);
    connect(screen, &QScreen::logicalDotsPerInchChanged, this, &ScreenWatch::note);
}

void ScreenWatch::note()
{
    if (!m_now.isActive()) { m_now.start(0); }
    m_settle.start();
}

/** Qt is silent when size and scale change together so that the logical size stays: 4K at 200 % and 1080p at 100 %. */
bool ScreenWatch::nativeEventFilter([[maybe_unused]] const QByteArray& type, [[maybe_unused]] void* message, qintptr*)
{
#ifdef Q_OS_WIN
    if (static_cast<const MSG*>(message)->message == WM_DISPLAYCHANGE) { note(); } // Told after Qt has dealt with it.
#endif
    return false;
}

QList<ScreenArea> ScreenWatch::screens()
{
    QHash<const QScreen*, QRect> free;
#ifndef Q_OS_WIN
    // X11 has one number for all screens together, so with several Qt calls each of them free as a whole.
    if (QGuiApplication::screens().size() > 1) { free = X11Desktop::freeAreas(); }
#endif
    QList<ScreenArea> all;
    for (const QScreen* screen : QGuiApplication::screens()) // Qt's list begins with the main one, too.
    {
        if (screen->geometry().isEmpty()) { continue; }     // Its stand-in while there is no screen at all.
        all.append({ screen->geometry(), free.value(screen, screen->availableGeometry()), screen->devicePixelRatio() });
    }
    return all;
}

ScreenId ScreenWatch::idOf(const QScreen& screen)
{
    ScreenId id = told(screen);
    // Windows names a screen after its monitor. Equal ones that give no serial number are counted from left to right.
    const auto place = [](const QScreen& one) { return std::pair(one.geometry().x(), one.geometry().y()); };
    int before = 0;
    for (const QScreen* other : QGuiApplication::screens())
    {
        if (place(*other) < place(screen) && told(*other) == id) { ++before; }
    }
    if (before > 0) { id.name += QStringLiteral(" (%1)").arg(before + 1); }
    return id;
}

QScreen* ScreenWatch::find(const ScreenId& wanted)
{
    const QList<QScreen*> screens = QGuiApplication::screens();
    QList<ScreenId> ids;
    for (const QScreen* screen : screens) { ids.append(idOf(*screen)); }
    const int found = geometry::findScreen(wanted, ids);
    return found < 0 ? nullptr : screens.at(found);
}

} // namespace hub
