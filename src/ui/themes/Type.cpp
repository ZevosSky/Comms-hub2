/**
 * @file Type.cpp
 * @brief "Type", the default theme: the window is nothing but type on one warm ground, and the page is a sheet laid in.
 *
 * Two families: names and headings in Familjen Grotesk, everything that is read or compared in Hanken Grotesk. Sizes: 28 for a
 * name, 22 for a question, 16 for apps and their figures, 14 for settings, 13 for what is secondary. Weights: regular, and
 * semibold for a heading, for what holds now and for what is unread. A sign before its word tells a command, not a ground.
 * Colour: two tones of ink; the open app has its own, in the rim of its plate and as a bead before its name in the panel; red
 * is an unread count, or words about a failure.
 *
 * What is read is flat, on the ground. Glass is only what is pressed, and there are two kinds of it.
 *
 * A drop is what is chosen, moves or is touched: the plate of the open app, the word that is chosen, the knob of a switch, the
 * entry of a menu, a word or sign under the pointer, with half the light. In the rail and the dock it means "open" and nothing
 * else, so there the pointer brings a flat ground. A word on it stands on its flat middle, which has one colour.
 *
 * A shelf is what floats above the rest and stays: the signs of the title bar, "Dock mode", the heading of the settings at the
 * panel's foot, the two signs beside a value, a menu. It is a tone darker than a drop, for a drop lies on it. Its upper edge
 * is lit and has next to no shade inside: with one it would be a hole in the ground and not a body above it. The panel's rows
 * go under the shelves: at the rim they are seen, bent, and in the middle, where words stand, next to nothing is left of them.
 * That of the signs has a trace of the open app's colour. Above and below, the rows fade; nothing is cut off. The page is
 * never touched, and a menu, which may lie over it, is full: glass there would be a guess at what is below.
 *
 * Where the system asks for plain grounds both are that, with a line around them.
 */
#include "ui/themes/Themes.h"

