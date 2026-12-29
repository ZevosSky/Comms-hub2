/**
 * @file TitleBar.cpp
 * @brief See TitleBar.h.
 */
#include "ui/window/TitleBar.h"

#include "ui/Format.h"

#include <QPaintEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace hub
{

namespace
{
constexpr int HomeSign = 2;                                 // Places in the row of signs.
constexpr int FindSign = 4;
constexpr int MessageRoom = 260;                            // Beside less than this no sign stays that need not.
constexpr int BehindName = 14;                              // From there to the end of the shelf.
}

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
        ControlState state = controlState();
        if (m_over || m_down) { state = { .over = m_over, .down = m_down }; }
        const bool closes = m_sign == Sign::Close;
        const QColor none = theme::withAlpha(closes ? c.closeOver : c.key, 0);
        painter.fillRect(rect(), closes ? theme::warmed(state, none, c.closeOver, theme::withAlpha(c.closeOver, .85)) : theme::warmed(state, none, c.key, c.keyOver));

        // Lines one pixel wide, on whole pixels where they are straight.
        const QColor line = closes && (state.over || state.down) ? QColor(Qt::white) : c.ink;
        const QPoint middle(width() / 2, height() / 2);
        const auto across = [&](int x, int y, int length) { painter.fillRect(QRect(middle.x() + x, middle.y() + y, length, 1), line); };
        const auto down = [&](int x, int y, int length) { painter.fillRect(QRect(middle.x() + x, middle.y() + y, 1, length), line); };
        switch (m_sign)
        {
        case Sign::Minimize: across(-5, 0, 10); break;
        case Sign::Maximize:
            for (const int y : { -5, 6 }) { across(-5, y, 12); }
            for (const int x : { -5, 6 }) { down(x, -4, 10); }
            break;
        case Sign::Restore:
            for (const int y : { -2, 6 }) { across(-5, y, 9); }
            for (const int x : { -5, 3 }) { down(x, -1, 7); }
            across(-2, -5, 9);
            across(4, 3, 3);
            down(-2, -4, 2);
            down(6, -4, 7);
            break;
        case Sign::Close:
        {
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(line, 1.0, Qt::SolidLine, Qt::FlatCap));
            const QPointF centre(middle.x(), middle.y() + .5);
            const double reach = 5.0 / std::sqrt(2.0);
            painter.drawLine(centre - QPointF(reach, reach), centre + QPointF(reach, reach));
            painter.drawLine(centre + QPointF(reach, -reach), centre + QPointF(-reach, reach));
            break;
        }
        }
    }

private:
    Sign m_sign;
    bool m_over = false;
    bool m_down = false;
};

