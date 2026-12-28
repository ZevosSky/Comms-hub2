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
constexpr int Edge = 6;                                     // Above the first app and below the last sign.
constexpr int Gap = 6;                                      // With this, seven apps fit into the height a new installation has.
constexpr int Step = 34;
constexpr QSize SignSize { 44, 32 };
}

DockStrip::DockStrip(HubActions& actions, QWidget* parent)
    : DockStripView(parent), m_apps(new RailScroll(actions, this)),
      m_corner(new SignButton(Glyph::Corner, QStringLiteral("Move to the next corner"), QStringLiteral("Move to the next corner"), this, SignSize)),
      m_full(new SignButton(Glyph::Expand, QStringLiteral("Open full window"), QStringLiteral("Open full window"), this, SignSize))
{
    connect(&m_apps->list(), &ServiceList::activated, this, &DockStrip::activated);
    connect(&m_apps->list(), &ServiceList::triggered, this, &DockStrip::triggered);
    connect(m_apps, &RailScroll::contentChanged, this, &DockStrip::place);
    connect(m_corner, &QPushButton::clicked, this, &DockStrip::nextCornerRequested);
    connect(m_full, &QPushButton::clicked, this, &DockStrip::fullWindowRequested);
}

void DockStrip::resizeEvent(QResizeEvent*)
{
    place();
}

void DockStrip::place()
{
    const Theme& theme = theme::current();
    const QSize size = m_full->sizeHint();                  // It grows with the text.
    const QRect full({ (width() - size.width()) / 2, height() - Edge - size.height() }, size);
    const QRect corner = full.translated(0, -theme.measure(Step));
    m_full->setGeometry(full);
    m_corner->setGeometry(corner);
    m_apps->setGeometry(0, Edge, width(), m_apps->heightWithin(std::max(ServiceList::pitch(), corner.top() - Gap - Edge)));
}

} // namespace hub
