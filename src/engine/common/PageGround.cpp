/**
 * @file PageGround.cpp
 * @brief See PageGround.h.
 */
#include "engine/common/PageGround.h"

#include <QGuiApplication>
#include <QPalette>
#include <QPointer>

#include <algorithm>
#include <utility>

namespace hub
{

using namespace Qt::StringLiterals;

PageGround::PageGround(Page page, QObject* parent) : QObject(parent), m_page(std::move(page))
{
    m_timer.setSingleShot(true);
    m_timer.setInterval(LookEveryMs);
    connect(&m_timer, &QTimer::timeout, this, &PageGround::look);
    apply();
}

void PageGround::apply()
{
    m_page.setGround(m_undrawn ? QGuiApplication::palette().color(QPalette::Window) : QColor(Qt::white), !m_undrawn);
}

void PageGround::setCommitted()
{
    m_committed = true;
    follow();
}

void PageGround::setNoDocument()
{
    m_committed = m_drawnBefore = false;
    m_undrawn = true;
    m_looks = 0;
    apply();
}

void PageGround::setLoaded()
{
    m_looks = std::max(m_looks, MaxLooks - LooksWhenLoaded);
}

void PageGround::setEmpty()
{
    m_committed = true;
    m_undrawn = false;
    apply();
}

void PageGround::setVisible(bool visible)
{
    m_visible = visible;
    follow();
}

void PageGround::setWindowGone()
{
    if (m_undrawn || !m_visible) { return; }
    m_undrawn = true;
    m_looks = 0;
    apply();
}

void PageGround::setKept()
{
    if (!m_drawnBefore || !m_undrawn) { return; }
    m_undrawn = false;
    apply();
    follow();
}

void PageGround::follow()
{
    if (!m_undrawn || !m_committed || !m_visible) { m_timer.stop(); }
    else if (!m_asking && !m_timer.isActive()) { m_timer.start(); }
}

void PageGround::look()
{
    // The document has drawn something at all, and since then two frames have come, or its picture may still be on its way.
    const QString script = u"(() => { if (%1) { return 0; } if (!window.commsHubDrawn) { window.commsHubDrawn = 1;"
                            "requestAnimationFrame(() => requestAnimationFrame(() => { window.commsHubDrawn = 2; })); }"
                            "return window.commsHubDrawn === 2 && delete window.commsHubDrawn ? 1 : 0; })()"_s
                               .arg(m_drawnBefore ? u"false"_s : u"!performance.getEntriesByType('paint').length"_s);
    m_asking = true;
    m_page.ask(script, [self = QPointer<PageGround>(this)](int drawn)
    {
        if (!self) { return; }
        self->m_asking = false;
        if (self->m_visible && self->m_committed && (drawn > 0 || ++self->m_looks >= MaxLooks))
        {
            self->m_undrawn = false;
            self->m_drawnBefore = true;
            self->apply();
        }
        self->follow();
    });
}

} // namespace hub
