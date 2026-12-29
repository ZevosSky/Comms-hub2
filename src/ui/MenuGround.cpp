/**
 * @file MenuGround.cpp
 * @brief See MenuGround.h.
 */
#include "ui/MenuGround.h"

#include "ui/Motion.h"
#include "ui/Theme.h"

#include <QEvent>
#include <QPainter>

namespace hub
{

MenuGround::MenuGround(QMenu& menu)
    : QObject(&menu), m_menu(menu), m_way(new Tween(&menu, [&menu](double) { menu.update(); })), m_shown(new Tween(&menu, [&menu](double) { menu.update(); }))
{
    m_way->jump(1);
    menu.installEventFilter(this);
}

bool MenuGround::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != &m_menu || !theme::current().drawsMenus()) { return false; }
    if (event->type() == QEvent::Hide)
    {
        m_chosen = nullptr;
        m_shown->jump(0);
    }
    if (event->type() != QEvent::Paint) { return false; }
    follow();                                               // Qt tells of an entry that is left only by painting it.
    QPainter painter(&m_menu);
    theme::current().paintMenu(painter, body(m_menu), drop(), m_shown->value());
    return false;
}

QRectF MenuGround::drop() const
{
    return m_glide.at(m_way->value() * glass::Glide::Ms);
}

void MenuGround::follow()
{
    QAction* chosen = m_menu.activeAction();
    if (chosen && (!chosen->isEnabled() || chosen->isSeparator())) { chosen = nullptr; }
    if (chosen == m_chosen) { return; }
    const Motion& motion = theme::current().motion();
    m_chosen = chosen;
    if (!chosen)
    {
        m_shown->go(0, motion.quick, QEasingCurve::Linear);
        return;
    }
    const bool isThere = m_shown->value() > 0;
    const QRectF place = m_menu.actionGeometry(chosen);
    if (isThere)
    {
        m_glide.turn(m_way->value() * glass::Glide::Ms, place);
        m_way->jump(0);
        m_way->go(1, qRound(glass::Glide::Ms), QEasingCurve::Linear); // The curve is in the glide itself.
    }
    else
    {
        m_glide.start(place, place);
        m_way->jump(1);
    }
    if (m_shown->target() < 1 || !isThere) { m_shown->go(1, motion.quick, QEasingCurve::Linear); }
}

} // namespace hub
