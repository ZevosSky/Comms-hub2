/**
 * @file PageFrame.cpp
 * @brief Find bar, borrowed page, placeholders and status messages.
 */
#include "ui/PageFrame.h"

#include "ui/Format.h"

#include <QBoxLayout>
#include <QDeadlineTimer>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QStyle>
#include <QToolTip>

#include <algorithm>
#include <utility>

namespace hub
{

namespace
{

constexpr int SearchDelayMs = 180;
constexpr int InfoMs = 4000;
constexpr int ErrorMs = 10000;
constexpr int FadeMs = 180;
constexpr qsizetype MaximumMessages = 4;

qint64 monotonicMs()
{
    return QDeadlineTimer::current().deadline();
}

} // namespace

// ---- Find bar

FindBar::FindBar(HubActions& actions, const QString& serviceName, QWidget* parent) : QWidget(parent), m_actions(actions)
{
    setFixedHeight(40);
    const QString label = QStringLiteral("Find in ") + format::singleLine(serviceName, 80);
    m_input = new QLineEdit(this);
    m_input->setPlaceholderText(label);
    m_input->setAccessibleName(label);
    m_input->setProperty("findBar", QStringLiteral("true"));
    m_input->setMaximumWidth(320);
    m_input->setMinimumWidth(120);
    m_input->setMaxLength(500);
    m_input->installEventFilter(this);
    m_count = makeLabel(QString(), 0.85, theme::TextMuted, this);
    m_count->setMinimumWidth(70);
    m_previous = new IconButton(Glyph::Up, QStringLiteral("Previous match"), QStringLiteral("Previous (Shift+Enter)"), { 28, 28 }, this);
    m_next = new IconButton(Glyph::Down, QStringLiteral("Next match"), QStringLiteral("Next (Enter)"), { 28, 28 }, this);
    auto* close = new IconButton(Glyph::Close, QStringLiteral("Close find bar"), QStringLiteral("Close (Esc)"), { 28, 28 }, this);
    m_previous->setEnabled(false);
    m_next->setEnabled(false);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(34, 0, 10, 0);
    layout->setSpacing(6);
    layout->addWidget(m_input, 2);
    layout->addWidget(m_count);
    layout->addWidget(m_previous);
    layout->addWidget(m_next);
    layout->addWidget(close);
    layout->addStretch(1);

    m_delay.setSingleShot(true);
    m_delay.setInterval(SearchDelayMs);
    connect(&m_delay, &QTimer::timeout, this, [this] { search(true); });
    connect(m_input, &QLineEdit::textChanged, this, [this](const QString& text)
    {
        m_previous->setEnabled(!text.isEmpty());
        m_next->setEnabled(!text.isEmpty());
        if (text.isEmpty()) { setResult(0, -1); }
        m_delay.start();
    });
    connect(m_previous, &QPushButton::clicked, this, [this] { search(false); });
    connect(m_next, &QPushButton::clicked, this, [this] { search(true); });
    connect(close, &QPushButton::clicked, this, &FindBar::closeRequested);
}

void FindBar::focusInput()
{
    m_input->setFocus(Qt::ShortcutFocusReason);
    m_input->selectAll();
}

void FindBar::search(bool forward)
{
    m_delay.stop();
    m_actions.find(m_input->text(), forward);
}

void FindBar::setResult(int active, int total)
{
    const bool answered = total >= 0 && !m_input->text().isEmpty();
    const bool none = answered && total == 0;
    m_count->setText(!answered ? QString()
                     : none    ? QStringLiteral("No results")
                               : QStringLiteral("%1/%2").arg(active).arg(total));
    setStyleProperty(m_input, "problem", none ? QStringLiteral("error") : QString());
    if (none) { theme::announce(m_count, m_count->text(), false); }
}

void FindBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(0x0b, 0x14, 0x24));
    painter.fillRect(0, height() - 1, width(), 1, theme::withAlpha(theme::Line, 36));
    drawGlyph(painter, Glyph::Search, QRectF(12.0, (height() - 14.0) / 2.0, 14.0, 14.0), theme::TextFaint);
}

