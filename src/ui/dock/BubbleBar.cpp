/**
 * @file BubbleBar.cpp
 * @brief See BubbleBar.h.
 */
#include "ui/dock/BubbleBar.h"

#include "ui/Format.h"

#include <QBoxLayout>

namespace hub
{

BubbleBar::BubbleBar(QWidget* parent) : BubbleBarView(parent)
{
    const Theme& theme = theme::current();
    m_picture = new AppPicture(20, this);
    m_name = new Label(Text::Body, &Colours::ink, this, true, Label::Fit::Cut);
    m_name->setMaximumWidth(theme.measure(150));
    m_back = new SignButton(Glyph::Back, QStringLiteral("Back"), QStringLiteral("Back (Alt+Left)"), this);
    m_reload = new SignButton(Glyph::Reload, QStringLiteral("Reload"), QStringLiteral("Reload (Ctrl+R)"), this);
    m_zoom = new StepperRow({}, false, this);
    m_zoom->setFixedSize(theme.measure(130), theme.measure(theme.measures().row));
    m_message = new MessageStrip(this);
    m_message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding); // The name first, then the message and the room around it.
    m_message->setContentsMargins(14, 0, 14, 0);
    auto* fold = new SignButton(Glyph::Down, QStringLiteral("Collapse to dock"), QStringLiteral("Collapse (Esc)"), this);
    auto* full = new SignButton(Glyph::Expand, QStringLiteral("Open full window"), QStringLiteral("Open full window"), this);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 4, 0);
    row->setSpacing(0);
    row->addWidget(m_picture);
    row->addSpacing(10);
    row->addWidget(m_name);
    row->addSpacing(10);
    row->addWidget(m_back);
    row->addWidget(m_reload);
    row->addWidget(m_zoom);
    row->addWidget(m_message, 1);
    row->addWidget(fold);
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

void BubbleBar::render(const BubbleBarState& state)
{
    m_picture->setVisible(state.service.has_value());
    if (state.service) { m_picture->setService(*state.service); }
    m_name->setPlain(state.name.isEmpty() ? QStringLiteral("Comms Hub") : format::singleLine(state.name));
    m_back->setVisible(state.hasApp);
    m_back->setEnabled(state.canGoBack);
    m_reload->setVisible(state.hasApp);
    m_zoom->setVisible(state.hasApp);
    m_zoom->setValue(QString::number(state.zoomPercent) + u'%', {});
    const QString out = QStringLiteral("Zoom out");
    const QString in = QStringLiteral("Zoom in");
    m_zoom->setSteps(out, out, state.canZoomOut, in, in, state.canZoomIn);
    m_zoom->setReset(QStringLiteral("Back to 100%"), state.zoomPercent != 100);
}

} // namespace hub
