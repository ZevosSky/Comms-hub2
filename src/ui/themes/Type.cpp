/**
 * @file Type.cpp
 * @brief "Type", the default theme: the window is nothing but type on one warm ground, and the page is a sheet laid in.
 *
 * Sizes: 28 light for a name, 16 for apps and their figures, 14 for settings, 13 for what is secondary. Weights: regular,
 * and semibold for a heading, for what holds now and for what is unread. A thin sign before its word tells a command, not a
 * ground. Colour: two tones of ink; the open app has a slim mark in its own colour; red is an unread count, or words about a failure.
 */
#include "ui/themes/Themes.h"

#include "ui/dialogs/AppForm.h"
#include "ui/dialogs/AppPicker.h"
#include "ui/dock/BubbleBar.h"
#include "ui/dock/DockStrip.h"
#include "ui/panel/TypePanel.h"
#include "ui/window/FindBar.h"
#include "ui/window/PageState.h"
#include "ui/window/TitleBar.h"

#include <QPainter>

#include <algorithm>

namespace hub
{

namespace
{

Colours typeColours(bool dark)
{
    if (!dark)
    {
        const QColor ink(0x27, 0x23, 0x20);
        return { .frame = 0xeeeae7, .group = 0xfaf8f6, .chosen = 0xdfd9d5, .picked = 0xdfd9d5, .field = 0xeae5e1, .ink = ink, .quiet = 0x5f5752, .value = ink, .onInk = 0xfaf8f6,
                 .key = theme::withAlpha(ink, .08), .keyOver = theme::withAlpha(ink, .13), .keyDown = theme::withAlpha(ink, .18), .over = theme::withAlpha(ink, .05),
                 .thumb = theme::withAlpha(ink, .22), .track = 0xeae5e1, .off = 0xdfd9d5, .offKnob = 0x8a817b,
                 .red = 0xcf2338, .onRed = Qt::white, .alarm = ink, .onAlarm = 0xeeeae7, .bad = 0xab1129, .closeOver = 0xc42b1c };
    }
    const QColor ink(0xf4, 0xef, 0xeb);
    return { .frame = 0x25211f, .group = 0x2e2a27, .chosen = 0x3a3431, .picked = 0x4b433f, .field = 0x3a3431, .ink = ink, .quiet = 0xb5aca6, .value = ink, .onInk = 0x25211f,
             .key = theme::withAlpha(ink, .1), .keyOver = theme::withAlpha(ink, .15), .keyDown = theme::withAlpha(ink, .2), .over = theme::withAlpha(ink, .06),
             .thumb = theme::withAlpha(ink, .22), .track = 0x3a3431, .off = 0x4b433f, .offKnob = 0x8a817b,
             .red = 0xcf2338, .onRed = Qt::white, .alarm = ink, .onAlarm = 0x25211f, .bad = 0xff868d, .closeOver = 0xc42b1c };
}

class TypeTheme : public Theme
{
public:
    explicit TypeTheme(const Setting& setting) : Theme(setting)
    {
        m_colours = typeColours(setting.dark);
        m_measures = { .title = 28, .page = 28, .titleLine = 34, .pageLine = 34, .rail = 60, .titleBar = 40, .panel = 368, .findBar = 44, .dockStrip = 60,
                       .plateRadius = 12, .tileMark = { 8, 6 }, .row = 32, .groundRadius = 10, .sheetRadius = 12,
                       .command = 28, .commandPadding = 6, .commandReach = 6, .commandGlyph = 16, .button = 36, .buttonRadius = 8,
                       .sign = { 28, 28 }, .signGlyph = 16, .glyphLine = 1.35, .arrows = true, .step = 28, .stepReach = 8,
                       .field = 36, .fieldPadding = 12, .toggle = { 46, 20 } };
        m_motion.move = 160;
        m_motion.slide = 200;
        m_motion.wait = 1100;
        m_motion.waitStep = 50;
        m_motion.come = { -8, 0 };
        m_motion.sheet = { -8, 0 };
        m_appColours = { .gmail = 0xffe8791c, .calendar = 0xff2d70dc, .tasks = 0xff1d9489, .discord = 0xff5865f2, .messenger = 0xff1e96e8, .slack = 0xffa8488a, .teams = 0xff7b76e4,
                         .others = { 0xffc9a227, 0xff76a340, 0xff9a7558, 0xff6f92ad, 0xffc77d9f, 0xff4d8a63 } };
        if (setting.dark) { return; }
        m_appColours.gmail = 0xffcf5f12;                    // These would be too bright for a slim mark on the light frame.
        m_appColours.messenger = 0xff1a86d4;
        m_appColours.others = { 0xffa07a14, 0xff5f8a30, 0xff8a6a52, 0xff5f7f98, 0xffb05f85, 0xff4d7a5f };
    }

