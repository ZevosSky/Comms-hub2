/**
 * @file DockStrip.cpp
 * @brief See DockStrip.h.
 */
#include "ui/dock/DockStrip.h"

#include "ui/Format.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

namespace
{
constexpr int Edge = 6;                                     // Above the first app and below the last sign.
constexpr int Step = 34;
constexpr QSize SignSize { 44, 32 };
}

/** What went wrong while no bubble could say it. */
class DockStrip::Problem : public SignButton
{
public:
    Problem(int mark, QWidget* parent) : SignButton(Glyph::Alert, QStringLiteral("Dismiss message"), QStringLiteral("Dismiss message"), parent, SignSize), m_mark(theme::current().measure(mark)) {}

protected:
    void paintEvent(QPaintEvent* event) override
    {
        if (m_mark == 0) { SignButton::paintEvent(event); return; }
        const Theme& theme = theme::current();
        QPainter painter(this);
        QRectF mark(0, 0, m_mark, m_mark);
        mark.moveCenter(QRectF(rect()).center());
        theme.paintCount(painter, mark, QStringLiteral("!"), {});
        if (controlState().focus) { theme.paintFocus(painter, rect(), theme.buttonRadius(ButtonLook::Sign)); }
    }

private:
    int m_mark;
};

DockStrip::DockStrip(const DockStripLook& look, HubActions& actions, QWidget* parent) : DockStripView(parent), m_apps(new RailScroll(actions, this))
{
    connect(&m_apps->list(), &ServiceList::activated, this, &DockStrip::activated);
    connect(&m_apps->list(), &ServiceList::triggered, this, &DockStrip::triggered);
    connect(m_apps, &RailScroll::contentChanged, this, &DockStrip::place);
    const auto add = [this](SignButton* button, void (DockStripView::*says)())
    {
        connect(button, &QPushButton::clicked, this, says);
        m_signs.append(button);
    };
    const auto sign = [this](Glyph glyph, const QString& name) { return new SignButton(glyph, name, name, this, SignSize); };
    m_problem = new Problem(look.alert, this);
    m_problem->hide();
    add(m_problem, &DockStripView::problemDismissed);
    add(sign(Glyph::Reload, QStringLiteral("Reload")), &DockStripView::reloadRequested);
    add(sign(Glyph::Corner, QStringLiteral("Move to the next corner")), &DockStripView::nextCornerRequested);
    add(sign(Glyph::Expand, QStringLiteral("Open full window")), &DockStripView::fullWindowRequested);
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
        const QSize size = button->sizeHint();
        button->setGeometry(QRect({ (width() - size.width()) / 2, bottom - size.height() }, size));
        bottom -= theme::current().measure(Step);
    }
    m_apps->setGeometry(0, Edge, width(), m_apps->heightWithin(std::max(ServiceList::pitch(), bottom - 8 - Edge)));
}

} // namespace hub
