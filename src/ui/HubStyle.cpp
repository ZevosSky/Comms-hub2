/**
 * @file HubStyle.cpp
 * @brief See HubStyle.h.
 */
#include "ui/HubStyle.h"

#include "boxes/Corners.h"
#include "boxes/Sheet.h"
#include "core/Geometry.h"
#include "ui/Icons.h"
#include "ui/MenuGround.h"
#include "ui/Motion.h"
#include "ui/Theme.h"
#include "ui/Views.h"
#include "ui/controls/Button.h"
#include "ui/window/PageFrame.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QStyleFactory>
#include <QStyleOption>
#include <QToolTip>

#include <algorithm>
#include <optional>

namespace hub
{

namespace
{

constexpr int TipDelayMs = 350;
constexpr int TipWidth = 320;
constexpr int TipGap = 10;                                  // Between a tile of the rail and its tooltip.

/** Qt's tooltip is a private class. */
bool isTip(const QWidget* widget) { return widget->inherits("QTipLabel"); }

/** Everywhere else the call is ignored with a warning, and a compositor of Wayland moves the windows itself. */
bool canFadeWindows()
{
    const QString platform = QGuiApplication::platformName();
    return platform == QLatin1String("windows") || platform == QLatin1String("xcb");
}

/** Lets a window appear, a sheet with a small movement `from` beside its place. It is there and not on the screen yet. */
void arrive(QWidget& window, int milliseconds, QPoint from)
{
    if (!canFadeWindows()) { return; }
    const QString name = QStringLiteral("arrival");
    delete window.findChild<Tween*>(name, Qt::FindDirectChildrenOnly); // Closed and opened again before it had arrived.
    // The place is noted here: X11 has another one to report for a moment while the window opens.
    auto* way = new Tween(&window, [&window, place = window.pos(), from](double share) mutable
    {
        window.setWindowOpacity(share);
        // Of a see-through window Qt hands on only the new opacity. Wine ignores that, and it would never be seen there.
        if (window.testAttribute(Qt::WA_TranslucentBackground)) { window.update(); }
        if (QGuiApplication::mouseButtons() != Qt::NoButton) { from = {}; } // The user may already be moving it.
        if (!from.isNull()) { window.move(place + (QPointF(from) * (1.0 - share)).toPoint()); }
    });
    way->setObjectName(name);
    way->jump(1);
    way->jump(0);
    way->go(1, milliseconds, !from.isNull() ? theme::current().motion().out : QEasingCurve(QEasingCurve::Linear));
}

/** Watches menus and tooltips. These are not wider than a paragraph, and stand beside a tile of the rail or the dock. */
class Popups : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        auto* widget = static_cast<QWidget*>(watched);
        const bool tip = isTip(widget);
        switch (event->type())
        {
        case QEvent::ToolTip:
            if (!qobject_cast<ShellButton*>(widget) || widget->toolTip().isEmpty()) { break; }
            m_tile = widget;
            QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(), widget->toolTip(), widget);
            m_tile = nullptr;
            return true;
        case QEvent::Show:
            if (tip)
            {
                fit(static_cast<QLabel&>(*widget));
                if (m_tile) { placeBeside(*widget); }
            }
            shape(*widget);
            if (widget->isWindow()) { arrive(*widget, theme::current().motion().quick, {}); }
            break;
        // The one that is still there gets another text and another place.
        case QEvent::Resize:
            if (tip && widget->isVisible()) { fit(static_cast<QLabel&>(*widget)); }
            shape(*widget);
            break;
        case QEvent::Move: if (tip && widget->isVisible() && m_tile) { placeBeside(*widget); } break;
        default: break;
        }
        return false;
    }