    // The bar and the panel grow less than the text: its lines have room to break.
    int titleBarHeight() const override { return std::max(std::min(measure(40), 48), 2 * measure(17) + 2); }
    int findBarHeight() const override { return std::max(44, measure(30) + 14); }
    int panelWidth() const override { return std::min(measure(368), 420); }
    bool findsOnSheet() const override { return false; }
    bool marksFailures() const override { return false; }

    /** At the page's upper left corner, where the eye is after a click in the panel. */
    QPoint sheetPosition(const QSize& sheet, const QRect& window, const QRect& page, const QRect& screen) const override
    {
        constexpr int In = 24;
        const int x = std::max(window.left(), std::min(page.left() + In, window.right() + 1 - In - sheet.width()));
        const int y = std::max(window.top(), std::min(page.top() + In, window.bottom() + 1 - sheet.height()));
        const int right = std::max(screen.left(), screen.right() + 1 - sheet.width());
        const int bottom = std::max(screen.top(), screen.bottom() + 1 - sheet.height());
        return { std::clamp(x, screen.left(), right), std::clamp(y, screen.top(), bottom) };
    }

    QStringList fontFiles() const override { return Theme::fontFiles() << QStringLiteral(":/fonts/HankenGrotesk-Light.ttf"); }

    QFont font(Text text, bool strong) const override
    {
        QFont font = Theme::font(text, strong);
        if (text != Text::Title && text != Text::Page) { return font; }
        font.setWeight(QFont::Light);                       // Its size tells a heading, not its weight.
        font.setLetterSpacing(QFont::AbsoluteSpacing, -.01 * font.pixelSize());
        return font;
    }

    QFont buttonFont(ButtonLook look) const override { return look == ButtonLook::Command ? font(Text::Small, false) : Theme::buttonFont(look); }
    QFont tabFont(bool chosen) const override { return font(Text::Large, chosen); }
    /** On a light ground paler would soon be too pale, so there it is the colour that goes. */
    IconLook iconLook(bool resting) const override
    {
        if (!resting) { return {}; }
        return setting().dark ? IconLook { .opacity = .75 } : IconLook { .saturation = .6, .opacity = .85 };
    }

    void paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const override
    {
        if (look == ButtonLook::Main && !state.enabled) { theme::fillRounded(painter, rect, buttonRadius(look), m_colours.field); return; }
        // The answers to a question have no sign, so they stand on a ground. Any other word or sign has none at rest.
        if (look == ButtonLook::Main || look == ButtonLook::Large) { Theme::paintButton(painter, rect, look, state); return; }
        const double radius = buttonRadius(look);
        if (state.chosen) { theme::fillRounded(painter, rect, radius, m_colours.chosen); }
        else if (state.enabled) { theme::fillRounded(painter, rect, radius, theme::warmed(state, theme::withAlpha(m_colours.over, 0), m_colours.over, m_colours.key)); }
        if (state.focus) { paintFocus(painter, rect, radius); }
    }

    QColor buttonText(ButtonLook look, const ControlState& state) const override
    {
        if (look == ButtonLook::Main || look == ButtonLook::Large) { return Theme::buttonText(look, state); }
        const bool sign = look == ButtonLook::Sign || look == ButtonLook::Less || look == ButtonLook::More;
        return state.enabled ? m_colours.ink : theme::withAlpha(m_colours.ink, sign ? .35 : .5);
    }

    /** A word to read, and a dot to run down the column with the eye. */
    void paintSwitch(QPainter& painter, const QRectF& rect, double position, const ControlState& state) const override
    {
        painter.save();
        if (!state.enabled) { painter.setOpacity(painter.opacity() * .5); }
        const double side = measure(12);
        const QRectF dot(rect.right() - side, rect.center().y() - side / 2, side, side);
        const QRectF word(rect.left(), rect.top(), rect.width() - side - measure(10), rect.height());
        const double opacity = painter.opacity();
        const auto say = [&](const QString& text, bool on, double share)
        {
            painter.setOpacity(opacity * share);
            painter.setFont(font(Text::Body, on));
            painter.setPen(on ? m_colours.ink : m_colours.quiet);
            painter.drawText(word, Qt::AlignRight | Qt::AlignVCenter | Qt::TextSingleLine | Qt::TextDontClip, text);
        };
        if (position > 0) { say(QStringLiteral("On"), true, position); }
        if (position < 1) { say(QStringLiteral("Off"), false, 1 - position); }
        painter.setOpacity(opacity);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(m_colours.quiet, 1.5));
        painter.drawEllipse(dot.adjusted(.75, .75, -.75, -.75));
        const double lost = side / 2 * (1 - position);
        theme::fillRounded(painter, dot.adjusted(lost, lost, -lost, -lost), side, m_colours.ink);
        painter.restore();
    }

