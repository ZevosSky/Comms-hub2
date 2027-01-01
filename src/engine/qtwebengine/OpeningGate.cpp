/**
 * @file OpeningGate.cpp
 * @brief See OpeningGate.h.
 *
 * The engine's item comes from a library without type information, so only its address is used here.
 */
#include "engine/qtwebengine/OpeningGate.h"

#include <QCoreApplication>
#include <QQuickItem>
#include <QResizeEvent>
#include <QShowEvent>

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

/** A first picture takes about a tenth of a second, and several seconds on a very busy computer. One that never comes must not stop a film for ever. */
constexpr int LimitMs = 5000;
/** When the page goes before its first picture, none comes, but the engine still enters it. */
constexpr int LeavingMs = 300;
constexpr int AgainMs = 5;
constexpr const char* HasPicture = "hasPicture";            ///< A property of the canvas.

/** Otherwise Qt's widget draws by a timer, 5 ms after something in it has changed, and the timer goes on until it is heard. */
bool drawsAtOnce(QEvent::Type type)
{
    return type == QEvent::Show || type == QEvent::Resize || type == QEvent::DevicePixelRatioChange;
}

} // namespace

OpeningGate::OpeningGate()
{
    m_again.setInterval(AgainMs);
    connect(&m_again, &QTimer::timeout, this, &OpeningGate::catchUp);
    QCoreApplication::instance()->installEventFilter(this); // The engine makes canvases by itself: for a page, a list, the developer tools.
}

OpeningGate::~OpeningGate()
{
    s_openings.clear();
}

bool OpeningGate::holds(const QQuickWidget& canvas)
{
    return std::ranges::any_of(s_openings, [&](const Opening& one) { return one.canvas && one.canvas != &canvas && !one.limit.hasExpired(); });
}

void OpeningGate::begin(QQuickWidget& canvas)
{
    // Those that are late stay in here, or nobody would notice their picture.
    std::erase_if(s_openings, [&](const Opening& one) { return !one.canvas || one.canvas == &canvas; });
    s_openings.push_back({ &canvas, QDeadlineTimer(LimitMs) });
}

void OpeningGate::pictureCame(const QObject& item)
{
    std::erase_if(s_openings, [&](const Opening& one)
    {
        const QQuickItem* const root = one.canvas ? one.canvas->rootObject() : nullptr;
        if (!root || root->childItems().value(0) != &item) { return !one.canvas; }
        one.canvas->setProperty(HasPicture, true);
        return true;
    });
}

void OpeningGate::putOff(QQuickWidget& canvas, QEvent::Type type)
{
    const bool isKnown = std::ranges::any_of(m_late, [&](const Late& one) { return one.canvas == &canvas && one.type == type; });
    if (!isKnown) { m_late.push_back({ &canvas, type }); }
    m_again.start();
}

void OpeningGate::catchUp()
{
    for (const Late& one : std::exchange(m_late, {}))
    {
        if (!one.canvas) { continue; }
        if (holds(*one.canvas)) { putOff(*one.canvas, one.type); continue; }
        if (one.type == QEvent::Resize)
        {
            QResizeEvent now(one.canvas->size(), one.canvas->size());
            QCoreApplication::sendEvent(one.canvas, &now);
        }
        else if (one.type == QEvent::Show)
        {
            QShowEvent now;
            if (one.canvas->isVisible()) { QCoreApplication::sendEvent(one.canvas, &now); }
        }
        else
        {
            QEvent now(one.type);
            QCoreApplication::sendEvent(one.canvas, &now);
        }
    }
    if (m_late.empty()) { m_again.stop(); }
}

bool OpeningGate::eventFilter(QObject* watched, QEvent* event)
{
    const QEvent::Type type = event->type();
    if (type == QEvent::MetaCall)                           // The engine hands a picture over with a queued call to update() of its item.
    {
        if (!s_openings.empty()) { pictureCame(*watched); }
        return false;
    }
    if (type == QEvent::Hide)
    {
        for (Opening& one : s_openings) { if (one.canvas == watched) { one.limit = std::min(one.limit, QDeadlineTimer(LeavingMs)); } }
        return false;
    }
    if (type != QEvent::Timer && !drawsAtOnce(type)) { return false; }
    if (type != QEvent::Show && s_openings.empty()) { return false; }
    auto* const canvas = qobject_cast<QQuickWidget*>(watched);
    if (!canvas) { return false; }
    if (type == QEvent::Show && !canvas->property(HasPicture).toBool())
    {
        begin(*canvas);
        return false;
    }
    if (!holds(*canvas)) { return false; }
    if (type != QEvent::Timer) { putOff(*canvas, type); }
    return true;
}

} // namespace hub
