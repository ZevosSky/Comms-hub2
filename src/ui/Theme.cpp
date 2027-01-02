/**
 * @file Theme.cpp
 * @brief The shared default of every theme: shapes, the style of Qt's own widgets, and which widgets draw the views.
 */
#include "ui/Theme.h"

#include "core/Catalog.h"
#include "core/Geometry.h"
#include "ui/Icons.h"
#include "ui/RailModel.h"
#include "ui/dialogs/AppForm.h"
#include "ui/dialogs/AppPicker.h"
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
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>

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

void paintWhole(QWidget& widget, const QPaintEvent& event, const QRect& area)
{
    if ((QRegion(area) - event.region()).isEmpty()) { return; }
    // What can't be seen is in no event, and asking for it would never end.
    if (!((QRegion(area) & widget.visibleRegion()) - event.region()).isEmpty()) { widget.update(area); }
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

/** The mark of an app that came from "+". Taken from its picture, and readable on the plate of the open app. */
struct OfferedColour
{
    QLatin1StringView key;
    QRgb dark;
    QRgb light;
};

constexpr OfferedColour OfferedColours[] = {
    { QLatin1StringView("outlook"), 0xff5aa9ee, 0xff1668b8 },
    { QLatin1StringView("outlook-work"), 0xff7cbcf2, 0xff0a4a8a },
    { QLatin1StringView("yahoo"), 0xffa98bff, 0xff5f01d1 },
    { QLatin1StringView("icloud"), 0xff62b5ff, 0xff1a6bbd },
    { QLatin1StringView("proton"), 0xffa48dff, 0xff6544f0 },
    { QLatin1StringView("aol"), 0xffd8d8d2, 0xff14171c },
    { QLatin1StringView("gmx"), 0xff7f9fe8, 0xff1c449b },
    { QLatin1StringView("webde"), 0xffffd500, 0xff7a6400 },
    { QLatin1StringView("fastmail"), 0xff5fb4f5, 0xff14406b },
    { QLatin1StringView("google-messages"), 0xff45c4b0, 0xff0f766e },
};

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

int Theme::panelWidth() const
{
    return measure(m_measures.panel);
}

QPoint Theme::sheetPosition(const QSize& sheet, const QRect& window, const QRect&, const QRect& screen) const
{
    return geometry::sheetPosition(sheet, window, screen);
}

QFont Theme::font(Text text, bool strong) const
{
    const int size = text == Text::Small ? m_measures.small : text == Text::Title ? m_measures.title : text == Text::Page ? m_measures.page : m_measures.body;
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

QFont Theme::buttonFont(ButtonLook look) const
{
    return font(Text::Body, look == ButtonLook::Main);
}

QFont Theme::tabFont(bool chosen) const
{
    return font(Text::Body, chosen);
}

int Theme::buttonHeight(ButtonLook look) const
{
    return measure(look == ButtonLook::Main || look == ButtonLook::Large ? m_measures.button : m_measures.command);
}

int Theme::buttonPadding(ButtonLook look) const
{
    return measure(look == ButtonLook::Main ? 16 : look == ButtonLook::Large ? 14 : m_measures.commandPadding);
}

double Theme::buttonRadius(ButtonLook look) const
{
    return look == ButtonLook::Command || look == ButtonLook::Less || look == ButtonLook::More ? m_measures.commandRadius : m_measures.buttonRadius;
}

QStringList Theme::fontFiles() const
{
    return { QStringLiteral(":/fonts/HankenGrotesk-Regular.ttf"), QStringLiteral(":/fonts/HankenGrotesk-SemiBold.ttf") };
}

QColor Theme::appColour(const Service& service) const
{
    if (const catalog::App* app = catalog::rowOf(service))
    {
        for (const OfferedColour& own : OfferedColours) { if (app->key == own.key) { return QColor(m_setting.dark ? own.dark : own.light); } }
    }
    const std::pair<QLatin1StringView, QRgb> known[] = {
        { QLatin1StringView("gmail"), m_appColours.gmail }, { QLatin1StringView("calendar"), m_appColours.calendar }, { QLatin1StringView("tasks"), m_appColours.tasks },
        { QLatin1StringView("discord"), m_appColours.discord }, { QLatin1StringView("messenger"), m_appColours.messenger }, { QLatin1StringView("slack"), m_appColours.slack },
        { QLatin1StringView("teams"), m_appColours.teams },
    };
    const QStringView icon = QStringView(service.icon).mid(service.icon.startsWith(QStringLiteral("builtin:")) ? 8 : 0);
    for (const auto& [name, colour] : known) { if (icon == name) { return QColor(colour); } }
    uint sum = 0;
    for (const QChar character : service.name) { sum = sum * 31 + character.unicode(); }
    return QColor(m_appColours.others[sum % m_appColours.others.size()]);
}

IconLook Theme::iconLook(bool resting) const
{
    return resting ? IconLook { .saturation = .35, .opacity = m_setting.dark ? .68 : .8 } : IconLook {};
}

// ------------------------------------------------------------------------------------------------------- small shapes

void Theme::paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const
{
    const double radius = buttonRadius(look);
    if (look == ButtonLook::Less || look == ButtonLook::More)
    {
        // Two halves of one shape: the outer corners are those of a command, the inner ones nearly square.
        const bool first = look == ButtonLook::Less;
        QPainterPath path;
        path.addRoundedRect(rect, radius, radius);
        QPainterPath inner;
        inner.addRoundedRect(rect.adjusted(first ? radius : 0, 0, first ? 0 : -radius, 0), 3, 3);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillPath(path.united(inner), !state.enabled ? m_colours.over : theme::warmed(state, m_colours.key, m_colours.keyOver, m_colours.keyDown));
        painter.restore();
        return;
    }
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
    case ButtonLook::Less:
    case ButtonLook::More: break;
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
    if (look == ButtonLook::Less || look == ButtonLook::More) { return state.enabled ? m_colours.ink : theme::withAlpha(m_colours.quiet, .5); }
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

QFont Theme::countFont() const
{
    QFont figures = font(Text::Small, true);
    figures.setPixelSize(measure(m_measures.count));
    return figures;
}

QSizeF Theme::countSize(const QString& text) const
{
    const double height = measure(18);
    return { std::max(height, QFontMetricsF(countFont()).horizontalAdvance(text) + 2.0 * measure(5)), height };
}

void Theme::paintCount(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ring) const
{
    paintMark(painter, rect, text, m_colours.red, m_colours.onRed, ring);
}

void Theme::paintMark(QPainter& painter, const QRectF& rect, const QString& text, const QColor& ground, const QColor& ink, const QColor& ring) const
{
    if (ring.isValid()) { theme::fillRounded(painter, rect.adjusted(-2.0, -2.0, 2.0, 2.0), rect.height(), ring); }
    theme::fillRounded(painter, rect, rect.height(), ground);
    painter.save();
    const QFont face = countFont();
    const QFontMetricsF metrics(face);
    // On a whole pixel, and figures have nothing below the line: of two the lower one looks centred.
    const double line = std::floor((rect.height() - std::round(metrics.ascent()) - std::round(metrics.descent())) / 2.0 + .5) + std::round(metrics.ascent());
    painter.setFont(face);
    painter.setPen(ink);
    painter.drawText(QPointF(rect.center().x() - metrics.horizontalAdvance(text) / 2.0, rect.top() + line), text);
    painter.restore();
}

void Theme::paintTrouble(QPainter& painter, const QRectF& rect, const QColor& ring) const
{
    paintMark(painter, rect, QStringLiteral("!"), m_colours.alarm, m_colours.onAlarm, ring);
}

void Theme::paintLoading(QPainter& painter, const QRectF& icon, double run) const
{
    const double pulse = run < 0.0 ? 0.0 : 1.0 - std::abs(2.0 * run - 1.0);
    theme::fillRounded(painter, QRectF(icon.center().x() - 8, icon.bottom() + 2, 16, 3), 2, theme::withAlpha(m_colours.ink, 1.0 - .75 * pulse));
}

void Theme::paintTab(QPainter& painter, const QRectF& rect, const QString& text, const ControlState& state) const
{
    if (state.chosen || state.over) { theme::fillRounded(painter, rect, m_measures.commandRadius, state.chosen ? m_colours.picked : m_colours.over); }
    painter.save();
    painter.setFont(tabFont(state.chosen));
    painter.setPen(!state.enabled ? theme::withAlpha(m_colours.quiet, .5) : state.chosen || state.over ? m_colours.ink : m_colours.quiet);
    painter.drawText(rect, Qt::AlignCenter | Qt::TextSingleLine, text);
    painter.restore();
    if (state.focus && state.chosen) { paintFocus(painter, rect, m_measures.commandRadius); }
}

QRectF Theme::plateOf(const QRectF& tile) const
{
    const double side = measure(m_measures.plate);
    const double height = std::min(side, tile.height() - 2);
    return { tile.center().x() - side / 2, tile.center().y() - height / 2, side, height };
}

void Theme::paintPlate(QPainter& painter, const QRectF& tile, const ControlState& state, const Service*) const
{
    const QRectF plate = plateOf(tile);
    const QColor ground = state.chosen ? m_colours.chosen : theme::warmed(state, theme::withAlpha(m_colours.key, 0), m_colours.key, m_colours.keyOver);
    theme::fillRounded(painter, plate, m_measures.plateRadius, ground);
    if (state.focus) { paintFocus(painter, plate, m_measures.plateRadius); }
}

void Theme::paintTile(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const
{
    paintTilePicture(painter, rect, tile, state, motion);
    paintTileMarks(painter, rect, tile, state, motion);
}

void Theme::paintFolderGround(QPainter& painter, const QRectF& tiles, bool chosen) const
{
    QRectF ground = plateOf(QRectF(tiles.topLeft(), QSizeF(tiles.width(), measure(m_measures.tile))));
    ground.setBottom(tiles.bottom() - (ground.top() - tiles.top()));
    theme::fillRounded(painter, ground, m_measures.plateRadius, m_colours.group);
    if (chosen) { paintFocus(painter, ground.adjusted(-2, -2, 2, 2), m_measures.plateRadius + 2); } // Around it, clear of the plate of the open app.
}

void Theme::paintFolder(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const
{
    if (tile.isUnfolded)
    {
        QRectF place(0, 0, measure(20), measure(20));
        place.moveCenter(rect.center());
        drawGlyph(painter, Glyph::Folder, place, buttonText(ButtonLook::Sign, state));
        return;
    }
    const int side = measure(m_measures.tileIcon / 2);
    const int gap = measure(m_measures.tileIcon / 8);
    // The count stands at the upper right, so that place is the last to be taken.
    constexpr QPoint Places[] { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
    const int shown = std::min(4, int(tile.apps.size()));
    const int rows = shown > 2 ? 2 : 1;
    const QPointF first(rect.center().x() - side - gap / 2.0, rect.center().y() - (rows * (side + gap) - gap) / 2.0);
    for (int i = 0; i < shown; ++i)
    {
        const QPoint at = rows > 1 ? Places[i] : QPoint(i, 0);
        const QRectF place(first + QPointF(at) * (side + gap), QSizeF(side, side));
        paintServiceIcon(painter, place, tile.apps.at(i), iconLook(motion.rest > .5));
    }
}

void Theme::paintTilePicture(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const
{
    if (tile.isFolder()) { paintFolder(painter, rect, tile, state, motion); return; }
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
}

void Theme::paintTileMarks(QPainter& painter, const QRectF& rect, const rail::Tile& tile, const ControlState& state, const TileMotion& motion) const
{
    const double full = measure(m_measures.tileIcon);
    const QRectF icon(rect.center().x() - full / 2, rect.center().y() - full / 2, full, full);
    const QColor ring = state.chosen ? m_colours.chosen : tile.folder.isEmpty() ? m_colours.frame : m_colours.group;
    const QPoint out = m_measures.tileMark;
    if (tile.loading) { paintLoading(painter, icon, motion.run); }
    painter.save();
    painter.setOpacity(painter.opacity() * motion.mark);
    if (tile.trouble)
    {
        const QSizeF size(measure(18), measure(18));
        paintTrouble(painter, QRectF({ icon.right() + out.x() - size.width(), icon.bottom() + out.y() - size.height() }, size), ring);
    }
    if (!tile.badge.isEmpty())
    {
        const QSizeF size = countSize(tile.badge);
        paintCount(painter, QRectF({ icon.right() + out.x() - size.width(), icon.top() - out.y() }, size), tile.badge, ring);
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
    set(QPalette::Midlight, m_colours.picked);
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
hub--Sheet { qproperty-cornerRadius: @sheetRadius; }
hub--PlainText { qproperty-lineHeight: @line; }
hub--PlainText#boxText { font-size: @titlepx; font-weight: @titleWeight; qproperty-lineHeight: @titleLine; }
QLabel#boxMark { background: @alarm; color: @onAlarm; font-size: @figurepx; font-weight: 600; margin-top: @markToppx;
    min-width: @countpx; max-width: @countpx; min-height: @countpx; max-height: @countpx; border-radius: @countHalfpx; }
QToolTip { background: @ink; color: @onInk; border: 1px solid @outline; border-radius: @commandRadiuspx; padding: @tipToppx 3px @tipBottompx 3px; font-size: @smallpx; }
QLabel#fullScreenNotice { background: @ink; color: @onInk; border: 1px solid @onInk; border-radius: @groundRadiuspx; padding: 12px 20px; }
QMenu { background: @group; color: @ink; border: 1px solid @outline; border-radius: @groundRadiuspx; padding: 5px; }
QMenu::item { padding: 7px 24px 7px 18px; border-radius: @commandRadiuspx; background: transparent; }
QMenu::item:selected { background: @picked; }
QMenu::item:disabled { color: @quiet; background: transparent; }
QMenu::separator { height: 1px; margin: 5px 9px; background: @picked; }
QMenu::indicator { left: 9px; width: 16px; height: 16px; }
QLineEdit, QSpinBox { min-height: @linepx; padding: 7px 8px; border: 2px solid transparent; border-radius: @buttonRadiuspx; background: @field;
    background-clip: padding; color: @ink; placeholder-text-color: @quiet; selection-background-color: @quiet; selection-color: @onInk; }
QLineEdit:focus, QSpinBox:focus { border-color: @ink; background-clip: border; }
QListView, QTreeView, QTextEdit, QPlainTextEdit { background: @field; color: @ink; border: 0; border-radius: @commandRadiuspx; padding: 4px; outline: 0; }
QListView::item { border-radius: @commandRadiuspx; padding: 4px; }
QListView::item:hover { background: @over; }
QListView::item:selected { background: @picked; color: @ink; }
hub--Box QListView { background: transparent; padding: 0; }
hub--Box QListView::item { height: @linepx; padding: 5px 3px; border: 2px solid transparent; }
hub--Box QListView::item:focus { border-color: @ink; }
QScrollArea, QScrollArea > QWidget#qt_scrollarea_viewport { background: transparent; border: 0; }
QScrollBar:vertical { width: 8px; margin: 0; background: transparent; }
QScrollBar:horizontal { height: 8px; margin: 0; background: transparent; }
QScrollBar::handle { margin: 2px; border-radius: 2px; background: @picked; }
QScrollBar::handle:vertical { min-height: 32px; }
QScrollBar::handle:horizontal { min-width: 32px; }
QScrollBar::handle:hover { background: @offKnob; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)");
    const int count = measure(18) / 2 * 2;                  // Even, or it is no circle.
    // Around a tooltip Qt itself puts one pixel, and its edge and padding of the left side, on every side.
    const int tipTop = std::max(0, (measure(32) - QFontMetrics(font(Text::Small)).height()) / 2 - 6);
    const int tipBottom = std::max(0, (measure(32) - QFontMetrics(font(Text::Small)).height() + 1) / 2 - 6);
    const std::pair<const char*, QString> values[] = {
        // The longer names first: one can be the beginning of another.
        { "@commandRadius", QString::number(m_measures.commandRadius) }, { "@buttonRadius", QString::number(m_measures.buttonRadius) },
        { "@groundRadius", QString::number(m_measures.groundRadius) }, { "@sheetRadius", QString::number(m_measures.sheetRadius) },
        { "@markTop", QString::number((line(Text::Title) - count) / 2) }, { "@countHalf", QString::number(count / 2) }, { "@count", QString::number(count) },
        { "@titleLine", QString::number(line(Text::Title)) }, { "@titleWeight", QString::number(font(Text::Title, true).weight()) }, { "@title", QString::number(measure(m_measures.title)) },
        { "@line", QString::number(line(Text::Body)) }, { "@small", QString::number(measure(m_measures.small)) }, { "@figure", QString::number(measure(m_measures.count)) },
        { "@tipTop", QString::number(tipTop) }, { "@tipBottom", QString::number(tipBottom) }, { "@outline", theme::mix(c.group, c.ink, 1.0 / 6).name() }, { "@over", on(c.over) },
        { "@onInk", c.onInk.name() }, { "@onAlarm", c.onAlarm.name() }, { "@ink", c.ink.name() }, { "@quiet", c.quiet.name() }, { "@group", c.group.name() },
        { "@picked", c.picked.name() }, { "@field", c.field.name() }, { "@offKnob", c.offKnob.name() }, { "@alarm", c.alarm.name() },
    };
    for (const auto& [name, value] : values) { sheet.replace(QLatin1StringView(name), value); }
    return sheet;
}

// -------------------------------------------------------------------------------------------------------- whole views

std::unique_ptr<PanelView> Theme::createPanel(QWidget* parent) const { return std::make_unique<ListPanel>(parent); }
std::unique_ptr<RailView> Theme::createRail(HubActions& actions, QWidget* parent) const { return std::make_unique<Rail>(actions, parent); }
std::unique_ptr<TitleBarView> Theme::createTitleBar(QWidget* parent) const { return std::make_unique<TitleBar>(TitleBarLook(), parent); }
std::unique_ptr<FindBarView> Theme::createFindBar(QWidget* parent) const { return std::make_unique<FindBar>(FindBarLook(), parent); }
std::unique_ptr<PageStateView> Theme::createPageState(QWidget* parent) const { return std::make_unique<PageState>(PageStateLook(), parent); }
std::unique_ptr<DockStripView> Theme::createDockStrip(HubActions& actions, QWidget* parent) const { return std::make_unique<DockStrip>(actions, parent); }
std::unique_ptr<BubbleBarView> Theme::createBubbleBar(QWidget* parent) const { return std::make_unique<BubbleBar>(BubbleBarLook(), parent); }
std::unique_ptr<AppPickerView> Theme::createAppPicker(QWidget* parent) const { return std::make_unique<AppPickerSheet>(AppPickerLook(), parent); }
std::unique_ptr<AppFormView> Theme::createAppForm(QWidget* parent) const { return std::make_unique<AppFormSheet>(AppFormLook(), parent); }

} // namespace hub