    void paintLoading(QPainter& painter, const QRectF& icon, double run) const override
    {
        constexpr double Bar = .45;
        const QRectF line(icon.center().x() - 10, icon.bottom() + 2, 20, 3);
        const double share = run < 0 ? .5 : QEasingCurve(QEasingCurve::InOutQuad).valueForProgress(run);
        const QRectF bar(line.left() + line.width() * Bar * (3.3 * share - 1), line.top(), line.width() * Bar, line.height());
        theme::fillRounded(painter, bar & line, 2, m_colours.ink);
    }

    void paintTab(QPainter& painter, const QRectF& rect, const QString& text, const ControlState& state) const override
    {
        painter.save();
        painter.setFont(tabFont(state.chosen));
        painter.setPen(!state.enabled ? theme::withAlpha(m_colours.quiet, .5) : state.chosen || state.over ? m_colours.ink : m_colours.quiet);
        painter.drawText(rect, Qt::AlignCenter | Qt::TextSingleLine, text);
        painter.restore();
        if (state.focus && state.chosen) { paintFocus(painter, rect, m_measures.commandRadius); }
    }

    void paintPlate(QPainter& painter, const QRectF& tile, const ControlState& state, const Service* service) const override
    {
        const double side = measure(m_measures.plate);
        const QRectF plate(tile.center().x() - side / 2, tile.center().y() - side / 2, side, side);
        const QColor ground = state.chosen ? m_colours.chosen : theme::warmed(state, theme::withAlpha(m_colours.over, 0), m_colours.over, m_colours.key);
        theme::fillRounded(painter, plate, m_measures.plateRadius, ground);
        if (state.chosen && service) { theme::fillRounded(painter, QRectF(tile.left() + 1, tile.center().y() - 10, 3, 20), 2, appColour(*service)); }
        if (state.focus) { paintFocus(painter, plate, m_measures.plateRadius); }
    }

    std::unique_ptr<PanelView> createPanel(QWidget* parent) const override { return std::make_unique<TypePanel>(parent); }

    std::unique_ptr<TitleBarView> createTitleBar(QWidget* parent) const override
    {
        return std::make_unique<TitleBar>(TitleBarLook { .signs = 8, .signGap = 2, .name = 16, .alone = 20, .message = 16, .dock = 14, .nameFrom = { 0, 8 } }, parent);
    }

    std::unique_ptr<FindBarView> createFindBar(QWidget* parent) const override
    {
        return std::make_unique<FindBar>(FindBarLook { .field = 30, .ringInside = true, .margins = { 0, 0, 0, 4 }, .count = 110, .countMargins = { 14, 0, 8, 0 }, .sign = m_measures.sign,
                                                       .beforeSigns = 0, .signGap = 2, .beforeClose = 10 }, parent);
    }

    std::unique_ptr<PageStateView> createPageState(QWidget* parent) const override
    {
        return std::make_unique<PageState>(PageStateLook { .picture = 0, .margins = { 40, 32, 40, 24 }, .narrowMargins = { 20, 24, 12, 24 }, .textWidth = 480, .line = { 240, 3 },
                                                           .bar = .45, .beforeLine = 20, .second = ButtonLook::Command, .buttonGap = 16, .facts = 80, .factLine = 22 }, parent);
    }

    std::unique_ptr<BubbleBarView> createBubbleBar(QWidget* parent) const override
    {
        return std::make_unique<BubbleBar>(BubbleBarLook { .picture = 24, .left = 12, .right = 12, .signGap = 2, .zoom = 130, .message = 10, .words = true }, parent);
    }

    std::unique_ptr<AppPickerView> createAppPicker(QWidget* parent) const override
    {
        return std::make_unique<AppPickerSheet>(AppPickerLook { .width = 496, .margins = { 16, 14, 16, 24 }, .title = 6, .name = Text::Large, .row = 36 }, parent);
    }

    std::unique_ptr<AppFormView> createAppForm(QWidget* parent) const override
    {
        return std::make_unique<AppFormSheet>(AppFormLook { .width = 496, .margins = { 16, 14, 16, 24 }, .title = 6, .labels = 106, .fieldGap = 10, .picture = 40, .icon = 28,
                                                            .pictureRadius = 10, .own = 0, .enabled = 12, .foot = 24, .buttonGap = 16, .buttons = ButtonLook::Command }, parent);
    }
};

} // namespace

std::unique_ptr<Theme> createTypeTheme(const Theme::Setting& setting)
{
    return std::make_unique<TypeTheme>(setting);
}

} // namespace hub
