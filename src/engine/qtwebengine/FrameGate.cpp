/**
 * @file FrameGate.cpp
 * @brief See FrameGate.h.
 *
 * The engine's item comes from a library without type information: it must never be the subject of a dynamic_cast.
 */
#include "engine/qtwebengine/FrameGate.h"

#include "engine/qtwebengine/OpeningGate.h"

#include <QCoreApplication>
#include <QMetaMethod>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QResizeEvent>
#include <QSGRendererInterface>
#include <QTimer>

#include <utility>

namespace hub
{

namespace
{

/** Five a second. The engine has three or four pictures under way, so something new is on the screen after less than a second. */
constexpr int SlowMs = 200;
constexpr int LastMs = 50; ///< Time for a picture that Qt was told of just before the page was hidden.
constexpr const char* LetGo = "destroyFramebufferObject()"; ///< A private slot of Qt's widget: there is no public way.

bool drawsInSoftware(const QQuickWidget& canvas)
{
    return canvas.quickWindow()->rendererInterface()->graphicsApi() == QSGRendererInterface::Software;
}

} // namespace

FrameGate::FrameGate(QWidget& view) : m_view(view)
{
    m_turn.setSingleShot(true);
    connect(&m_turn, &QTimer::timeout, this, [this]
    {
        m_last.start();
        if (m_item) { m_item->update(); }
    });
    m_view.installEventFilter(this);
}

void FrameGate::setPace(Pace pace)
{
    m_pace = pace;
    if (pace == Pace::Hidden)
    {
        if (m_view.isVisible()) { m_kept = m_view.size(); }
        QTimer::singleShot(LastMs, this, &FrameGate::take);
    }
    if (pace == Pace::Slow || !m_turn.isActive()) { return; }
    m_turn.stop();
    if (m_item) { m_item->update(); }
}

bool FrameGate::repaint()
{
    const bool isKept = std::exchange(m_kept, {}) == m_view.size();
    if (!m_canvas || !m_item || (!isKept && m_bare != m_canvas)) { return false; }
    m_bare.clear();
    m_item->update();
    if (OpeningGate::holds(*m_canvas)) { return false; }    // It draws a moment later, and until then the page is covered.
    // A canvas that is asked to draw does so after the window. These two make it draw at once.
    if (drawsInSoftware(*m_canvas))
    {
        QResizeEvent same(m_canvas->size(), m_canvas->size());
        QCoreApplication::sendEvent(m_canvas, &same);
    }
    else { static_cast<void>(m_canvas->grabFramebuffer()); }
    m_canvas->update();
    return isKept;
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

bool FrameGate::isDrawn() const
{
    return m_view.isVisible() && m_pace != Pace::Hidden;
}

void FrameGate::take()
{
    // Only with a window can Qt draw at all: whoever hides a page leaves it in its window for a moment.
    if (isDrawn() || !m_canvas || !m_item) { return; }
    if (m_canvas->quickWindow()->size().isEmpty()) { return; } // It never was in sight, so there is no picture either.
    if (OpeningGate::holds(*m_canvas)) { QTimer::singleShot(LastMs, this, &FrameGate::take); return; }
    m_item->update();                                       // Or Qt sees nothing new and takes nothing.
    static_cast<void>(m_canvas->grabFramebuffer());
    if (m_view.isVisible() || !drawsInSoftware(*m_canvas)) { return; }
    const QMetaMethod slot = m_canvas->metaObject()->method(m_canvas->metaObject()->indexOfMethod(LetGo));
    if (!slot.invoke(m_canvas, Qt::DirectConnection)) { return; } // Another Qt may do without it. Then the picture stays.
    m_bare = m_canvas;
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
        case QEvent::Show:
            // For a page that counted as visible all the time. Any other is drawn before this, as soon as the engine shows it.
            if (m_bare) { QMetaObject::invokeMethod(this, [this] { if (m_bare) { repaint(); } }, Qt::QueuedConnection); }
            break;
        case QEvent::Hide:
            m_kept = m_view.parentWidget() && m_view.parentWidget()->isHidden() ? QSize() : m_view.size();
            QTimer::singleShot(LastMs, this, &FrameGate::take);
            break;
        default: break;
        }
        return false;
    }
    if (watched != m_item || event->type() != QEvent::MetaCall) { return false; }
    // The engine hands over a picture.
    if (!isDrawn())
    {
        QMetaObject::invokeMethod(this, &FrameGate::take, Qt::QueuedConnection); // After this call: the item notes it only then.
        return false;
    }
    const qint64 wait = m_pace == Pace::Slow && m_last.isValid() ? SlowMs - m_last.elapsed() : 0;
    if (wait <= 0)
    {
        m_last.start();
        return false;
    }
    if (!m_turn.isActive())
    {
        m_turn.start(static_cast<int>(wait));
        emit held();
    }
    return true;
}

} // namespace hub