void FindBar::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier)
    {
        event->accept();
        emit closeRequested();
        return;
    }
    QWidget::keyPressEvent(event);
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
    return QWidget::eventFilter(watched, event);
}

// ---- Busy mark

BusyMark::BusyMark(QWidget* parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void BusyMark::showEvent(QShowEvent*)
{
    // Users who turned animations off get a still ring.
    if (style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) > 0) { m_timer.start(80, this); }
}

void BusyMark::hideEvent(QHideEvent*)
{
    m_timer.stop();
}

void BusyMark::timerEvent(QTimerEvent* event)
{
    if (event->timerId() != m_timer.timerId()) { return; }
    m_angle = (m_angle + 32) % 360;
    update();
}

void BusyMark::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF ring = QRectF(rect()).adjusted(2.5, 2.5, -2.5, -2.5);
    painter.setPen(QPen(theme::withAlpha(theme::Accent, 51), 3.0));
    painter.drawEllipse(ring);
    painter.setPen(QPen(theme::Accent, 3.0, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(ring, (90 - m_angle) * 16, 90 * 16);
}

// ---- Page area

PageArea::PageArea(HubActions& actions, const QString& emptyTitle, QWidget* parent)
    : QWidget(parent), m_actions(actions), m_emptyTitle(emptyTitle)
{
    setFocusPolicy(Qt::ClickFocus); // Not a Tab stop, but the place the focus rests while there is no page.
    refresh();
}

PageArea::~PageArea()
{
    releasePage();
}

void PageArea::releasePage()
{
    // Another window may already have taken the page; then it is no longer ours to touch.
    if (m_page && m_page->parentWidget() == this)
    {
        disconnect(m_page, nullptr, this, nullptr);
        hidePage();
        if (m_page) { m_page->setParent(nullptr); }
    }
    m_page.clear();
}

void PageArea::hidePage()
{
    // Qt would hand the focus to the next button, which then shows a focus ring and takes the user's Space key.
    const QWidget* focus = window()->focusWidget();
    const bool hadFocus = focus && (focus == m_page || m_page->isAncestorOf(focus));
    const QPointer<QWidget> page = std::exchange(m_page, nullptr); // Unknown for a moment, or focusInEvent() returns it.
    if (hadFocus) { setFocus(Qt::OtherFocusReason); }
    if (page) { page->hide(); }
    m_page = page;
}

void PageArea::focusInEvent(QFocusEvent* event)
{
    if (m_page && m_page->isVisibleTo(this)) { m_page->setFocus(event->reason()); }
}

void PageArea::showPage(QWidget* page)
{
    if (page != m_page || (page && page->parentWidget() != this))
    {
        releasePage();
        m_page = page;
        if (page)
        {
            page->setParent(this);
            page->setGeometry(rect());
            // The view can die on its own (a crashed renderer): fall back to the empty state, not to a hole.
            connect(page, &QObject::destroyed, this, [this] { refresh(); });
        }
    }
    m_placeholder.reset();
    refresh();
}

void PageArea::showPlaceholder(const PagePlaceholder& content)
{
    const bool empty = content.title.isEmpty() && content.body.isEmpty() && !content.busy;
    m_placeholder = empty ? std::nullopt : std::optional(content);
    refresh();
}

void PageArea::render(const HubSnapshot& snapshot)
{
    const auto shown = [](const ServiceRow& row) { return row.service.enabled; };
    const bool hasApps = std::any_of(snapshot.services.begin(), snapshot.services.end(), shown);
    const bool hasHidden = !std::all_of(snapshot.services.begin(), snapshot.services.end(), shown);
    if (hasApps == m_hasApps && hasHidden == m_hasHiddenApps) { return; }
    m_hasApps = hasApps;
    m_hasHiddenApps = hasHidden;
    refresh();
}

PageArea::Content PageArea::content() const
{
    if (!m_hasApps)
    {
        return { QStringLiteral("Welcome"), QStringLiteral("No apps yet"),
                 m_hasHiddenApps ? QStringLiteral("Add a web app, or restore a hidden one from Settings.")
                                 : QStringLiteral("Add the web apps you message with, like Gmail, Slack or Discord."),
                 QStringLiteral("Add an app"), false, true };
    }
    if (m_placeholder)
    {
        return { QString(), format::singleLine(m_placeholder->title), m_placeholder->body.left(1000),
                 format::singleLine(m_placeholder->actionLabel, 60), m_placeholder->busy, false };
    }
    return { QStringLiteral("No app selected"), m_emptyTitle,
             QStringLiteral("Each app keeps its own sign-in and can be reopened anytime."), QString(), false, false };
}

void PageArea::refresh()
{
    if (m_page && m_hasApps && !m_placeholder)
    {
        if (m_card)
        {
            m_card->hide();
            m_card->deleteLater(); // Its button may have started this.
            m_card.clear();
        }
        if (m_page->parentWidget() == this)
        {
            m_page->show();
            if (window()->focusWidget() == this) { m_page->setFocus(Qt::OtherFocusReason); }
        }
        return;
    }
    if (m_page && m_page->parentWidget() == this && !m_page->isHidden()) { hidePage(); }
    const Content next = content();
    if (m_card && next == m_shown) { return; }
    if (m_card)
    {
        m_card->hide();
        m_card->deleteLater();
    }
    m_shown = next;

    auto* card = new QWidget(this);
    auto* outer = new QVBoxLayout(card);
    outer->setContentsMargins(40, 40, 40, 40);
    outer->setSpacing(10);
    outer->addStretch(1);
    const auto add = [card, outer](QLabel* label)
    {
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
        label->setMaximumWidth(480);
        label->setMinimumWidth(std::min(480, label->fontMetrics().horizontalAdvance(label->text()) + 4));
        outer->addWidget(label, 0, Qt::AlignHCenter);
    };
    if (next.busy) { outer->addWidget(new BusyMark(card), 0, Qt::AlignHCenter); }
    if (!next.eyebrow.isEmpty()) { add(makeEyebrow(next.eyebrow, theme::Accent, card)); }
    if (!next.title.isEmpty()) { add(makeLabel(next.title, 1.5, theme::Text, card, QFont::DemiBold)); }
    if (!next.body.isEmpty()) { add(makeLabel(next.body, 1.0, theme::TextMuted, card)); }
    if (!next.action.isEmpty())
    {
        QPushButton* button = makeButton(next.action, "primary", card);
        connect(button, &QPushButton::clicked, this, [this, adds = next.adds]
        {
            if (adds) { emit addRequested(); }
            else { m_actions.reload(false); }
        });
        outer->addSpacing(6);
        outer->addWidget(button, 0, Qt::AlignHCenter);
    }
    outer->addStretch(1);
    card->setGeometry(rect());
    card->show();
    m_card = card;
    update();
    theme::announce(card, next.title, false);
}

void PageArea::resizeEvent(QResizeEvent*)
{
    if (m_page && m_page->parentWidget() == this) { m_page->setGeometry(rect()); }
    if (m_card) { m_card->setGeometry(rect()); }
}

void PageArea::paintEvent(QPaintEvent*)
{
    if (!m_card) { return; }
    QPainter painter(this);
    QLinearGradient background(0, 0, 0, height());
    background.setColorAt(0.0, QColor(0x0a, 0x11, 0x1e));
    background.setColorAt(1.0, QColor(0x0d, 0x16, 0x26));
    painter.fillRect(rect(), background);
}

// ---- Status pill

StatusPill::StatusPill(QWidget* parent) : QWidget(parent)
{
    setFont(theme::font(0.88));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_action = makeButton(QString(), "message", this);
    m_action->hide();
    connect(m_action, &QPushButton::clicked, this, [this]
    {
        const StatusAction action = m_drawn.action;
        removeAt(currentIndex()); // First: what runs may show the next message.
        if (action.run) { action.run(); }
    });
    m_dismiss = new IconButton(Glyph::Close, QStringLiteral("Dismiss message"), QStringLiteral("Dismiss"), { 20, 20 }, this);
    m_dismiss->hide();
    connect(m_dismiss, &QPushButton::clicked, this, [this] { removeAt(currentIndex()); });
    m_expiry.setSingleShot(true);
    connect(&m_expiry, &QTimer::timeout, this, &StatusPill::expire);
    m_fade.setDuration(FadeMs);
    m_fade.setStartValue(1.0);
    m_fade.setEndValue(0.0);
    connect(&m_fade, &QVariantAnimation::valueChanged, this, [this] { update(); });
    connect(&m_fade, &QVariantAnimation::finished, this, [this]
    {
        m_drawn = {};
        update();
    });
}

QSize StatusPill::sizeHint() const
{
    return { 160, 26 };
}

qsizetype StatusPill::currentIndex() const
{
    for (qsizetype index = m_messages.size() - 1; index >= 0; --index)
    {
        if (m_messages.at(index).tone == Tone::Error) { return index; }
    }
    return m_messages.size() - 1;
}

QString StatusPill::text() const
{
    const qsizetype index = currentIndex();
    return index < 0 ? QString() : m_messages.at(index).text;
}

void StatusPill::showMessage(const QString& text, Tone tone, const StatusAction& action)
{
    const QString line = format::singleLine(text);
    if (line.isEmpty()) { return; }
    m_messages.removeIf([&](const Message& message) { return message.text == line && message.tone == tone; });
    const bool lasting = tone == Tone::Error || !action.label.isEmpty();
    m_messages.append({ line, tone, action, monotonicMs() + (lasting ? ErrorMs : InfoMs) });
    if (m_messages.size() > MaximumMessages) { m_messages.removeFirst(); }
    refresh();
    theme::announce(this, line, tone == Tone::Error);
}

void StatusPill::removeAt(qsizetype index)
{
    if (index < 0 || index >= m_messages.size()) { return; }
    m_messages.removeAt(index);
    refresh();
}

void StatusPill::expire()
{
    const qint64 now = monotonicMs();
    m_messages.removeIf([now](const Message& message) { return message.expiresAt <= now; });
    refresh();
}

void StatusPill::refresh()
{
    const qsizetype index = currentIndex();
    if (index < 0)
    {
        m_expiry.stop();
        m_dismiss->hide();
        m_action->hide();
        const bool animated = style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this) > 0;
        if (animated && isVisible() && !m_drawn.text.isEmpty()) { m_fade.start(); }
        else { m_drawn = {}; }
        update();
        return;
    }
    m_fade.stop();
    m_drawn = m_messages.at(index);
    qint64 next = m_drawn.expiresAt;
    for (const Message& message : std::as_const(m_messages)) { next = std::min(next, message.expiresAt); }
    m_expiry.start(static_cast<int>(std::max<qint64>(1, next - monotonicMs())));
    const bool offers = !m_drawn.action.label.isEmpty();
    m_dismiss->setVisible(offers || m_drawn.tone == Tone::Error);
    m_action->setText(format::menuText(m_drawn.action.label));
    m_action->resize(m_action->sizeHint().width(), 20);
    m_action->setVisible(offers);
    placeControls();
    update();
}

