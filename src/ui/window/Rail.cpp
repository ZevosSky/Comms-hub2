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
        const int side = theme.measure(20);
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
    const int list = m_apps->heightWithin(std::max(pitch, height() - 2 * pitch - foot));
    m_apps->setGeometry(0, 0, width(), list);
    m_add->setGeometry(0, list, width(), pitch);
    m_settings->setGeometry(0, height() - foot - pitch, width(), pitch);
}

} // namespace hub
