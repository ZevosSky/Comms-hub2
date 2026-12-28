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

namespace
{
const QString OpenInBrowser = QStringLiteral("Open in browser");
}

ProgressLine::ProgressLine(const PageStateLook& look, QWidget* parent)
    : QWidget(parent), m_line(look.line), m_bar(look.bar), m_run(new QVariantAnimation(this)), m_colour(theme::colours().ink)
{
    setFixedSize(QSizeF(m_line.width(), look.beforeLine + m_line.height()).toSize()); // With the distance to the text above.
    m_run->setStartValue(-m_bar);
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
    const QRectF line(QPointF(0, height() - m_line.height()), m_line);
    theme::fillRounded(painter, line, 2, theme::colours().track);
    const double at = m_run->state() == QAbstractAnimation::Running ? m_run->currentValue().toDouble() : 0.3;
    const QRectF bar = QRectF(at * width(), line.top(), m_bar * width(), line.height()) & line;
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

PageState::PageState(const PageStateLook& look, QWidget* parent) : PageStateView(parent), m_look(look)
{
    const Theme& theme = theme::current();
    auto* content = new QWidget;
    m_scroll = new QuietScroll(content, true, this);
    m_row = new QHBoxLayout(content);
    m_row->setSpacing(16 - ShellButton::RingRoom);
    m_picture = new AppPicture(look.picture, content);
    m_row->addWidget(m_picture, 0, Qt::AlignTop);

    m_copy = new Copy(content);
    auto* column = new QVBoxLayout(m_copy);
    column->setSpacing(0);
    m_row->addWidget(m_copy, 1);
    m_title = new Label(Text::Page, &Colours::ink, m_copy, true);
    m_body = new Label(Text::Body, &Colours::ink, m_copy);
    m_progress = new ProgressLine(look, m_copy);
    column->addWidget(m_title);
    column->addSpacing(6);
    column->addWidget(m_body);
    column->addWidget(m_progress);

    m_buttons = new QHBoxLayout;
    m_buttons->setContentsMargins(0, 20, 0, 0);
    m_buttons->setSpacing(look.buttonGap);
    m_offer = new TextButton({}, ButtonLook::Main, m_copy);
    m_browser = new TextButton(OpenInBrowser, look.second, m_copy, Glyph::External);
    for (TextButton* button : { m_offer, m_browser })
    {
        button->setRingAround();
        m_buttons->addWidget(button, 0, Qt::AlignLeft);
    }
    m_buttons->addStretch(1);
    column->addLayout(m_buttons);

    m_facts = new QWidget(m_copy);
    auto* facts = new QGridLayout(m_facts);
    facts->setContentsMargins(0, 28, 0, 0);
    facts->setSpacing(0);
    facts->setColumnMinimumWidth(0, theme.measure(look.facts));
    facts->setColumnStretch(1, 1);
    m_facts->setMaximumWidth(theme.measure(look.facts) + theme.measure(look.textWidth));
    const int factAir = (look.factLine - theme.measures().smallLine) / 2; // More than in the panel.
    const auto fact = [&](int row, const QString& name, Label*& nameLabel, Label*& value)
    {
        nameLabel = new Label(Text::Small, &Colours::quiet, m_facts);
        nameLabel->setPlain(name);
        value = new Label(Text::Small, &Colours::ink, m_facts);
        for (Label* label : { nameLabel, value }) { label->setContentsMargins(0, factAir, 0, factAir); }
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
        label->setMaximumWidth(theme.measure(look.textWidth));
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Preferred); // Fixed would mean: never more lines than at full width.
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
    fit();
    m_error->setPlain(format::singleLine(content.error));
    m_address->setPlain(format::singleLine(content.address));
    const bool says = !content.busy && content.offer == Offer::Retry;
    m_error->setVisible(says && !content.error.isEmpty());
    m_errorName->setVisible(says && !content.error.isEmpty());
    m_address->setVisible(says && !content.address.isEmpty());
    m_addressName->setVisible(says && !content.address.isEmpty());
    m_facts->setVisible(says && !(content.error.isEmpty() && content.address.isEmpty()));
    if (isNew) { Fade::appear(m_copy, theme::current().motion().move, theme::current().motion().come); }
}

void PageState::resizeEvent(QResizeEvent*)
{
    m_scroll->setGeometry(rect());
    fit();
}

void PageState::fit()
{
    // What is wider than the page can't be scrolled into sight. So in a narrow one the buttons stand below each other, then the
    // picture goes, then the margins, and in the end the longest word gets a shorter one.
    constexpr int NarrowBelow = 480;
    constexpr int LeastMargin = 8;
    const int wide = width() - m_scroll->verticalScrollBar()->sizeHint().width();
    QMargins margins = width() >= NarrowBelow ? m_look.margins : m_look.narrowMargins;
    const auto room = [&] { return wide - margins.left() - margins.right(); };
    const int offer = m_offer->isHidden() ? 0 : m_offer->widthWithWord();
    m_browser->setWord(OpenInBrowser);
    const int browser = m_browser->isHidden() ? 0 : m_browser->widthWithWord();
    const int picture = m_picture->sizeHint().width() + m_row->spacing() + ShellButton::RingRoom;
    const bool isPictured = m_content.service && m_look.picture > 0 && room() - picture >= std::max(offer, browser);
    if (room() < std::max(offer, browser))
    {
        margins.setLeft(LeastMargin);
        margins.setRight(LeastMargin);
    }
    const bool isShort = room() < browser;
    if (isShort) { m_browser->setWord(QStringLiteral("Browser")); }
    m_browser->setTexts(OpenInBrowser, isShort ? OpenInBrowser : QString());
    const bool isBeside = offer + m_buttons->spacing() + m_browser->sizeHint().width() <= room() - (isPictured ? picture : 0);
    m_buttons->setDirection(isBeside ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    m_picture->setVisible(isPictured);
    // The heading's letters on the height of the picture; room for a ring on the left.
    m_copy->layout()->setContentsMargins(ShellButton::RingRoom, isPictured ? 6 : 0, 0, 0);
    m_row->setContentsMargins(margins - QMargins(isPictured ? 0 : ShellButton::RingRoom, 0, 0, 0));
}

void PageState::paintEvent(QPaintEvent*)
{
    QPainter(this).fillRect(rect(), theme::colours().group);
}

} // namespace hub
