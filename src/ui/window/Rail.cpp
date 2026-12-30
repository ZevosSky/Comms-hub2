/**
 * @file Rail.cpp
 * @brief See Rail.h.
 */
#include "ui/window/Rail.h"

#include <QPainter>

namespace hub
{

/** A sign as large as an app, on the same plate. */
class Rail::Sign : public ShellButton
{
public:
    Sign(Glyph glyph, QWidget* parent) : ShellButton(parent), m_glyph(glyph) { setCursor(Qt::PointingHandCursor); }
    void setChosen(bool chosen)
    {
        if (m_chosen == chosen) { return; }
        m_chosen = chosen;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme& theme = theme::current();
        ControlState state = controlState();
        state.chosen = m_chosen;
        QPainter painter(this);
        theme.paintPlate(painter, rect(), state, nullptr);
        const double side = std::min(double(theme.measure(20)), height() * .7); // In a low window there is less room, see Rail::place().
        QRectF place(0, 0, side, side);
        place.moveCenter(QRectF(rect()).center());
        drawGlyph(painter, m_glyph, place, theme.buttonText(ButtonLook::Sign, state));
    }

private:
    Glyph m_glyph;
    bool m_chosen = false;
};

Rail::Rail(HubActions& actions, QWidget* parent)
    : RailView(parent), m_apps(new RailScroll(actions, this)), m_add(new Sign(Glyph::Plus, this)), m_settings(new Sign(Glyph::Settings, this))
{
    m_add->setTexts(QStringLiteral("Add an app"), QStringLiteral("Add an app"));
    setPanelOpen(false);
    connect(&m_apps->list(), &ServiceList::activated, this, &Rail::activated);
    connect(&m_apps->list(), &ServiceList::triggered, this, &Rail::triggered);
    connect(m_apps, &RailScroll::contentChanged, this, &Rail::place);
    connect(m_add, &QPushButton::clicked, this, &Rail::addRequested);
    connect(m_settings, &QPushButton::clicked, this, &Rail::settingsRequested);
}

void Rail::render(const HubSnapshot& snapshot)
{
    m_apps->list().render(snapshot);
}

void Rail::setPanelOpen(bool open)
{
    m_settings->setChosen(open);
    m_settings->setTexts(open ? QStringLiteral("Close the settings") : QStringLiteral("Settings"), QStringLiteral("Settings (Ctrl+,)"));
}

void Rail::resizeEvent(QResizeEvent*)
{
    place();
}

void Rail::place()
{
    const int pitch = ServiceList::pitch();
    const int foot = 6;
    // Where the list goes on at both ends, its arrows take a row and a half, and one app has to be in sight between them. In a low
    // window the two signs give way for that, down to little more than what is drawn on them.
    const int enough = m_apps->heightWithin(2 * pitch + pitch / 2);
    const int sign = std::clamp((height() - foot - enough) / 2, theme::current().measure(22), pitch);
    const int room = std::max(pitch, height() - 2 * sign - foot);
    const int list = sign < pitch ? std::min(enough, room) : m_apps->heightWithin(room);
    m_apps->setGeometry(0, 0, width(), list);
    m_add->setGeometry(0, list, width(), sign);
    m_settings->setGeometry(0, height() - foot - sign, width(), sign);
}

} // namespace hub
