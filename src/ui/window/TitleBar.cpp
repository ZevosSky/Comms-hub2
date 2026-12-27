/**
 * @file TitleBar.cpp
 * @brief See TitleBar.h.
 */
#include "ui/window/TitleBar.h"

#include "ui/Format.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

/** Minimise, maximise or restore, close. Not a Tab stop, as in every window: the keyboard has the system's own keys. */
class TitleBar::Caption : public ShellButton
{
public:
    enum class Sign { Minimize, Maximize, Restore, Close };
    Caption(Sign sign, QWidget* parent) : ShellButton(parent), m_sign(sign) { setFocusPolicy(Qt::NoFocus); }

    void setSign(Sign sign) { if (m_sign != sign) { m_sign = sign; update(); } }
    void setForced(bool over, bool down)                    ///< While Windows keeps the mouse to itself.
    {
        if (m_over == over && m_down == down) { return; }
        m_over = over;
        m_down = down;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Colours& c = theme::colours();
        QPainter painter(this);
        const bool over = underMouse() || m_over;
        const bool down = isDown() || m_down;
        const bool closes = m_sign == Sign::Close;
        if (over || down) { painter.fillRect(rect(), closes ? (down ? theme::withAlpha(c.closeOver, .85) : c.closeOver) : down ? c.keyOver : c.key); }
        painter.setPen(QPen(closes && over ? QColor(Qt::white) : c.ink, 1.0));
        const QRectF box(std::floor(width() / 2.0) - 4.5, std::floor(height() / 2.0) - 4.5, 9, 9);
        switch (m_sign)
        {
        case Sign::Minimize: painter.drawLine(QPointF(box.left(), box.center().y()), QPointF(box.right(), box.center().y())); break;
        case Sign::Maximize: painter.drawRect(box); break;
        case Sign::Restore:
            painter.drawRect(box.adjusted(0, 2, -2, 0));
            painter.drawPolyline(QPolygonF({ { box.left() + 2, box.top() + 2 }, { box.left() + 2, box.top() }, box.topRight(), { box.right(), box.bottom() - 2 }, { box.right() - 2, box.bottom() - 2 } }));
            break;
        case Sign::Close:
            painter.setRenderHint(QPainter::Antialiasing);
            painter.drawLine(box.topLeft(), box.bottomRight());
            painter.drawLine(box.topRight(), box.bottomLeft());
            break;
        }
    }

private:
    Sign m_sign;
    bool m_over = false;
    bool m_down = false;
};

