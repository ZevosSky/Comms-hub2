/**
 * @file FrameGate.cpp
 * @brief See FrameGate.h.
 *
 * The engine's item comes from a library without type information: it must never be the subject of a dynamic_cast.
 */
#include "engine/qtwebengine/FrameGate.h"

#include <QEvent>
#include <QQuickItem>
#include <QQuickWidget>
#include <QTimer>

namespace hub
{

namespace
{

constexpr int LastMs = 50; ///< Time for a picture that Qt was told of just before the page was hidden.

} // namespace

FrameGate::FrameGate(QWidget& view) : m_view(view)
{
    m_view.installEventFilter(this);
}

void FrameGate::follow()
{
    // Another site is another process with a canvas of its own. For a moment both are here; the new one is the last.
    const QList<QQuickWidget*> all = m_view.findChildren<QQuickWidget*>();
    QQuickWidget* const canvas = all.isEmpty() ? nullptr : all.last();
    QQuickItem* const root = canvas ? canvas->rootObject() : nullptr;
    if (!root) { return; }
    if (canvas != m_canvas)
    {
        m_canvas = canvas;
        connect(root, &QQuickItem::childrenChanged, this, &FrameGate::follow, Qt::UniqueConnection);
    }
    QQuickItem* const item = root->childItems().value(0);
    if (item == m_item) { return; }
    if (m_item) { m_item->removeEventFilter(this); }
    if (item) { item->installEventFilter(this); }
    m_item = item;
}

void FrameGate::take()
{
    // Only with a window can Qt draw at all: whoever hides a page leaves it in its window for a moment.
    if (m_view.isVisible() || !m_canvas || !m_item) { return; }
    m_item->update();                                       // Or Qt sees nothing new and takes nothing.
    static_cast<void>(m_canvas->grabFramebuffer());
}

bool FrameGate::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == &m_view)
    {
        switch (event->type())
        {
        // Queued: the canvas is not complete yet, or not gone yet.
        case QEvent::ChildAdded:
        case QEvent::ChildRemoved: QMetaObject::invokeMethod(this, &FrameGate::follow, Qt::QueuedConnection); break;
        case QEvent::Hide: QTimer::singleShot(LastMs, this, &FrameGate::take); break;
        default: break;
        }
        return false;
    }
    // The engine hands over a picture. After this call, because the item notes it only then.
    if (watched == m_item && event->type() == QEvent::MetaCall && !m_view.isVisible()) { QMetaObject::invokeMethod(this, &FrameGate::take, Qt::QueuedConnection); }
    return false;
}

} // namespace hub
