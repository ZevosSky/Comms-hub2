/**
 * @file DockStrip.cpp
 * @brief See DockStrip.h.
 */
#include "ui/dock/DockStrip.h"

#include <algorithm>

namespace hub
{

namespace
{
constexpr int Edge = 6;                                     // Above the first app and below the sign.
constexpr QSize SignSize { 44, 32 };
}

DockStrip::DockStrip(HubActions& actions, QWidget* parent)
    : DockStripView(parent), m_apps(new RailScroll(actions, this)),
      m_corner(new SignButton(Glyph::Corner, QStringLiteral("Move to the next corner"), QStringLiteral("Move to the next corner"), this, SignSize))
{
    connect(&m_apps->list(), &ServiceList::activated, this, &DockStrip::activated);
    connect(&m_apps->list(), &ServiceList::triggered, this, &DockStrip::triggered);
    connect(m_apps, &RailScroll::contentChanged, this, &DockStrip::place);
    connect(m_corner, &QPushButton::clicked, this, &DockStrip::nextCornerRequested);
}

void DockStrip::resizeEvent(QResizeEvent*)
{
    place();
}

void DockStrip::place()
{
    const QRect corner({ (width() - SignSize.width()) / 2, height() - Edge - SignSize.height() }, SignSize);
    m_corner->setGeometry(corner);
    m_apps->setGeometry(0, Edge, width(), m_apps->heightWithin(std::max(ServiceList::pitch(), corner.top() - 10 - Edge)));
}

} // namespace hub
