/**
 * @file Theme.cpp
 * @brief The shared default of every theme: shapes, the style of Qt's own widgets, and which widgets draw the views.
 */
#include "ui/Theme.h"

#include "ui/Icons.h"
#include "ui/RailModel.h"
#include "ui/dialogs/AppForm.h"
#include "ui/dock/BubbleBar.h"
#include "ui/dock/DockStrip.h"
#include "ui/panel/ListPanel.h"
#include "ui/window/FindBar.h"
#include "ui/window/PageState.h"
#include "ui/window/Rail.h"
#include "ui/window/TitleBar.h"

#include <QAccessible>
#include <QApplication>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace hub
{

// ----------------------------------------------------------------------------------------------------------- helpers

namespace theme
{

QColor withAlpha(QColor color, double alpha)
{
    color.setAlphaF(float(alpha));
    return color;
}

QColor mix(const QColor& base, const QColor& over, double share)
{
    const auto part = [share](int a, int b) { return int(std::lround(a + (b - a) * share)); };
    return { part(base.red(), over.red()), part(base.green(), over.green()), part(base.blue(), over.blue()) };
}

QColor warmed(const ControlState& state, const QColor& rest, const QColor& over, const QColor& down)
{
    const double warmth = state.warmth >= 0.0 ? state.warmth : state.down ? 2.0 : state.over ? 1.0 : 0.0;
    const QColor& from = warmth <= 1.0 ? rest : over;
    const QColor& to = warmth <= 1.0 ? over : down;
    const double share = warmth <= 1.0 ? warmth : warmth - 1.0;
    return withAlpha(mix(from, to, share), from.alphaF() + (to.alphaF() - from.alphaF()) * share);
}

void fillRounded(QPainter& painter, const QRectF& rect, double radius, const QColor& colour)
{
    if (!colour.isValid() || colour.alpha() == 0 || rect.isEmpty()) { return; }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colour);
    const double limit = std::min(rect.width(), rect.height()) / 2.0;
    painter.drawRoundedRect(rect, std::min(radius, limit), std::min(radius, limit));
    painter.restore();
}

void announce(QWidget* source, const QString& text, bool urgent)
{
    if (!QAccessible::isActive() || text.isEmpty()) { return; }
    QAccessibleAnnouncementEvent event(source, text);
    event.setPoliteness(urgent ? QAccessible::AnnouncementPoliteness::Assertive
                               : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&event);
}

} // namespace theme

namespace
{

QEasingCurve bezier(QPointF first, QPointF second)
{
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment(first, second, { 1.0, 1.0 });
    return curve;
}

} // namespace

// ------------------------------------------------------------------------------------------------------------- tokens

Theme::Theme(const Setting& setting) : m_setting(setting)
{
    m_motion.out = bezier({ .2, .8 }, { .2, 1.0 });
    m_motion.in = bezier({ .5, 0.0 }, { .9, .4 });
}

Theme::~Theme() = default;

int Theme::measure(double pixels) const
{
    return int(std::lround(pixels * m_setting.textScale));
}

int Theme::line(Text text) const
{
    return measure(text == Text::Small ? m_measures.smallLine : text == Text::Title ? m_measures.titleLine
                   : text == Text::Page ? m_measures.pageLine : m_measures.line);
}

int Theme::titleBarHeight() const
{
    return std::max(m_measures.titleBar, 2 * measure(17) + 2);
}

int Theme::findBarHeight() const
{
    return std::max(m_measures.findBar, measure(m_measures.field) + 4);
}