#include "ui/Glass.h"
#include "ui/MenuGround.h"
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
        return { .frame = 0xeeeae7, .group = 0xfaf8f6, .chosen = 0xffffff, .picked = 0xdfd9d5, .field = 0xeae5e1, .ink = ink, .quiet = 0x5f5752, .value = ink, .onInk = 0xfaf8f6,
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
                       .plateRadius = double(measure(14)), .tileMark = { 8, 6 }, .row = 32, .groundRadius = 16, .sheetRadius = 12,
                       .command = 28, .commandPadding = 6, .commandReach = 6, .commandGlyph = 16, .button = 36, .buttonRadius = 8,
                       .sign = { 28, 28 }, .signGlyph = 16, .glyphLine = 1.6 * setting.textScale, .arrows = true, .step = 28,
                       .field = 36, .fieldPadding = 12, .toggle = { 38, 20 } };
        m_motion.move = 160;
        m_motion.slide = 200;
        m_motion.wait = 1100;
        m_motion.waitStep = 50;
        m_motion.come = { -8, 0 };
        m_motion.sheet = { -8, 0 };
        m_appColours = { .gmail = 0xffe8791c, .calendar = 0xff2d70dc, .tasks = 0xff1d9489, .discord = 0xff5865f2, .messenger = 0xff1e96e8, .slack = 0xffa8488a, .teams = 0xff7b76e4,
                         .others = { 0xffc9a227, 0xff76a340, 0xff9a7558, 0xff6f92ad, 0xffc77d9f, 0xff4d8a63 } };
        if (setting.dark) { return; }
        m_appColours.gmail = 0xffcf5f12;                    // These would be too bright for a small mark on the light frame.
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

    QStringList fontFiles() const override
    {
        return Theme::fontFiles() << QStringLiteral(":/fonts/FamiljenGrotesk-Regular.ttf") << QStringLiteral(":/fonts/FamiljenGrotesk-SemiBold.ttf");
    }

    /** What is read is Hanken Grotesk; names and headings are Familjen Grotesk, which is drawn with more of a hand. */
    QFont font(Text text, bool strong) const override
    {
        QFont font = Theme::font(text, strong);
        if (text == Text::Small || text == Text::Body) { return font; }
        font.setFamilies(QStringList(QStringLiteral("Familjen Grotesk")) << font.families());
        if (text == Text::Large) { return font; }
        font.setWeight(QFont::DemiBold);
        font.setLetterSpacing(QFont::AbsoluteSpacing, -.01 * font.pixelSize());
        return font;
    }

    /** One column has one kind of figure, and the other family's 1 has a foot. */
    QFont figureFont(Text text) const override { return Theme::font(text, false); }

    /** A question is a heading too, but a whole sentence: small enough for a usual one to stay on one line. */
    QString styleSheet() const override
    {
        const int high = measure(28);
        const int mark = (high - measure(18)) / 2 + measure(2); // The capitals of this family stand below the middle of their line.
        return Theme::styleSheet() + QStringLiteral("hub--PlainText#boxText { font-family: \"Familjen Grotesk\"; font-size: %1px; qproperty-lineHeight: %2; }\n"
                                                    "QLabel#boxMark { margin-top: %3px; }\n"
                                                    "hub--Sheet { qproperty-lit: true; }\n"
                                                    "QMenu { background: transparent; border: 0; padding: %4px; }\n"
                                                    "QMenu::item:selected { background: transparent; }\n"
                                                    "QMenu::separator { margin: 5px 14px; }\n").arg(measure(22)).arg(high).arg(mark).arg(MenuGround::Room + MenuRim);
    }

    QFont buttonFont(ButtonLook look) const override { return look == ButtonLook::Command ? font(Text::Small, false) : Theme::buttonFont(look); }
    QFont tabFont(bool chosen) const override { return font(Text::Large, chosen); }
    /** On a light ground paler would soon be too pale, so there it is the colour that goes. */
    IconLook iconLook(bool resting) const override
    {
        if (!resting) { return {}; }
        return setting().dark ? IconLook { .opacity = .75 } : IconLook { .saturation = .6, .opacity = .85 };
    }

    /** Whatever is pressed is round, as a drop is. */
    double buttonRadius(ButtonLook look) const override { return buttonHeight(look) / 2.0; }

    void paintButton(QPainter& painter, const QRectF& rect, ButtonLook look, const ControlState& state) const override
    {
        const double radius = rect.height() / 2;
        if (look == ButtonLook::Main && !state.enabled) { theme::fillRounded(painter, rect, radius, m_colours.field); return; }
        // The answers to a question have no sign, so they stand on a ground. Any other word or sign has none at rest.
        if (look == ButtonLook::Main || look == ButtonLook::Large) { Theme::paintButton(painter, rect, look, state); return; }
        if (state.chosen) { paintDrop(painter, rect.adjusted(1, 1, -1, -1), radius - 1); }
        // On the shelf of a pair, which is hardly higher than its signs, two edges would run into each other.
        else if (state.enabled) { paintTouch(painter, state.paired ? rect.adjusted(1, 2, -1, -2) : rect, state.paired ? radius - 2 : radius, state); }
        if (state.focus) { paintFocus(painter, rect, radius); }
    }

    QColor buttonText(ButtonLook look, const ControlState& state) const override
    {
        if (look == ButtonLook::Main || look == ButtonLook::Large) { return Theme::buttonText(look, state); }
        const bool sign = look == ButtonLook::Sign || look == ButtonLook::Less || look == ButtonLook::More;
        return state.enabled ? m_colours.ink : theme::withAlpha(m_colours.ink, sign ? .35 : .5);
    }

    void paintSwitch(QPainter& painter, const QRectF& rect, double position, const ControlState& state) const override
    {
        painter.save();
        if (!state.enabled) { painter.setOpacity(painter.opacity() * .5); }
        const bool rests = position <= 0.0 || position >= 1.0;
        const QString key = rests ? QStringLiteral("switch/%1/%2/%3").arg(setting().dark).arg(position).arg(glass::isUnwanted()) : QString();
        glass::paintApart(painter, rect.adjusted(-4, -4, 4, 4), key, [&](QPainter& on) { paintDropInGroove(on, rect, position); });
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
        const QRectF plate = plateOf(tile);
        const double radius = service ? m_measures.plateRadius : plate.height() / 2; // Around an app it follows the corners of the picture.
        if (state.chosen) { paintDrop(painter, plate, radius, { .trace = service ? appColour(*service) : QColor() }); }
        else if (state.enabled) { theme::fillRounded(painter, plate, radius, theme::warmed(state, theme::withAlpha(m_colours.over, 0), m_colours.over, m_colours.key)); }
        if (state.focus) { paintFocus(painter, plate, radius); }
    }

    bool hasDrops() const override { return true; }

    void paintDrop(QPainter& painter, const QRectF& shape, double radius, const DropLook& look = {}, const std::function<void(QPainter&)>& below = {}) const override
    {
        if (glass::isUnwanted())
        {
            paintPlainDrop(painter, shape, radius);
            if (below) { below(painter); }
            return;
        }
        glass::Body body = glassBody(shape.height());
        if (look.trace.isValid()) { body.trace = theme::withAlpha(look.trace, setting().dark ? .6 : .5); }
        if (!below)
        {
            body.tint = m_colours.chosen;
            glass::paint(painter, shape, radius, body);
            return;
        }
        body.bend *= look.bend;
        glass::paint(painter, shape, radius, body, [&](QPainter& on)
        {
            on.fillRect(shape.adjusted(-12, -12, 12, 12), m_colours.chosen); // Its tint lies below the pictures, which keep their colours.
            below(on);
        });
    }

    bool hasShelves() const override { return true; }

    void paintShelf(QPainter& painter, const QRectF& shape, const QColor& trace = {}, const std::function<void(QPainter&)>& below = {}) const override
    {
        const double radius = shape.height() / 2;
        if (glass::isUnwanted())
        {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(theme::mix(m_colours.group, m_colours.quiet, .5), 1));
            painter.setBrush(m_colours.group);
            painter.drawRoundedRect(shape.adjusted(.5, .5, -.5, -.5), radius - .5, radius - .5);
            painter.restore();
            return;
        }
        const bool dark = setting().dark;
        glass::Body body = glassBody(shape.height());
        body.rim = std::min(measure(10) * 1.0, shape.height() * .3);
        body.bend = body.rim * -.3;                 // Rows that go under it are pressed together there. With more, a small letter would be seen twice.
        body.light = theme::withAlpha(body.light, body.light.alphaF() * (dark ? .85 : 1));
        body.glow = dark ? .45 : body.glow;
        body.dark = theme::withAlpha(body.dark, dark ? .05 : .06);
        body.tint = theme::withAlpha(m_colours.group, .93); // Below 4.5 to 1 the secondary ink would be with less, over a full switch.
        body.rimTint = theme::withAlpha(m_colours.group, .4);
        body.haze = measure(6);
        if (trace.isValid()) { body.trace = theme::withAlpha(trace, dark ? .2 : .22); }
        glass::Below seen;
        if (below)
        {
            seen = [&](QPainter& on)
            {
                on.fillRect(shape.adjusted(-ShelfSees, -ShelfSees, ShelfSees, ShelfSees), m_colours.frame);
                below(on);
            };
        }
        glass::paint(painter, shape, radius, body, seen);
    }

    bool drawsMenus() const override { return true; }

    /** Thick and full. It is a window of its own, so nothing behind it could be bent; it would only be seen through in scraps. */
    void paintMenu(QPainter& painter, const QRectF& body, const QRectF& chosen, double share) const override
    {
        const double radius = m_measures.groundRadius;
        if (glass::isUnwanted())
        {
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(m_colours.quiet, 1));
            painter.setBrush(m_colours.group);
            painter.drawRoundedRect(body.adjusted(.5, .5, -.5, -.5), radius - .5, radius - .5);
            painter.restore();
        }
        else
        {
            const bool dark = setting().dark;
            glass::Body glass = glassBody(measure(44));
            glass.rim = MenuRim + 4;
            glass.dark = theme::withAlpha(glass.dark, dark ? .08 : .1);
            glass.tint = m_colours.group;
            glass.fall = 1;
            glass.blur = MenuGround::Room - 1.0;
            glass::paint(painter, body, radius, glass);
        }
        if (share <= 0 || chosen.isEmpty()) { return; }
        painter.save();
        painter.setOpacity(painter.opacity() * share);
        const double inner = radius - MenuRim;              // The two corners have one centre.
        if (glass::isUnwanted()) { paintPlainDrop(painter, chosen, inner); }
        else
        {
            glass::Body drop = glassBody(chosen.height());
            drop.tint = m_colours.chosen;
            drop.isKept = false;
            glass::paint(painter, chosen, inner, drop);
        }
        painter.restore();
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