private:
    static void shape(QWidget& popup)
    {
        const Measures& measures = theme::measures();
        if (qobject_cast<QMenu*>(&popup) && theme::current().drawsMenus())
        {
            // Without a compositor the room for the shadow would be black.
            if (blendsWithScreen()) { popup.clearMask(); }
            else { cutCorners(popup, int(measures.groundRadius), {}, MenuGround::body(popup).toRect()); }
        }
        else if (qobject_cast<QMenu*>(&popup)) { cutCorners(popup, int(measures.groundRadius)); }
        else if (isTip(&popup)) { cutCorners(popup, int(measures.commandRadius)); }
    }

    static void fit(QLabel& tip)
    {
        const int most = theme::current().measure(TipWidth);
        if (tip.width() <= most) { return; }
        tip.setWordWrap(true);
        tip.resize(most, tip.heightForWidth(most));
        const QRect room = tip.screen()->availableGeometry();
        tip.move(std::min(tip.x(), room.right() - most), std::min(tip.y(), room.bottom() - tip.height()));
    }

    void placeBeside(QWidget& tip) const
    {
        const QRect tile(m_tile->mapToGlobal(QPoint(0, 0)), m_tile->size());
        const QRect room = m_tile->screen()->availableGeometry();
        const bool right = tile.center().x() < room.center().x();
        const QPoint place(right ? tile.right() + 1 + TipGap : tile.left() - TipGap - tip.width(),
                           std::clamp(tile.top() + (tile.height() - tip.height()) / 2, room.top(), std::max(room.top(), room.bottom() - tip.height())));
        if (tip.pos() != place) { tip.move(place); }
    }

    QWidget* m_tile = nullptr;                              ///< Only during a call of QToolTip::showText().
};

ControlState stateOf(const QStyleOption& option)
{
    const bool enabled = option.state & QStyle::State_Enabled;
    return { .enabled = enabled, .over = enabled && (option.state & QStyle::State_MouseOver), .down = bool(option.state & QStyle::State_Sunken),
             .focus = (option.state & QStyle::State_HasFocus) && (option.state & QStyle::State_KeyboardFocusChange) };
}

constexpr int TabGap = 4;
constexpr int SheetOverlap = 10;                            // Of a sheet that a page asked for over the bar above the page. Its signs stay whole.

/** Where a sheet stands is the theme's business: in the middle of its window, or at the page it is about. */
std::optional<QPoint> placeOf(const Sheet& sheet)
{
    const QWidget* over = sheet.parentWidget() ? sheet.parentWidget()->window() : nullptr;
    if (!over || !over->isVisible() || sheet.isFramed()) { return std::nullopt; }
    const auto* page = over->findChild<const PageFrame*>();
    const QRect area = page ? QRect(page->mapToGlobal(QPoint(0, 0)), page->size()) : over->geometry();
    const QRect screen = over->screen()->availableGeometry();
    QPoint place = theme::current().sheetPosition(sheet.size(), over->geometry(), area, screen);
    if (sheet.isAskedByPage() && page) { place.setY(std::max(screen.top(), std::min(place.y(), area.top() - SheetOverlap))); }
    return place;
}

/** One that has got higher does not hang out of its window: it goes up as far as it would have opened now. */
void keepInPlace(Sheet& sheet)
{
    const std::optional<QPoint> place = placeOf(sheet);
    const bool isMoved = !place || sheet.x() != place->x(); // The user has put it somewhere else.
    if (!isMoved && sheet.y() > place->y() && sheet.geometry().bottom() > sheet.parentWidget()->window()->geometry().bottom()) { sheet.move(*place); }
}

const Warmth* warmthOf(const QWidget* button)
{
    return button ? button->findChild<Warmth*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

ButtonLook lookOf(const QStyleOptionButton& button)
{
    return button.features & QStyleOptionButton::DefaultButton ? ButtonLook::Main : ButtonLook::Large;
}

} // namespace

HubStyle::HubStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
    // They paint over a copy of the screen, which does not go with round corners. What appears here does it by itself.
    for (const Qt::UIEffect effect : { Qt::UI_FadeMenu, Qt::UI_AnimateMenu, Qt::UI_FadeTooltip, Qt::UI_AnimateTooltip }) { QApplication::setEffectEnabled(effect, false); }
    m_popups = new Popups(this);
}

