/**
 * @file FindBar.cpp
 * @brief See FindBar.h.
 */
#include "ui/window/FindBar.h"

#include "ui/Format.h"

#include <QBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QScopedValueRollback>

namespace hub
{

namespace
{
constexpr int SearchDelayMs = 180;
constexpr int LeastField = 120;
}

FindBar::FindBar(const FindBarLook& look, QWidget* parent) : FindBarView(parent)
{
    m_input = new Input(this, look.field, look.ringInside);
    m_input->setMaxLength(500);
    m_input->setMaximumWidth(theme::current().measure(280) + 2 * Input::Ring);
    m_input->setMinimumWidth(LeastField);
    m_input->installEventFilter(this);
    m_count = new Label(Text::Body, &Colours::quiet, this, false, Label::Fit::Cut);
    m_count->setMinimumWidth(theme::current().measure(look.count));
    m_count->setContentsMargins(look.countMargins);
    m_previous = new SignButton(Glyph::Previous, QStringLiteral("Previous match"), QStringLiteral("Previous (Shift+Enter)"), this, look.sign, 16);
    m_next = new SignButton(Glyph::Next, QStringLiteral("Next match"), QStringLiteral("Next (Enter)"), this, look.sign, 16);
    auto* close = new SignButton(Glyph::Close, QStringLiteral("Close find bar"), QStringLiteral("Close (Esc)"), this, look.sign, 16);
    m_previous->setEnabled(false);
    m_next->setEnabled(false);
    m_signs = { m_previous, m_next, close };
    for (SignButton* button : std::as_const(m_signs)) { button->setRingAround(); }
    for (SignButton* step : { m_previous, m_next }) { step->setPaired(); }

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(look.margins - QMargins(m_input->room(), 0, 0, 0));
    layout->setSpacing(0);
    layout->addWidget(m_input, 1);
    layout->addWidget(m_count);
    layout->addSpacing(look.beforeSigns);
    layout->addWidget(m_previous);
    layout->addSpacing(look.signGap);
    layout->addWidget(m_next);
    layout->addSpacing(look.beforeClose);
    layout->addWidget(close);
    layout->addStretch(1);
    layout->setStretch(0, 100);

    m_delay.setSingleShot(true);
    m_delay.setInterval(SearchDelayMs);
    connect(&m_delay, &QTimer::timeout, this, [this] { search(true); });
    connect(m_input, &QLineEdit::textChanged, this, [this](const QString& text)
    {
        if (text.isEmpty()) { setResult(0, -1); }
        else { for (SignButton* step : { m_previous, m_next }) { step->setEnabled(true); } } // Another word: it may be there again.
        // Not textEdited(): what somebody dictates comes in the same way as a word that the program puts there.
        if (!m_isGiven) { m_delay.start(); }
    });
    connect(m_previous, &QPushButton::clicked, this, [this] { search(false); });
    connect(m_next, &QPushButton::clicked, this, [this] { search(true); });
    connect(close, &QPushButton::clicked, this, &FindBar::closed);
}

void FindBar::setAppName(const QString& name)
{
    const QString label = QStringLiteral("Find in ") + format::singleLine(name, 80);
    if (m_input->placeholderText() == label) { return; }
    m_input->setPlaceholderText(label);
    m_input->setAccessibleName(label);
}

void FindBar::setText(const QString& text)
{
    const QScopedValueRollback given(m_isGiven, true);
    if (m_input->text() != text) { m_input->setText(text); }
}

void FindBar::focusText()
{
    m_input->setFocus(Qt::ShortcutFocusReason);
    m_input->selectAll();
}

bool FindBar::hasFocusInside() const
{
    const QWidget* focus = window()->focusWidget();
    return focus && isAncestorOf(focus);
}

void FindBar::search(bool forward)
{
    m_delay.stop();
    emit searched(m_input->text(), forward);
}

void FindBar::setResult(int active, int total)
{
    const bool answered = total >= 0 && !m_input->text().isEmpty();
    const bool none = answered && total == 0;
    // An engine may know how many there are and not at which one it stands.
    m_count->setPlain(!answered ? QString() : none ? QStringLiteral("No matches") : active > 0 ? QStringLiteral("%1 of %2").arg(active).arg(total)
                                : total == 1 ? QStringLiteral("1 match") : QStringLiteral("%1 matches").arg(total));
    if (none && (m_previous->hasFocus() || m_next->hasFocus())) { m_input->setFocus(Qt::OtherFocusReason); } // They go off now.
    for (SignButton* step : { m_previous, m_next }) { step->setEnabled(!m_input->text().isEmpty() && !none); }
    if (none) { theme::announce(m_count, m_count->text(), false); }
}

bool FindBar::event(QEvent* event)
{
    const bool done = FindBarView::event(event);
    if (event->type() == QEvent::LayoutRequest) { update(); } // The shelf has gone with what lies on it, and its old edge would stay.
    return done;
}

void FindBar::resizeEvent(QResizeEvent*)
{
    // Beside the open panel of a small window with large text there is not even room for a short word. What the keyboard does as
    // well goes, before anything lies on something else: first the count, then the two steps.
    int needed = layout()->contentsMargins().left() + layout()->contentsMargins().right() + LeastField;
    for (int i = 0; i < layout()->count(); ++i)
    {
        QLayoutItem* const item = layout()->itemAt(i);
        const QWidget* const widget = item->widget();       // Also a hidden one, whose item takes no room.
        if (widget != m_input && widget != m_count) { needed += widget ? widget->sizeHint().width() : item->sizeHint().width(); }
    }
    m_count->setVisible(width() >= needed + m_count->minimumWidth());
    const bool steps = width() >= needed;
    if (!steps && (m_previous->hasFocus() || m_next->hasFocus())) { m_input->setFocus(Qt::OtherFocusReason); }
    for (SignButton* step : { m_previous, m_next }) { step->setVisible(steps); }
}

void FindBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::current().findsOnSheet() ? theme::colours().group : theme::colours().frame);
    if (theme::current().hasShelves() && !m_previous->isHidden()) { theme::current().paintShelf(painter, theme::current().shelfOf(m_previous->geometry(), m_next->geometry(), true)); }
    for (const SignButton* button : std::as_const(m_signs)) { button->paintRing(painter); }
}

void FindBar::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier)
    {
        event->accept();
        emit closed();
        return;
    }
    FindBarView::keyPressEvent(event);
}

bool FindBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_input && event->type() == QEvent::KeyPress)
    {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
        {
            if (!m_input->text().isEmpty()) { search(!key->modifiers().testFlag(Qt::ShiftModifier)); }
            return true;
        }
    }
    return FindBarView::eventFilter(watched, event);
}

} // namespace hub