private:
    static constexpr int MenuRim = 5;                       ///< Between the edge of a menu and its entries.

    /** The clear glass of everything in this theme. A lower body is a thinner one, down to the drop of a switch. */
    glass::Body glassBody(double height) const
    {
        const bool dark = setting().dark;
        const double size = std::clamp(height / measure(44), .65, 1.0) * measure(100) / 100.0;
        glass::Body body;
        body.rim *= size;
        body.bend *= size;                                  // The shadow stays as it is: a plate has no more room than that in its tile.
        body.light = dark ? theme::withAlpha(QColor(255, 250, 245), .62) : theme::withAlpha(Qt::white, .95);
        body.back = dark ? .45 : .8;
        body.glow = dark ? .3 : .8;
        body.dark = dark ? theme::withAlpha(Qt::black, .22) : theme::withAlpha(QColor(0x5a, 0x4a, 0x40), .3);
        body.shadow = dark ? theme::withAlpha(Qt::black, .34) : theme::withAlpha(QColor(0x3a, 0x2a, 0x20), .34);
        return body;
    }

    void paintPlainDrop(QPainter& painter, const QRectF& shape, double radius) const
    {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(m_colours.quiet, 1));
        painter.setBrush(m_colours.chosen);
        painter.drawRoundedRect(shape.adjusted(.5, .5, -.5, -.5), radius - .5, radius - .5);
        painter.restore();
    }

    /**
     * A switch. Off, the groove is a line around nothing and so is the drop; on, the groove is full, and its colour goes on
     * around the drop, which is the reverse of it. So each state is one shape, and neither needs a colour to be told. What the
     * switch lies on is seen through all that is not full.
     */
    void paintDropInGroove(QPainter& painter, const QRectF& rect, double position) const
    {
        painter.setRenderHint(QPainter::Antialiasing);
        const bool dark = setting().dark;
        const double high = rect.height() * .8;
        const QRectF groove(rect.left() + 1, rect.center().y() - high / 2, rect.width() - 2, high);
        const QColor full = theme::mix(m_colours.frame, m_colours.ink, dark ? .9 : .8);
        const QColor outline = theme::mix(m_colours.quiet, full, position);
        const double line = 1.5 * setting().textScale;
        const double in = line / 2;
        const auto paintGroove = [&](QPainter& on, double shown)
        {
            on.setPen(QPen(theme::withAlpha(outline, shown), line));
            on.setBrush(theme::withAlpha(full, position));
            on.drawRoundedRect(groove.adjusted(in, in, -in, -in), high / 2 - in, high / 2 - in);
        };
        paintGroove(painter, 1);
        const double stretch = position * (1 - position) * rect.height();
        const double wide = rect.height() * 1.2 + stretch;
        const QRectF drop(rect.left() + (rect.width() - wide) * position, rect.top() + stretch * .1, wide, rect.height() - stretch * .2);
        const double radius = drop.height() / 2;
        painter.save();
        painter.setCompositionMode(QPainter::CompositionMode_Clear);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::black);
        painter.drawRoundedRect(drop, radius, radius);      // Below the drop the groove is seen bent, and only so.
        painter.restore();
        const QColor tint = theme::withAlpha(m_colours.chosen, dark ? .16 + .76 * position : .42 + .5 * position);
        if (glass::isUnwanted()) { theme::fillRounded(painter, drop, radius, tint); }
        else
        {
            glass::Body body = glassBody(drop.height());
            body.tint = tint;
            glass::paint(painter, drop, radius, body, [&](QPainter& on) { paintGroove(on, position); }); // Bent, the line around an empty one would be two specks.
        }
        painter.setPen(QPen(outline, line));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(drop.adjusted(in, in, -in, -in), radius - in, radius - in);
    }

    /** What the pointer is over becomes a drop, and one that is pressed a denser one. With less light, or a pointer that crosses the panel would set off flashes. */
    void paintTouch(QPainter& painter, const QRectF& rect, double radius, const ControlState& state) const
    {
        const double warmth = !state.enabled ? 0.0 : state.warmth >= 0.0 ? state.warmth : state.down ? 2.0 : state.over ? 1.0 : 0.0;
        if (warmth <= 0.0) { return; }
        painter.save();
        painter.setOpacity(painter.opacity() * std::min(warmth, 1.0));
        const QRectF shape = rect.adjusted(1, 1, -1, -1);   // A button ends where its widget does, and the edge needs a trace of shadow.
        if (glass::isUnwanted()) { paintPlainDrop(painter, shape, radius - 1); }
        else
        {
            glass::Body body = glassBody(shape.height());
            body.light = theme::withAlpha(body.light, body.light.alphaF() * .5);
            body.tint = m_colours.chosen;
            glass::paint(painter, shape, radius - 1, body);
        }
        painter.restore();
        if (warmth > 1.0) { theme::fillRounded(painter, shape, radius - 1, theme::withAlpha(m_colours.ink, .08 * (warmth - 1.0))); }
    }
};

} // namespace

std::unique_ptr<Theme> createTypeTheme(const Theme::Setting& setting)
{
    return std::make_unique<TypeTheme>(setting);
}

} // namespace hub
