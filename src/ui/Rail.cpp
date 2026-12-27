/**
 * @file Rail.cpp
 * @brief The main window's app rail.
 */
#include "ui/Rail.h"

#include <QBoxLayout>
#include <QPainter>

namespace hub
{

namespace
{

/** The product mark at the top of the rail. */
class BrandBadge : public QWidget
{
public:
    explicit BrandBadge(QWidget* parent) : QWidget(parent)
    {
        setFixedSize(46, 46);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        QLinearGradient blue(0, 0, width(), height());
        blue.setColorAt(0.0, theme::AccentStrong);
        blue.setColorAt(1.0, theme::AccentDeep);
        theme::paintPanel(painter, QRectF(rect()), 15.0, blue, QColor());
        drawGlyph(painter, Glyph::Brand, QRectF(9.0, 9.0, 28.0, 28.0), QColor(0xef, 0xf6, 0xff));
    }
};

} // namespace

Rail::Rail(HubActions& actions, QWidget* parent) : QWidget(parent)
{
    setFixedWidth(theme::RailWidth);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 14, 1, 14);
    column->setSpacing(10);
    column->addWidget(new BrandBadge(this), 0, Qt::AlignHCenter);

    auto* content = new QWidget;
    auto* stack = new QVBoxLayout(content);
    stack->setContentsMargins(0, 0, 0, 4);
    stack->setSpacing(6);
    m_list = new ServiceList(ServiceList::Look::Rail, actions, content);
    auto* add = new IconButton(Glyph::Plus, QStringLiteral("Add app"), QStringLiteral("Add app"), { 52, 52 }, content,
                               IconButton::Look::TileAdd);
    stack->addWidget(m_list);
    stack->addWidget(add, 0, Qt::AlignHCenter);
    stack->addStretch(1);
    auto* scroller = new IconScroller(content, this);
    column->addWidget(scroller, 1);

    m_settings = new IconButton(Glyph::Settings, QString(), QString(), { 52, 52 }, this, IconButton::Look::Tile);
    column->addWidget(m_settings, 0, Qt::AlignHCenter);
    setSidebarOpen(false);

    connect(m_list, &ServiceList::activated, this, [&actions](const QString& id) { actions.selectService(id); });
    connect(m_list, &ServiceList::editRequested, this, &Rail::editRequested);
    connect(m_list, &ServiceList::revealRequested, scroller,
            [this, scroller](const QRect& area) { scroller->reveal(area.translated(m_list->pos())); });
    connect(add, &QPushButton::clicked, this, &Rail::addRequested);
    connect(m_settings, &QPushButton::clicked, this, &Rail::settingsToggled);
}

void Rail::render(const HubSnapshot& snapshot)
{
    m_list->render(snapshot);
}

void Rail::setSidebarOpen(bool open)
{
    m_settings->setHighlighted(open);
    m_settings->setTexts(open ? QStringLiteral("Hide settings") : QStringLiteral("Show settings"),
                         open ? QStringLiteral("Hide settings (Ctrl+,)") : QStringLiteral("Show settings (Ctrl+,)"));
}

void Rail::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::RailBase);
    painter.fillRect(width() - 1, 0, 1, height(), theme::withAlpha(theme::Line, 26));
}

} // namespace hub
