/**
 * @file DockStrip.cpp
 * @brief See DockStrip.h.
 */
#include "ui/dock/DockStrip.h"

#include "ui/Format.h"

#include <algorithm>

namespace hub
{

namespace
{
constexpr int Edge = 6;                                     // Above the first app and below the last sign.
constexpr int Step = 34;
}

DockStrip::DockStrip(HubActions& actions, QWidget* parent) : DockStripView(parent), m_apps(new RailScroll(actions, this))
{
    connect(&m_apps->list(), &ServiceList::activated, this, &DockStrip::activated);
    connect(&m_apps->list(), &ServiceList::triggered, this, &DockStrip::triggered);
    connect(m_apps, &RailScroll::contentChanged, this, &DockStrip::place);
    const auto sign = [this](Glyph glyph, const QString& name, void (DockStripView::*says)())
    {
        auto* button = new SignButton(glyph, name, name, this, { 44, 32 });
        connect(button, &QPushButton::clicked, this, says);
        m_signs.append(button);
        return button;
    };
    m_problem = sign(Glyph::Alert, QStringLiteral("Dismiss message"), &DockStripView::problemDismissed);
    m_problem->hide();
    sign(Glyph::Reload, QStringLiteral("Reload"), &DockStripView::reloadRequested);
    sign(Glyph::Corner, QStringLiteral("Move to the next corner"), &DockStripView::nextCornerRequested);
    sign(Glyph::Expand, QStringLiteral("Open full window"), &DockStripView::fullWindowRequested);
}

void DockStrip::setProblem(const QString& text)
{
    if (!text.isEmpty())
    {
        const QString line = format::singleLine(text);
        m_problem->setTexts(QStringLiteral("Dismiss message: ") + line, line);
    }
    m_problem->setVisible(!text.isEmpty());
    place();
}

void DockStrip::resizeEvent(QResizeEvent*)
{
    place();
}

void DockStrip::place()
{
    int bottom = height() - Edge;
    for (qsizetype i = m_signs.size() - 1; i >= 0; --i)
    {
        SignButton* button = m_signs.at(i);
        if (button->isHidden()) { continue; }
        button->setGeometry((width() - 44) / 2, bottom - 32, 44, 32);
        bottom -= Step;
    }
    m_apps->setGeometry(0, Edge, width(), m_apps->heightWithin(std::max(ServiceList::pitch(), bottom - 8 - Edge)));
}

} // namespace hub