QFont Theme::font(Text text, bool strong) const
{
    const int size = text == Text::Small ? m_measures.small : text == Text::Title ? m_measures.title
                   : text == Text::Page ? m_measures.page : m_measures.body;
    QFont font;
    // The second names are what Windows and other systems have, should the first ever be missing.
    font.setFamilies({ QStringLiteral("Hanken Grotesk"), QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans"), QStringLiteral("sans-serif") });
    font.setPixelSize(measure(size));
    font.setWeight(strong ? QFont::DemiBold : QFont::Normal);
    font.setFeature(QFont::Tag("tnum"), 1);
    font.setHintingPreference(QFont::PreferVerticalHinting); // Letters stand where the font wants them, not on whole pixels.
    if (text == Text::Title || text == Text::Page) { font.setLetterSpacing(QFont::PercentageSpacing, text == Text::Page ? 98.8 : 99.5); }
    return font;
}

QStringList Theme::fontFiles() const
{
    return { QStringLiteral(":/fonts/HankenGrotesk-Regular.ttf"), QStringLiteral(":/fonts/HankenGrotesk-SemiBold.ttf") };
}

QColor Theme::appColour(const Service& service) const
{
    struct Known { QLatin1StringView icon; QRgb colour; };
    static constexpr Known Apps[] = {
        { QLatin1StringView("gmail"), 0xffd9691e }, { QLatin1StringView("calendar"), 0xff2d70dc }, { QLatin1StringView("tasks"), 0xff1f8a80 },
        { QLatin1StringView("discord"), 0xff5865f2 }, { QLatin1StringView("messenger"), 0xff1e8fe0 }, { QLatin1StringView("slack"), 0xffa8488a },
        { QLatin1StringView("teams"), 0xff6f6adf },
    };
    static constexpr QRgb Others[] = { 0xffa8831a, 0xff5f8a30, 0xff8a6a52, 0xff5f7f98, 0xffb05f85, 0xff4d7a5f };
    const QStringView icon = QStringView(service.icon).mid(service.icon.startsWith(QStringLiteral("builtin:")) ? 8 : 0);
    for (const Known& app : Apps) { if (icon == app.icon) { return QColor(app.colour); } }
    uint sum = 0;
    for (const QChar character : service.name) { sum = sum * 31 + character.unicode(); }
    return QColor(Others[sum % std::size(Others)]);
}

IconLook Theme::iconLook(bool resting) const
{
    return resting ? IconLook { .saturation = .35, .opacity = m_setting.dark ? .68 : .5 } : IconLook {};
}

// ------------------------------------------------------------------------------------------------------- small shapes

void Theme::paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const
{
    const double radius = look == ButtonLook::Command ? m_measures.commandRadius : m_measures.buttonRadius;
    QColor ground;
    switch (look)
    {
    case ButtonLook::Main:
        ground = !state.enabled ? m_colours.over
               : theme::warmed(state, m_colours.ink, theme::mix(m_colours.frame, m_colours.ink, .86), theme::mix(m_colours.frame, m_colours.ink, .74));
        break;
    case ButtonLook::Sign:
        if (state.chosen) { ground = m_colours.chosen; }
        else if (state.enabled) { ground = theme::warmed(state, theme::withAlpha(m_colours.key, 0), m_colours.key, m_colours.keyOver); }
        break;
    case ButtonLook::Command:
    case ButtonLook::Large:
        ground = !state.enabled ? m_colours.over : theme::warmed(state, m_colours.key, m_colours.keyOver, m_colours.keyDown);
        break;
    }
    theme::fillRounded(painter, rect, radius, ground);
    if (!state.focus) { return; }
    if (look != ButtonLook::Main || !state.enabled) { paintFocus(painter, rect, radius); return; }
    // The ring has the colour of this ground, so here it is a gap in it.
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(m_colours.onInk, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(rect.adjusted(3.0, 3.0, -3.0, -3.0), radius - 3.0, radius - 3.0);
    painter.restore();
}

QColor Theme::buttonText(ButtonLook look, const ControlState& state) const
{
    if (look == ButtonLook::Main) { return state.enabled ? m_colours.onInk : m_colours.quiet; }
    if (look == ButtonLook::Sign)
    {
        if (!state.enabled) { return theme::withAlpha(m_colours.quiet, .38); }
        return state.over || state.down || state.chosen ? m_colours.ink : m_colours.quiet;
    }
    return state.enabled ? m_colours.ink : m_colours.quiet;
}

void Theme::paintSwitch(QPainter& painter, const QRectF& rect, double position, const ControlState& state) const
{
    painter.save();
    if (!state.enabled) { painter.setOpacity(painter.opacity() * .5); }
    const double height = rect.height();
    const double gap = height * .15;
    const double knob = height - 2 * gap;
    theme::fillRounded(painter, rect, height / 2, theme::mix(m_colours.off, m_colours.quiet, position));
    const QRectF place(rect.left() + gap + (rect.width() - 2 * gap - knob) * position, rect.top() + gap, knob, knob);
    theme::fillRounded(painter, place, knob / 2, theme::mix(m_colours.offKnob, m_colours.onInk, position));
    painter.restore();
}

void Theme::paintFocus(QPainter& painter, const QRectF& rect, double radius) const
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(m_colours.ink, 2.0));
    painter.setBrush(Qt::NoBrush);
    const double inner = std::max(0.0, std::min(radius, std::min(rect.width(), rect.height()) / 2.0) - 1.0);
    painter.drawRoundedRect(rect.adjusted(1.0, 1.0, -1.0, -1.0), inner, inner);
    painter.restore();
}

QSizeF Theme::countSize(const QString& text) const
{
    const double height = measure(18);
    return { std::max(height, QFontMetricsF(font(Text::Small, true)).horizontalAdvance(text) + 2.0 * measure(5)), height };
}

void Theme::paintCount(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ring) const
{
    if (ring.isValid()) { theme::fillRounded(painter, rect.adjusted(-2.0, -2.0, 2.0, 2.0), rect.height(), ring); }
    theme::fillRounded(painter, rect, rect.height(), m_colours.red);
    painter.save();
    const QFont face = font(Text::Small, true);
    const QFontMetricsF metrics(face);
    // On a whole pixel, and figures have nothing below the line: of two the lower one looks centred.
    const double line = std::floor((rect.height() - std::round(metrics.ascent()) - std::round(metrics.descent())) / 2.0 + .5) + std::round(metrics.ascent());
    painter.setFont(face);
    painter.setPen(m_colours.onRed);
    painter.drawText(QPointF(rect.center().x() - metrics.horizontalAdvance(text) / 2.0, rect.top() + line), text);
    painter.restore();
}

void Theme::paintPlate(QPainter& painter, const QRectF& tile, const ControlState& state, const Service*) const
{
    const double side = measure(m_measures.plate);
    const QRectF plate(tile.center().x() - side / 2, tile.center().y() - side / 2, side, side);
    const QColor ground = state.chosen ? m_colours.chosen : theme::warmed(state, theme::withAlpha(m_colours.key, 0), m_colours.key, m_colours.keyOver);
    theme::fillRounded(painter, plate, m_measures.plateRadius, ground);
    if (state.focus) { paintFocus(painter, plate, m_measures.plateRadius); }
}

void Theme::paintTile(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const
{
    const double full = measure(m_measures.tileIcon);
    const double side = full * (1.0 - .25 * motion.rest);
    const QRectF picture(rect.center().x() - side / 2, rect.center().y() - side / 2, side, side);
    IconLook asleep = iconLook(true);
    const double warmth = state.warmth >= 0.0 ? std::min(state.warmth, 1.0) : state.over ? 1.0 : 0.0;
    asleep.opacity += (std::max(.9, asleep.opacity) - asleep.opacity) * warmth;
    // On the way one picture is laid over the other, so that nothing has to be drawn anew for each step.
    IconLook awake = iconLook(false);
    const double over = asleep.opacity * motion.rest;
    const double together = awake.opacity + (asleep.opacity - awake.opacity) * motion.rest;
    awake.opacity = over < 1.0 ? (together - over) / (1.0 - over) : 0.0;
    asleep.opacity = over;
    if (motion.rest < 1.0) { paintServiceIcon(painter, picture, tile.service, awake, qRound(full)); }
    if (motion.rest > 0.0) { paintServiceIcon(painter, picture, tile.service, asleep, qRound(full * .75)); }

    const QRectF icon(rect.center().x() - full / 2, rect.center().y() - full / 2, full, full);
    const QColor ring = state.chosen ? m_colours.chosen : m_colours.frame;
    if (tile.loading)
    {
        const QRectF bar(icon.center().x() - 8, icon.bottom() + 2, 16, 3);
        theme::fillRounded(painter, bar, 2, theme::withAlpha(m_colours.ink, 1.0 - .75 * motion.pulse));
    }
    painter.save();
    painter.setOpacity(painter.opacity() * motion.mark);
    if (tile.trouble)
    {
        const QSizeF size(measure(18), measure(18));
        paintCount(painter, QRectF({ icon.right() + 7 - size.width(), icon.bottom() + 5 - size.height() }, size), QStringLiteral("!"), ring);
    }
    if (!tile.badge.isEmpty())
    {
        const QSizeF size = countSize(tile.badge);
        paintCount(painter, QRectF({ icon.right() + 7 - size.width(), icon.top() - 5 }, size), tile.badge, ring);
    }
    painter.restore();
}

// --------------------------------------------------------------------------------------------------- Qt's own widgets

QPalette Theme::palette() const
{
    QPalette palette;
    const auto set = [&palette, this](QPalette::ColorRole role, const QColor& colour, const QColor& disabled = {})
    {
        palette.setColor(QPalette::All, role, colour);
        palette.setColor(QPalette::Disabled, role, disabled.isValid() ? disabled : colour);
    };
    const QColor faint = theme::mix(m_colours.group, m_colours.quiet, .7);
    set(QPalette::Window, m_colours.group);
    set(QPalette::WindowText, m_colours.ink, faint);
    set(QPalette::Base, m_colours.field);
    set(QPalette::AlternateBase, m_colours.group);
    set(QPalette::Text, m_colours.ink, faint);
    set(QPalette::PlaceholderText, m_colours.quiet);
    set(QPalette::Button, m_colours.field);
    set(QPalette::ButtonText, m_colours.ink, faint);
    set(QPalette::BrightText, m_colours.onRed);
    set(QPalette::Highlight, m_colours.quiet);
    set(QPalette::HighlightedText, m_colours.onInk);
    set(QPalette::Link, m_colours.ink);
    set(QPalette::LinkVisited, m_colours.quiet);
    set(QPalette::ToolTipBase, m_colours.ink);
    set(QPalette::ToolTipText, m_colours.onInk);
    set(QPalette::Light, m_colours.group);
    set(QPalette::Midlight, m_colours.chosen);
    set(QPalette::Mid, m_colours.off);
    set(QPalette::Dark, m_colours.offKnob);
    set(QPalette::Shadow, m_colours.offKnob);
    return palette;
}

QString Theme::styleSheet() const
{
    const Colours& c = m_colours;
    // Solid, because a popup or a scroll bar has nothing of ours below it.
    const auto on = [&c](const QColor& over) { return theme::mix(c.group, QColor(over.rgb()), over.alphaF()).name(); };
    QString sheet = QStringLiteral(R"(
hub--Sheet { qproperty-cornerRadius: 14; }
hub--PlainText { qproperty-lineHeight: @line; }
hub--PlainText#boxText { font-size: @titlepx; font-weight: 600; qproperty-lineHeight: @titleLine; }
QLabel#boxMark { background: @red; color: @onRed; font-size: @smallpx; font-weight: 600; margin-top: @markToppx;
    min-width: @countpx; max-width: @countpx; min-height: @countpx; max-height: @countpx; border-radius: @countHalfpx; }
QToolTip { background: @ink; color: @onInk; border: 0; border-radius: @commandRadiuspx; padding: @tipToppx 4px @tipBottompx 4px; font-size: @smallpx; }
QLabel#fullScreenNotice { background: @ink; color: @onInk; border: 1px solid @onInk; border-radius: @groundRadiuspx; padding: 12px 20px; }
QMenu { background: @group; color: @ink; border: 1px solid @outline; border-radius: @groundRadiuspx; padding: 5px; }
QMenu::item { padding: 7px 24px 7px 18px; border-radius: @commandRadiuspx; background: transparent; }
QMenu::item:selected { background: @chosen; }
QMenu::item:disabled { color: @quiet; background: transparent; }
QMenu::separator { height: 1px; margin: 5px 9px; background: @chosen; }
QMenu::indicator { left: 9px; width: 16px; height: 16px; }
QLineEdit, QSpinBox { min-height: @linepx; padding: 7px 8px; border: 2px solid transparent; border-radius: @buttonRadiuspx; background: @field;
    background-clip: padding; color: @ink; placeholder-text-color: @quiet; selection-background-color: @quiet; selection-color: @onInk; }
QLineEdit:focus, QSpinBox:focus { border-color: @ink; background-clip: border; }
QListView, QTreeView, QTextEdit, QPlainTextEdit { background: @field; color: @ink; border: 0; border-radius: @commandRadiuspx; padding: 4px; outline: 0; }
QListView::item { border-radius: @commandRadiuspx; padding: 4px; }
QListView::item:hover { background: @over; }
QListView::item:selected { background: @chosen; color: @ink; }
hub--Box QListView { background: transparent; padding: 0; }
hub--Box QListView::item { height: @linepx; padding: 5px 3px; border: 2px solid transparent; }
hub--Box QListView::item:focus { border-color: @ink; }
QScrollArea, QScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; border: 0; }
QScrollBar:vertical { width: 8px; margin: 0; background: transparent; }
QScrollBar:horizontal { height: 8px; margin: 0; background: transparent; }
QScrollBar::handle { margin: 2px; border-radius: 2px; background: @chosen; }
QScrollBar::handle:vertical { min-height: 32px; }
QScrollBar::handle:horizontal { min-width: 32px; }
QScrollBar::handle:hover { background: @offKnob; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)");
    const int count = measure(18) / 2 * 2;                  // Even, or it is no circle.
    // Around a tooltip Qt itself puts one pixel and the padding of the left side, on every side.
    const int tipTop = std::max(0, (measure(32) - QFontMetrics(font(Text::Small)).height()) / 2 - 5);
    const int tipBottom = std::max(0, (measure(32) - QFontMetrics(font(Text::Small)).height() + 1) / 2 - 5);
    const std::pair<const char*, QString> values[] = {
        // The longer names first: one can be the beginning of another.
        { "@commandRadius", QString::number(m_measures.commandRadius) }, { "@buttonRadius", QString::number(m_measures.buttonRadius) },
        { "@groundRadius", QString::number(m_measures.groundRadius) },
        { "@markTop", QString::number((line(Text::Title) - count) / 2) }, { "@countHalf", QString::number(count / 2) }, { "@count", QString::number(count) },
        { "@titleLine", QString::number(line(Text::Title)) }, { "@title", QString::number(measure(m_measures.title)) },
        { "@line", QString::number(line(Text::Body)) }, { "@small", QString::number(measure(m_measures.small)) },
        { "@tipTop", QString::number(tipTop) }, { "@tipBottom", QString::number(tipBottom) }, { "@outline", theme::mix(c.group, c.ink, 1.0 / 6).name() }, { "@over", on(c.over) },
        { "@onInk", c.onInk.name() }, { "@onRed", c.onRed.name() }, { "@ink", c.ink.name() }, { "@quiet", c.quiet.name() }, { "@group", c.group.name() },
        { "@chosen", c.chosen.name() }, { "@field", c.field.name() }, { "@offKnob", c.offKnob.name() }, { "@red", c.red.name() },
    };
    for (const auto& [name, value] : values) { sheet.replace(QLatin1StringView(name), value); }
    return sheet;
}

// -------------------------------------------------------------------------------------------------------- whole views

std::unique_ptr<PanelView> Theme::createPanel(QWidget* parent) const { return std::make_unique<ListPanel>(parent); }
std::unique_ptr<RailView> Theme::createRail(HubActions& actions, QWidget* parent) const { return std::make_unique<Rail>(actions, parent); }
std::unique_ptr<TitleBarView> Theme::createTitleBar(QWidget* parent) const { return std::make_unique<TitleBar>(parent); }
std::unique_ptr<FindBarView> Theme::createFindBar(QWidget* parent) const { return std::make_unique<FindBar>(parent); }
std::unique_ptr<PageStateView> Theme::createPageState(QWidget* parent) const { return std::make_unique<PageState>(parent); }
std::unique_ptr<DockStripView> Theme::createDockStrip(HubActions& actions, QWidget* parent) const { return std::make_unique<DockStrip>(actions, parent); }
std::unique_ptr<BubbleBarView> Theme::createBubbleBar(QWidget* parent) const { return std::make_unique<BubbleBar>(parent); }
std::unique_ptr<AppFormView> Theme::createAppForm(QWidget* parent) const { return std::make_unique<AppFormSheet>(parent); }

} // namespace hub