void StatusPill::placeControls()
{
    const QRect pill = pillRect();
    m_dismiss->move(pill.right() - 22, pill.top() + 3);
    m_action->move(m_dismiss->x() - 4 - m_action->width(), pill.top() + 3);
}

int StatusPill::controlsWidth() const
{
    const int dismiss = m_dismiss->isHidden() ? 0 : 16;
    return dismiss + (m_action->isHidden() ? 0 : m_action->width() + 10);
}

QRect StatusPill::pillRect() const
{
    const int wanted = fontMetrics().horizontalAdvance(m_drawn.text) + 24 + controlsWidth();
    const int pillWidth = std::min(wanted, width());
    return { (width() - pillWidth) / 2, (height() - 26) / 2, pillWidth, 26 };
}

bool StatusPill::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip)
    {
        auto* help = static_cast<QHelpEvent*>(event);
        if (!m_messages.isEmpty() && pillRect().contains(help->pos()))
        {
            QToolTip::showText(help->globalPos(), format::toolTip(m_drawn.text), this);
        }
        else { event->ignore(); }
        return true;
    }
    return QWidget::event(event);
}

void StatusPill::resizeEvent(QResizeEvent*)
{
    if (!m_messages.isEmpty()) { placeControls(); }
}

void StatusPill::paintEvent(QPaintEvent*)
{
    if (m_drawn.text.isEmpty()) { return; }
    QPainter painter(this);
    if (m_messages.isEmpty()) { painter.setOpacity(m_fade.currentValue().toDouble()); }
    const bool error = m_drawn.tone == Tone::Error;
    const QRect pill = pillRect();
    theme::paintPanel(painter, QRectF(pill), 12.5, error ? QColor(0x3a, 0x15, 0x26) : QColor(0x0d, 0x26, 0x3a),
                      error ? QColor(0x8a, 0x26, 0x40) : QColor(0x2a, 0x4d, 0x66));
    painter.setPen(error ? QColor(0xfe, 0xcd, 0xd3) : QColor(0xdb, 0xea, 0xfe));
    const QRect textRect = pill.adjusted(12, 0, -10 - controlsWidth(), 0);
    painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                     fontMetrics().elidedText(m_drawn.text, Qt::ElideRight, textRect.width()));
}

