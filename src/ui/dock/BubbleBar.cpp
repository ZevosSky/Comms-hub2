/**
 * @file BubbleBar.cpp
 * @brief See BubbleBar.h.
 */
#include "ui/dock/BubbleBar.h"

#include "ui/Format.h"

#include <QBoxLayout>
#include <QEvent>
#include <QPainter>

namespace hub
{

namespace
{
constexpr int NameRoom = 80;                                // Before the words go. A longer name is cut.
constexpr int MessageRoom = 40;                             // The same, and a message gets that of the name as well.
constexpr int BothRoom = 72;                                // More than that, and the name stays beside a message.
constexpr int NameFrom = 380;                               // Below this width everything else needs the room.
}

BubbleBar::BubbleBar(const BubbleBarLook& look, QWidget* parent) : BubbleBarView(parent), m_look(look)
{
    const Theme& theme = theme::current();
    m_picture = new AppPicture(look.picture, this);
    m_name = new Label(Text::Body, &Colours::ink, this, true, Label::Fit::Cut);
    m_name->setMaximumWidth(theme.measure(150));
    m_back = new SignButton(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"), this);
    m_reload = new SignButton(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"), this);
    for (SignButton* button : { m_back, m_reload }) { button->setPaired(); }
    m_zoom = new StepperRow({}, false, this);
    m_zoom->setFixedSize(theme.measure(look.zoom), theme.measure(theme.measures().row));
    m_message = new MessageStrip(this);
    m_message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding); // The name first, then the message and the room around it.
    m_message->setContentsMargins(look.message, 0, look.message, 0);
    m_message->setMinimumWidth(theme.measure(theme.measures().stepReach)); // The sign beside it reaches out so far.
    const auto wayOut = [&](Glyph glyph, const QString& word, const QString& name, const QString& tip) -> ShellButton*
    {
        if (!look.words) { return new SignButton(glyph, name, tip, this); }
        auto* button = new TextButton(word, ButtonLook::Command, this, glyph);
        button->setTexts(name, tip);
        m_words.append(button);
        return button;
    };
    ShellButton* fold = wayOut(look.words ? Glyph::Collapse : Glyph::Down, QStringLiteral("Collapse"), QStringLiteral("Collapse"), QStringLiteral("Collapse"));
    ShellButton* full = wayOut(Glyph::Expand, QStringLiteral("Open full window"), QStringLiteral("Open full window"), QStringLiteral("Open full window"));

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(look.left, 0, look.right, 0);
    row->setSpacing(0);
    row->addWidget(m_picture);
    row->addSpacing(look.gap);
    row->addWidget(m_name);
    row->addSpacing(look.gap);
    row->addWidget(m_back);
    row->addSpacing(look.signGap);
    row->addWidget(m_reload);
    row->addWidget(m_zoom);
    row->addWidget(m_message, 1);
    row->addWidget(fold);
    row->addSpacing(look.words ? look.gap : look.signGap);
    row->addWidget(full);

    const auto says = [this](QPushButton* button, BubbleCommand command) { connect(button, &QPushButton::clicked, this, [this, command] { emit triggered(command); }); };
    says(m_back, BubbleCommand::Back);
    says(m_reload, BubbleCommand::Reload);
    says(fold, BubbleCommand::Collapse);
    says(full, BubbleCommand::FullWindow);
    connect(m_zoom, &StepperRow::stepped, this, [this](int direction) { emit triggered(direction < 0 ? BubbleCommand::ZoomOut : BubbleCommand::ZoomIn); });
    connect(m_zoom, &StepperRow::resetRequested, this, [this] { emit triggered(BubbleCommand::ZoomReset); });
    connect(m_message, &MessageStrip::accepted, this, &BubbleBar::messageAccepted);
    connect(m_message, &MessageStrip::dismissed, this, &BubbleBar::messageDismissed);
}

void BubbleBar::showMessage(const std::optional<Message>& message)
{
    m_message->setMessage(message);
    m_speaks = message.has_value();
    makeRoom();
}

bool BubbleBar::event(QEvent* event)
{
    const bool done = BubbleBarView::event(event);
    if (event->type() == QEvent::LayoutRequest) { update(); } // The shelf has gone with what lies on it, and its old edge would stay.
    return done;
}

void BubbleBar::resizeEvent(QResizeEvent*)
{
    makeRoom();
}

void BubbleBar::paintEvent(QPaintEvent*)
{
    const Theme& theme = theme::current();
    if (!theme.hasShelves() || m_back->isHidden()) { return; }
    QPainter painter(this);
    theme.paintShelf(painter, theme.shelfOf(m_back->geometry(), m_reload->geometry(), true));
}

int BubbleBar::widthNeeded(bool withWords) const
{
    const Theme& theme = theme::current();
    int all = layout()->contentsMargins().left() + layout()->contentsMargins().right();
    for (int i = 0; i < layout()->count(); ++i)
    {
        QLayoutItem* item = layout()->itemAt(i);
        const QWidget* widget = item->widget();             // Also a hidden one, whose item takes no room.
        if (const auto* word = qobject_cast<const TextButton*>(widget)) { all += withWords ? word->widthWithWord() : word->sizeHint().width(); }
        else if (widget == m_name) { all += withWords ? theme.measure(NameRoom) : 0; }
        else if (widget == m_message) { all += withWords ? theme.measure(MessageRoom) : m_message->minimumWidth(); }
        else { all += widget ? std::clamp(widget->sizeHint().width(), widget->minimumWidth(), widget->maximumWidth()) : item->sizeHint().width(); }
    }
    return all;
}

void BubbleBar::makeRoom()
{
    const int needed = m_look.words ? widthNeeded(true) : 0;
    const bool narrow = width() < needed;
    for (TextButton* button : std::as_const(m_words)) { button->setSignOnly(narrow); }
    // With large text not even the signs have room next to each other. The page zoom is in the settings too, and the ways out only here.
    m_zoom->setVisible(!m_back->isHidden() && !(narrow && width() < widthNeeded(false)));
    // On a very small screen the icon alone says which app it is.
    const bool both = !m_look.words || width() >= needed + theme::current().measure(BothRoom);
    m_name->setVisible(!(m_speaks && !both) && width() >= theme::current().measure(NameFrom));
}

void BubbleBar::render(const BubbleBarState& state)
{
    m_picture->setVisible(state.service.has_value());
    if (state.service) { m_picture->setService(*state.service); }
    m_name->setPlain(state.name.isEmpty() ? QStringLiteral("Comms Hub") : format::singleLine(state.name));
    m_back->setVisible(state.hasApp);
    m_back->setUseful(state.canGoBack);
    m_reload->setVisible(state.hasApp);
    makeRoom();
    m_zoom->setValue(QString::number(state.zoomPercent) + u'%', {});
    const QString out = QStringLiteral("Zoom out");
    const QString in = QStringLiteral("Zoom in");
    m_zoom->setSteps(out, out, state.canZoomOut, in, in, state.canZoomIn);
    m_zoom->setReset(QStringLiteral("Back to 100%"), state.zoomPercent != 100);
}

} // namespace hub
