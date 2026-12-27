/**
 * @file PageState.cpp
 * @brief See PageState.h.
 */
#include "ui/window/PageState.h"

#include "ui/Format.h"
#include "ui/controls/Fade.h"

#include <QBoxLayout>
#include <QGridLayout>
#include <QPainter>

namespace hub
{

ProgressLine::ProgressLine(QWidget* parent) : QWidget(parent), m_run(new QVariantAnimation(this)), m_colour(theme::colours().ink)
{
    setFixedSize(200, 22);                                   // With the distance to the text above.
    m_run->setStartValue(-0.4);
    m_run->setEndValue(1.0);
    m_run->setDuration(1100);
    m_run->setLoopCount(-1);
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment({ .4, 0.0 }, { .4, 1.0 }, { 1.0, 1.0 });
    m_run->setEasingCurve(curve);
    connect(m_run, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void ProgressLine::setColour(const QColor& colour)
{
    if (m_colour == colour) { return; }
    m_colour = colour;
    update();
}

void ProgressLine::showEvent(QShowEvent*)
{
    if (!motion::reduced()) { m_run->start(); }             // Otherwise a line that stands still, in the middle.
}

void ProgressLine::hideEvent(QHideEvent*)
{
    m_run->stop();
}

void ProgressLine::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QRectF line(0, height() - 4, width(), 4);
    theme::fillRounded(painter, line, 2, theme::colours().key);
    const double at = m_run->state() == QAbstractAnimation::Running ? m_run->currentValue().toDouble() : 0.3;
    const QRectF bar = QRectF(at * width(), line.top(), 0.4 * width(), 4) & line;
    theme::fillRounded(painter, bar, 2, m_colour);
}

/** The words and buttons. The ring of the keyboard's focus lies around a button, so its parent draws it. */
class PageState::Copy : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        for (const ShellButton* button : findChildren<ShellButton*>(Qt::FindDirectChildrenOnly)) { button->paintRing(painter); }
    }
};

PageState::PageState(QWidget* parent) : PageStateView(parent)
{
    const Theme& theme = theme::current();
    auto* content = new QWidget;
    m_scroll = new QuietScroll(content, true, this);
    m_row = new QHBoxLayout(content);
    m_row->setSpacing(16 - ShellButton::RingRoom);
    m_picture = new AppPicture(44, content);
    m_row->addWidget(m_picture, 0, Qt::AlignTop);

    m_copy = new Copy(content);
    auto* column = new QVBoxLayout(m_copy);
    column->setSpacing(0);
    m_row->addWidget(m_copy, 1);
    m_title = new Label(Text::Page, &Colours::ink, m_copy, true);
    m_body = new Label(Text::Body, &Colours::ink, m_copy);
    m_progress = new ProgressLine(m_copy);
    column->addWidget(m_title);
    column->addSpacing(6);
    column->addWidget(m_body);
    column->addWidget(m_progress);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 20, 0, 0);
    buttons->setSpacing(8);
    m_offer = new TextButton({}, ButtonLook::Main, m_copy);
    m_browser = new TextButton(QStringLiteral("Open in browser"), ButtonLook::Large, m_copy);
    for (TextButton* button : { m_offer, m_browser })
    {
        button->setRingAround();
        buttons->addWidget(button);
    }
    buttons->addStretch(1);
    column->addLayout(buttons);

    m_facts = new QWidget(m_copy);
    auto* facts = new QGridLayout(m_facts);
    facts->setContentsMargins(0, 28, 0, 0);
    facts->setSpacing(0);
    facts->setColumnMinimumWidth(0, theme.measure(72));
    facts->setColumnStretch(1, 1);
    m_facts->setMaximumWidth(theme.measure(72) + theme.measure(544));
    const auto fact = [&](int row, const QString& name, Label*& nameLabel, Label*& value)
    {
        nameLabel = new Label(Text::Small, &Colours::quiet, m_facts);
        nameLabel->setPlain(name);
        value = new Label(Text::Small, &Colours::ink, m_facts);
        for (Label* label : { nameLabel, value }) { label->setContentsMargins(0, 1, 0, 1); } // A little more air than in the panel.
        facts->addWidget(nameLabel, row, 0, Qt::AlignTop);
        facts->addWidget(value, row, 1);
    };
    fact(0, QStringLiteral("Error"), m_errorName, m_error);
    fact(1, QStringLiteral("Address"), m_addressName, m_address);
    column->addWidget(m_facts);
    column->addStretch(1);
    m_row->addStretch(0);
    for (Label* label : { m_title, m_body, m_error, m_address })
    {
        label->setMaximumWidth(theme.measure(544));
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        label->setSizePolicy(policy);
    }

    connect(m_offer, &QPushButton::clicked, this, &PageState::offerTaken);
    connect(m_browser, &QPushButton::clicked, this, &PageState::browserRequested);
}

void PageState::render(const PagePlaceholder& content)
{
    if (m_content == content && !m_title->text().isEmpty()) { return; }
    const bool isNew = m_content.title != content.title;
    m_content = content;
    using Offer = PagePlaceholder::Offer;
    m_picture->setVisible(content.service.has_value());
    // The heading's letters on the height of the picture; room for a ring on the left.
    m_copy->layout()->setContentsMargins(ShellButton::RingRoom, content.service ? 6 : 0, 0, 0);
    setMargins();
    if (content.service)
    {
        m_picture->setService(*content.service);
        m_progress->setColour(theme::current().appColour(*content.service));
    }
    m_title->setPlain(format::singleLine(content.title));
    m_body->setPlain(content.body.left(1000));
    m_body->setVisible(!content.body.isEmpty());
    m_progress->setVisible(content.busy);
    m_offer->setWord(content.offer == Offer::Add ? QStringLiteral("Add an app") : QStringLiteral("Try again now"));
    m_offer->setVisible(content.offer != Offer::None);
    m_browser->setVisible(content.offer == Offer::Retry && content.service);
    m_error->setPlain(format::singleLine(content.error));
    m_address->setPlain(format::singleLine(content.address));
    const bool says = !content.busy && content.offer == Offer::Retry;
    m_error->setVisible(says && !content.error.isEmpty());
    m_errorName->setVisible(says && !content.error.isEmpty());
    m_address->setVisible(says && !content.address.isEmpty());
    m_addressName->setVisible(says && !content.address.isEmpty());
    m_facts->setVisible(says && !(content.error.isEmpty() && content.address.isEmpty()));
    if (isNew) { Fade::appear(m_copy, theme::current().motion().move); }
}

void PageState::resizeEvent(QResizeEvent*)
{
    m_scroll->setGeometry(rect());
    setMargins();
}

void PageState::setMargins()
{
    const bool wide = width() >= 480;
    const int left = (wide ? 40 : 20) - (m_content.service ? 0 : ShellButton::RingRoom);
    m_row->setContentsMargins(left, wide ? 44 : 28, wide ? 32 : 12, 24);
}

void PageState::paintEvent(QPaintEvent*)
{
    QPainter(this).fillRect(rect(), theme::colours().group);
}

} // namespace hub