void HubStyle::polish(QWidget* widget)
{
    QProxyStyle::polish(widget);
    auto* const menu = qobject_cast<QMenu*>(widget);
    if (menu || isTip(widget))
    {
        if (menu && !menu->findChild<MenuGround*>(QString(), Qt::FindDirectChildrenOnly)) { new MenuGround(*menu); }
        // Both come here before they have a window, and after a change of the look a second time.
        if (!widget->testAttribute(Qt::WA_WState_Created))
        {
            widget->overrideWindowFlags(widget->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
            widget->setAttribute(Qt::WA_TranslucentBackground);
        }
        widget->installEventFilter(m_popups);
    }
    else if (auto* sheet = qobject_cast<Sheet*>(widget))
    {
        disconnect(sheet, nullptr, this, nullptr); // After a change of the look it comes here again.
        connect(sheet, &Sheet::arriving, this, [sheet]
        {
            const Motion& motion = theme::current().motion();
            if (const std::optional<QPoint> place = placeOf(*sheet)) { sheet->move(*place); }
            arrive(*sheet, motion.move, sheet->isFramed() ? QPoint() : motion.sheet);
        });
        connect(sheet, &Sheet::grown, this, [sheet] { keepInPlace(*sheet); });
    }
    else if (auto* button = qobject_cast<QPushButton*>(widget); button && !qobject_cast<ShellButton*>(widget))
    {
        if (!warmthOf(button)) { (new Warmth(button))->setParent(button); }
    }
    else if (button)
    {
        if (button->isWindow()) { widget->installEventFilter(m_popups); } // The handle of the folded dock.
        for (const QWidget* parent = widget->parentWidget(); parent; parent = parent->parentWidget())
        {
            if (qobject_cast<const RailView*>(parent) || qobject_cast<const DockStripView*>(parent)) { widget->installEventFilter(m_popups); }
        }
    }
}

void HubStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
{
    if (element == PE_IndicatorMenuCheckMark)
    {
        drawGlyph(*painter, Glyph::Check, option->rect, theme::colours().ink);
        return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void HubStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
{
    if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option); element == CE_TabBarTab && tab)
    {
        ControlState state = stateOf(*tab);
        state.chosen = tab->state & QStyle::State_Selected;
        theme::current().paintTab(*painter, tab->rect.adjusted(0, 0, -TabGap, 0), tab->text, state);
        return;
    }
    const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
    if (element != CE_PushButton || !button)
    {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    const Theme& theme = theme::current();
    const ButtonLook look = lookOf(*button);
    ControlState state = stateOf(*button);
    if (const Warmth* warmth = warmthOf(widget)) { state.warmth = warmth->value(); }
    theme.paintButton(*painter, button->rect, look, state);
    painter->save();
    painter->setFont(theme.buttonFont(look));
    painter->setPen(theme.buttonText(look, state));
    painter->drawText(button->rect, Qt::AlignCenter | Qt::TextSingleLine | Qt::TextShowMnemonic | Qt::TextHideMnemonic, button->text);
    painter->restore();
}

QSize HubStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size, const QWidget* widget) const
{
    if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option); type == CT_TabBarTab && tab)
    {
        // As wide as when it is chosen, so that nothing moves then.
        return { QFontMetrics(theme::current().tabFont(true)).horizontalAdvance(tab->text) + 2 * theme::current().measure(8) + TabGap, theme::current().measure(28) };
    }
    const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
    if (type != CT_PushButton || !button) { return QProxyStyle::sizeFromContents(type, option, size, widget); }
    if (qobject_cast<const ShellButton*>(widget)) { return size; } // Ours know their own.
    const Theme& theme = theme::current();
    // Wide enough for the semibold word of the default button, for the same reason.
    const int text = QFontMetrics(theme.font(Text::Body, true)).size(Qt::TextShowMnemonic, button->text).width();
    return { std::max(theme.measure(72), text + 2 * theme.measure(16)), theme.measure(theme.measures().button) };
}

int HubStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const
{
    // The chosen tab doesn't stand out of the row, and a pressed one doesn't move.
    if (metric == PM_TabBarTabShiftHorizontal || metric == PM_TabBarTabShiftVertical || metric == PM_TabBarTabOverlap || metric == PM_TabBarBaseOverlap) { return 0; }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

int HubStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* answer) const
{
    switch (hint)
    {
    case SH_ToolTip_WakeUpDelay: return TipDelayMs;
    case SH_ToolTip_FallAsleepDelay: return 2 * TipDelayMs;
    case SH_DialogButtonLayout: return QDialogButtonBox::GnomeLayout; // Cancel, then what is done.
    default: return QProxyStyle::styleHint(hint, option, widget, answer);
    }
}

} // namespace hub