TitleBar::TitleBar(const TitleBarLook& look, QWidget* parent) : TitleBarView(parent), m_look(look), m_shelfEnd(new Tween(this, [this](double) { update(); }))
{
    sign(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"), TitleCommand::Back);
    sign(Glyph::Forward, QStringLiteral("Forward"), QStringLiteral("Forward (Alt+Right)"), TitleCommand::Forward);
    sign(Glyph::Home, QStringLiteral("Home"), QStringLiteral("Home"), TitleCommand::Home);
    sign(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"), TitleCommand::Reload);
    sign(Glyph::Search, QStringLiteral("Find in page"), QStringLiteral("Find in page (Ctrl+F)"), TitleCommand::Find);
    m_name = new Label(Text::Body, &Colours::ink, this, true, Label::Fit::Cut);
    m_name->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_name->hide();
    m_nameShown = new Fade(m_name, look.nameFrom);
    m_message = new MessageStrip(this);
    m_dock = new TextButton(QStringLiteral("Dock mode"), ButtonLook::Command, this, Glyph::Dock);
    m_dock->setRingAround();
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
    connect(m_message, &MessageStrip::emptied, this, &TitleBar::place);
    apply({});
}

SignButton* TitleBar::sign(Glyph glyph, const QString& name, const QString& tip, TitleCommand command)
{
    auto* button = new SignButton(glyph, name, tip, this);
    button->setRingAround();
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
    m_signs.at(0)->setUseful(state.canGoBack);              // At the first page the next Enter must not go forward again.
    m_signs.at(1)->setUseful(state.canGoForward);
    m_signs.at(FindSign)->setUseful(state.canFind);
    m_signs.at(FindSign)->setChosen(state.findOpen);
    m_name->setColour(state.windowActive ? &Colours::ink : &Colours::quiet);
    const int quick = theme::current().motion().quick;
    if (state.showName)
    {
        const QString name = state.name.isEmpty() ? QStringLiteral("Comms Hub") : format::singleLine(state.name);
        if (m_name->isHidden() || m_name->text() != name) { m_nameShown->jump(0); }
        m_name->setPlain(name);
        m_name->show();
        m_nameShown->go(1, quick, QEasingCurve::Linear);
    }
    else if (!m_name->isHidden()) { m_nameShown->go(0, quick, QEasingCurve::Linear, [this] { m_name->hide(); place(); }); }
    m_dock->setEnabled(state.canDock);
    m_dock->setTexts(QStringLiteral("Dock mode"), state.dockTip);
    for (Caption* button : { m_minimize, m_maximize, m_close }) { button->setVisible(state.ownFrame); }
    m_maximize->setSign(state.maximized ? Caption::Sign::Restore : Caption::Sign::Maximize);
    m_maximize->setTexts(state.maximized ? QStringLiteral("Restore") : QStringLiteral("Maximise"), {});
    place();
    update();
}

void TitleBar::showMessage(const std::optional<Message>& message)
{
    m_message->setMessage(message);
    place();
}

void TitleBar::setTextStart(int x)
{
    if (m_textStart == x) { return; }
    m_textStart = x;
    place();
}

void TitleBar::setBelow(PanelView* panel)
{
    if (m_below == panel) { return; }
    m_below = panel;
    update();
}

void TitleBar::resizeEvent(QResizeEvent*)
{
    place();
    m_shelfEnd->jump(m_shelfEnd->target());
}

bool TitleBar::isNeeded(const SignButton* sign) const
{
    return (sign != m_signs.at(HomeSign) && sign != m_signs.at(FindSign)) || sign->hasFocus();
}

int TitleBar::nameStart(bool all) const
{
    int x = m_state.ownFrame ? theme::current().measure(theme::measures().rail) : 0;
    if (!m_state.hasApp) { return x + m_look.alone; }
    x += m_look.signs + m_look.name - m_look.signGap;
    for (const SignButton* sign : std::as_const(m_signs)) { if (all || isNeeded(sign)) { x += sign->sizeHint().width() + m_look.signGap; } }
    return x;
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
    // In a narrow window a message comes first, as in the dock: the button does without its word, two signs that have keys as
    // well go, and then the name.
    const int least = m_message->leastWidth();
    m_dock->setSignOnly(least > 0 && right - 2 * m_look.dock - m_dock->widthWithWord() - nameStart(true) < least);
    const QSize dock = m_dock->sizeHint();
    const QRect dockPlace(right - m_look.dock - dock.width(), middle - dock.height() / 2, dock.width(), dock.height());
    if (theme.hasShelves() && m_dock->geometry() != dockPlace) { update(); } // Its shelf goes with it, and the old edge would stay.
    m_dock->setGeometry(dockPlace);
    const int last = m_dock->x() - m_look.dock;
    const bool all = least == 0 || last - nameStart(true) >= std::min(least, theme.measure(MessageRoom));
    int x = m_look.signs + (m_state.ownFrame ? theme.measure(theme.measures().rail) : 0);
    for (SignButton* button : std::as_const(m_signs))
    {
        const bool stays = m_state.hasApp && (all || isNeeded(button));
        button->setVisible(stays);
        if (!stays) { continue; }
        const QSize size = button->sizeHint();
        button->setGeometry(x, middle - size.height() / 2, size.width(), size.height());
        x += size.width() + m_look.signGap;
    }
    x = nameStart(all);
    const QSize name = m_name->sizeHint();
    const int behind = theme.hasShelves() ? theme.measure(BehindName) : 0;
    int wide = m_name->isHidden() ? 0 : std::clamp(std::min(width() * 26 / 100 - 24, last - x), 0, name.width());
    if (least > 0 && last - x - wide - behind - m_look.message < least) { wide = 0; }
    if (theme.hasShelves() && m_state.hasApp)
    {
        const double signsEnd = signsShelf().right();
        const double end = m_state.showName && wide > 0 ? x + wide - 1 + behind : signsEnd;
        if (m_shelfEnd->value() < signsEnd) { m_shelfEnd->jump(end); } // The first time.
        else { m_shelfEnd->go(end, theme.motion().slide, theme.motion().out); }
    }
    if (!m_name->isHidden())
    {
        m_name->setGeometry(x, middle - name.height() / 2, wide, name.height());
        if (wide > 0) { x += wide - 1 + behind + m_look.message; } // A label is one pixel wider than its text.
    }
    x = std::max(x, std::min(m_textStart, last - least));
    m_message->setGeometry(x, 0, std::max(0, last - x), height());
}

QRectF TitleBar::signsShelf() const
{
    const auto last = std::ranges::find_if(m_signs.crbegin(), m_signs.crend(), [](const SignButton* one) { return !one->isHidden(); });
    return theme::current().shelfOf(m_signs.front()->geometry(), (last == m_signs.crend() ? m_signs.front() : *last)->geometry());
}

QRectF TitleBar::shelf() const
{
    if (!m_state.hasApp || !theme::current().hasShelves()) { return {}; }
    QRectF shelf = signsShelf();
    shelf.setRight(m_shelfEnd->value());
    return shelf;
}

void TitleBar::paintShelves(QPainter& painter, const QPaintEvent& event)
{
    const Theme& theme = theme::current();
    if (!theme.hasShelves()) { return; }
    theme.paintShelf(painter, theme.shelfOf(m_dock->geometry(), m_dock->geometry()));
    const QRectF shelf = this->shelf();
    const bool covers = m_below && m_below->isVisibleTo(window()) && m_below->scrollPosition() > 0;
    if (shelf.isEmpty()) { return; }
    const QColor trace = m_state.service ? theme.appColour(*m_state.service) : QColor();
    if (!covers)
    {
        theme.paintShelf(painter, shelf, trace);
        return;
    }
    const QRect all = shelf.toAlignedRect();
    theme.paintShelf(painter, shelf, trace, [&](QPainter& on)
    {
        const QPoint at = m_below->pos() - pos();
        const QRect seen = all.adjusted(-Theme::ShelfSees, -Theme::ShelfSees, Theme::ShelfSees, Theme::ShelfSees).translated(-at) & m_below->rect();
        if (!seen.isEmpty()) { m_below->QWidget::render(&on, seen.topLeft() + at, QRegion(seen), QWidget::DrawChildren); }
    });
    theme::paintWhole(*this, event, all);
}

void TitleBar::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    paintShelves(painter, *event);
    for (const SignButton* button : std::as_const(m_signs)) { button->paintRing(painter); }
    m_dock->paintRing(painter);
    if (!m_state.ownFrame) { return; }
    const Theme& theme = theme::current();
    QRectF mark(0, 0, theme.measure(20), theme.measure(20));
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