TitleBar::TitleBar(QWidget* parent) : TitleBarView(parent)
{
    sign(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"), TitleCommand::Back);
    sign(Glyph::Forward, QStringLiteral("Forward"), QStringLiteral("Forward (Alt+Right)"), TitleCommand::Forward);
    sign(Glyph::Home, QStringLiteral("Home"), QStringLiteral("Home"), TitleCommand::Home);
    sign(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"), TitleCommand::Reload);
    sign(Glyph::Search, QStringLiteral("Find in page"), QStringLiteral("Find in page (Ctrl+F)"), TitleCommand::Find);
    m_name = new Label(Text::Body, &Colours::ink, this, true, Label::Fit::Cut);
    m_name->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_message = new MessageStrip(this);
    m_dock = new TextButton(QStringLiteral("Dock mode"), ButtonLook::Command, this);
    m_minimize = new Caption(Caption::Sign::Minimize, this);
    m_maximize = new Caption(Caption::Sign::Maximize, this);
    m_close = new Caption(Caption::Sign::Close, this);
    m_minimize->setTexts(QStringLiteral("Minimise"), {});
    m_close->setTexts(QStringLiteral("Close"), {});
    const auto says = [this](QPushButton* button, TitleCommand command) { connect(button, &QPushButton::clicked, this, [this, command] { emit triggered(command); }); };
    says(m_dock, TitleCommand::DockMode);
    says(m_minimize, TitleCommand::Minimize);
    says(m_maximize, TitleCommand::Maximize);
    says(m_close, TitleCommand::Close);
    connect(m_message, &MessageStrip::accepted, this, &TitleBar::messageAccepted);
    connect(m_message, &MessageStrip::dismissed, this, &TitleBar::messageDismissed);
    apply({});
}

SignButton* TitleBar::sign(Glyph glyph, const QString& name, const QString& tip, TitleCommand command)
{
    auto* button = new SignButton(glyph, name, tip, this);
    connect(button, &QPushButton::clicked, this, [this, command] { emit triggered(command); });
    m_signs.append(button);
    return button;
}

void TitleBar::render(const TitleBarState& state)
{
    if (m_state != state) { apply(state); }
}

void TitleBar::apply(const TitleBarState& state)
{
    m_state = state;
    m_signs.at(0)->setEnabled(state.canGoBack);
    m_signs.at(1)->setEnabled(state.canGoForward);
    m_signs.at(4)->setEnabled(state.canFind);
    m_signs.at(4)->setChosen(state.findOpen);
    for (SignButton* button : std::as_const(m_signs)) { button->setVisible(state.hasApp); }
    m_name->setPlain(state.name.isEmpty() ? QStringLiteral("Comms Hub") : format::singleLine(state.name));
    m_name->setColour(state.windowActive ? &Colours::ink : &Colours::quiet);
    m_name->setVisible(state.showName);
    m_dock->setEnabled(state.canDock);
    m_dock->setTexts(QStringLiteral("Dock mode"), state.dockTip);
    for (Caption* button : { m_minimize, m_maximize, m_close }) { button->setVisible(state.ownFrame); }
    m_maximize->setSign(state.maximized ? Caption::Sign::Restore : Caption::Sign::Maximize);
    m_maximize->setTexts(state.maximized ? QStringLiteral("Restore") : QStringLiteral("Maximise"), {});
    place();
    update();
}

void TitleBar::setTextStart(int x)
{
    if (m_textStart == x) { return; }
    m_textStart = x;
    place();
}

void TitleBar::resizeEvent(QResizeEvent*)
{
    place();
}

void TitleBar::place()
{
    const Theme& theme = theme::current();
    const int middle = height() / 2;
    int right = width();
    if (m_state.ownFrame)
    {
        for (Caption* button : { m_close, m_maximize, m_minimize })
        {
            right -= 46;
            button->setGeometry(right, 0, 46, height());
        }
    }
    const QSize dock = m_dock->sizeHint();
    m_dock->setGeometry(right - 12 - dock.width(), middle - dock.height() / 2, dock.width(), dock.height());
    int x = m_state.ownFrame ? theme.measure(theme.measures().rail) + 13 : 13;
    for (SignButton* button : std::as_const(m_signs))
    {
        if (button->isHidden()) { continue; }
        button->setGeometry(x, middle - 16, 32, 32);
        x += 32;
    }
    const int last = m_dock->x() - 14;
    x += 12;
    if (m_state.showName)
    {
        // Up to the page's edge, so that a message never moves when the name comes or goes.
        const int room = m_textStart > x + 60 ? m_textStart - 12 - x : width() * 26 / 100;
        const int wide = std::min({ m_name->sizeHint().width(), room, std::max(0, last - x) });
        m_name->setGeometry(x, middle - m_name->sizeHint().height() / 2, wide, m_name->sizeHint().height());
        x += wide + 12;
    }
    x = std::max(x, m_textStart);
    m_message->setGeometry(x, 0, std::max(0, last - x), height());
}

void TitleBar::paintEvent(QPaintEvent*)
{
    if (!m_state.ownFrame) { return; }
    const Theme& theme = theme::current();
    QPainter painter(this);
    QRectF mark(0, 0, 20, 20);
    mark.moveCenter(QPointF(theme.measure(theme.measures().rail) / 2.0, height() / 2.0));
    drawGlyph(painter, Glyph::Brand, mark, m_state.windowActive ? theme.colours().ink : theme.colours().quiet);
}

bool TitleBar::isHandle(QPoint position) const
{
    if (!rect().contains(position)) { return false; }
    const QWidget* child = childAt(position);
    if (!child) { return true; }
    if (child == m_message) { return !m_message->isButtonAt(position - m_message->pos()); }
    return false;
}

QRect TitleBar::maximizeButton() const
{
    return m_state.ownFrame ? m_maximize->geometry() : QRect();
}

void TitleBar::setMaximizeState(bool over, bool down)
{
    m_maximize->setForced(over, down);
}

} // namespace hub