// ---- Page frame

PageFrame::PageFrame(HubActions& actions, const QString& emptyTitle, QWidget* parent) : QWidget(parent), m_actions(actions)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    // Over the page and not in the sidebar, which may be closed: a copy of the app's sign-in page must not pass for it.
    m_elsewhere = makeLabel(QString(), 0.9, theme::Warn, this);
    m_elsewhere->setContentsMargins(16, 5, 16, 5);
    m_elsewhere->setWordWrap(true);
    QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    m_elsewhere->setSizePolicy(policy);
    m_elsewhere->hide();
    layout->addWidget(m_elsewhere);
    m_area = new PageArea(actions, emptyTitle, this);
    layout->addWidget(m_area, 1);
}

void PageFrame::render(const HubSnapshot& snapshot)
{
    const ServiceRow* active = snapshot.find(snapshot.activeId);
    const bool usable = active && active->service.enabled;
    m_activeName = usable ? active->service.name : QString();
    const QString id = usable ? active->service.id : QString();
    if (id != m_activeId)
    {
        m_activeId = id;
        if (m_find)
        {
            removeFind(); // Another page is showing already, so there is no highlight of ours left to clear.
        }
    }
    const bool elsewhere = usable && active->pageIsForeign;
    if (elsewhere)
    {
        // The same host without encryption is another site as well.
        const QString scheme = active->pageOrigin.scheme() == QLatin1String("https") ? QString() : QStringLiteral("http://");
        m_elsewhere->setText(QStringLiteral("This page is on %1, which is not part of %2's own site.")
                                 .arg(scheme + format::shortHost(active->pageOrigin), format::singleLine(m_activeName)));
    }
    m_elsewhere->setVisible(elsewhere);
    m_area->render(snapshot);
}

void PageFrame::openFind()
{
    if (m_activeId.isEmpty()) { return; }
    if (!m_find)
    {
        m_find = new FindBar(m_actions, m_activeName, this);
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, m_find);
        connect(m_find, &FindBar::closeRequested, this, &PageFrame::closeFind);
        emit findToggled(true);
    }
    m_find->show();
    m_find->focusInput();
}

void PageFrame::closeFind()
{
    if (!m_find) { return; }
    removeFind();
    m_actions.find(QString(), true);
}

void PageFrame::removeFind()
{
    m_area->setFocus(Qt::OtherFocusReason); // Passes it on to the page.
    m_find->hide();
    m_find->deleteLater(); // One of its own controls may have closed it.
    m_find.clear();
    emit findToggled(false);
}

void PageFrame::setFindResult(int active, int total)
{
    if (m_find) { m_find->setResult(active, total); }
}

} // namespace hub
